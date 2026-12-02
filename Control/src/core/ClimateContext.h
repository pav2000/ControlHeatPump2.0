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

// Ревизия изменений климатического контекста без IO и зависимости от железа.
#ifndef CLIMATE_CONTEXT_H
#define CLIMATE_CONTEXT_H
#include <stdint.h>

// Общая ревизия записей API/профиля; вложенные писатели не имитируют готовый контекст.
struct ClimateRevision {
    uint32_t version = 0;      // Меняется на входе и выходе каждого писателя.
    uint32_t writers = 0;      // Незавершённые изменения, включая вложенные.
};

// Возвращает единственное общее состояние ревизии для всех единиц трансляции.
// Аргументов нет; объект живёт до перезагрузки и не сериализуется.
inline ClimateRevision &ClimateContextRevision() {
    static ClimateRevision revision; // Общая ревизия изменяемого контекста климатической системы.
    return revision;
}

// Возвращает ревизию только конфигурации источников, независимо от настроек регуляторов.
// Аргументов нет; объект находится в RAM и не меняет время/возраст измерений.
inline ClimateRevision &ClimateMeasurementRevision() {
    static ClimateRevision revision; // Писатели привязок/датчиков и загрузки настроек.
    return revision;
}
// Принимает номер источников в начале чтения; возвращает пригодность конфигурации цикла.
// Не изменяет измерений и не обновляет их время.
inline bool ClimateMeasurementsCurrent(uint32_t version) {
    return !__atomic_load_n(&ClimateMeasurementRevision().writers, __ATOMIC_SEQ_CST) &&
           version == __atomic_load_n(&ClimateMeasurementRevision().version, __ATOMIC_SEQ_CST);
}

// Отмечает время жизни записи API или загрузки профиля, включая ранний return.
// Входов нет; конструктор/деструктор изменяют только атомарные счётчики контекста.
class ClimateContextWrite {
public:
    // Начинает запись контекста без ожиданий и IO.
    // enabled отзывает решения, measurements дополнительно отмечает изменение источников измерений.
    explicit ClimateContextWrite(bool enabled = true, bool measurements = true) : tracked(enabled), sources(enabled && measurements) {
        if(!tracked) return;
        if(sources) {
            __atomic_add_fetch(&ClimateMeasurementRevision().writers, 1u, __ATOMIC_SEQ_CST);
            __atomic_add_fetch(&ClimateMeasurementRevision().version, 1u, __ATOMIC_SEQ_CST);
        }
        __atomic_add_fetch(&ClimateContextRevision().writers, 1u, __ATOMIC_SEQ_CST);
        __atomic_add_fetch(&ClimateContextRevision().version, 1u, __ATOMIC_SEQ_CST);
    }
    // Завершает запись контекста после всех её побочных действий.
    // Аргументов нет; меняет ревизию и снимает одного писателя.
    ~ClimateContextWrite() {
        if(!tracked) return;
        __atomic_add_fetch(&ClimateContextRevision().version, 1u, __ATOMIC_SEQ_CST);
        __atomic_sub_fetch(&ClimateContextRevision().writers, 1u, __ATOMIC_SEQ_CST);
        if(sources) {
            __atomic_add_fetch(&ClimateMeasurementRevision().version, 1u, __ATOMIC_SEQ_CST);
            __atomic_sub_fetch(&ClimateMeasurementRevision().writers, 1u, __ATOMIC_SEQ_CST);
        }
    }
    ClimateContextWrite(const ClimateContextWrite &) = delete;
    ClimateContextWrite &operator=(const ClimateContextWrite &) = delete;
private:
    const bool tracked; // Участвует ли операция в климатическом контексте.
    const bool sources; // Затрагивает ли операция конфигурацию измерений.
};

#endif
