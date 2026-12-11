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
 * Веб-API контроллера: диспетчер /api (ver, meta, get, set, do, chart), группы параметров,
 * действия и узкий путь удалённых датчиков IP. Протокол - tools/api/spec.md, ядро разбора
 * и записи - ParamRegistry.cpp, таблицы остальных параметров лежат рядом с классами-владельцами.
 *
 * Разбора команд вида "GET /&команда&&" (parserGET) нет: из старых адресов живы только
 * три команды удалённых датчиков IP (sensorIpRequest), остальные получают 404.
 *
 * HeatPump.h тянет Constant.h, а с ним Config.h, поэтому условия
 * конфигурации разрешаются так же, как в главной единице трансляции.
 */
#include "../core/HeatPump.h"     // HeatPump, HP, устройства и датчики
#include "WebShared.h"    // Socket[], Watchdog_StatWeb, get_Counts
#include "Network.h"      // initW5500, sendBufferRTOS, socketInfo, nameWiznet
#include "../core/Rtos.h"         // Watchdog_AliveHere при чтении настроек Omron
#include "../core/Protections.h"
#include "../log/Statistics.h"   // Stats, имена файлов статистики
#include "../hw/Clock.h"        // get_NTP_result: итог последней синхронизации времени
#include "../util/Util.h"         // _itoa, ftoa, dptoa, byteToHex, addressToHex
#include "../hw/Board.h"
#include <new>
#include <SerialFlash.h>          // объём флеш для sys.spi


// Системная информация для разработчика: «подпись|значение;...», разделы - строки <b>…</b>. Источник ключа sys.info.
static int spiBusMHz(SpiDev d) { const uint8_t scbr = spiBusScbr(d); return scbr ? (int) (F_CPU / 1000000UL / scbr) : 0; }

// Дописывает системные сведения, состояние ТН и счётчики в выходной буфер strReturn.
// Возвращаемого значения нет.
static void sysInfoText(char *strReturn)
{
	strcat(strReturn,"Источник загрузкки web интерфейса |");
	switch (HP.get_SourceWeb())
	{
	case pMIN_WEB:   strcat(strReturn,"internal;"); break;
	case pSD_WEB:    strcat(strReturn,"SD card;"); break;
	case pFLASH_WEB: strcat(strReturn,"SPI Flash;"); break;
	default:         strcat(strReturn,"unknown;"); break;
	}

	strcat(strReturn, "Входное напряжение питания контроллера, V|");
	#ifdef VCC_CONTROL  // если разрешено чтение напряжение питания
	_ftoa(strReturn,(float)Diag.AdcVcc/K_VCC_POWER,2);strcat(strReturn,";");
	#else
	strReturn += m_snprintf(strReturn += strlen(strReturn), 256, "%sесли < %.1d - сброс;", Is_otg_vbus_high() ? "+USB, " : "", ((SUPC->SUPC_SMMR & SUPC_SMMR_SMTH_Msk) >> SUPC_SMMR_SMTH_Pos) + 19);
	#endif
	strReturn += m_snprintf(strReturn += strlen(strReturn), 256, "Режим safeNetwork (%sадрес:%d.%d.%d.%d шлюз:%d.%d.%d.%d, не спрашивать пароль)|%s;", defaultDHCP ?"DHCP, ":"",defaultIP[0],defaultIP[1],defaultIP[2],defaultIP[3],defaultGateway[0],defaultGateway[1],defaultGateway[2],defaultGateway[3],HP.safeNetwork ?cYes:cNo);

	#ifdef DRV_EEV_L9333          // Контроль за работой драйвера ЭРВ
	strcat(strReturn,"Контроль за работой драйвера ЭРВ |");
	if (digitalReadDirect(PIN_STEP_DIAG))  strcat(strReturn,"Error L9333;"); else strcat(strReturn,"Normal;");
	#endif
	m_snprintf(strReturn+strlen(strReturn), 256, "Состояние FreeRTOS при старте (task+err_code) <sup>2</sup>|0x%04X;", lastErrorFreeRtosCode);

	// Замер запаса наблюдателя задач: одной строкой худшая задача.
	// Вся таблица - отдельным запросом get_sysWDT, чтобы не раздувать
	// этот ответ: здесь он и так близок к размеру outBuf.
	{
		uint16_t wdt_pc; const char *wdt_worst = Watchdog_Worst(&wdt_pc);
		m_snprintf(strReturn += strlen(strReturn), 256,
		           "Наблюдатель задач: худший запас (get_sysWDT - все)|%s, %d%% предела;",
		           wdt_worst, wdt_pc);
	}

	startSupcStatusReg |= SUPC->SUPC_SR;                                  // Копим изменения
	m_snprintf(strReturn += strlen(strReturn), 256, "Регистры контроллера питания (SUPC) SAM3X8E [SUPC_SMMR SUPC_MR SUPC_SR]|0x%08X %08X %08X", (unsigned int)(SUPC->SUPC_SMMR), (unsigned int)(SUPC->SUPC_MR), (unsigned int)(startSupcStatusReg));  // Регистры состояния контроллера питания
	if((startSupcStatusReg & SUPC_SR_SMS)==SUPC_SR_SMS_PRESENT) strcat(strReturn," bad VDDIN!");
	strcat(strReturn,";");

	// Вывод строки статуса
	strReturn += m_snprintf(strReturn += strlen(strReturn), 256, "Строка статуса ТН <sup>4</sup>|State:%d modWork:%X[%s]", HP.get_State(), HP.get_modWork(), Ret_Text(HP.get_ret()));
	strcat(strReturn,";");

	strcat(strReturn,"<b> Времена</b>|;");
	strcat(strReturn,"Текущее время|"); DecodeTimeDate(rtcSAM3X8.unixtime(),strReturn); strcat(strReturn,";");
	strcat(strReturn,"Время последнего включения ТН|");DecodeTimeDate(HP.get_startTime(),strReturn);strcat(strReturn,";");
	// Отметки ниже - время работы (Uptime_s), в дату их переводит Uptime_ToWall
	const uint32_t up = Uptime_s(), wall = rtcSAM3X8.unixtime();
	strcat(strReturn,"Время текущего состояния ТН|");DecodeTimeDate(Uptime_ToWall(HP.get_command_completed(), up, wall),strReturn);strcat(strReturn,";");
	strcat(strReturn,"Время старта компрессора|");DecodeTimeDate(Uptime_ToWall(HP.get_startCompressor(), up, wall),strReturn);strcat(strReturn,";");
	strcat(strReturn,"Время останова компрессора|");DecodeTimeDate(Uptime_ToWall(HP.get_stopCompressor(), up, wall),strReturn);strcat(strReturn,";");
	strcat(strReturn,"Время сохранения текущих настроек ТН|");DecodeTimeDate(HP.get_saveTime(),strReturn);strcat(strReturn,";");

	strcat(strReturn,"<b> Счетчики ошибок</b>|;");
	strcat(strReturn,"Счетчик текущего числа повторных попыток пуска ТН|");
	if(HP.get_State()==pWORK_HP) { _itoa(HP.num_repeat,strReturn);strcat(strReturn,";");} else strcat(strReturn,"0;");
	strcat(strReturn,"Счетчик \"Потеря связи с "); strcat(strReturn,nameWiznet);strcat(strReturn,"\", повторная инициализация  <sup>3</sup>|");_itoa(Diag.netChipResetCount,strReturn);strcat(strReturn,";");
	strcat(strReturn,"Счетчик числа сбросов мютекса захвата шины SPI|");_itoa(Diag.num_resMutexSPI,strReturn);strcat(strReturn,";");
	strcat(strReturn,"Счетчик числа сбросов мютекса захвата шины I2C|");_itoa(Diag.num_resMutexI2C,strReturn);strcat(strReturn,";");
	strcat(strReturn,"Попыток взять замок при остановленном планировщике (должно быть 0)|");_itoa(Diag.num_semSuspended,strReturn);strcat(strReturn,";");
	strcat(strReturn,"Счетчик числа повторных соединений MQTT клиента|");_itoa(Diag.num_resMQTT,strReturn);strcat(strReturn,";");
	strcat(strReturn,"Счетчик неудачных ping|");_itoa(Diag.num_resPing,strReturn);strcat(strReturn,";");
	strcat(strReturn,"Чтений по DMA шины SPI с таймаутом (должно быть 0)|");_itoa(Diag.num_dmaTimeout,strReturn);strcat(strReturn,";");
	strcat(strReturn,"Переполнений приёмника SPI при чтении по DMA (должно быть 0)|");_itoa(Diag.num_dmaOverrun,strReturn);strcat(strReturn,";");
	strcat(strReturn,"Операций DMA, закончившихся во время вытеснения потока|");_itoa(spiBusStat.dmaLate,strReturn);strcat(strReturn,";");
	#ifdef USE_ELECTROMETER_SDM
	strcat(strReturn,"Счетчик числа ошибок чтения электро-счетчика|");_itoa(HP.dSDM.get_numErr(),strReturn);strcat(strReturn,";");
	#endif
	if (HP.dFC.get_present()) strcat(strReturn,"Счетчик числа ошибок чтения частотного преобразователя (RS485)|");_itoa(HP.dFC.get_numErr(),strReturn);strcat(strReturn,";");
	strcat(strReturn,"Счетчик числа ошибок чтения датчиков температуры (DS18x20)|");_itoa(HP.get_errorReadDS18B20(),strReturn);strcat(strReturn,";");

	strcat(strReturn,"<b> Глобальные счетчики (Всего за весь период)</b>|;");
	strcat(strReturn,"Время сброса счетчиков|");DecodeTimeDate(HP.get_motoHour()->D1,strReturn);strcat(strReturn,";");
	strcat(strReturn,"Часы работы ТН (час)|");_ftoa(strReturn,(float)HP.get_motoHour()->H1/60.0f,1);strcat(strReturn,";");
	strcat(strReturn,"Часы работы компрессора ТН (час)|");_ftoa(strReturn,(float)HP.get_motoHour()->C1/60.0f,1);strcat(strReturn,";");
	strcat(strReturn,"Потребленная энергия ТН (кВт*ч)|");_dtoa(strReturn, HP.get_motoHour()->E1 / 1000, 3);strcat(strReturn,";");
	#ifdef  FLOWCON
	if(HP.sTemp[TCONING].get_present() & HP.sTemp[TCONOUTG].get_present()) {
		strcat(strReturn,"Выработанная энергия ТН (кВт*ч)|");_dtoa(strReturn, HP.get_motoHour()->P1 / 1000, 3);strcat(strReturn,";"); // Если есть оборудование
	}
	#endif
	strcat(strReturn,"<b> Сезонные счетчики</b>|;");
	strcat(strReturn,"Время сброса сезонных счетчиков ТН|");DecodeTimeDate(HP.get_motoHour()->D2,strReturn);strcat(strReturn,";");
	strcat(strReturn,"Часы работы ТН за сезон (час)|");_ftoa(strReturn,(float)HP.get_motoHour()->H2/60.0f,1);strcat(strReturn,";");
	strcat(strReturn,"Часы работы компрессора ТН за сезон (час)|");_ftoa(strReturn,(float)HP.get_motoHour()->C2/60.0f,1);strcat(strReturn,";");
	strcat(strReturn,"Потребленная энергия ТН за сезон (кВт*ч)|");_dtoa(strReturn, HP.get_motoHour()->E2 / 1000, 3);strcat(strReturn,";");
	#ifdef  FLOWCON
	if(HP.sTemp[TCONING].get_present() & HP.sTemp[TCONOUTG].get_present()) {
		strcat(strReturn,"Выработанная энергия ТН за сезон (кВт*ч)|");_dtoa(strReturn, HP.get_motoHour()->P2 / 1000, 3);strcat(strReturn,";"); // Если есть оборудование
	}
	#endif

	strcat(strReturn,"<b> Статистика за день</b>|;");
	strReturn += strlen(strReturn);
	Stats.StatsWebTable(strReturn);
}

static void wc_CONST(char *strReturn)
{
		WEB_STORE_DEBUG_INFO(25);
		strcat(strReturn,"VERSION|Версия прошивки|");strcat(strReturn,VERSION);strcat(strReturn,";");
		strcat(strReturn,"__DATE__ __TIME__|Дата и время сборки прошивки|");strcat(strReturn,__DATE__);strcat(strReturn," ");strcat(strReturn,__TIME__) ;strcat(strReturn,";");
		strcat(strReturn,"CONFIG_NAME|Имя конфигурации|");strcat(strReturn,CONFIG_NAME);strcat(strReturn,";");
		strcat(strReturn,"CONFIG_NOTE|");strcat(strReturn,CONFIG_NOTE);strcat(strReturn,"|;");
		strcat(strReturn,"I2C_SPEED|Частота работы шины I2C (кГц)|"); _itoa(I2C_SPEED/1000,strReturn); strcat(strReturn,";");
		strcat(strReturn,"UART_SPEED|Скорость отладочного порта (бод)|");_itoa(UART_SPEED,strReturn);strcat(strReturn,";");
		strcat(strReturn,"WDT_TIME|Период сторожевого таймера, 0 - нет (сек)|");_itoa(WDT_TIME,strReturn);strcat(strReturn,";");
		strcat(strReturn,"MODBUS_PORT_NUM|Используемый порт для обмена по Modbus RTU|Serial");
		if(&MODBUS_PORT_NUM==&Serial1) strcat(strReturn,cOne);
		else if(&MODBUS_PORT_NUM==&Serial2) strcat(strReturn,"2");
		else if(&MODBUS_PORT_NUM==&Serial3) strcat(strReturn,"3");
		else strcat(strReturn,"?");
		strcat(strReturn,";");
		strcat(strReturn,"MODBUS_PORT_SPEED|Скорость обмена (бод) / формат|");_itoa(MODBUS_PORT_SPEED,strReturn);strcat(strReturn," / 8N1;");
		strcat(strReturn,"MODBUS_TIME_WAIT|Максимальное время ожидания освобождения порта (мсек)|");_itoa(MODBUS_TIME_WAIT,strReturn);strcat(strReturn,";");
		// Инвертор
		strcat(strReturn,"DEVICEFC|Поддержка инвертора для компрессора|");
		if (HP.dFC.get_present())
		{
			strcat(strReturn,HP.dFC.get_name());strcat(strReturn,";");
			strcat(strReturn,"FC_MODBUS_ADR|Адрес инвертора на шине Modbus RTU|");strcat(strReturn,byteToHex(FC_MODBUS_ADR));strcat(strReturn,";");
		}
		else strcat(strReturn,"Нет;");
		// NEXTION
		strcat(strReturn,"NEXTION|Использование дисплея Nextion|");
#ifdef NEXTION
		strcat(strReturn,"ON;");
#else
		strcat(strReturn,"OFF;");
#endif
		strcat(strReturn,"NEXTION_PORT|Порт подключения дисплея Nextion|Serial");
		if(&NEXTION_PORT==&Serial1) strcat(strReturn,cOne);
		else if(&NEXTION_PORT==&Serial2) strcat(strReturn,"2");
		else if(&NEXTION_PORT==&Serial3) strcat(strReturn,"3");
		else strcat(strReturn,"?");
		strcat(strReturn,";");
		strcat(strReturn,"NEXTION_PORT_SPEED|Скорость обмена (бод)|");_itoa(NEXTION_PORT_SPEED,strReturn);strcat(strReturn,";");

		// Карта
		m_snprintf(strReturn + strlen(strReturn), 128, "SD_FAT_VERSION|Версия библиотеки SdFat|%s;", SD_FAT_VERSION);
		m_snprintf(strReturn + strlen(strReturn), 128, "USE_SD_CRC|SD - Использовать проверку CRC|%c;", USE_SD_CRC ? '0'+USE_SD_CRC : USE_SD_CRC_FOR_WRITE ? 'W' : '-');

		// Сетевые параметры, имена строк sys.const сохранены для совместимости.
		strcat(strReturn,"W5200_THREAD|Число потоков для сетевого чипа (web сервера) "); strcat(strReturn,nameWiznet);strcat(strReturn,"|");_itoa(WEB_THREAD_COUNT,strReturn);strcat(strReturn,";");
		strcat(strReturn,"W5200_TIME_WAIT|Время ожидания захвата мютекса, для управления потоками (мсек)|");_itoa( NET_LOCK_WAIT_MS,strReturn);strcat(strReturn,";");
		strcat(strReturn,"STACK_vWebX|Размер стека для задачи одного web потока "); strcat(strReturn,nameWiznet);strcat(strReturn," (х4 байта)|");_itoa(STACK_vWebX,strReturn);strcat(strReturn,";");
		strcat(strReturn,"W5200_NUM_PING|Число попыток пинга до определения потери связи |");_itoa(NET_PING_ATTEMPTS,strReturn);strcat(strReturn,";");
		strcat(strReturn,"W5200_MAX_LEN|Размер аппаратного буфера  сетевого чипа "); strcat(strReturn,nameWiznet);strcat(strReturn," (байт)|");_itoa(NET_CHUNK_SIZE,strReturn);strcat(strReturn,";");
		// FreeRTOS
		strcat(strReturn,"configTICK_RATE_HZ|Квант времени системы FreeRTOS (мкс)|");_itoa(configTICK_RATE_HZ,strReturn);strcat(strReturn,";");

		strcat(strReturn,"TIME_READ_SENSOR|Период опроса датчиков (мсек)|");_itoa(TIME_READ_SENSOR,strReturn);//strcat(strReturn,";");
		ADD_WEBDELIM(strReturn);  return;
}

static void wc_CONST1(char *strReturn)
{
		strcat(strReturn,"TIME_CONTROL|Период управления тепловым насосом (мсек)|");_itoa(TIME_CONTROL,strReturn);strcat(strReturn,";");
		strcat(strReturn,"TIME_WEB_SERVER|Период опроса web сервера "); strcat(strReturn,nameWiznet);strcat(strReturn," (мсек)|");_itoa(TIME_WEB_SERVER,strReturn);strcat(strReturn,";");
		strcat(strReturn,"TIME_I2C_UPDATE |Период синхронизации внутренних часов с I2C часами (мсек)|");_itoa(TIME_I2C_UPDATE,strReturn);strcat(strReturn,";");
		// i2c
		strcat(strReturn,"I2C_COUNT_EEPROM|Адрес внутри чипа I2C с которого пишется счетчики ТН|"); strcat(strReturn,uint16ToHex(I2C_COUNT_EEPROM)); strcat(strReturn,";");
		strcat(strReturn,"I2C_SETTING_EEPROM|Адрес внутри чипа I2C с которого пишутся настройки ТН|"); strcat(strReturn,uint16ToHex(I2C_SETTING_EEPROM)); strcat(strReturn,";");
		strcat(strReturn,"I2C_PROFILE_EEPROM|Адрес внутри чипа I2C с которого пишется профили ТН|"); strcat(strReturn,uint16ToHex(I2C_PROFILE_EEPROM)); strcat(strReturn,";");
		// Датчики
		strcat(strReturn,"P_NUMSAMLES|Число значений для усреднения показаний давления|");_itoa(P_NUMSAMLES,strReturn);strcat(strReturn,";");
		strcat(strReturn,"T_NUMSAMLES|Число значений для усреднения показаний температуры|");_itoa(T_NUMSAMLES,strReturn);strcat(strReturn,";");
		strcat(strReturn,"GAP_TEMP_VAL|Допустимая разница показаний между двумя считываниями (°C)|");_dtoa(strReturn, GAP_TEMP_VAL, 2);strcat(strReturn,";");
		strcat(strReturn,"MAX_TEMP_ERR|Максимальная систематическая ошибка датчика температуры (°C)|");_dtoa(strReturn, MAX_TEMP_ERR, 2);strcat(strReturn,";");
		// Удаленные датчики
		strcat(strReturn,"SENSOR_IP|Использование удаленных датчиков|");
#ifdef SENSOR_IP
		strcat(strReturn,"ON;");
		strcat(strReturn,"IPNUMBER|Максимальное число удаленных датчиков, нумерация начинается с 1|");_itoa(IPNUMBER,strReturn);strcat(strReturn,";");
		strcat(strReturn,"UPDATE_IP|Максимальное время между посылками данных с удаленного датчика (сек)|");_itoa(UPDATE_IP,strReturn);strcat(strReturn,";");
#else
		strcat(strReturn,"OFF;");
#endif
#ifdef VCC_CONTROL  // если разрешено чтение напряжение питания
		strcat(strReturn,"K_VCC_POWER|Коэффициент пересчета для канала контроля напряжения питания (отсчеты/В)|");
		_ftoa(strReturn,(float)K_VCC_POWER,2);strcat(strReturn,";");
#endif
		// SALMONELLA
		strcat(strReturn,"SALMONELLA_DAY|День недели когда проводится обеззараживание ГВС (1-понедельник)|");_itoa(SALMONELLA_DAY,strReturn);strcat(strReturn,";");
		strcat(strReturn,"SALMONELLA_HOUR|Час когда начинаятся обеззарживание ГВС|");_itoa(SALMONELLA_HOUR,strReturn);strcat(strReturn,";");
		strcat(strReturn,"SALMONELLA_TEMP|Целевая температура обеззараживания ГВС (°C)|");_dtoa(strReturn, SALMONELLA_TEMP, 2);strcat(strReturn,";");
		// ЭРВ
#ifdef EEV_DEF
		strcat(strReturn,"EEV_INVERT|Инвертирование направления движения ЭРВ (по выходам)|");
#ifdef EEV_INVERT
		strcat(strReturn,"ON;");
#else
		strcat(strReturn,"OFF;");
#endif
		strcat(strReturn,"EEV_PHASE|Управляющая последовательность ЭРВ (фазы движения)|");
// Часовой: если StepMotorPhase.h не включён, препроцессор посчитает ВСЕ
// имена PHASE_* нулями, сравнение ниже окажется истинным, и сборка молча
// возьмёт не ту последовательность фаз ЭРВ. Неопределённые имена равны
// друг другу - на этом их и ловим.
#if PHASE_4 == PHASE_8s
#error "PHASE_* не определены: нужен #include \"StepMotorPhase.h\" до сравнений с EEV_PHASE"
#endif
#if EEV_PHASE==PHASE_8s
		strcat(strReturn,"8 фаз, полушаг;");
#elif EEV_PHASE==PHASE_8
		strcat(strReturn,"8 фаз, шаг;");
#elif EEV_PHASE==PHASE_4
		strcat(strReturn,"4 фазы, шаг;");
#else
		strcat(strReturn,"Ошибочная;");
#endif
#endif   // EEV
		strcat(strReturn,"MQTT_NUM_ERR_OFF|Число ошибок отправки подряд при котором отключается сервис MQTT (флаг сбрасывается)|");_itoa(MQTT_NUM_ERR_OFF,strReturn);strcat(strReturn,";");

		strcat(strReturn,"DEMO|Режим демонстрации (эмуляция датчиков)|");
#ifdef DEMO
		strcat(strReturn,"ON;");
#else
		strcat(strReturn,"OFF;");
#endif
		strcat(strReturn,"VER_SAVE|Версия формата сохраненных данных в I2C памяти|");
		_itoa(VER_SAVE,strReturn);
		// Фактическая версия прочитанных данных может отличаться от той, которой
		// прошивка пишет: до первого сохранения в памяти лежит прежний формат.
		if(VER_SAVE != HP.Option.ver) { strcat(strReturn," (в памяти "); _itoa(HP.Option.ver, strReturn); strcat(strReturn,")"); }
		strcat(strReturn,";");
		strcat(strReturn,"STAT_FREE_RTOS|Накопление статистики FreeRTOS (отладка)|");
#ifdef STAT_FREE_RTOS
		strcat(strReturn,"ON;");
#else
		strcat(strReturn,"OFF;");
#endif
		strcat(strReturn,"CHART_POINT|Максимальное число точек графиков|");_itoa(CHART_POINT,strReturn);strcat(strReturn,";");
		strcat(strReturn,"I2C memory|Микросхема памяти и место хранения журнала|");
		strcat(strReturn,I2C_MEMORY_NAME);
		strcat(strReturn, i2c_mem_check_note());
		strcat(strReturn,";");
		strcat(strReturn,"JOURNAL_LEN|Размер кольцевого буфера системного журнала (байт)|");_itoa(JOURNAL_LEN,strReturn);//strcat(strReturn,";");
		ADD_WEBDELIM(strReturn) ;
		return;
}


// ---------------------------------------------------------------------------
// Удалённые датчики IP (WiFi): узкий путь вне parserGET и вне нового API.
//
// Прошивка удалённых датчиков (ESP8266) в проект не входит; формат запросов и ответов
// прежний, байт в байт (эталоны api-ref/v2.11-pre-webapi/extra/*.raw, проверка -
// tools/api/sensorip.py):
//   GET /&set_sensorIP(N:темп:rssi:vcc:счётчик)&&   ->  \x7f...=OK\x7f\x7f или E21...E24
//   GET /&get_sensorParamIP(N:ПАРАМЕТР)&&
//   GET /&get_infoESP&&
// Роли здесь не разбираются, как и раньше: пароль (если включён) проверяет
// GetRequestedHttpResource до разбора. Адрес отправителя берётся из сокета. Запрос - одна или несколько таких
// команд через "&" (датчик с двумя термометрами шлёт две set_sensorIP подряд); всё прочее с адресом "/&..." получает 404 (web_server()).
// strtok_r вместо strtok: разбор тот же, но без общего статического состояния.
// ---------------------------------------------------------------------------
#ifdef SENSOR_IP
static void sip_set(char *strReturn, char *x, int8_t sock)       // x - содержимое скобок
{
	int32_t l_i32;
	char *ptr, *sv;
	int16_t a, b, c, d;
	// разбор строки формат "номер:температура:уровень_сигнала:питание:счетчик"
	ptr = strtok_r(x, ":", &sv);
	if(ptr == NULL)               {strcat(strReturn, "E21" WEBDELIM); return;}
	if((a = atoi(ptr)) == 0)      {strcat(strReturn, "E22" WEBDELIM); return;}  // если возвращен 0 то ошибка преобразования
	if((a < 1) || (a > IPNUMBER)) {strcat(strReturn, "E23" WEBDELIM); return;}  // проверка диапазона номеров датчиков

	ptr = strtok_r(NULL, ":", &sv);
	if(ptr == NULL)               {strcat(strReturn, "E21" WEBDELIM); return;}
	b = 100 * my_atof(ptr);
	if((b < -4000) || (b > 12000)) {strcat(strReturn, "E24" WEBDELIM); return;}  // проверка диапазона температуры -40...+120

	ptr = strtok_r(NULL, ":", &sv);
	if(ptr == NULL)               {strcat(strReturn, "E21" WEBDELIM); return;}
	if((c = 10 * my_atof(ptr)) == 0) {strcat(strReturn, "E22" WEBDELIM); return;}  // если возвращен 0 то ошибка преобразования
	if((c < -1000) || (c > 0))    {strcat(strReturn, "E24" WEBDELIM); return;}  // проверка диапазона уровня сигнала -100...-1 дБ

	ptr = strtok_r(NULL, ":", &sv);
	if(ptr == NULL)               {strcat(strReturn, "E21" WEBDELIM); return;}
	if((d = atoi(ptr)) == 0)      {strcat(strReturn, "E22" WEBDELIM); return;}  // если возвращен 0 то ошибка преобразования
	if((d < 1000) || (d > 5000))  {strcat(strReturn, "E24" WEBDELIM); return;}  // проверка диапазона питания 1000...4000 мВ

	ptr = strtok_r(NULL, ":", &sv);
	if(ptr == NULL)               {strcat(strReturn, "E21" WEBDELIM); return;}
	l_i32 = atoi(ptr);
	if(l_i32 < 0)                 {strcat(strReturn, "E24" WEBDELIM); return;}  // счётчик не меньше 0

	// ошибок нет, данные можно использовать
	byte adr[4];
	W5500.readSnDIPR(sock, adr);
	HP.sIP[a - 1].set_DataIP(a, b, c, d, l_i32, BytesToIPAddress(adr));
	strcat(strReturn, "OK" WEBDELIM);
}

static void sip_param(char *strReturn, char *x)                  // x - "N:ПАРАМЕТР"
{
	char *ptr, *sv;
	int16_t a;
	ptr = strtok_r(x, ":", &sv);
	if(ptr == NULL)               {strcat(strReturn, "E21" WEBDELIM); return;}  // нет параметра
	if((a = atoi(ptr)) == 0)      {strcat(strReturn, "E22" WEBDELIM); return;}  // не число
	if((a < 1) || (a > IPNUMBER)) {strcat(strReturn, "E23" WEBDELIM); return;}  // проверка диапазона номеров датчиков
	ptr = strtok_r(NULL, ":", &sv);
	if(ptr == NULL)               {strcat(strReturn, "E21" WEBDELIM); return;}  // нет имени параметра
	HP.sIP[a - 1].get_sensorIP(ptr, strReturn);
	ADD_WEBDELIM(strReturn);
}

static void sip_info(char *strReturn)
{
	// TIN, TOUT, TBOILER, ВЕРСИЯ, ПАМЯТЬ, ЗАГРУЗКА, АПТАЙМ, ПЕРЕГРЕВ, ОБОРОТЫ, СОСТОЯНИЕ.
	_ftoa(strReturn, (float)HP.sTemp[TIN].get_Temp() / 100.0, 1);     strcat(strReturn, "|");
	_ftoa(strReturn, (float)HP.sTemp[TOUT].get_Temp() / 100.0, 1);    strcat(strReturn, "|");
	_ftoa(strReturn, (float)HP.sTemp[TBOILER].get_Temp() / 100.0, 1); strcat(strReturn, "|");
	strcat(strReturn, VERSION);                                       strcat(strReturn, "|");
	_itoa(freeHeapReserve(), strReturn);                            strcat(strReturn, "|");
	_itoa(Diag.CPU_LOAD, strReturn);                                  strcat(strReturn, "|");
	TimeIntervalToStr(HP.get_uptime(), strReturn);                    strcat(strReturn, "|");
#ifdef EEV_DEF
	_ftoa(strReturn, (float)HP.dEEV.get_Overheat() / 100, 2);         strcat(strReturn, "|");
#else
	strcat(strReturn, "-;");
#endif
	if(HP.dFC.get_present()) {HP.dFC.get_paramFC((char*)fc_FC, strReturn); strcat(strReturn, "|");}  // В зависимости от наличия инвертора
	else                     {strcat(strReturn, " - ");                    strcat(strReturn, "|");}
	if(HP.get_errcode() == OK) strcat(strReturn, HP.StateToStrEN());       // Ошибок нет
	else {strcat(strReturn, "Error "); _itoa(HP.get_errcode(), strReturn);} // есть ошибки
	strcat(strReturn, "|");
	ADD_WEBDELIM(strReturn);
}
#endif

// Какая это команда датчика: 0 - не наша. Имя проверяется по началу токена (после него скобка или конец).
static uint8_t sip_kind(const char *s)
{
	if(strncmp(s, "set_sensorIP(", 13) == 0) return 1;
#ifdef SENSOR_IP
	if(strncmp(s, "get_sensorParamIP(", 18) == 0) return 2;
	if(strncmp(s, "get_infoESP", 11) == 0 && (s[11] == '&' || s[11] == 0)) return 3;
#endif
	return 0;
}

// Вызывается из web_server() для запроса "GET /&..."; заголовок ответа HEADER_ANSWER уже записан в outBuf.
// Возвращает 1, если запрос обработан здесь (ответ собран в outBuf), 0 - запрос не наш (web_server отвечает 404).
// Запрос - одна или несколько команд датчика через "&" (датчик с двумя термометрами шлёт цепочку
// "&set_sensorIP(1:...)&set_sensorIP(2:...)&&"); ответ как у прежнего разбора: разделитель, затем на каждую команду
// эхо "команда(параметры)=" и результат с разделителем, в конце ещё разделитель. Любая чужая команда в цепочке
// даёт 404 на весь запрос: сначала проверяются все токены, потом выполняются.
uint8_t sensorIpRequest(uint8_t thread, int8_t sock)
{
	char *buf = Socket[thread].inPtr;                      // "&команда(параметры)&команда...&&"
	if(buf[0] != '&') return 0;
	char *e = strstr(buf, "&&");
	if(e) e[1] = 0;                                        // обрезать после комбинации &&
	for(char *p = buf + 1; ; ) {                           // проверка по сырому тексту: имена команд ASCII, раскодирование их не меняет
		if(!sip_kind(p)) return 0;
		p = strchr(p, '&');
		if(!p || !p[1]) break;
		p++;
	}
	urldecode(buf, buf, NET_CHUNK_SIZE);
	char *outBuf = Socket[thread].outBuf, *sv, *str, *x, *y;
	strcat(outBuf, WEBDELIM);                              // начало ответа
	for(str = strtok_r(buf, "&", &sv); str != NULL; str = strtok_r(NULL, "&", &sv)) {
		char *strReturn = outBuf + strlen(outBuf);
		if(strReturn > outBuf + sizeof(Socket[thread].outBuf) - 250) {   // контроль длины ответа
			strcat(strReturn, "E07" WEBDELIM);
			break;
		}
		uint8_t cmd = sip_kind(str);
		if(!cmd) { strcat(strReturn, "E01" WEBDELIM); continue; }
		if(strpbrk(str, "=") == 0) {                       // тело команды повторяется в ответе с "="
			strcat(strReturn, str);
			strReturn += strlen(strReturn);
			*strReturn++ = '=';
			*strReturn = 0;
		}
		if(cmd == 3) {
#ifdef SENSOR_IP
			sip_info(strReturn);
#endif
		} else if((x = strpbrk(str, "(")) != 0 && (y = strpbrk(str, ")")) != 0) {
			y[0] = 0;
			*x++ = 0;
#ifdef SENSOR_IP
			if(cmd == 1) sip_set(strReturn, x, sock);
			else sip_param(strReturn, x);
#else
			strcat(strReturn, "E25" WEBDELIM);             // сборка без SENSOR_IP: приём данных датчика не поддерживается
#endif
		} else strcat(strReturn, "E01" WEBDELIM);
	}
	strcat(outBuf, WEBDELIM);                              // двойной знак закрытия посылки
	return 1;
}


// ---- W E B   A P I  (/api/...) ----
// Протокол - tools/api/spec.md, ядро разбора и записи - ParamRegistry.cpp, таблицы
// параметров лежат рядом с классами-владельцами (Profile.cpp ...). Здесь только то, что
// знает про устройство и транспорт: группа state, действия do, ver, сборка ответа.
//
// Работает ТОЛЬКО в Socket[thread].inBuf/outBuf, без static-буферов и strtok. Мьютекс
// xWebThreadSemaphore уже взят в web_server().
// ---------------------------------------------------------------------------
#define API_PROTO    4       // версия протокола; морда сверяет её через /api/ver
#define API_SCRATCH  256     // рабочая область ядра (разбор значений) в хвосте outBuf: чтение и meta
#define API_SCRATCH_W 2300   // для set и do: значение до 2 КБ (поток календаря расписания), запрос целиком не длиннее ~1950 байт

// ---- группа state: живые значения шапки и главной ----
enum { S_WORK = 1, S_MODE, S_ERRCODE, S_ERROR, S_TIME, S_DATE, S_UPTIME, S_CPU, S_LASTCMD, S_STATUS, S_MODEH, S_TRGHOME, S_TRGPID, S_OH, S_OH2, S_EVAPOR, S_TCTC, S_STARTDT, S_RESETCAUSE, S_TEMPRTC, S_COP, S_PWRO, S_PWRG, S_PWR220, S_OVERCOOL, S_VCC,
	S_WARNING,      // Номер последнего предупреждения
	S_WARNING_TEXT, // Текст последнего предупреждения
	S_ERROR_DETAIL, // Источник и исходный код активной аварии
	S_WARNING_DETAIL // Источник и исходный код предупреждения
};

#define SP(nm, kind, hk) { nm, 0, 0, 0, 0, 1, PT_CALL, PF_RO, kind, hk, 0 }
#define SPN(nm, hk) { nm, 0, 0, 0, 0, 100, PT_CALL, PF_RO, MK_NUM, hk, 0 }
static const char *const apiLabModeHouse[] = { "Выключено", "Отопление", "Охлаждение", 0 };
static const ApiParam apiStateTab[] = {
	SP("work",     MK_BOOL, S_WORK),      // ТН включён
	SP("mode",     MK_TEXT, S_MODE),      // состояние текстом
	SP("errcode",  MK_INT,  S_ERRCODE),
	SP("error",    MK_TEXT, S_ERROR),
	SP("warning", MK_INT, S_WARNING),
	SP("warning_text", MK_TEXT, S_WARNING_TEXT),
	SP("error_detail", MK_TABLE, S_ERROR_DETAIL),
	SP("warning_detail", MK_TABLE, S_WARNING_DETAIL),
	SP("time",     MK_TEXT, S_TIME),
	SP("date",     MK_TEXT, S_DATE),
	SP("uptime",   MK_TEXT, S_UPTIME),
	SP("cpu",      MK_INT,  S_CPU),       // загрузка процессора, %
	SP("last_cmd", MK_TEXT, S_LASTCMD),   // сколько прошло с последней выполненной команды; null - команд не было
	SP("status",   MK_TEXT, S_STATUS),    // состояние алгоритма или "Error N"
	{ "mode_house", apiLabModeHouse, 0, 2, 0, 1, PT_CALL, PF_UW, MK_INT, S_MODEH, 0 },    // режим дома: выключено/отопление/охлаждение
	{ "trg_home",   0, 0, 0, 0, 100, PT_CALL, PF_UW, MK_NUM, S_TRGHOME, 0 },              // целевая температура дома; null - режим «выключено»
	{ "trg_pid",    0, 0, 0, 0, 100, PT_CALL, PF_RO, MK_NUM, S_TRGPID, 0 },               // расчётная подача для ПИД; null - алгоритм без ПИД
#ifdef EEV_DEF
	SPN("overheat",       S_OH),          // перегрев по выбранной формуле, K
	SPN("overheat_tcomp", S_OH2),         // второй перегрев (TCOMPIN - T[PEVA]); null - формула его не использует
#endif
	SPN("evapor",         S_EVAPOR),      // температура кипения по давлению; null - датчика давления нет
	SPN("tcomp_tcon",     S_TCTC),        // нагнетание минус конденсация, K
	SP("start_dt",     MK_TEXT, S_STARTDT),     // дата и время последнего пуска контроллера
	SP("reset_cause",  MK_TEXT, S_RESETCAUSE), // причина последнего сброса
	{ "temp_rtc", 0, 0, 0, 0, 100, PT_CALL, PF_RO | PF_AR, MK_NUM, S_TEMPRTC, 0 },    // температура платы (датчик часов), °C
	SPN("cop",         S_COP),         // Full COP; null - не рассчитан
	{ "power_out",  0, 0, 0, 0, 1000, PT_CALL, PF_RO, MK_NUM, S_PWRO, 0 },     // выходная мощность, кВт
	{ "power_geo",  0, 0, 0, 0, 1000, PT_CALL, PF_RO, MK_NUM, S_PWRG, 0 },     // мощность геоконтура, кВт
	{ "power_220",  0, 0, 0, 0, 1000, PT_CALL, PF_RO, MK_NUM, S_PWR220, 0 },   // потребляемая мощность, кВт
	SPN("overcool",    S_OVERCOOL),    // переохлаждение, K
#ifdef VCC_CONTROL
	{ "vcc",        0, 0, 0, 0, 100, PT_CALL, PF_RO | PF_AR, MK_NUM, S_VCC, 0 },  // входное напряжение питания, В
#endif
};

struct ApiEventSnapshot {
	ErrorEvent error;      // Активная авария на момент начала чтения
	WarningRecord warning; // Метаданные последнего предупреждения
	char warningText[160]; // Операторский текст предупреждения без маркера и номера
};

// Дописывает в o поле климатического режима или измерения по hook.
// Возвращает AE_OK для известного поля и AE_FAIL для остальных ключей.
static int api_get_climate_state(uint8_t hook, ApiOut *o)
{
	switch(hook) {
	case S_MODEH:   api_put_int(o, HP.get_modeHouse()); break;
	case S_TRGHOME:
		if(HP.get_modeHouse() == pHEAT) api_put_dec(o, HP.get_targetTempHeat(), 100);
		else if(HP.get_modeHouse() == pCOOL) api_put_dec(o, HP.get_targetTempCool(), 100);
		else api_put(o, "null");
		break;
	case S_TRGPID:
		if(HP.get_modeHouse() == pOFF || HP.get_modeHouseSettings()->Rule == pHYSTERESIS) api_put(o, "null");
		else api_put_dec(o, HP.CalcTargetPID(*HP.get_modeHouseSettings()), 100);
		break;
#ifdef EEV_DEF
	case S_OH:      api_put_dec(o, HP.dEEV.get_Overheat(), 100); break;
	case S_OH2:
#ifdef TCOMPIN
	#ifdef TCONIN
		if(HP.dEEV.get_ruleEEV() != TCOMPIN_PEVA) {
	#else
		if(HP.dEEV.get_ruleEEV() != TCOMPIN_PEVA && HP.is_heating()) {
	#endif
			api_put_dec(o, HP.dEEV.OverheatTCOMP, 100);
			break;
		}
#endif
		api_put(o, "null");
		break;
#endif
	case S_EVAPOR:  if(HP.sADC[PEVA].get_present()) api_put_dec(o, HP.get_temp_evaporating(), 100); else api_put(o, "null"); break;
	case S_TCTC:    api_put_dec(o, HP.sTemp[TCOMP].get_Temp() - HP.get_temp_condensing(), 100); break;
	case S_COP:     if(HP.fullCOP != -1000) api_put_dec(o, HP.fullCOP, 100); else api_put(o, "null"); break;
	case S_PWRO:    api_put_dec(o, HP.powerOUT, 1000); break;
	case S_PWRG:    api_put_dec(o, HP.powerGEO, 1000); break;
	case S_PWR220:
		api_put_dec(o, HP.power220, 1000); break;
	case S_OVERCOOL: api_put_dec(o, HP.get_overcool(), 100); break;
#ifdef VCC_CONTROL
	case S_VCC:     api_put_dec(o, (int32_t)(Diag.AdcVcc * 100 / K_VCC_POWER), 100); break;
#endif
	default: return AE_FAIL;
	}
	return AE_OK;
}

// Дописывает поле состояния по hook в ответ o со снимком аварии при его наличии.
// Ключи климата передаёт обработчику измерений. Возвращает статус API.
static int api_get_state(uint8_t hook, uint8_t, ApiOut *o)
{
	char t[64]; t[0] = 0;
	switch(hook) {
	case S_WORK:    api_put(o, HP.IsWorkingNow() ? "true" : "false"); break;
	case S_MODE:    api_put_str(o, HP.StateToStr()); break;
	case S_ERRCODE: api_put_int(o, o->events ? o->events->error.code : HP.get_errcode()); break;
	case S_ERROR: api_put_str(o, o->events && o->events->error.code ? o->events->error.text : "OK"); break;
	case S_WARNING: api_put_int(o, o->events ? o->events->warning.code : 0); break;
	case S_WARNING_TEXT: api_put_str(o, o->events ? o->events->warningText : ""); break;
	case S_ERROR_DETAIL:
		if(o->events) api_put_event_detail(o, o->events->error.code, o->events->error.source, o->events->error.detail);
		else api_put(o, "null");
		break;
	case S_WARNING_DETAIL:
		if(o->events) api_put_event_detail(o, o->events->warning.code, o->events->warning.device, o->events->warning.detail);
		else api_put(o, "null");
		break;
	case S_TIME:    NowTimeToStr(t); t[5] = 0; api_put_str(o, t); break;
	case S_DATE:    NowDateToStr(t); api_put_str(o, t); break;
	case S_UPTIME:  TimeIntervalToStr(HP.get_uptime(), t); api_put_str(o, t); break;
	case S_CPU:     api_put_int(o, Diag.CPU_LOAD); break;
	case S_LASTCMD: {
		uint32_t c = HP.get_command_completed();
		if(!c) api_put(o, "null"); else { TimeIntervalToStr(Uptime_s() - c, t, 1); api_put_str(o, t); }
		break; }
	case S_STATUS: {
		const int8_t code = o->events ? o->events->error.code : HP.get_errcode();
		if(code == OK) HP.get_StateModworkStr(t); else { strcpy(t, "Error "); _itoa(code, t); }
		api_put_str(o, t);
		break; }
	case S_STARTDT: DecodeTimeDate(HP.get_startDT(), t); api_put_str(o, t); break;
	case S_RESETCAUSE: api_put_str(o, ResetCause()); break;
	case S_TEMPRTC: api_put_dec(o, getTemp_RtcI2C(), 100); break;
	default: return api_get_climate_state(hook, o);
	}
	return AE_OK;
}
static int api_set_state(uint8_t hook, uint8_t, const char *val)
{
	if(hook == S_MODEH) {                    // перечисление уже проверено ядром, режим «охлаждение» при ONLY_HEAT отсечён маской
		HP.set_mode((MODE_HP)(int)my_atof(val));
		return AE_OK;
	}
	if(hook == S_TRGHOME) {                  // сдвиг уставки на разницу с текущей целью
		float x = my_atof(val);
		if(x == ATOF_ERROR) return AE_BAD_VALUE;
		if(HP.get_modeHouse() == pOFF) return AE_NA;
		HP.setTargetTemp(rd(x, 100) - (HP.get_modeHouse() == pCOOL ? HP.get_targetTempCool() : HP.get_targetTempHeat()));
		return AE_OK;
	}
	return AE_FAIL;
}
static uint16_t api_mask_state(uint8_t hook) { return (hook == S_MODEH && HouseOnlyHeat) ? 4 : 0; }
static const ApiOps apiOpsState = { 0, api_get_state, api_set_state, 0, api_mask_state, 0, 0, 0 };
static const ApiGroup ApiGrpState = { "state", apiStateTab, sizeof(apiStateTab) / sizeof(apiStateTab[0]), &apiOpsState };

extern const ApiGroup ApiGrpSlot, ApiGrpCal, ApiGrpChart, ApiGrpChartCfg;
int api_chart(const char *q, ApiOut *o);       // Charts.cpp
extern const ApiGroup ApiGrpOhp, ApiGrpNet, ApiGrpTime, ApiGrpSched, ApiGrpTemp, ApiGrpMessage, ApiGrpRelay, ApiGrpPress, ApiGrpFlow, ApiGrpInput;
extern const ApiGroup ApiGrpMqtt;
#ifdef SENSOR_IP
extern const ApiGroup ApiGrpIpsens;
#endif
#ifdef USE_ELECTROMETER_SDM
extern const ApiGroup ApiGrpSdm;
#endif
#ifdef EEV_DEF
extern const ApiGroup ApiGrpEev;
#endif     // у классов-владельцев

// ---- группа sys: служебные данные для страниц системы ----
enum { Y_SOCKETS = 1, Y_WEBSOCKS, Y_SOCKRES, Y_OWPIN, Y_LSTATS, Y_LHIST, Y_FREERAM, Y_INFO, Y_CONST, Y_CONST1, Y_WDT, Y_TASKS, Y_LHISTOLD, Y_WEBSTAT, Y_SPI, Y_STORAGE,
};
static const ApiParam apiSysTab[] = {
	{ "sockets",    0, 0, 0, 0, 1, PT_CALL, PF_RO | PF_AR, MK_TABLE, Y_SOCKETS, 0 },    // состояние сокетов сетевого чипа
	{ "web_socks",  0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_INT,   Y_WEBSOCKS, 0 },   // число веб-сокетов в действующей раскладке (морда по нему выбирает очередь запросов)
	{ "socket_res", 0, 0, 0, 0, 1, PT_CALL, PF_RO | PF_AR, MK_INT,   Y_SOCKRES, 0 },    // сколько зависших сокетов сброшено
	{ "onewire_pin", 0, 0, 0, 0, 1, PT_CALL, PF_RO,        MK_TEXT,  Y_OWPIN,   0 },    // вывод или мастер шины OneWire
	{ "list_stats", 0, 0, 0, 0, 1, PT_CALL, PF_RO,         MK_TABLE, Y_LSTATS,  0 },    // файлы статистики на SD по годам (csv), новые первыми
	{ "list_hist",  0, 0, 0, 0, 1, PT_CALL, PF_RO,         MK_TABLE, Y_LHIST,   0 },    // то же для истории (hist2_ГГГГ: текущий формат)
	{ "list_hist_old", 0, 0, 0, 0, 1, PT_CALL, PF_RO,      MK_TABLE, Y_LHISTOLD, 0 },   // история прежнего формата (hist_ГГГГ), только скачивание
	{ "free_ram",   0, 0, 0, 0, 1, PT_CALL, PF_RO | PF_AR, MK_INT,   Y_FREERAM, 0 },    // свободная память, байт
	// Таблицы для страниц «Система», «Константы», «Задачи»: текст в прежнем виде («подпись|значение;...»), разбирает морда
	{ "info",   0, 0, 0, 0, 1, PT_CALL, PF_RO | PF_AR, MK_TEXT, Y_INFO,   0 },
	{ "const",  0, 0, 0, 0, 1, PT_CALL, PF_RO | PF_AR, MK_TEXT, Y_CONST,  0 },
	{ "const1", 0, 0, 0, 0, 1, PT_CALL, PF_RO | PF_AR, MK_TEXT, Y_CONST1, 0 },
	{ "wdt",    0, 0, 0, 0, 1, PT_CALL, PF_RO | PF_AR, MK_TEXT, Y_WDT,    0 },     // запас наблюдателя задач
	{ "tasks",  0, 0, 0, 0, 1, PT_CALL, PF_RO | PF_AR, MK_TEXT, Y_TASKS,  0 },     // задачи FreeRTOS, по строке на задачу
	{ "webstat", 0, 0, 0, 0, 1, PT_CALL, PF_RO,         MK_TABLE, Y_WEBSTAT, 0 },    // метрики веб-сервера (WebShared.h), обнуляются действием reset.webstat
	{ "spi",     0, 0, 0, 0, 1, PT_CALL, PF_RO,         MK_TABLE, Y_SPI,     0 },    // шина SPI: устройства, частоты, счётчики (вкладка «SPI&Web»), сброс - reset.spi
	{ "storage", 0, 0, 0, 0, 1, PT_CALL, PF_RO,         MK_TABLE, Y_STORAGE, 0 },    // ёмкость SD и SPI Flash для страницы «Файлы и обновление»
};
// Предельное число записей каталога на одну страницу API.
static constexpr int API_ERR_PAGE = 24;
// Имена групп каталога в JSON, в порядке ErrorCatalog::Group.
static const char *const apiErrorGroups[] = {"SENSORS", "CONTROL", "INVERTER", "MODBUS_POWER", "SETTINGS", "STORAGE_SYSTEM", "INFRASTRUCTURE", "STAGE_TWO"};
// Имена разрешённых способов регистрации в JSON, в порядке ErrorCatalog::Registration.
static const char *const apiErrorRegistration[] = {"ERROR", "WARN", "ERROR_OR_WARN", "LOG_ONLY"};
static_assert(sizeof(apiErrorRegistration) / sizeof(apiErrorRegistration[0]) ==
              static_cast<uint8_t>(ErrorCatalog::Registration::LogOnly) + 1,
              "API registration names differ from ErrorCatalog::Registration");

// Пишет в o одну запись entry каталога. Значение не возвращает.
static void api_put_error(ApiOut *o, const ErrorCatalog::Entry &entry)
{
	api_put(o, "{\"code\":"); api_put_int(o, entry.code);
	api_put(o, ",\"group\":"); api_put_str(o, apiErrorGroups[static_cast<uint8_t>(entry.group)]);
	api_put(o, ",\"registration\":"); api_put_str(o, apiErrorRegistration[static_cast<uint8_t>(entry.registration)]);
	api_put(o, ",\"description\":"); api_put_str(o, entry.description);
	api_putc(o, '}');
}

struct ApiErrorQuery {
	long offset = 0; // Индекс первой записи страницы.
	long limit = API_ERR_PAGE; // Запрошенное число записей страницы.
	long code = 0; // Отрицательный код для точечного поиска.
	bool hasCode = false; // Запрошен точечный поиск вместо страницы.
};

// Разбирает offset/limit либо code из q. Возвращает false при неизвестном или неверном параметре.
static bool api_parse_error_query(const char *q, ApiErrorQuery &out)
{
	bool hasOffset = false, hasLimit = false;
	while(*q && !(q[0] == '&' && q[1] == '&')) {
		const char *end = q;
		while(*end && *end != '&') ++end;
		const char *eq = q;
		while(eq < end && *eq != '=') ++eq;
		if(eq == end || eq + 1 == end) return false;
		char *numberEnd = nullptr;
		const long value = strtol(eq + 1, &numberEnd, 10);
		if(numberEnd != end) return false;
		const size_t nameLen = eq - q;
		if(nameLen == 4 && strncmp(q, "code", 4) == 0) {
			if(out.hasCode) return false;
			out.code = value; out.hasCode = true;
		} else if(nameLen == 6 && strncmp(q, "offset", 6) == 0) {
			if(hasOffset) return false;
			out.offset = value; hasOffset = true;
		} else if(nameLen == 5 && strncmp(q, "limit", 5) == 0) {
			if(hasLimit) return false;
			out.limit = value; hasLimit = true;
		} else return false;
		q = *end ? end + 1 : end;
	}
	if(out.hasCode) return !hasOffset && !hasLimit && out.code >= -128 && out.code < 0;
	return out.offset >= 0 && out.limit > 0 && out.limit <= API_ERR_PAGE;
}

// Формирует страницу каталога или одну запись по code из запроса q. Возвращает статус API.
static int api_errors(const char *q, ApiOut *o)
{
	ApiErrorQuery query;
	if(!api_parse_error_query(q, query)) return -1;
	api_put(o, "{\"total\":"); api_put_int(o, ErrorCatalog::Count());
	if(query.hasCode) {
		api_put(o, ",\"item\":");
		const auto *entry = ErrorCatalog::Find(static_cast<ErrorCatalog::ErrCode>(query.code));
		if(entry) api_put_error(o, *entry); else api_put(o, "null");
		api_putc(o, '}');
		return o->over ? -2 : 0;
	}
	const int total = ErrorCatalog::Count();
	const int offset = query.offset < total ? static_cast<int>(query.offset) : total;
	int count = total - offset;
	if(count > query.limit) count = static_cast<int>(query.limit);
	api_put(o, ",\"offset\":"); api_put_int(o, offset);
	api_put(o, ",\"count\":"); api_put_int(o, count);
	api_put(o, ",\"items\":[");
	for(int i = 0; i < count; ++i) {
		if(i) api_putc(o, ',');
		api_put_error(o, *ErrorCatalog::At(offset + i));
	}
	api_put(o, "]}");
	return o->over ? -2 : 0;
}
// Список файлов статистики или истории: годы от текущего вниз, пока файл существует (имя отдаётся с расширением csv, как раньше).
// Карта годов ведёт Statistics (скан при старте + создание файлов): открытие файла SdFat в веб-задаче съедало почти весь её стек.
// Имя собирается в свободном хвосте выходного буфера, без локальных массивов и printf.
static void api_put_year_files(ApiOut *o, uint8_t what)
{
	if(o->cap - o->len < 128) { o->over = 1; return; }
	char *nm = o->p + o->cap - 48;
	api_putc(o, '[');
	bool first = true;
	for(int32_t y = rtcSAM3X8.get_years(); y > 2000 && Stats.HasYear(what, y); y--) {
		if(o->len + 64 >= o->cap - 48) { o->over = 1; break; }     // вывод дорос до рабочего хвоста
		strcpy(nm, what == ID_HISTORY_OLD ? history_file_start : what == ID_HISTORY ? history2_file_start : stats_file_start);
		char *e = nm + strlen(nm);
		e[0] = (char)('0' + y / 1000 % 10); e[1] = (char)('0' + y / 100 % 10); e[2] = (char)('0' + y / 10 % 10); e[3] = (char)('0' + y % 10); e[4] = 0;
		strcat(nm, stats_csv_file_ext);
		if(!first) api_putc(o, ',');
		first = false;
		api_put_str(o, nm);
	}
	api_putc(o, ']');
}
// Текстовая таблица в свободную часть выходного буфера и экранирование на месте. Источники старые (пишут strcat без предела),
// поэтому место проверяется заранее: самая длинная таблица (sysInfo) около 3,5 КБ.
// Метрики веб-сервера: JSON-объект. Времена в микросекундах (avg - среднее, max - наибольшее). listen[N] - сколько выборок застали N сокетов в
// LISTEN: listen[0] - моменты, когда любое новое соединение получило бы отказ. zero_max_ms - самый долгий такой период (точность - период выборки)
static void api_put_acc(ApiOut *o, const char *name, const StatAcc &a)
{
	api_put(o, "\""); api_put(o, name); api_put(o, "\":{\"n\":"); api_put_int(o, (int32_t) a.n);
	api_put(o, ",\"avg\":"); api_put_int(o, (int32_t) StatAcc_Avg(&a));
	api_put(o, ",\"max\":"); api_put_int(o, (int32_t) a.max); api_putc(o, '}');
}
static void api_put_webstat(ApiOut *o)
{
	const SockStat &s = webStat.sock;
	api_putc(o, '{');
	api_put_acc(o, "req", webStat.req); api_putc(o, ',');
	api_put_acc(o, "stop", webStat.stop); api_putc(o, ',');
	api_put_acc(o, "lock", webStat.lockWait); api_putc(o, ',');
	api_put_acc(o, "file_read", webStat.fileRead); api_putc(o, ',');
	api_put_acc(o, "space_wait", webStat.spaceWait); api_putc(o, ',');
	api_put_acc(o, "send_ok", webStat.sendOk); api_putc(o, ',');
	api_put(o, "\"socks\":[");                                    // по сокетам: n - запросов, avg/max - время запроса, b - отправлено байт
	for(uint8_t i = 0; i < 8; i++) {
		if(i) api_putc(o, ',');
		api_put(o, "{\"n\":"); api_put_int(o, (int32_t) webStat.sockReq[i].n);
		api_put(o, ",\"avg\":"); api_put_int(o, (int32_t) StatAcc_Avg(&webStat.sockReq[i]));
		api_put(o, ",\"max\":"); api_put_int(o, (int32_t) webStat.sockReq[i].max);
		api_put(o, ",\"b\":"); api_put_int(o, (int32_t) webStat.sockBytes[i]); api_putc(o, '}');
	}
	api_put(o, "],");
	api_put_acc(o, "file_send", webStat.fileSend);
	api_put(o, ",\"lock_fail\":"); api_put_int(o, (int32_t) webStat.lockFail);
	api_put(o, ",\"slow_stop\":"); api_put_int(o, (int32_t) webStat.slowStop);
	api_put(o, ",\"samples\":"); api_put_int(o, (int32_t) s.samples);
	api_put(o, ",\"listen\":[");
	for(uint8_t i = 0; i < 8; i++) { if(i) api_putc(o, ','); api_put_int(o, (int32_t) s.listen[i]); }
	api_put(o, "],\"states\":[");                                  // сумма по выборкам: порядок SS_* (closed, listen, synrecv, est, finwait, closing, timewait, closewait, lastack, other)
	for(uint8_t i = 0; i < SS_COUNT; i++) { if(i) api_putc(o, ','); api_put_int(o, (int32_t) s.st[i]); }
	api_putc(o, ']');
	api_put(o, ",\"zero_events\":"); api_put_int(o, (int32_t) s.zeroEvents);
	api_put(o, ",\"zero_max_ms\":"); api_put_int(o, (int32_t) s.zeroMax);
	api_putc(o, '}');
}
// Шина SPI для вкладки «Диагностика -> SPI&Web». Подписи - в морде, здесь только данные. Ничего не читает с шины, кроме регистров SPI0:
// объём и тип SD - из полей тома, заполненных при инициализации карты. Вызывается из веб-потока под замком сети.
static void api_put_dev(ApiOut *o, const char *name, uint8_t cs, SpiDev d, int8_t st)
{
	api_putc(o, '"'); api_put(o, name); api_put(o, "\":{\"cs\":"); api_put_int(o, cs);
	api_put(o, ",\"mhz\":"); api_put_int(o, spiBusMHz(d));
	api_put(o, ",\"st\":"); api_put_int(o, st);
}
static void api_put_spi(ApiOut *o)
{
	SD_ReadMode();                                  // настройка «Многоблочное чтение SD» -> SdFat: иначе до первого чтения с карты multi_on был бы 0
	api_putc(o, '{');
	api_put_dev(o, "net", PIN_SPI_CS_W5XXX, SPIDEV_NET, 1);
	api_put(o, ",\"chip\":"); api_put_str(o, nameWiznet); api_putc(o, '}');
	api_putc(o, ',');
	api_put_dev(o, "sd", PIN_SPI_CS_SD, SPIDEV_SD, HP.get_fSD());              // 0 - нет карты, 1 - карта без морды, 2 - карта с мордой
	if(HP.get_fSD()) {
		api_put(o, ",\"type\":"); api_put_int(o, card.card()->type());          // 1 - SD1, 2 - SD2, 3 - SDHC/SDXC
		api_put(o, ",\"fat\":"); api_put_int(o, card.vol()->fatType());
		api_put(o, ",\"mb\":"); api_put_int(o, (int32_t) (card.vol()->clusterCount() / 2048 * card.vol()->blocksPerCluster()));
	}
	api_put(o, ",\"multi\":"); api_put_int(o, HP.get_SDMultiBlock());        // настройка «Многоблочное чтение SD»
	api_put(o, ",\"multi_on\":"); api_put_int(o, sdMultiBlockRead);          // действует сейчас (после отказа CMD18 - 0 до переключения)
	api_putc(o, '}');
#ifdef SPI_FLASH
	api_putc(o, ',');
	api_put_dev(o, "flash", PIN_SPI_CS_FLASH, SPIDEV_FLASH, HP.get_fSPIFlash());
	api_put(o, ",\"size\":"); api_put_int(o, (int32_t) SerialFlash.Capacity);
	api_putc(o, '}');
#endif
	api_put(o, ",\"dma_to\":"); api_put_int(o, (int32_t) spiBusStat.dmaTimeouts);
	api_put(o, ",\"dma_ovr\":"); api_put_int(o, (int32_t) spiBusStat.dmaOverruns);
	api_put(o, ",\"dma_late\":"); api_put_int(o, (int32_t) spiBusStat.dmaLate);
	api_put(o, ",\"sd_busy\":"); api_put_int(o, sdBusyMaxMs);
	api_put(o, ",\"cmd18\":"); api_put_int(o, (int32_t) sdMultiBlockFails);   // с загрузки: сброс не трогает (по нему SD_ReadMode пишет журнал)
	api_put(o, ",\"spi0\":"); api_put_int(o, Spi0_Check(SPI0->SPI_MR, SPI0->SPI_CSR[3]));   // 0 - норма, иначе биты SPI_ANOM_*
	api_putc(o, '}');
}
// Записывает в o объём и остаток в единицах накопителя; unit задаёт их размер в байтах.
// Раздельные числа позволяют передать объём большой карты без переполнения int32_t.
static void api_put_storage_size(ApiOut *o, int32_t total, int32_t free, int32_t unit)
{
	api_put(o, "{\"total\":"); api_put_int(o, total);
	api_put(o, ",\"free\":"); api_put_int(o, free);
	api_put(o, ",\"unit\":"); api_put_int(o, unit);
	api_putc(o, '}');
}
// Записывает в o объёмы и состояния накопителей. SD использует сохранённый счётчик.
// Каталог флеш проверяется в веб-потоке под замком сети, без инициализации заголовка.
static void api_put_storage(ApiOut *o)
{
	api_put(o, "{\"sd\":");
	if(!HP.get_fSD()) api_put(o, "\"absent\"");
	else {
		const int32_t total = card.vol()->clusterCount();
		const int32_t free = MAINTAIN_FREE_CLUSTER_COUNT && sdFreeClustersReady ? card.vol()->freeClusterCount() : -1;
		if(total <= 0 || free < 0 || free > total) api_put(o, "null");
		else api_put_storage_size(o, total, free, card.vol()->blocksPerCluster() * 512L);
	}
	api_put(o, ",\"flash\":");
#ifdef SPI_FLASH
	if(HP.get_fSPIFlash()) {
		SerialFlashStatus status;
		const uint32_t free = SerialFlash.free_size(&status, false);
		if(status == SerialFlashStatus::Ok) api_put_storage_size(o, SerialFlash.Capacity, free, 1);
		else if(status == SerialFlashStatus::Full || status == SerialFlashStatus::NoSpace) api_put(o, "\"full\"");
		else if(status == SerialFlashStatus::Blank) api_put(o, "\"blank\"");
		else api_put(o, "null");
	} else
#endif
		api_put(o, "\"absent\"");
	api_putc(o, '}');
}
// Формирует в o текст системной таблицы, выбранной по hook.
// Возвращает статус API, включая ошибку, если буфер недостаточен.
static int api_sys_table(uint8_t hook, ApiOut *o)
{
	if(o->cap - o->len < 4600) return AE_TOO_BIG;
	char *t = o->p + o->len + 1;
	t[0] = 0;
	switch(hook) {
	case Y_INFO:   sysInfoText(t); break;
	case Y_CONST:  wc_CONST(t); break;
	case Y_CONST1: wc_CONST1(t); break;
	case Y_WDT:    Watchdog_StatWeb(t, 0); break;
#ifdef STAT_FREE_RTOS
	case Y_TASKS:  vTaskList(t); break;
#endif
	default: return AE_NA;
	}
	size_t n = strlen(t);
	while(n && t[n - 1] == *WEBDELIM) t[--n] = 0;               // старые обёртки дописывают разделитель ответа
	api_str_inplace(o);
	return AE_OK;
}
// Записывает системный параметр или страницу диагностики по hook в ответ o.
// Возвращает статус API. Ёмкость накопителей доступна между сеансами загрузки веб-файлов.
static int api_get_sys(uint8_t hook, uint8_t, ApiOut *o)
{
	if(hook == Y_SOCKETS) socketInfoApi(o);
	else if(hook == Y_WEBSTAT) api_put_webstat(o);
	else if(hook == Y_SPI) api_put_spi(o);
	else if(hook == Y_STORAGE) {
		if(webUploadBusy(false)) return AE_BUSY;
		api_put_storage(o);
	}
	else if(hook == Y_WEBSOCKS) api_put_int(o, NetLayout_WebCount(netLayoutMode));
	else if(hook == Y_SOCKRES) api_put_int(o, HP.socketRes());
	else if(hook == Y_LSTATS) api_put_year_files(o, 0);
	else if(hook == Y_LHIST) api_put_year_files(o, 1);
	else if(hook == Y_LHISTOLD) api_put_year_files(o, 2);
	else if(hook == Y_FREERAM) api_put_int(o, freeHeapReserve());
	else if(hook >= Y_INFO && hook <= Y_TASKS) return api_sys_table(hook, o);
	else if(hook == Y_OWPIN) {
		char t[24]; t[0] = 0;
#ifdef ONEWIRE_DS2482
		strcpy(t, "I2C, DS2482(1)");
#else
		strcpy(t, "D"); _itoa((int)(PIN_ONE_WIRE_BUS), t);
#endif
		api_put_str(o, t);
	}
	else return AE_FAIL;
	return AE_OK;
}
static const ApiOps apiOpsSys = { 0, api_get_sys, 0, 0, 0, 0, 0, 0 };
static const ApiGroup ApiGrpSys = { "sys", apiSysTab, sizeof(apiSysTab) / sizeof(apiSysTab[0]), &apiOpsSys };


// ---- группа fc: частотный преобразователь (Omron MX2 или Vacon) ----
// Обе сборки отвечают на один и тот же get_paramFC/set_paramFC (его же читают телеметрия и Nextion), поэтому группа одна
// и без своих копий формул: хук ищет строку-имя в самой таблице (hook = номер строки + 1) и зовёт прежнюю функцию.
// Границы в таблице - для meta и страницы; окончательную проверку, как и раньше, делает сам класс (границы Omron и Vacon
// разные: частоты в Гц и в процентах скорости).
static const int FCB = __COUNTER__;
#define FCK(nm, fl, kind, sc, lo, hi) { nm, 0, (float)(lo), (float)(hi), 0, sc, PT_CALL, fl, kind, (uint8_t)(__COUNTER__ - FCB), 0 }
#define FCKR(nm, fl, kind, sc, b) FCK(nm, fl, kind, sc, b)    // границы одним именем: пара раскрывается до подстановки в FCK
#ifdef FC_VACON
	#define FB_UPTIME 1, 650
	#define FB_PIDSTOP 0, 100
	#define FB_DTC 0, 24.99f
	#define FB_FREQ 0, 327.67f
	#define FB_FSTART FB_FREQ
	#define FB_FSTARTB FB_FREQ
	#define FB_FMIN FB_FREQ
	#define FB_FMAX FB_FREQ
	#define FB_GEN 0, 327.67f
	#define FB_PIDSTEP 0, 200
	#define FB_STEP 0, 99.99f
	#define FB_DT 0, 9.99f
#else
	#define FB_UPTIME 3, 599
	#define FB_PIDSTOP 50, 100
	#define FB_DTC 1, 25
	#define FB_FSTART 20, 120                  // Гц; класс OmronFC допускает 20…240, веб - уже, по разумным для компрессора пределам
	#define FB_FSTARTB 20, 150
	#define FB_FMIN 20, 80
	#define FB_FMAX 40, 200
	#define FB_GEN 40, 200                     // как у остальных максимумов на странице
	#define FB_PIDSTEP 0.01f, 5
	#define FB_STEP 0.2f, 5
	#define FB_DT 0.01f, 9.99f
#endif
static const ApiParam apiFcTab[] = {
	FCK(fc_ON_OFF,  PF_OFF, MK_BOOL, 1, 0, 0),             // пуск/останов инвертора вручную: только при остановленном ТН (В-5)
	FCK(fc_INFO,    PF_RO, MK_TEXT, 1, 0, 0),                 // регистры по Modbus: «код|описание|значение;...», опрос занимает секунды
	FCK(fc_NAME,    PF_RO, MK_TEXT, 1, 0, 0),
	FCK(fc_NOTE,    PF_RO, MK_TEXT, 1, 0, 0),
	FCK(fc_PIN,     PF_RO, MK_INT,  1, 0, 0),
	FCK(fc_PRESENT, PF_RO, MK_BOOL, 1, 0, 0),
	FCK(fc_STATE,   PF_RO, MK_INT,  1, 0, 0),
	FCK(fc_FC,      0,     MK_NUM,  100, 0, 0),               // целевая частота (Omron, Гц) или скорость (Vacon, %); границы - динамические
	FCK(fc_cFC,     PF_RO, MK_NUM,  100, 0, 0),
	FCK(fc_cPOWER,  PF_RO, MK_NUM,  1, 0, 0),              // текущая мощность, Вт
	FCK(fc_INFO1,   PF_RO, MK_TEXT, 1, 0, 0),
	FCK(fc_cCURRENT, PF_RO, MK_NUM, 100, 0, 0),
#ifdef FC_VACON
	FCK(fc_AUTO_RESET_FAULT, 0, MK_BOOL, 1, 0, 0),
#endif
	FCK(fc_ANALOG,  PF_RO, MK_BOOL, 1, 0, 0),
	FCK(fc_DAC,     PF_RO, MK_INT,  1, 0, 0),
	FCK(fc_LEVEL0,  0,     MK_INT,  1, 0, 4096),              // только при FC_ANALOG_CONTROL, иначе null
	FCK(fc_LEVEL100, 0,    MK_INT,  1, 0, 4096),
	FCK(fc_BLOCK,   0,     MK_BOOL, 1, 0, 0),                 // запись 0 снимает блокировку, 1 ставит
	FCK(fc_ERROR,   PF_RO, MK_INT,  1, 0, 0),
	FCKR(fc_UPTIME, 0, MK_INT, 1, FB_UPTIME),
	FCKR(fc_PID_STOP, 0, MK_INT, 1, FB_PIDSTOP),
	FCKR(fc_DT_COMP_TEMP, 0, MK_NUM, 100, FB_DTC),
	FCKR(fc_PID_FREQ_STEP, 0, MK_NUM, 100, FB_PIDSTEP),
	FCKR(fc_START_FREQ, 0, MK_NUM, 100, FB_FSTART),
	FCKR(fc_START_FREQ_BOILER, 0, MK_NUM, 100, FB_FSTARTB),
	FCKR(fc_MIN_FREQ, 0, MK_NUM, 100, FB_FMIN),
	FCKR(fc_MIN_FREQ_COOL, 0, MK_NUM, 100, FB_FMIN),
	FCKR(fc_MIN_FREQ_BOILER, 0, MK_NUM, 100, FB_FMIN),
	FCKR(fc_MIN_FREQ_USER, 0, MK_NUM, 100, FB_FMIN),
	FCKR(fc_MAX_FREQ, 0, MK_NUM, 100, FB_FMAX),
	FCKR(fc_MAX_FREQ_COOL, 0, MK_NUM, 100, FB_FMAX),
	FCKR(fc_MAX_FREQ_BOILER, 0, MK_NUM, 100, FB_FMAX),
	FCKR(fc_MAX_FREQ_USER, 0, MK_NUM, 100, FB_FMAX),
	FCKR(fc_MAX_FREQ_GEN, 0, MK_NUM, 100, FB_GEN),
	FCKR(fc_STEP_FREQ, 0, MK_NUM, 100, FB_STEP),
	FCKR(fc_STEP_FREQ_BOILER, 0, MK_NUM, 100, FB_STEP),
	FCKR(fc_DT_TEMP, 0, MK_NUM, 100, FB_DT),
	FCKR(fc_DT_TEMP_BOILER, 0, MK_NUM, 100, FB_DT),
	FCK(fc_MB_ERR,  PF_RO, MK_INT,  1, 0, 0),
	FCK(fc_FC_RETOIL_FREQ, PF_RO, MK_NUM, 100, 0, 0),         // null - в сборке не задана
	FCK(fc_FC_TIME_READ, PF_RO, MK_INT, 1, 0, 0),
#ifdef FC_VACON
	FCK(fc_fFC_RetOil, 0,  MK_BOOL, 1, 0, 0),                 // возврат масла (только Vacon)
	FCK(fc_ReturnOilPeriod, 0, MK_INT, 1, 0, 32767),
	FCK(fc_ReturnOilPerDivHz, 0, MK_INT, 1, 0, 32767),
	FCK(fc_ReturnOilEEV, 0, MK_INT, 1, -32768, 32767),
#endif
#if !defined(FC_VACON) && !defined(FC_ANALOG_CONTROL) && !defined(DEMO)
	{ "service", 0, 0, 0, 0, 1, PT_CALL, PF_RO | PF_AR, MK_TEXT, 0, 0 },
#endif
};
#if !defined(FC_VACON) && !defined(FC_ANALOG_CONTROL) && !defined(DEMO)
// Проверяет доступность обслуживающих действий Omron для веб-страницы.
// Возвращает стабильный ключ состояния: занято, ТН включён, нет связи или готово.
static const char *apiOmronServiceState()
{
	if(HP.omronServiceBusy()) return "busy";
	switch(HP.dFC.checkSettingsAccess()) {
	case OmronSettingsAccess::Ready: return "ready";
	case OmronSettingsAccess::ReadOnly: return "read_only";
	case OmronSettingsAccess::Running: return "running";
	case OmronSettingsAccess::Unavailable: return "na";
	}
	return "na";
}
#endif

// Читает поле инвертора по hook и записывает JSON-значение в o.
// Возвращает статус API. Индекс устройства не используется.
static int api_get_fc(uint8_t hook, uint8_t, ApiOut *o)
{
#if !defined(FC_VACON) && !defined(FC_ANALOG_CONTROL) && !defined(DEMO)
	if(hook == 0) { api_put_str(o, apiOmronServiceState()); return AE_OK; }
#endif
	if(hook < 1 || hook > sizeof(apiFcTab) / sizeof(apiFcTab[0])) return AE_FAIL;
	const ApiParam *p = &apiFcTab[hook - 1];
	// Старые геттеры Omron и Vacon используют разные единицы; API выдаёт ватты.
	if(!strcmp(p->name, fc_cPOWER)) { api_put_int(o, HP.dFC.get_power()); return AE_OK; }
	if(!strcmp(p->name, fc_INFO)) {                    // сырой текст дописывается в свободную часть выходного буфера и экранируется на месте
		if(o->cap - o->len < 3000) return AE_TOO_BIG;
		char *t = o->p + o->len + 1;
		t[0] = 0;
		HP.dFC.get_paramFC((char*) fc_INFO, t);
		api_str_inplace(o);
		return AE_OK;
	}
	char t[128]; t[0] = 0;                              // описание инвертора - русский текст до 83 байт (noteFC_NO)
	HP.dFC.get_paramFC((char*) p->name, t);
	switch(p->bit) {
	case MK_TEXT: api_put_str(o, t); break;
	case MK_BOOL: api_put(o, (t[0] == '1' || !strcmp(t, cYes)) ? "true" : "false"); break;
	default: {                                         // число; после него может стоять единица («50.00%», «12.5 Гц»); иное - null
		uint8_t n = 0, dg = 0;
		while(t[n] == '-' || t[n] == '.' || (t[n] >= '0' && t[n] <= '9')) { if(t[n] >= '0' && t[n] <= '9') dg++; n++; }
		if(dg && t[0] != '.' && t[n - 1] != '.' && (t[n] == 0 || t[n] == ' ' || t[n] == '%')) api_put_n(o, t, n); else api_put(o, "null"); }   // «-» и «E10» - не числа
	}
	return AE_OK;
}
static int api_set_fc(uint8_t hook, uint8_t, const char *val)
{
	if(hook < 1 || hook > sizeof(apiFcTab) / sizeof(apiFcTab[0])) return AE_FAIL;
	const ApiParam *p = &apiFcTab[hook - 1];
	float x;
	if(p->bit == MK_BOOL) {
		if(!strcmp(val, "1") || !strcmp(val, "true")) x = 1; else if(!strcmp(val, "0") || !strcmp(val, "false")) x = 0; else return AE_BAD_VALUE;
	} else {
		x = my_atof(val);
		if(x == ATOF_ERROR) return AE_BAD_VALUE;
	}
	return HP.dFC.set_paramFC((char*) p->name, x) ? AE_OK : AE_RANGE;
}
static const ApiOps apiOpsFc = { 0, api_get_fc, api_set_fc, 0, 0, 0, 0, 0 };
static const ApiGroup ApiGrpFc = { "fc", apiFcTab, sizeof(apiFcTab) / sizeof(apiFcTab[0]), &apiOpsFc };


// ---- группа dbg: флаги отладки (dbg.<ИМЯ>.on / .group / .note), таблица DbgTable в DebugFlags.cpp ----
// Включение действует сразу (dbgFlags), в EEPROM флаги попадают общей кнопкой «Записать». Читает и пишет только admin.
enum { D_ON = 1, D_GROUP, D_NOTE };
static const ApiParam apiDbgTab[] = {
	{ "on",    0, 0, 0, 0, 1, PT_CALL, PF_AR, MK_BOOL, D_ON, 0 },
	{ "group", 0, 0, 0, 0, 1, PT_CALL, PF_RO | PF_AR, MK_TEXT, D_GROUP, 0 },
	{ "note",  0, 0, 0, 0, 1, PT_CALL, PF_RO | PF_AR, MK_TEXT, D_NOTE, 0 },    // «описание [ключевые слова журнала]»
};
static uint8_t api_dbg_n(void) { return DbgCount; }
static const char *api_dbg_name(uint8_t i) { return DbgTable[i].name; }
static uint8_t api_dbg_ok(uint8_t) { return 1; }
static int api_get_dbg(uint8_t hook, uint8_t dev, ApiOut *o)
{
	if(hook == D_ON) api_put(o, (dbgFlags & DbgTable[dev].bit) ? "true" : "false");
	else if(hook == D_GROUP) api_put_str(o, DbgTable[dev].group);
	else if(hook == D_NOTE) api_put_str(o, DbgTable[dev].note);
	else return AE_FAIL;
	return AE_OK;
}
static int api_set_dbg(uint8_t hook, uint8_t dev, const char *val)
{
	if(hook != D_ON) return AE_FAIL;
	int v;
	if(!strcmp(val, "1") || !strcmp(val, "true")) v = 1; else if(!strcmp(val, "0") || !strcmp(val, "false")) v = 0; else return AE_BAD_VALUE;
	uint32_t m = dbgFlags;
	if(!Dbg_Set(&m, DbgTable[dev].name, v)) return AE_FAIL;
	dbgFlags = m;
	return AE_OK;
}
static const ApiOps apiOpsDbg = { 0, api_get_dbg, api_set_dbg, 0, 0, api_dbg_n, api_dbg_name, api_dbg_ok };
static const ApiGroup ApiGrpDbg = { "dbg", apiDbgTab, sizeof(apiDbgTab) / sizeof(apiDbgTab[0]), &apiOpsDbg };


// ---- группа ver: версия и сборка (доступно и роли user) ----
enum { V_FW = 1, V_CONFIG, V_NOTE, V_BUILD, V_WEBSRC };
static const ApiParam apiVerTab[] = {
	{ "fw",          0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, V_FW,     0 },
	{ "config",      0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, V_CONFIG, 0 },     // имя конфигурации (Config.h)
	{ "config_note", 0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, V_NOTE,   0 },
	{ "build",       0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, V_BUILD,  0 },     // дата и время сборки «Oct 12 2026 14:09:55»
	{ "web_src",     0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, V_WEBSRC, 0 },     // откуда реально загружена морда: internal (аварийная), SD card, SPI Flash
};
static int api_get_ver(uint8_t hook, uint8_t, ApiOut *o)
{
	switch(hook) {
	case V_FW:     api_put_str(o, VERSION); break;
	case V_CONFIG: api_put_str(o, CONFIG_NAME); break;
	case V_NOTE:   api_put_str(o, CONFIG_NOTE); break;
	case V_BUILD:  api_put_str2(o, __DATE__ " ", __TIME__); break;
	case V_WEBSRC: api_put_str(o, HP.get_SourceWeb() == pMIN_WEB ? "internal" : HP.get_SourceWeb() == pSD_WEB ? "SD card" : HP.get_SourceWeb() == pFLASH_WEB ? "SPI Flash" : "unknown"); break;
	default: return AE_FAIL;
	}
	return AE_OK;
}
static const ApiOps apiOpsVer = { 0, api_get_ver, 0, 0, 0, 0, 0, 0 };
static const ApiGroup ApiGrpVer = { "ver", apiVerTab, sizeof(apiVerTab) / sizeof(apiVerTab[0]), &apiOpsVer };

// ---- группа test: режим тестирования (менять можно только при остановленном ТН) ----
enum { T_MODE = 1, T_REMARK };
static const char *const apiLabTestMode[] = { "NORMAL", "SAFE_TEST", "TEST", "HARD_TEST", 0 };
static const ApiParam apiTestTab[] = {
	{ "mode",   apiLabTestMode, 0, 3, 0, 1, PT_CALL, PF_OFF | PF_AR, MK_INT, T_MODE, 0 },
	{ "remark", 0, 0, 0, 0, 1, PT_CALL, PF_RO | PF_AR, MK_TEXT, T_REMARK, 0 },       // пояснение к режиму
};
static int api_get_test(uint8_t hook, uint8_t, ApiOut *o)
{
	if(hook == T_MODE) api_put_int(o, HP.get_testMode());
	else if(hook == T_REMARK) api_put_str(o, noteRemarkTest[HP.get_testMode()]);
	else return AE_FAIL;
	return AE_OK;
}
static int api_set_test(uint8_t hook, uint8_t, const char *val)
{
	if(hook != T_MODE) return AE_FAIL;
	HP.set_testMode((TEST_MODE)(int) my_atof(val));          // допустимость индекса проверило ядро
	return AE_OK;
}
static const ApiOps apiOpsTest = { 0, api_get_test, api_set_test, 0, 0, 0, 0, 0 };
static const ApiGroup ApiGrpTest = { "test", apiTestTab, sizeof(apiTestTab) / sizeof(apiTestTab[0]), &apiOpsTest };

static const ApiGroup *const apiGroups[] = { &ApiGrpState, &ApiGrpHeat, &ApiGrpCool, &ApiGrpBoiler, &ApiGrpOhp, &ApiGrpNet, &ApiGrpTime,
	&ApiGrpMqtt,
	&ApiGrpMessage, &ApiGrpSys, &ApiGrpProfile, &ApiGrpSlot, &ApiGrpDbg, &ApiGrpVer, &ApiGrpTest, &ApiGrpSched, &ApiGrpCal, &ApiGrpChart, &ApiGrpChartCfg, &ApiGrpTemp, &ApiGrpRelay, &ApiGrpPress, &ApiGrpFlow, &ApiGrpInput, &ApiGrpFc,
#ifdef EEV_DEF
	&ApiGrpEev,
#endif
#ifdef SENSOR_IP
	&ApiGrpIpsens,
#endif
#ifdef USE_ELECTROMETER_SDM
	&ApiGrpSdm,
#endif
};

void api_text_cat(char *buf, uint16_t cap, const char *sect, const char *name)
{
	char key[48];
	uint8_t n = 0;
	while(*sect && n < sizeof(key) - 2) key[n++] = *sect++;
	key[n++] = '.';
	for(; *name && n < sizeof(key) - 1; name++) key[n++] = (*name >= 'A' && *name <= 'Z') ? (char)(*name + 32) : *name;
	key[n] = 0;
	ApiCtx c;
	c.groups = apiGroups; c.ng = sizeof(apiGroups) / sizeof(apiGroups[0]);
	c.acts = 0; c.na = 0; c.role = ROLE_ADMIN; c.running = 0; c.scratch = 0; c.scratch_cap = 0;
	uint16_t len = (uint16_t)strlen(buf);
	if(len + 1 >= cap) return;
	ApiOut o;
	api_out_init(&o, buf + len, (uint16_t)(cap - len));
	api_text(&c, key, &o);
}

// ---- действия do ----
static int apiAct_power_on(ApiOut *o, const char *)  { HP.sendCommand(pSTART); api_put(o, "\"ok\""); return AE_OK; }
static int apiAct_power_off(ApiOut *o, const char *) { HP.sendCommand(pSTOP);  api_put(o, "\"ok\""); return AE_OK; }
// Сохраняет настройки и моточасы, записывает размер в o. Возвращает статус веб-API.
static int apiAct_save_all(ApiOut *o, const char *)
{
	int32_t r = HP.save_all(true);     // профили, расписание и настройки новым форматом
	if(r == ErrorNumber(ErrorCatalog::Code::kI2C_BUSY)) return AE_BUSY;   // другое сохранение ещё идёт
	if(r < 0) return AE_FAIL;
	api_put_int(o, r);             // число записанных байт, как отвечал set_SAVE
	return AE_OK;
}
// Сбрасывает заголовок настроек и ставит перезагрузку в очередь после записи.
// Записывает подтверждение в o и возвращает статус веб-API.
static int apiAct_reset_settings(ApiOut *o, const char *)
{
	if(HP.get_State() != pOFF_HP) return AE_BUSY;       // при работающем ТН команда не выполняется
	SettingsLock lock(HP.saving);
	if(!lock) return AE_BUSY;
	uint16_t d = 0;
	const uint8_t status = writeEEPROM_I2C(I2C_SETTING_EEPROM, (byte*)&d, sizeof(d));
	if(status) {
		HP.set_Warning(ErrorCatalog::Code::kSETTINGS_WRITE, "settings", status, "Не удалось сбросить настройки");
		return AE_FAIL;
	}
	// Сначала фиксируем успешную запись заголовка, затем разрешаем перезагрузку.
	journal.event(Journal::Stamp::Time, "API", "RESET", "Заголовок настроек сброшен, CRC16=н/д");
	HP.sendCommand(pRESET);
	api_put(o, "\"ok\"");
	return AE_OK;
}
static int apiAct_net_apply(ApiOut *o, const char *)
{
	o->applyNetwork = true;          // Диспетчер поставит запрос после попытки отправить ответ.
	api_put(o, "\"ok\"");
	return AE_OK;
}
static int apiAct_test_mail(ApiOut *o, const char *)
{
	if(!HP.message.setTestMail()) return AE_FAIL;            // письмо ставится в очередь, итог - ключ message.mail_ret
	api_put_str(o, HP.message.mailRecipient());                                       // получатель
	return AE_OK;
}
static int apiAct_test_sms(ApiOut *o, const char *)
{
	if(!HP.message.setTestSMS()) return AE_FAIL;
	api_put_str(o, HP.message.smsRecipient());
	return AE_OK;
}
// Взводит запрос пробной отправки на Народный мониторинг для главной веб-задачи.
// Параметр действия не используется. Пишет имя сервера в o и возвращает статус API.
static int apiAct_test_narodmon(ApiOut *o, const char *)
{
	if(!HP.clMQTT.get_NarodMonUse()) return AE_NA;           // отправка выключена
	HP.clMQTT.setTestNARMON();                               // только взводим флаг: обработчик может крутиться в любом потоке
	api_put_str(o, HP.clMQTT.get_narodMon_server());
	return AE_OK;
}
static int apiAct_reset_terr(ApiOut *o, const char *) { HP.Reset_TempErrors(); api_put(o, "\"ok\""); return AE_OK; }   // счётчики и коды ошибок датчиков температуры
// Поиск датчиков OneWire. Результат - прежняя строка "номер:тип:t:адрес;..." одним JSON-значением: страница датчиков её разбирает.
// Сканирование пишет во временную область второй половины выходного буфера, затем строка копируется в ответ.
static int apiAct_onewire_scan(ApiOut *o, const char *)
{
	if(HP.get_State() == pWORK_HP) return AE_BUSY;            // при работающем ТН не сканируется
	char *tmp = o->p + o->cap / 2;
	if(o->len >= o->cap / 2) return AE_TOO_BIG;
	tmp[0] = 0;
	HP.scan_OneWire(tmp);
	api_put_str(o, tmp);
	return AE_OK;
}
#ifdef USE_ELECTROMETER_SDM
// Программирует настройки SDM120. Аргумент команды не используется. Пишет подтверждение в o и возвращает статус API.
static int apiAct_sdm_program(ApiOut *o, const char *)
{
#ifdef DEMO
	(void)o;
	return AE_NA;
#endif
	if(!HP.dSDM.get_present()) return AE_NA;                   // счётчика нет
	if(!HP.dSDM.progConnect()) return AE_FAIL;               // параметры связи записаны, счётчик надо сбросить
	api_put(o, "\"ok\"");
	return AE_OK;
}
// Проверяет связь с SDM120. Аргумент команды не используется. Пишет подтверждение в o и возвращает статус API.
static int apiAct_sdm_link(ApiOut *o, const char *)
{
	if(!HP.dSDM.get_present()) return AE_NA;
	if(!HP.dSDM.uplinkSDM()) return AE_FAIL;                 // проверка связи, сброс флага сбоя
	api_put(o, "\"ok\"");
	return AE_OK;
}
#endif
#ifdef EEV_DEF
static int apiAct_eev_zero(ApiOut *o, const char *) { if(!HP.beginEEVService()) return AE_BUSY; int r = HP.dEEV.set_zero(); HP.endEEVService(); if(r != OK) return AE_FAIL; api_put_int(o, r); return AE_OK; }   // закрыть ЭРВ с запасом, ответ - код ошибки (0 - успех)
#endif
#if !defined(FC_VACON) && !defined(FC_ANALOG_CONTROL) && !defined(DEMO)
// Параметр Omron MX2 по таблице I570, приложение B-4.
struct OmronExportRegister {
	char name[5];       // Код параметра для сверки с руководством.
	uint16_t address;   // Номер регистра Omron, до вычитания единицы.
	uint8_t words;      // Ширина значения в 16-битных словах.
};

// Свойства привода и параметры, необходимые для сравнения рабочего и заводского профилей.
static const OmronExportRegister omronExportRegisters[] = {
	// Режим и обмен
	{"d060", 0x1057, 1}, {"b171", 0x13AE, 1}, {"P200", 0x16C8, 1},
	{"P400", MX2_P400, 1},
	// Электродвигатель
	{"H001", 0x1501, 1}, {"H102", 0x1571, 1}, {"H103", 0x1572, 1},
	{"H104", 0x1573, 1}, {"H105", 0x1574, 1}, {"H106", 0x1575, 1},
	{"H107", 0x1576, 1}, {"H108", 0x1577, 1}, {"H109", 0x1578, 1},
	{"H110", 0x1579, 2}, {"H111", 0x157B, 1}, {"H112", 0x157C, 1},
	{"H113", 0x157D, 1}, {"H116", 0x1581, 1}, {"H117", 0x1582, 1},
	{"H118", 0x1583, 1}, {"H119", 0x1584, 1}, {"H121", 0x1586, 1},
	{"H122", 0x1587, 1}, {"H123", 0x1588, 1},
	// Частоты, разгон и останов
	{"A001", 0x1201, 1}, {"A002", 0x1202, 1}, {"A003", 0x1203, 1},
	{"A004", 0x1204, 1}, {"A061", 0x124F, 2}, {"A062", 0x1251, 2},
	{"A082", 0x126A, 1}, {"F002", 0x1103, 2}, {"F003", 0x1105, 2},
	{"b082", 0x1355, 1}, {"b091", 0x135E, 1}, {"A063", 0x1253, 2},
	{"A064", 0x1255, 1}, {"A065", 0x1256, 2}, {"A066", 0x1258, 1},
	{"A067", 0x1259, 2}, {"A068", 0x125B, 1}, {"A069", 0x125C, 2},
	{"A070", 0x125E, 1},
	// Ограничение тока и перегрузки
	{"b012", 0x130D, 1}, {"b013", 0x130E, 1}, {"b021", 0x1316, 1},
	{"b022", 0x1317, 1}, {"b023", 0x1318, 1}, {"b083", 0x1356, 1},
	// Клеммы и выход аварии
	{"C001", 0x1401, 1}, {"C002", 0x1402, 1}, {"C003", 0x1403, 1},
	{"C004", 0x1404, 1}, {"C005", 0x1405, 1}, {"C006", 0x1406, 1},
	{"C007", 0x1407, 1}, {"C011", 0x140B, 1}, {"C012", 0x140C, 1},
	{"C013", 0x140D, 1}, {"C014", 0x140E, 1}, {"C015", 0x140F, 1},
	{"C016", 0x1410, 1}, {"C017", 0x1411, 1}, {"C026", 0x141A, 1},
	{"C036", 0x1424, 1},
	// RS-485
	{"C071", 0x144B, 1}, {"C072", 0x144C, 1}, {"C074", 0x144E, 1},
	{"C075", 0x144F, 1}, {"C076", 0x1450, 1}, {"C077", 0x1451, 1},
	{"C078", 0x1452, 1},
};
static_assert(sizeof(omronExportRegisters) / sizeof(omronExportRegisters[0]) == 72, "Omron export profile");

// Проверяет фактическую остановку привода и возвращает ошибку для действия API.
// writing включает проверку поддерживаемого формата записи. Параметры привода не изменяет.
static int apiOmronSettingsAccess(bool writing)
{
	switch(HP.dFC.checkSettingsAccess()) {
	case OmronSettingsAccess::Ready: return AE_OK;
	case OmronSettingsAccess::ReadOnly: return writing ? AE_NA : AE_OK;
	case OmronSettingsAccess::Running: return AE_BUSY;
	case OmronSettingsAccess::Unavailable: return AE_NA;
	}
	return AE_FAIL;
}

// Читает таблицу параметров Omron в o, аргумент действия не используется.
// Возвращает статус снимка. Отказ чтения отдельного регистра сохраняет как код Modbus.
static int apiAct_fc_export(ApiOut *o, const char *)
{
	if(!HP.beginOmronExport()) return AE_BUSY;
	int status = apiOmronSettingsAccess(false);
	if(status == AE_OK) {
		uint8_t lost = 0;
		char delimiter = '[';
		for(const auto &reg : omronExportRegisters) {
			if(!HP.dFC.settingsHeatPumpStopped() || HP.isCommand() != pEMPTY) { status = AE_BUSY; break; }
			uint16_t data[2];
			const auto result = Modbus.readHoldingRegistersNN(FC_MODBUS_ADR, reg.address - 1, reg.words, data);
			Watchdog_AliveHere();
			if(result.kind == ModbusKind::Transport || result.kind == ModbusKind::Unavailable ||
			   result.kind == ModbusKind::Busy) {
				if(++lost == 3) { status = AE_FAIL; break; }
			} else lost = 0;
			api_putc(o, delimiter);
			delimiter = ',';
			api_putc(o, '[');
			api_put_str(o, reg.name);
			api_putc(o, ','); api_put_int(o, reg.address);
			api_putc(o, ',');
			if(result.Succeeded()) api_put_int(o, data[0]); else api_put(o, "null");
			api_putc(o, ',');
			if(result.Succeeded() && reg.words == 2) api_put_int(o, data[1]); else api_put(o, "null");
			api_putc(o, ','); api_put_int(o, result.Number());
			api_putc(o, ','); api_put_int(o, result.raw);
			api_putc(o, ']');
		}
		if(status == AE_OK) status = apiOmronSettingsAccess(false);
		api_putc(o, ']');
	}
	HP.endOmronExport();
	return status;
}

// Ставит в очередь программирование остановленного Omron по Modbus.
// Аргумент команды не используется. Пишет подтверждение в o и возвращает статус API.
static int apiAct_fc_program(ApiOut *o, const char *)
{
	if(HP.omronServiceBusy()) return AE_BUSY;
	const int status = apiOmronSettingsAccess(true);
	if(status != AE_OK) return status;
	if(!HP.queueOmronProgram()) return AE_BUSY;
	api_put(o, "\"ok\"");
	return AE_OK;
}
#endif
static int apiAct_reset_fc_errors(ApiOut *o, const char *)
{
	if(!HP.dFC.get_present()) return AE_NA;
#ifndef FC_ANALOG_CONTROL
	HP.dFC.reset_errorFC();
#endif
	api_put(o, "\"ok\"");
	return AE_OK;
}
static int apiAct_reset_fc(ApiOut *o, const char *)
{
	if(!HP.dFC.get_present()) return AE_NA;
	if(!HP.dFC.reset_FC()) return AE_FAIL;
#ifdef FC_VACON
	HP.dFC.set_nominal_power();                                 // после сброса номинальная мощность читается заново
	api_put_int(o, HP.dFC.nominal_power);
#else
	api_put(o, "\"ok\"");
#endif
	return AE_OK;
}
// Профили. Параметр p - номер слота с 0 (copy: «из:в»). Те же проверки, что делали прежние loadProfile/eraseProfile/copyProfile.
static int api_slot_arg(const char *p)
{
	if(p[0] < '0' || p[0] > '9' || (p[1] && (p[1] < '0' || p[1] > '9')) || (p[1] && p[2])) return -1;   // одна-две цифры
	int n = atoi(p);
	return n < I2C_PROFIL_NUM ? n : -1;
}
static int apiAct_profile_load(ApiOut *o, const char *p)
{
	int n = api_slot_arg(p);
	if(n < 0) return AE_BAD_VALUE;
	int32_t r = HP.switch_profile(n);      // тот же путь, что у расписания: ещё и Option.numProf
	if(r < 0) return AE_FAIL;
	api_put_int(o, r);
	return AE_OK;
}
// Удаляет профиль с номером из p, записывает длину в o. Возвращает статус веб-API.
static int apiAct_profile_erase(ApiOut *o, const char *p)
{
	int n = api_slot_arg(p);
	if(n < 0) return AE_BAD_VALUE;
	if(n == HP.Prof.get_idProfile() || HP.Schdlr.UsesProfile(n)) return AE_CONFLICT;   // текущий профиль или есть в расписании
	SettingsLock lock(HP.saving);
	if(!lock) return AE_BUSY;
	int32_t r = HP.Prof.erase(n);
	HP.Prof.update_list(HP.Prof.get_idProfile());
	if(r < 0) return AE_FAIL;
	api_put_int(o, r);
	return AE_OK;
}
// Копирует профиль по паре номеров в p, записывает подтверждение в o. Возвращает статус веб-API.
static int apiAct_profile_copy(ApiOut *o, const char *p)
{
	if(p[0] < '0' || p[0] > '9' || p[1] != ':' || p[2] < '0' || p[2] > '9' || p[3]) return AE_BAD_VALUE;
	SettingsLock lock(HP.saving);
	if(!lock) return AE_BUSY;
	int8_t r = HP.Prof.copy_slot(p[0] - '0', p[2] - '0');
	if(r < -1) return AE_FAIL;
	if(r < 0) return AE_BAD_VALUE;
	if(r == 0) return AE_CONFLICT;                          // в текущий профиль копировать нельзя
	api_put(o, "\"ok\"");
	return AE_OK;
}
static int apiAct_dbg_default(ApiOut *o, const char *) { dbgFlags = Dbg_Defaults(); api_put(o, "\"ok\""); return AE_OK; }   // все флаги в рабочий набор
// Расписание: очистка календарей, чтение из EEPROM и запись только расписания (общее сохранение - save.all)
static int apiAct_schedule_clear(ApiOut *o, const char *) { HP.Schdlr.web_set_param((char*) "Clear", (char*) ""); api_put(o, "\"ok\""); return AE_OK; }
// Загружает расписание и записывает его длину в o. Возвращает статус веб-API.
static int apiAct_schedule_load(ApiOut *o, const char *)
{
	SettingsLock lock(HP.saving);
	if(!lock) return AE_BUSY;
	const int16_t result = HP.Schdlr.load();
	if(result < 0) return AE_FAIL;
	api_put_int(o, result);
	return AE_OK;
}
// Сохраняет расписание и записывает OK в o при успехе. Возвращает статус веб-API.
static int apiAct_save_schedule(ApiOut *o, const char *) { int8_t r = HP.Schdlr.save(); if(r == ErrorNumber(ErrorCatalog::Code::kI2C_BUSY)) return AE_BUSY; if(r < 0) return AE_FAIL; api_put_int(o, r); return AE_OK; }
static int apiAct_chart_clear(ApiOut *o, const char *) { HP.clearChart(); api_put(o, "\"ok\""); return AE_OK; }   // сбросить ряды в ОЗУ
// Статистика и подготовка к обновлению: счётчики, статистика, история на SD
static int api_save_stats(ApiOut *o)
{
	int16_t r;
	if((r = HP.save_motoHour()) == OK)
		if((r = Stats.SaveStats(1)) == OK)
			r = Stats.SaveHistory(1);
	if(r != OK) return AE_FAIL;
	api_put_int(o, r);
	return AE_OK;
}
static int apiAct_save_stats(ApiOut *o, const char *) { return api_save_stats(o); }
static int apiAct_save_prepare_update(ApiOut *o, const char *)
{
	if(HP.is_compressor_on()) return AE_BUSY;
#ifdef EEV_DEF
	if(!HP.beginEEVService()) return AE_BUSY;
	int8_t eevResult = HP.dEEV.get_EEV() != -1 ? HP.dEEV.set_EEV(HP.dEEV.get_maxEEV()) : OK;
	HP.endEEVService();
	if(eevResult != OK) return AE_FAIL;
#endif
	return api_save_stats(o);
}
// Служебные действия страниц «Система», «Задачи», «Журнал», «Modbus»
static int apiAct_reset_controller(ApiOut *o, const char *) { HP.sendCommand(pRESET); api_put(o, "\"ok\""); return AE_OK; }   // сначала штатный останов ТН: до минуты
static int apiAct_reset_journal(ApiOut *o, const char *) { journal.Format(); api_put(o, "\"ok\""); return AE_OK; }
static int apiAct_reset_webstat(ApiOut *o, const char *) { memset(&webStat, 0, sizeof(webStat)); api_put(o, "\"ok\""); return AE_OK; }   // замок сети у web_server
// Счётчики шины SPI (вкладка «SPI&Web»). Отказы CMD18 не сбрасываются: по их росту SD_ReadMode пишет в журнал.
static int apiAct_reset_spi(ApiOut *o, const char *)
{
	ServiceWarningsResetSpi();
	sdBusyMaxMs = 0;
	api_put(o, "\"ok\"");
	return AE_OK;
}
// Тест носителей и шины (spiTestRun, WebServer.cpp). Файлы читаются в свободную часть выходного буфера: ответ - меньше SPI_TEST_JSON байт,
// он пишется в начало, рабочий буфер - за ним. Около 0,1 с, замок сети держится всё это время.
#define SPI_TEST_JSON 400
static int apiAct_spi_test(ApiOut *o, const char *)
{
	const int32_t room = (int32_t) o->cap - o->len - SPI_TEST_JSON - 1;
	if(room < 1024) return AE_TOO_BIG;
	SpiTest t;
	spiTestRun(&t, (uint8_t *) (o->p + o->len + SPI_TEST_JSON), (uint16_t) (room > 6144 ? 6144 : room));
	char h[5];
	const SpiReadStat *rd[2] = { &t.flash, &t.sd };
	const char *nm[2] = { "flash", "sd" };
	api_put(o, "{\"file\":"); api_put_str(o, INDEX_FILE);
	for(uint8_t i = 0; i < 2; i++) {
		api_put(o, ",\""); api_put(o, nm[i]); api_put(o, "\":{\"res\":"); api_put_int(o, rd[i]->res);
		api_put(o, ",\"size\":"); api_put_int(o, (int32_t) rd[i]->size);
		api_put(o, ",\"us\":"); api_put_int(o, (int32_t) rd[i]->us);
		m_snprintf(h, sizeof(h), "%04X", (unsigned) rd[i]->crc);
		api_put(o, ",\"crc\":"); api_put_str(o, h); api_putc(o, '}');
	}
	api_put(o, ",\"reg8_ns\":"); api_put_int(o, (int32_t) t.reg8_ns);
	api_put(o, ",\"reg16_ns\":"); api_put_int(o, (int32_t) t.reg16_ns);
	api_put(o, ",\"open_us\":"); api_put_int(o, (int32_t) t.open_us);
	api_put(o, ",\"read16_ns\":"); api_put_int(o, (int32_t) t.read16_ns);
	api_putc(o, '}');
	return AE_OK;
}
// Подтверждает сброс счётчиков после записи в EEPROM.
static int resetCounters(ApiOut *o, bool full)
{
	if(HP.resetCount(full) != OK) return AE_FAIL;
	journal.event(Journal::Stamp::Time, "API", "RESET", "%s", full ? "Сброшены все счётчики" : "Сброшены сезонные счётчики");
	api_put(o, "\"ok\"");
	return AE_OK;
}
static int apiAct_reset_counters(ApiOut *o, const char *) { return resetCounters(o, false); }
static int apiAct_reset_counters_all(ApiOut *o, const char *) { return resetCounters(o, true); }
static int apiAct_wdt_reset(ApiOut *o, const char *)       // обнулить замеры наблюдателя; таблицу замеров читают отдельно (sys.wdt)
{
	if(o->cap - o->len < 1024) return AE_TOO_BIG;
	char *t = o->p + o->cap - 1024;                            // таблица пишется в свободный хвост буфера и отбрасывается
	t[0] = 0;
	Watchdog_StatWeb(t, 1);
	api_put(o, "\"ok\"");
	return AE_OK;
}
static int apiAct_tasks_reset(ApiOut *o, const char *)
{
#ifdef STAT_FREE_RTOS
	vTaskResetRunTimeCounters();
	api_put(o, "\"ok\"");
	return AE_OK;
#else
	return AE_NA;
#endif
}
// Записывает в o код каталога и исходный байт отказа result, если он получен по шине.
static void api_put_modbus_failure(ApiOut *o, ModbusResult result)
{
	api_put(o, "{\"err\":"); api_put_int(o, result.Number());
	if(result.kind == ModbusKind::Exception || result.kind == ModbusKind::Transport ||
	   (result.kind == ModbusKind::Local && result.raw)) {
		api_put(o, ",\"kind\":"); api_put_str(o, ErrorDetailToken(ModbusDetail(result).kind));
		api_put(o, ",\"raw\":"); api_put_int(o, result.raw);
	}
	api_putc(o, '}');
}

// Читает регистр или катушку id:par в указанном формате type.
// Записывает результат обмена в result и добавляет значение в o. Для неизвестного типа возвращает false.
static bool api_read_modbus_value(ApiOut *o, uint8_t id, uint16_t par, char type, ModbusResult &result)
{
	uint16_t w16 = 0;
	int32_t l32 = 0;
	float f = 0;
	if(type == 'w') { if((result = Modbus.readInputRegisters16(id, par, &w16)).Succeeded()) api_put_int(o, w16); }
	else if(type == 'l') { if((result = Modbus.readInputRegisters32(id, par, (uint32_t *)&l32)).Succeeded()) api_put_int(o, l32); }
	else if(type == 'i') { if((result = Modbus.readInputRegistersFloat(id, par, &f)).Succeeded()) api_put_dec(o, (int32_t) (f * 100), 100); }
	else if(type == 'h') { if((result = Modbus.readHoldingRegisters16(id, par, &w16)).Succeeded()) api_put_int(o, w16); }
	else if(type == 'f') { if((result = Modbus.readHoldingRegistersFloat(id, par, &f)).Succeeded()) api_put_dec(o, (int32_t) (f * 100), 100); }
	else if(type == 'c') { if((result = Modbus.readCoil(id, par, (boolean *)&w16)).Succeeded()) api_put_int(o, w16 & 1); }
	else return false;
	return true;
}

// Разбирает p формата «устройство:тип:адрес[=значение]» и пишет в o результат обмена.
// wr разрешает запись перед контрольным чтением. Возвращает статус обработки API.
static int api_modbus(ApiOut *o, const char *p, bool wr)
{
	const char *c1 = strchr(p, ':');
	if(!c1 || c1 == p || !c1[1] || c1[2] != ':' || !c1[3]) return AE_BAD_VALUE;
	uint8_t id = (uint8_t) atoi(p);
	char type = c1[1];
	const char *av = c1 + 3;
	uint16_t par = (uint16_t) atoi(av);
	const char *val = 0;
	if(wr) { val = strchr(av, '='); if(!val || !val[1]) return AE_BAD_VALUE; val++; }
	if(id == FC_MODBUS_ADR && par) par--;                      // в документации инвертора нумерация регистров с 1, а в Modbus с 0
	ModbusResult result{};
	if(wr) {
		float x = my_atof(val);
		if(x == ATOF_ERROR) return AE_BAD_VALUE;
		if(type == 'h') result = Modbus.writeHoldingRegisters16(id, par, (int32_t) x);
		else if(type == 'f') result = Modbus.writeHoldingRegistersFloat(id, par, x);            // float целиком: приведение к int32_t теряло дробную часть
		else if(type == 'c') result = Modbus.writeSingleCoil(id, par, (int) x);
		else return AE_BAD_VALUE;
		_delay(MODBUS_TIME_TRANSMISION * 10);                  // пауза перед чтением обратно
	}
	if(result.Succeeded()) {
		const uint16_t mark = o->len;
		api_put(o, "{\"v\":");
		if(!api_read_modbus_value(o, id, par, type, result)) return AE_BAD_VALUE;
		if(result.Succeeded()) { api_putc(o, '}'); return AE_OK; }
		o->len = mark; o->p[mark] = 0;                         // откат заготовки «{"v":» без вычитания из переполненного буфера
	}
	api_put_modbus_failure(o, result);
	return AE_OK;
}
static int apiAct_modbus_read(ApiOut *o, const char *p) { return api_modbus(o, p, false); }
static int apiAct_modbus_write(ApiOut *o, const char *p) { return api_modbus(o, p, true); }
static int apiAct_ntp_update(ApiOut *o, const char *) { HP.timeNTP = 0; api_put(o, "\"ok\""); return AE_OK; }     // 0 - обновить сразу, в ближайшем проходе основного цикла
#ifdef TEST_WATCHDOG
// Проверка наблюдателя (С-18): задача p (Watchdog.h) перестаёт отмечаться живой, наблюдатель обязан
// записать причину и сбросить контроллер. p=-1 - отменить.
extern volatile int8_t wdtHangTask;
static int apiAct_test_wdt(ApiOut *o, const char *p)
{
	char *end;
	long n = strtol(p, &end, 10);
	if(end == p || *end || n < -1 || n >= WDT_TASK_COUNT) return AE_BAD_VALUE;
	wdtHangTask = (int8_t) n;
	journal.jprintf_time("TEST: task %ld stops watchdog beats\n", n);
	api_put(o, "\"ok\"");
	return AE_OK;
}
#endif
static const ApiAction apiActions[] = {
	{ "power.on",       1, apiAct_power_on },
	{ "net.apply",      0, apiAct_net_apply },
	{ "ntp.update",     0, apiAct_ntp_update },
	{ "reset.terr",     0, apiAct_reset_terr },
	{ "chart.clear",    0, apiAct_chart_clear },
	{ "reset.controller", 0, apiAct_reset_controller },
	{ "reset.journal",  0, apiAct_reset_journal },
	{ "reset.counters", 0, apiAct_reset_counters },
	{ "reset.webstat", 0, apiAct_reset_webstat },
	{ "reset.spi",      0, apiAct_reset_spi },
	{ "spi.test",       0, apiAct_spi_test },
	{ "reset.counters_all", 0, apiAct_reset_counters_all },
	{ "wdt.reset",      0, apiAct_wdt_reset },
	{ "tasks.reset",    0, apiAct_tasks_reset },
	{ "modbus.read",    0, apiAct_modbus_read },
	{ "modbus.write",   0, apiAct_modbus_write, 1 },   // запись регистров инвертора только при остановленном ТН (В-5)
	{ "dbg.default",    0, apiAct_dbg_default },
	{ "onewire.scan",   0, apiAct_onewire_scan },
#ifdef EEV_DEF
	{ "eev.zero",       0, apiAct_eev_zero, 1 },
#endif
#if !defined(FC_VACON) && !defined(FC_ANALOG_CONTROL) && !defined(DEMO)
	{ "fc.program",     0, apiAct_fc_program },
	{ "fc.export",      0, apiAct_fc_export },
#endif
	{ "reset.fc_errors", 0, apiAct_reset_fc_errors },
	{ "reset.fc",       0, apiAct_reset_fc },
#ifdef USE_ELECTROMETER_SDM
	{ "sdm.program",    0, apiAct_sdm_program },
	{ "sdm.link",       0, apiAct_sdm_link },
#endif
	{ "test.mail",      0, apiAct_test_mail },
	{ "test.sms",       0, apiAct_test_sms },
#ifdef TEST_WATCHDOG
	{ "test.wdt",       0, apiAct_test_wdt },
#endif
	{ "test.narodmon",  0, apiAct_test_narodmon },
	{ "power.off",      1, apiAct_power_off },
	{ "profile.load",   1, apiAct_profile_load },
	{ "profile.erase",  0, apiAct_profile_erase },
	{ "profile.copy",   0, apiAct_profile_copy },
	{ "save.all",       0, apiAct_save_all },
	{ "save.schedule",  0, apiAct_save_schedule },
	{ "save.stats",     0, apiAct_save_stats },
	{ "save.prepare_update", 0, apiAct_save_prepare_update, 1 },
	{ "schedule.clear", 0, apiAct_schedule_clear },
	{ "schedule.load",  0, apiAct_schedule_load },
	{ "reset.settings", 0, apiAct_reset_settings },
};

// ---- ответ ----
// Малый ответ целиком (ошибки запроса): заголовок с настоящим Content-Length.
static uint8_t api_reply_small(uint8_t thread, const char *status, const char *body)
{
	char *ob = Socket[thread].outBuf;
	strcpy(ob, "HTTP/1.1 ");
	strcat(ob, status);
	strcat(ob, HEADER_API_TAIL);
	_itoa(strlen(body), ob);
	strcat(ob, "\r\n\r\n");
	strcat(ob, body);
	return sendBufferRTOS(thread, (byte*) ob, strlen(ob)) != 0;
}
// Записывает в o версии и возможности сборки для клиента из контекста c.
// Результат возвращается через буфер ответа.
static void api_ver(const ApiCtx *c, ApiOut *o)
{
	api_put(o, "{\"proto\":" ); api_put_int(o, API_PROTO);
	api_put(o, ",\"fw\":\"" VERSION "\",\"sch\":\""); api_put_hex32(o, api_schema(c));
	api_put(o, c->role == ROLE_ADMIN ? "\",\"role\":\"admin\"" : "\",\"role\":\"user\"");
	api_put(o, HP.safeNetwork ? ",\"safe_net\":1" : ",\"safe_net\":0");
	api_put(o, ",\"caps\":{\"cool\":"); api_put(o, HouseOnlyHeat ? "0" : "1");
	api_put(o,
#ifdef FC_ANALOG_CONTROL
		",\"fc_analog\":1"
#else
		",\"fc_analog\":0"
#endif
#ifdef FC_VACON
		",\"fc_type\":\"vacon\""
#else
		",\"fc_type\":\"omron\""
#endif
#if !defined(FC_VACON) && !defined(FC_ANALOG_CONTROL) && !defined(DEMO)
		",\"fc_program\":1"
#else
		",\"fc_program\":0"
#endif
#ifdef TCOMPIN
		",\"tcompin\":1"
#else
		",\"tcompin\":0"
#endif
#ifdef EEV_PREFER_PERCENT
		",\"eev_units\":\"pct\""
#else
		",\"eev_units\":\"steps\""
#endif
		",\"time_proto\":\"NTP\""
#ifdef USE_ELECTROMETER_SDM
		",\"sdm\":1"
#else
		",\"sdm\":0"
#endif
		",\"mqtt\":1"
		);
#ifdef SENSOR_IP
	api_put(o, ",\"ipsens\":"); api_put_int(o, IPNUMBER);
#else
	api_put(o, ",\"ipsens\":0");
#endif
	api_put(o, ",\"scheme\":"); api_put_int(o, HP_SCHEME);            // номер схемы ТН (Config.h): страница «Схема» выбирает по нему раскладку
	api_put(o, "}}");
}

// Запрос /api/<глагол>?<параметры>. Возвращает 0, если ответ не удалось отправить.
uint8_t api_dispatch(uint8_t thread)
{
	char *ob = Socket[thread].outBuf;
	const char *path = Socket[thread].inPtr + 4;     // после "api/"
	if(strlen(Socket[thread].inPtr) > NET_CHUNK_SIZE - 100)
		return api_reply_small(thread, "414 URI Too Long", "{\"e\":\"too_big\"}");
	const char *q = path;
	while(*q && *q != '?' && *q != '&') q++;
	uint8_t vl = (uint8_t)(q - path);
	if(*q == '?') q++;                               // дальше - параметры (при '&' сразу хвост авторизации)

	// Заголовок с фиксированной шириной поля длины (пробелы после двоеточия допустимы), тело сразу за ним.
	strcpy(ob, "HTTP/1.1 200 OK");
	strcat(ob, HEADER_API_TAIL);
	char *num = ob + strlen(ob);
	memset(num, ' ', 6);
	strcpy(num + 6, "\r\n\r\n");
	char *body = num + 6 + 4;

	ApiCtx c;
	c.groups = apiGroups; c.ng = sizeof(apiGroups) / sizeof(apiGroups[0]);
	c.acts = apiActions;  c.na = sizeof(apiActions) / sizeof(apiActions[0]);
	c.role = GETBIT(Socket[thread].flags, fUser) ? ROLE_USER : ROLE_ADMIN;
	c.running = HP.IsWorkingNow();
	bool wr = (vl == 3 && !strncmp(path, "set", 3)) || (vl == 2 && !strncmp(path, "do", 2));
	c.scratch_cap = wr ? API_SCRATCH_W : API_SCRATCH;
	c.scratch = ob + sizeof(Socket[thread].outBuf) - c.scratch_cap;
	ApiOut o;
	api_out_init(&o, body, (uint16_t)(c.scratch - body));

	int r = -1;
	if(vl == 3 && !strncmp(path, "get", 3)) {
		const uintptr_t tail = (reinterpret_cast<uintptr_t>(c.scratch) - sizeof(ApiEventSnapshot)) &
		                       ~static_cast<uintptr_t>(alignof(ApiEventSnapshot) - 1);
		auto *events = new (reinterpret_cast<void *>(tail)) ApiEventSnapshot;
		o.cap = reinterpret_cast<char *>(tail) - body;
		o.events = events;
		HP.get_errorEvent(events->error);
		events->warning = HP.get_lastWarning(events->warningText, sizeof(events->warningText));
		r = api_get(&c, q, &o);
	}
	else if(vl == 3 && !strncmp(path, "set", 3)) r = api_set(&c, q, &o);
	else if(vl == 2 && !strncmp(path, "do", 2)) r = api_do(&c, q, &o);
	else if(vl == 4 && !strncmp(path, "meta", 4)) r = api_meta(&c, q, &o);
	else if(vl == 5 && !strncmp(path, "chart", 5)) r = api_chart(q, &o);
	else if(vl == 6 && !strncmp(path, "errors", 6)) r = api_errors(q, &o);
	else if(vl == 6 && !strncmp(path, "events", 6)) {
		if(!journal.recentEvents(o)) return api_reply_small(thread, "503 Service Unavailable", "{\"e\":\"busy\"}");
		r = o.over ? -2 : 0;
	}
	else if(vl == 3 && !strncmp(path, "ver", 3)) { api_ver(&c, &o); r = o.over ? -2 : 0; }

	if(r == -1) return api_reply_small(thread, "400 Bad Request", "{\"e\":\"bad_request\"}");
	if(r == -2) return api_reply_small(thread, "200 OK", "{\"d\":{},\"e\":{\"*\":\"too_big\"}}");
	// длина тела в поле Content-Length, выровнено вправо
	uint16_t n = o.len;
	for(int8_t i = 5; i >= 0 && n; i--) { num[i] = (char)('0' + n % 10); n /= 10; }
	if(!o.len) num[5] = '0';
	const bool sent = sendBufferRTOS(thread, (byte*) ob, (uint16_t)(body - ob) + o.len) != 0;
	if(o.applyNetwork) requestNetChipReset(NetworkResetCause::Settings);
	return sent;
}
