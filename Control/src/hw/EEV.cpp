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

#include "EEV.h"

// Алгоритм «Гибрид» регулирования перегрева ЭРВ. Правило и единицы - в EEV.h. Модуль ничего не знает ни о HP,
// ни об Arduino: тест и симулятор линкуются с этим файлом без заглушек.

// Деление с округлением к ближайшему (половина - от нуля); b > 0
static int64_t div_round(int64_t a, int64_t b)
{
	return a >= 0 ? (a + b / 2) / b : -((-a + b / 2) / b);
}

static int32_t limit(int64_t v, int32_t lim)
{
	return v > lim ? lim : v < -lim ? -lim : (int32_t) v;
}

void eevhyb_reset(EevHybridState *st, const EevHybridParams *p, int16_t overheat100, int16_t freq100)
{
	st->acc1000 = 0;
	st->sPrev100 = (int32_t) overheat100 - p->target100;
	st->fPrev100 = freq100;
}

int16_t eevhyb_step(EevHybridState *st, const EevHybridParams *p, int16_t overheat100, int16_t freq100, int16_t x, uint32_t secSinceStart, int32_t *requested, int16_t overheat2_100)
{
	const int32_t stepMax = p->stepMax > 0 ? p->stepMax : EEVHYB_STEP_MAX_DEFAULT;
	const int32_t ffMax = p->ffMax > 0 ? p->ffMax : 0;
	const int32_t Ti = p->Ti < 1 ? 1 : p->Ti;
	const int32_t s100 = (int32_t) overheat100 - p->target100;			// >0: перегрев выше цели, вентиль открывать
	const int32_t ds100 = s100 - st->sPrev100;

	// Скоростной ПИ: Kc * (ds + период/Ti * s) шагов, в тысячных: Kc100/100 * (.../100) * 1000 = Kc100 * (...) / 10
	int32_t dx = limit(div_round((int64_t) p->Kc100 * ((int64_t) ds100 * Ti + (int64_t) p->period * s100), (int64_t) Ti * 10), stepMax * 1000);

	// Прямая подача вслед за частотой: kff * x * (f/f_пред - 1), в тысячных: kff100/100 * x * (f - f_пред)/f_пред * 1000
	if(p->kff100 > 0 && ffMax > 0 && st->fPrev100 > EEVHYB_FREQ_MIN && freq100 > EEVHYB_FREQ_MIN)
		dx += limit(div_round((int64_t) p->kff100 * x * ((int32_t) freq100 - st->fPrev100) * 10, st->fPrev100), ffMax * 1000);

	// Защита от залива: худший из двух перегревов. OH2 - перегрев на входе компрессора: он показывает, что
	// к компрессору идёт насыщенный газ (жидкость), даже когда испаритель «в норме» (OH 1-2 K). У OH2 своя,
	// более короткая задержка: жидкость появляется в первые полминуты, а OH на старте проседает из-за
	// перетока, и защита по нему должна молчать, пока провал не уляжется.
	int16_t  oh    = overheat100;
	uint32_t delay = p->protDelay;
	if(overheat2_100 < oh) { oh = overheat2_100; delay = p->protDelay2; }
	if(p->ohMin100 > 0 && oh < p->ohMin100 && secSinceStart >= delay)
		dx -= 1000 + 20 * ((int32_t) p->ohMin100 - oh);

	dx = limit(dx, (stepMax + ffMax + 5) * 1000);						// итог за период ограничен, что бы ни пришло в настройках

	st->acc1000 += dx;
	const int32_t step = st->acc1000 / 1000;							// усечение к нулю: дробная часть остаётся в накопителе
	st->acc1000 -= step * 1000;
	st->sPrev100 = s100;
	st->fPrev100 = freq100;

	if(p->maxSteps < p->minSteps) { if(requested) *requested = x; return x; }
	int32_t n = (int32_t) x + step;
	if(requested) *requested = n;
	return (int16_t) (n < p->minSteps ? p->minSteps : n > p->maxSteps ? p->maxSteps : n);
}

// ---------------------------------------------------------------------------
// Настройки гибрида и стартовая позиция по частоте
// ---------------------------------------------------------------------------
static int32_t scaled(int32_t base, int16_t maxSteps, int32_t lo, int32_t hi)
{
	int32_t v = (base * maxSteps + 240) / 480;					// округление к ближайшему
	return v < lo ? lo : v > hi ? hi : v;
}

void eevhyb_default_cfg(EevHybCfg *c, int16_t maxSteps)
{
	if(maxSteps <= 0) maxSteps = 480;
	c->Kc100 = (int16_t) scaled(300, maxSteps, 10, 1000);
	c->Ti = 75;
	c->ohMin100 = 100;
	c->kff100 = 100;
	c->ffMax = (int16_t) scaled(40, maxSteps, 1, 200);
	c->sphz100 = (int16_t) scaled(220, maxSteps, 1, 3000);
	c->sphzb100 = (int16_t) scaled(180, maxSteps, 1, 3000);
}

int16_t eevhyb_start_pos(int16_t sphz100, int16_t freq100, int16_t minSteps, int16_t maxSteps)
{
	if(maxSteps < minSteps) return minSteps;
	int32_t v = (int32_t) ((div_round((int64_t) sphz100 * freq100, 10000)));
	return (int16_t) (v < minSteps ? minSteps : v > maxSteps ? maxSteps : v);
}

uint16_t eevhyb_migrate_flags(uint8_t savedVer, uint16_t flags)
{
	if(savedVer >= EEV_SETTINGS_VER_HYBRID) return flags;
	return flags & ~((1u << EEV_FLAGBIT_DIRECT_OLD) | (1u << EEV_FLAGBIT_HYBRID) | (1u << EEV_FLAGBIT_STARTFREQ));
}

bool eevhyb_cfg_needs_defaults(uint8_t savedVer)
{
	return savedVer < EEV_SETTINGS_VER_HYBRID;
}

/*
 * Электронно-регулируемый вентиль: единственный экземпляр devEEV. Пуск и
 * обнуление, расчёт перегрева и ПИД, коррекция, веб-параметры.
 *
 * Код devEEV включается только с EEV_DEF; чистые расчёты выше
 * также используются тестами и преобразованием настроек. Датчики и реле - в Sensors.cpp, шина Modbus - в Modbus.cpp, плата - в
 * Board.cpp.
 *
 * Hardware.h тянет Constant.h, а с ним Config.h, поэтому условия
 * конфигурации разрешаются так же, как в главной единице трансляции.
 * Проверено сверкой размеров методов.
 */
#include "Hardware.h"     // devEEV, stepperEEV
#include "../core/HeatPump.h"     // HP, PressToTemp, updatePID
#include "../core/OverheatCalc.h" // чистый расчёт перегрева, см. заголовок
#include "../net/ParamRegistry.h"

// ---------------------------------------------------------------------------
// ---- ЭРВ ТОЛЬКО ОДНА ШТУКА ВСЕГДА (не массив) ----
 #ifdef EEV_DEF     
// Положение ЭРВ по температурам испарителя и конденсатора. Вызывающий один -
// devEEV::Update, внутри этого же #ifdef: без ЭРВ функция не нужна вовсе.
// Проверка R4WAY обязана быть здесь: Config.h виден этой единице трансляции,
// а в Freon.cpp такой #ifdef молча отключал охлаждение.
int16_t TempToEEV(int16_t teva, int16_t tcon)
{
#ifdef R4WAY
	return Freon_TempToEEV(teva, tcon, HP.is_heating());
#else
	return Freon_TempToEEV(teva, tcon, true);   // без клапана всегда нагрев
#endif
}

const char *noteEEV = {"Электронно регулируемый вентиль" };// Описание
const char *nameEEV = {"EEV"} ;  //  Имя
// Инициализация ЭРВ
void devEEV::initEEV()
{
	simulatedPosition = -1;                 // в SAFE_TEST ещё нет известной позиции
	err = OK;                               // Ошибок нет
	Resume(); 			                // Обнулить рабочие переменные
	testMode = NORMAL;                      // Значение режима тестирования

	// Установка настроек по умолчанию (структура данных _data)
	_data.tOverheat = DEFAULT_OVERHEAT;                 // Перегрев ЦЕЛЬ (сотые градуса)
	_data.pid_time = DEFAULT_EEV_TIME;                  // Постоянная интегрирования времени в секундах ЭРВ СЕКУНДЫ
	_data.pid.Kp = -DEFAULT_EEV_Kp * 10;               // ПИД Коэф пропорц, в тысячных
	_data.pid.Ki = -DEFAULT_EEV_Ki * 10;               // ПИД Коэф интегр.,  в тысячных
	_data.pid.Kd = -DEFAULT_EEV_Kd * 10;               // ПИД Коэф дифф., в тысячных
	_data.Correction = 0; // 0.855 ПЕРЕДЕЛАНО  зона не чувствительности перегрева в "плюсе" в этой зоне на каждом шаге эрв закрывается на 1 шаг
	_data.manualStep = (EEV_STEPS - _data.minSteps) / 2 + _data.minSteps; // Число шагов открытия ЭРВ для правила работы ЭРВ «Manual» - половина диапазона ЭРВ
	_data.ruleEEV = DEFAULT_RULE_EEV;                   // правило работы ЭРВ
#ifdef DEF_OHCor_OverHeatStart						 // Корректировка перегрева
	_data.OHCor_Delay = DEF_OHCor_Delay;			     // Задержка после старта компрессора, сек
	_data.OHCor_TDIS_TCON = DEF_OHCor_TDIS_TCON;		 // Температура нагнетания - конденсации при 30С и 0 конденсации
	_data.OverheatMin = DEF_OHCor_OverHeatMin;		     // Минимальный перегрев (сотые градуса)
	_data.OverheatMax = DEF_OHCor_OverHeatMax;		     // Максимальный перегрев (сотые градуса)
	_data.OverHeatStart = DEF_OHCor_OverHeatStart; 	 // Начальный перегрев (сотые градуса)
	_data.OHCor_Period = DEF_OHCor_Period;
#endif
	_data.speedEEV = DEFAULT_SPEED_EEV;                 // Скорость шагового двигателя ЭРВ (импульсы в сек.)
	_data.preStartPos = DEFAULT_PRE_START_POS;     // ПУСКОВАЯ позиция ЭРВ (ТО что при старте компрессора ПРИ РАСКРУТКЕ)
	_data.StartPos = DEFAULT_START_POS; // СТАРТОВАЯ позиция ЭРВ после раскрутки компрессора т.е. ПОЗИЦИЯ С КОТОРОЙ НАЧИНАЕТСЯ РАБОТА проходит DelayStartPos сек
	_data.minSteps = EEV_CLOSE_STEP;                    // Минимальное число шагов открытия ЭРВ
	_data.maxSteps = EEV_STEPS;                         // Максимальное число шагов ЭРВ (диапазон)
	_data.pid_max = 45;
	_data.PosAtHighTemp = 0;
	_data.pid_zone = 70;
	_data._reserved2 = 0;
	_data._reserved3 = 0;
	hybDefaults();                                      // Гибрид и старт по частоте: умолчания (выключены, флаги ниже)

	// ЭРВ Времена и задержки
	_data.delayOnPid = DEFAULT_DELAY_ON_PID; // Задержка начала регулирования после включения компрессора (сек). Первый такт - после DOP и завершения движения ЭРВ
	_data.delayOn = DEFAULT_DELAY_ON; // Задержка между открытием (для старта) ЭРВ и включением компрессора, для выравнивания давлений (сек). Если ЭРВ закрывлось при остановке
	_data.DelayStartPos = DEFAULT_DELAY_START_POS; // Время после старта компрессора когда EEV выходит на стартовую позицию - облегчение пуска вначале ЭРВ
	_data.delayOff = DEFAULT_DELAY_OFF; // Задержка закрытия EEV после выключения насосов (сек). Время от команды стоп компрессора до закрытия ЭРВ = delayOffPump+delayOff
	_data.flags = 0x00;                                  // флаги ЭРВ,
#ifdef EEV_DEF
	SETBIT1(_data.flags, fPresent);                      // наличие ЭРВ в текушей конфигурации
#endif
	if(DEFAULT_HOLD_MOTOR) SETBIT1(_data.flags, fHoldMotor);
	SETBIT0(_data.flags, fCorrectOverHeat);              // Включен режим корректировки перегрева
	SETBIT1(_data.flags, fOneSeekZero);            //  Флаг однократного поиска "0" ЭРВ (только при первом включении ТН)
	SETBIT0(_data.flags, fEevClose);                     // Флаг закрытие ЭРВ при выключении компрессора
	SETBIT0(_data.flags, fLightStart); // флаг Облегчение старта компрессора   приоткрытие ЭРВ в момент пуска компрессора
	SETBIT1(_data.flags, fStartFlagPos);                 // флаг Всегда начинать работу ЭРВ со стратовой позици
	SETBIT1(_data.flags, fEEV_StartPosByTemp);

	name = (char*) nameEEV;                  // Присвоить имя
	note = (char*) noteEEV;                  // Присвоить описание

	InitStepper();
}

// Инициализация шагового двигателя ЭРВ   ВАЖНО ПРАВИЛЬНОЕ ПОДКЛЮЧЕНИЕ!!!
// Рабочие комбинации для подключения шаговика на 5 вольт 28BYJ-48
// So in the end, four entries worked: (8,10,11,9), (9,11,8,10), (10,8,9,11), and (11,9,10,8).
// http://www.utopiamechanicus.com/article/arduino-stepper-motor-setup-troubleshooting/
// Подключение двигателя 28BYJ-48. Драйвер ULN-2003 схема (8,10,11,9)
// http://42bots.com/tutorials/28byj-48-stepper-motor-with-uln2003-driver-and-arduino-uno/
// ---- ШАГОВИК на 5 вольт 28BYJ-48 5V ----
// нога 1 синий       - В
// нога 2 фиолетовый  + А
// нога 3 желтый      + В
// нога 4 оранжевый   - А
// нога 5 красный     + общий
// ---- ЭРВ 12 вольт ----
// нога 1 оранжевый  + А
// нога 2 красный    + В
// нога 3 желтый     - А
// нога 4 черный     - В
// нога 5 синий      + общий
// ---- Распиновка LM9333 ----
// D24     нога 1
// D26     нога 2
// D25     нога 3
// D27     нога 4
// ---- Распиновка ULN2003 ----
// D24     нога 1
// D25     нога 2
// D26     нога 3
// D27     нога 4
// Инициализация библиотеки порядок указания фаз в функции initStepMotor +A +B -A -B
void devEEV::InitStepper(void)
{
#ifdef DEMO
    stepperEEV.initStepMotor(_data.maxSteps, PIN_EEV3_D26,PIN_EEV2_D25,PIN_EEV4_D27,PIN_EEV1_D24, EEV_PHASE, EEV_DRV_INVERT);          // для тестирования  на шаговике 5 вольт вроде работает
#else  
    #ifdef DRV_EEV_L9333                                                                          // использование драйвера L9333
      #ifdef  EEV_INVERT                                                                          // Признак инвертирования движения ЭРВ
         stepperEEV.initStepMotor(_data.maxSteps,PIN_EEV4_D27,PIN_EEV2_D25,PIN_EEV3_D26,PIN_EEV1_D24, EEV_PHASE, EEV_DRV_INVERT);    // на 8 фазном работает 480 шагов обратное подключение
      #else
         stepperEEV.initStepMotor(_data.maxSteps,PIN_EEV1_D24,PIN_EEV3_D26,PIN_EEV2_D25,PIN_EEV4_D27, EEV_PHASE, EEV_DRV_INVERT);    // на 8 фазном работает 480 шагов прямое подключение
      #endif
    #else    
      #ifdef  EEV_INVERT                                                                          // Признак инвертирования движения ЭРВ
         stepperEEV.initStepMotor(_data.maxSteps,PIN_EEV4_D27,PIN_EEV3_D26,PIN_EEV2_D25,PIN_EEV1_D24, EEV_PHASE, EEV_DRV_INVERT);    // на 8 фазном работает 480 шагов обратное подключение
      #else
         stepperEEV.initStepMotor(_data.maxSteps,PIN_EEV1_D24,PIN_EEV2_D25,PIN_EEV3_D26,PIN_EEV4_D27, EEV_PHASE, EEV_DRV_INVERT);    // на 8 фазном работает 480 шагов прямое подключение
      #endif
    #endif  // DRV_EEV_L9333
#endif // DEMO   
    stepperEEV.setSpeed(_data.speedEEV);   // Установить скорость движения
}

void devEEV::after_load(void)
{
	legacy_eev_flags(HP.Option.ver, &_data.flags, &_data.OHCor_TDIS_TCON_MAX);
	_data.flags = eevhyb_migrate_flags(HP.Option.ver, _data.flags);        // версия ниже 151: бит 10 (прежнее прямое управление) и биты 11-12 сброшены
	if(eevhyb_cfg_needs_defaults(HP.Option.ver)) {                         // в старых файлах на месте полей гибрида лежали поля прямого управления
		hybDefaults();
		_data._reserved2 = 0;
		_data._reserved3 = 0;
	}
#ifdef EEV_DEF
	SETBIT1(_data.flags,fPresent);                      // наличие ЭРВ в текушей конфигурации
#else
	SETBIT0(_data.flags,fPresent);                      // отсутствие ЭРВ в текушей конфигурации
#endif
	InitStepper();
}

// Восстановление слежения ЭРВ, если конечно задача запущена
void devEEV::Resume()
{
  fPause=false;                          // не пауза
  resetPID();                            // Сброс служебных переменных ПИД
}
 
// Запустить ЭРВ - возвращает ок или код ошибки
// На стартовую позицию не выводит
int8_t devEEV::Start()
{
	Resume();
	err = OK;                               // Ошибок нет
	if(!GETBIT(_data.flags, fPresent)) {
		journal.jprintf(" EEV is not available\n");
		return err;
	}  // если ЭРВ нет то ничего не делаем
	if((!GETBIT(_data.flags, fOneSeekZero)) || (GETBIT(_data.flags,fOneSeekZero) && (get_EEV() < 0))) { // есть вариант однократного поиска "0" ЭРВ
		int8_t r = set_zero();
		if(r != OK) return r;
	}                          // установить 0
	return OK;
}
// Гарантированно (шагов больше чем диапазон) закрыть ЭРВ возвращает код ошибки
int8_t devEEV::set_zero()
{
	journal.jprintf(" EEV: Set zero\n");
	if(testMode != SAFE_TEST) {
		if(!stepperEEV.home(EEV_SET_ZERO_OVERRIDE)) return ErrorNumber(ErrorCatalog::Code::kCONFIG);
	} else simulatedPosition = 0;
	return OK;
}

 // Перейти на позицию абсолютную возвращает код ошибки
 // Отрицательные значения ЛЮБЫЕ признак установки 0
int8_t devEEV::set_EEV(int16_t x)
{
	err = OK;
	if(!(GETBIT(_data.flags, fPresent))) { // ЭРВ не установлен
		err = ErrorNumber(ErrorCatalog::Code::kCONFIG);
		return err;
	}
	if(x < EEV_CLOSE_STEP) x = EEV_CLOSE_STEP; else if(x > _data.maxSteps) x = _data.maxSteps;
	if(testMode != SAFE_TEST) { if(!stepperEEV.step(x)) { HP.log_Event(ErrorCatalog::Code::kCONFIG, "EEV", {ErrorDetailKind::Local, static_cast<uint16_t>(x), 0}, "Отклонена команда позиционирования"); return ErrorNumber(ErrorCatalog::Code::kCONFIG); } }
	else simulatedPosition = x; // SAFE_TEST не двигает обмотки
	return err;
}

// Стартовая позиция ЭРВ
// Значения гибрида и старта по частоте по умолчанию (по ходу клапана maxSteps)
void devEEV::hybDefaults()
{
	EevHybCfg c;
	eevhyb_default_cfg(&c, _data.maxSteps);
	_data.hyb_Kc100 = c.Kc100;
	_data.hyb_Ti = c.Ti;
	_data.hyb_ohMin100 = c.ohMin100;
	_data.hyb_kff100 = c.kff100;
	_data.hyb_ffMax = c.ffMax;
	_data.sphz100 = c.sphz100;
	_data.sphzb100 = c.sphzb100;
}

// Возвращает стартовую позицию в шагах для режима boiler (true для ГВС).
// Приоритет настроек: стартовая частота, температура подачи, фиксированная StartPos.
uint16_t devEEV::get_StartPos(bool boiler)
{
	if(GETBIT(_data.flags, fEEV_StartPosByFreq)) {
		return eevhyb_start_pos(boiler ? _data.sphzb100 : _data.sphz100, boiler ? HP.dFC.get_startFreqBoiler() : HP.dFC.get_startFreq(), _data.minSteps, _data.maxSteps);
	}
	if(GETBIT(_data.flags, fEEV_StartPosByTemp)) {
		int16_t t = HP.sTemp[HP.is_heating() ? TCONOUTG : TEVAOUTG].get_Temp();
		if(t <= EEV_START_POS_LOW_TEMP) return _data.StartPos;
		else if(t >= EEV_START_POS_HIGH_TEMP) return _data.PosAtHighTemp;
		return (int32_t)_data.StartPos - (t - EEV_START_POS_LOW_TEMP) * (_data.StartPos - _data.PosAtHighTemp) / (EEV_START_POS_HIGH_TEMP - EEV_START_POS_LOW_TEMP);
	} else return _data.StartPos;
}

// Возвращает стартовую позицию ЭРВ в шагах для текущего режима ТН.
uint16_t devEEV::get_StartPos()
{
	return get_StartPos((HP.get_modWork() & pBOILER) != 0);
}

// Перевод правила из RULE_EEV в постоянную нумерацию OverheatCalc.
// У RULE_EEV номера зависят от конфигурации - значения появляются только при
// своих #ifdef, поэтому одно и то же число означает в разных сборках разные
// правила. Перевод живёт здесь, рядом с #ifdef, а не в расчёте.
// Правило, которого в этой сборке нет, попадёт в default и будет считаться
// ручным перебором.
static uint8_t ruleToOverheatRule(RULE_EEV rule)
{
	switch(rule) {
	case TEVAOUT_PEVA:		return OHR_TEVAOUT_PEVA;
#ifdef TCOMPIN
	case TCOMPIN_PEVA:		return OHR_TCOMPIN_PEVA;
#endif
#ifdef TEVAIN
	case TEVAOUT_TEVAIN:	return OHR_TEVAOUT_TEVAIN;
	case TCOMPIN_TEVAIN:	return OHR_TCOMPIN_TEVAIN;
	case TABLE:				return OHR_TABLE;
#endif
	default:				return OHR_MANUAL;
	}
}

// Датчики, которые обязаны быть привязаны для текущего правила (OHN_*): 0, если ЭРВ нет в конфигурации
uint8_t devEEV::sensors_needed()
{
	return get_present() ? Overheat_SensorsNeeded(ruleToOverheatRule(_data.ruleEEV)) : 0;
}

// Вычислить текущий перегрев, вычисляется каждое измерение (опрос датчиков)
// На входе флаг нагрева или охлаждения
// Если ЭРВ запрещена в конфигурации, то перегрев не вычисляется =0 и сразу выходим
// Если датчика давления нет, вместо температуры по давлению идёт OVERHEAT_NO_PRESS,
// и по этому признаку расчёт выбирает формулу.
// Сама формула - в OverheatCalc, здесь только сбор входа и разбор исхода.
int16_t devEEV::set_Overheat(boolean fHeating)
{
	if(!get_present()) {
		Overheat = 0;
		err = OK;
		return Overheat;
	} // ЭРВ в конфиге нет
	int16_t tPEVA = HP.sADC[PEVA].get_present() ? PressToTemp(PEVA) : OVERHEAT_NO_PRESS;
#ifdef DEMO
	(void) fHeating;                     // перегрев в демо случайный
	Overheat = random(100,400);
#else
	// Сбор входа: наличие датчиков в сборке и в конфигурации разрешается здесь,
	// расчёт получает готовые признаки и ни одного #ifdef не видит.
	OverheatIn in;
	in.rule       = ruleToOverheatRule(_data.ruleEEV);
	in.heating    = fHeating;
	in.correction = _data.Correction;

	in.hasEvaOut = HP.sTemp[TEVAOUT].get_present();
	in.tEvaOut   = HP.sTemp[TEVAOUT].get_Temp();
#ifdef TEVAIN
	in.cfgEvaIn  = true;
	in.hasEvaIn  = HP.sTemp[TEVAIN].get_present();
	in.tEvaIn    = HP.sTemp[TEVAIN].get_Temp();
#else
	in.cfgEvaIn  = false;
	in.hasEvaIn  = false;
	in.tEvaIn    = 0;
#endif
#ifdef TCOMPIN
	in.cfgCompIn = true;
	in.hasCompIn = HP.sTemp[TCOMPIN].get_present();
	in.tCompIn   = HP.sTemp[TCOMPIN].get_Temp();
#else
	in.cfgCompIn = false;
	in.hasCompIn = false;
	in.tCompIn   = 0;
#endif
#ifdef TCONIN
	in.cfgConIn  = true;
	in.tConIn    = HP.sTemp[TCONIN].get_Temp();
#else
	in.cfgConIn  = false;
	in.tConIn    = 0;
#endif
#ifdef TCONOUT
	in.tConOut   = HP.sTemp[TCONOUT].get_Temp();
#else
	in.tConOut   = 0;
#endif
	in.tPeva     = tPEVA;

	bool overheatErr;
	Overheat = Overheat_Calc(in, Overheat, &overheatErr);
	if(overheatErr) {
		err = ErrorNumber(ErrorCatalog::Code::kEEV_CONFIG);
		HP.raise_Error(ErrorCatalog::Code::kEEV_CONFIG, name);
	}
#endif

#ifdef TCOMPIN
	OverheatTCOMP = HP.sTemp[TCOMPIN].get_Temp() - tPEVA + _data.Correction;
#endif
	err = OK;
	return Overheat;
}

// Сброс пид регулятора
void devEEV::resetPID()
{
	// Инициализировать служебные переменные
	pidw.sum = 0;
	pidw.pre_err = 0;
	pidRemainder100 = 0;
	pidFirst = true;                       // первый такт - без D: pre_err ещё не отражает реальную ошибку
	pidw.max = EEV_MAX_INT_PID * 1000*100; // максимальное воздействие интегральной составляющей на ПИД
	EevHybridParams hp;
	hybParams(&hp);
	eevhyb_reset(&hybState, &hp, Overheat, HP.dFC.get_present() ? HP.dFC.get_frequency() : 0);   // состояние гибрида: накопитель в ноль, прошлые значения - текущие
}

// Параметры гибрида из настроек (EEPROM) для модуля EEVHybrid
void devEEV::hybParams(EevHybridParams *p)
{
	p->Kc100 = _data.hyb_Kc100;
	p->Ti = _data.hyb_Ti;
	p->ohMin100 = _data.hyb_ohMin100;
	p->kff100 = _data.hyb_kff100;
	p->ffMax = _data.hyb_ffMax;
	p->target100 = _data.tOverheat;
	p->period = _data.pid_time;
	p->stepMax = _data.pid_max;                  // 0 - «без ограничения»: гибрид берёт предел по умолчанию
	p->minSteps = _data.minSteps;
	p->maxSteps = _data.maxSteps;
	p->protDelay = EEVHYB_PROT_DELAY;
	p->protDelay2 = EEVHYB_PROT_DELAY2;
}

// Обновление ЭРВ - одна итерация алгоритма отслеживания
// на входе две температуры, используется для алгоритма table
int8_t devEEV::Update(void) //boolean fHeating)
{
	if(!GETBIT(_data.flags, fPresent)) return err;  // если ЭРВ нет то ничего не делаем
	if(fPause) return err;    // если пауза то выходим
	int16_t newEEV = 0;
	const int16_t currentEEV = get_EEV();
	int32_t hybridRequested = 0;
	bool hybridResult = false;
	switch(_data.ruleEEV)     // В зависимости от правила вычисления перегрева
	{
#if defined(TEVAIN)
	case TEVAOUT_TEVAIN:
#endif
#if defined(TCOMPIN)
	case TCOMPIN_TEVAIN:
#endif
	case TEVAOUT_PEVA:
#ifdef TCOMPIN
	case TCOMPIN_PEVA:
#endif
		if(GETBIT(_data.flags, fEEV_Hybrid)) {    // Гибрид: расчёт в EEV.cpp (скоростной ПИ + подача по частоте + защита)
			EevHybridParams hp;
			hybParams(&hp);
			const int16_t fq = HP.dFC.get_present() ? HP.dFC.get_frequency() : 0;
			// Второй перегрев - на входе компрессора (TCOMPIN - температура кипения). Проверяем наличие датчика
			// в конфигурации и правдоподобность: без этого защита от залива работала бы по мусору.
#ifdef TCOMPIN
			int16_t oh2 = OverheatTCOMP;
			if(!HP.sTemp[TCOMPIN].get_present() || oh2 < -2000 || oh2 > 20000) oh2 = Overheat;
#else
			int16_t oh2 = Overheat;
#endif
			newEEV = eevhyb_step(&hybState, &hp, Overheat, fq, currentEEV, Uptime_s() - HP.get_startCompressor(), &hybridRequested, oh2);
			hybridResult = true;
			if(DBG_ON(DBG_EEV)) journal.jprintf("EEV hyb: oh %d/%d, f %d, x %d -> %d, acc %d\n", Overheat, oh2, fq, currentEEV, newEEV, (int) hybState.acc1000);
		} else {                                   // ПИД
			newEEV = _data.tOverheat - Overheat;   // Расчет ошибки для пида
			pidw.Kp_dmin=_data.pid_zone;           // передать параметр - уменьшение пропорциональной при определенной ошибке
			// Первый такт после пуска или смены режима: pre_err обнулён, и D посчитал бы, что ошибка
			// выросла из нуля, - это ложный импульс Kd*e/100 шагов на закрытие ровно на провале
			// перегрева. Начинаем с текущей ошибки, то есть на первом такте работает только P.
			if(pidFirst) { pidw.pre_err = newEEV; pidFirst = false; }
			// ---- 15.11.2026: ПЕРЕНОС ДРОБНОЙ ЧАСТИ ШАГА ОТКЛЮЧЁН (возврат к поведению до 13.11) ----
			// Было с 13.11: к выходу ПИД прибавлялся остаток pidRemainder100, то есть дробная часть
			// хода переносилась на следующий такт. Из-за этого вентиль перестал «замирать» на малых
			// ошибках: при Kp 1.0 и ошибке 0.5 K команда 0.5 шага раньше отбрасывалась целиком, а с
			// переносом стала давать шаг через такт. Вентиль получил непрерывную модуляцию, и на
			// малой частоте (ночь, 42 Гц, открытие 15-18 % хода) контур потерял устойчивость.
			// Данные 15.11: перегрев ходит 2.8-4.4 K с периодом 19-20 мин, клапан 15 шагов за цикл.
			// На тех же 42 Гц до 13.11 (28 ночных участков в истории) при том же открытии размах был
			// 0.4-0.8 K, а клапан проходил 2-4 шага ЗА НОЧЬ - он стоял, и автоколебания не возникало.
			// Перенос дроби сам по себе верен (он убирает мёртвую зону на рампах), но он снял ту
			// неявную мёртвую зону, которая до этого гасила колебания на границе устойчивости.
			// Плата за возврат: у цели появляется мёртвая зона порядка 1/Kp (при Kp 1.0 около +-0.5 K),
			// на рампах добавится 0.5-1 K отставания. Устойчивость важнее, поэтому плата принята.
			// ---- 16.11.2026: перенос дроби возвращён, но ТОЛЬКО на большой ошибке ----
			// У цели остаётся мёртвая зона 1/Kp (0.77 K при Kp 1.3), и именно она держит устойчивость.
			// При |e| >= 1.0 K дробь снова копится, поэтому на рамках частоты и на пусках скорость
			// хода полная - там отбрасывание теряло до 30 % команды.
			// Порог обязан быть БОЛЬШЕ мёртвой зоны, иначе он её размывает и возвращается цикл 15.11.
			// Полный откат: заменить три строки ниже на одну const int32_t pidOut100 = updatePID(...);
			const bool carry = abs(newEEV) >= 100;     // 100 сотых градуса = 1.0 K
			const int32_t pidOut100 = updatePID(newEEV, _data.pid, pidw) + (carry ? pidRemainder100 : 0);
			newEEV = pidOut100 / 100;                  // целые шаги
			pidRemainder100 = carry ? (pidOut100 % 100) : 0;   // при выключении остаток сбрасывается
			if ((abs(newEEV)>_data.pid_max)&&(_data.pid_max>0)) {if (newEEV>0) newEEV=currentEEV+_data.pid_max; else newEEV=currentEEV-_data.pid_max;} else newEEV+=currentEEV;
			// Проверка управляющего воздействия, возможно отказ ЭРВ
		}
		break;
#if defined(TEVAIN)
	case TABLE:
		newEEV = TempToEEV((HP.sTemp[TEVAOUT].get_Temp() + HP.sTemp[TEVAIN].get_Temp()) / 2,
#if defined(TCONIN)
				(HP.sTemp[TCONOUT].get_Temp() + HP.sTemp[TCONIN].get_Temp()) / 2);
#elif defined(TCOMPIN)
				(HP.sTemp[TCONOUT].get_Temp() + HP.sTemp[TCOMPIN].get_Temp()) / 2);
#endif
		break;
#endif
	case MANUAL:
		newEEV = _data.manualStep;
		break;
	default:
		return err;
	}
	const int32_t requestedEEV = hybridResult ? hybridRequested : newEEV;
	if(requestedEEV < _data.minSteps) {
#if !defined(DEMO) && defined(EEV_MIN_CONTROL) // Контролировать достижение минимального открытия, ошибка генерится
		if(HP.is_compressor_on()) {   // во время работы - Сообщение
			err = ErrorNumber(ErrorCatalog::Code::kEEV_LIMIT);
			HP.raise_Error(ErrorCatalog::Code::kEEV_LIMIT, name, {}, "Позиция ЭРВ ниже нижней границы");
			return err;
		}
#endif
		newEEV = _data.minSteps;            // ограничение
	}
	if(requestedEEV > _data.maxSteps) {
#if !defined(DEMO) && defined(EEV_MAX_CONTROL)   // если задан контроль верхнего диапазона
		if(HP.is_compressor_on()) {   // во время работы - Сообщение
			err = ErrorNumber(ErrorCatalog::Code::kEEV_LIMIT);
			HP.raise_Error(ErrorCatalog::Code::kEEV_LIMIT, name, {}, "Позиция ЭРВ выше верхней границы");
			return err;
		}
#endif
		newEEV = _data.maxSteps;            // ограничение
	}
	//  Передвинуть шаговик ЭРВ в позицию (абсолютную) EEV если есть изменения
	if(newEEV != currentEEV) set_EEV(newEEV);
	return err;
}

void devEEV::CorrectOverheat(void)
{
#ifdef DEF_OHCor_OverHeatStart
	static uint16_t OverHeatCor_period = 0; // Только для одного ЭРВ.
	int16_t t = HP.get_temp_condensing();
	int16_t t2 = HP.get_temp_evaporating();
	OHCor_tdelta = (int32_t)_data.OHCor_TDIS_TCON + (t - 3000) * DEF_OHCor_CONDENSING_30_MUL / 1000 - (int32_t)t2 * DEF_OHCor_EVAPORATING_0_MUL / 1000
#ifdef TCOMPIN
					+ (HP.sTemp[TCOMPIN].get_Temp() - t2
#else
					+ (Overheat
#endif
					- DEF_OHCor_OverHeatStart);
	if(fPause || !GETBIT(_data.flags, fCorrectOverHeat)) return;
	if(Uptime_s() - HP.get_startCompressor() > _data.OHCor_Delay && ++OverHeatCor_period >= _data.OHCor_Period) {
		OverHeatCor_period = 0;
		t = (HP.sTemp[TCOMP].get_Temp() - t) - OHCor_tdelta;
		if(t > _data.OHCor_TDIS_TCON_Thr) { // Разница большая - уменьшаем перегрев. o = omin + d_curr * (ost - omin) / d_max
			if(OHCor_tdelta_prev <= OHCor_tdelta) { // дельта не изменилась или растет
				t2 = (int32_t) OHCor_tdelta + OHCor_tdelta * _data.OHCor_TDIS_TCON_MAX / 100;
				if(t >= t2) {
					_data.tOverheat = _data.OverHeatStart;
				} else {
					_data.tOverheat = (int32_t) _data.OverheatMin + t * (_data.OverHeatStart - _data.OverheatMin) / t2;
				}
			}
		} else if(t < -_data.OHCor_TDIS_TCON_Thr) { // Разница маленькая - увеличиваем перегрев
			if(_data.tOverheat >= _data.OverHeatStart) _data.tOverheat = _data.OverheatMax;
			else _data.tOverheat = _data.OverHeatStart;
			if(DBG_ON(DBG_EEV)) { journal.jprintf("OHCor: delta too low: %.2f, set ОН: %.2f\n", (float)OHCor_tdelta / 100, (float)_data.tOverheat / 100.0); }
		} else {
			_data.tOverheat = _data.OverHeatStart;
		}
		OHCor_tdelta_prev = OHCor_tdelta;
	}
#endif
}

void devEEV::CorrectOverheatInit(void)
{
    if(GETBIT(_data.flags, fCorrectOverHeat)) {    // Установка начального перегрева
	    _data.tOverheat = _data.OverHeatStart;
    }
	OHCor_tdelta = 0;
}


void devEEV::get_ruleEEVtext(char *strReturn)
{
	switch((int)HP.dEEV.get_ruleEEV()) {
	case TEVAOUT_PEVA:
		strcat(strReturn, "TEVAOUT-PEVA");
		break;
#ifdef TCOMPIN
	case TCOMPIN_PEVA:
		strcat(strReturn, "TCOMPIN-PEVA");
		break;
#endif
#ifdef TEVAIN
	case TEVAOUT_TEVAIN:
		strcat(strReturn, "TEVAOUT-TEVAIN");
		break;
	case TCOMPIN_TEVAIN:
		strcat(strReturn, "TCOMPIN-TEVAIN");
		break;
	case TABLE:
		strcat(strReturn, "TABLE");
		break;
#endif
	case MANUAL:
		strcat(strReturn, "MANUAL");
		break;
	default:
		strcat(strReturn, "*ERROR*");
		break;
	}
}

#endif

// ---- веб-API электронно-регулируемого вентиля ----
#ifdef EEV_DEF
// ---------------------------------------------------------------------------
// Реестр параметров веб-API: ЭРВ (eev.*). Ключ - прежняя строка eev_*: eev.trg, eev.kp ...
// Простые поля описаны смещениями в type_settingsEEV, остальное (положение, шаги с динамическими границами,
// коэффициенты ПИД с обратным знаком, текст) - через get/set. Алгоритмы два: ПИД и «Гибрид» (флаг eev.hyb, расчёт в
// EEV.cpp). Прежнее «прямое управление» и ключи ПИД2 удалены; их поля в EEPROM заняты гибридом и стартом по частоте.
// ---------------------------------------------------------------------------
static_assert(sizeof(RULE_EEV) == 1, "правило ЭРВ хранится одним байтом");
#define EO(f) offsetof(type_settingsEEV, f)
#define ES(nm, fl, kind, sc, hk, lo, hi) { nm, 0, (float)(lo), (float)(hi), 0, sc, PT_CALL, fl, kind, hk, 0 }
// Идентификаторы обработчиков чтения, записи и побочных действий API ЭРВ.
enum {
	E_POS = 1, // Положение в шагах.
	E_POSP,    // Положение в процентах.
	E_POSPP,   // Текстовое представление положения.
	E_OH,      // Текущий перегрев.
	E_ERR,     // Последняя ошибка.
	E_MIN,     // Нижняя граница хода.
	E_MAX,     // Верхняя граница хода.
	E_TIME,    // Период расчёта.
	E_KP,      // Пропорциональный коэффициент.
	E_KI,      // Интегральный коэффициент.
	E_KD,      // Дифференциальный коэффициент.
	E_FREON,   // Тип хладагента.
	E_NAME,    // Имя устройства.
	E_NOTE,    // Описание устройства.
	E_REMARK,  // Пояснение к режиму управления.
	E_PINS,    // Выводы подключения ЭРВ.
	E_CTDELTA, // Расчётная дельта для коррекции перегрева.
	E_MANUAL,  // Положение в ручном режиме.
	E_PSP,     // Пусковая позиция.
	E_SP,      // Стартовая позиция.
	E_PHT,     // Стартовая позиция при высокой температуре подачи.
	E_SPEED,   // Скорость шагового двигателя.
	E_RULE,    // Формула перегрева или режим управления.
	E_HYB      // Выбор между ПИД и гибридом.
};
static const char *const apiLabRuleEEV[] = { "TEVAOUT-T[PEVA]",
#ifdef TCOMPIN
	"TCOMPIN-T[PEVA]",
	#ifdef TEVAIN
	"TEVAOUT-TEVAIN", "TCOMPIN-TEVAIN", "TABLE[EVA,CON]",
	#endif
#endif
	"MANUAL", 0 };
#ifdef EEV_PREFER_PERCENT
	#define EPOS(nm, hk) ES(nm, 0, MK_NUM, 100, hk, 0, 100)       // положение в процентах от хода
#else
	#define EPOS(nm, hk) ES(nm, 0, MK_INT, 1, hk, 0, 8192)        // положение в шагах
#endif
// Ключи, форматы и ограничения параметров ЭРВ.
static const ApiParam apiEevTab[] = {
	ES(eev_POS,    PF_OFF, MK_INT, 1,  E_POS,   0, 8192),             // положение ЭРВ вручную: только при остановленном ТН (В-5)
	ES(eev_POSp,   PF_OFF, MK_NUM, 100, E_POSP, 0, 100),
	ES(eev_POSpp,  PF_RO, MK_TEXT, 1,  E_POSPP, 0, 0),                // «шаги (проценты%)» и ⇔ при движении
	ES(eev_OVERHEAT, PF_RO, MK_NUM, 100, E_OH,  0, 0),
	ES(eev_ERROR,  PF_RO, MK_INT, 1,   E_ERR,   0, 0),
	ES(eev_MIN,    0,     MK_INT, 1,   E_MIN,   0, 255),              // меньше максимума
	ES(eev_MAX,    PF_OFF, MK_INT, 1,   E_MAX,   0, 8192),             // не меньше минимума; смена перенастраивает драйвер
	ES(eev_TIME,   0,     MK_INT, 1,   E_TIME,  1, 1000),             // период расчёта, с
	PN_I16(eev_TARGET,       0.01f, 50, 100, EO(tOverheat), 0),
	ES(eev_KP,     0,     MK_NUM, 1000, E_KP,   0, 32),   // в структуре хранятся отрицательными тысячными
	ES(eev_KI,     0,     MK_NUM, 1000, E_KI,   0, 32),
	ES(eev_KD,     0,     MK_NUM, 1000, E_KD,   0, 32),
	PN_I16(eev_PID2_delta,   0, 10, 100, EO(pid_zone), 0),                // зона ПИД, K; 0 - выкл.
	PN_U16(eev_PID_MAX,      0, 200, 1, EO(pid_max), 0),                  // шагов за период; 0 - без ограничения (гибрид берёт 45)
	PN_BIT(eev_HYB,          EO(flags), fEEV_Hybrid,        PT_B16, 0, E_HYB, 0, 0),   // алгоритм: 0 - ПИД, 1 - Гибрид; смена сбрасывает регулятор
	PN_I16(eev_KC,           0.1f, 10, 100, EO(hyb_Kc100), 0),            // гибрид: усиление, шагов на 1 K
	PN_U16(eev_TI,           10, 600, 1, EO(hyb_Ti), 0),                  // гибрид: время интегрирования, с
	PN_I16(eev_KFF,          0, 2, 100, EO(hyb_kff100), 0),               // гибрид: подача по частоте, 0 - выкл.
	PN_I16(eev_FFMAX,        1, 200, 1, EO(hyb_ffMax), 0),                // гибрид: предел подачи за период, шагов
	PN_I16(eev_OHMIN,        0, 10, 100, EO(hyb_ohMin100), 0),            // гибрид: нижний перегрев защиты, K; 0 - выкл.
	PN_BIT(eev_SPF,          EO(flags), fEEV_StartPosByFreq, PT_B16, 0, 0, 0, 0),  // стартовая позиция по частоте
	PN_I16(eev_SPHZ,         0, 30, 100, EO(sphz100), 0),                 // шагов на герц стартовой частоты, отопление и охлаждение
	PN_I16(eev_SPHZB,        0, 30, 100, EO(sphzb100), 0),                // то же для ГВС
	PN_I16(eev_CONST,        -5, 5, 100, EO(Correction), 0),
	#ifdef EEV_PREFER_PERCENT
	ES(eev_MANUAL, PF_OFF, MK_NUM, 100, E_MANUAL, 0, 100),
#else
	ES(eev_MANUAL, PF_OFF, MK_INT, 1, E_MANUAL, 0, 8192),
#endif
	{ eev_FREON, 0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, E_FREON, 0 },
	{ eev_RULE, apiLabRuleEEV, 0, 0, (uint16_t)EO(ruleEEV), 1, PT_E8, 0, 0, E_RULE, 0 },
	{ eev_NAME,   0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, E_NAME, 0 },
	{ eev_NOTE,   0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, E_NOTE, 0 },
	{ eev_REMARK, 0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, E_REMARK, 0 },
	{ eev_PINS,   0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, E_PINS, 0 },
	PN_BIT(eev_cCORRECT, EO(flags), fCorrectOverHeat, PT_B16, 0, 0, 0, 0),
	PN_U16(eev_cDELAY,       0, 10000, 1, EO(OHCor_Delay), 0),
	PN_U16(eev_cPERIOD,      0, 10000, 1, EO(OHCor_Period), 0),
	PN_I16(eev_cDELTA,       0, 50, 100, EO(OHCor_TDIS_TCON), 0),
	PN_I16(eev_cOH_MIN,      0, 50, 100, EO(OverheatMin), 0),
	PN_I16(eev_cOH_MAX,      0, 50, 100, EO(OverheatMax), 0),
	PN_I16(eev_cOH_START,    0, 50, 100, EO(OverHeatStart), 0),
	ES(eev_cOH_TDELTA, PF_RO, MK_NUM, 100, E_CTDELTA, 0, 0),           // null - целевая дельта не рассчитана
	PN_I16(eev_cDELTA_Thr,   0, 327.67f, 100, EO(OHCor_TDIS_TCON_Thr), 0),
	PN_U8 (eev_cOH_cDELTA_MAX, 0, 255, 1, EO(OHCor_TDIS_TCON_MAX), 0),
	PNH_U8(eev_SPEED,        5, 120, 1, EO(speedEEV), 0, E_SPEED),      // шагов в секунду
	PN_BIT(eev_CLOSE,        EO(flags), fEevClose,       PT_B16, 0, 0, 0, 0),
	PN_BIT(eev_LIGHT_START,  EO(flags), fLightStart,     PT_B16, 0, 0, 0, 0),
	PN_BIT(eev_START,        EO(flags), fStartFlagPos,   PT_B16, 0, 0, 0, 0),
	EPOS(eev_PRE_START_POS, E_PSP),
	EPOS(eev_START_POS, E_SP),
	EPOS(eev_PosAtHighTemp, E_PHT),
	PN_U8 (eev_DELAY_ON_PID, 0, 255, 1, EO(delayOnPid), 0),
	PN_U8 (eev_DELAY_START_POS, 0, 255, 1, EO(DelayStartPos), 0),
	PN_U8 (eev_DELAY_OFF,    0, 255, 1, EO(delayOff), 0),
	PN_U8 (eev_DELAY_ON,     0, 255, 1, EO(delayOn), 0),
	PN_BIT(eev_HOLD_MOTOR,   EO(flags), fHoldMotor,      PT_B16, 0, 0, 0, 0),
	PN_BIT(eev_PRESENT,      EO(flags), fPresent,        PT_B16, 0, 0, PF_RO, 0),
	PN_BIT(eev_SEEK_ZERO,    EO(flags), fOneSeekZero,    PT_B16, 0, 0, 0, 0),
	PN_BIT(eev_fEEVStartPosByTemp, EO(flags), fEEV_StartPosByTemp, PT_B16, 0, 0, 0, 0),
};
// Возвращает адрес структуры настроек ЭРВ для полей реестра.
// Индекс устройства не используется, данные не меняются.
static void *api_base_eev(uint8_t) { return HP.dEEV.get_save_addr(); }
// Даёт хукам типизированный адрес настроек единственного ЭРВ.
// Аргументов нет, память остаётся во владении драйвера.
static type_settingsEEV *api_eev(void) { return (type_settingsEEV *) HP.dEEV.get_save_addr(); }
// Читает вычисляемый атрибут ЭРВ по hook, индекс не используется.
// Записывает результат в o и возвращает код API.
static int api_get_eev(uint8_t hook, uint8_t, ApiOut *o)
{
	type_settingsEEV *d = api_eev();
	char t[40]; t[0] = 0;
	switch(hook) {
	case E_POS:   api_put_int(o, HP.dEEV.get_EEV()); break;
	case E_POSP:  api_put_dec(o, HP.dEEV.get_EEV() > 0 ? HP.dEEV.calc_percent(HP.dEEV.get_EEV()) : 0, 100); break;
	case E_POSPP: {
		int16_t p = HP.dEEV.get_EEV();
		_itoa(p, t); strcat(t, " (");
		char *e = dptoa(t + strlen(t), p > 0 ? HP.dEEV.calc_percent(p) : 0, 2);
		strcpy(e - 1, "%)");
		if(HP.dEEV.stepperEEV.isBusy()) strcat(t, "⇔");           // признак движения
		api_put_str(o, t); break; }
	case E_OH:    api_put_dec(o, HP.dEEV.get_Overheat(), 100); break;
	case E_ERR:   api_put_int(o, HP.dEEV.get_lastErr()); break;
	case E_MIN:   api_put_int(o, d->minSteps); break;
	case E_MAX:   api_put_int(o, d->maxSteps); break;
	case E_TIME:  api_put_int(o, d->pid_time); break;
	case E_KP:    api_put_dec(o, -d->pid.Kp, 1000); break;
	case E_KI:    api_put_dec(o, -d->pid.Ki, 1000); break;
	case E_KD:    api_put_dec(o, -d->pid.Kd, 1000); break;
	case E_FREON: api_put_str(o, noteFreon[HP.dEEV.get_typeFreon()]); break;
	case E_NAME:  api_put_str(o, HP.dEEV.get_name()); break;
	case E_NOTE:  api_put_str(o, HP.dEEV.get_note()); break;
	case E_REMARK: api_put_str(o, noteRemarkEEV[HP.dEEV.get_ruleEEV()]); break;
	case E_PINS:
		strcpy(t, "D"); _itoa(PIN_EEV1_D24, t); strcat(t, " D"); _itoa(PIN_EEV2_D25, t);
		strcat(t, " D"); _itoa(PIN_EEV3_D26, t); strcat(t, " D"); _itoa(PIN_EEV4_D27, t);
		api_put_str(o, t); break;
	case E_CTDELTA: if(HP.dEEV.get_OHCor_tdelta()) api_put_dec(o, HP.dEEV.get_OHCor_tdelta(), 100); else api_put(o, "null"); break;
#ifdef EEV_PREFER_PERCENT
	case E_MANUAL: api_put_dec(o, HP.dEEV.calc_percent(d->manualStep), 100); break;
	case E_PSP:    api_put_dec(o, HP.dEEV.calc_percent(d->preStartPos), 100); break;
	case E_SP:     api_put_dec(o, HP.dEEV.calc_percent(d->StartPos), 100); break;
	case E_PHT:    api_put_dec(o, HP.dEEV.calc_percent(d->PosAtHighTemp), 100); break;
#else
	case E_MANUAL: api_put_int(o, d->manualStep); break;
	case E_PSP:    api_put_int(o, d->preStartPos); break;
	case E_SP:     api_put_int(o, d->StartPos); break;
	case E_PHT:    api_put_int(o, d->PosAtHighTemp); break;
#endif
	default: return AE_FAIL;
	}
	return AE_OK;
}
// Принимает значение val для атрибута ЭРВ, заданного hook.
// Меняет настройку либо подаёт команду позиционирования и возвращает код API.
static int api_set_eev(uint8_t hook, uint8_t, const char *val)
{
	type_settingsEEV *d = api_eev();
	float x = my_atof(val);
	if(x == ATOF_ERROR) return AE_BAD_VALUE;
	switch(hook) {
	case E_POS: { if(x < d->minSteps || x > d->maxSteps) return AE_RANGE; if(!HP.beginEEVService(true)) return AE_BUSY; int8_t r = HP.dEEV.set_EEV(x); HP.endEEVService(); return r == OK ? AE_OK : AE_FAIL; }
	case E_POSP: { x = x * d->maxSteps / 100; if(x < d->minSteps || x > d->maxSteps) return AE_RANGE; if(!HP.beginEEVService(true)) return AE_BUSY; int8_t r = HP.dEEV.set_EEV(x); HP.endEEVService(); return r == OK ? AE_OK : AE_FAIL; }
	case E_MIN:  if(!eev_bounds_valid((uint8_t)x, d->maxSteps, EEV_CLOSE_STEP)) return AE_RANGE; d->minSteps = x; return AE_OK;
	case E_MAX: {
		int16_t xx = x;
		if(!eev_bounds_valid(d->minSteps, xx, EEV_CLOSE_STEP)) return AE_RANGE;
		if(xx != d->maxSteps) { if(!HP.beginEEVService()) return AE_BUSY; d->maxSteps = xx; HP.dEEV.InitStepper(); HP.endEEVService(); }
		return AE_OK; }
	case E_TIME: d->pid_time = x; return AE_OK;
	case E_KP: d->pid.Kp = -rd(x, 1000); return AE_OK;
	case E_KI: d->pid.Ki = -rd(x, 1000); return AE_OK;
	case E_KD: d->pid.Kd = -rd(x, 1000); return AE_OK;
#ifdef EEV_PREFER_PERCENT
	case E_MANUAL: { if(!HP.beginEEVService(true)) return AE_BUSY; int16_t next = HP.dEEV.calc_pos(rd(x, 100)); int8_t r = d->ruleEEV == MANUAL ? HP.dEEV.set_EEV(next) : OK; if(r == OK) d->manualStep = next; HP.endEEVService(); return r == OK ? AE_OK : AE_FAIL; }
	case E_PSP:    d->preStartPos = HP.dEEV.calc_pos(rd(x, 100)); return AE_OK;
	case E_SP:     d->StartPos = HP.dEEV.calc_pos(rd(x, 100)); return AE_OK;
	case E_PHT:    d->PosAtHighTemp = HP.dEEV.calc_pos(rd(x, 100)); return AE_OK;
#else
	case E_MANUAL: { if(x < d->minSteps || x > d->maxSteps) return AE_RANGE; if(!HP.beginEEVService(true)) return AE_BUSY; int8_t r = d->ruleEEV == MANUAL ? HP.dEEV.set_EEV(x) : OK; if(r == OK) d->manualStep = x; HP.endEEVService(); return r == OK ? AE_OK : AE_FAIL; }
	case E_PSP:    if(x < d->minSteps || x > d->maxSteps) return AE_RANGE; d->preStartPos = x; return AE_OK;
	case E_SP:     if(x < d->minSteps || x > d->maxSteps) return AE_RANGE; d->StartPos = x; return AE_OK;
	case E_PHT:    d->PosAtHighTemp = x; return AE_OK;
#endif
	}
	return AE_FAIL;
}
// Принимает идентификатор записанной настройки ЭРВ.
// Обновляет скорость шагового двигателя или сбрасывает регулятор при смене режима.
// Возвращаемого значения нет.
static void api_after_eev(uint8_t hook)
{
	switch(hook) {
	case E_SPEED: HP.dEEV.stepperEEV.setSpeed(api_eev()->speedEEV); break;
	case E_RULE: HP.dEEV.resetPID(); break;
	case E_HYB:
		HP.dEEV.resetPID();
		journal.event(Journal::Stamp::Time, "EEV", "ALGORITHM", "Выбран алгоритм %s",
		              GETBIT(api_eev()->flags, fEEV_Hybrid) ? "Hybrid" : "PID");
		break;
	}
}
// Операции группы ЭРВ; нулевые указатели означают отсутствие операции.
static const ApiOps apiOpsEev = { api_base_eev, api_get_eev, api_set_eev, api_after_eev, 0 };
// Группа параметров ЭРВ в общем реестре.
extern const ApiGroup ApiGrpEev;
const ApiGroup ApiGrpEev = { "eev", apiEevTab, sizeof(apiEevTab) / sizeof(apiEevTab[0]), &apiOpsEev };

#endif
