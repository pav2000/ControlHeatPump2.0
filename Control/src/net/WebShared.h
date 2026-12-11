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

// Общее для файлов веб-слоя: WebServer.cpp (транспорт, отдача файлов, POST)
// и WebApiGet.cpp (разбор ajax-запросов): объявления, видимые обеим единицам трансляции.
#ifndef WebShared_h
#define WebShared_h

#include "../../Constant.h"
#include "SdFat.h"   // SdFile и fname_t: заголовок обязан быть самодостаточным
#include "../util/Util.h"   // SpiReadStat (spiTestRun)

// Точки входа FreeRTOS для главного и дополнительных веб-потоков.
void vWeb0(void *);
void vWebWorker(void *arg);

// Разделитель записей в ответе ajax
#define ADD_WEBDELIM(str) strcat(str, WEBDELIM)

// Буферы веб-потоков. Объявление здесь, а не в Control.ino: структура
// нужна не только веб-слою - Journal, Statistics, Profile, MQTT и Message
// одалживают outBuf как рабочий буфер, чтобы не держать свой (об этом прямо
// написано в MQTT.h и Message.h). Сам массив создаётся в Control.ino.
// Флаги поля flags структуры ниже.
#define fABORT_SOCK   0                     // флаг прекращения передачи (произошел сброс сети)
#define fLOCK_LOST    2                     // замок xWebThreadSemaphore потерян (повторный захват не удался): шину и сокет трогать и замок отдавать нельзя
#define fUser         1                     // Признак идентификации как обычный пользователь (нужно подменить файл меню)

struct type_socketData
  {
    EthernetClient client;                  // Клиент для работы с потоком
    byte inBuf[W5200_MAX_LEN + 1];          // буфер для работы с w5200 (входной запрос); +1 байт под терминатор за полным пакетом
    char *inPtr;                            // указатель в входном буфере с именем файла или запросом (копирование не делаем)
    char outBuf[3*W5200_MAX_LEN];           // буфер для формирования ответа на запрос и чтение с карты
    int8_t sock;                            // сокет потока -1 свободный сокет
    uint8_t flags;                          // Флаги состояния потока
    uint16_t http_req_type;                 // Тип запроса
  };
extern type_socketData Socket[W5200_THREAD];
// Увеличивается при переинициализации W5500. Поток, который отпустил сетевой
// замок на ожидание, обязан проверить поколение перед продолжением работы.
extern volatile uint32_t networkGeneration;
// Метрики веб-сервера (F5). Меняются и читаются под замком сети; читает их sys.webstat, обнуляет reset.webstat.
struct WebStat {
	StatAcc  req;           // запрос целиком: от выбора клиента до закрытия сокета, мкс (включая ожидание замка при отдаче данных)
	StatAcc  stop;          // закрытие соединения (closeSocketRTOS), мкс: целиком, замок на ожидании отдаётся
	StatAcc  lockWait;      // ожидание замка сети в начале web_server, мкс (все вызовы, в том числе пустые опросы)
	StatAcc  fileRead;      // чтение очередного куска файла морды (SPI Flash или SD), мкс: поток держит замок сети и занимает шину
	StatAcc  spaceWait;     // ожидание места в буфере передачи в sendPacketRTOS, мкс: здесь уходит RTT (ACK клиента), замок отдаётся
	StatAcc  sendOk;        // от Sock_SEND до SEND_OK, мкс: замок держится, в норме доли миллисекунды
	StatAcc  sockReq[8];    // по сокетам: запросов и время обслуживания каждого, мкс (видно, достаётся ли быстрому сокету 0 большая доля работы)
	uint32_t sockBytes[8];  // по сокетам: отправлено байт
	StatAcc  fileSend;      // отправка этого куска в сеть (sendBufferRTOS), мкс: в ней замок отдаётся на время ожидания места (ACK клиента), под замком остаётся только SEND_OK
	uint32_t lockFail;      // замок не получен за W5200_TIME_WAIT
	uint32_t slowStop;      // stop() дольше 100 мс
	SockStat sock;          // состояния сокетов, выборка раз в WEBSTAT_PERIOD_MS
};
extern WebStat webStat;
#define WEBSTAT_PERIOD_MS 10

// Определены в WebServer.cpp
extern SdFile     wFile;
extern fname_t    wfname;
extern const char *noteRemarkTest[];

uint8_t sensorIpRequest(uint8_t thread, int8_t sock);   // удалённые датчики IP: узкий путь, 1 - запрос обработан (WebApiGet.cpp)
uint8_t api_dispatch(uint8_t thread);   // новый API (/api/...), определён в WebApiGet.cpp; 0 - не удалось отправить ответ

// Транспорт и разбор запроса. Определены в WebServer.cpp.
void          web_server(uint8_t thread);
uint16_t      GetRequestedHttpResource(uint8_t thread);
TYPE_RET_POST parserPOST(uint8_t thread, uint16_t size);
bool          webUploadBusy(bool includeStale = true); // includeStale=false требует замка веб-потока
void          readFileSD(char *filename, uint8_t thread);
// Тест носителей и шины SPI (вкладка «SPI&Web», действие spi.test; TEST.SPI - то же в журнал). Зовётся из веб-потока под замком сети.
// buf/chunk - рабочий буфер для чтения файлов (порция read()).
struct SpiTest { SpiReadStat flash, sd; uint32_t reg8_ns, reg16_ns, open_us, read16_ns; };
void          spiTestRun(SpiTest *t, uint8_t *buf, uint16_t chunk);

// Значение ключа реестра текстом (api_text), дописывается в конец buf - всего не больше cap байт: settings.txt, state.txt,
// письмо о состоянии читают параметры через реестр, а не через прежние строковые get_param*. Ключ = sect + '.' + name
// строчными (name - строка STRCONST, как в таблицах реестра). Права не проверяются. Определена в WebApiGet.cpp.
void     api_text_cat(char *buf, uint16_t cap, const char *sect, const char *name);

// Размер рабочего буфера одной строки отчёта, включая завершающий ноль.
constexpr unsigned STATE_REPORT_LINE_SIZE = 256;

// Формирует отчёт из текущих значений HP с помощью рабочего буфера STATE_REPORT_LINE_SIZE.
// Передаёт строки без CRLF функции write с её контекстом, возвращает false при отказе приёмника.
bool writeStateReport(char *buffer, bool (*write)(void *, const char *), void *context);

// Генерируемые файлы и выгрузки. Определены в WebFiles.cpp.
void     get_txtState(uint8_t thread);
void     get_txtJournal(uint8_t thread);
void     get_txtSettings(uint8_t thread);
void     get_csvChart(uint8_t thread);
void     get_datTest(uint8_t thread);
int16_t  get_indexNoSD(uint8_t thread);
bool     get_binSettings(uint8_t thread);
bool     get_binEEPROM(uint8_t thread);

// Наблюдатель задач, отчёт для веб-морды. Определены в Control.ino.
// Watchdog_StatWeb размера буфера не спрашивает, см. комментарий в Constant.h.
void        Watchdog_StatWeb(char *buf, uint8_t clear);
const char *Watchdog_Worst(uint16_t *percent_out);

#endif
