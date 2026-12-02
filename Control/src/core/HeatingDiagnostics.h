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

#ifndef HEATING_DIAGNOSTICS_H
#define HEATING_DIAGNOSTICS_H
#include "HeatingControl.h"

// Причина результата общего допуска; отладка не пересчитывает условия регулирования.
enum class HeatingReason : uint8_t {
    Ready, // Все необходимые условия выполнены.
    Disabled, // Снят общий тумблер.
    Error, // Уже зарегистрирована общая авария.
    Generator, // Питание от генератора.
    Stopped, // Останов/потеря питания запрещает источник.
    Context, // Другой режим, переход, профиль или отсутствующий выход.
    FeedInvalid, // Нет пригодной подачи.
    FeedLimit, // Ограничитель подачи удерживает запрет.
    SelectedInvalid, // Нет пригодной температуры алгоритма.
    Window, // Окно насоса слишком короткое.
    Waiting, // Плановое окно циркуляции ещё закрыто.
    Preparation, // Насос/маршрут ещё не подготовлен.
    Flow, // Применимый расход не прошёл проверку.
    NoRequest, // Нет температурного/паузного запроса.
    Writing, // Новый ON ждёт окончания записи.
    Command // Выход снят внешней командой до следующего расчёта.
};
// Основание фактически применённого нагрева, включая ручной источник.
enum class HeatingBasis : uint8_t {
    None, // Нагрев не запрошен.
    Reserve, // Температура дома.
    Bivalent, // Наружная температура.
    Pause, // Независимое окно циркуляции.
    Manual // Разрешённый ручной источник без автоматического запроса.
};
// Состояние нагрева для одной строки MODW.
struct HeatingDiagnostic {
    HeatingMode mode = HeatingMode::None; // Выбранный алгоритм помощи компрессору.
    HeatingReason reason = HeatingReason::Context; // Главная причина допуска или запрета.
    HeatingBasis basis = HeatingBasis::None; // Основание нагрева.
    bool request = false; // Запрос регулятора.
    bool allowed = false; // Допуск с учётом защит.
    bool outputOn = false; // Фактическое состояние RHEAT.
    // Принимает последнее напечатанное состояние, возвращает равенство строк MODW.
    // Побочных действий нет.
    bool same(const HeatingDiagnostic &v) const {
        return mode == v.mode && reason == v.reason && basis == v.basis &&
               request == v.request && allowed == v.allowed && outputOn == v.outputOn;
    }
};
// Короткий факт изменения выхода; буфер не хранит текст и не блокирует аварийный OFF.
struct HeatingTransition {
    uint32_t tick = 0; // Время фактической команды, не время последующей печати.
    int16_t temperature = 0; // Температура выбранного датчика в момент команды.
    HeatingReason reason = HeatingReason::Ready; // Причина перехода.
    HeatingBasis basis = HeatingBasis::None; // Основание включённого/отключённого источника.
    bool on = false; // Применённое состояние выхода.
};
// Ограниченная память диагностики; доступ к очереди и снимкам сериализуется IRQ владельцем.
struct HeatingDiagnostics {
    HeatingDiagnostic current, printed; // Последний расчёт и последний выведенный снимок.
    HeatingTransition queue[8]; // Последовательность фактических переходов для отложенной печати.
    HeatingBasis applied = HeatingBasis::None; // Основание действующего выхода, сохраняется для OFF.
    uint8_t head = 0, count = 0; // Начало и число занятых записей.
    uint16_t lost = 0; // Насыщаемое число потерь, выводится явно.
    bool printedValid = false; // Уже выведен снимок при текущем включении MODW.
    bool draining = false; // Один владелец печати, рекурсивный/конкурентный вызов не дублирует строки.
    // Принимает факт выхода, причину и время; сохраняет короткую запись без IO.
    // При заполнении сохраняет старые записи и считает потерю; на управление не влияет.
    void push(const HeatingTransition &event) {
        if(count == 8) { if(lost != UINT16_MAX) ++lost; return; }
        queue[(head + count) % 8] = event; ++count;
    }
    // Принимает место для результата; возвращает наличие следующего факта без IO.
    // Удаляет ровно одну запись в порядке применения команд.
    bool pop(HeatingTransition &event) {
        if(!count) return false;
        event = queue[head]; head = (head + 1) % 8; --count; return true;
    }
};
#endif
