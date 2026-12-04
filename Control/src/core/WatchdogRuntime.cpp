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
#include "HeatPump.h"
#include "Rtos.h"
#include "Watchdog.h"

// ---------------------------------------------------------------------------
// Сторожевой таймер по отметкам задач. Описание - в Watchdog.h.
// ---------------------------------------------------------------------------
// Счётчики отметок, пределы молчания и замеры по слотам наблюдателя.
static WatchdogTask  wdtTasks[WDT_TASK_COUNT];
// Адреса хендлов задач по слотам, нужны для поиска задачи и проверки приостановки.
static TaskHandle_t *wdtHandles[WDT_TASK_COUNT];
static uint8_t       wdtReady = 0;      // наблюдатель включается после старта шедулера
#ifdef TEST_WATCHDOG
volatile int8_t      wdtHangTask = -1;  // номер задачи, которую просят "зависнуть"
#endif
// Имена слотов для диагностики и журнала.
static const char *const wdtNames[WDT_TASK_COUNT] = {
	"ReadSensor", "ServiceHP", "UpdateHP", "UpdateEEV", "CommandHP",
	"StepperEEV", "Web0", "Web1", "Web2", "Web3"
};

// Настраивает аппаратный watchdog при загрузке Arduino Due.
// Аргументов и результата нет, WDT_TIME задаёт период в секундах или отключает таймер.
void watchdogSetup(void)
{
#if WDT_TIME == 0
	watchdogDisable();
#else
	watchdogEnable(WDT_TIME * 1000);
#endif
}

// Принимает номер слота текущей задачи и увеличивает счётчик её отметок.
// Значение не возвращает, в режиме проверки может пропустить отметку выбранной задачи.
void Watchdog_Beat(uint8_t id)
{
#ifdef TEST_WATCHDOG
	// Проверка срабатывания наблюдателя: задача перестаёт отмечаться, оставаясь
	// при этом работоспособной. Наблюдатель обязан это заметить и не сбрасывать вачдог.
	if(wdtHangTask == (int8_t) id) return;
#endif
	wdtTasks[id].beat++;
}

// Разбивает ms на паузы до 5000 мс, отмечая задачу перед каждой паузой, включая нулевую.
// При useCurrentTask ищет вызывающую задачу и допускает паузу без планировщика.
// Иначе отмечает переданный слот id и использует задержку FreeRTOS. Результата нет.
static void sleepWithWatchdog(uint32_t ms, uint8_t id, bool useCurrentTask)
{
	constexpr uint32_t maxChunkMs = 5000;
	do {
		const uint32_t chunk = ms > maxChunkMs ? maxChunkMs : ms;
		if(useCurrentTask) {
			Watchdog_AliveHere();
			_delay(chunk);
		} else {
			Watchdog_Beat(id);
			vTaskDelay(chunk / portTICK_PERIOD_MS);
		}
		ms -= chunk;
	} while(ms);
}

// Отмечает слот id перед каждым интервалом сна общей длительностью ms.
// Вызывается из задачи FreeRTOS, значения не возвращает.
void Watchdog_Sleep(uint8_t id, uint32_t ms)
{
	sleepWithWatchdog(ms, id, false);
}

// Заменяет прямой WDT_Restart внутри длинных операций (DHCP, SD, 1-Wire, почта).
// До старта шедулера сбрасывает вачдог напрямую - наблюдателя ещё нет.
// После старта только отмечает вызывающую задачу: решение сбрасывать вачдог
// остаётся за наблюдателем, иначе длинная операция обходила бы проверку.
void Watchdog_AliveHere(void)
{
	if(!wdtReady) { WDT_Restart(WDT); return; }
	TaskHandle_t cur = xTaskGetCurrentTaskHandle();
	for(uint8_t i = 0; i < WDT_TASK_COUNT; i++) {
		if(wdtHandles[i] && *wdtHandles[i] == cur) { Watchdog_Beat(i); return; }   // через Watchdog_Beat: test.wdt глушит и эту отметку
	}
	WDT_Restart(WDT);   // вызов не из зарегистрированной задачи - как раньше
}

// Ждёт ms миллисекунд, отмечая вызывающую задачу перед каждой частью паузы.
// Для штатных длинных пауз, например при пуске или смене маршрута. Результата нет.
// В коротких циклах повторных попыток нужна обычная задержка, чтобы watchdog ловил зависание.
void Watchdog_SleepHere(uint32_t ms)
{
	sleepWithWatchdog(ms, 0, true);
}

// Наблюдатель: сбрасывает вачдог только если отметились все незаприостановленные
// задачи. Вынесен в отдельную функцию, чтобы тело vServiceHP не росло.
void Watchdog_Supervise(uint32_t now_ms)
{
	uint32_t susp = 0;
	for(uint8_t i = 0; i < WDT_TASK_COUNT; i++)
		if(wdtHandles[i] && *wdtHandles[i] && eTaskGetState(*wdtHandles[i]) == eSuspended)
			susp |= 1UL << i;

	int8_t stuck;
	uint32_t records = 0;
	WatchdogVerdict verdict = Watchdog_Check(wdtTasks, WDT_TASK_COUNT, now_ms, susp, &stuck, &records);

	// Замер запаса. В журнал идёт только новый рекорд молчания и только начиная
	// с половины предела: строк получается единицы за всё время работы, но
	// сближение с пределом видно заранее, а не по факту перезагрузки. Полная
	// таблица по всем задачам - в веб-диагностике, get_sysWDT.
	for(uint8_t i = 0; records && i < WDT_TASK_COUNT; i++) {
		if(!(records & (1UL << i))) continue;
		if(!wdtTasks[i].limit_ms || wdtTasks[i].max_silence_ms * 2 < wdtTasks[i].limit_ms) continue;   // предел 0 - задача не наблюдается
		journal.jprintf_time("WDT: %s silent %.1d of %.1d s\n", wdtNames[i],
		                     (int)(wdtTasks[i].max_silence_ms / 100),
		                     (int)(wdtTasks[i].limit_ms / 100));
	}

	if(verdict == WDT_ALL_ALIVE) {
		WDT_Restart(WDT);
		return;
	}
	// Не сбрасываем - через WDT_TIME секунд контроллер перезагрузится. Причину с индексом задачи
	// при старте прочитает Boot_Decide.
	GPBR->SYS_GPBR[GPBR_REASON] = RESET_STUCK_MARK | (uint32_t) stuck;
	journal.jprintf_time("WATCHDOG: task %s stuck, reboot\n",
	                     stuck >= 0 ? wdtNames[stuck] : "?");
	journal.FlushAll();             // до сброса строка должна дойти до EEPROM (Н-20)
}

/*
 * Замеренный запас по каждой задаче: строки вида
 * "имя|молчание of предела (процент);". Пишет не более
 * WDT_TASK_COUNT*WDT_STATWEB_ROW байт - столько же обязан проверить
 * вызывающий (ключ sys.wdt и действие wdt.reset в WebApiGet.cpp).
 *
 * Текст строк английский намеренно. Ключ sys.wdt смотрят не через веб-морду,
 * а открывая адрес напрямую, а ответ отдаётся с заголовком "Content-Type:
 * text/ajax" без charset (Constant.h). Объявить кодировку браузеру некому, и он
 * откатывается на однобайтовую локаль - русский UTF-8 превращается в кашу.
 * Это касается любого русского текста в любом ajax-ответе, не только этого;
 * здесь просто нет причин рисковать. Заодно совпадает со стилем самого журнала:
 * сообщения вачдога там английские.
 *
 * clear - обнулить замеры после вывода, чтобы следующий опыт начинался с чистого.
 */
void Watchdog_StatWeb(char *buf, uint8_t clear)
{
	for(uint8_t i = 0; i < WDT_TASK_COUNT; i++) {
		uint8_t susp = wdtHandles[i] && *wdtHandles[i] && eTaskGetState(*wdtHandles[i]) == eSuspended;
		buf += m_snprintf(buf, WDT_STATWEB_ROW, "%s|%.1d of %.1d s (%d%%)%s;", wdtNames[i],
		                  (int)(wdtTasks[i].max_silence_ms / 100),
		                  (int)(wdtTasks[i].limit_ms / 100),
		                  wdtTasks[i].limit_ms ? (int)(wdtTasks[i].max_silence_ms * 100 / wdtTasks[i].limit_ms) : 0,
		                  susp ? ", suspended now" : "");
		if(clear) wdtTasks[i].max_silence_ms = 0;
	}
}

// Худшая задача по доле выбранного предела - для сводки одной строкой.
// Возвращает её имя; percent_out - её доля предела в процентах.
// Доля считается в uint16: у задачи, только что перешагнувшей предел, она
// бывает больше 255, и в uint8 такое число завернулось бы в маленькое.
const char *Watchdog_Worst(uint16_t *percent_out)
{
	uint8_t worst = 0;
	uint16_t worst_pc = 0;
	for(uint8_t i = 0; i < WDT_TASK_COUNT; i++) {
		if(!wdtTasks[i].limit_ms) continue;
		uint16_t pc = wdtTasks[i].max_silence_ms / (wdtTasks[i].limit_ms / 100 ? wdtTasks[i].limit_ms / 100 : 1);
		if(pc > worst_pc) { worst_pc = pc; worst = i; }
	}
	if(percent_out) *percent_out = worst_pc;
	return wdtNames[worst];
}

// Принимает номер слота, предел молчания в мс и адрес хендла.
// До запуска планировщика настраивает слот с отсчётом от нуля, результата нет.
void Watchdog_Register(uint8_t id, uint32_t limitMs, TaskHandle_t *handle)
{
	Watchdog_Init(&wdtTasks[id], limitMs, 0);
	wdtHandles[id] = handle;
}

// Принимает проверенный номер слота и возвращает его имя для журнала запуска.
// Состояние наблюдателя не меняет.
const char *Watchdog_TaskName(uint8_t id)
{
	return wdtNames[id];
}

// Перед запуском планировщика подключает задачи ТН и переводит отметки в рабочий режим.
// Использует созданные хендлы контроллера, аргументов и результата нет.
void Watchdog_Start()
{
	// Пределы оставляют запас на ожидание датчиков, задержки пуска и обработку команд.
	// Watchdog_Register начинает отсчёт с нуля по шкале FreeRTOS.
	Watchdog_Register(WDT_ReadSensor, 30000, &Tasks.xHandleReadSensor);
	Watchdog_Register(WDT_ServiceHP, 10000, &Tasks.xHandleSericeHP);
	Watchdog_Register(WDT_UpdateHP, 120000, &Tasks.xHandleUpdate);
	Watchdog_Register(WDT_CommandHP, 120000, &Tasks.xHandleUpdateCommand);
#ifdef EEV_DEF
	Watchdog_Register(WDT_UpdateEEV, 60000, &Tasks.xHandleUpdateEEV);
	Watchdog_Register(WDT_StepperEEV, 60000, &HP.dEEV.stepperEEV.xHandleStepperEEV);
#else
	// Без ЭРВ нулевой предел исключает оба слота из проверки.
	Watchdog_Register(WDT_UpdateEEV, 0, &Tasks.xHandleUpdateEEV);
	Watchdog_Register(WDT_StepperEEV, 0, nullptr);
#endif
	wdtReady = 1;
}
