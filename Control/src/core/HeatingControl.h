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

// Чистое представление настроек электрокотла и миграция без IO/EEPROM.
#ifndef HEATING_CONTROL_H
#define HEATING_CONTROL_H
#include <stdint.h>

// Алгоритм помощи работающему на отопление компрессору; пауза задаётся независимо.
enum class HeatingMode : uint8_t {
    None, // Температурная помощь выключена.
    Reserve, // Запрос по температуре дома.
    Bivalent // Запрос по наружной температуре.
};
// Независимые операции нового API и совместимого старого списка.
enum class HeatingSetting : uint8_t {
    Enabled, // Общее разрешение обеих ветвей.
    Mode, // Только алгоритм температурной помощи.
    Pause, // Только разрешение штатных пауз.
    Legacy // Старый список: 0 общий OFF, 1/2 режим и общий ON.
};
constexpr uint8_t SETTINGS_VER_HEAT_CONTROL = 152; // Первый формат с независимыми none/паузой.
constexpr uint16_t HEATING_ENABLED = 1U; // Существующий бит 0 Option.flags.
constexpr uint16_t HEATING_BIVALENT = 1U << 5; // Существующий бит 5 Option.flags.
constexpr uint16_t HEATING_NONE = 1U << 2; // Новый бит 2 Option.flags2.
constexpr uint16_t HEATING_PAUSE = 1U << 3; // Новый бит 3 Option.flags2.

// Принимает сохранённые флаги, независимо от общего разрешения.
// Возвращает температурный режим; явный none имеет приоритет над прежним типом.
inline HeatingMode HeatingModeFor(uint16_t flags, uint16_t flags2) {
    return flags2 & HEATING_NONE ? HeatingMode::None :
           flags & HEATING_BIVALENT ? HeatingMode::Bivalent : HeatingMode::Reserve;
}
// Принимает флаги и операцию API с уже целочисленным значением.
// Возвращает успех; ошибочное значение не меняет ни одного бита, пауза от старого списка не меняется.
inline bool HeatingSettingsSet(uint16_t &flags, uint16_t &flags2, HeatingSetting setting, int value) {
    const bool mode = setting == HeatingSetting::Mode || setting == HeatingSetting::Legacy;
    if(value < 0 || value > (mode ? 2 : 1)) return false;
    if(setting == HeatingSetting::Enabled || setting == HeatingSetting::Legacy) {
        if(value) flags |= HEATING_ENABLED; else flags &= ~HEATING_ENABLED;
        if(setting == HeatingSetting::Enabled || !value) return true;
    }
    if(setting == HeatingSetting::Pause) {
        if(value) flags2 |= HEATING_PAUSE; else flags2 &= ~HEATING_PAUSE;
    } else {
        if(!value) flags2 |= HEATING_NONE;
        else {
            flags2 &= ~HEATING_NONE;
            if(value == 2) flags |= HEATING_BIVALENT; else flags &= ~HEATING_BIVALENT;
        }
    }
    return true;
}
// Принимает флаги после копирования записи, проверенную версию и наличие полей по длине.
// Очищает отсутствующие/старые новые биты; короткая запись без flags всегда запрещает котёл.
inline void HeatingSettingsMigrate(uint16_t &flags, uint16_t &flags2, uint8_t version,
                                   bool haveFlags, bool haveNewFlags) {
    if(!haveFlags) flags &= ~HEATING_ENABLED;
    if(version < SETTINGS_VER_HEAT_CONTROL || !haveNewFlags) flags2 &= ~(HEATING_NONE | HEATING_PAUSE);
}
// Минимальный вход котла из общего опубликованного контекста, не второй полный снимок.
struct HeatingInput {
    HeatingMode mode = HeatingMode::None; // Алгоритм при работающем компрессоре.
    bool enabled = false; // Общие разрешения, питание, состояние и отсутствие аварий.
    bool thermal = false; // Действительное отопление компрессором.
    bool pause = false; // Подтверждённая штатная пауза с разрешением пауз.
    bool selectedValid = false; // Пригодность нужного дому/улице измерения.
    bool feedValid = false; // Пригодность подачи.
    bool prepared = false; // Подготовлен текущий отопительный путь.
    bool windowFits = false; // Хватает времени окна на подготовку и выбег.
    bool outputOn = false; // Фактический RHEAT для немедленной рабочей реакции.
    bool flowGood = false; // Результат общей строгой оценки применимого FLOWCON.
    int16_t temperature = 0; // Выбранная температура, сотые °C.
    int16_t threshold = 0; // Порог температурного запроса, сотые °C.
    int16_t hysteresis = 0; // Общий гистерезис активного отопительного профиля.
    int16_t feed = 0; // Подача, сотые °C.
    int16_t limit = 0; // Максимум подачи профиля.
    uint32_t contributors = 0; // Состав вычисленного TIN.
    uint8_t source = 0; // Происхождение выбранной температуры.
    uint32_t feedSequence = 0; // Номер завершённого температурного цикла.
    uint32_t now = 0; // Время оценки, миллисекунды.
    uint32_t retry = 0; // Штатная задержка пусковой перепроверки расхода, миллисекунды.
};
// Итог одного расчёта без команд реле, насосам и журналу.
struct HeatingResult {
    bool request = false; // Запрос источника циркуляции/автоматики.
    bool allowed = false; // Общий защитный допуск, в том числе ручному ON.
    bool flowFault = false; // Подтверждённая неисправность для регистрации вне IRQ.
};
// Память температурной ветви, ограничителя подачи и неблокирующей перепроверки расхода.
struct HeatingControlState {
    bool request = false; // Температурная память, не состояние реле.
    bool feedBlocked = false; // Защёлка максимума подачи, сохраняется при смене настроек.
    bool initialized = false; // Запомнен контекст температурного запроса.
    bool feedSeen = false; // Был оценён хотя бы один пригодный цикл подачи.
    bool flowPending = false; // Идёт пусковая перепроверка.
    HeatingMode mode = HeatingMode::None; // Режим запомненного запроса.
    int16_t threshold = 0, hysteresis = 0; // Порог и гистерезис запомненного запроса.
    uint32_t contributors = 0; // Состав TIN запомненного запроса.
    uint8_t source = 0; // Происхождение температуры запомненного запроса.
    uint32_t feedSequence = 0; // Последний оценённый цикл подачи.
    uint32_t flowSince = 0; // Начало плохого пускового результата расхода.
    // Без аргументов отзывает только температурную память запроса.
    // Память подачи и перепроверки расхода не меняет; их сбрасывает владелец при необходимости.
    void resetRequest() { request = initialized = false; }
    // Принимает актуальный вход; обновляет независимые памяти и возвращает запрос/допуск/аварию.
    // IO, задержек и регистрации ошибок нет; границы температур сохраняют отдельные строгие правила.
    HeatingResult evaluate(const HeatingInput &in) {
        if(!initialized || mode != in.mode || threshold != in.threshold || hysteresis != in.hysteresis || contributors != in.contributors || source != in.source)
            request = false;
        initialized = true; mode = in.mode; threshold = in.threshold; hysteresis = in.hysteresis; contributors = in.contributors; source = in.source;
        if(!in.enabled || !in.thermal || !in.selectedValid || in.mode == HeatingMode::None) request = false;
        else if(in.temperature < int32_t(in.threshold) - in.hysteresis) request = true;
        else if(in.temperature > in.threshold) request = false;
        if(in.feedValid) {
            if(in.feed >= in.limit) feedBlocked = true;
            else if(feedSeen && in.feedSequence != feedSequence && in.feed < int32_t(in.limit) - in.hysteresis) feedBlocked = false;
            feedSeen = true; feedSequence = in.feedSequence;
        }
        HeatingResult out;
        const bool context = in.enabled && (in.thermal || (in.pause && in.windowFits));
        out.request = context && (in.thermal ? request : true);
        out.allowed = context && in.feedValid && !feedBlocked &&
                      (!in.thermal || in.mode == HeatingMode::None || in.selectedValid) && in.prepared && in.flowGood;
        const bool check = context && in.feedValid && !feedBlocked && in.prepared && (out.request || in.outputOn);
        if(!check || in.flowGood) flowPending = false;
        else {
            if(!flowPending) { flowPending = true; flowSince = in.now; }
            out.flowFault = in.outputOn || uint32_t(in.now - flowSince) >= in.retry;
        }
        return out;
    }
};
#endif
