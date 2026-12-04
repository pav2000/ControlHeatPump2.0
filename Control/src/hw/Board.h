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

#ifndef Control_Board_h
#define Control_Board_h

#include <stdint.h>

// Аварии ядра FreeRTOS (errorBlink: assert, нехватка памяти, переполнение стека, HardFault и т.п.): аварийный хук
// (vApplicationFaultHook, Board.cpp) выключает все реле и перезагружает контроллер. Счёт перезагрузок подряд - Boot_Decide (Watchdog.h).
// Уровень ноги, выключающий реле, - тот же, что ставят devRelay::initRelay и set_Relay(выкл).
// Флаги сборки передаются параметрами: заголовок не зависит от Config.h.
bool     Fault_RelayOffLevel(bool relay_invert, bool r4way_invert, bool is_r4way);

// ---- Состояние контроллера SPI0 ----
// SPI0 общий у W5500 (свой драйвер с DMA), SD (SdFat) и флеша (SerialFlash через библиотеку Arduino SPI); все трое используют канал 3
// и переписывают его регистры (режим MR целиком у SdFat и W5500, CSR3 у всех): SdFat на каждый блок, флеш на каждую операцию (паузу
// DLYBCT, которую добавляет ядро, гасит сразу), W5500 перед каждым обменом (spiNetSelect). Проверка ловит случай, когда чья-то
// настройка увела SPI0 с общей конфигурации.
#define SPI_ANOM_MASTER   0x01   // MR: не ведущий
#define SPI_ANOM_VARIABLE 0x02   // MR: переменный выбор периферии (PS=1), драйвер W5500 пишет TDR без номера канала
#define SPI_ANOM_CHANNEL  0x04   // MR: выбран не канал 3
#define SPI_ANOM_MODE     0x08   // CSR3: не режим 0 (CPOL=1 или NCPHA=0)
#define SPI_ANOM_BITS     0x10   // CSR3: не 8 бит
#define SPI_ANOM_SCBR     0x20   // CSR3: делитель вне 2...8 (тактовая выше 42 МГц или ниже 10 МГц)
#define SPI_ANOM_DLYBCT   0x40   // CSR3: пауза между байтами (DLYBCT != 0, так настраивает ядро Arduino) - передача в 2-3 раза медленнее
uint8_t Spi0_Check(uint32_t mr, uint32_t csr3);

// Итог проверки "та ли микросхема памяти стоит" - словами, для get_CONST1.
// Сама проверка живёт в Control.ino: она делается до инициализации журнала,
// то есть до того, как существует хоть что-то, кроме шины.
const char *i2c_mem_check_note(void);

class devRelay;

// Начальное состояние и опрос кнопки ON/OFF после загрузки.
void Panel_InitKey(bool releasedAtBoot);
void Panel_PollKey();
// Применяет команду автоматики к выбранному реле.
void relayAct(devRelay &r, uint8_t act);

#endif
