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

#ifndef Control_ClimateTypes_h
#define Control_ClimateTypes_h

#include <stdint.h>

// Перечисляемый тип - точка возврата из алгоритма управления (расшифровка состояния)
// Расшифровка кода (пример Bp12  Бойлер - Алгоритм ПИД - изменение частоты ПИДом)
// Код имеет три поля <источник><алгоритм><код_алгоритма>
// Источник: B-бойлер, H-отопление, C-охлаждение
// Алгоритм: h - гистерезис, p - ПИД
// Код алгоритма
// 1 - выключение по подаче
// 2 - включение по гистерезису
// 3 - выключение по гистерезису
// 4 - внутри гистерезиса (продолжение: нагрев или охлаждение)
// 5 - внутри гистерезиса пауза
// 6 - сброс частоты по подаче
// 7 - сброс частоты по мощности
// 8 - сброс частоты по температуре компрессора
// 9 - сброс частоты по давлению
// 10 - разгон, пид не работает
// 11 - время пида не пришло
// 12 - дошли до ПИДа, регулируем
// 13 - включение по обратке достигнута минимальная температура обратки
// 14 - работа супербойлера ПИД ГВС (заход в бойлер)
// 15 - Бойлер греется от предконденсатора (заход в отопление)
// 16 - сброс частоты по току инвертора
// 17 - блокировка роста частоты ПИДом при подходе к уровням защиты ПОДАЧА
// 18 - блокировка роста частоты ПИДом при подходе к уровням защиты МОЩНОСТЬ
// 19 - блокировка роста частоты ПИДом при подходе к уровням защиты ТОК
// 20 - блокировка роста частоты ПИДом при подходе к уровням защиты TCOMP
// 21 - блокировка роста частоты ПИДом при подходе к уровням защиты ДАВЛЕНИЮ
// 22 - Выключение нагрева бойлера ТН для перехода в режим ДОГРЕВА его ТЭНом
// 23 - Выключение режима ТН при достижении уровня защиты по подаче (достижение границы)
// 24 - Выключение режима ТН при достижении уровня защиты по мощности (достижение границы)
// 25 - Выключение режима ТН при достижении уровня защиты по температуре компрессора (достижение границы)
// 26 - Выключение режима ТН при достижении уровня защиты по давлению (достижение границы)
// 27 - Выключение режима ТН при достижении уровня защиты по току (достижение границы)
// 28 - Ограничение мощности при работе от резервного источника питания (сброс частоты)
// 29 - Выключение режима ТН при достижении минимальной частоты при работе от резервного источника питания.
// 30 - Ограничение при работе от генератора


enum TYPE_RET_HP
{
  pNone,              // В начале
  pMinPauseOn,        // Обеспечение минимальной паузы между включениями
  // Бойлер
  pBh1,
  pBh2,
  pBh3,
  pBh4,
  pBh5,
  pBh22,

  pBp3,
  pBp1,
  pBp2,
  pBp6,
  pBp7,
  pBp8,
  pBp9,
  pBp5,
  pBp10,
  pBp11,
  pBp12,
  pBp14,
  pBp16,

  pBp17,  // ограничения пида
  pBp18,
  pBp19,
  pBp20,
  pBp21,
  pBp22,
  pBp23,
  pBp24,
  pBp25,
  pBp26,
  pBp27,
  pBp28,
  pBp29,
  pBdis,  // Сброс тепла
  pBgen,  // Запрет на генераторе

  // Отопление
  pHh3,
  pHh1,
  pHh2,
  pHh13,
  pHh4,

  pHp3,
  pHp1,
  pHp2,
  pHp6,
  pHp7,
  pHp8,
  pHp9,
  pHp5,
  pHp10,
  pHp11,
  pHp12,
  pHp15,
  pHp16,

  pHp17,  // ограничения пида
  pHp18,
  pHp19,
  pHp20,
  pHp21,
  pHp23,
  pHp24,
  pHp25,
  pHp26,
  pHp27,
  pHp28,
  pHp29,

  // Охлаждение
  pCh3,
  pCh1,
  pCh2,
  pCh13,
  pCh4,

  pCp3,
  pCp1,
  pCp2,
  pCp6,
  pCp7,
  pCp8,
  pCp9,
  pCp5,
  pCp10,
  pCp11,
  pCp12,
  pCp15,
  pCp16,

  pCp17,  // ограничения пида
  pCp18,
  pCp19,
  pCp20,
  pCp21,
  pCp23,
  pCp24,
  pCp25,
  pCp26,
  pCp27,
  pCp28,
  pCp29,

  pEND18                            // Обязательно должен быть последним, добавляем ПЕРЕД!!!
};

// ---------------------------------------------------------------------------
// Описание точки возврата алгоритма (TYPE_RET_HP). Пишется в журнал при
// каждом решении машины состояний, индекс приходит из Status.ret.
const char *Ret_Text(uint8_t ret);

/*
 * Действия компрессора, правила регулирования и настройки ПИД.
 * Авторы этой секции — Pavel Panfilov и Vadim Kulakov (vad7@yahoo.com, vad711).
 *
 * Лежат отдельным листом, чтобы ими могли пользоваться
 * проверяемые на ПК модули. Сам Constant.h для этого не годится: он тянет
 * Config.h, а тот - Ethernet и весь слой железа.
 */

//  Перечисляемый тип - действия над компрессором
enum MODE_COMP
{
  pCOMP_OFF,                     // компрессор был выключен
  pCOMP_ON,                      // компрессор был включен
  pCOMP_NONE,                    // компрессор ничего не делаем - не меняем статус
  pEND9                          // Обязательно должен быть последним, добавляем ПЕРЕД!!!
};

//  Перечисляемый тип - алгоритмы отопления
enum RULE_HP
{
    pHYSTERESIS,      // алгоритм гистерезис, интервальный режим
    pPID,             // алгоритм использование ПИД регулятора
    pHYBRID,          // алгоритм смешанный алгоритм, предложил  Ljutik
    pEND1             // Обязательно должен быть последним, добавляем ПЕРЕД!!!
};

struct PID_STRUCT {		// Настройки ПИД регулятора
	  int16_t Kp;           // ПИД Коэф. пропорц, в тысячных (отриц)
	  int16_t Ki;           // ПИД Коэф. интегральный, в тысячных (отриц)
	  int16_t Kd;           // ПИД Коэф. дифференциальный,в тысячных (отриц)
} __attribute__((packed));


struct PID_WORK_STRUCT {	// Переменные ПИД регулятора
	int32_t sum;			// сумма
	int16_t pre_err;		// предыдущая ошибка для дифференцирования
	int32_t max;
	int16_t Kp_dmin;		// Разница (в сотых градуса) при которой происходит уменьшение пропорциональной составляющей ПИД ЭРВ
};

/*
 * Владельцы ревизий и условия отмены решений котла RHEAT:
 *
 * Состояние                         Кто обновляет и что перестаёт действовать
 * ClimateContextRevision            ClimateContextWrite на входе/выходе климатических записей.
 *                                   Пока writers > 0, новый ON ждёт. evaluateHeating видит
 *                                   новую version через heatingRevision и меняет heatGeneration.
 * ClimateMeasurementRevision        ClimateContextWrite для источников (temp/ipsens, загрузка).
 *                                   writers или несовпадение version исключают температурный
 *                                   цикл, снятый до изменения или во время записи.
 * heatGeneration                    revokeHeating, resumeHeating, приём останавливающей
 *                                   команды, heatingSettingsChanged и новая ревизия контекста.
 *                                   Старое поколение запрещает автоматический ON; ручной ON
 *                                   проверяет текущий допуск без сравнения поколения.
 * heatStopGeneration                revokeHeating(true) и приём STOP, RESET, WAIT, REPEAT.
 *                                   Отменяет запоздалый resumeHeating и ожидание маршрута ГВС.
 * heatStopped                       Установлен при загрузке, приёме этих команд и
 *                                   revokeHeating(true). Снимается успешным resumeHeating.
 * circuitMeasurements.sequence      publishCircuitMeasurements нумерует завершённые циклы.
 *                                   scan_OneWire запоминает номер в heatingScanSequence:
 *                                   проводным значениям после сканирования нужен новый цикл.
 * circulation.outSince              CirculationState::path обновляет отметку при смене
 *                                   насоса или маршрута. От неё заново идёт подготовка пути.
 *
 * StartResume сохраняет heatStopGeneration. Внутренний revokeHeating() при настройке
 * пути отзывает текущий ON, но сохраняет право завершить этот пуск.
 */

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
