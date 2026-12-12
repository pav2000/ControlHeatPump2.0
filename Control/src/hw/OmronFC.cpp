/*
 * Copyright (c) 2016-2026 by Pavel Panfilov <firstlast2007@gmail.com>  telegram @pav20000
 * &                       by Vadim Kulakov vad7@yahoo.com, vad711
 * "Народный контроллер 2.0" для тепловых насосов.
 * Данное программное обеспечение предназначено для управления
 * различными типами тепловых насосов для отопления и ГВС.
 *
 * This file is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public
 * License as published by the Free Software Foundation; either
 * version 3.0 of the License, or (at your option) any later version.
 *
 * This file is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.See the
 * GNU General Public License for more details.
 */

/*
 * Драйвер инвертора Omron MX2: отдельная единица трансляции.
 *
 * Компилируется, когда FC_VACON НЕ определён, то есть в текущей конфигурации.
 * Парный драйвер Vacon защищён симметрично - одновременно собирается ровно один.
 *
 * ВКЛЮЧЕНИЯ СТОЯТ ДО УСЛОВНОЙ ОБЁРТКИ НАМЕРЕННО: макрос FC_VACON приходит
 * из Config.h через Constant.h. Если условие поставить раньше включений,
 * оно окажется ложным и файл выпадет целиком - так уже случилось с MQTT.cpp.
 */
#include "OmronFC.h"
#include "../core/HeatPump.h"     // HP и публикация аварий инвертора
#include "Hardware.h"     // Modbus: чтение и запись регистров
#include <stddef.h> // offsetof
#include "FcSettings.h" // шкала аналоговой уставки
#include "../log/Journal.h"      // journal
#include "../core/Rtos.h"         // _delay, замки шин
#include "../util/Util.h"         // _itoa, _dtoa, _ftoa
#include "../util/DateTime.h"     // unixtime
#ifndef FC_VACON

// По running, шагу останова stage и времени since_ms возвращает состояние останова. wait_ms и fallback_ms задают пределы ожидания до и после резервной команды.
STOP_CHECK Error_StopCheck(bool running, uint8_t stage, uint32_t since_ms,
                           uint32_t wait_ms, uint32_t fallback_ms)
{
	if(!running) return STOPCHK_DONE;
	if(stage <= 1) return since_ms > wait_ms ? STOPCHK_FALLBACK : STOPCHK_WAIT;
	return since_ms > fallback_ms ? STOPCHK_FAIL : STOPCHK_WAIT;
}

// По признакам stopped и lost, времени elapsed_ms и пределу limit_ms возвращает исход проверки останова при инициализации.
INIT_STOP Error_InitStopWait(bool stopped, bool lost, uint32_t elapsed_ms, uint32_t limit_ms)
{
	if(stopped) return INITSTOP_DONE;
	if(lost || elapsed_ms > limit_ms) return INITSTOP_FAIL;
	return INITSTOP_WAIT;
}

// Состояние привода d002, при котором он остановлен: 2 - останов, 4 - останов с выбегом
// (штатный для b091=1, который записывает progFC). 0x0200/0x0400 - те же значения при
// обратном порядке байт (P400). Проверка допуска к настройкам и ожидание останова при
// инициализации должны понимать эти состояния одинаково.
static inline bool OmronDriveStopped(uint16_t state)
{
	return state == 2 || state == 4 || state == 0x0200 || state == 0x0400;
}

// ---------------------------------------------------------------------------
// ---- ЧАСТОТНЫЙ ПРЕОБРАЗОВАТЕЛЬ ТОЛЬКО ОДНА ШТУКА ВСЕГДА (не массив) ----
// Задаёт исходные параметры Omron и подготавливает выбранный способ управления.
// Возвращает код результата, при DEMO инициализирует эмуляцию.
int8_t devOmronMX2::initFC()
{ 

  err=OK;                           // ошибка инвертора (работа) при ошибке останов ТН
  numErr=0;                         // число ошибок чтение по Modbus для статистики
  number_err=0;                     // Число ошибок связи при превышении FC_NUM_READ блокировка инвертора
  stopStage=0;                      // контроль остановки через RCOMP не ведётся
  stopTick=0;
  FC=0;                             // Целевая частота инвертора
  freqFC=0;                         // текущая частота инвертора
  power=0;                          // Тееущая мощность инвертора
  current=0;                        // Текуший ток инвертора
  startCompressor=0;                // время старта компрессора
  state=ERR_LINK_FC;                // Состояние - нет связи с инвертором
  dac=0;                            // Текущее значение ЦАП
  testMode=NORMAL;                                 // Значение режима тестирования
  name=(char*)nameOmron;                           // Имя
  note=(char*)noteFC_NONE;                         // Описание инвертора   типа нет его
  // Настройки по умолчанию
  _data.Uptime=DEF_FC_UPTIME;				       // Время обновления алгоритма пид регулятора (секунды) Основной цикл управления
  _data.PidFreqStep=DEF_FC_PID_FREQ_STEP;          // Максимальный шаг (на увеличение) изменения частоты при ПИД регулировании в 0.01 Гц Необходимо что бы ЭРВ успевал
  _data.PidStop=DEF_FC_PID_STOP;				   // Проценты от уровня защит (мощность, ток, давление, темпеартура) при которой происходит блокировка роста частоты пидом
  _data.dtCompTemp=DEF_FC_DT_COMP_TEMP;    		   // Защита по температуре компрессора - сколько градусов не доходит до максимальной (TCOMP) и при этом происходит уменьшение частоты
  _data.startFreq=DEF_FC_START_FREQ;               // Стартовая скорость инвертора (см компрессор) в 0.01
  _data.startFreqBoiler=DEF_FC_START_FREQ_BOILER;  // Стартовая скорость инвертора (см компрессор) в 0.01 ГВС
  _data.minFreq=DEF_FC_MIN_FREQ;                   // Минимальная  скорость инвертора (см компрессор) в 0.01
  _data.minFreqCool=DEF_FC_MIN_FREQ_COOL;          // Минимальная  скорость инвертора при охлаждении в 0.01
  _data.minFreqBoiler=DEF_FC_MIN_FREQ_BOILER;      // Минимальная  скорость инвертора при нагреве ГВС в 0.01
  _data.minFreqUser=DEF_FC_MIN_FREQ_USER;          // Минимальная  скорость инвертора РУЧНОЙ РЕЖИМ (см компрессор) в 0.01
  _data.maxFreq=DEF_FC_MAX_FREQ;                   // Максимальная скорость инвертора (см компрессор) в 0.01
  _data.maxFreqCool=DEF_FC_MAX_FREQ_COOL;          // Максимальная скорость инвертора в режиме охлаждения  в 0.01
  _data.maxFreqBoiler=DEF_FC_MAX_FREQ_BOILER;      // Максимальная скорость инвертора в режиме ГВС в 0.01 Гц поглощение бойлера обычно меньше чем СО
  _data.maxFreqUser=DEF_FC_MAX_FREQ_USER;          // Максимальная скорость инвертора РУЧНОЙ РЕЖИМ (см компрессор) в 0.01
  _data.maxFreqGen=DEF_FC_MAX_FREQ_GEN;            // Максимальная скорость инвертора при работе от генератора в 0.01 (раньше не задавалась: нуль срезал задание частоты)
  _data.stepFreq=DEF_FC_STEP_FREQ ;                // Шаг уменьшения инвертора при достижении максимальной температуры, мощности и тока (см компрессор) в 0.01
  _data.stepFreqBoiler=DEF_FC_STEP_FREQ_BOILER;    // Шаг уменьшения инвертора при достижении максимальной температуры, мощности и тока ГВС в 0.01
  _data.dtTemp=DEF_FC_DT_TEMP;                     // Привышение температуры от уставок (подача) при которой срабатыват защита (уменьшается частота) в сотых градуса
  _data.dtTempBoiler=DEF_FC_DT_TEMP_BOILER;        // Привышение температуры от уставок (подача) при которой срабатыват защита ГВС в сотых градуса
 #ifdef FC_ANALOG_CONTROL
  pin = PIN_DEVICE_FC;
  _data.level0=0;                                  // Отсчеты ЦАП соответсвующие 0   мощности
  _data.level100=4096;                             // Отсчеты ЦАП соответсвующие 100 мощности
  #endif
  flags=0x00;                               		 // флаги  0 - наличие FC
#ifdef DEMO
  if(DEVICEFC) {
      SETBIT1(flags, fFC);
      note = (char*)noteFC_OK;
      set_target(_data.startFreq, false, _data.minFreqUser, _data.maxFreqUser);
      get_readState();
  }
  return err;
#endif
#ifndef FC_ANALOG_CONTROL
  if(!Modbus.get_present()) {
      journal.jprintf("%s, modbus not found, block.\n", name);
      err = ErrorNumber(ErrorCatalog::Code::kMODBUS_UNAVAILABLE);
      if(DEVICEFC) HP.raise_Error(ErrorCatalog::Code::kMODBUS_UNAVAILABLE, "OMRON");
      return err;
  }
#endif
  if(DEVICEFC) SETBIT1(flags, fFC);

  if(get_present())  journal.jprintf("Invertor %s: present config\r\n",name); 
  else {journal.jprintf("Invertor %s: none config\r\n",name);return err;  }  // выходим если нет инвертора

  note=(char*)noteFC_OK;             // Описание инвертора есть
  #ifdef FC_ANALOG_CONTROL                      // Аналоговое управление графики не нужны
  	  analogWriteResolution(12);        // разрешение ЦАП 12 бит;
  	  analogWrite(pin,dac);
  #else									// НЕ Аналоговое управление
      const auto link = Modbus.LinkTestOmronMX2();
      err = link.Number();
      check_blockFC(link);
      if (err!=OK)  return err;          // связи нет выходим
      journal.jprintf("Test link Modbus %s: OK\r\n",name);   // Тест пройден

      // Если инвертор работает то остановить его
      if(get_readState() != OK) return err;
      switch (state)   // В зависимости от состояния
      {
        case 0:
        case 2: break;                                                         // ОСТАНОВКА ничего не делаем
        case 3:                                                                // ВРАЩЕНИЕ
        case 5: {                                                              // ТОЛЧКОВЫЙ ХОД - послать команду стоп и ждать остановки
                // Ждём с пределом и отметкой вачдога: при обрыве связи get_readState блокирует инвертор и state навсегда
                // ERR_LINK_FC, а аппаратный вачдог уже работает - прежний вечный цикл давал перезагрузки по кругу.
                stop_FC();
                const uint32_t t0 = GetTickCount();
                for(;;) {
                    INIT_STOP r = Error_InitStopWait(OmronDriveStopped(static_cast<uint16_t>(state)), state == ERR_LINK_FC || GETBIT(flags, fErrFC),
                                                     GetTickCount() - t0, FC_INIT_STOP_WAIT_S * 1000UL);
                    if(r == INITSTOP_DONE) break;
                    if(r == INITSTOP_FAIL) {
                        SETBIT1(flags, fErrFC);
                        if(err == OK) {
                            err = ErrorNumber(ErrorCatalog::Code::kCOMP_NO_STOP);
                            HP.raise_Error(ErrorCatalog::Code::kCOMP_NO_STOP, "OMRON");
                        }
                        break;
                    }
                    journal.jprintf("Wait stop %s . . .\r\n",name);
                    Watchdog_AliveHere();
                    _delay(3000);
                    Watchdog_AliveHere();
                    get_readState();
                }
                break; }
        case 4:                                                                // ОСТАНОВКА С ВЫБЕГОМ  ждать остановки
                break;
        case 6:                                                                // ТОРМОЖЕНИЕ ПОСТОЯННЫМ ТОКОМ
        case 7: err=ErrorNumber(ErrorCatalog::Code::kFC_STATE); HP.raise_Error(ErrorCatalog::Code::kFC_STATE, "OMRON", {ErrorDetailKind::State, static_cast<uint16_t>(state), 0});  break;             // ВЫПОЛНЕНИЕ ПОВТОРНОЙ ПОПЫТКИ Подъем ошибки на верх и останов ТН
        case 8: break;                                                         // АВАРИЙНОЕ ОТКЛЮЧЕНИЕ
        case 9: break;                                                         // ПОНИЖЕННОЕ ПИТАНИЕ
        case -1:break;
        default:err=ErrorNumber(ErrorCatalog::Code::kFC_STATE); HP.raise_Error(ErrorCatalog::Code::kFC_STATE, "OMRON", {ErrorDetailKind::State, static_cast<uint16_t>(state), 0});  break;             // Подъем ошибки на верх и останов ТН
      }
      if (err!=OK) return err;
   #endif  // #ifndef FC_ANALOG_CONTROL
  // Установить стартовую частоту
  set_target(_data.startFreq,true,_data.minFreqUser ,_data.maxFreqUser);       // режим н знаем по этому границы развигаем
  return err;                       
}

#define progOK  " Register %s to %d\r\n"  // Строка вывода сообщения о удачном программировании регистра
#define progErr " Error setting register %s\r\n"  // Строка вывода сообщения о не удачном программировании регистра

#ifndef FC_ANALOG_CONTROL    // НЕ АНАЛОГОВОЕ УПРАВЛЕНИЕ
// Программирование отдельного регистра инвертора
// adrReg - адрес регистра
// nameReg - имя регистра
// valReg - значение регистра
int8_t devOmronMX2::progReg16(uint16_t adrReg, char* nameReg, uint16_t valReg)   
{ 
	_delay(50);	
	if ((err=write_0x06_16(adrReg, valReg))==OK)  journal.jprintf(progOK, nameReg, (int)(valReg));
	else                                          journal.jprintf(progErr,nameReg);
	return err;
}
int8_t devOmronMX2::progReg32(uint16_t adrReg, char* nameReg, uint32_t valReg)   
{ 
	_delay(50);	
	if ((err=write_0x10_32(adrReg, valReg))==OK)  journal.jprintf(progOK, nameReg, (int)(valReg));
	else                                          journal.jprintf(progErr,nameReg);
	return err;
}
#endif // НЕ АНАЛОГОВОЕ УПРАВЛЕНИЕ	

#if !defined(FC_ANALOG_CONTROL) && !defined(DEMO)
// Читает текущее состояние ТН и команду хода, не опрашивая шину.
// Возвращает true только при полностью выключенном ТН и снятой команде хода.
// modWork здесь не проверяется: это последний рассчитанный запрос режима, а не
// признак выхода. После останова из работы он может остаться pHEAT/pBOILER и
// навсегда закрыть доступ к настройкам при уже выключенном ТН.
bool devOmronMX2::settingsHeatPumpStopped() const
{
	return HP.get_State() == pOFF_HP && !HP.is_compressor_on();
}

// Проверяет допуск к настройкам и читает статус привода напрямую по Modbus.
// Возвращает причину отказа или подтверждение остановки без изменения состояния драйвера.
OmronSettingsAccess devOmronMX2::checkSettingsAccess()
{
	if(!settingsHeatPumpStopped()) return OmronSettingsAccess::Running;
	if(!get_present() || get_blockFC()) return OmronSettingsAccess::Unavailable;
	uint16_t driveState;
	if(!Modbus.readHoldingRegisters16(FC_MODBUS_ADR, MX2_STATE - 1, &driveState).Succeeded())
		return OmronSettingsAccess::Unavailable;
	// Little-endian меняет местами байты даже у 16-битного статуса.
	if(!OmronDriveStopped(driveState) || !settingsHeatPumpStopped())
		return OmronSettingsAccess::Running;
	uint16_t endian;
	if(!Modbus.readHoldingRegisters16(FC_MODBUS_ADR, MX2_P400 - 1, &endian).Succeeded())
		return OmronSettingsAccess::Unavailable;
	if(!settingsHeatPumpStopped()) return OmronSettingsAccess::Running;
	return endian == 0 ? OmronSettingsAccess::Ready : OmronSettingsAccess::ReadOnly;
}
#endif

// Программирование инвертора под конкретный компрессор
int8_t devOmronMX2::progFC() 
{
#ifdef DEMO
  return ErrorNumber(ErrorCatalog::Code::kMODBUS_UNAVAILABLE);
#endif
#ifndef FC_ANALOG_CONTROL    // НЕ АНАЛОГОВОЕ УПРАВЛЕНИЕ	
	journal.jprintf("Programming %s . . .\r\n",name);
	// Настройка инвертора под конкретный компрессор Регистры Hxxx Двигатель с постоянными магнитами (PM-двигатель)
	progReg16(MX2_b171, (char*)"b171",0x03);   // b171 Выбор режима ПЧ b171 чт./зап. 0 (выключено), 1 (режим IM), 2 (режим высокой частоты), 3 (режим PM) =03 
	progReg16(MX2_b180,(char*)"b180",0x01);   // b180 Запуск процесса инициализации
	journal.jprintf("Wait initialization . . .\r\n"); 
    _delay(7000);
	progReg16(MX2_H102,(char*)"H102",valH102);      // H102 Установка кода PM-двигателя  00 (стандартные данные Omron) 01 (данные автонастройки) = 1
	progReg16(MX2_H103,(char*)"H103",valH103);      // H103 Мощность PM-двигателя (0,1/0,2/0,4/0,55/0,75/1,1/1,5/2,2/3,0/3,7/4,0/5,5/7,5/11,0/15,0/18,5) = 7
	progReg16(MX2_H104,(char*)"H104",valH104);      // H104 Установка числа полюсов PM двигателя = 4
	progReg16(MX2_H105,(char*)"H105",valH105);      // H105 Номинальный ток PM-двигателя = 1000 (это 11А)
	progReg16(MX2_H106,(char*)"H106",valH106);      // H106 Константа R PM-двигателя От 0,001 до 65,535 Ом =0.55 *1000
	progReg16(MX2_H107,(char*)"H107",valH107);      // H107 Константа Ld PM-двигателя От 0,01 до 655,35 мГн =2.31*100
	progReg16(MX2_H108,(char*)"H108",valH108);      // H108 Константа Lq PM-двигателя От 0,01 до 655,35 мГн =2.7*100
	progReg16(MX2_H109,(char*)"H109",valH109);      // H109 Константа Ke PM-двигателя 0,0001...6,5535 Вмакс./(рад/с) =750 надо подбирать влияет на потребление и шум
    progReg32(MX2_H110,(char*)"H110",valH110);      // H110 Константа J PM-двигателя От 0,001 до 9999,000 кг/мІ =0.01
	progReg16(MX2_H119,(char*)"H119",valH119);      // H119 Постоянная стабилизации PM двигателя От 0 до 120% с =100
	progReg16(MX2_H121,(char*)"H121",valH121);      // H121 Минимальная частота PM двигателя От 0,0 до 25,5%  =10 (default)
	progReg16(MX2_H122,(char*)"H122",valH122);      // H122 Ток холостого хода PM двигателя От 0,00 до 100,00%   =50 (default)
    progReg16(MX2_C001,(char*)"C001",valC001);      // C001 Функция входа [1] 0 (FW: ход вперед) =0
    progReg16(MX2_C004,(char*)"C004",valC004);      // C004 Функция входа [4] 18 (RS: сброс) =18
	#ifndef DEMO   // для демо не надо термозащиты настраивать иначе вечная ошибка Е35.1
	progReg16(MX2_C005,(char*)"C005",valC005);      // C005 Функция входа [5] [также вход «PTC»]   = 19 PTC Термистор с положительным ТКС для тепловой защиты (только C005)
	#endif
    progReg16(MX2_C026,(char*)"C026",valC026);      // C026  Функция релейного выхода 5 (AL: сигнал ошибки) =05
	progReg16(MX2_b091,(char*)"b091",valb091);      // b091 Выбор способа остановки 0 (торможение до полной остановки),1 (остановка выбегом)=1
	progReg16(MX2_b021,(char*)"b021",valb021);      // b021 Режим работы при ограничении перегрузки =1
	progReg16(MX2_b022,(char*)"b022",valb022);      // b022 Уровень ограничения перегрузки  200...2000 (0.1%) =                                      
	progReg16(MX2_b023,(char*)"b023",valb023);      // b023  Время торможения при ограничении перегрузки (0.1 сек)=10
	progReg16(MX2_A001,(char*)"A001",valA001);      // A001 Источник задания частоты =03
	progReg16(MX2_A002,(char*)"A002",valA002);      // A002 Источник команды «Ход» 
	progReg16(MX2_A003,(char*)"A003",FC_BASE_FREQ/10);    // A003 основная частота
    progReg16(MX2_A004,(char*)"A004",DEF_FC_MAX_FREQ/10); // A004 установка максимальной частоты
    progReg32(MX2_F002,(char*)"F002",FC_ACCEL_TIME);      // F002 Время разгона
    progReg32(MX2_F003,(char*)"F003",FC_DEACCEL_TIME);    // F003 Время торможения
    journal.jprintf(". . . OK\r\n");
#else
    journal.jprintf("Analog control - no support programm Omron MX2\r\n");
#endif // НЕ АНАЛОГОВОЕ УПРАВЛЕНИЕ	    
	return err;
 }

// Принимает уставку x и границы режима, show включает вывод в журнал.
// Возвращает код результата. В аналоговом режиме физический выход активен при пуске.
int8_t  devOmronMX2::set_target(int16_t x,boolean show, int16_t _min, int16_t _max)
{ 
  err=OK;
  #ifdef DEMO
    if ((x>=_min)&&(x<=_max))                     // Проверка диапазона разрешенных частот
    {
        FC = x;
#ifdef FC_ANALOG_CONTROL
        dac = fcDacCode(GETBIT(flags, fOnOff) ? FC : 0, FC_BASE_FREQ, _data.level0, _data.level100);
#endif
        if(show) journal.jprintf(" Set %s: %.2f [Hz]\r\n", name, FC / 100.0);
        return err;
    } // установка частоты OK  - вывод сообщения если надо
     else { journal.jprintf("%s: Wrong frequency %.2f\n",name,x/100.0); return WARNING_VALUE; } 
  #else   // Боевой вариант
  if(!get_present() || GETBIT(flags, fErrFC)) return ErrorNumber(ErrorCatalog::Code::kFC_BLOCK);
  if(GETBIT(HP.Option.flags, fBackupPower)) x = fc_gen_clip(x, _data.maxFreqGen, _min);
  if ((x>=_min)&&(x<=_max))                     // Проверка диапазона разрешенных частот
   {
  #ifndef FC_ANALOG_CONTROL                                    // Не аналоговое управление
    ModbusResult exchange{};
          if(testMode == NORMAL || testMode == HARD_TEST) {
			  // Запись в регистры инвертора установленной частоты
			  for(uint8_t i=0;i<FC_NUM_READ;i++)  // Делаем FC_NUM_READ попыток
				{
				  err=write_0x10_32(MX2_TARGET_FR,x,&exchange);
				  if (err==OK) break;                     // Команда выполнена
				  _delay(100);
				  journal.jprintf("%s: repeat set frequency\n",name);  // Выводим сообщение о повторной команде
				}
	  	  }
          if(err != OK) {
              state = ERR_LINK_FC;
              SETBIT1(flags, fErrFC);
              HP.raise_ModbusError(exchange, "OMRON");
              return err;
          }
          if(testMode == NORMAL || testMode == HARD_TEST) {
              const auto actual = read_0x03_32(MX2_TARGET_FR, &exchange);
              if(!exchange.Succeeded()) {
                  err = exchange.Number();
                  SETBIT1(flags, fErrFC);
                  HP.raise_ModbusError(exchange, "OMRON");
                  return err;
              }
              if(actual != static_cast<uint32_t>(x)) {
                  err = ErrorNumber(ErrorCatalog::Code::kFC_SETPOINT);
                  SETBIT1(flags, fErrFC);
                  HP.raise_Error(ErrorCatalog::Code::kFC_SETPOINT, "OMRON");
                  return err;
              }
          }
          FC = x;
   #else  // Аналоговое управление
         FC=x;
         dac = fcDacCode(GETBIT(flags, fOnOff) ? FC : 0, FC_BASE_FREQ, _data.level0, _data.level100);
         if(testMode == NORMAL || testMode == HARD_TEST) analogWrite(pin, dac);
   #endif 
    if(show) journal.jprintf(" Set %s: %.2f [Hz]\r\n", name, FC/100.0);
    return err;
   }  // if ((x>=_min)&&(x<=_max)) 
   else { journal.jprintf("%s: Wrong frequency %.2f\n",name,x/100.0); return WARNING_VALUE; }  
  #endif  // DEMO
}

// Установить запрет на использование инвертора если лимит ошибок исчерпан
void devOmronMX2::check_blockFC(ModbusResult result)
{
#ifndef FC_ANALOG_CONTROL
    if(result.Succeeded()) {
        number_err = 0;
        return;
    }

    const bool started = xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED;
    const bool transport = result.kind == ModbusKind::Transport;
    if(started && (transport ? !Modbus.link_lost(GETBIT(flags, fOnOff)) : ++number_err <= FC_NUM_READ))
        return;

    SETBIT1(flags, fErrFC);
    note = (char*)noteFC_NO;
    HP.raise_ModbusError(result, "OMRON", started ? ErrorCatalog::Code::kFC_NO_LINK : ErrorCatalog::Code::kFC_INIT);
#else
    (void)result;
#endif
}

// Прочитать (внутренние переменные обновляются) состояние Инвертора, возвращает или ОК или ошибку
// Вызывается из задачи чтения датчиков период FC_TIME_READ
int8_t devOmronMX2::get_readState()
{
#ifdef DEMO
  const bool running = GETBIT(flags, fOnOff);
  state = get_present() ? (running ? 3 : 2) : ERR_LINK_FC;
  freqFC = running ? FC : 0;
  return err = OK;
#endif
if(testMode != NORMAL && testMode != HARD_TEST) {
	SETBIT0(flags, fErrFC);
	state = 0;
	return err = OK;
}
if ((!get_present())||(GETBIT(flags,fErrFC))) return err;  // выходим если нет инвертора или он заблокирован по ошибке
err=OK;
#ifndef FC_ANALOG_CONTROL                                    // Не аналоговое управление
    ModbusResult exchange{};
  // Чтение состояния инвертора, при ошибке генерация общей ошибки ТН и останов
  for(uint8_t i=0;i<FC_NUM_READ;i++)   // делаем FC_NUM_READ попыток чтения
      { 
        state=read_0x03_16(MX2_STATE, &exchange);                     // прочитать состояние
        err = exchange.Number();
        if (err==OK)                                       // Прочитано верно
         {
          if ((GETBIT(flags,fOnOff))&&(state!=3 && state!=8)) continue; else break;  // ТН включил компрессор а инвертор не имеет правильного состяния пытаемся прочитать еще один раз в противном случае все ок выходим
         } 
        _delay(FC_DELAY_REPEAT); 
        if(DBG_ON(DBG_FCW))
            journal.jprintf_time("%s: опрос состояния, тип %u, ответ 0x%02X, попытка %u/%u\n",
                                 name, (unsigned)exchange.kind, (unsigned)exchange.raw, i + 1, FC_NUM_READ);
        numErr++;                                          // число ошибок чтение по Modbus
      }
  if (err!=OK)                                              // Ошибка Modbus
      {
       state=ERR_LINK_FC;                                  // признак потери связи с инвертором
       if(exchange.kind == ModbusKind::Transport) {                         // шина молчит
        if(xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED && !Modbus.link_lost(GETBIT(flags,fOnOff))) {     // критерий потери ещё не выполнен - ждём следующего опроса
         return err;
        }
        err = xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED
            ? ErrorNumber(ErrorCatalog::Code::kFC_INIT) : ErrorNumber(ErrorCatalog::Code::kFC_NO_LINK);
       }
       SETBIT1(flags,fErrFC);                              // Блок инвертора
       faultCount = UINT16_MAX;
       HP.raise_ModbusError(exchange, "OMRON", xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED
                            ? ErrorCatalog::Code::kFC_INIT : ErrorCatalog::Code::kFC_NO_LINK);
       return err;                                          // Возврат
      }
  if(state == 8) {
      reportTrip();
      return err;
  }
  if(GETBIT(flags, fOnOff) && startCompressor && Uptime_s() - startCompressor > FC_ACCEL_TIME / 100) {
      if(state == 2) {
          err = ErrorNumber(ErrorCatalog::Code::kCOMP_NO_START);
          HP.raise_Error(ErrorCatalog::Code::kCOMP_NO_START, "OMRON", {ErrorDetailKind::State, 2, 0});
          return err;
      }
      if(state < 0 || state == 1 || state > 9) {
          err = ErrorNumber(ErrorCatalog::Code::kFC_STATE);
          HP.raise_Error(ErrorCatalog::Code::kFC_STATE, "OMRON",
                              {ErrorDetailKind::State, static_cast<uint16_t>(state), 0});
          return err;
      }
  }
  if(faultCount == UINT16_MAX) {
      uint16_t count;
      if(Modbus.readHoldingRegisters16(FC_MODBUS_ADR, MX2_NUM_ERR - 1, &count).Succeeded()) faultCount = count;
  }
#ifdef FC_USE_RCOMP
  if(stopStage)                                             // подана остановка через RCOMP: проверить, что инвертор остановился
  {
   uint32_t since = GetTickCount() - stopTick;
   switch(Error_StopCheck(state==3 || state==5, stopStage, since, FC_STOP_WAIT_S*1000UL, FC_STOP_FALLBACK_S*1000UL))
   {
    case STOPCHK_DONE: stopStage=0; break;                  // остановился (или тормозит постоянным током)
    case STOPCHK_FALLBACK:                                  // RCOMP снят, а инвертор вращается: останавливаем частотой 0
         journal.jprintf(" %s: still running %d s after RCOMP off, set 0 Hz via Modbus\n",name,(int)(since/1000));
         for(uint8_t i=0;i<FC_NUM_READ;i++) { err=write_0x10_32(MX2_TARGET_FR,0,&exchange); if(err==OK) break; _delay(100); }
         if(!exchange.Succeeded()) {
             stopStage = 0;
             HP.raise_ModbusError(exchange, "OMRON");
             return err;
         }
         stopStage=2; stopTick=GetTickCount();
         break;
    case STOPCHK_FAIL:                                      // не остановился и так
         stopStage=0;
         SETBIT1(flags,fErrFC);                             // Установить флаг блокировки
         err=ErrorNumber(ErrorCatalog::Code::kCOMP_NO_STOP);
         HP.raise_Error(ErrorCatalog::Code::kCOMP_NO_STOP, "OMRON");                        // Подъем ошибки на верх и останов ТН
         return err;
    default: break;                                         // ещё тормозит - ждём следующего опроса
   }
  }
#endif
    // Состояние прочитали и оно правильное все остальное читаем
    _delay(FC_DELAY_READ);
    freqFC=read_0x03_32(MX2_CURRENT_FR);               // прочитать текущую частоту
    if (err!=OK) {state=ERR_LINK_FC; }               // Ошибка выходим
    
    _delay(FC_DELAY_READ);
    power=read_0x03_16(MX2_POWER);                    // прочитать мощность
    if (err!=OK) {state=ERR_LINK_FC;}                // Ошибка выходим
    
    _delay(FC_DELAY_READ);
    current=read_0x03_16(MX2_AMPERAGE);               // прочитать ток
    if (err!=OK) {state=ERR_LINK_FC;}                // Ошибка выходим
#else // Аналоговое управление
    freqFC=FC;
    power=0;
    current=0;
#endif
return err;                            
}

#ifndef FC_ANALOG_CONTROL
// Сначала останавливает компрессор, затем сверяет счётчик и запись текущего отключения Omron.
void devOmronMX2::reportTrip()
{
    HP.stopForError();
    const uint16_t previous = faultCount;
    faultCount = UINT16_MAX;
    err = ErrorNumber(ErrorCatalog::Code::kFC_TRIP);
    if(HP.get_errcode() != OK) return;
    uint16_t count, after, history[2];
    if(previous != UINT16_MAX &&
       Modbus.readHoldingRegisters16(FC_MODBUS_ADR, MX2_NUM_ERR - 1, &count).Succeeded() &&
       count == previous + 1 &&
       Modbus.readHoldingRegistersNN(FC_MODBUS_ADR, MX2_ERROR1 - 1, 2, history).Succeeded() &&
       Modbus.readHoldingRegisters16(FC_MODBUS_ADR, MX2_NUM_ERR - 1, &after).Succeeded() &&
       OmronCurrentFault(previous, count, after, history[0])) {
        err = ErrorNumber(ErrorCatalog::Code::kINVERTER_FAULT);
        HP.record_StoppedError(ErrorCatalog::Code::kINVERTER_FAULT, "OMRON",
                            {ErrorDetailKind::OmronFault, history[0], history[1]});
    } else {
        HP.record_StoppedError(ErrorCatalog::Code::kFC_TRIP, "OMRON", {ErrorDetailKind::State, 8, 0});
    }
}
#endif

#ifndef FC_ANALOG_CONTROL
// Немедленно снимает команду «Ход» и возвращает статус записи без вложенной регистрации.
int8_t devOmronMX2::emergency_stop()
{
#ifdef DEMO
    SETBIT0(flags, fOnOff);
    startCompressor = 0;
    return get_readState();
#endif
    ModbusResult result{};
    for(uint8_t i = 0; i < FC_NUM_READ; ++i) {
        result = Modbus.writeSingleCoil(FC_MODBUS_ADR, MX2_START - 1, false);
        if(result.Succeeded()) break;
    }
    return result.Number();
}
#endif

// Пускает Omron с ранее установленной уставкой выбранного режима, возвращает код результата.
// В аналоговом профиле выставляет код ЦАП перед включением RCOMP.
int8_t devOmronMX2::start_FC()
{
if((testMode == NORMAL || testMode == HARD_TEST) && FC <= 0) {
    journal.jprintf(" %s: Wrong frequency, ignore start\n", name);
    return err = ErrorNumber(ErrorCatalog::Code::kCOMP_START_BLOCKED);
}
err=OK;
 #ifndef FC_ANALOG_CONTROL                                    // Не аналоговое управление
    ModbusResult exchange{};
      #ifdef DEMO
             #ifdef FC_USE_RCOMP   // Использовать отдельный провод для команды ход/стоп
                 if((err = HP.dRelay[RCOMP].set_ON()) != OK) return err;
             #endif // FC_USE_RCOMP   
            if (err==OK) {SETBIT1(flags,fOnOff);startCompressor=Uptime_s(); journal.jprintf(" %s ON\n",name);}
            else {state=ERR_LINK_FC; SETBIT1(flags,fErrFC); HP.raise_ModbusError(exchange, "OMRON");}               // генерация ошибки
      #else // DEMO
             // Боевая часть
            if (((testMode==NORMAL)||(testMode==HARD_TEST))&&(((!get_present())||(GETBIT(flags,fErrFC))))) {
                err = ErrorNumber(ErrorCatalog::Code::kFC_BLOCK);
                HP.raise_Error(ErrorCatalog::Code::kFC_BLOCK, "OMRON");
                return err;
            }
          
           
            err=OK;
            stopStage = 0;                                  // новый пуск - контроль прежней остановки не нужен
            if ((testMode==NORMAL)||(testMode==HARD_TEST))  //   Режим работа и хард тест, все включаем,
            {  
            #ifdef FC_USE_RCOMP   // Использовать отдельный провод для команды ход/стоп
                if((err = HP.dRelay[RCOMP].set_ON()) != OK) return err;
            #else                 // подать команду ход/стоп через Modbus
                err= write_0x05_bit(MX2_START, true, &exchange);   // Команда Ход
            #endif    
            }
            if (err==OK) {SETBIT1(flags,fOnOff);startCompressor=Uptime_s(); journal.jprintf(" %s ON\n",name);}
            else {state=ERR_LINK_FC; SETBIT1(flags,fErrFC); HP.raise_ModbusError(exchange, "OMRON");}               // генерация ошибки
      #endif
  #else  //  FC_ANALOG_CONTROL
       #ifdef DEMO
            #ifdef FC_USE_RCOMP   // Использовать отдельный провод для команды ход/стоп
                 if((err = HP.dRelay[RCOMP].set_ON()) != OK) return err;
            #endif // FC_USE_RCOMP   
            dac = fcDacCode(FC, FC_BASE_FREQ, _data.level0, _data.level100);
            SETBIT1(flags,fOnOff);startCompressor=Uptime_s(); journal.jprintf(" %s ON\n",name);
        #else // DEMO
             // Боевая часть
            if((testMode == NORMAL || testMode == HARD_TEST) && (!get_present() || GETBIT(flags, fErrFC)))
                 return err = ErrorNumber(ErrorCatalog::Code::kFC_BLOCK);
            err=OK;
            if ((testMode==NORMAL)||(testMode==HARD_TEST))  //   Режим работа и хард тест, все включаем,
            {  
            #ifdef FC_USE_RCOMP   // Использовать отдельный провод для команды ход/стоп
                dac = fcDacCode(FC, FC_BASE_FREQ, _data.level0, _data.level100);
                analogWrite(pin, dac);
                if((err = HP.dRelay[RCOMP].set_ON()) != OK) {
                    dac = 0;
                    analogWrite(pin, dac);
                    return err;
                }
            #else               
                state=ERR_LINK_FC; err=ErrorNumber(ErrorCatalog::Code::kFC_CONFIG); SETBIT1(flags,fErrFC); HP.raise_Error(ErrorCatalog::Code::kFC_CONFIG, "OMRON");
            #endif    
            }
            SETBIT1(flags,fOnOff);startCompressor=Uptime_s(); journal.jprintf(" %s ON\n",name);
      #endif 
  #endif    
return err;
}

// Останавливает Omron и возвращает код результата.
// В аналоговом профиле сбрасывает код ЦАП, сохраняя уставку для пуска.
int8_t devOmronMX2::stop_FC()
{
err=OK;     
 #ifndef FC_ANALOG_CONTROL                                    // Не аналоговое управление
    ModbusResult exchange{};
      #ifdef DEMO
            #ifdef FC_USE_RCOMP   // Использовать отдельный провод для команды ход/стоп
               HP.dRelay[RCOMP].set_OFF();                // ПЛОХО через глобальную переменную
            #endif // FC_USE_RCOMP   
          if (err==OK) {SETBIT0(flags,fOnOff);startCompressor=0; journal.jprintf(" %s OFF\n",name);}
          else {state=ERR_LINK_FC; SETBIT1(flags,fErrFC); HP.raise_ModbusError(exchange, "OMRON");}               // генерация ошибки
      #else // не DEMO
          if (!get_present()) return err; // если инвертора нет выходим
          err=OK;   
          if ((testMode==NORMAL)||(testMode==HARD_TEST))      // Режим работа и хард тест, все включаем,
          {  
          #ifdef FC_USE_RCOMP   // Использовать отдельный провод для команды ход/стоп с проверкой выполнения
              HP.dRelay[RCOMP].set_OFF();            // ПЛОХО через глобальную переменную
               _delay(1000);                         // задержка на прохождение команды; _delay сам выбирает задержку: initFC зовёт stop_FC до старта планировщика
               state=read_0x03_16(MX2_STATE, &exchange); err = exchange.Number();        // 0:Начальное состояние, 2:Остановка 3:Вращение 4:Остановка с выбегом 5:Толчковый ход 6:Торможение  постоянным током 7:Выполнение  повторной попытки 8:Аварийное  отключение 9:Пониженное напряжение -1:Блокировка]
               stopStage = 1;                        // торможение занимает до FC_DEACCEL_TIME: остановку проверит get_readState
               stopTick = GetTickCount();
          #else                  // подать команду ход/стоп через Modbus
              err=write_0x05_bit(MX2_START, false, &exchange);   // Команда стоп
          #endif   
           }
          if (err==OK) {SETBIT0(flags,fOnOff);startCompressor=0; journal.jprintf(" %s OFF\n",name);}
          else {state=ERR_LINK_FC; SETBIT1(flags,fErrFC); HP.raise_ModbusError(exchange, "OMRON");}                          // генерация ошибки
      #endif
 #else  // FC_ANALOG_CONTROL
    dac = 0;
      #ifdef DEMO
            #ifdef FC_USE_RCOMP   // Использовать отдельный провод для команды ход/стоп
               HP.dRelay[RCOMP].set_OFF();                // ПЛОХО через глобальную переменную
            #endif // FC_USE_RCOMP   
            SETBIT0(flags,fOnOff);startCompressor=0; journal.jprintf(" %s OFF\n",name);
      #else // не DEMO
          if(get_present()) analogWrite(pin, 0);
          if ((testMode==NORMAL)||(testMode==HARD_TEST))      // Режим работа и хард тест, все включаем,
          {  
          #ifdef FC_USE_RCOMP   // Использовать отдельный провод для команды ход/стоп
              HP.dRelay[RCOMP].set_OFF();                    // ПЛОХО через глобальную переменную
          #else                  // подать команду ход/стоп через Modbus
              state=ERR_LINK_FC; err=ErrorNumber(ErrorCatalog::Code::kFC_CONFIG); SETBIT1(flags,fErrFC); HP.raise_Error(ErrorCatalog::Code::kFC_CONFIG, "OMRON");
          #endif   
           }
          SETBIT0(flags,fOnOff);startCompressor=0; journal.jprintf(" %s OFF\n",name);
      #endif 
 #endif // FC_ANALOG_CONTROL 
return err;
}

// Ищет ключ var в таблице числовых настроек Omron. При ret дописывает значение,
// иначе проверяет и сохраняет x. Возвращает −1 для неизвестного ключа, 0 при отказе и 1 при успехе.
int8_t devOmronMX2::settingFC(const char *var, char *ret, float x)
{
	// Маска формата и границ записи числового параметра.
	enum Format {
		SignedInt = 0,    // Целое со знаком.
		Int = 1,          // Беззнаковое целое.
		Float = 2,        // Знаковые сотые, вывод через _ftoa.
		UnsignedFloat = 3,// Беззнаковые сотые, вывод через _ftoa.
		Decimal = 4,      // Знаковые сотые, вывод через _dtoa.
		LowOpen = 8,      // Нижняя граница исключена.
		HighOpen = 16,    // Верхняя граница исключена.
	};
	// Строка описывает одно поле существующей структуры EEPROM.
	struct Setting {
		const char *key;   // Ключ API.
		uint8_t offset;   // Смещение 16-битного поля.
		int16_t minimum;  // Нижняя граница в единицах format.
		int16_t maximum;  // Верхняя граница в единицах format.
		uint8_t format;   // Формат ввода и вывода и, у Omron, признаки открытых границ.
	};
#define FC_SETTING(key, field, lo, hi, format) {fc_##key, offsetof(decltype(_data), field), lo, hi, format}
	// Масштаб, диапазон и формат вывода принадлежат конкретной модели.
	static const Setting settings[] = {
		FC_SETTING(UPTIME             , Uptime               ,      3,   600, Int | HighOpen),
		FC_SETTING(PID_STOP           , PidStop              ,     50,   100, Int),
		FC_SETTING(DT_COMP_TEMP       , dtCompTemp           ,    100,  2500, UnsignedFloat),
		FC_SETTING(PID_FREQ_STEP      , PidFreqStep          ,      0,   500, UnsignedFloat | LowOpen),
		FC_SETTING(START_FREQ         , startFreq            ,   2000, 12000, Float),
		FC_SETTING(START_FREQ_BOILER  , startFreqBoiler      ,   2000, 15000, Float),
		FC_SETTING(MIN_FREQ           , minFreq              ,   2000,  8000, Float),
		FC_SETTING(MIN_FREQ_COOL      , minFreqCool          ,   2000,  8000, Float),
		FC_SETTING(MIN_FREQ_BOILER    , minFreqBoiler        ,   2000,  8000, Float),
		FC_SETTING(MIN_FREQ_USER      , minFreqUser          ,   2000,  8000, Float),
		FC_SETTING(MAX_FREQ           , maxFreq              ,   4000, 24000, Float),
		FC_SETTING(MAX_FREQ_COOL      , maxFreqCool          ,   4000, 24000, Float),
		FC_SETTING(MAX_FREQ_BOILER    , maxFreqBoiler        ,   4000, 24000, Float),
		FC_SETTING(MAX_FREQ_USER      , maxFreqUser          ,   4000, 24000, Float),
		FC_SETTING(MAX_FREQ_GEN       , maxFreqGen           ,   4000, 24000, Decimal),
		FC_SETTING(STEP_FREQ          , stepFreq             ,     20,  1000, Float),
		FC_SETTING(STEP_FREQ_BOILER   , stepFreqBoiler       ,     20,  1000, Float),
		FC_SETTING(DT_TEMP            , dtTemp               ,      0,  1000, UnsignedFloat | LowOpen | HighOpen),
		FC_SETTING(DT_TEMP_BOILER     , dtTempBoiler         ,      0,  1000, UnsignedFloat | LowOpen | HighOpen),
#ifdef FC_ANALOG_CONTROL
		FC_SETTING(LEVEL0, level0, 0, 4096, SignedInt),
		FC_SETTING(LEVEL100, level100, 0, 4096, SignedInt),
#endif
	};
#undef FC_SETTING
	for(const auto &item : settings) {
		if(strcmp(var, item.key) != 0) continue;
		uint8_t *address = (uint8_t *)&_data + item.offset;
		const uint8_t format = item.format & 7;
		if(ret) {
			uint16_t raw;
			memcpy(&raw, address, sizeof(raw));
			const int value = format == Int || format == UnsignedFloat ? (int)raw : (int)(int16_t)raw;
			if(format == Float || format == UnsignedFloat) _ftoa(ret, (float)value / 100.0, 2);
			else if(format == Decimal) _dtoa(ret, value, 2);
			else _itoa(value, ret);
		} else {
			const bool scaled = format == Float || format == UnsignedFloat || format == Decimal;
			const double input = scaled ? (double)x * 100.0 : x;
			const bool low = item.format & LowOpen ? input > item.minimum : input >= item.minimum;
			const bool high = item.format & HighOpen ? input < item.maximum : input <= item.maximum;
			if(!low || !high) return 0;
			const int16_t value = scaled ? rd(x, 100) : (int16_t)x;
			memcpy(address, &value, sizeof(value));
		}
		return 1;
	}
	return -1;
}

// Принимает ключ var, дописывает его значение в ret.
// Неизвестный ключ дописывает маркер неверного параметра.
void devOmronMX2::get_paramFC(char *var,char *ret)
{
	if(settingFC(var, ret, 0) >= 0) return;
    if(strcmp(var,fc_ON_OFF)==0)                { if (GETBIT(flags,fOnOff))  strcat(ret,(char*)cOne);else  strcat(ret,(char*)cZero); } else
    if(strcmp(var,fc_INFO)==0)                  {
    	                                        #ifndef FC_ANALOG_CONTROL  
    	                                        get_infoFC(ret);
    	                                        #else
                                                 strcat(ret, "|Данные не доступны, работа через аналоговый вход|;") ;
                                                #endif              
    	                                        } else
    if(strcmp(var,fc_NAME)==0)                  {  strcat(ret,name);             } else
    if(strcmp(var,fc_NOTE)==0)                  {  strcat(ret,note);             } else
    if(strcmp(var,fc_PIN)==0)                   {  _itoa(pin,ret);     } else
    if(strcmp(var,fc_PRESENT)==0)               { if (GETBIT(flags,fFC))  strcat(ret,(char*)cOne);else  strcat(ret,(char*)cZero); } else
    if(strcmp(var,fc_STATE)==0)                 {  _itoa(state,ret);   } else
    if(strcmp(var,fc_FC)==0)                    {  _ftoa(ret,(float)FC/100.0,2); } else
    if(strcmp(var,fc_cFC)==0)                   {  _ftoa(ret,(float)freqFC/100.0,2); } else
    if(strcmp(var,fc_cPOWER)==0)                {  _ftoa(ret,(float)power/10.0,1); } else
    if(strcmp(var,fc_INFO1)==0)                 {  _ftoa(ret,(float)power/10.0,1); strcat(ret, " кВт"); } else
    if(strcmp(var,fc_cCURRENT)==0)              {  _ftoa(ret,(float)current/100.0,2); } else
    if(strcmp(var,fc_ANALOG)==0)                { // Флаг аналогового управления
		                                        #ifdef FC_ANALOG_CONTROL                                                    
		                                         strcat(ret,(char*)cOne);
		                                        #else
		                                         strcat(ret,(char*)cZero);
		                                        #endif
                                                } else
    if(strcmp(var,fc_DAC)==0)                   {  _itoa(dac,ret);          } else

    if(strcmp(var,fc_BLOCK)==0)                 { if (GETBIT(flags,fErrFC))  strcat(ret,(char*)cOne);else  strcat(ret,(char*)cZero); } else
    if(strcmp(var,fc_ERROR)==0)                 {  _itoa(err,ret);          } else
    if(strcmp(var,fc_MB_ERR)==0)        		{  _itoa(numErr, ret); } else
    if(strcmp(var,fc_FC_RETOIL_FREQ)==0)   		{ 	strcat(ret, "-"); } else
  	if(strcmp(var,fc_FC_TIME_READ)==0)   		{  _itoa(FC_TIME_READ, ret); } else
   		strcat(ret,(char*)cInvalid);
}
   


// Записывает параметр var или выполняет команду с аргументом x.
// Возвращает true при принятом значении; сотые преобразует округлением.
boolean devOmronMX2::set_paramFC(char *var, float x)
{
	const int8_t stored = settingFC(var, nullptr, x);
	if(stored >= 0) return stored != 0;
    if(strcmp(var,fc_ON_OFF)==0)                { return (x == 0 ? stop_FC() : start_FC()) == OK; } else
    if(strcmp(var,fc_FC)==0)                    { int16_t t = rd(x, 100); if((t>=_data.minFreqUser)&&(t<=_data.maxFreqUser)){set_target(t,true, _data.minFreqUser, _data.maxFreqUser); return true; }else return false; } else

    // Замок Modbus здесь не отдаётся: его никто не брал. Прежний веб брал его перед set_paramFC, нынешний
    // (WebApiGet.cpp, apiFcSet) - нет, и отдача чужого мьютекса из веб-задачи при транзакции ReadSensor
    // (приоритет 4) вызывает assert ядра и остановку контроллера.
    if(strcmp(var,fc_BLOCK)==0)                 {
                                                if (x==0) { SETBIT0(flags,fErrFC); note=(char*)noteFC_OK; }
                                                else      { SETBIT1(flags,fErrFC); note=(char*)noteFC_NO; }
                                                return true;            
                                                } else  


    return false;
}

	
 
// Получить информацию о инверторе, информация добавляется в buf
char * devOmronMX2::get_infoFC(char *buf)
{
#ifdef DEMO
  strcat(buf, "|DEMO, эмуляция инвертора|;");
  return buf;
#endif
  if(testMode != NORMAL && testMode != HARD_TEST) {
	  strcat(buf, "|TEST MODE|;");
	  return buf;
  }
#ifndef FC_ANALOG_CONTROL    // НЕ АНАЛОГОВОЕ УПРАВЛЕНИЕ
  if(!HP.dFC.get_present()) { strcat(buf,"|Данные не доступны (нет инвертора)|;"); return buf;}          // Инвертора нет в конфигурации
  if(HP.dFC.get_blockFC())  { strcat(buf,"|Данные не доступны (нет связи по Modbus, инвертор заблокирован)|;"); return buf;}  // Инвертор заблокирован
  int8_t i;  
       strcat(buf,"-|Состояние инвертора [0:Начальное состояние, 2:Остановка 3:Вращение 4:Остановка с выбегом 5:Толчковый ход 6:Торможение  постоянным током ");strcat(buf,"7:Выполнение  повторной попытки 8:Аварийное  отключение 9:Пониженное напряжение -1:Блокировка]|");_itoa(read_0x03_16(MX2_STATE),buf);strcat(buf,";");
       _delay(FC_DELAY_READ);
       strcat(buf,"d001|Контроль выходной частоты (Гц)|");_ftoa(buf,(float)read_0x03_32(MX2_CURRENT_FR)/100.0,2);strcat(buf,";");
       _delay(FC_DELAY_READ);
       strcat(buf,"d003|Контроль выходного тока (А)|");_ftoa(buf,(float)read_0x03_16(MX2_AMPERAGE)/100.0,2);strcat(buf,";");
       _delay(FC_DELAY_READ);
       strcat(buf,"d014|Контроль мощности (кВт)|");_ftoa(buf,(float)read_0x03_16(MX2_POWER)/10.0,1);strcat(buf,";");
       _delay(FC_DELAY_READ);
       strcat(buf,"d013|Контроль выходного напряжения (В)|");_ftoa(buf,(float)read_0x03_16(MX2_VOLTAGE)/10.0,1);strcat(buf,";");
       _delay(FC_DELAY_READ);
       strcat(buf,"d015|Контроль ватт-часов (кВт/ч)|");_ftoa(buf,(float)read_0x03_32(MX2_POWER_HOUR)/10.0,1);strcat(buf,";");
       _delay(FC_DELAY_READ);
       strcat(buf,"d016|Контроль времени наработки в режиме \"Ход\" (ч)|");_itoa(read_0x03_32(MX2_HOUR),buf);strcat(buf,";");
       _delay(FC_DELAY_READ);
       strcat(buf,"d017|Контроль времени наработки при включенном питании (ч)|");_itoa(read_0x03_32(MX2_HOUR1),buf);strcat(buf,";");
       _delay(FC_DELAY_READ);
       strcat(buf,"d018|Контроль температуры радиатора (°С)|");_ftoa(buf,(float)read_0x03_16(MX2_TEMP)/10.0,2);strcat(buf,";");
       _delay(FC_DELAY_READ);
       strcat(buf,"d102|Контроль напряжения  постоянного тока (В)|");_ftoa(buf,(float)read_0x03_16(MX2_VOLTAGE_DC)/10.0,1);strcat(buf,";");
       _delay(FC_DELAY_READ);
       strcat(buf,"d080|Счетчик аварийных отключений (Шт)|");_itoa(read_0x03_16(MX2_NUM_ERR),buf);strcat(buf,";");
       for(i=0;i<6;i++)  // Скан по ошибкам
          {
          strcat(buf,"d0");_itoa(81+i,buf);strcat(buf,"|Состояние в момент ошибки ");
          read_0x03_error(MX2_ERROR1+i*0x0a);
          // Формирование ответа в строке
          strcat(buf,"[F:");  _ftoa(buf,(float)error.MX2.fr/100.0,2);
          strcat(buf," I:");  _ftoa(buf,(float)error.MX2.cur/100.0,2);
          strcat(buf," V:");  _ftoa(buf,(float)error.MX2.vol/10.0,2);
          strcat(buf," T1:"); _itoa(error.MX2.time1,buf);
          strcat(buf," T2:"); _itoa(error.MX2.time2,buf);
          strcat(buf,"] Код ошибки:|");
          if(error.MX2.code<10) strcat(buf,"E0"); else strcat(buf,"E");
          _itoa(error.MX2.code,buf);strcat(buf,"."); _itoa(error.MX2.status,buf);
          strcat(buf,";");   
          }  
#endif          
return buf;                              
}          
// Сброс ошибок инвертора по Modbus
boolean devOmronMX2::reset_errorFC()
{
#ifdef DEMO
    return reset_FC();
#endif
#ifndef FC_ANALOG_CONTROL
    faultCount = UINT16_MAX;
    ModbusResult result{};
    write_0x06_16(MX2_INIT_DEF, 0x01, &result);
    if(result.Succeeded()) {
        _delay(FC_DELAY_READ);
        const int16_t mode = read_0x03_16(MX2_INIT_DEF, &result);
        if(result.Succeeded() && mode != 0x01) {
            err = ErrorNumber(ErrorCatalog::Code::kFC_RESET);
            HP.raise_Error(ErrorCatalog::Code::kFC_RESET, "OMRON");
            return false;
        }
        if(result.Succeeded()) write_0x06_16(MX2_INIT_RUN, 0x01, &result);
    }
    if(!result.Succeeded()) HP.raise_ModbusError(result, "OMRON");
    err = result.Number();
#endif
    return err == OK;
}

// Сбрасывает отказ Omron и подтверждает состояние привода. Возвращает true при успешном сбросе.
boolean devOmronMX2::reset_FC()
{
#ifdef DEMO
    SETBIT0(flags, fErrFC);
    get_readState();
    return true;
#endif
#ifndef FC_ANALOG_CONTROL
    faultCount = UINT16_MAX;
    auto result = retryExchange(__FUNCTION__, [] {
        return Modbus.writeSingleCoil(FC_MODBUS_ADR, MX2_RESET - 1, true);
    }, false, true);
    if(result.Succeeded()) {
        _delay(FC_DELAY_READ);
        uint16_t currentState;
        result = retryExchange(__FUNCTION__, [&] {
            return Modbus.readHoldingRegisters16(FC_MODBUS_ADR, MX2_STATE - 1, &currentState);
        }, false, true);
        if(result.Succeeded()) state = currentState;
    }
    if(!result.Succeeded()) HP.raise_ModbusError(result, "OMRON");
    else if(state == 8) {
        err = ErrorNumber(ErrorCatalog::Code::kFC_RESET);
        HP.raise_Error(ErrorCatalog::Code::kFC_RESET, "OMRON", {ErrorDetailKind::State, 8, 0});
        return false;
    }
    if(result.Succeeded()) SETBIT0(flags, fErrFC);
    err = result.Number();
#endif
    return err == OK;
}

// Функции общения по Modbus инвертора  Чтение регистров
#ifndef FC_ANALOG_CONTROL    // НЕ АНАЛОГОВОЕ УПРАВЛЕНИЕ
// Принимает операцию exchange и возвращает итог повтора. operation — имя для отладки.
// report включает оценку блокировки, allowBlocked допускает обмен с заблокированным приводом.
template<class Operation>
ModbusResult devOmronMX2::retryExchange(const char *operation, Operation exchange, bool report, bool allowBlocked)
{
    if(!get_present() || (!allowBlocked && GETBIT(flags, fErrFC)))
        return {ModbusKind::Unavailable, 0};
    ModbusResult result{};
    for(uint8_t i = 0; i < FC_NUM_READ; ++i) {
        result = exchange();
        if(result.Succeeded()) break;
        _delay(FC_DELAY_REPEAT);
        if(DBG_ON(DBG_FCW))
            journal.jprintf_time("%s: %s, тип %u, ответ 0x%02X, попытка %u/%u\n",
                                 name, operation, (unsigned)result.kind, (unsigned)result.raw, i + 1, FC_NUM_READ);
        ++numErr;
    }
    err = result.Number();
    if(report) check_blockFC(result);
    return result;
}

// Читает 16-битный регистр cmd с нумерацией от единицы. Возвращает значение или 0 при отказе, причина доступна через exchange, если он задан.
int16_t devOmronMX2::read_0x03_16(uint16_t cmd, ModbusResult *exchange)
{
    uint16_t value = 0;
    const auto result = retryExchange(__FUNCTION__, [&] { return Modbus.readHoldingRegisters16(FC_MODBUS_ADR, cmd - 1, &value); }, !exchange);
    if(exchange) *exchange = result;
    return value;
}

// Читает 32-битное значение с регистра cmd, нумерация от единицы. Возвращает значение или 0 при отказе и сохраняет исход в exchange, если он задан.
uint32_t devOmronMX2::read_0x03_32(uint16_t cmd, ModbusResult *exchange)
{
    uint32_t value = 0;
    const auto result = retryExchange(__FUNCTION__, [&] { return Modbus.readHoldingRegisters32(FC_MODBUS_ADR, cmd - 1, &value); }, !exchange);
    if(exchange) *exchange = result;
    return value;
}

// Читает историю отказа с регистра cmd в буфер инвертора. Возвращает числовой статус обмена.
int16_t devOmronMX2::read_0x03_error(uint16_t cmd)
{
    memset(error.inputBuf, 0, sizeof(error.inputBuf));
    const auto result = retryExchange(__FUNCTION__, [&] { return Modbus.readHoldingRegistersNN(FC_MODBUS_ADR, cmd - 1, 10, error.inputBuf); }, true);
    if(result.Succeeded()) {
        const uint16_t run = error.inputBuf[6], powerOn = error.inputBuf[8];
        error.inputBuf[6] = error.inputBuf[7]; error.inputBuf[7] = run;
        error.inputBuf[8] = error.inputBuf[9]; error.inputBuf[9] = powerOn;
    }
    return result.Number();
}

// Записывает enabled в бит cmd. Возвращает числовой статус и сохраняет исход в exchange, если он задан.
int8_t devOmronMX2::write_0x05_bit(uint16_t cmd, boolean enabled, ModbusResult *exchange)
{
    const auto result = retryExchange(__FUNCTION__, [&] { return Modbus.writeSingleCoil(FC_MODBUS_ADR, cmd - 1, enabled); }, !exchange);
    if(exchange) *exchange = result;
    return result.Number();
}

// Записывает 16-битное data в регистр cmd. Возвращает числовой статус и сохраняет исход в exchange, если он задан.
int8_t devOmronMX2::write_0x06_16(uint16_t cmd, uint16_t data, ModbusResult *exchange)
{
    const auto result = retryExchange(__FUNCTION__, [&] { return Modbus.writeHoldingRegisters16(FC_MODBUS_ADR, cmd - 1, data); }, !exchange);
    if(exchange) *exchange = result;
    return result.Number();
}

// Записывает 32-битное data начиная с регистра cmd. Возвращает числовой статус и сохраняет исход в exchange, если он задан.
int8_t devOmronMX2::write_0x10_32(uint16_t cmd, uint32_t data, ModbusResult *exchange)
{
    const auto result = retryExchange(__FUNCTION__, [&] { return Modbus.writeHoldingRegisters32(FC_MODBUS_ADR, cmd - 1, data); }, !exchange);
    if(exchange) *exchange = result;
    return result.Number();
}
#endif  // FC_ANALOG_CONTROL    // НЕ АНАЛОГОВОЕ УПРАВЛЕНИЕ

#endif // НЕ FC_VACON
