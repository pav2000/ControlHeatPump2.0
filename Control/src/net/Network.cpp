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

#include <Dns.h>

#include "../hw/Board.h"
#include "Network.h"      // объявления этого модуля: транспорт, server1, Udp
#include "../core/HeatPump.h"     // HP - настройки сети и флаги
#include "WebShared.h"    // Socket[], fABORT_SOCK
#include "../core/Rtos.h"         // _delay, SemaphoreTake/Give
#include "../util/Util.h"         // _itoa, m_snprintf



#include "../../Constant.h"                       // Вся конфигурация и константы проекта Должен быть первым !!!!
#include "utility/w5100.h"
#include "utility/socket.h"
#include <SpiBus.h>            // счётчики таймаутов DMA общей шины SPI
#include <ICMPPing.h>
// ICMPPing.h заканчивается непарным "#pragma pack(1)" - без восстановления.
// Всё, что объявлено ПОСЛЕ него в этой единице трансляции, пакуется, и
// структуры получают раскладку, отличную от остальных файлов. Снимаем здесь,
// чтобы не зависеть от того, какая копия библиотеки подхватится сборкой.
#pragma pack()
// ---------------------------------------------------------------------------
// Работа с W5200 c поддержкой многопоточности и Free RTOS
// по возможности работаем через сокеты
// ---------------------------------------------------------------------------
static uint16_t connectPort[MAX_SOCK_NUM];          // порт клиента на сокете при прошлой проверке: смена порта = новое соединение
static unsigned long connectTime[MAX_SOCK_NUM];    // время соединения сокета, здесь по всем сокетам (и служебному)
#define W5200_LINK        0x20                     // МАСКА регистра PHYSTATUS(W5200 PHY status Register) при котором считается что связь есть
#define W5500_LINK        0x01                     // МАСКА регистра PHYCFGR  (W5500 PHY Configuration Register) [R/W] [0x002E] при котором считается что связь есть
#define W5500_SPEED       0x02                     // МАСКА регистра PHYCFGR  (W5500 PHY Configuration Register) [R/W] [0x002E] определяется скорость Speed Status
#define W5500_DUPLEX      0x04                     // МАСКА регистра PHYCFGR  (W5500 PHY Configuration Register) [R/W] [0x002E] определяется дуплекс Duplex Status

// Переключатели SPI перенесены в Network.h: они always_inline, и из
// отдельной единицы трансляции их иначе не позвать - тела не видно.

// ---- Функции для первоначальной настройки сетевого чипа ----
// Получить номер версии сетевого чипа
uint8_t W5200VERSIONR()
{
	// SEM-BORROW: xWebThreadSemaphore - обращение к чипу под замком сети, который держит вызывающий
  #if defined(W5100_ETHERNET_SHIELD)
    return 51;                    // В чипе w5100 нет номера версии по этому делаем условно 51
  #else
    return W5100.readVERSIONR();  // Для w5200 и 5500
  #endif
}
// Проверить состояние сетевого чипа без сброса! (бит LINK)
// show - нужен вывод в консоль или нет, возврат true- связь есть
boolean linkStatusWiznet(boolean show)
{
	// SEM-BORROW: xWebThreadSemaphore - обращение к чипу под замком сети, который держит вызывающий
#if defined(W5500_ETHERNET_SHIELD) // Задание имени чипа для вывода сообщений
	uint8_t st = W5100.readPHYCFGR();
	if(show){
		if(DBG_ON(DBG_PHY)) {
			if(st & W5500_SPEED) journal.jprintf(" Speed Status: 100Mpbs\n"); else journal.jprintf(" Speed Status: 10Mpbs\n");
			if(st & W5500_DUPLEX) journal.jprintf(" Duplex Status: Full\n"); else journal.jprintf(" Duplex Status: Half\n");
			journal.jprintf(" Register PHYCFGR: 0x%02X\n", st);
		} else journal.jprintf(" %s%c[%02X] ", st & W5500_SPEED ? "100" : "10", st & W5500_DUPLEX ? 'F' : 'H', st);
	}
	if(st & W5500_LINK) return true;
	else return false;
#elif defined(W5200_ETHERNET_SHIELD)
	if (W5100.readPHYSTATUS()&W5200_LINK) return true; else return false;
#else // w5100
	return true;
#endif
}

// Сброс чипа и проверка на соединение, делается несколько попыток (бит LINK)
// show - нужен вывод в консоль или нет, возврат true- связь есть
boolean resetWiznet(boolean show)
{
	// SEM-BORROW: xWebThreadSemaphore - обращение к чипу под замком сети, который держит вызывающий
    uint8_t i;
    uint16_t t;
    for (i = 0; i <  W5200_NUM_LINK; i++)  // делается несколько попыток связи до появления LINK с задержкой
    { 
     Watchdog_AliveHere();
#ifdef PIN_ETH_RES
     digitalWriteDirect(PIN_ETH_RES, LOW); // Аппаратный сброс чипа (если он завис вдруг это помогает)
     _delay(5);
     digitalWriteDirect(PIN_ETH_RES, HIGH);
#endif
     W5100.init();                                                                                                 // Программная инициализация чипа (программный сброс и программирование)
     for (t = 0; t <  W5200_TIME_LINK; t=t+50)                                                                     // Ожидание установления связи но не более W5200_TIME_LINK мсек
       {
       _delay(50);                                                                                                 
       if (linkStatusWiznet(false)) { if(show)journal.jprintf(" %s: link OK (time %d mc)\n",(char*)__FUNCTION__, t);return true;}  // link есть, едим дальше
       }
     if (show) journal.jprintf(" %s: no link\n",(char*)__FUNCTION__);   
    }
  return false;                                                                                                     // линка нет
}
// Таймаут повтора пакета и число повторов в чип (настройка net.rtr). Регистры общие на все сокеты и пишутся на ходу, без сброса чипа и сокетов.
void netApplyRtr()
{
	// SEM-BORROW: xWebThreadSemaphore - обращение к чипу под замком сети, который держит вызывающий
	const uint16_t ms = HP.get_netRtr();
	W5100.writeRTR(Rtr_Reg(ms));
	W5100.writeRCR(Rtr_Rcr(ms));
}

uint8_t netLayoutMode = NL_MODE_OLD;   // действующая раскладка буферов сокетов; в аварийном режиме сети (safeNetwork) всегда прежняя
static bool netLinkLost = false;       // потеря линка уже показана событием, ждём восстановления

// Настраивает чип и сокеты. При переинициализации итог пишет вызывающий.
static boolean initNetwork(boolean verbose, bool recovery)
{
	// SEM-BORROW: xWebThreadSemaphore - обращение к чипу под замком сети, который держит вызывающий
	uint8_t i;
	boolean EthernetOK = true;   // флаг успешности инициализации
#ifdef PIN_ETH_INT
	pinMode(PIN_ETH_INT, INPUT);
#endif
#ifdef PIN_ETH_RES
	pinMode(PIN_ETH_RES, OUTPUT);
#endif
	netLayoutMode = (HP.safeNetwork || !HP.get_SockFast()) ? NL_MODE_OLD : NL_MODE_FAST0;
	W5100.setLayoutMode(netLayoutMode);            // раскладка запоминается, в чип её пишет init() после каждого сброса
	if(verbose) journal.jprintf("Network setup:\n");
	if(!resetWiznet(false)) {
		if(!recovery) {
			netLinkLost = true;
			journal.event(Journal::Stamp::Time, "NET", "LINK",
			              "%s: нет Ethernet-связи, проверьте кабель", nameWiznet);
		}
		return false;
	}
	if(verbose && DBG_ON(DBG_PHY)) linkStatusWiznet(true);

	if(verbose)  // 2. Печать настроек соответствия либы и чипа (правильная настройка либы)
	{
#ifdef DEMO
		journal.jprintf(" DEMO mode!");
#endif
#if defined(W5500_ETHERNET_SHIELD)
		const uint8_t expectedVersion = 0x04;
#elif defined(W5200_ETHERNET_SHIELD)
		const uint8_t expectedVersion = 0x03;
#else
		const uint8_t expectedVersion = 0x51;
#endif
		const uint8_t version = W5200VERSIONR();
		if(version != expectedVersion) {
			char reason[80];
			m_snprintf(reason, sizeof(reason), "версия чипа 0x%02X, ожидалась 0x%02X", version, expectedVersion);
			if(recovery) {
				if(DBG_ON(DBG_PHY)) journal.jprintf_time("Ethernet: %s\n", reason);
			} else HP.log_Event("NET", nameWiznet, reason);
			return false;
		}
		if(DBG_ON(DBG_PHY)) journal.jprintf(" Network library setting: %s, ID chip: 0x%x\n", nameWiznet, version);
	}

	//  3. Подготовить структура для потоков
	for(i = 0; i < W5200_THREAD; i++) {
		Socket[i].flags = 0x00;
		Socket[i].sock = -1;
		memset((char*) Socket[i].inBuf, 0x00, sizeof(Socket[i].inBuf));
		memset((char*) Socket[i].outBuf, 0x00, sizeof(Socket[i].outBuf));
	}

	// 4. Инициализация сетевого адаптера, установка сетевых настроек
	Watchdog_AliveHere();                          // Сбросить вачдог  DHCP при отключенном кабеле - большой таймаут
#ifdef DEMO
	Ethernet.begin((uint8_t*)defaultMAC,(IPAddress)defaultIP,(IPAddress)defaultSDNS,(IPAddress)defaultGateway,(IPAddress)defaultSubnet); // Инициализация сетевого адаптера  в демо режиме КОНСТАНТЫ
	if (IPAddress(defaultIP)!=Ethernet.localIP()) EthernetOK=false; else beginWeb(defaultPort);
#else
	if(HP.safeNetwork) {
		Ethernet.begin((uint8_t*) defaultMAC, (IPAddress) defaultIP, (IPAddress) defaultSDNS,
				(IPAddress) defaultGateway, (IPAddress) defaultSubnet); // Инициализация сетевого адаптера  в режиме safeNetwork = КОНСТАНТЫ
		if(IPAddress(defaultIP) != Ethernet.localIP()) EthernetOK = false;
		else {
			beginWeb(defaultPort);
			journal.jprintf(" Set mode safeNetwork!\n");
		}
	} else {
		if(HP.get_DHCP()) // Работаем по DHCP
		{
			journal.jprintf(" Try DHCP: ");
			Watchdog_AliveHere();
			if(Ethernet.begin((uint8_t*) HP.get_mac()) == 0) {
				journal.jprintf("Failed!\n");
				goto x_TryStaticIP;
			} else {
				journal.jprintf("OK\n");
				HP.set_ip(Ethernet.localIP());       // Получили удачно DHCP адрес - сохраняем в сетевые настройки
				HP.set_subnet(Ethernet.subnetMask());
				HP.set_sdns(Ethernet.dnsServerIP());
				HP.set_gateway(Ethernet.gatewayIP());
				beginWeb(HP.get_port());              // при DHCP порт тоже из настроек: раньше сокеты открывались лениво на 80
			}
		} else {
x_TryStaticIP:
			Watchdog_AliveHere();
			Ethernet.begin((uint8_t*) HP.get_mac(), (IPAddress) HP.get_ip(), (IPAddress) HP.get_sdns(),
					(IPAddress) HP.get_gateway(), (IPAddress) HP.get_subnet()); // Статика
			if(HP.get_ip() != Ethernet.localIP()) EthernetOK = false;
			else beginWeb(HP.get_port());
		}
	}
#endif

	pingW5200(HP.get_NoPing());  // Установка пинга флага разрешения пинга
	netApplyRtr();               // таймаут и число повторов (настройка RTR, по умолчанию 400 мс и 4 повтора)

	if(!EthernetOK) {
		if(!recovery) HP.log_Event("NET", nameWiznet, "чип не подтвердил установку IP-адреса");
		return false;
	}

	const bool verbosePhy = DBG_ON(DBG_PHY);
	if(verbose) {
		IPAddress ip = Ethernet.localIP(), subnet = Ethernet.subnetMask();
		IPAddress dns = Ethernet.dnsServerIP(), gateway = Ethernet.gatewayIP();
		if(verbosePhy) {
			journal.jprintf(" DHCP use: %s\n", HP.get_DHCP() ? "YES" : "NO");
			journal.jprintf(" IP: %s\n", IPAddress2String(ip));
			journal.jprintf(" Subnet: %s\n", IPAddress2String(subnet));
			journal.jprintf(" DNS: %s\n", IPAddress2String(dns));
			journal.jprintf(" Gateway: %s\n", IPAddress2String(gateway));
		} else {
			journal.jprintf("%s%s/%d ", HP.get_DHCP() ? "DHCP " : "", IPAddress2String(ip), calc_bits_in_mask(subnet));
			journal.jprintf("G:%s ", IPAddress2String(gateway));
			journal.jprintf("DNS:%s\n", IPAddress2String(dns));
		}
	}
	netChipBaseline(); // Снимок регистров для самотеста после beginWeb и pingW5200.
	return true;
}
// Первичная инициализация при загрузке. Восстановление идёт через netChipReinit.
boolean initW5200(boolean verbose)
{
	return initNetwork(verbose, false);
}

// ---- DNS ----
// Используется системный сокет!! W5200_SOCK_SYS
// Определить IP адрес через DNS, если на входе не IP адрес.
// Переменная adr - должна быть расположена в ОЗУ!
// При не удаче возвращается 0, при удаче: 1 - IP на входе (были цифры, DNS не нужен), 2 - был запрос к DNS и адрес получен
// Разрешает adr через существующий сетевой путь.
// Копирует результат в четырёхбайтовый адрес настроек и возвращает статус.
uint8_t check_address(char *adr, SavedIPv4 &saved)
{
	IPAddress ip = saved;
	const uint8_t result = check_address(adr, ip);
	saved = ip;
	return result;
}

uint8_t check_address(char *adr, IPAddress &ip)
{
	// Задача определить  IP адрес. Если на входе был также IP то он и возвращается,
	IPAddress tempIP(0, 0, 0, 0);
	DNSClient dns;
	int8_t ret = 0;
	// 1. Попытка преобразовать строку в IP (цифры, нам повезло DNS не нужен)
	if(parseIPAddress(adr, '.', tempIP)) {
		ip = tempIP;
		return 1;
	} // Удачно выходим
	// 2. Это буквы, нужен dns
	dns.begin(Ethernet.dnsServerIP());    // только запоминаем dnsServerIP ничего больше не делаем с сокетом
	ret = dns.getHostByName(adr, tempIP, W5200_SOCK_SYS); // adr должен быть в ОЗУ!
	if(ret == 1) { // Адрес получен
		if(xTaskGetSchedulerState() != taskSCHEDULER_RUNNING)
			journal.jprintf(" Resolved %s using %s as %d.%d.%d.%d\n", adr, dns.get_protocol() ? "TCP" : "UDP", tempIP[0], tempIP[1], tempIP[2], tempIP[3]);
		ip = tempIP;
		return 2;
	} else {
		if(DBG_ON(DBG_WFULL) || xTaskGetSchedulerState() != taskSCHEDULER_RUNNING)
			journal.jprintf(" DNS lookup %s using %s failed! Code: %d\n", adr, dns.get_protocol() ? "TCP" : "UDP", ret);
		ip = tempIP;
		return 0;
	}
}
// ---- Вывести состояние регистров сокета ----
void ShowSockRegisters(uint8_t s)
{
	// SEM-BORROW: xWebThreadSemaphore - обращение к чипу под замком сети, который держит вызывающий
 journal.jprintf("#%d", s); // номер сокета
 journal.jprintf(" MR:%02x",W5100.readSnMR(s)); 
 journal.jprintf(" CR:%02x",W5100.readSnCR(s)); 
 journal.jprintf(" IR:%02x",W5100.readSnIR(s)); 
 journal.jprintf(" SR:%02x",W5100.readSnSR(s)); 
 journal.jprintf(" PORT:%04x",W5100.readSnPORT(s)); 
 journal.jprintf(" DPORT:%04x",W5100.readSnDPORT(s));  
 #if defined(W5500_ETHERNET_SHIELD)  
 journal.jprintf(" TOS:%02x",W5100.readSnTOS(s));
 journal.jprintf(" TTL:%02x",W5100.readSnTTL(s));
 #endif
 journal.jprintf(" "); 
 
}


// Те же сведения для веб-API: JSON-массив строк {n, c: код статуса, s: имя, h: сноска 0..2, m: MAC, ip, p: порт}.
// Сноска h: 1 - переходное состояние сокета, 2 - кандидат на сброс (как <sup> в прежней строке).
struct SockState { uint8_t code; const char *name; uint8_t hint; };
static const SockState sockStates[] = {
	{ 0x00, "CLOSED", 0 }, { 0x01, "ARP", 1 }, { 0x13, "INIT", 0 }, { 0x14, "LISTEN", 0 }, { 0x15, "SYNSENT", 1 }, { 0x16, "SYNRECV", 1 },
	{ 0x17, "ESTABLISHED", 2 }, { 0x18, "FIN_WAIT", 1 }, { 0x1a, "CLOSING", 1 }, { 0x1b, "TIME_WAIT", 1 }, { 0x1c, "CLOSE_WAIT", 2 },
	{ 0x1d, "LAST_ACK", 1 }, { 0x22, "UDP", 0 }, { 0x32, "IPRAW", 0 }, { 0x42, "MACRAW", 0 }, { 0x5f, "PPPOE", 0 } };
void socketInfoApi(ApiOut *o)
{
	// SEM-BORROW: xWebThreadSemaphore - обращение к чипу под замком сети, который держит вызывающий
	api_putc(o, '[');
	for(int i = 0; i < MAX_SOCK_NUM; i++) {
		uint8_t s = W5100.readSnSR(i), dmac[6], dip[4], k;
		const char *name = "unknow state"; uint8_t hint = 0;
		for(k = 0; k < sizeof(sockStates) / sizeof(sockStates[0]); k++) if(sockStates[k].code == s) { name = sockStates[k].name; hint = sockStates[k].hint; break; }
		W5100.readSnDHAR(i, dmac);
		W5100.readSnDIPR(i, dip);
		if(i) api_putc(o, ',');
		api_put(o, "{\"n\":"); api_put_int(o, i);
		api_put(o, ",\"c\":"); api_put_str(o, byteToHex(s));
		api_put(o, ",\"s\":"); api_put_str(o, name);
		api_put(o, ",\"h\":"); api_put_int(o, hint);
		api_put(o, ",\"m\":"); api_put_str(o, MAC2String(dmac));
		api_put(o, ",\"ip\":\""); for(k = 0; k < 4; k++) { api_put_int(o, dip[k]); if(k < 3) api_putc(o, '.'); }
		api_put(o, "\",\"p\":"); api_put_int(o, W5100.readSnDPORT(i));
		api_putc(o, '}');
	}
	api_putc(o, ']');
}
// ---- Сторож сетевого чипа ----
// ---- Сторож сетевого чипа W5500 ----
// Чип дважды замолкал (ping и ARP не отвечали) при живом PHY: светодиоды линка мигали, а проверка «бит LINK раз в минуту» ничего не
// видела. Теперь раз в NETCHIP_TEST_S секунд читаются регистры чипа и сверяются со снимком, снятым сразу после успешной инициализации
// (initW5200). Расхождение - сброс и инициализация заново. Решения - чистые функции, проверяются на хосте (tests/test_errorcodes.cpp).
struct NetChipRegs {
	uint8_t version;      // VERSIONR: у W5500 всегда 4; 0x00/0xFF - чип не отвечает или шина мусорит
	uint8_t mode;         // MR
	uint8_t phy;          // PHYCFGR, бит 0 - линк
	uint8_t mac[6];       // SHAR
	uint8_t ip[4];        // SIPR
	uint8_t gw[4];        // GAR
	uint8_t mask[4];      // SUBR
};
enum NETCHIP_FAULT : uint8_t {
	NCF_NONE = 0, // Отклонения отсутствуют.
	NCF_VERSION,          // версия не та: чип не отвечает или чтение испорчено
	NCF_MODE,             // регистр режима изменился
	NCF_MAC,              // MAC не тот
	NCF_IP,               // IP не тот (в том числе 0.0.0.0 после сброса чипа в значения по умолчанию)
	NCF_GATEWAY, // Изменился адрес шлюза.
	NCF_MASK, // Изменилась маска подсети.
	NCF_LINK,             // нет линка (кабель)
	NCF_NOINIT,           // чип ещё ни разу не был успешно инициализирован (снимка нет)
	NCF_PING              // не прошёл ping внешнего хоста (4 попытки подряд уже были): подтверждён сразу
};
#define NETCHIP_FAILS      2      // расхождений подряд до сброса (кроме NCF_PING)
#define NETCHIP_MIN_GAP_S  30     // не чаще одного сброса за это время
#define NETCHIP_MANY       5      // столько сбросов за NETCHIP_WINDOW_S - «много»: однократное уведомление, пауза растёт
#define NETCHIP_SLOW_GAP_S 300    // пауза между сбросами, когда их «много»
#define NETCHIP_WINDOW_S   3600 // Окно подсчёта восстановлений, с.
// Состояние наблюдения за серией сбоев и восстановлений W5500.
struct NetChipWatch {
	uint8_t  fails;           // расхождений подряд
	uint8_t  recoveries;      // сбросов в текущем окне
	bool     warned;          // уведомление в этом окне уже было
	bool     ever;            // сброс уже был
	uint32_t last_recover_s;  // момент последнего сброса
	uint32_t window_start_s;  // начало окна подсчёта сбросов
};
enum NETCHIP_ACTION : uint8_t {
	NCA_NONE,          // Восстановление пока не требуется.
	NCA_RECOVER,       // Переинициализировать чип.
	NCA_RECOVER_NOTIFY // Переинициализировать чип и предупредить о серии отказов.
};
// Сбрасывает счётчики и отметки наблюдателя w.
// Значение не возвращает, регистры W5500 не меняет.
static inline void NetChip_Init(NetChipWatch *w) { w->fails = 0; w->recoveries = 0; w->warned = false; w->ever = false; w->last_recover_s = 0; w->window_start_s = 0; }

// Сравнивает полученные регистры got со снимком base. Возвращает первую обнаруженную причину или NCF_NONE.
static NETCHIP_FAULT NetChip_Check(const NetChipRegs &got, const NetChipRegs &base)
{
	if(got.version != base.version) return NCF_VERSION;
	if(got.mode != base.mode) return NCF_MODE;
	if(memcmp(got.mac, base.mac, sizeof(got.mac))) return NCF_MAC;
	if(memcmp(got.ip, base.ip, sizeof(got.ip))) return NCF_IP;
	if(memcmp(got.gw, base.gw, sizeof(got.gw))) return NCF_GATEWAY;
	if(memcmp(got.mask, base.mask, sizeof(got.mask))) return NCF_MASK;
	if(!(got.phy & 0x01)) return NCF_LINK;
	return NCF_NONE;
}

// Учитывает причину fault в состоянии w на монотонной секунде now_s. Возвращает действие по восстановлению сети.
static NETCHIP_ACTION NetChip_Decide(NetChipWatch *w, NETCHIP_FAULT fault, uint32_t now_s)
{
	if(fault == NCF_NONE) { w->fails = 0; return NCA_NONE; }
	if(w->fails < 255) w->fails++;
	if(w->fails < (fault == NCF_PING ? 1 : NETCHIP_FAILS)) return NCA_NONE;
	if(!w->ever || (uint32_t)(now_s - w->window_start_s) >= NETCHIP_WINDOW_S) {    // новое окно подсчёта
		w->window_start_s = now_s; w->recoveries = 0; w->warned = false;
	}
	const uint32_t gap = w->recoveries >= NETCHIP_MANY ? NETCHIP_SLOW_GAP_S : NETCHIP_MIN_GAP_S;
	if(w->ever && (uint32_t)(now_s - w->last_recover_s) < gap) return NCA_NONE;     // рано: расхождения копятся, сброс будет позже
	w->fails = 0; w->ever = true; w->last_recover_s = now_s;
	if(w->recoveries < 255) w->recoveries++;
	if(w->recoveries >= NETCHIP_MANY && !w->warned) { w->warned = true; return NCA_RECOVER_NOTIFY; }
	return NCA_RECOVER;
}

// Чип W5500 дважды замолкал при живом PHY. Проверка «бит LINK раз в минуту» этого не видела. Теперь раз в NETCHIP_TEST_S секунд
// читаются регистры (версия, режим, MAC, IP, шлюз, маска, PHY) и сверяются со снимком, снятым в конце initW5200. Решение - NetChip_Decide
// (проверяется на хосте). Чтение идёт ПОД замком сети: прежняя проверка читала PHYCFGR без замка и могла вклиниться в чужую транзакцию.
#if defined(W5500_ETHERNET_SHIELD)
static NetChipRegs   netBase;                       // снимок после последней успешной инициализации
static bool          netBaseOk = false;
static NetChipWatch  netWatch = { 0, 0, false, false, 0, 0 };
static bool          netLastLink = true;
static uint16_t      netSkips = 0;                  // подряд пропущенных замеров (замок сети занят)
static uint8_t       netSpiAnom = 0;                // последнее замечание по конфигурации SPI0 (чтобы писать в журнал только изменения)
static const char * const netFaultName[] = { "ok", "version", "mode", "mac", "ip", "gateway", "mask", "link", "not-initialized", "ping" };

// SEM-BORROW: xWebThreadSemaphore - читает регистры чипа, замок держит вызывающий
static void netChipRead(NetChipRegs *r)
{
	// SEM-BORROW: xWebThreadSemaphore - обращение к чипу под замком сети, который держит вызывающий
	r->version = W5100.readVERSIONR();
	r->mode = W5100.readMR();
	r->phy = W5100.readPHYCFGR();
	W5100.getMACAddress(r->mac);
	W5100.getIPAddress(r->ip);
	W5100.getGatewayIp(r->gw);
	W5100.getSubnetMask(r->mask);
}

// SEM-BORROW: xWebThreadSemaphore - вызывается из initW5200 и pingW5200, замок держит вызывающий
void netChipBaseline()
{
	// SEM-BORROW: xWebThreadSemaphore - обращение к чипу под замком сети, который держит вызывающий
	netChipRead(&netBase);
	netBaseOk = netBase.version == 0x04;            // снимок с неверной версией - чип не отвечал, базой он быть не может
}

// Две строки в журнал: что прочитано и что ожидалось. Каждая короче буфера строки журнала.
static void netChipDump(const char *tag, const NetChipRegs &r)
{
	journal.jprintf("W5500 %s: ver=%d MR=%02X PHY=%02X MAC=%02X:%02X:%02X:%02X:%02X:%02X IP=%d.%d.%d.%d GW=%d.%d.%d.%d MASK=%d.%d.%d.%d\n",
			tag, r.version, r.mode, r.phy, r.mac[0], r.mac[1], r.mac[2], r.mac[3], r.mac[4], r.mac[5],
			r.ip[0], r.ip[1], r.ip[2], r.ip[3], r.gw[0], r.gw[1], r.gw[2], r.gw[3], r.mask[0], r.mask[1], r.mask[2], r.mask[3]);
}

// Сброс по решению сторожа. Вызывается из vWeb0 БЕЗ замка: netChipReinit берёт его сама.
static void netChipRecover(NETCHIP_FAULT f, NETCHIP_ACTION a)
{
	Diag.num_resW5200++;
	netChipReinit(false, netFaultName[f]);
	if(a == NCA_RECOVER_NOTIFY) {
		HP.set_Warning(ErrorCatalog::Code::kNET, "W5500", f, nullptr, true);
	}
}

bool netChipSelfTest()
{
	NetChipRegs r;
	if(SemaphoreTake(xWebThreadSemaphore, 200 / portTICK_PERIOD_MS) == pdFALSE) {   // шина занята отдачей страницы: пропускаем, повторим через период
		if(++netSkips == 30) journal.jprintf_time("W5500: самотест пропущен 30 раз из-за занятого сетевого замка\n");
		return false;
	}
	netSkips = 0;
	netChipRead(&r);
	const uint32_t spiMr = SPI0->SPI_MR, spiCsr3 = SPI0->SPI_CSR[3];      // общий SPI0: читаем в том же сеансе под замком
	const uint32_t dmaT = spiBusStat.dmaTimeouts, dmaO = spiBusStat.dmaOverruns, dmaL = spiBusStat.dmaLate;
	SemaphoreGive(xWebThreadSemaphore);
	const uint8_t anom = Spi0_Check(spiMr, spiCsr3);
	if(anom != netSpiAnom) {                                              // писать только смену состояния
		if(DBG_ON(DBG_PHY))
			journal.jprintf_time("SPI0 config %s: MR=%08X CSR3=%08X anomalies=%02X\n", anom ? "differs from shared" : "back to shared", (unsigned) spiMr, (unsigned) spiCsr3, anom);
		netSpiAnom = anom;
	}
	static uint32_t dmaLateShown = 0;                                     // «поздние» завершения - не ошибка, но в журнал: так видна гонка с таймаутом
	if(dmaT != Diag.num_dmaTimeout || dmaO != Diag.num_dmaOverrun || dmaL != dmaLateShown) {
		if(DBG_ON(DBG_PHY))
			journal.jprintf_time("SPI DMA: timeouts %u, overruns %u, late %u\n", (unsigned) dmaT, (unsigned) dmaO, (unsigned) dmaL);
		Diag.num_dmaTimeout = dmaT; Diag.num_dmaOverrun = dmaO; dmaLateShown = dmaL;
	}
#ifdef TEST_NETCHIP_FAULT
	{	// стенд: после 3-й минуты работы на ДВА замера подряд подменяем прочитанный IP (чип «сбросился в значения по умолчанию»): путь расхождение -> журнал -> сброс
		static uint8_t injected = 0;
		if(injected < NETCHIP_FAILS && xTaskGetTickCount() > 180000UL) { injected++; memset(r.ip, 0, sizeof(r.ip)); }
	}
#endif
	const bool link = r.phy & 0x01;
	if(!link && netLastLink && !netLinkLost) {
		netLinkLost = true;
		journal.event(Journal::Stamp::Time, "NET", "LINK", "%s: Ethernet-связь потеряна", nameWiznet);
	}
	if(link && !netLastLink) NetChip_Init(&netWatch);      // кабель вернулся: пауза между сбросами не должна задерживать восстановление
	if(link && netLinkLost) {
		netLinkLost = false;
		journal.event(Journal::Stamp::Time, "NET", "LINK", "%s: Ethernet-связь восстановлена", nameWiznet);
	}
	netLastLink = link;
	const NETCHIP_FAULT f = netBaseOk ? NetChip_Check(r, netBase) : NCF_NOINIT;
	// Расхождение описывает наблюдение. Исход переинициализации пишется отдельно.
	static NETCHIP_FAULT lastMismatch = NCF_NONE;
	if(f != NCF_NONE && f != lastMismatch)
		journal.jprintf_time("W5500: расхождение %s\n", netFaultName[f]);
	lastMismatch = f;
	if(DBG_ON(DBG_PHY)) {
		netChipDump(f == NCF_NONE ? "ok" : "now", r);
		if(f != NCF_NONE && netBaseOk) netChipDump("base", netBase);
	}
	const NETCHIP_ACTION a = NetChip_Decide(&netWatch, f, xTaskGetTickCount() / 1000);
	if(a == NCA_NONE) return false;
	netChipRecover(f, a);
	return true;
}

void netChipPingFailed()
{
	const NETCHIP_ACTION a = NetChip_Decide(&netWatch, NCF_PING, xTaskGetTickCount() / 1000);
	if(a != NCA_NONE) netChipRecover(NCF_PING, a);
}
#else   // не W5500: регистров для сверки нет, остаются прежние проверки
void netChipBaseline() {}
bool netChipSelfTest() { return false; }
void netChipPingFailed() { requestNetChipReset(NetworkResetCause::Ping); }
#endif

// Web0 объединяет ожидающие запросы. Для применения настроек отсчёт
// начинается после отправки ответа. Остальные причины не сокращают эту паузу.
static uint8_t netResetPending;
static uint32_t netSettingsRequestedAt;

void requestNetChipReset(NetworkResetCause cause)
{
	const uint32_t irq = irqSave();
	netResetPending |= 1u << static_cast<uint8_t>(cause);
	if(cause == NetworkResetCause::Settings) netSettingsRequestedAt = xTaskGetTickCount();
	irqRestore(irq);
}

bool serviceNetChipReset()
{
	const uint8_t settings = 1u << static_cast<uint8_t>(NetworkResetCause::Settings);
	uint32_t irq = irqSave();
	const bool ready = netResetPending && (!(netResetPending & settings) ||
	                   xTaskGetTickCount() - netSettingsRequestedAt >= configTICK_RATE_HZ);
	irqRestore(irq);
	if(!ready || SemaphoreTake(xWebThreadSemaphore, 0) == pdFALSE) return false;

	irq = irqSave();
	uint8_t causes = netResetPending;
	// Новое применение настроек могло прийти, пока Web0 брал мьютекс.
	if((causes & settings) && xTaskGetTickCount() - netSettingsRequestedAt < configTICK_RATE_HZ) causes = 0;
	if(causes) netResetPending = 0;
	irqRestore(irq);

	if(causes) {
		const char *reason = causes & settings ? "применение настроек сети" :
		                     causes & (1u << static_cast<uint8_t>(NetworkResetCause::Power)) ? "возврат питания" :
		                     causes & (1u << static_cast<uint8_t>(NetworkResetCause::Ping)) ? "нет ответа на пинг" : "таймер";
		netChipReinitLocked(true, reason); // SEM-BORROW: Web0 держит xWebThreadSemaphore.
	}
	SemaphoreGive(xWebThreadSemaphore);
	return causes != 0;
}

// Переинициализация из сетевого самотеста берёт замок сама.
boolean netChipReinit(boolean verbose, const char *reason)
{
	if(SemaphoreTake(xWebThreadSemaphore, (W5200_TIME_WAIT / portTICK_PERIOD_MS)) == pdFALSE) {
		journal.event(Journal::Stamp::Time, "NET", "RECOVERY", "%s: сетевой замок занят (%s)", nameWiznet, reason);
		return false;
	}
	const boolean ok = netChipReinitLocked(verbose, reason);
	SemaphoreGive(xWebThreadSemaphore);
	return ok;
}

// SEM-BORROW: xWebThreadSemaphore — MQTT вызывает эту версию со своим замком.
boolean netChipReinitLocked(boolean verbose, const char *reason)
{
	// Операции, которые отпускали замок, не должны продолжить работу с новым сокетом.
	networkGeneration++;
	const boolean ok = initNetwork(verbose, true);
	for(uint8_t i = 0; i < W5200_THREAD; i++) SETBIT1(Socket[i].flags, fABORT_SOCK);
	journal.event(Journal::Stamp::Time, "NET", "RECOVERY", "%s: %s (%s)", nameWiznet,
	              ok ? "переинициализирован" : "переинициализация не удалась", reason);
	return ok;
}

// ---- Сброс зависших сокетов ----
// Учитывается многопоточность, не сбрасываются сокеты которые сейчас в работе Socket[xxxx].sock
void checkSockStatus()
{
  unsigned long thisTime = xTaskGetTickCount();
  if(SemaphoreTake(xWebThreadSemaphore,(W5200_TIME_WAIT/portTICK_PERIOD_MS))==pdFALSE) {journal.jprintf((char*)cErrorMutex,__FUNCTION__,MutexWebThreadBusy);return;} // Захват мютекса потока или ОЖИДАНИНЕ W5200_TIME_WAIT
  int8_t owners[W5200_THREAD];
  for (uint8_t t = 0; t < W5200_THREAD; t++) owners[t] = Socket[t].sock;   // сокеты, которые сейчас в работе у потоков, НЕ сбрасываются
  for (uint8_t i = 0; i < MAX_SOCK_NUM; i++) {        // По всем сокетам!!
    const bool inUse = WebSock_Busy(i, owners, W5200_THREAD);
    bool candidate = false;                                                // "кандидат" на зависший: соединение установлено или клиент уже закрыл свою сторону
    if(!inUse) {
      uint8_t s = W5100.readSnSR(i);                                       // Прочитать статус сокета
      candidate = (s == SnSR::ESTABLISHED) || (s == SnSR::CLOSE_WAIT);
    }
    // connectTime - начало НЕПРЕРЫВНОГО простоя кандидата без хозяина (SockJanitor_Step, Util). Прежде оно обновлялось только у сокетов вне
    // кандидатов и вне занятых, а занятые пропускались: сокет под нагрузкой (87-94 % времени в ESTABLISHED) копил возраст, и свежее
    // соединение, ждущее обслуживания, закрывалось как зависшее - клиент получал обрыв (1 событие "Socket frozen" = 1 оборванное соединение).
    if(SockJanitor_Step(&connectTime[i], &connectPort[i], candidate ? W5100.readSnDPORT(i) : connectPort[i], candidate, inUse, thisTime, HP.time_socketRes()*1000UL)) {
      {   // что именно застряло: состояние, непринятые байты, клиент. Остаточные случаи под нагрузкой надо разбирать по этой строке
        uint8_t dip[4]; W5100.readSnDIPR(i, dip);
        char tb[NOW_TIME_LEN];
        journal.jprintf("%s : Socket frozen: %d (state %02X, rx %d, %d.%d.%d.%d:%d)\n", NowTimeToStr(tb), i, W5100.readSnSR(i), (int) W5100.getRXReceivedSize(i), dip[0], dip[1], dip[2], dip[3], (int) W5100.readSnDPORT(i));
      }
      W5100.execCmdSn(i, Sock_CLOSE);
      W5100.writeSnIR(i, 0xFF);
      HP.add_socketRes();                                                  // добавить счетчик
    }
  } // for
  SemaphoreGive(xWebThreadSemaphore);                                      // Отдать мютекс
}
// Отправляет из buf до len байтов в сокет потока thread, максимум W5200_MAX_LEN.
// Возвращает подтверждённое число байтов либо 0 при отказе.
// SEM-HOLD: xWebThreadSemaphore — возвращает заимствованный замок или отмечает его потерю.
uint16_t sendPacketRTOS(uint8_t thread, const uint8_t *buf, uint16_t len)
{
	if(!len || GETBIT(Socket[thread].flags, fLOCK_LOST)) return 0;
	const uint16_t count = len > W5200_MAX_LEN ? W5200_MAX_LEN : len;
	const uint32_t tSpace = micros();
	uint32_t tProgress = GetTickCount();
	uint16_t lastFree = 0;
	spiBusDeselectAll();

	// Ожидание места в буфере. Отдаём замок между опросами, чтобы другие
	// потоки могли работать с сетью, пока клиент подтверждает прошлый пакет.
	for(;;) {
		if(xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
			xSemaphoreGive(xWebThreadSemaphore);
			taskYIELD();
		} else delay(1);
		if(SemaphoreTake(xWebThreadSemaphore, (W5200_TIME_WAIT / portTICK_PERIOD_MS)) == pdFALSE) {
			SETBIT1(Socket[thread].flags, fLOCK_LOST);
			journal.jprintf("Socket: %d %s\n", Socket[thread].sock, MutexWebThreadBusy);
			return 0;
		}
		// Сокет мог достаться новому соединению при сбросе чипа.
		if(GETBIT(Socket[thread].flags, fABORT_SOCK)) return 0;
		const SOCKET sock = Socket[thread].sock;
		uint8_t status;
		uint16_t free;
		if(!W5100.readSnSR(sock, status) || (status != SnSR::ESTABLISHED && status != SnSR::CLOSE_WAIT) ||
		   !W5100.getTXFreeSize(sock, free)) return 0;
		if(free >= count) break;

		switch(Send_StallStep(free, &lastFree, GetTickCount(), &tProgress, W5200_SEND_STALL)) {
		case SW_PROGRESS: Watchdog_AliveHere(); break;
		case SW_STALLED:
			journal.jprintf("WEB: client stalled %d s, sock %d - closing\n", (int)(W5200_SEND_STALL / 1000), (int)sock);
			close(sock);
			return 0;
		default: break;
		}
	}

	const SOCKET sock = Socket[thread].sock;
	StatAcc_Add(&webStat.spaceWait, micros() - tSpace);
	if(!W5100.bufferTx(sock, 0, buf, count) || !W5100.commitTx(sock, count) || !W5100.startSend(sock)) {
		close(sock);
		return 0;
	}

	const uint32_t tSendUs = micros();
	const uint32_t tmSend = GetTickCount();
	for(;;) {
		uint8_t irq, status;
		if(!W5100.readSnIR(sock, irq) || (irq & SnIR::TIMEOUT)) break;
		if(irq & SnIR::SEND_OK) {
			if(!W5100.writeSnIR(sock, SnIR::SEND_OK)) break;
			StatAcc_Add(&webStat.sendOk, micros() - tSendUs);
			webStat.sockBytes[sock & 7] += count;
			Watchdog_AliveHere();
			return count;
		}
		if(!W5100.readSnSR(sock, status) || status == SnSR::CLOSED) break;
		if(GetTickCount() - tmSend > W5200_SEND_TIMEOUT) {
			journal.jprintf("WEB: send timeout %d ms, sock %d - closing\n",
			                (int)W5200_SEND_TIMEOUT, (int)sock);
			break;
		}
	}
	close(sock);
	return 0;
}

// Отправляет len байтов из buf порциями в сокет потока thread.
// Возвращает полную длину либо 0 при отказе любой порции.
uint16_t sendBufferRTOS(uint8_t thread, const uint8_t *buf, uint16_t len)
{
	uint16_t sent = 0;
	while(sent < len) {
		const uint16_t remaining = len - sent;
		const uint16_t count = remaining > W5200_MAX_LEN ? W5200_MAX_LEN : remaining;
		if(sendPacketRTOS(thread, buf + sent, count) != count) return 0;
		sent += count;
	}
	return sent;
}

// Послать один пакет строки (обычно константы во флеш МК)
// Послать данные TCP (максимальный размер данных W5200_MAX_LEN, больше - ничего не посылается), при ожидании освобождения буфера отдает управление Free RTOS
// возвращает число посланых байт (0-ничего не послано)
// Строка уходит прямо из места, где лежит: шина SPI (SpiBus) отправляет константы во флеш МК опросом, DMAC их не читает.
// Прежде её копировали в Socket[thread].outBuf ради DMA - это стоило strcpy на каждый заголовок и затирало буфер потока.
uint16_t sendConstRTOS(uint8_t thread, const char * buf)
{
	const size_t len = strlen(buf);
	if(len > W5200_MAX_LEN) return 0;   // В один пакет не влезает выходим
	return sendPacketRTOS(thread, (const byte*) buf, len);
}

 // Принт в сокет
uint16_t sendPrintfRTOS(uint8_t thread, const char *format, ...)             
{
  va_list ap;
  va_start(ap, format);
  m_vsnprintf((Socket[thread].outBuf), sizeof((Socket[thread].outBuf)), format, ap);
  va_end(ap);
  return sendBufferRTOS(thread, (byte*)Socket[thread].outBuf, strlen((Socket[thread].outBuf)));
}
     
// Куски либы переделанные под многопоточность, сделаны как отдельные функции
// определение - необходимости отработки сокета
// Старт прослушивания порта веб морды (подъем веб сервера), на прослушивание ставятся не все сокеты, системный остается свободным
void beginWeb(uint16_t port)
{
	// Порт должен попасть в сам сервер (server1.begin(port) меняет его _port): EthernetServer::available_ обслуживает сокет,
	// только если _server_port[sock] == _port, а _port был 80 из конструктора. Прежняя версия открывала сокет на порту из настроек,
	// сервер его не обслуживал (соединение принималось чипом и висело), остальные сокеты лениво открывались на 80: настройка net.port не работала.
	server1.begin(port);
}

// Пингование сервера
ICMPPing ping(W5200_SOCK_SYS, (uint16_t)random(0, 255));
// Проверяет настроенный адрес пинга, аргументов нет.
// Возвращает результат проверки и передаёт неудачу наблюдателю сети.
boolean pingServer()
{
	IPAddress ip;
	if(SemaphoreTake(xWebThreadSemaphore,(W5200_TIME_WAIT/portTICK_PERIOD_MS))==pdFALSE)  {return false;}  // Захват семафора потока или ОЖИДАНИЕ W5200_TIME_WAIT, если семафор не получен то выходим
	if(!check_address(HP.get_pingAdr(), ip)) {journal.jprintf("Wrong ping server\n"); SemaphoreGive(xWebThreadSemaphore); return false;}  // адрес не верен, или DNS не работает - ничего не делаем
 	// Адрес правильный
	ping.setTimeout(W5200_TIME_PING);                   // время между попытками пинга мсек
	Watchdog_AliveHere();                                   // Сбросить вачдог
	ICMPEchoReply echoReply = ping(ip,W5200_NUM_PING);  // адрес и число попыток
	SemaphoreGive(xWebThreadSemaphore);                 // отдать семафор
	if(echoReply.status == SUCCESS) {
		if(DBG_ON(DBG_PHY)) journal.jprintf_time("Ping[%d]: %d мс, потеряно %d\n",
		                                        echoReply.data.seq, (int)(GetTickCount() - echoReply.data.time), ping.attempts());
		return true;
	}
	if(DBG_ON(DBG_PHY)) {
		const char *detail = echoReply.status == SEND_TIMEOUT ? "нет подтверждения отправки" :
		                     echoReply.status == NO_RESPONSE ? "нет ответа" :
		                     echoReply.status == BAD_RESPONSE ? "неверный ответ" : "ошибка";
		journal.jprintf_time("Ping[%d] %d.%d.%d.%d: %s (%d)\n", echoReply.data.seq, ip[0], ip[1], ip[2], ip[3],
		                     detail, echoReply.status);
	}
	Diag.num_resPing++;
	netChipPingFailed(); // Сторож учитывает паузу между переинициализациями.
	return false;
}

// Установка флага пингования контроллера w5200 или w5500 на w5100 не проверялся
// true - пинг запрещен
// false - пинг разрешен
#define MR_BIT_PB 4     // НОМЕР бита (SETBIT1/SETBIT0 берут номер): бит 4 регистра MR = маска 0x10, Ping Block Mode. Если ‘1’, чип не отвечает на ping
void pingW5200(boolean f)
{
	// SEM-BORROW: xWebThreadSemaphore - зовётся из initW5200 и из обработчика записи настройки (веб-поток), замок сети у вызывающего
	uint8_t x = W5100.readMR();
	if(f) {
		SETBIT1(x, MR_BIT_PB);
		if(DBG_ON(DBG_PHY)) journal.jprintf(" Enable Ping block\n");
	} else {
		SETBIT0(x, MR_BIT_PB);
		if(DBG_ON(DBG_PHY)) journal.jprintf(" Disable Ping block\n");
	}
	W5100.writeMR(x);
#if defined(W5500_ETHERNET_SHIELD)
	if(netBaseOk) netBase.mode = W5100.readMR();       // режим изменён законно: снимок для самотеста обновляется
#endif
}

// ---------------------------------------------------------------------------
// Преобразования IP-адресов. Железа они не касаются и просились бы в Util.cpp, но
// IPAddress - тип из Arduino, а Util.cpp намеренно свободен от Arduino и линкуется
// с тестами на хосте. Сеть - ближайшее место, где IPAddress уже свой.
//
// Печать идёт в общий буфер _buf из Util.h: только в веб-потоке или под
// замком xWebThreadSemaphore.
// ---------------------------------------------------------------------------

// Массив из четырёх байт в IPAddress
IPAddress BytesToIPAddress(uint8_t *ip)
{
	static IPAddress b;
	b[0] = ip[0]; b[1] = ip[1]; b[2] = ip[2]; b[3] = ip[3];
	return b;
}

// Разбор строки в IP-адрес. При неудаче возвращает false и адрес не меняет.
boolean parseIPAddress(const char *str, char sep, IPAddress &ip)
{
	int i, x;
	char y;
	uint8_t tmp[4];
	for(i = 0; i < 4; i++) {
		y = str[0];
		x = strtoul(str, NULL, 10);
		if(x > 255) return false;                  // байт вне диапазона
		if((x == 0) && (y != '0')) return false;   // не число вовсе
		tmp[i] = x;
		str = strchr(str, sep);
		if(str == NULL || *str == '\0') break;     // разделителей больше нет
		str++;
	}
	if(i < 4 - 1) return false;
	ip = tmp;
	return true;
}

// IP-адрес в строку
char *IPAddress2String(const IPAddress &ip)
{
	*_buf = '\0';
	for(uint8_t i = 0; i < 4; i++) {
		_itoa(ip[i], _buf);
		if(i < 3) strcat(_buf, ".");
	}
	return _buf;
}
