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

#include "HeatPump.h"

void HeatPump::requestCompressorCirculation(bool on)
{
    const uint32_t irq = irqSave();
    circulation.hpRequest = on;
    if(!on) {
        circulation.plan.enabled = circulation.plan.open = false;
        if(heatStopped) circulation.dhwPending = false;
    }
    irqRestore(irq);
}
void HeatPump::circulationCompressorStopped()
{
    const uint32_t irq = irqSave();
    circulation.compressorOff = GetTickCount();
    circulation.compressorStopped = true;
    circulation.compressorDuration = uint32_t(Option.delayOffPump) * 1000;
    circulation.compressorOn = false;
    irqRestore(irq);
}

// Принимает номер реле и его фактическую команду под IRQ, обновляет состояние циркуляции.
// Возвращаемого значения нет; расход сбрасывается при смене команды насоса, факт RHEAT сохраняется без IO.
// Перевод клапана сохраняет FLOWCON, но начинает подготовку нового температурного пути.
void HeatPump::circulationRelayChanged(uint8_t relay, bool on)
{
    const uint32_t now = GetTickCount();
    if(relay == RHEAT) {
        circulation.heater(on, now, uint32_t(Option.delayOffPump) * 1000);
        heatingRelayChanged(on); // Только короткая запись факта, журнал вне IRQ.
        return;
    }
    if(relay == PUMP_IN && circulation.inOn != on) {
        circulation.inOn = on;
        circulation.inSince = now;
    }
    CircuitRoute route;
#ifdef R3WAY
    route = dRelay[R3WAY].get_Relay() ? CR_DHW : CR_HEATING;
#else
    route = onBoiler ? CR_DHW : CR_HEATING;
#endif
    const bool pumpOn = dRelay[PUMP_OUT].get_Relay();
#ifdef FLOWCON
    if(circulation.outOn != pumpOn) sFrequency[FLOWCON].reset();
#endif
    circulation.path(pumpOn, route, now);
}

// Без аргументов оценивает действующие источники циркуляции по состоянию ТН.
// Возвращает необходимость удержания выходного насоса, реле не переключает.
bool HeatPump::circulationMustHold()
{
    return circulation.hold(GetTickCount(),
                                       is_compressor_on(), (get_modWork() & pDEFROST) != 0);
}
bool HeatPump::circulationRouteAllowed()
{
    return !circulation.heaterOn && !circulation.heaterTail(GetTickCount());
}

// Ждать только остаток выбега. STOP отзывает ON немедленно независимо от
// этого ожидания; новый STOP/авария также отменяют ожидающий перевод на ГВС.
bool HeatPump::waitCirculationTail(bool routeOnly)
{
    const uint32_t stop = heatStopGeneration;
    if(routeOnly && (activeError.code || (heatStopped && get_State() == pWORK_HP))) return false;
    for(;;) {
        const uint32_t irq = irqSave();
        const uint32_t left = circulation.tail(GetTickCount(), !routeOnly);
        irqRestore(irq);
        if(!left) return !routeOnly || stop == heatStopGeneration;
        Watchdog_SleepHere(left > 100 ? 100 : left);
        if(routeOnly && (stop != heatStopGeneration || activeError.code)) return false;
    }
}
uint32_t HeatPump::compressorPreparationRemaining(uint32_t delay)
{
    const uint32_t irq = irqSave();
    const uint32_t now = GetTickCount();
    uint32_t out = CirculationRemaining(circulation.outOn, circulation.outSince, now, delay);
    uint32_t in = CirculationRemaining(circulation.inOn, circulation.inSince, now, delay);
    // Отсутствующий или остановленный насос не считается подготовленным.
    if(!circulation.outOn) out = delay;
    if(!circulation.inOn) in = delay;
    irqRestore(irq);
    return out > in ? out : in;
}

// Проверяет подготовку отопительного пути и применимый FLOWCON, аргументов нет.
// Возвращает допуск котла по прежним условиям; не регистрирует аварию ТН и не проверяет ТЭН бака.
bool HeatPump::heatingCirculationReady()
{
    CircuitFlow flow;
#if defined(FLOW_CONTROL) && defined(FLOWCON)
    flow = CircuitReadFlow(sFrequency[FLOWCON]);
#endif
    const uint32_t delay = uint32_t(CircuitPreparationSeconds(Option.delayOnPump, flow.enabled, BASE_TIME_READ, TIME_READ_SENSOR)) * 1000;
    const uint32_t now = GetTickCount();
    return !circulation.dhwPending && circulation.prepared(now, delay) &&
           flow.issue(now, CircuitFlowMaxAgeMs(BASE_TIME_READ, TIME_READ_SENSOR)) == CircuitFlowIssue::None;
}

// Без аргументов обновляет окно прокачки, снимает паузный нагрев по его границе
// и применяет команду насосу с учётом выбегов. Ничего не возвращает.
void HeatPump::serviceCirculation()
{
    const uint32_t irq = irqSave();
    const uint32_t now = GetTickCount();
    // Подхват внешнего останова привода; штатный OFF отмечается сразу в команде.
    const bool comp = is_compressor_on();
    if(circulation.compressorOn && !comp) {
        circulation.compressorOff = now;
        circulation.compressorStopped = true;
        circulation.compressorDuration = uint32_t(Option.delayOffPump) * 1000;
    }
    circulation.compressorOn = comp;
    // Погашенный выбег не возвращается после оборота счётчика времени.
    if(!circulation.heaterTail(now)) circulation.heaterStopped = false;
    if(!circulation.compressorTail(now) && !compressorInputRemaining()) circulation.compressorStopped = false;
    circulationRelayChanged(PUMP_OUT, dRelay[PUMP_OUT].get_Relay());
    const bool pause = startPump && !heatStopped && get_State() == pWORK_HP && !activeError.code &&
                       get_modeHouse() != pOFF && get_modWork() == pOFF && !comp && !onBoiler && !circulation.dhwPending;
    const bool oldWindow = circulation.plan.enabled && circulation.plan.open;
    const uint32_t oldPhase = circulation.plan.phase;
    circulation.plan.step(now, pause, Option.workPump, Option.pausePump);
    // Если сервис пропустил закрытие, действующий нагрев всё равно завершается.
    const bool replaced = oldWindow && (!circulation.plan.enabled || !circulation.plan.open || oldPhase != circulation.plan.phase);
    if(replaced && !comp) heatingControl.flowPending = false;
    const bool cut = circulation.heaterOn && !comp &&
                     (replaced || !circulation.plan.heatFits(now, uint32_t(Option.delayOffPump) * 1000));
    irqRestore(irq);
    if(cut) revokeHeating();
    applyCirculation();
}

// Без аргументов проверяет компрессор и остаток выбега входного насоса.
// Возвращает необходимость удержания, при разморозке удержание отключено.
bool HeatPump::compressorInputMustHold()
{
    if(get_modWork() & pDEFROST) return false;
    return is_compressor_on() || compressorInputRemaining();
}
uint32_t HeatPump::compressorInputRemaining()
{
    return CirculationRemaining(circulation.compressorStopped, circulation.compressorOff,
                                GetTickCount(), DELAY_BEFORE_STOP_IN_PUMP * 1000UL);
}

// Один исполнитель выходного насоса для источников и периодического сервиса.
// Ручной источник реле сохраняется; нижний уровень дополнительно удерживает
// обязательную циркуляцию при конкурирующем OFF между чтением и применением.
void HeatPump::applyCirculation()
{
    const uint32_t irq = irqSave();
    const bool hold = circulationMustHold();
    irqRestore(irq);
    dRelay[PUMP_OUT].set_Relay(hold ? fR_StatusMain : -fR_StatusMain, true);
}

// Приоритет ГВС сохраняется как отдельный запрос, пока компрессор регулирует
// прежний отопительный путь. Не держим семафор команд на всём выбеге котла.
bool HeatPump::deferBoilerForCirculation(bool requested)
{
    if(requested) revokeHeating();
    const uint32_t irq = irqSave();
    circulation.dhwPending = requested && (circulation.heaterOn || circulation.heaterTail(GetTickCount()));
    const bool pending = circulation.dhwPending;
    irqRestore(irq);
    return pending;
}
