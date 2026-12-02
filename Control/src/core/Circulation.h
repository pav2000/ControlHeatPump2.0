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

// Учёт запросов и времени циркуляции без IO. Все времена — GetTickCount(), мс.
#ifndef HEAT_CIRCULATION_H
#define HEAT_CIRCULATION_H
#include "HeatingCircuit.h"

inline uint32_t CirculationRemaining(bool valid, uint32_t since, uint32_t now, uint32_t duration)
{
    const uint32_t elapsed = now - since;
    return valid && elapsed < duration ? duration - elapsed : 0;
}
struct CirculationPause {
    bool enabled = false, open = false;
    uint16_t work = 0, pause = 0;
    uint32_t phase = 0;
    // Не таймер числа вызовов: пропущенный сервис не удлиняет плановое окно.
    void step(uint32_t now, bool allowed, uint16_t workSeconds, uint16_t pauseSeconds) {
        if(!allowed || !workSeconds) { enabled = open = false; work = workSeconds; pause = pauseSeconds; return; }
        if(!enabled || work != workSeconds || pause != pauseSeconds) {
            enabled = true; open = pauseSeconds == 0; phase = now;
            work = workSeconds; pause = pauseSeconds;
        }
        if(!pause) { open = true; return; }
        const uint32_t period = uint32_t(work + uint32_t(pause)) * 1000;
        const uint32_t elapsed = now - phase;
        const uint32_t duration = uint32_t(open ? work : pause) * 1000;
        if(elapsed >= duration) {
            // После полной текущей фазы остаток начинается с противоположной.
            const uint32_t offset = (elapsed - duration) % period;
            const uint32_t other = uint32_t(open ? pause : work) * 1000;
            if(offset < other) { open = !open; phase = now - offset; }
            else phase = now - (offset - other);
        }
    }
    uint32_t remaining(uint32_t now) const {
        if(!enabled || !open) return 0;
        return !pause ? UINT32_MAX : CirculationRemaining(true, phase, now, uint32_t(work) * 1000);
    }
    bool heatFits(uint32_t now, uint32_t overrun) const {
        const uint32_t left = remaining(now);
        return left == UINT32_MAX || left > overrun;
    }
};
struct CirculationState {
    bool hpRequest = false; // Запрос прокачки для компрессора.
    bool compressorOn = false; // Последнее наблюдаемое состояние компрессора.
    bool dhwPending = false; // ГВС ждёт завершения выбега котла.
    bool heaterOn = false, heaterStopped = false, compressorStopped = false;
    uint32_t heaterOff = 0, compressorOff = 0, heaterDuration = 0, compressorDuration = 0;
    bool outOn = false, inOn = false;
    CircuitRoute route = CR_UNKNOWN;
    uint32_t outSince = 0; // Начало подготовки после пуска выходного насоса или смены маршрута.
    uint32_t inSince = 0; // Момент включения входного насоса.
    CirculationPause plan;
    void heater(bool on, uint32_t now, uint32_t duration) {
        if(on == heaterOn) return;
        heaterOn = on;
        if(!on) { heaterStopped = true; heaterOff = now; heaterDuration = duration; }
    }
    // Принимает команду насосу, маршрут и время. При изменении начинает подготовку заново.
    // Возвращает true, если насос или маршрут изменились.
    bool path(bool pump, CircuitRoute next, uint32_t now) {
        if(outOn == pump && route == next) return false;
        outOn = pump; route = next; outSince = now;
        return true;
    }
    uint32_t heaterTail(uint32_t now) const {
        return CirculationRemaining(heaterStopped, heaterOff, now, heaterDuration);
    }
    uint32_t compressorTail(uint32_t now) const {
        return CirculationRemaining(compressorStopped, compressorOff, now, compressorDuration);
    }
    uint32_t tail(uint32_t now, bool compressor) const {
        const uint32_t a = heaterTail(now);
        const uint32_t b = compressor ? compressorTail(now) : 0;
        return a > b ? a : b; // выбеги перекрываются, не складываются
    }
    // Принимает время, состояние компрессора и признак разморозки.
    // Возвращает необходимость удержания выходного насоса по факту нагрева, выбегу или плану.
    bool hold(uint32_t now, bool compOn, bool defrost) const {
        return heaterOn || heaterTail(now) ||
               (!defrost && (hpRequest || compOn || compressorTail(now))) || plan.remaining(now);
    }
    bool prepared(uint32_t now, uint32_t delay) const {
        return outOn && route == CR_HEATING && !CirculationRemaining(true, outSince, now, delay);
    }
};
#endif
