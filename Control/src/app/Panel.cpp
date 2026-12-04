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
#include "../hw/Board.h"

// Нажатие разрешается после отпускания кнопки, удержанной при загрузке.
static bool keyOnOffReady = false;
// Отметка последнего отпускания, от которой отсчитывается защита от дребезга.
static uint32_t keyReleasedAt = 0;

// Подтверждение текущего звукового сигнала, общее для задачи датчиков и idle-хука.
static bool Error_Beep_confirmed = false;

// Ставит начальную готовность кнопки по признаку отпущенной кнопки при загрузке.
// Результата нет, значение используется после запуска задачи датчиков.
void Panel_InitKey(bool releasedAtBoot)
{
	keyOnOffReady = releasedAtBoot;
}

#ifdef KEY_ON_OFF
// Опрашивает KEY1 из задачи датчиков. Принимает один фронт после выдержки.
// Аргументов и результата нет. Подтверждает сигнал ошибки или ставит команду в очередь.
void Panel_PollKey()
{
	// Работа ПО ФРОНТУ: нажатие принимается только после того, как кнопку
	// отпустили. Если её держали на старте (выбор режима загрузки), то
	// отпускание не считается командой - иначе долгое удержание ради
	// аварийного режима заканчивалось бы пуском или остановом ТН.
	// Выдержка считается по времени, а не по оборотам этого цикла: за секунду их
	// бывает и десять, и тысяча.
	// Этот опрос идёт только из задачи датчиков, то есть после старта шедулера.
	if(!digitalReadDirect(PIN_KEY1)) {                            // нажата
		if(keyOnOffReady && GetTickCount() - keyReleasedAt > KEY_RELEASE_IGNORE) {
			keyOnOffReady = false;                                // одно действие на нажатие
			journal.event(Journal::Stamp::Time, "PANEL", "KEY", "Нажата кнопка ON/OFF");
			if(HP.get_errcode() && !Error_Beep_confirmed) {
				Error_Beep_confirmed = true;
			} else if(HP.get_State() == pOFF_HP) {
				HP.sendCommand(pSTART);
			} else if((HP.get_State() == pWORK_HP) || (HP.get_State() == pWAIT_HP)) {
				HP.sendCommand(pSTOP);
			}
		}
	} else if(!keyOnOffReady) {                                   // отпущена
		keyOnOffReady = true;
		keyReleasedAt = GetTickCount();       // выдержку считаем от отпускания
	}
}
#endif

// Управляет индикацией и пищалкой по состоянию контроллера и разрешает сон ядра.
// Аргументов и результата нет. Вызывается FreeRTOS в задаче простоя.
extern "C" void vApplicationIdleHook(void)  // FreeRTOS expects C linkage
{
	static unsigned long countLED = 0;
	static unsigned long countBeep = 0;
	static unsigned long countLED1 = 0;

	// Сброс WDT отсюда УБРАН. Idle-хук выполняется, пока хоть одна задача спит,
	// поэтому сброс вачдога здесь означал, что зависание любой рабочей задачи
	// не обнаруживается: ТН оставался с работающим компрессором без надзора.
	// Теперь вачдог сбрасывает только Watchdog_Supervise из vServiceHP и только если
	// отметились все незаприостановленные задачи.
	register unsigned long ticks = GetTickCount();
	// Светодиод мигание в зависимости от ошибки и подача звукового сигнала при ошибке
	if(HP.get_errcode() != OK) {          // Ошибка
		if(ticks - countLED > TIME_LED_ERR) {
			digitalWriteDirect(PIN_LED_OK, !digitalReadDirect(PIN_LED_OK));
			countLED = ticks;
		}
		if(HP.get_Beep() && !Error_Beep_confirmed && ticks - countBeep > TIME_BEEP_ERR) {
			digitalWriteDirect(PIN_BEEP, !digitalReadDirect(PIN_BEEP)); // звуковой сигнал
			countBeep = ticks;
		}
	} else if(ticks - countLED > TIME_LED_OK) {   // Ошибок нет и время пришло
		Error_Beep_confirmed = false;
		digitalWriteDirect(PIN_BEEP, LOW);
		digitalWriteDirect(PIN_LED_OK, !digitalReadDirect(PIN_LED_OK));
		countLED = ticks;
	}
#ifdef PIN_LED1
	// Красный: ровно горит в обычной работе, мигает в специальном режиме,
	// выбранном кнопкой KEY1 при включении. Смысл - чтобы спецрежим был виден
	// от платы, не заходя в журнал и не поднимая морду: в аварию идут как раз
	// тогда, когда морда недоступна. Период равен периоду зелёного в норме,
	// обоснование - при TIME_LED1_MODE в Constant.h. Режим за время работы не
	// меняется, но ветку восстановления держим: в setup красный гасится при
	// перезапуске питания платы, и ровное свечение обязано вернуться.
	if(HP.safeNetwork || HP.forceMinWeb) {
		if(ticks - countLED1 > TIME_LED1_MODE) {
			digitalWriteDirect(PIN_LED1, !digitalReadDirect(PIN_LED1));
			countLED1 = ticks;
		}
	} else if(!digitalReadDirect(PIN_LED1)) digitalWriteDirect(PIN_LED1, HIGH);
#endif
	pmc_enable_sleepmode(0);
}

// Применяет действие act из CLIMATE_RELAY_ACT к реле r.
// Результата нет, сохраняет источник команды (основной или плановый).
void relayAct(devRelay &r, uint8_t act)
{
	switch(act) {
	case RELAY_ON:       r.set_ON(); break;
	case RELAY_OFF:      r.set_OFF(); break;
	case RELAY_ON_PLAN:  r.set_ON(true); break;
	case RELAY_OFF_PLAN: r.set_OFF(true); break;
	}
}
