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

/*
 * Сетевой транспорт: то, чем пользуются остальные модули.
 *
 * Функции определены в Network.cpp. Переключатели SPI always_inline: из отдельного
 * модуля их иначе нельзя было бы позвать, компоновщик не нашёл бы тела. Поэтому они
 * здесь целиком, как в GpioDirect.h: тело видно каждому, кто включил заголовок, и
 * инлайн сохраняется.
 *
 * Шину SPI делят три устройства - W5500, SD-карта и flash, - и переключение
 * между ними делается вручную перед каждым обращением.
 */
#ifndef Network_h
#define Network_h

#include "../../Constant.h"
#include "../hw/GpioDirect.h"
#include "mini-printf.h"   // MINI_PRINTF_FMT - проверка форматов компилятором
#include <utility/NetLayout.h>      // NL_MODE_*, раскладка буферов сокетов
// Если mini-printf.h взят из копии БЕЗ этого макроса (например из sketchbook,
// который не выровняли), собираем без проверки форматов - но собираем. Иначе
// IDE выдаёт три десятка ошибок на ровном месте, что уже случилось.
// Полная проверка включается, когда копии библиотеки совпадают; tools/build.sh
// предупреждает о расхождении, но IDE его не запускает.
#ifndef MINI_PRINTF_FMT
#define MINI_PRINTF_FMT(n, m)
#endif
#include <Ethernet.h>

// Транспорт. Определены в Network.cpp.
// UDP-сокет для NTP. Определён в Control.ino.
extern EthernetUDP Udp;
// Слушающий сокет веб-сервера. Создан в Control.ino.
extern EthernetServer server1;

// Имя микросхемы сети, зависит от конфигурации. Определено в Control.ino;
// объявление обязано быть видно ДО определения, иначе const на уровне
// пространства имён даст внутреннее связывание и модули его не увидят.
extern const char nameWiznet[];

uint16_t sendPacketRTOS(uint8_t thread, const uint8_t *buf, uint16_t len);
void netApplyRtr();             // записать в чип таймаут повтора пакета (net.rtr) и число повторов; замок сети держит вызывающий
extern uint8_t netLayoutMode;   // действующая раскладка буферов сокетов (NetLayout.h), меняется только в initW5500 при закрытых сокетах; читается без замка
uint16_t sendConstRTOS(uint8_t thread, const char *buf);
uint16_t sendBufferRTOS(uint8_t thread, const uint8_t *buf, uint16_t len);
uint16_t sendPrintfRTOS(uint8_t thread, const char *format, ...) MINI_PRINTF_FMT(2, 3);
void     beginWeb(uint16_t port);         // поднять слушающий сокет веб-сервера
struct ApiOut;
void     socketInfoApi(ApiOut *o);        // то же JSON-массивом для /api (sys.sockets)
boolean  initW5500(boolean flag);
void     setW5500PingBlocked(boolean f);            // разрешить/запретить ответ на ping
boolean  linkStatusWiznet(boolean show);
// Четыре октета IPv4 в рабочих настройках и записи EEPROM.
struct SavedIPv4 {
	uint8_t octets[4]; // Октеты в сетевом порядке.

	// Копирует октеты библиотечного адреса и возвращает поле настроек.
	SavedIPv4 &operator=(const IPAddress &ip)
	{
		for(uint8_t i = 0; i < sizeof(octets); ++i) octets[i] = ip[i];
		return *this;
	}

	// Создаёт библиотечный адрес из сохранённых октетов.
	operator IPAddress() const { return IPAddress(octets); }

	// Сравнивает сохранённый адрес с библиотечным.
	bool operator==(const IPAddress &ip) const { return IPAddress(octets) == ip; }
};
static_assert(sizeof(SavedIPv4) == 4, "раскладка IPv4 в настройках");

uint8_t  check_address(char *adr, IPAddress &ip);
uint8_t  check_address(char *adr, SavedIPv4 &ip);

// Преобразования IP-адресов. Определены в Network.cpp; печать идёт в общий
// буфер _buf из Util.h, поэтому те же правила замка.
IPAddress BytesToIPAddress(uint8_t *ip);
boolean   parseIPAddress(const char *str, char sep, IPAddress &ip);
char     *IPAddress2String(const IPAddress &ip);
void     ShowSockRegisters(uint8_t s);
void     checkSockStatus();               // сторож зависших сокетов, зовётся из Control.ino
// ---- Сторож сетевого чипа (решения NetChip_* находятся в Network.cpp) ----
enum class NetworkResetCause : uint8_t { Settings, Timer, Power, Ping };
void requestNetChipReset(NetworkResetCause cause); // Публикует запрос для Web0.
bool serviceNetChipReset();                      // Выполняет готовый запрос из Web0.
boolean  netChipReinit(boolean verbose, const char *reason);
boolean  netChipReinitLocked(boolean verbose, const char *reason); // Замок сети принадлежит вызывающему
void     netChipBaseline();               // снимок регистров после успешной инициализации; замок сети держит вызывающий
#define NETCHIP_TEST_S     10     // период самотеста, секунд
bool     netChipSelfTest();               // самотест чипа из vWeb0 раз в NETCHIP_TEST_S секунд; true - чип сброшен
void     netChipPingFailed();             // ping внешнего хоста не прошёл: подтверждённая неисправность
boolean  pingServer();                    // проверка связи пингом, там же

// ---- SPI: общая шина ----
// На шине SPI0 три ведомых: W5500 (CS пин 10), SD-карта (пин 4), флеш (пин 52). Обмен идёт через Libraries/SpiBus: драйвер
// каждого устройства сам выбирает его на время обмена (spiBusSelect - настройка канала и CS вниз) и отпускает после.
// spiBusDeselectAll() в местах вызова - прежние SPI_switchW5200/SD/Flash/AllOFF: поднять все CS перед работой с устройством.
// Устройство выбирает только его драйвер, в момент обмена, под замком: ручное LOW оставалось висеть, пока отдавался замок
// сети, и другой поток работал с флешем при выбранном W5500 (байты чужой команды шли в чип как кадр SPI).
#include <SpiBus.h>

#endif
