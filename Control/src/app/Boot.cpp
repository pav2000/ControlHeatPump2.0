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
#include "../net/Network.h"
#include "../net/WebShared.h"
#include <SerialFlash.h>

// ---------------------------------------------------------------------------
// Та ли микросхема памяти стоит, что выбрана в Config.h. Различаем по ЧИСЛУ БАНКОВ на шине:
// AT24C512 отвечает только на 0x50, FM24V10 - на 0x50 и 0x51 (два банка по 64 КБ). Это работает,
// пока из двух микросхем одна 64 КБ одним банком, а другая 128 КБ двумя; для FRAM 64 КБ (FM24V05)
// понадобится другой признак: записать байт и сразу прочитать - EEPROM на время внутреннего
// цикла записи (~5 мс) не отвечает, FRAM отвечает немедленно (на этом построен цикл ожидания в
// extEEPROM::write).
// Звать НАДО до journal.Init(): журнал читается по длине JOURNAL_LEN, выведенной из выбранного
// макроса; при завышенной длине чтение уходит за конец чипа. Ошибка чтения журнала
// без этой проверки приводит к трём попыткам восстановления I2C с паузами.
enum class I2cMemoryCheck : uint8_t {
	Ok,       // Число отвечающих банков совпадает с конфигурацией.
	NoChip,   // Основной банк памяти не ответил.
	TooSmall, // Для выбранной конфигурации нужен второй банк.
	TooBig    // Второй банк есть, конфигурация использует только первый.
};
// Результат проверки памяти перед инициализацией журнала.
static I2cMemoryCheck i2cMemCheck = I2cMemoryCheck::Ok;

// Проверяет отклик банков I²C и возвращает результат сверки с конфигурацией памяти.
static I2cMemoryCheck i2c_check_memory(void)
{
	Wire.begin();                                  // идемпотентно, Init ниже зовёт то же
	Wire.beginTransmission(I2C_ADR_EEPROM);
	if(Wire.endTransmission() != 0) return I2cMemoryCheck::NoChip;
	Wire.beginTransmission(I2C_ADR_EEPROM + 1);    // второй банк FM24V10
	bool second = Wire.endTransmission() == 0;
#if I2C_MEMORY_TOTAL != I2C_SIZE_EEPROM
	if(!second) return I2cMemoryCheck::TooSmall;          // объявлено 128 КБ, а банк один
#else
	if(second)  return I2cMemoryCheck::TooBig;            // объявлено 64 КБ, а банка два
#endif
	return I2cMemoryCheck::Ok;
}

// Словами для get_CONST1 - чтобы расхождение было видно не только в журнале,
// который при нём и ломается.
const char *i2c_mem_check_note(void)
{
	switch(i2cMemCheck) {
	case I2cMemoryCheck::Ok: return "";
	case I2cMemoryCheck::TooSmall: return " - НО ВТОРОЙ БАНК НЕ ОТВЕЧАЕТ, выбран не тот чип!";
	case I2cMemoryCheck::TooBig:   return " - НО НА ПЛАТЕ ВТОРОЙ БАНК ЕСТЬ, используется половина чипа";
	case I2cMemoryCheck::NoChip:   return " - НО ЧИП НЕ ОТВЕЧАЕТ";
	}
	return "";
}

// Режим загрузки, выбранный кнопкой KEY1. Замер идёт в самом начале setup, а в HP переносится
// только на шаге 3: initHeatPump() обнуляет safeNetwork, и запись в HP до него была бы затёрта
// молча.
static KeyBootMode keyBootMode = KEY_BOOT_NONE;
static uint32_t    keyBootHeld = 0;         // измеренное удержание, мсек, для журнала
static bool        keyWasDownAtBoot = false;// кнопка была нажата при включении

// Выключает выходы и сбрасывает плату после сбоя ядра с кодом n.
extern "C" void vApplicationFaultHook(int n) __attribute__((noreturn));

// Настраивает выводы и шины платы, считывает выбор режима загрузки кнопкой.
// Аргументов и результата нет, выбранный режим сохраняется для загрузки настроек.
static void setupHardware()
{
	// 1. Инициализация
	// Баг разводки дуе (вероятность). Есть проблема с инициализацией spi.  Ручками прописываем
	// https://groups.google.com/a/arduino.cc/forum/#!topic/developers/0PUzlnr7948
	// http://forum.arduino.cc/index.php?topic=243778.0;nowap
	pinMode(PIN_SPI_SS0,INPUT_PULLUP);          // Eth Pin 77
	pinMode(PIN_SPI_SS1,INPUT_PULLUP);          // SD Pin  87
	pinMode(PIN_SPI_CS_SD,INPUT_PULLUP);        // сигнал CS управление SD картой
	pinMode(PIN_SPI_CS_W5XXX,INPUT_PULLUP);     // сигнал CS управление сетевым чипом

#ifdef SPI_FLASH
	pinMode(PIN_SPI_CS_FLASH,INPUT_PULLUP);     // сигнал CS управление чипом флеш памяти
	pinMode(PIN_SPI_CS_FLASH,OUTPUT);           // сигнал CS управление чипом флеш памяти
#endif
	digitalWriteDirect(PIN_SPI_CS_SD,HIGH);     // все устройства SPI выключены (драйверы шины их ещё не настроили - spiBusDeselectAll рано)
	digitalWriteDirect(PIN_SPI_CS_W5XXX,HIGH);
#ifdef SPI_FLASH
	digitalWriteDirect(PIN_SPI_CS_FLASH,HIGH);
#endif
	// Отключить питание (VUSB) на Native USB
	Set_bits(UOTGHS->UOTGHS_CTRL, UOTGHS_CTRL_VBUSHWC);
	PIO_Configure(PIOB, PIO_OUTPUT_0, PIO_PB10A_UOTGVBOF, PIO_DEFAULT);
	PIOB->PIO_CODR = PIO_PB10A_UOTGVBOF; // =0
	//

#ifdef POWER_CONTROL                        // Включение питания платы если необходимо НАДП здесь, иначе I2C память рабоать не будет
	pinMode(PIN_POWER_ON,OUTPUT);
	digitalWriteDirect(PIN_POWER_ON, LOW);
#endif

	// Борьба с зависшими устройствами на шине  I2C (в первую очередь часы) неудачный сброс
	Recover_I2C_bus();
	delay(1);

	// Настройка сервисных выводов
	pinMode(PIN_KEY1, INPUT_PULLUP);        // Кнопка 1
	pinMode(PIN_BEEP, OUTPUT);              // Выход на пищалку
	pinMode(PIN_LED_OK, OUTPUT);            // Зелёный светодиод, инверсный: LOW - горит
	digitalWriteDirect(PIN_BEEP,LOW);       // Выключить пищалку
	digitalWriteDirect(PIN_LED_OK,HIGH);    // Выключить светодиод

	// Выбор режима загрузки по кнопке KEY1. Самое раннее место, где это возможно:
	// от сброса прошли единицы миллисекунд, а пищалка со светодиодом уже настроены,
	// значит выбранный режим можно подтвердить оператору сигналом. Дальше по setup
	// точки нет: до шага 3 проходят журнал со сканированием памяти и повторы I2C,
	// и сколько там времени - заранее неизвестно.
	// GetTickCount() - миллисекунды с подачи питания, до старта шедулера тоже идёт.
	if(!digitalReadDirect(PIN_KEY1)) {
		keyWasDownAtBoot = true;
		uint32_t t0 = GetTickCount();
		// КОРОТКИЙ СИГНАЛ СРАЗУ: "кнопка видна, отсчёт пошёл, отпускай -
		// будет встроенная морда". Без него оператор держит кнопку вслепую:
		// отсчёт идёт от момента, когда загрузка дошла сюда, а момент этот
		// ничем не показан.
		//
		// Эти 60 мс лежат ВНУТРИ окна замера, поэтому любое засчитанное
		// нажатие не короче сигнала, и порог KEY_PRESS_MIN на практике ни на
		// что не влияет: дребезг отсекается уже тем, что кнопка была нажата в
		// момент опроса. Порог оставлен контрактом key_boot_mode и покрыт
		// проверками на хосте.
		digitalWriteDirect(PIN_BEEP, HIGH);
		digitalWriteDirect(PIN_LED_OK, LOW);
		delay(TIME_BEEP_KEY_START);
		digitalWriteDirect(PIN_BEEP, LOW);
		digitalWriteDirect(PIN_LED_OK, HIGH);
		do {
			Watchdog_AliveHere();           // до шедулера сбрасывает вачдог напрямую
			delay(10);
			keyBootHeld = GetTickCount() - t0;
		} while(!digitalReadDirect(PIN_KEY1) && keyBootHeld < KEY_HOLD_SAFENET);
		keyBootMode = key_boot_mode(keyBootHeld);
		// ДЛИННЫЙ СИГНАЛ - только когда додержали до аварийного режима. Звучит
		// в момент выбора, пока кнопку ещё держат: "взведено, можно отпускать".
		// После отпускания не пищит ничто: один сигнал - встроенная морда, два
		// (короткий, затем длинный) - safeNetwork. Прежде оба режима давали по
		// одному писку, и различались они только длительностью, которую на слух
		// сравнить не с чем.
		if(keyBootMode == KEY_BOOT_SAFENET) {
			digitalWriteDirect(PIN_BEEP, HIGH);
			digitalWriteDirect(PIN_LED_OK, LOW);
			delay(TIME_BEEP_KEY_SAFENET);
			digitalWriteDirect(PIN_BEEP, LOW);
			digitalWriteDirect(PIN_LED_OK, HIGH);
		}
	}

}

// Инициализирует журнал, память, контроллер и носители веб-интерфейса.
// Аргументов нет, возвращает сведения о прошлом сбросе для решения об автозапуске.
static BootInfo setupStorage()
{
	// 2. Инициализация журнала
	uint8_t b;
	uint8_t ret = eepromI2C.read(I2C_COUNT_EEPROM, &b, 1);
	if(ret == 0 && b != I2C_COUNT_EEPROM_HEADER && b != 0xFF) ret = 0xFF;
	SerialDbg.begin(UART_SPEED);                   // Если надо инициализировать отладочный порт
	// Подтверждение чужого или молчащего чипа памяти принимается ПО ФРОНТУ:
	// нужно отпускание и новое нажатие. По уровню нельзя - кнопкой на старте
	// теперь выбирают режим загрузки, и удержание ради safeNetwork молча
	// принимало бы чужую микросхему, записав в неё заголовок.
	bool keyReleasedHere = !keyWasDownAtBoot;
	while(ret) {
		SerialDbg.print("Wrong I2C EEPROM or setup, release and press KEY[D");
		SerialDbg.print(PIN_KEY1);
		SerialDbg.println("] to continue...");
		if(!keyReleasedHere) keyReleasedHere = digitalReadDirect(PIN_KEY1);
		else if(!digitalReadDirect(PIN_KEY1)) {
			Watchdog_AliveHere();
			b = I2C_COUNT_EEPROM_HEADER;
			ret = eepromI2C.write(I2C_COUNT_EEPROM, &b, 1);
			if(ret) {
				SerialDbg.print("Error ");
				SerialDbg.print(ret);
				SerialDbg.println(" write to EEPROM!");
			} else SerialDbg.println("Wait...");
			while(1) ;
		}
		for(uint8_t i = 0; i < 1000 / TIME_LED_ERR; i++) {
			digitalWriteDirect(PIN_BEEP, i & 1);
			digitalWriteDirect(PIN_LED_OK, i & 1);
			delay(TIME_LED_ERR);
			// Отпускание ловим здесь, а не раз в оборот: иначе короткое
			// "отпустил-нажал" попадало бы между опросами и терялось.
			if(!keyReleasedHere) keyReleasedHere = digitalReadDirect(PIN_KEY1);
		}
	}
	i2cMemCheck = i2c_check_memory();
	journal.Init();
	// Сообщение только здесь: до Init журнал писать некуда.
	// Строки КОРОТКИЕ и раздельные: jprintf собирает одну строку в pbuf
	// размером PRINTF_BUF (256 байт), а кириллица в utf-8 занимает два байта
	// на букву. Длинный многострочный формат обрезается молча - проверено на
	// стенде, сообщение оборвалось на полуслове.
	if(i2cMemCheck == I2cMemoryCheck::TooBig) {
		journal.jprintf("I2C memory: отвечает второй банк (0x%X),\n", I2C_ADR_EEPROM + 1);
		journal.jprintf(" на плате FM24V10 на 128 КБ, а выбран I2C_EEPROM_64KB.\n");
		journal.jprintf(" Используется половина чипа, журнал %d вместо 122880.\n", JOURNAL_LEN);
		journal.jprintf(" Запись ждёт цикл, которого у FRAM нет.\n");
	}
#ifdef POWER_CONTROL
	delay(200);  // Не понятно но без нее иногда на старте срабатывает вачдог.  возможно проблема с буфером
#endif
#ifdef DEMO
	journal.jprintf("DEMO - DEMO - DEMO - DEMO - DEMO - DEMO - DEMO\n");
#endif
#ifdef TEST_BOARD
	journal.jprintf("\n---> TEST BOARD!!!\n\n");
#endif
	journal.jprintf("Firmware version: %s\n",VERSION);
	showID();                                                                  // информация о чипе
	getIDchip((char*)Socket[0].inBuf);
	journal.jprintf("Chip ID SAM3X8E: %s\n", Socket[0].inBuf);// информация об серийном номере чипа
	// Причина прошлой перезагрузки и счёт аварийных подряд - одно решение для всех причин (С-18)
	static_assert(RSTC_SOFTWARE_RESET == (RST_SOFTWARE << RSTC_SR_RSTTYP_Pos) && RSTC_USER_RESET == (RST_USER << RSTC_SR_RSTTYP_Pos), "RST_* - это RSTC_SR.RSTTYP");
	BootRegs boot_regs = { GPBR->SYS_GPBR[GPBR_RTOS], GPBR->SYS_GPBR[GPBR_REASON], GPBR->SYS_GPBR[GPBR_BOOT] };
	const BootInfo boot = Boot_Decide(&boot_regs, rstc_get_reset_cause(RSTC) >> RSTC_SR_RSTTYP_Pos);
	GPBR->SYS_GPBR[GPBR_RTOS]   = boot_regs.rtos;
	GPBR->SYS_GPBR[GPBR_REASON] = boot_regs.reason;
	GPBR->SYS_GPBR[GPBR_BOOT]   = boot_regs.boot;
	lastErrorFreeRtosCode = boot.rtos;
	journal.jprintf("Last reason for reset SAM3x: %s\n", ResetCause());
	journal.jprintf("Last FreeRTOS task + error: 0x%04x", lastErrorFreeRtosCode);
	if(GPBR->SYS_GPBR[GPBR_DBG]) journal.jprintf(" (%d)", (int)(GPBR->SYS_GPBR[GPBR_DBG]));
	if(GPBR->SYS_GPBR[GPBR_WEBDBG]) journal.jprintf(" Web(%d)", (int)(GPBR->SYS_GPBR[GPBR_WEBDBG]));
	journal.jprintf("\n");
	if(const char *tag = Boot_ResetTag(boot)) {
		char stackTask[13]{}; // До 12 байт имени из трёх резервных регистров.
		const char *task = "";
		if(boot.cause == BOOT_KERNEL && boot.fault == 3) {
			for(uint8_t i = 0; i < 3; ++i) {
				const uint32_t word = GPBR->SYS_GPBR[GPBR_TASK + i];
				memcpy(stackTask + 4 * i, &word, sizeof(word));
			}
			for(char &ch : stackTask) {
				if(ch < '!' || ch > '~') { ch = 0; break; }
			}
			task = stackTask;
		} else if(boot.cause == BOOT_STUCK && boot.task >= 0 && boot.task < WDT_TASK_COUNT) {
			task = Watchdog_TaskName(boot.task);
		}
		// Историческая запись о предыдущем запуске, поле активной аварии не занимаем.
		char source[48], meaning[112];
		m_snprintf(source, sizeof(source), "%s%s%s", tag, *task ? " " : "", task);
		m_snprintf(meaning, sizeof(meaning), "%s, %u подряд (предел %u)",
		           ErrorCatalog::DescriptionOr(ErrorCatalog::Code::kABNORMAL_RESET, "аварийный сброс"),
		           (unsigned)boot.resets,
		           (unsigned)BOOT_MAX_RESETS);
		HP.log_Event(ErrorCatalog::Code::kABNORMAL_RESET, source, {}, meaning);
	}

#ifdef PIN_LED1                            // Включение (точнее индикация) питания платы если необходимо
	pinMode(PIN_LED1,OUTPUT);
	digitalWriteDirect(PIN_LED1, HIGH);
#endif
#ifdef POWER_CONTROL
	journal.jprintf("Power +5V, +3.3V on board: ON\n");
#endif

	SupplyMonitorON(SUPC_SMMR_SMTH_3_0V);           // включение монитора питания

#ifdef DRV_EEV_L9333                     // Контроль за работой драйвера ЭРВ
	pinMode(PIN_STEP_DIAG,INPUT_PULLUP);
	journal.jprintf("Control EEV driver L9333: ON \n");
#endif


	// 3. Инициализация и проверка шины i2c
	journal.jprintf("1. Setting and checking I2C devices . . .\n");

	uint8_t eepStatus=0;
	// При I2cMemoryCheck::TooSmall ошибка журнала объяснена: чип меньше объявленного.
	// Переподнимать шину бессмысленно - это 1.5 с пауз и три ложных сообщения.
	if(journal.get_err() != JournalStatus::Ok && i2cMemCheck != I2cMemoryCheck::TooSmall) { // I2C память и журнал в ней уже пытались инициализировать
		Wire.begin();
		for(uint8_t i=0; i<I2C_NUM_INIT; i++ )
		{
			if ((eepStatus=eepromI2C.begin(I2C_SPEED))>0)    // переходим на I2C_SPEED и пытаемся инициализировать
			{
				journal.jprintf_time("I2C mem attempt failed, status = %d\n", eepStatus);
#ifdef POWER_CONTROL
				digitalWriteDirect(PIN_POWER_ON, HIGH);
				digitalWriteDirect(PIN_LED1, LOW);
				_delay(2000);
				digitalWriteDirect(PIN_POWER_ON, LOW);
				digitalWriteDirect(PIN_LED1, HIGH);
				_delay(500);
				Wire.begin();
#else
				Wire.begin();
				_delay(500);
#endif
				Watchdog_AliveHere();                       // Сбросить вачдог
			}  else break;   // Все хорошо
		} // for
		if(eepStatus == 0) journal.Init();              // Восстановить границы журнала после успешного повторного открытия I2C.
	}
	if(eepStatus)  // если I2C память не инициализирована, делаем попытку запустится на малой частоте один раз!
	{
		if((eepStatus=eepromI2C.begin(twiClock100kHz))>0) {
			char detail[80];
			m_snprintf(detail, sizeof(detail), "Память недоступна на %d кГц", twiClock100kHz / 1000);
			HP.log_Event(ErrorCatalog::Code::kI2C_MEMORY, "EEPROM", {ErrorDetailKind::Local, eepStatus, 0}, detail);
			eepromI2C.begin(I2C_SPEED);
			goto x_I2C_init_std_message;
		} else {
			char detail[80];
			m_snprintf(detail, sizeof(detail), "Память работает на резервной частоте %d кГц", twiClock100kHz / 1000);
			HP.log_Event("I2C", "EEPROM", detail);
		}
	} else {
x_I2C_init_std_message:
		journal.jprintf("I2C init on %d kHz - OK\n",I2C_SPEED/1000);
	}

	// Сканирование шины i2c
	{
		byte error, address;
		const byte start_address = 8;       // lower addresses are reserved to prevent conflicts with other protocols
		const byte end_address = 119;       // higher addresses unlock other modes, like 10-bit addressing

		for(address = start_address; address < end_address; address++ )
		{
#ifdef ONEWIRE_DS2482         // если есть мост
			if(address == I2C_ADR_DS2482) {
				error = static_cast<byte>(OneWireBus.Init());
			} else
#endif
			{
				Wire.beginTransmission(address); error = Wire.endTransmission();
			}
			if(error==0)
			{
				journal.jprintf("I2C device found at address %s",byteToHex(address));
				switch (address)
				{
#ifdef ONEWIRE_DS2482
				case I2C_ADR_DS2482_4:
				case I2C_ADR_DS2482_3:
				case I2C_ADR_DS2482_2:
				case I2C_ADR_DS2482:  		journal.jprintf(" - OneWire DS2482-100 bus: %d\n", address - I2C_ADR_DS2482 + 1); break;
#endif
#if I2C_FRAM_MEMORY == 1
				case I2C_ADR_EEPROM:	journal.jprintf(" - FRAM FM24V%02d\n", I2C_MEMORY_TOTAL*10/1024); break;
#if I2C_MEMORY_TOTAL != I2C_SIZE_EEPROM
				case I2C_ADR_EEPROM+1:	journal.jprintf(" - FRAM second 64k page\n"); break;
#endif
#else
				case I2C_ADR_EEPROM:	journal.jprintf(" - EEPROM AT24C%d\n", I2C_SIZE_EEPROM);break; // 0x50 возможны варианты
#if I2C_MEMORY_TOTAL != I2C_SIZE_EEPROM
				case I2C_ADR_EEPROM+1:	journal.jprintf(" - EEPROM second 64k page\n"); break;
#endif
#endif
				case I2C_ADR_RTC   :		journal.jprintf(" - RTC DS3231\n"); break; // 0x68
				default            :		journal.jprintf(" - Unknow\n"); break; // не определенный тип
				}
				_delay(100);
			}
		} // for
	} //  (eepStatus==0)

#ifndef ONEWIRE_DS2482         // если нет моста
	if(OneWireBus.Init() != OneWireStatus::Ok) journal.jprintf("Error init 1-Wire: %d\n", (int)OneWireBus.GetLastErr());
	else journal.jprintf("1-Wire init Ok\n");
#endif



	// 4. Инициализировать основной класс
	journal.jprintf("2. Init %s main class . . .\n",(char*)nameHeatPump);
	HP.initHeatPump();                           // Основной класс
	// Ошибку поднимаем ТОЛЬКО здесь: raise_Error пишет в HP, а initHeatPump выше
	// очищает активную ошибку HP - поднятая раньше пропала бы. Ошибка нужна, чтобы
	// расхождение было видно в морде и в get_error, а не только в журнале.
	// Второй случай (чип больше объявленного) ошибкой не считается: всё
	// работает, просто половина микросхемы простаивает.
	if(i2cMemCheck == I2cMemoryCheck::TooSmall) HP.raise_Error(ErrorCatalog::Code::kI2C_MEMORY, "EEPROM", {}, "Второй банк памяти не отвечает, выбран объём 128 КБ");

	// 5. Режим загрузки, выбранный кнопкой KEY1 (замер сделан в начале setup)
	//    короткое нажатие  - встроенная морда из кода
	//    удержание от KEY_HOLD_SAFENET - ещё и safeNetwork: сеть по умолчанию
	//    192.168.0.177, шлюз 192.168.0.1, пароль на вход в морду не спрашивается
	// Кнопка читается не здесь: время от сброса до этой точки непостоянно
	// (журнал сканирует память, I2C повторяется по 2 с), и длительность удержания
	// тут уже не измерить. Замер сделан в начале setup, в HP переносится только
	// сейчас: initHeatPump выше сам обнуляет safeNetwork.
	journal.jprintf("3. Boot mode key . . .\n");
	HP.safeNetwork  = keyBootMode == KEY_BOOT_SAFENET;
	HP.forceMinWeb  = keyBootMode != KEY_BOOT_NONE;    // морда из кода в обоих режимах
	// Состояние кнопки печатается отдельным словом: по одному "held 0 ms"
	// не видно, не нажимали её или нажали короче KEY_PRESS_MIN, а разбираться
	// в этом придётся по чужому журналу и без платы под рукой.
	journal.jprintf(" Key %s, held %u ms: safeNetwork %s, internal web %s\n",
			keyWasDownAtBoot ? "pressed" : "not pressed", (unsigned int)keyBootHeld,
			HP.safeNetwork ? "ON" : "OFF", HP.forceMinWeb ? "ON" : "OFF");
	// Кнопку держат - вкл/выкл запрещаем до первого отпускания
	// (опрос кнопки из задачи датчиков).
	Panel_InitKey(!keyWasDownAtBoot);

	// 6. Чтение ЕЕПРОМ, надо раньше чем инициализация носителей веб морды, что бы знать откуда грузить
	journal.jprintf("4. Load data from I2C memory . . .\n");
	i2cBootLog = true;
	const auto counters = HP.load_motoHour();
	if(counters == MotoHourLoad::Empty) {
		journal.jprintf("   Runtime counters  No data\n");
		const int8_t saved = HP.save_motoHour();
		journal.jprintf(saved == OK ? "   Result            Default settings in use.\n" :
		                              "   Result            Partial load.\n");
	} else {
		if(counters == MotoHourLoad::ReadFailed) journal.jprintf("   Runtime counters  ERROR, I2C read failed\n");
		const int32_t result = HP.load_all((uint8_t *)Socket[0].outBuf, sizeof(Socket[0].outBuf));
		if(result < 0 || counters != MotoHourLoad::Loaded) journal.jprintf("   Result            Partial load.\n");
		else if(HP.Option.ver < VER_SAVE)
			journal.jprintf("   Result            All sections loaded. The next save will upgrade the format to %u.\n", unsigned(VER_SAVE));
		else journal.jprintf("   Result            All sections loaded.\n");
	}
	i2cBootLog = false;
	// обновить хеш для пользователей
	HP.set_hashUser();
	HP.set_hashAdmin();

	// 7. Инициализация СД карты и запоминание результата 3 попытки
#ifndef NO_SD_CARD
	journal.jprintf("5. Init SD card . . .\n");
	HP.set_fSD(initSD());
	Watchdog_AliveHere();                          // Сбросить вачдог  иногда карта долго инициализируется
#else
	journal.jprintf("5. No SD card in config.\n");
#endif

	// 8. Инициализация spi флеш диска
#ifdef SPI_FLASH
	journal.jprintf("6. Init SPI flash disk . . .\n");
	HP.set_fSPIFlash(initSpiDisk(true));  // проверка диска с выводом инфо
#else
	journal.jprintf("6. No SPI flash in config.\n");
#endif
	digitalWriteDirect(PIN_LED_OK, LOW);        // Включить светодиод

	//  HP.set_optionHP((char*)option_WebOnSPIFlash,0);  // Установить принудительно загрузку морды с карточки (надо раскомментировать если грузится из флеш не надо)
	journal.jprintf("Web interface source: ");
	switch (HP.get_SourceWeb())
	{
	case pMIN_WEB:   journal.jprintf("internal\n"); break;
	case pSD_WEB:    journal.jprintf("SD card\n"); break;
	case pFLASH_WEB: journal.jprintf("SPI Flash\n"); break;
	default:         journal.jprintf("unknown\n"); break;
	}

	journal.jprintf("7. Start read ADC sensors\n");
	start_ADC(); // после инициализации HP

	return boot;
}

// Поднимает сеть, настраивает часы и разрешает DNS-имена уведомлений и MQTT.
// Читает загруженные настройки HP, аргументов и результата нет.
static void setupNetwork()
{
	// 10. Сетевые настройки
	journal.jprintf("8. Setting Network . . .\n");
	if(initW5200(true)) {   // Инициализация сети с выводом инфы в консоль
		W5100.getMACAddress((uint8_t *)Socket[0].outBuf);   // SEM-OK: setup, планировщик ещё не запущен
		journal.jprintf(" MAC: %s\n", MAC2String((uint8_t *)Socket[0].outBuf));
	}
	digitalWriteDirect(PIN_BEEP,LOW);          // Выключить пищалку

	// 11. Разбираемся со всеми часами и синхронизацией
	journal.jprintf("9. Setting time and clock . . .\n");
	set_time();

	// 12. Инициалазация уведомлений
	journal.jprintf("10. Message update IP from DNS . . .\n");
	HP.message.dnsUpdate();

	// 13. Инициалазация MQTT
	journal.jprintf("11. Client MQTT update IP from DNS . . .\n");
	HP.clMQTT.dnsUpdate();

}

// Инициализирует статистику и дисплей, применяет профиль расписания перед запуском.
// Использует настройки HP и доступность SD, аргументов и результата нет.
static void setupServices()
{
	// 14. Инициалазация Statistics
	journal.jprintf("12. Statistics ");
	if(HP.get_fSD()) {
		journal.jprintf("writing on SD card\n");
		Stats.Init();             // Инициализовать статистику
	} else journal.jprintf("not available\n");

	int8_t _profile = HP.Schdlr.calc_active_profile();
	if(Scheduler_NeedProfileSwitch(_profile, HP.Prof.get_idProfile())) {
		if(HP.switch_profile(_profile) < 0) journal.jprintf("Error load profile #%d\n", _profile);
	}

	if(HP.get_SaveON()==0)  HP.set_HP_OFF();    // Сбросить флаг включение ТН если стоит соответсвующий флаг в опциях
	journal.jprintf("13. Delayed start %s: ",(char*)nameHeatPump); if(HP.get_HP_ON()) journal.jprintf("YES\n"); else journal.jprintf("NO\n");

#ifdef NEXTION
	journal.jprintf("14. Nextion display: ");
	if(GETBIT(HP.Option.flags, fNextion)) {
		myNextion.init();
	} else {
		journal.jprintf(" Disabled\n");
	}
#else
	journal.jprintf("14. Nextion display is absent in config\n");
#endif

#ifdef TEST_BOARD
	// Scan oneWire - TEST.
#endif

}

// Создаёт задачи, связывает веб-задачи с watchdog и создаёт мьютексы.
// Использует подготовленные устройства и настройки HP, аргументов и результата нет.
static void setupTasks()
{
	// ---- Создание задач FreeRTOS ----
	journal.jprintf("15. Create tasks FreeRTOS . . .\n");
	Diag.mRTOS=236;  //расчет памяти для задач 236 - размер данных шедулера, каждая задача требует 64 байта+ стек (он в словах!!)
	Diag.mRTOS=Diag.mRTOS+64+4*configMINIMAL_STACK_SIZE;  // задача бездействия

	// ПРИОРИТЕТ 4 Высший приоритет датчики читаются всегда и шаговик ЭРВ всегда шагает если нужно
	if (xTaskCreate(vReadSensor,"ReadSensor",STACK_vReadSensor,NULL,4,&Tasks.xHandleReadSensor)==errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY)    HP.raise_Error(ErrorCatalog::Code::kRTOS, nameFREERTOS);
	Diag.mRTOS=Diag.mRTOS+64+4*STACK_vReadSensor;// 200

#ifdef EEV_DEF
	if (xTaskCreate(vUpdateStepperEEV,"StepperEEV",STACK_vUpdateStepperEEV,NULL,4,&HP.dEEV.stepperEEV.xHandleStepperEEV)==errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY)  HP.raise_Error(ErrorCatalog::Code::kRTOS, nameFREERTOS);
	Diag.mRTOS=Diag.mRTOS+64+4*STACK_vUpdateStepperEEV; // 50, 100, 150
#endif

	// ПРИОРИТЕТ 3 Очень высокий приоритет Выполнение команд управления (разбор очереди комманд) - должен быть выше чем задачи обновления ТН и ЭРВ
	if(xTaskCreate(vUpdateCommand,"CommandHP", STACK_vUpdateCommand,NULL,3,&Tasks.xHandleUpdateCommand)==errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY)     HP.raise_Error(ErrorCatalog::Code::kRTOS, nameFREERTOS);
	Diag.mRTOS=Diag.mRTOS+64+4*STACK_vUpdateCommand;// 200


	// ПРИОРИТЕТ 2 высокий - это управление ТН управление ЭРВ, сервис
	if(xTaskCreate(vServiceHP, "ServiceHP", STACK_vServiceHP, NULL, 2, &Tasks.xHandleSericeHP)==errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY) HP.raise_Error(ErrorCatalog::Code::kRTOS, nameFREERTOS);
	Diag.mRTOS=Diag.mRTOS+64+4*STACK_vServiceHP;// 200

	Tasks.xCommandSemaphore = xSemaphoreCreateMutex();  // мьютекс: захват и отдача всегда в одной задаче                       // Создание семафора
	if (Tasks.xCommandSemaphore==NULL) HP.raise_Error(ErrorCatalog::Code::kRTOS, nameFREERTOS);

	if (xTaskCreate(vUpdate,"UpdateHP",STACK_vUpdate,NULL,2,&Tasks.xHandleUpdate)==errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY)    HP.raise_Error(ErrorCatalog::Code::kRTOS, nameFREERTOS);
	Diag.mRTOS=Diag.mRTOS+64+4*STACK_vUpdate;// см. STACK_vUpdate в Config.h
	Tasks.Task_vUpdate_run = false;

#ifdef EEV_DEF
	if (xTaskCreate(vUpdateEEV,"UpdateEEV",STACK_vUpdateEEV,NULL,2,&Tasks.xHandleUpdateEEV)==errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY)     HP.raise_Error(ErrorCatalog::Code::kRTOS, nameFREERTOS);
	Diag.mRTOS=Diag.mRTOS+64+4*STACK_vUpdateEEV;
#endif

	// ПРИОРИТЕТ 1 средний - обслуживание вебморды в несколько потоков и дисплея Nextion
	// ВНИМАНИЕ первый поток должен иметь больший стек для обработки фоновых сетевых задач
	// Регистрируем только задачи выбранного профиля. У остальных слоты наблюдателя остаются с нулевым пределом. Тики планировщика при старте считаются от нуля.
	// 1 - поток
	if ( xTaskCreate(vWeb0,"Web0", STACK_vWeb0,NULL,1,&Tasks.xHandleUpdateWeb0)==errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY) HP.raise_Error(ErrorCatalog::Code::kRTOS, nameFREERTOS);
	Diag.mRTOS=Diag.mRTOS+64+4*(STACK_vWeb0);
	Watchdog_Register(WDT_Web0, 120000, &Tasks.xHandleUpdateWeb0);  // почта, DHCP, MQTT
#if W5200_THREAD >= 2 // - потока
	if ( xTaskCreate(vWebWorker,"Web1", STACK_vWebX,reinterpret_cast<void *>(uintptr_t(1)),1,&Tasks.xHandleUpdateWeb1)==errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY) HP.raise_Error(ErrorCatalog::Code::kRTOS, nameFREERTOS);
	Diag.mRTOS=Diag.mRTOS+64+4*STACK_vWebX;
	Watchdog_Register(WDT_Web1, 60000, &Tasks.xHandleUpdateWeb1);  // отдача файлов с SD
#endif
#if W5200_THREAD >= 3 // - потока
	if ( xTaskCreate(vWebWorker,"Web2", STACK_vWebX,reinterpret_cast<void *>(uintptr_t(2)),1,&Tasks.xHandleUpdateWeb2)==errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY) HP.raise_Error(ErrorCatalog::Code::kRTOS, nameFREERTOS);
	Diag.mRTOS=Diag.mRTOS+64+4*STACK_vWebX;
	Watchdog_Register(WDT_Web2, 60000, &Tasks.xHandleUpdateWeb2);
#endif
#if W5200_THREAD >= 4 // - потока
	if ( xTaskCreate(vWebWorker,"Web3", STACK_vWebX,reinterpret_cast<void *>(uintptr_t(3)),1,&Tasks.xHandleUpdateWeb3)==errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY) HP.raise_Error(ErrorCatalog::Code::kRTOS, nameFREERTOS);
	Diag.mRTOS=Diag.mRTOS+64+4*STACK_vWebX;
	Watchdog_Register(WDT_Web3, 60000, &Tasks.xHandleUpdateWeb3);
#endif

	xWebThreadSemaphore = xSemaphoreCreateMutex();   // мьютекс: сеть + шина SPI               // Создание мютекса
	if (xWebThreadSemaphore==NULL) HP.raise_Error(ErrorCatalog::Code::kRTOS, nameFREERTOS);
	xI2CSemaphore = xSemaphoreCreateMutex();         // мьютекс: FRAM, часы, мастер OneWire                     // Создание мютекса
	if (xI2CSemaphore==NULL) HP.raise_Error(ErrorCatalog::Code::kRTOS, nameFREERTOS);
	journal.CreateLocks();                           // замки журнала: L1 строки/кольцо, L2 писатель EEPROM
	// Дополнительные семафоры (почему то именно здесь) Создается когда есть Modbus
	if(Modbus.get_present())
	{
		xModbusSemaphore = xSemaphoreCreateMutex();   // мьютекс: нужна передача приоритета                       // Создание мютекса
		if (xModbusSemaphore==NULL) HP.raise_Error(ErrorCatalog::Code::kRTOS, nameFREERTOS);
	}

	journal.jprintf(" Create tasks - OK, size %d bytes\n",(int)(Diag.mRTOS));

}

// Точка входа Arduino. Готовит плату, хранилище, сеть и задачи в порядке загрузки.
// Аргументов нет, передаёт управление FreeRTOS; при возврате планировщика вызывает обработчик сбоя.
void setup()
{
	setupHardware();
	const BootInfo boot = setupStorage();
	setupNetwork();
	setupServices();
	setupTasks();

	if(HP.get_HP_ON()>0) {                           // если надо запустить ТН - отложенный старт
		if(Boot_NoAutoStart(boot)) {
			// Состояние активной аварии занимает первая причина, а при старте его часто уже заняла ошибка инициализации
			// (на стенде -39 «инвертор не найден»): причину отмены не было бы видно в морде. Она важнее - вытесняем.
			// Планировщик ещё не запущен, прямая запись безопасна; прежняя ошибка осталась в журнале.
			HP.drop_error_at_boot();
			HP.raise_Error(ErrorCatalog::Code::kRESET_LOOP, nameFREERTOS);
		} else HP.sendCommand(pRESTART);
	}

	journal.jprintf("17. Information:\n");
	freeRamShow();
	// freeRam() считает уже без стеков задач: sbrk(0) стоит за ними, поэтому прежний вычет
	// Diag.mRTOS отнимал их второй раз и в журнале было вдвое меньше реального запаса
	// (4964 вместо 15536 при size 10604). С этой строкой сверяются при выборе стеков.
	Diag.startRAM=freeRam();
	journal.jprintf("FREE MEMORY %d bytes\n",(int)(Diag.startRAM));
	journal.jprintf("Temperature DS2331: %.2d\n",getTemp_RtcI2C());
	if(Is_otg_vbus_high()) journal.jprintf("USB connected\n");
	journal.jprintf("Start FreeRTOS scheduler :-))\n");
	journal.jprintf("READY ----------------------\n");
	eepromI2C.use_RTOS_delay = 1;       //vad711
	//
	Watchdog_Start();
	vTaskStartScheduler();              // СТАРТ !!
	noInterrupts();
	GPBR->SYS_GPBR[GPBR_RTOS] = GPBR_RTOS_READ | RTOS_SCHEDULER_RETURN;
	vApplicationFaultHook(RTOS_SCHEDULER_RETURN);
}
