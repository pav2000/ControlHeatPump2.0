/*
 * Copyright (c) 2016-2026 by Pavel Panfilov <firstlast2007@gmail.com>  telegram @pav20000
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

#include "../../Constant.h"
#include "../core/HeatPump.h"
#include "../core/Watchdog.h"
#include "../hw/Board.h"
#include "../hw/Clock.h"
#include "../hw/Nextion.h"
#include "../log/Statistics.h"

// Ожидает ms миллисекунд между опросами и обслуживает кнопку панели.
static void vReadSensor_delay1ms(int32_t ms);

// Завершает текущий отсчёт температур circuitNext и публикует его для отопления.
// Учитывает сканирование и ревизию, изменяет переданный снимок, значения не возвращает.
static void publishSensorCycle(CircuitMeasurements<TNUMBER> &circuitNext)
{
	// Сканирование/ошибка Prepare не подтверждают провод. Независимый IP
	// разрешён по своему сроку; сохранённый TIN не становится новым отсчётом.
	for(unsigned n = 0; n < TNUMBER; ++n) {
		if(OW_scan_flags || !circuitNext.temperature[n].valid) {
			const bool ever = circuitNext.temperature[n].ever;
			CircuitTemperature t = HP.sTemp[n].circuitTemperature(false, false);
			t.ever |= ever;
			circuitNext.temperature[n] = t;
			circuitNext.temperature[n].observed = GetTickCount();
		}
	}
	bool average[TNUMBER], minimum[TNUMBER];
	bool derived = false;
	for(unsigned n = 0; n < TNUMBER; ++n) {
		// TIN не может подтверждать сам себя значением предыдущего цикла.
		average[n] = n != TIN && HP.sTemp[n].get_setup_flag(fTEMP_as_TIN_average);
		minimum[n] = n != TIN && HP.sTemp[n].get_setup_flag(fTEMP_as_TIN_min);
		derived |= average[n] || minimum[n];
	}
	if(derived) {
		const bool ever = circuitNext.temperature[TIN].ever;
		circuitNext.temperature[TIN] = CircuitIndoor(circuitNext.temperature, average, minimum);
		circuitNext.temperature[TIN].ever |= ever;
		circuitNext.temperature[TIN].observed = GetTickCount();
	}
	circuitNext.measurementConsistent &= ClimateMeasurementsCurrent(circuitNext.measurementContext);
	HP.publishCircuitMeasurements(circuitNext);
}

// Проверяет пороги датчиков и расписание сигнала жизни после штатного опроса.
// Аргументов нет, обновляет счётчик интервала и очередь уведомлений.
static void checkSensorNotifications()
{
	// Проверки граничных температур для уведомлений, если разрешено!
	static uint16_t countTEMP = 0;        // Для проверки критических температур для рассылки уведомлений
	if(HP.message.get_fMessageTemp()) {
		if(countTEMP > TIME_MESSAGE_TEMP) {
			countTEMP = 0;
			// Только по исправному и привязанному датчику: у отсутствующего Temp = 0, то есть «холодно» без причины
			if(sensor_usable(HP.sTemp[TIN]) && HP.message.get_mTIN() > HP.sTemp[TIN].get_Temp()) HP.message.setMessage(pMESSAGE_TEMP,
					(char*) "Критическая температура в доме,", HP.sTemp[TIN].get_Temp());
			if(sensor_usable(HP.sTemp[TBOILER]) && HP.message.get_mTBOILER() > HP.sTemp[TBOILER].get_Temp()) HP.message.setMessage(pMESSAGE_TEMP,
					(char*) "Критическая температура ГВС,", HP.sTemp[TBOILER].get_Temp());
			if(sensor_usable(HP.sTemp[TCOMP]) && HP.message.get_mTCOMP() < HP.sTemp[TCOMP].get_Temp()) HP.message.setMessage(pMESSAGE_TEMP,
					(char*) "Критическая температура компрессора,", HP.sTemp[TCOMP].get_Temp());
		} else countTEMP += TIME_READ_SENSOR / 100; // в 0.1 сек
	}
	static uint8_t last_life_h = 255;
	if(HP.message.get_fMessageLife()) // Подача сигнала жизни если разрешено!
	{
		uint8_t hour = rtcSAM3X8.get_hours();
		if(hour == HOUR_SIGNAL_LIFE && hour != last_life_h) {
			HP.message.setMessage(pMESSAGE_LIFE, (char*) "Контроллер работает . . .", 0);
		}
		last_life_h = hour;
	}
}

// Опрашивает датчики и публикует завершённый цикл строгих температур для котла.
// Аргумент задачи не используется; обновляет HP, защиты используют результаты штатного опроса.
void vReadSensor(void *)
{
	static unsigned long readFC = 0;
#ifdef USE_ELECTROMETER_SDM
#if (SDM_READ_PERIOD > 0)
	static unsigned long readSDM = 0;
#endif
#endif
	static uint32_t ttime;
	static uint32_t oldTime = GetTickCount();
	static uint8_t  prtemp = 0;
	// Отдельный буфер писателя: читатели видят только опубликованный цикл.
	static CircuitMeasurements<TNUMBER> circuitNext;

	for(;;) {
		Watchdog_Beat(WDT_ReadSensor);   // отметка живости для наблюдателя
		int8_t i;

		ttime = GetTickCount();
        circuitNext.measurementContext = __atomic_load_n(&ClimateMeasurementRevision().version, __ATOMIC_SEQ_CST);
        circuitNext.measurementConsistent = ClimateMeasurementsCurrent(circuitNext.measurementContext);
		for(unsigned n = 0; n < TNUMBER; ++n) circuitNext.temperature[n].valid = false;
		bool suctionPressureFresh = false;
		bool dischargePressureFresh = false;
#if defined(EEV_DEF) && defined(TCOMPIN)
		constexpr bool readSuctionFresh = SUPERHEAT_WARN_ENABLED || PRESS_PROT_LOW_ENABLED;
#else
		constexpr bool readSuctionFresh = PRESS_PROT_LOW_ENABLED;
#endif
#if defined(EEV_DEF) && defined(TCOMPIN)
		const uint8_t suctionMode = SUPERHEAT_WARN_ENABLED ? superheatWorkMode() : 0;
		const uint32_t suctionStart = HP.get_startCompressor();
		bool suctionTempFresh = false;
#endif
		if(OW_scan_flags == 0) {
#ifndef DEMO  // Если не демо
			prtemp = HP.Prepare_Temp(0);
#endif     // не DEMO
		}
		for(i = 0; i < ANUMBER; i++) {
			bool *fresh = nullptr;
			if(readSuctionFresh && i == PEVA) fresh = &suctionPressureFresh;
			if(PRESS_PROT_HIGH_ENABLED && i == PCON) fresh = &dischargePressureFresh;
			HP.sADC[i].Read(fresh);
		}
		if(PRESS_PROT_LOW_ENABLED || PRESS_PROT_HIGH_ENABLED)
			HP.checkPressureProtection(suctionPressureFresh, dischargePressureFresh);
		for(i = 0; i < INUMBER; i++) HP.sInput[i].Read();                // Прочитать данные сухой контакт
#ifdef SGENERATOR
		if(GETBIT(HP.Option.flags2, f2BackupPowerAuto)) HP.check_fBackupPower();
#endif
		for(i = 0; i < FNUMBER; i++) HP.sFrequency[i].Read();			// Получить значения датчиков потока

#ifdef USE_ELECTROMETER_SDM   // Опрос состояния счетчика
		  HP.dSDM.get_readState(0); // Основная группа регистров
#endif

		vReadSensor_delay1ms(cDELAY_DS1820 - (int32_t)(GetTickCount() - ttime)); 	// Ожидать время преобразования

		if(OW_scan_flags == 0) {
			uint8_t flags = 0;
			for(i = 0; i < TNUMBER; i++) {                                   // Прочитать данные с температурных датчиков
				if((prtemp & (1<<HP.sTemp[i].get_bus())) == 0) {
					bool accepted = false;
					const int8_t result = HP.sTemp[i].Read(&accepted);
#if defined(EEV_DEF) && defined(TCOMPIN)
					if(SUPERHEAT_WARN_ENABLED && i == TCOMPIN) suctionTempFresh = accepted;
#endif
					const bool ever = circuitNext.temperature[i].ever;
					circuitNext.temperature[i] = HP.sTemp[i].circuitTemperature(accepted, result == OK);
					circuitNext.temperature[i].ever |= ever;
					circuitNext.temperature[i].observed = GetTickCount();
					if(result == OK) flags |= HP.sTemp[i].get_setup_flags();
				}
				_delay(1);     												// пауза
			}
			int32_t temp;
			if(GETBIT(flags, fTEMP_as_TIN_average)) { // Расчет средних датчиков для TIN
				temp = 0;
				uint8_t cnt = 0;
				for(i = 0; i < TNUMBER; i++) {
					if(HP.sTemp[i].get_setup_flag(fTEMP_as_TIN_average) && HP.sTemp[i].get_Temp() != STARTTEMP) {
						temp += HP.sTemp[i].get_Temp();
						cnt++;
					}
				}
				if(cnt) temp /= cnt; else temp = STARTTEMP;
			} else temp = STARTTEMP;
			int16_t temp2 = temp;
			if(GETBIT(flags, fTEMP_as_TIN_min)) { // Выбор минимальной температуры для TIN
				for(i = 0; i < TNUMBER; i++) {
					if(HP.sTemp[i].get_setup_flag(fTEMP_as_TIN_min) && temp2 > HP.sTemp[i].get_Temp()) temp2 = HP.sTemp[i].get_Temp();
				}
			}
			if(temp2 != STARTTEMP) HP.sTemp[TIN].set_Temp(temp2);
		}

		publishSensorCycle(circuitNext);

#ifdef USE_ELECTROMETER_SDM   // Опрос состояния счетчика
#if (SDM_READ_PERIOD > 0)
			if((HP.dSDM.get_present()) && (GetTickCount() - readSDM > SDM_READ_PERIOD)) {
				readSDM=GetTickCount();
				HP.dSDM.get_readState(2);     // Последняя группа регистров ТОК
			}
#endif
#endif

		HP.calculatePower();  // Расчет мощностей и СОР
		Stats.Update();

		vReadSensor_delay1ms((TIME_READ_SENSOR - (int32_t)(GetTickCount() - ttime)) / 2);     // 1. Ожидать время нужное для цикла чтения

		// Вычисление перегрева используются РАЗНЫЕ датчики при нагреве и охлаждении
		// Режим работы определяется по состоянию четырехходового клапана при его отсутвии только нагрев
#ifdef EEV_DEF
		HP.dEEV.set_Overheat(HP.is_heating()); // нагрев(1) или охлаждение(0)
#endif

		//  Опрос состояния инвертора
		if((HP.dFC.get_present()) && (GetTickCount() - readFC > FC_TIME_READ)) {
			readFC = GetTickCount();
			HP.dFC.get_readState();
		}
#if defined(EEV_DEF) && defined(TCOMPIN)
		if(SUPERHEAT_WARN_ENABLED) {
			const uint8_t mode = superheatWorkMode();
			const uint32_t start = HP.get_startCompressor();
			const bool valid = suctionTempFresh && suctionPressureFresh &&
			                   (!HP.dFC.get_present() || HP.dFC.get_err() == OK) &&
			                   suctionMode == mode && suctionStart == start;
			checkSuctionSuperheat(mode, start, valid, HP.sTemp[TCOMPIN].get_rawTemp(), HP.sADC[PEVA].get_Value());
		}
#endif

#ifdef DRV_EEV_L9333  // Опрос состяния драйвера ЭРВ
		if (digitalReadDirect(PIN_STEP_DIAG)) // Перечитываем два раза
		{
			vReadSensor_delay1ms(5);
			if (digitalReadDirect(PIN_STEP_DIAG)) HP.raise_Error(ErrorCatalog::Code::kEEV_DRIVER, __FUNCTION__); // Контроль за работой драйвера ЭРВ
		}
#endif

        if(HP.is_compressor_on()) HP.checkCompressorFlows(false);
        HP.serviceHeatingSafety(); // Новое качество температур/расхода снимает котёл до следующего сервиса.
#ifdef SEVA  //Если определен лепестковый датчик протока - это переливная схема ТН - надо контролировать проток при работе
	if(HP.dRelay[RPUMPI].get_Relay())                                                                                             // Только если включен насос геоконтура  (PUMP_IN)
		if (HP.sInput[SEVA].get_Input()==SEVA_OFF) HP.raise_Error(ErrorCatalog::Code::kFLOW_LOW, "SEVA");                                        // Нет протока: ошибка останавливает ТН. НЕ return - это тело задачи, возврат из неё аварийный выход FreeRTOS
#endif

		//  Синхронизация часов с I2C часами если стоит соответсвующий флаг
		if(HP.get_updateI2C())  // если надо обновить часы из I2c
		{
			if(GetTickCount() - oldTime > (uint32_t)TIME_I2C_UPDATE) // время пришло обновляться надо Период синхронизации внутренних часов с I2C часами (сек)
			{
				uint32_t t = TimeToUnixTime(getTime_RtcI2C());       // Прочитать время из часов i2c тут проблема
				if(t) {
					rtcSAM3X8.set_clock(t);                		 // Установить внутренние часы по i2c; интервалы по Uptime_s сдвига не требуют
					ClockConfirmTime();
					{ char d_[NOW_DATE_LEN], t_[NOW_TIME_LEN]; journal.jprintf((const char*) "Sync from I2C RTC: %s %s\n", NowDateToStr(d_), NowTimeToStr(t_)); }
				} else {
					journal.jprintf("Error read I2C RTC\n");
				}
				oldTime = GetTickCount();
			}
		}
		checkSensorNotifications();
		//
		vReadSensor_delay1ms(TIME_READ_SENSOR - (int32_t)(GetTickCount() - ttime));     // Ожидать время нужное для цикла чтения

	}  // for
	vTaskDelete( NULL);
}

// Ждёт ms миллисекунд между шагами опроса датчиков, обслуживая текущие проверки.
// Значение не возвращает, во время ожидания отдаёт управление планировщику.
static void vReadSensor_delay1ms(int32_t ms)
{
	if(ms <= 0) return;
	if(ms < 10) {
		vTaskDelay(ms);
		return;
	}
	ms -= 10;
	uint32_t tm = GetTickCount();
	do {
#ifdef KEY_ON_OFF
		Panel_PollKey();
#endif
		int32_t tm2 = GetTickCount() - tm;
		if((tm2 -= ms) >= 0) {
			if(tm2 < 10) vTaskDelay(10 - tm2);
			break;
		}
		vTaskDelay(tm2 > -10 ? 3 : 10);
	} while(true);
}

// Задача UpdateHP управляет ТН, применяет расписание и выбирает профиль.
// Параметр FreeRTOS не используется, решения применяются к текущему состоянию HP.
void vUpdate(void *)
{
	bool badStateLogged = false; // Сообщение уже выдано в текущем эпизоде.
	#ifdef RPUMPB
	static uint32_t RPUMPBTick=0;
	#endif
	static uint8_t  Scheduler_check_day = 0;
	// Сохранение расписания отложено до освобождения I²C.
	static bool schedulerSavePending = false;
	for(;;)
	{
		Watchdog_Beat(WDT_UpdateHP);   // отметка живости для наблюдателя
		if(!Tasks.Task_vUpdate_run) {
			// Стоим, пока ТН не работает. Пуск ставит флаг и шлёт уведомление (Wake_UpdateHP); флаг проверяется
			// после каждого пробуждения, а таймаут в секунду держит отметку в наблюдателе и страхует от потери уведомления.
			ulTaskNotifyTake(pdTRUE, 1000 / portTICK_PERIOD_MS);
			continue;
		}
		if (HP.get_State()==pWORK_HP){ //Код обслуживания работы ТН выполняется только если состяние ТН - работа а вот расписание всегда выполняется
			// 1. Обновится, В это время команды управления не выполняются!!!!!
			if (SemaphoreTake(Tasks.xCommandSemaphore,0)==pdPASS)                                           // Семафор  захвачен
			{
				if (HP.get_State()==pWORK_HP)  HP.vUpdate();                                               // ТН работает и идет процесс контроля
				SemaphoreGive(Tasks.xCommandSemaphore);                                                       // Семафор отдан
			}
			// 2. Управление циркуляционным насосом ГВС
#ifdef RPUMPB
			{
				CirculIn ci;
				ci.allowed        = HP.scheduleBoiler() && HP.get_BoilerON();  // бойлер разрешён и разрешено греть по расписанию (или оно выключено)
				ci.boiler_mode    = HP.get_modWork() & pBOILER;
				ci.circulation    = HP.get_Circulation();
				ci.heating_boiler = (HP.dRelay[RCOMP].get_Relay() || HP.dFC.isfOnOff()) && HP.get_onBoiler();
				ci.relay_on       = HP.dRelay[RPUMPB].get_Relay();
				ci.work_ticks     = HP.get_CirculWork() * configTICK_RATE_HZ;
				ci.pause_ticks    = HP.get_CirculPause() * configTICK_RATE_HZ;
				ci.now            = xTaskGetTickCount();
				relayAct(HP.dRelay[RPUMPB], ClimateCirculStep(ci, &RPUMPBTick));   // решение - в ClimateControl
			}
#endif // #ifdef RPUMPB
		} // НЕ РЕЖИМ ОЖИДАНИЕ if HP.get_State()==pWORK_HP)

		if(!Tasks.Task_vUpdate_run) goto delayTask;/* continue;*/

		// 3. Расписание проверка всегда
		{  // error: jump to label [-fpermissive] GCC
			// Переключение расписания, когда текущий месяц и десятидневка совпадают; если пропустили из-за выключенного НК или работы,
			// то пропустили. Расписание выбирается один раз, если вручную перевыбрать, то еще раз автоматически выбираться не будет до следующего года
			if(HP.Schdlr.IsSchedulerOn()) {
				uint8_t d = rtcSAM3X8.get_days();
				if(Scheduler_check_day != d) {
					Scheduler_check_day = d;
					const uint8_t previous = HP.Schdlr.sch_data.Active;
					uint8_t selected = previous;
					if(Scheduler_AutoSelect(HP.Schdlr.sch_data.AutoSelectMonthWeek, MAX_CALENDARS, &selected, rtcSAM3X8.get_months(), d)) {
						// Сброс отметки автовыбора требует записи, даже если номер не сменился.
						if(selected != previous) HP.Schdlr.selectCalendar(selected);
						schedulerSavePending = true;
					}
				}
			}
			if(schedulerSavePending) schedulerSavePending = HP.Schdlr.save() == ErrorNumber(ErrorCatalog::Code::kI2C_BUSY);
			// Какой профиль ДОЛЖЕН быть сейчас активен и что для этого сделать - решение в SchedulerCalc
			int8_t _profile = HP.Schdlr.calc_active_profile();
			uint8_t _state = HP.get_State();
			switch(Scheduler_ProfileStep(_profile, HP.Prof.get_idProfile(), _state == pWORK_HP, _state == pWAIT_HP, HP.isCommand() == pEMPTY, false)) {
			case SCHDLR_DoWait:
				HP.sendCommand(pWAIT);
				break;
			case SCHDLR_DoResume:
				HP.sendCommand(pRESUME);
				break;
			case SCHDLR_DoSwitch: {
				int32_t _mode;
				if((_mode = HP.Prof.load_from_EEPROM_SaveON_mode(_profile)) >= 0) {
					bool frestart = Scheduler_NeedRestart(_mode, HP.get_modWork()); // Если направление работы ТН разное
					if(frestart) {
						HP.sendCommand(pWAIT);
						uint16_t i = DELAY_BEFORE_STOP_IN_PUMP + HP.Option.delayOffPump + 1;   // до 911 с: в uint8_t усекалось
						// Ждём отработки команды. Ожидание длиной до delayOffPump (до 900 с) - отмечаемся в наблюдателе
						// на каждом шаге, иначе предел UpdateHP в 120 с перезагружал контроллер посреди смены профиля.
						while(HP.isCommand()) { Watchdog_Sleep(WDT_UpdateHP, 1000); if(!--i) break; }
						if(!Tasks.Task_vUpdate_run) continue;
					}
					if(HP.switch_profile(_profile) < 0) journal.jprintf("Error load profile #%d\n", _profile);
					if(frestart) HP.sendCommand(pRESUME);
				}
				break;
			}
			}
		}
		// 4. Отработка пауз всегда они разные в зависимости от состояния ТН!!
delayTask:	// чтобы задача отдавала часть времени другим
		const auto hpState = HP.get_State();
		switch (hpState)  // Состояние ТН
		{
		case pOFF_HP:                          // 0 ТН выключен
		case pSTOPING_HP:                      // 2 Останавливается
			badStateLogged = false;
			journal.jprintf((const char*)" Stop task UpdateHP\n");
			Tasks.Task_vUpdate_run = false;
			break;
		case pSTARTING_HP: badStateLogged = false; Watchdog_Sleep(WDT_UpdateHP, 10000); break; // 1 Стартует  - этого не должно быть в этом месте
		case pWORK_HP:                           // 3 Работает   - анализ режима работы get_modWork()
			badStateLogged = false;
			if((HP.get_modWork() & pHEAT)) {	// Отопление
				if(HP.get_ruleHeat()==pHYSTERESIS)  Watchdog_Sleep(WDT_UpdateHP, TIME_CONTROL);    // Гистерезис
				else
					Watchdog_Sleep(WDT_UpdateHP, (uint32_t) HP.dFC.get_Uptime() * 1000);             // Время интегрирования ПИД  секунды
			} else if((HP.get_modWork() & pCOOL)) { // охлаждение
				if(HP.get_ruleCool()==pHYSTERESIS)  Watchdog_Sleep(WDT_UpdateHP, TIME_CONTROL);    // Гистерезис
				else
					Watchdog_Sleep(WDT_UpdateHP, (uint32_t) HP.dFC.get_Uptime() * 1000);             // Время интегрирования ПИД секунды
			} else if((HP.get_modWork() & pBOILER)) { // бойлер
				Watchdog_Sleep(WDT_UpdateHP, (uint32_t) HP.dFC.get_Uptime() * 1000);                 // Время интегрирования ПИД секунды
			} else { // Пауза
				Watchdog_Sleep(WDT_UpdateHP, TIME_CONTROL);                                         // Гистерезис
			}
			break;
		case pWAIT_HP:                          // 4 Ожидание ТН (расписание - пустое место)   проверям раз в 5 сек
		case pERROR_HP: 						// 5 Ошибка ТН
			badStateLogged = false;
			Watchdog_Sleep(WDT_UpdateHP, UPDATE_HP_WAIT_PERIOD);
			break;
		case pERROR_CODE:                       // 6 - Эта ошибка возникать не должна!
		default:
			if(!badStateLogged) {
				badStateLogged = true;
				HP.log_Event(ErrorCatalog::Code::kHARD_STATE, "HP",
				             {ErrorDetailKind::Local, static_cast<uint16_t>(hpState), 0});
			}
		} //  switch (HP.get_State())

		if(!Tasks.Task_vUpdate_run) continue;
		// Солнечный коллектор
	}// for
	vTaskDelete( NULL );
}

// Задача Управление ЭРВ, "UpdateEEV"
#ifdef EEV_DEF
// Ожидание пуска ЭРВ. Счётчик Task_UpdateEEV_gen растёт при каждом пуске компрессора; eevSeen - сколько пусков
// задача уже учла. Ожидание кончается, когда появился новый пуск; таймаут в секунду даёт отметку в наблюдателе.
static uint32_t eevSeen = 0; // Номер последнего пуска, учтённого задачей ЭРВ.

// Ждёт нового поколения пуска компрессора и обновляет eevSeen.
// Аргументов и результата нет, во время ожидания задача отмечается у watchdog.
static void eevWaitStart(void)
{
	while(__atomic_load_n(&Tasks.Task_UpdateEEV_gen, __ATOMIC_ACQUIRE) == eevSeen) {
		Watchdog_Beat(WDT_UpdateEEV);
		ulTaskNotifyTake(pdTRUE, 1000 / portTICK_PERIOD_MS);
	}
	eevSeen = __atomic_load_n(&Tasks.Task_UpdateEEV_gen, __ATOMIC_ACQUIRE);
}

// Ведёт регулирование ЭРВ после пуска компрессора и отмечается у watchdog.
// Аргумент FreeRTOS не используется, результат применяется к ЭРВ.
void vUpdateEEV(void *)
{
	eevWaitStart();   // до первого пуска компрессора ЭРВ не управляется
	// Отметки живости для наблюдателя стоят в точках блокировки - в каждом
	// Watchdog_Sleep, - а не в начале for. Начало for рабочий путь задачи
	// проходит один раз: и ожидание delayOnPid, и цикл ПИД ниже замкнуты
	// внутри витка. Подробности - у Watchdog_Sleep.
	for(;;) {
		while(!(HP.get_startCompressor() && (Uptime_s() - HP.get_startCompressor() > HP.dEEV.get_delayOnPid() && HP.dEEV.get_delayOnPid() != 255))) { // ЭРВ контролирует если прошла задержка после включения компрессора (пауза перед началом работы ПИД) и задержка != 255
			// delayOnPid == 255 означает "ПИД ЭРВ отключён совсем", и условие
			// выхода выше при этом не становится истинным никогда. Без явной
			// проверки задача не доходит до ветки останова и продолжает двигать
			// ЭРВ уже при выключенном ТН. Пока пауза не отмечалась, это
			// кончалось перезагрузкой по молчанию задачи - то есть было видно;
			// теперь, когда отмечается, осталось бы незаметным.
			// При любом другом значении delayOnPid условие ложно всегда, и
			// поведение задачи не меняется ни на шаг.
			if(HP.dEEV.get_delayOnPid() == 255 && !HP.is_compressor_on()) break;
			Watchdog_Sleep(WDT_UpdateEEV, TIME_EEV_BEFORE_PID); // Период управления ЭРВ (цикл управления)
			if(GETBIT(HP.dEEV.get_flags(), fEEV_StartPosByTemp)) { // Скорректировать ЭРВ по температуре подачи
				HP.dEEV.set_EEV(HP.dEEV.get_StartPos());
			}
		}
		// DOP истёк, но переход на стартовую позицию ещё может продолжаться.
		// Не рассчитывать первую коррекцию от промежуточного положения клапана.
		while(HP.dEEV.stepperEEV.isBusy()) {
			Watchdog_Sleep(WDT_UpdateEEV, TIME_EEV_BEFORE_PID);
		}
		HP.dEEV.resetPID();
		// Рабочий цикл ПИД: пока компрессор работает, повторяем итерацию, не
		// возвращаясь к ожиданию delayOnPid и не сбрасывая ПИД. Цикл явный (без goto
		// назад через весь блок): начала for он не достигает. Равносильность прежней форме
		// с goto проверена перебором: tests/test_eev_flow.cpp.
		while(HP.is_compressor_on()) {
			HP.dEEV.CorrectOverheat();
			// Обновить и выполнить итерацию по контролю ЭРВ Для алгоритма таблица передаем СРЕДНИЕ (IN+OUT)/2 температуры
			HP.dEEV.Update();
			// Штатная пауза (в зависимости от настроек). Неположительный период
			// проверяется явно: иначе такое значение уходило в vTaskDelay как
			// огромное беззнаковое и задача замолкала до перезагрузки, то есть
			// ошибка настройки была видна. С нарезкой сна она стала бы не видна -
			// задача отмечалась бы каждые 5 с, вися при этом на полвека.
			Watchdog_Sleep(WDT_UpdateEEV, HP.dEEV.get_PID_time() > 0 ? (uint32_t) HP.dEEV.get_PID_time() * 1000 : TIME_EEV);  // ПИД
		}
		switch((uint8_t)HP.get_State()) {
		case pOFF_HP:
		case pSTOPING_HP:
		case pWAIT_HP:
			// Если компрессор не работает, то остановить задачу Обновления ЭРВ
			// Пуски считает счётчик (Wake_UpdateEEV). Все пуски до этой точки учитывает проверка компрессора ниже:
			// счётчик растёт только после его включения. Пуск после этой точки изменит счётчик и прервёт ожидание.
			eevSeen = __atomic_load_n(&Tasks.Task_UpdateEEV_gen, __ATOMIC_ACQUIRE);
			if(HP.is_compressor_on()) continue;   // компрессор успели включить снова: идём в рабочий цикл
			journal.jprintf((const char*) " Stop task UpdateEEV\n");
			eevWaitStart();
			continue; // продолжение задачи работы ЭРВ начинается с этого места, по этому сразу на начало цикла контроля
		}
		Watchdog_Sleep(WDT_UpdateEEV, TIME_EEV);
	} // for
	vTaskDelete( NULL);
}
#endif

#ifdef EEV_DEF
// Исполняет движения шаговика ЭРВ по очереди команд.
// Аргумент FreeRTOS не используется, задача меняет положение ЭРВ и питание обмоток.
void vUpdateStepperEEV(void *)
{
	for(;;) {
		Watchdog_Beat(WDT_StepperEEV);
		if(!HP.dEEV.stepperEEV.isBusy()) {
			if(!HP.dEEV.get_HoldMotor()) HP.dEEV.stepperEEV.off();
			// Уведомление, пришедшее между проверкой и ожиданием, сохраняется.
			ulTaskNotifyTake(pdTRUE, 1000 / portTICK_PERIOD_MS);
			continue;
		}
		int16_t position;
		if(HP.dEEV.stepperEEV.driveOne(position)) {
			Watchdog_Sleep(WDT_StepperEEV, HP.dEEV.stepperEEV.step_delay);
		}
	} // for
	vTaskDelete( NULL);
}
#endif

// Исполняет команды из очереди ТН и отмечается у watchdog.
// Аргумент FreeRTOS не используется, состояние ТН меняют исполнители команд.
void vUpdateCommand(void *)
{
	for(;;) {
		Watchdog_Beat(WDT_CommandHP);   // отметка живости для наблюдателя
		// Ждём уведомление от sendCommand, но не дольше секунды: задача отмечается в наблюдателе и не спит вечно.
		// Уведомление, пришедшее до ожидания, не теряется - ожидание завершится сразу.
		ulTaskNotifyTake(pdTRUE, 1000 / portTICK_PERIOD_MS);
		if(HP.takeCommand()) HP.runCommand();      // runCommand сама выбирает остальные команды из очереди
	}
	vTaskDelete( NULL);
}

// Обслуживает циркуляцию, котёл, статистику, сторожевой таймер и дисплей.
// Аргумент задачи не используется. Применяет защиты перед выводом диагностики.
void vServiceHP(void *)
{
#ifdef NEXTION
	static uint32_t NextionTick = 0;
#endif
	static uint8_t  task_updstat_countm = rtcSAM3X8.get_minutes();
	static TickType_t timer_sec = xTaskGetTickCount(), timer_idle = 0, timer_total = 0;
	for(;;) {
		Watchdog_Beat(WDT_ServiceHP);   // отметка живости для наблюдателя
		STORE_DEBUG_INFO(70);
		register uint32_t t = xTaskGetTickCount();
		if(t - timer_sec >= 1000) { // 1 sec
            HP.serviceCirculation(); // Дедлайны и удержание насоса — до журналов/статистики.
            HP.serviceHeatingSafety(); // Действующий RHEAT проверяется и между итерациями ПИД.
            HP.serviceHeatingJournal(); // Факты выхода и MODW выводятся после защит, вне IRQ.
			Watchdog_Supervise(t);
			ServiceWarningsPoll();
			if(GPBR->SYS_GPBR[GPBR_BOOT] && t > BOOT_HEALTHY_S * 1000UL) GPBR->SYS_GPBR[GPBR_BOOT] = 0;   // проработали без перезагрузки - счёт аварийных подряд с нуля
			{	// Счётчик повторных пусков: час работы без ошибок - попытки снова все (раньше обнулялся только ручным пуском)
				static RepeatWatch repeat_watch = { 0 };
				if(Error_RepeatReset(repeat_watch, HP.num_repeat, HP.get_State() == pWORK_HP && HP.get_errcode() == OK, t, REPEAT_RESET_S * 1000UL)) {
					journal.jprintf("Repeat start counter reset: %d attempts used, %d h without errors\n", HP.num_repeat, REPEAT_RESET_S / 3600);
					HP.num_repeat = 0;
				}
			}
#ifdef TEST_KERNEL_FAULT
			if(t > 120000UL) configASSERT(0);                                            // стенд: провал configASSERT -> errorBlink -> аварийный хук
#endif
			journal.Drain();      // выгрузить пачку журнала в EEPROM, см. JournalBuf.h
			extern TickType_t xTickCountZero;
			TickType_t ttmpt = t - xTickCountZero - timer_total;
			if(ttmpt > 5000) {
				if(t < timer_sec) {
					vTaskResetRunTimeCounters();
					timer_idle = timer_total = 0;
				} else {
					TickType_t ttmp = timer_idle;
					Diag.CPU_LOAD = 100 - (((timer_idle = vTaskGetRunTimeCounter(xTaskGetIdleTaskHandle())) - ttmp) / (ttmpt / 100UL));
					timer_total = t - xTickCountZero;
				}
			}
			timer_sec = t;
			{	// История на SD: раз в минуту, а в окне детализации ВКЛ/ВЫКЛ компрессора каждые HISTORY_DETAIL_PERIOD секунд.
				// Хвост окна после останова пишется и тогда, когда ТН уже выключен.
				static HistoryDetail hist_detail;
				static HistoryTick hist_tick;
				uint32_t now = rtcSAM3X8.unixtime();
				bool open = GETBIT(HP.Option.flags2, f2HistoryDetail) &&
						HistoryDetailUpdate(hist_detail, HP.get_State() == pSTARTING_HP, HP.is_compressor_on(), now, HISTORY_DETAIL_DURATION);
				if(open && !Stats.HistoryDetailRoom()) open = false;
				if(HistoryDue(hist_tick, now, open, HISTORY_DETAIL_PERIOD) && (open || HP.IsWorkingNow())) Stats.History();
				Stats.HistoryFlushPending();
			}
			if(HP.IsWorkingNow()) {
				if(((Charts_when_comp_on && HP.is_compressor_on()) || (!Charts_when_comp_on && HP.get_State() != pOFF_HP)) && ++task_updstat_chars >= HP.get_tChart()) { // пришло время
					task_updstat_chars = 0;
					STORE_DEBUG_INFO(71);
					HP.updateChart();                                       // Обновить графики
					STORE_DEBUG_INFO(72);
				}
				uint8_t m = rtcSAM3X8.get_minutes();
				if(m != task_updstat_countm) { 								// Через 1 минуту
					task_updstat_countm = m;
					STORE_DEBUG_INFO(73);
					HP.updateCount();                                       // Обновить счетчики моточасов
					STORE_DEBUG_INFO(74);
					if(task_updstat_countm == 59) HP.save_motoHour();		// сохранить раз в час
				}
				STORE_DEBUG_INFO(75);
			}
			STORE_DEBUG_INFO(76);
			Stats.CheckCreateNewFile();
		}
		STORE_DEBUG_INFO(77);
#ifdef NEXTION
		myNextion.readCommand();                 // прочитать сообщения от дисплея
		STORE_DEBUG_INFO(78);
		if(xTaskGetTickCount() - NextionTick > NEXTION_UPDATE) {
			STORE_DEBUG_INFO(79);
			myNextion.Update();                  // Обновление дисплея
			STORE_DEBUG_INFO(80);
			NextionTick = xTaskGetTickCount();
		}
#endif
		vTaskDelay(NEXTION_READ / portTICK_PERIOD_MS); // задержка чтения уменьшаем загрузку процессора. Прежде считалась разность GetTickCount() (мс от включения) и timer_sec (тики планировщика): шкалы разные, результат всегда был NEXTION_READ
	}
	vTaskDelete(NULL);
}
