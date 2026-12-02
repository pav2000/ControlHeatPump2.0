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

// Общие данные контура и чистые проверки. Не содержат команд выходам,
// политики аварий компрессора и настроек конкретного источника тепла.
#ifndef HEATING_CIRCUIT_H
#define HEATING_CIRCUIT_H
#include <stdint.h>
#include "../hw/SensorPick.h"

// Происхождение выбранной температуры для оценки пригодности.
enum CircuitSource : uint8_t {
    CS_WIRE,    // Проводной отсчёт.
    CS_IP,      // Удалённый отсчёт.
    CS_AVERAGE, // Среднее провода и IP.
    CS_HELD,    // Удержанное непригодное IP-значение.
    CS_TEST,    // Явная подстановка DEMO/теста.
    CS_DERIVED  // Температура, вычисленная из участников.
};
// Значение, происхождение и качество отдельной температуры.
struct CircuitTemperature {
    int16_t value = 0; // Температура в сотых градуса.
    CircuitSource source = CS_WIRE; // Способ получения выбранного значения.
    bool valid = false;       // принят в данном завершённом цикле
    bool ever = false;        // был хотя бы один пригодный результат
    uint32_t observed = 0; // Время оценки канала в завершённом цикле, мс.
    uint32_t sourceAgeSeconds = 0; // Возраст исходного IP при оценке, с; для среднего — старшего участника.
    uint32_t contributors = 0; // состав вычисляемого TIN, не числовое значение
};

// sensor_usable отвечает за настроенность; эти правила — за качество отсчёта.
// Удержанное IP никогда не подтверждает защиту, AVG требует обоих источников.
inline CircuitTemperature CircuitPick(const SensorPickIn &in, bool present,
                                      bool wireAccepted, bool simulated)
{
    CircuitTemperature t;
    uint8_t source;
    t.value = Sensor_Pick(in, &source);
    t.source = static_cast<CircuitSource>(source);
    t.valid = present && (source == SPK_IP ? in.linked && in.got && in.fresh :
                         source == SPK_AVG ? wireAccepted && in.linked && in.got && in.fresh :
                         source == SPK_WIRE ? wireAccepted && (in.has_wire || simulated) : false);
    if(source == SPK_WIRE && simulated) t.source = CS_TEST;
    t.ever = t.valid;
    return t;
}
// Принимает строгие температуры и маски среднего/минимума, без TIN среди участников.
// Возвращает TIN, состав и максимальный возраст IP: среднее, затем минимум; IO не выполняет.
template<unsigned N> inline CircuitTemperature CircuitIndoor(
    const CircuitTemperature (&t)[N], const bool (&average)[N], const bool (&minimum)[N])
{
    static_assert(N <= 32, "contributors mask too small");
    CircuitTemperature out;
    out.source = CS_DERIVED;
    int32_t sum = 0;
    unsigned count = 0;
    for(unsigned n = 0; n < N; ++n) if(average[n] && t[n].valid) {
        if(t[n].sourceAgeSeconds > out.sourceAgeSeconds) out.sourceAgeSeconds = t[n].sourceAgeSeconds;
        sum += t[n].value;
        ++count;
        out.contributors |= uint32_t(1) << n;
    }
    if(count) { out.value = sum / count; out.valid = true; }
    for(unsigned n = 0; n < N; ++n) if(minimum[n] && t[n].valid) {
        if(t[n].sourceAgeSeconds > out.sourceAgeSeconds) out.sourceAgeSeconds = t[n].sourceAgeSeconds;
        if(!out.valid || t[n].value < out.value) out.value = t[n].value;
        out.valid = true;
        out.contributors |= uint32_t(1) << n;
    }
    out.ever = out.valid;
    return out;
}
inline bool CircuitFresh(bool published, uint32_t now, uint32_t completed, uint32_t maxAge)
{
    return published && uint32_t(now - completed) <= maxAge;
}
inline uint16_t CircuitPreparationSeconds(uint16_t configured, bool flowControl,
                                          uint16_t baseSeconds, uint32_t sensorPeriodMs)
{
    const uint16_t minimum = baseSeconds + sensorPeriodMs / 1000 + 1;
    return flowControl && configured < minimum ? minimum : configured;
}
inline bool CircuitDelayPassed(uint32_t now, uint32_t since, uint32_t delay)
{
    return uint32_t(now - since) > delay; // сохраняет строгую границу действующего ТН
}
inline bool CircuitDeltaExceeded(int16_t feed, int16_t ret, int16_t maximum)
{
    const int32_t delta = int32_t(feed) - ret;
    return (delta < 0 ? -delta : delta) > maximum;
}
enum CircuitRoute : uint8_t { CR_UNKNOWN, CR_HEATING, CR_DHW };
// Причина одного результата расхода; обработку аварии выбирает потребитель.
enum class CircuitFlowIssue : uint8_t {
    None, // Проверка отключена или расход допустим.
    Low, // Расход строго меньше минимума, равенство допускается.
    Missing, // Нет завершённого расчёта после reset.
    Stale // Завершённый расчёт старше разрешённого возраста.
};
// Значение и качество одного расчёта расхода, без памяти аварий и команд оборудованию.
struct CircuitFlow {
    uint16_t value = 0, minimum = 0; // Расход и минимум, тысячные м3/ч.
    uint32_t calculatedAt = 0; // Время завершения расчёта, миллисекунды.
    bool enabled = false; // Проверка канала включена настройкой.
    bool calculated = false; // После последнего reset выполнен полный расчёт.
    // Принимает время и срок годности расчёта в миллисекундах.
    // Возвращает одну причину по общей строгой политике ТН и котла, без памяти аварии.
    CircuitFlowIssue issue(uint32_t now, uint32_t maxAge) const {
        if(!enabled) return CircuitFlowIssue::None;
        if(!calculated) return CircuitFlowIssue::Missing;
        if(!CircuitFresh(true, now, calculatedAt, maxAge)) return CircuitFlowIssue::Stale;
        return value < minimum ? CircuitFlowIssue::Low : CircuitFlowIssue::None;
    }
};
// Принимает канал с getter-ами последних чисел; дополнительных измерений не выполняет.
// Возвращает данные для проверки и диагностики, каждое поле читается один раз.
template<class F> inline CircuitFlow CircuitReadFlow(F &sensor) {
    CircuitFlow flow;
    flow.value = sensor.get_Value(); flow.minimum = sensor.get_minValue();
    flow.enabled = sensor.get_checkFlow(); flow.calculatedAt = sensor.get_calculatedAt();
    flow.calculated = sensor.has_calculation();
    return flow;
}
// Завершённый цикл строгих температур; только RAM.
template<unsigned N> struct CircuitMeasurements {
    CircuitTemperature temperature[N]; // Строгие результаты отдельных каналов.
    uint32_t sequence = 0; // Номер завершённого температурного цикла.
    uint32_t completed = 0; // GetTickCount(), миллисекунды; ноль допустим
    uint32_t measurementContext = 0; // Ревизия источников при начале температурного цикла.
    bool measurementConsistent = false; // Источники не менялись на протяжении цикла.
    bool published = false; // Был опубликован хотя бы один цикл.
};
#endif
