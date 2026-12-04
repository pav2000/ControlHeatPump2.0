/*
 * Copyright (c) 2016-2026 by Pavel Panfilov <firstlast2007@gmail.com>  telegram @pav20000
 * &                       by Vadim Kulakov vad7@yahoo.com, vad711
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

#include "Arduino.h"
#include "Constant.h"                       // Должен быть первым !!!! кое что берется в стандартных либах для настройки либ, Config.h входит в него

#include <WireSam.h>                        // Доработанная библиотека
#include <DS3232.h>                         // Работа с часами i2c - используются при выключении питания, модифицированная и исправленная
#include <extEEPROM.h>                      // Работа с eeprom и fram i2c библиотека доработана для DUE!!

#include <SPI.h>                            // SPI - стандартная
#include "SdFat.h"                          // SdFat - модифицированная
#include "FreeRTOS_ARM.h"                   // модифицированная
#include <rtc_clock.h>                      // работа со встроенными часами  Это основные часы!!!
#include <ModbusMaster.h>                   // Используется МОДИФИЦИРОВАННАЯ для омрона мх2 либа ModbusMaster https://github.com/4-20ma/ModbusMaster

// Глубоко переделанные библиотеки
#include <Ethernet.h>                       // Ethernet - модифицированная
#include <Dns.h>                            // DNS - модифицированная
#include <SerialFlash.h>                    // Либа по работе с spi флешом как диском

#include "src/hw/Hardware.h"
#include "src/core/HeatPump.h"
#include "src/core/Freon.h"
#include "src/hw/Nextion.h"
#include "src/net/Message.h"
#include "src/core/Profile.h"
#include "src/net/MQTT.h"
#include "src/log/Statistics.h"
#include "src/core/Watchdog.h"

#include "src/net/Network.h"
#include "src/hw/Clock.h"                   // транспорт и переключатели SPI
#include "src/core/Rtos.h"                  // обёртки FreeRTOS: _delay, SemaphoreTake/Give
#include "src/net/WebShared.h"              // объявление буферов веб-потоков (Socket[])

// ---------------------------------------------------------------------------
// Контроль раскладки сохраняемых в EEPROM структур.
//
// Формат сохранения позиционный: save()/load() пишут и читают структуры целиком
// через memcpy, а порядок и размеры полей и есть формат. Поэтому случайная
// правка поля (вставка, смена типа, перестановка) тихо ломает совместимость
// с уже сохранёнными настройками во всех работающих установках, и обнаружится
// это только у владельца ТН при загрузке настроек.
//
// Проверки ниже превращают такую правку в ошибку сборки. Если изменение
// раскладки сделано намеренно - обновите число здесь и заведите НОВЫЙ ТЕГ
// записи NTAG_*: в формате 150 раскладку означает тег, а не версия. Поднимать
// VER_SAVE для этого не нужно и не достаточно.
// ---------------------------------------------------------------------------
#define CHECK_SAVE_SIZE(t, n) static_assert(sizeof(t) == (n), \
    "Изменилась раскладка " #t ": формат EEPROM несовместим со старыми настройками. " \
    "Обновите размер здесь и заведите новый тег записи NTAG_*")

CHECK_SAVE_SIZE(type_SecurityHP, 164);
CHECK_SAVE_SIZE(type_settingHP,   38);
CHECK_SAVE_SIZE(type_boilerHP,    64);
CHECK_SAVE_SIZE(type_SaveON,      12);
CHECK_SAVE_SIZE(type_motoHour,    64);
CHECK_SAVE_SIZE(type_dataProfile,120);
// Расписание: 5 календарей. Новый тег не заводился осознанно:
// запись опознаётся по длине в заголовке, читаются обе (Scheduler::read_region).
CHECK_SAVE_SIZE(Scheduler_Data,  667);
// SchedulerCalc не видит Constant.h, биты режима у него свои
static_assert(SCHDLR_MODE_OFF == pOFF && SCHDLR_MODE_HEAT == pHEAT && SCHDLR_MODE_COOL == pCOOL, "SCHDLR_MODE_* разошлись с pOFF/pHEAT/pCOOL");

// Мютексы блокираторы железа
SemaphoreHandle_t xModbusSemaphore;                 // Семафор Modbus, инвертор запас на счетчик
SemaphoreHandle_t xWebThreadSemaphore;              // Семафор потоки вебсервера,  деление сетевой карты
SemaphoreHandle_t xI2CSemaphore;                    // Семафор шины I2C, часы, память, мастер OneWire
SemaphoreHandle_t xSPISemaphore;                    // Семафор шины SPI  сетевая карта, память. SD карта // пока не используется
uint16_t lastErrorFreeRtosCode;                     // код последней ошибки операционки нужен для отладки
uint32_t startSupcStatusReg;                        // Состояние при старте SUPC Supply Controller Status Register - проверяем что с питание


#if defined(W5500_ETHERNET_SHIELD)                  // Задание имени чипа для вывода сообщений
  const char nameWiznet[] ={"W5500"};
#elif defined(W5200_ETHERNET_SHIELD)
  const char nameWiznet[] ={"W5200"};
#else
  const char nameWiznet[] ={"W5100"};
#endif

// Глобальные переменные
EthernetServer server1(80);                         // сервер
EthernetUDP Udp;                                    // Для NTP сервера
EthernetClient ethClient(W5200_SOCK_SYS);           // для MQTT


#include <PubSubClient.h>                   // передаланная под многозадачность  http://knolleary.net
PubSubClient w5200_MQTT(ethClient);  	    // клиент MQTT

// I2C eeprom Размер в килобитах, число чипов, страница в байтах, адрес на шине, тип памяти:
extEEPROM eepromI2C(I2C_SIZE_EEPROM,I2C_MEMORY_TOTAL/I2C_SIZE_EEPROM,I2C_PAGE_EEPROM,I2C_ADR_EEPROM,I2C_FRAM_MEMORY);
RTC_clock rtcSAM3X8(XTAL);                                               // Внутренние часы, используется часовой кварц
DS3232  rtcI2C;                                                          // Часы 3231 на шине I2C
Journal  journal;                                                        // системный журнал, отдельно т.к. должен инициализоваться с начала старта
ControllerDiag Diag;                                                     // Счётчики состояния контроллера, объявлены в Diagnostics.h
HeatPumpTasks Tasks;                                                     // Хендлы задач ТН и семафор команд, объявлены в Rtos.h
HeatPump HP;                                                             // Класс тепловой насос (в конструкторе плохо проходит инициализация пинов????)
devModbus Modbus;                                                        // Класс Modbus - управление инвертором
SdFat card;                                                              // Карта памяти
#ifdef NEXTION   
Nextion myNextion;                                                     // Дисплей
#endif

// Use the Arduino core to set-up the unused USART2 on Serial4 (without serial events)

// Структура для хранения одного сокета, нужна для организации многопотоковой обработки
// Флаги потока перенесены в WebShared.h, к самой структуре.

// Буферы веб-потоков. Структура объявлена в WebShared.h.
type_socketData Socket[W5200_THREAD];   // Требует много памяти 4*W5200_MAX_LEN*W5200_THREAD=24 кб

// Счётчик статистики времени выполнения, используемый FreeRTOS.
volatile unsigned long ulHighFrequencyTimerTicks;

// _delay перенесён в Rtos.h

// Захват семафора. До старта шедулера возвращает pdTRUE без захвата:
// задачи ещё не работают, конкуренции нет.
//
// Захват блокирующий: задача спит в очереди семафора и будет разбужена ядром
// (а не опрашивает его через vTaskDelay(1): это стоило пробуждения на каждую
// попытку, превращало порядок захвата в гонку и делало xBlockTime счётчиком
// попыток). Таймауты на местах вызова заданы в тиках; при тике в 1 мс число
// тиков совпадает с числом миллисекунд.
BaseType_t SemaphoreTake(QueueHandle_t xSemaphore, TickType_t xBlockTime)
{
	BaseType_t st = xTaskGetSchedulerState();
	if(st == taskSCHEDULER_NOT_STARTED) return pdTRUE;                  // старт: задач ещё нет, конкуренции нет
	if(st == taskSCHEDULER_SUSPENDED) { Diag.num_semSuspended++; return pdFALSE; }   // замок при остановленном планировщике не берётся
	return xSemaphoreTake(xSemaphore, xBlockTime);
}

// Освободить семафор с проверкой, что шедуллер работает
// SemaphoreGive перенесён в Rtos.h

// Остановить шедулер задач, возврат 1, если получилось
uint8_t TaskSuspendAll(void) {
	if(xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
		vTaskSuspendAll(); // запрет других задач
		return 1;
	}
	return 0;
}

// Цикл Arduino пуст: управление после setup передано планировщику FreeRTOS.
// Аргументов и результата нет.
void loop() {}
