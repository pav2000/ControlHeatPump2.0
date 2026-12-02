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

// Без аргументов проверяет общие запреты из текущего состояния контроллера.
// Возвращает ту же причину для допуска и события OFF; не меняет регулятор и не выполняет IO.
HeatingReason HeatPump::heatingGeneralReason()
{
    if(!(Option.flags & HEATING_ENABLED)) return HeatingReason::Disabled;
    if(activeError.code) return HeatingReason::Error;
    if(GETBIT(Option.flags, fBackupPower)) return HeatingReason::Generator;
    if(heatStopped || NO_Power || command == pSTOP || command == pRESET || command == pWAIT || command == pREPEAT)
        return HeatingReason::Stopped;
    bool allowed = !heatChangingProfile && !saving && get_State() == pWORK_HP && get_modeHouse() == pHEAT &&
                   dRelay[RHEAT].get_present() && dRelay[PUMP_OUT].get_present();
#ifdef R4WAY
    allowed &= !dRelay[R4WAY].get_Relay();
#endif
    return allowed ? HeatingReason::Ready : HeatingReason::Context;
}

// Принимает полностью прочитанный цикл next, дополняет временем и номером.
// Обновляет next и публикацию HP под IRQ; возвращаемого значения нет, IO не выполняется.
void HeatPump::publishCircuitMeasurements(CircuitMeasurements<TNUMBER> &next)
{
    const uint32_t irq = irqSave();
    next.sequence = circuitMeasurements.sequence + 1;
    next.completed = GetTickCount();
    next.published = true;
    circuitMeasurements = next;
    irqRestore(irq);
}

// Читает строгие температуры, текущий расход и настройки котла под IRQ.
// Возвращает запрос/допуск, обновляет памяти и передаёт ошибку расхода сервису; IO и ожиданий нет.
HeatingResult HeatPump::evaluateHeating()
{
    HeatingResult out;
    const uint32_t irq = irqSave();
    const uint32_t revision = __atomic_load_n(&ClimateContextRevision().version, __ATOMIC_SEQ_CST);
    if(heatingRevision != revision) { ++heatGeneration; heatingRevision = revision; }
    const uint32_t now = GetTickCount();
    const auto &m = circuitMeasurements;
    const bool cycle = CircuitFresh(m.published, now, m.completed, 2 * TIME_READ_SENSOR) &&
                       m.measurementConsistent && ClimateMeasurementsCurrent(m.measurementContext);
    // Принимает роль температуры и проверяет качество/возраст её реальных источников.
    // Возвращает пригодность без IO; независимый IP не запрещается сканированием провода.
    const auto usable = [&](unsigned index) -> bool {
        const auto &t = m.temperature[index];
        if(!cycle || !t.valid || !t.ever || !sTemp[index].get_present()) return false;
        if((t.source == CS_IP || t.source == CS_AVERAGE) &&
           (uint64_t(t.sourceAgeSeconds) * 1000 + uint32_t(now - t.observed) > UPDATE_IP * 1000UL)) return false;
        // Принимает источник; возвращает готовность провода после сканирования.
        // IP и явная подстановка не зависят от проводной шины, IO отсутствует.
        const auto wireReady = [&](const CircuitTemperature &v) -> bool {
            return v.source == CS_IP || v.source == CS_TEST ||
                   (!OW_scan_flags && (!heatingScanSeen || m.sequence != heatingScanSequence));
        };
        if(t.source != CS_DERIVED) return wireReady(t);
        if(!t.contributors) return false;
        for(unsigned n = 0; n < TNUMBER; ++n) if(t.contributors & (uint32_t(1) << n)) {
            const auto &v = m.temperature[n];
            if(!v.valid || !wireReady(v)) return false;
            if((v.source == CS_IP || v.source == CS_AVERAGE) &&
               uint64_t(v.sourceAgeSeconds) * 1000 + uint32_t(now - v.observed) > UPDATE_IP * 1000UL) return false;
        }
        return true;
    };
    HeatingInput in;
    in.now = now; in.retry = TIME_READ_SENSOR;
    in.mode = HeatingModeFor(Option.flags, Option.flags2);
    in.threshold = Option.tempRHEAT; in.hysteresis = Prof.Heat.dTemp;
    in.feed = m.temperature[TCONOUTG].value; in.limit = Prof.Heat.tempInLim;
    in.feedSequence = m.sequence; in.feedValid = usable(TCONOUTG);
    const unsigned selected = in.mode == HeatingMode::Bivalent ? TOUT : TIN;
    in.temperature = m.temperature[selected].value;
    in.selectedValid = usable(selected);
    in.contributors = m.temperature[selected].contributors;
    in.source = m.temperature[selected].source;
    in.outputOn = dRelay[RHEAT].get_Relay();
    const HeatingReason general = heatingGeneralReason();
    in.enabled = general == HeatingReason::Ready;
    const bool running = is_compressor_on();
    in.thermal = running && (get_modWork() & ~pCONTINUE) == pHEAT && !onBoiler && !circulation.dhwPending &&
                 !(heatNextMode & (pBOILER | pCOOL | pDEFROST));
    // pOFF текущего и выбранного режимов исключает ожидание пуска; старый compressor_in_pause не является запросом.
    in.pause = !running && get_modWork() == pOFF && heatNextMode == pOFF && startPump &&
               !compressorStartInFlight && !onBoiler && !circulation.dhwPending &&
               (Option.flags2 & HEATING_PAUSE);
    CircuitFlow flow;
#if defined(FLOW_CONTROL) && defined(FLOWCON)
    flow = CircuitReadFlow(sFrequency[FLOWCON]);
#endif
    in.flowGood = flow.issue(now, BASE_TIME_READ * 1000UL + 2 * TIME_READ_SENSOR) == CircuitFlowIssue::None;
    const uint32_t preparation = uint32_t(CircuitPreparationSeconds(Option.delayOnPump, flow.enabled, BASE_TIME_READ, TIME_READ_SENSOR)) * 1000;
    in.prepared = circulation.prepared(now, preparation) && dRelay[PUMP_OUT].get_Relay();
    const uint32_t left = circulation.plan.remaining(now);
    const uint32_t prepareLeft = circulation.outOn ? CirculationRemaining(true, circulation.outSince, now, preparation) : preparation;
    in.windowFits = left == UINT32_MAX || left > prepareLeft + uint32_t(Option.delayOffPump) * 1000;
    out = heatingControl.evaluate(in);
    if(!in.enabled) heatingFlowFault = false;
    heatingFlowFault |= out.flowFault;
    // Во время записи сохраняется допустимый действующий нагрев; новый ON ждёт её завершения.
    if(!in.outputOn && __atomic_load_n(&ClimateContextRevision().writers, __ATOMIC_SEQ_CST)) out.allowed = false;
    HeatingDiagnostic &d = heatingDiagnostics.current;
    d.mode = in.mode; d.request = out.request; d.allowed = out.allowed; d.outputOn = in.outputOn;
    d.basis = in.thermal ? (in.mode == HeatingMode::Reserve ? HeatingBasis::Reserve :
              in.mode == HeatingMode::Bivalent ? HeatingBasis::Bivalent : HeatingBasis::None) :
              in.pause ? HeatingBasis::Pause : HeatingBasis::None;
    if(in.outputOn && out.allowed) {
        if(!out.request && dRelay[RHEAT].get_flag(fR_StatusManual)) d.basis = HeatingBasis::Manual;
        if(out.request || d.basis == HeatingBasis::Manual) heatingDiagnostics.applied = d.basis;
    }
    d.reason = general != HeatingReason::Ready ? general :
        !in.feedValid ? HeatingReason::FeedInvalid : heatingControl.feedBlocked ? HeatingReason::FeedLimit :
        in.thermal && in.mode != HeatingMode::None && !in.selectedValid ? HeatingReason::SelectedInvalid :
        in.pause && !in.windowFits ? (circulation.plan.enabled && circulation.plan.open ? HeatingReason::Window : HeatingReason::Waiting) :
        !(in.thermal || in.pause) ? HeatingReason::Context : !in.prepared ? HeatingReason::Preparation :
        !in.flowGood ? HeatingReason::Flow : !out.allowed ? HeatingReason::Writing :
        !out.request ? HeatingReason::NoRequest : HeatingReason::Ready;
    irqRestore(irq);
    return out;
}

// Без аргументов применяет оценку котла через исполнитель реле, который учитывает фактический выбег.
// Регистрирует аварию автономного FLOWCON вне IRQ; при компрессоре регистрацию оставляет защите ТН.
void HeatPump::serviceHeatingControl()
{
    const HeatingResult out = evaluateHeating();
    if(!out.allowed) {
        if(dRelay[RHEAT].get_Relay()) revokeHeating();
    } else if(out.request) {
        if(!__atomic_load_n(&ClimateContextRevision().writers, __ATOMIC_SEQ_CST)) {
            const uint32_t generation = heatingGeneration();
            dRelay[RHEAT].set_Relay(fR_StatusMain, true, &generation);
        }
    } else dRelay[RHEAT].set_Relay(-fR_StatusMain, true);
    const uint32_t irq = irqSave();
    const bool fault = heatingFlowFault && !activeError.code && !heatStopped;
    heatingFlowFault = false;
    irqRestore(irq);
#if defined(FLOW_CONTROL) && defined(FLOWCON)
    if(fault && !is_compressor_on()) raise_Error(ErrorCatalog::Code::kFLOW_LOW, sFrequency[FLOWCON].get_name());
#else
    (void)fault;
#endif
}

// Без аргументов отзывает старые автоматические решения после записи настроек.
// Регулятор сам сравнивает значимые поля; общий OFF немедленно очищает запрос и все источники реле.
void HeatPump::heatingSettingsChanged()
{
    const uint32_t irq = irqSave();
    ++heatGeneration;
    const bool disabled = !(Option.flags & HEATING_ENABLED);
    if(disabled) { heatingControl.resetRequest(); heatingControl.flowPending = false; heatingFlowFault = false; }
    irqRestore(irq);
    if(disabled) revokeHeating();
    else serviceHeatingControl();
}

// Принимает сохранённую причину оценки; возвращает постоянный текст для MODW/события.
// Состояние контроллера и регулятора не читает и не изменяет.
static const char *heatingReasonText(HeatingReason reason)
{
    switch(reason) {
    case HeatingReason::Ready: return "нагрев разрешён";
    case HeatingReason::Disabled: return "общий тумблер OFF";
    case HeatingReason::Error: return "общая авария";
    case HeatingReason::Generator: return "питание от генератора";
    case HeatingReason::Stopped: return "останов/нет питания";
    case HeatingReason::Context: return "нет контекста отопления";
    case HeatingReason::FeedInvalid: return "нет пригодной подачи";
    case HeatingReason::FeedLimit: return "предел подачи";
    case HeatingReason::SelectedInvalid: return "нет пригодной температуры алгоритма";
    case HeatingReason::Window: return "окно работы насоса слишком короткое";
    case HeatingReason::Waiting: return "ожидание окна циркуляции";
    case HeatingReason::Preparation: return "подготовка насоса/пути";
    case HeatingReason::Flow: return "расход не подтверждён";
    case HeatingReason::NoRequest: return "нет температурного запроса";
    case HeatingReason::Writing: return "ожидание записи настроек";
    case HeatingReason::Command: return "снята команда нагрева";
    }
    return "неизвестно";
}

// Принимает основание нагрева; возвращает постоянное имя режима и датчика.
// Не читает текущие настройки: событие OFF сохраняет основание прежнего ON.
static const char *heatingBasisText(HeatingBasis basis)
{
    switch(basis) {
    case HeatingBasis::Reserve: return "reserve/TIN";
    case HeatingBasis::Bivalent: return "bivalent/TOUT";
    case HeatingBasis::Pause: return "pause";
    case HeatingBasis::Manual: return "manual";
    default: return "none";
    }
}


// Принимает фактически применённый выход под IRQ; сохраняет факт без журнала и ожиданий.
// OFF берёт прежнее основание, общие запреты — из того же допуска, которым управляется реле.
void HeatPump::heatingRelayChanged(bool on)
{
    auto &d = heatingDiagnostics;
    HeatingTransition event;
    event.tick = GetTickCount(); event.on = on;
    const HeatingReason general = heatingGeneralReason();
    event.reason = general == HeatingReason::Ready ? d.current.reason : general;
    if(!on && event.reason == HeatingReason::Ready) event.reason = HeatingReason::Command;
    event.basis = on ? (d.current.request ? d.current.basis : HeatingBasis::Manual) : d.applied;
    event.temperature = circuitMeasurements.temperature[event.basis == HeatingBasis::Bivalent ? TOUT : TIN].value;
    if(on) d.current.basis = event.basis;
    d.current.outputOn = on; // Фактический результат команды реле.
    d.applied = on ? event.basis : HeatingBasis::None;
    d.push(event);
}

// Без аргументов выгружает ограниченный буфер фактов и значимый снимок MODW вне IRQ.
// Не меняет команды/защиты; потеря записей отмечается явно, повторный вход вывода исключён.
void HeatPump::serviceHeatingJournal()
{
    uint32_t irq = irqSave();
    auto &d = heatingDiagnostics;
    if(d.draining) { irqRestore(irq); return; }
    d.draining = true;
    const uint16_t lost = d.lost; d.lost = 0;
    const HeatingDiagnostic snapshot = d.current;
    const bool debug = DBG_ON(DBG_MODW);
    const bool print = debug && (!d.printedValid || !snapshot.same(d.printed));
    d.printedValid = debug;
    if(print) d.printed = snapshot;
    irqRestore(irq);
    if(lost) journal.event(Journal::Stamp::Time, "RHEAT", "LOST", "Потеряно записей диагностики: %u", unsigned(lost));
    for(unsigned n = 0; n < 8; ++n) {
        HeatingTransition event;
        irq = irqSave(); const bool have = d.pop(event); irqRestore(irq);
        if(!have) break;
        const bool forced = !event.on && (event.reason == HeatingReason::Disabled ||
            event.reason == HeatingReason::Generator || event.reason == HeatingReason::Stopped);
        const bool thermal = event.basis == HeatingBasis::Reserve || event.basis == HeatingBasis::Bivalent;
        const bool fault = event.reason == HeatingReason::Error || event.reason == HeatingReason::Flow ||
                           event.reason == HeatingReason::FeedInvalid || event.reason == HeatingReason::SelectedInvalid;
        if(forced || (thermal && !fault))
            journal.event(Journal::Stamp::Time, "RHEAT", event.on ? "ON" : "OFF",
                "%s: %s, T=%.2f, tick=%lu", heatingBasisText(event.basis), heatingReasonText(event.reason),
                event.temperature / 100.0, (unsigned long)event.tick);
        else if(debug) journal.jprintf_time("RHEAT %s %s: %s, tick=%lu\n", event.on ? "ON" : "OFF",
                heatingBasisText(event.basis), heatingReasonText(event.reason), (unsigned long)event.tick);
    }
    if(print)
        journal.jprintf_time("RHEAT mode=%u basis=%s: %s; request=%u allow=%u output=%u\n",
            unsigned(snapshot.mode), heatingBasisText(snapshot.basis), heatingReasonText(snapshot.reason),
            unsigned(snapshot.request), unsigned(snapshot.allowed), unsigned(snapshot.outputOn));
    irq = irqSave(); d.draining = false; irqRestore(irq);
}
