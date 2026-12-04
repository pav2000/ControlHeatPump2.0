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
 * Датчики температуры: отдельная единица трансляции.
 *
 * SensorTemp.h тянет Constant.h, а с ним Config.h, поэтому #ifdef SENSOR_IP,
 * #ifdef DEMO и #if T_NUMSAMLES разрешаются так же, как в главной единице
 * трансляции. Проверено сверкой размеров методов.
 */
#include "SensorTemp.h"
#include "../core/Settings.h"   // чтение старых форматов
#include "Hardware.h"      // rtcSAM3X8, addressToHex
#include "../core/HeatPump.h"      // HP и единый аварийный путь raise_Error
#include "../log/Journal.h"       // journal
#include "../core/Rtos.h"          // _delay, замки шин
#include "BusOneWire.h"            // OW_scanTable
#include "SensorPick.h"            // выбор значения с удалённым датчиком
// ---------------------------------------------------------------------------
// ---- Цифровые датчики температуры ----
 // Инициализация на входе номер датчика
void sensorTemp::initTemp(int sensor)
    { 
      err=OK;                                  // ошибка датчика (работа)
      numErrorRead=0;                          // Ошибок нет
      sumErrorRead=0;                          // ошибок нет
      cfg.number = sensor;
      minTemp=TempSetup[sensor].min;                 // минимальная разрешенная температура
      maxTemp=TempSetup[sensor].max;                 // максимальная разрешенная температура
      cfg.errTemp=TempSetup[sensor].err;                 // статическая ошибка датчика
      cfg.testTemp=TempSetup[sensor].test;               // Значение при тестировании
      lastTemp=STARTTEMP;                      // последняя считанная температура с датчика по умолчанию абсолютный ноль
      Temp=0;                                  // температура датчика (обработанная)
      flags=0x00;                              // Сбросить все флаги

      if(TempSetup[sensor].cfg_flags & 1) SETBIT1(flags, fPresent); // наличие датчика в текушей конфигурации
      memset(cfg.address, 0, sizeof(cfg.address));	   // обнуление адрес датчика
      busOneWire = NULL;
      testMode = NORMAL;                         // Значение режима тестирования
#if T_NUMSAMLES > 1
      memset(t, 0, sizeof(t));	   			   // обнуление буфера значений
      sum=0;
      last=0;
#endif
      nGap=0;                                  // Счечик "разорванных" данных  - требуется для фильтрации помехи
      note=(char*)TempSetup[sensor].note;            // присвоить наименование датчика
      name=(char*)TempSetup[sensor].name;            // присвоить имя датчика

     // Удаленные устройства  #ifdef SENSOR_IP
     #ifdef SENSOR_IP
      devIP=NULL;                             // Ссылка на привязаный датчик (класс) если NULL привявязки нет
     #endif
 }


// Потеря и возвращение привязанного удалённого датчика: по одной строке в журнал. ТН не останавливается (С-5): значение
// выбирает Sensor_Pick, а вернувшийся датчик снова используется сам, потому что свежесть считается от последнего пакета.
void sensorTemp::WatchIP()
{
#ifdef SENSOR_IP
	bool linked = devIP && devIP->get_fUse() && devIP->get_link() > -1;
	bool lost = GETBIT(flags, fIpLost);
	uint8_t e = Sensor_IpEdge(&lost, linked, linked && devIP->get_got(), linked && devIP->get_update() <= UPDATE_IP);
	if(e == SIE_NONE) return;
	if(lost) SETBIT1(flags, fIpLost); else SETBIT0(flags, fIpLost);
	if(e == SIE_LOST) HP.log_Event(ErrorCatalog::Code::kTEMP_READ, name, {},
	                              GETBIT(flags, fAddress) ? "Нет IP-данных, используется проводной датчик" :
	                                                       "Нет IP-данных, используется последнее значение");
	else HP.log_Event("TEMP", name, "Данные IP-датчика восстановлены");
#endif
}

// Читает температуру и возвращает код ошибки.
// freshLocal, если передан, отмечает принятый проводной отсчёт или подставной отсчёт стенда.
int8_t sensorTemp::Read(bool *freshLocal)
{  
	if(freshLocal) *freshLocal = false;
	bool accepted = false;
	if(!(GETBIT(flags, fPresent))) return OK;          // датчик запрещен в конфигурации ничего не делаем
	WatchIP();                                         // потеря и возвращение удалённого датчика - в журнал; ТН при этом не останавливается
	if(testMode!=NORMAL) lastTemp=cfg.testTemp;             // В режиме теста присвоить значение теста
	else {                                              // Чтение датчиков
#ifdef DEMO
		if (strcmp(name,"TBOILER")==0) lastTemp=3000;       // В демо бойлер всегда 30 градусов: ниже порога догрева ТЭНом (TEMPR), иначе ТН ГВС не греет
		else lastTemp=random(101,1190);                     // В демо режиме генерим значения
#else   // чтение датчика
		if(!(GETBIT(flags,fAddress))) { // Адрес не установлен
			if(cfg.number == TCOMP) { // эти датчики должны быть привязаны
				err = ErrorNumber(ErrorCatalog::Code::kSENSOR_MISSING);
				HP.raise_Error(ErrorCatalog::Code::kSENSOR_MISSING, name);
				return err;
			} else if(cfg.number == TIN) return OK; // Этот может получать значения от других датчиков
			else {
				lastTemp = cfg.testTemp; // Если датчик не привязан, то присвоить значение теста
				if(!GETBIT(flags, fWarnNoAddr)) {   // один раз на датчик: прежде подмена шла молча
					SETBIT1(flags, fWarnNoAddr);
					HP.log_Event(ErrorCatalog::Code::kSENSOR_MISSING, name, {}, "Нет адреса, используется тестовое значение");
				}
			}
		} else {
			{
				int16_t ttemp;
				const auto result = busOneWire->Read(cfg.address, ttemp);
				const auto status = result.status;
				const bool partial = status == OneWireStatus::Partial;
				const bool crc = status == OneWireStatus::Crc;
				if(status != OneWireStatus::Ok) {
					sumErrorRead++;
					const auto code = crc || partial || status == OneWireStatus::Transfer ||
					                  status == OneWireStatus::NoPresence ? ErrorCatalog::Code::kTEMP_READ : ErrorCatalog::Code::kTEMP_BUS;
					err = ErrorNumber(code);
					if(!((crc || partial) && get_setup_flag(fTEMP_ignory_CRC))) {
						if(!get_setup_flag(fTEMP_dont_log_errors)) {
							journal.jprintf_time("%s: Error ", name);
							if(crc || partial || result.raw == OW_RAW_BADDATA) { // Температурные байты получены.
								journal.jprintf("%s (%d). t=%.2d, prev=%.2d\n", crc ? "CRC" : partial ? "partial read" : "bad data", result.raw, ttemp, lastTemp);
							} else if(status == OneWireStatus::Transfer) journal.jprintf("read (%d)\n", result.raw);   // код драйвера обмена
							else journal.jprintf("%s (%d)\n", status == OneWireStatus::NoPresence ? "RESET" : "read", (int)status);
						}
						if(++numErrorRead == 0) numErrorRead--;
						if(numErrorRead > NUM_READ_TEMP_ERR && !get_setup_flag(fTEMP_ignory_errors)) { // Слишком много ошибок чтения подряд - ошибка!
							const char *meaning = status == OneWireStatus::Crc ? "Неверная CRC датчика" : nullptr;
							HP.raise_Error(code, name, {ErrorDetailKind::Local, static_cast<uint16_t>(status), 0}, meaning);
						}
						return err;
					}
				}
				numErrorRead = 0; // Сброс счетчика ошибок
				// Защита от скачков
				if ((lastTemp==STARTTEMP)||(abs(lastTemp-ttemp) < (get_setup_flag(fTEMP_ignory_CRC) ? GAP_TEMP_VAL_CRC : GAP_TEMP_VAL))) {
					lastTemp=ttemp; nGap=0; // Первая итерация или нет скачка Штатная ситуация
				} else { // Данные сильно отличаются от предыдущих "СКАЧОК"
				   nGap++;
				   if (nGap > (get_setup_flag(fTEMP_ignory_CRC) ? GAP_NUMBER_CRC : GAP_NUMBER)) { // Больше максимальной длительности данные используем, счетчик сбрасываем
					   nGap = 0;
					   lastTemp = ttemp;
				   }
				   if(nGap == 0 || !get_setup_flag(fTEMP_dont_log_errors))
					   journal.jprintf_time("GAP %s t=%.2d, %s\n", name, ttemp, nGap == 0 ? "accept" : "skip");
				}
				accepted = status == OneWireStatus::Ok && nGap == 0 && lastTemp != STARTTEMP;
			}
		}
#endif
	}

	// Усреднение значений. Поправку датчика применяем к готовому отсчёту.
	int16_t measured = lastTemp;
#if T_NUMSAMLES > 1
	sum += lastTemp - t[last];
	t[last] = lastTemp;
	if(last == T_NUMSAMLES - 1) {
		last = 0;
		SETBIT1(flags, fFull);
	} else ++last;
	measured = sum / (GETBIT(flags, fFull) ? T_NUMSAMLES : last);
#endif
	Temp = measured + cfg.errTemp;

	// Проверка на ошибки именно здесь обрабатывются ошибки и передаются на верх
	if(Temp<minTemp) { err = ErrorNumber(ErrorCatalog::Code::kTEMP_MIN); HP.raise_Error(ErrorCatalog::Code::kTEMP_MIN, name); return err; }
	const int16_t limit = maxTemp;
	if(cfg.number == TBOILER) {
#ifdef DEMO
		HP.observeBoilerTemperature(Temp, limit, true);
#else
		HP.observeBoilerTemperature(Temp, limit, accepted);
#endif
	}
	if(Temp>limit) { err = ErrorNumber(ErrorCatalog::Code::kTEMP_MAX); HP.raise_Error(ErrorCatalog::Code::kTEMP_MAX, name); return err; }
#ifdef DEMO
	accepted = testMode != NORMAL;
#endif
	if(freshLocal) *freshLocal = accepted;
	// дошли до сюда значит ошибок нет
	return (err = OK);                                        // Новый цикл новые ошибки!! СБРОС ОШИБКИ
}

// Принимает принятие/результат чтения и формирует строгую температуру контура.
// Возвращает значение, качество и возраст IP; прежние get_Temp и защиту ГВС не меняет.
CircuitTemperature sensorTemp::circuitTemperature(bool accepted, bool readOK)
{
    bool simulated = testMode != NORMAL;
#ifdef DEMO
    simulated = true;
#endif
    SensorPickIn in = {};
    in.has_wire = get_fAddress();
    in.wire = Temp;
#ifdef SENSOR_IP
    if(devIP) {
        in.linked = devIP->get_fUse() && devIP->get_link() > -1;
        in.got = devIP->get_got();
        in.fresh = devIP->get_update() <= UPDATE_IP;
        in.avg = devIP->get_fRule();
        in.ip = devIP->get_Temp();
    }
#endif
    CircuitTemperature t = CircuitPick(in, get_present(), accepted || (simulated && readOK), simulated);
    // IP может быть пригоден при ошибке провода; диапазон проверяем у выбранного
    // значения независимо от того, как старый код регистрирует ошибки провода.
    t.valid = t.valid && t.value >= minTemp && t.value <= maxTemp && t.value != STARTTEMP;
    t.ever = t.valid;
#ifdef SENSOR_IP
    if(devIP && (t.source == CS_IP || t.source == CS_AVERAGE || t.source == CS_HELD))
        t.sourceAgeSeconds = devIP->get_update();
#endif
    return t;
}

// установить значение систематической ошибки датчика диапазон +-MAX_TEMP_ERR не более
int8_t sensorTemp::set_errTemp(int16_t t)     
{
  if (abs(t)<MAX_TEMP_ERR) { cfg.errTemp=t; return OK;} else return WARNING_VALUE;
}

// Получить значение температуры датчика (n.nn) с учетом удаленных датчиков!!! - это то что используется в работе ТН
int16_t sensorTemp::get_Temp()            
{
 #ifdef SENSOR_IP                                       // используется удаленные датчики
 if (!(GETBIT(flags,fPresent))) return 0;               // проводной датчик запрещен в конфигурации ничего не делаем
 if( devIP && (devIP->get_fUse())&&(devIP->get_link()>-1))       // Удаленный датчик привязан к данному проводному датчику надо использовать
   {
    SensorPickIn in;                                    // выбор значения - чистая функция (SensorPick.h): свежий IP, откат на провод,
    in.linked = true;                                   // а без провода - последнее показание IP, а не 0 и не тестовое значение
    in.got = devIP->get_got();
    in.fresh = devIP->get_update() <= UPDATE_IP;
    in.has_wire = GETBIT(flags, fAddress);
    in.avg = devIP->get_fRule();
    in.wire = Temp;
    in.ip = devIP->get_Temp();
    return Sensor_Pick(in, NULL);
   }
  else return Temp;                                     // датчик не привязан
 #else                                                  // При отсутствии удалённых датчиков сразу выводим проводной датчик
   return Temp;
 #endif
}

// Получить значение температуры ПРОВОДНОГО датчика
int16_t sensorTemp::get_rawTemp()
{
	return Temp;
}

// Установить значение температуры датчика в режиме теста
int8_t sensorTemp::set_testTemp(int16_t t)            
{
 if((t>=minTemp)&&(t<=maxTemp)) { cfg.testTemp=t; return OK;} else return WARNING_VALUE;
}

// Шина
uint8_t sensorTemp::get_bus()
{
	return cfg.setup_flags & fDS2482_bus_mask;
}

void sensorTemp::set_onewire_bus_type()
{
	// Привязка шины к датчику
	if(get_bus() == 0) busOneWire = &OneWireBus;	// 1 шина
}

// Установить адрес на шине датчика, bus
void sensorTemp::set_address(byte *addr, byte bus)
{
	uint8_t i;
	err = OK;
	cfg.setup_flags &= ~fDS2482_bus_mask;
	if(addr == NULL) // сброс адреса
	{
		memset(cfg.address, 0, sizeof(cfg.address));	   // обнуление адрес датчика
		SETBIT0(flags, fAddress);                  // Поставить флаг, что адрес не установлен
		return;
	}
	for(i = 0; i < sizeof(cfg.address); i++) cfg.address[i] = addr[i];   // Скопировать адрес
	cfg.setup_flags |= bus & fDS2482_bus_mask;
	after_load();
}
    
// Считать настройки из eeprom i2c на входе адрес с какого, на выходе конечный адрес, если число меньше 0 это код ошибки
void sensorTemp::after_load()
{
	if(cfg.address[0] || cfg.address[1]) // Если адрес не пустой то Установить адрес датчика
	{
		SETBIT1(flags, fAddress);  // Поставить флаг что адрес установлен
		set_onewire_bus_type();
	}
}

// Возвращает 1, если превышен предел ошибок
int8_t sensorTemp::inc_error(void)
{
	if(++numErrorRead == 0) numErrorRead--;
	return numErrorRead > NUM_READ_TEMP_ERR;
}

int8_t sensorTemp::get_radio_received_idx()
{
	return -1;
}


// ---- Удаленные датчики температуры ----
#ifdef SENSOR_IP
// Инициализация датчика
void sensorIP::initIP(uint8_t sensor)
{
    cfg.number = sensor;
	Temp=-12345;                 // Последние показания датчика
    num=-1;                      // Номер датчика, по нему осуществляется идентификация датачика о 0 до MAX_SENSOR_IP-1
    RSSI=-321;                   // Уровень сигнала датчика (-дБ)
    VCC=0;                       // Уровень напряжениея питания датчика (мВ)
    count=0;                     // Кольцевой счетчик пакетов с момента включения контрола
    stime=0;                     // Время получения последнего пакета
    got=false;                   // пакетов ещё не было
    cfg.flags=0;                     // флаги
    cfg.link=-1;                     // датчик не привязан
}

// Запомнить данные (обновление данных)
boolean sensorIP::set_DataIP(int16_t a,int16_t b,int16_t c,int16_t d,uint32_t e, IPAddress f)
{
num=a;                         // Номер датчика -1  датчик отсутсвует
Temp=b;                        // Последние показания датчика
RSSI=c;                        // Уровень сигнала датчика (-дБ)
VCC=d;                         // Уровень напряжениея питания датчика (мВ)
count=e;                       // Кольцевой счетчик пакетов с момента включения контрола
stime=Uptime_s();    // Время получения последнего пакета
got=true;
ip=f;   
return true;      
}

void sensorIP::after_load()
{
	if((cfg.link<-1)||(cfg.link >= TNUMBER)) { cfg.link=-1; num=-1; }    // если бредовое значение привязки отвязываем датчик
}

#endif
