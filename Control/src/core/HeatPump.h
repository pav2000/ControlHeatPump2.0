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

// ---------------------------------------------------------------------------
// Описание базовых классов для работы Теплового Насоса
// ---------------------------------------------------------------------------
#ifndef HeatPump_h
#define HeatPump_h
#include "SettingsLock.h"
#include "HeatingControl.h"
#include "HeatingDiagnostics.h"
#include "../../Constant.h"                       // Вся конфигурация и константы проекта Должен быть первым !!!!
#include <stddef.h>                         // offsetof - для проверок раскладки сохраняемых структур
#include "../hw/Hardware.h"
#include "../net/Message.h"
#include "Profile.h"
#include "Rtos.h"       // хендлы задач, семафоры, счётчики состояния контроллера
#include "CommandQueue.h" // очередь команд управления ТН
#include "HeatingCircuit.h"
#include "ClimateContext.h"
#include "Circulation.h"
#include "ClimateControl.h" // решение об управлении, мощности и COP
#include "MotoHour.h"    // счётчики наработки: структуры записи и операции над ними
#include "SettingsLegacy.h" // чтение старых форматов сохранения, файл целиком к удалению
#include "../net/MQTT.h"
#include "../hw/OmronFC.h"
#include "../hw/VaconFC.h"
#include "Scheduler.h"
#include "WarningRecord.h"
#include "PressureProtection.h"


int32_t updatePID(int32_t errorPid, PID_STRUCT &pid, PID_WORK_STRUCT &pidw);
void UpdatePIDbyTime(uint16_t new_time, uint16_t curr_time, PID_STRUCT &pid);

/*/ Структура для хранения заголовка при сохранении настроек EEPROM
struct type_headerEEPROM    // РАЗМЕР 1+1+2+2=6 байт
{
  uint16_t ver;             // номер версии для сохранения
  uint16_t len;             // длина данных, сколько записано байт в еепром
 };
*/

// Структура описывающая текущее состояние ТН (хранится только в памяти)
struct type_status
{
   MODE_HP modWork;         // Что делает ТН если включен (7 стадий)  0 Пауза 1 Включить отопление  2 Включить охлаждение  3 Включить бойлер   4 Продолжаем греть отопление 5 Продолжаем охлаждение 6 Продолжаем греть бойлер
   TYPE_STATE_HP State;     // Состояние теплового насоса  0 ТН выключен   1 Стартует 2 Останавливается  3 Работает 4 Ожидание ТН (расписание - пустое место) 5 Ошибка ТН  6 - Эта ошибка возникать не должна!
   int8_t ret;              // Точка выхода из алгоритма регулирования
   int8_t prev;             // Предыдущая точка выхода из алгоритма регулирования
}; 
// Структура для хранения различных счетчиков (максимальный размер 128-1 байт!!!!!)
#define fMH_ON    	0       // флаг Включения ТН (пишется внутрь счетчиков flags)

// Счётчики и флаг графиков. Заголовок их ОБЪЯВЛЯЕТ, создаются они в
// HeatPump.cpp: определение объекта в заголовке запрещает включить его
// во вторую единицу трансляции, а значит и перевести в модуль кого-либо
// из тех, кто эти счётчики читает (HeatPumpSettings, Statistics).
extern int32_t  motohour_OUT_work;   // рабочий для счётчиков - энергия на выходе
extern int32_t  motohour_IN_work;    // рабочий для счётчиков - энергия на входе
extern uint16_t task_updstat_chars;
extern boolean  Charts_when_comp_on; // графики в памяти только при работе компрессора

// Рабочие флаги ТН
#define fHP_BoilerTogetherHeat	0			// Идет нагрев бойлера вместе с отоплением

//  Работа с отдельными флагами, type_optionHP.flags:
#define fAddHeat				0               // Общее разрешение котла для температурной и паузной ветвей.
#define fBeep					1               // флаг Использование звука
#define fNextion				2               // флаг Использование nextion дисплея
#define fHistory				3               // флаг записи истории на карту памяти
#define fSaveON					4               // флаг записи в EEPROM включения ТН
#define fTypeRHEAT				5               // Неактивная при none память типа: 0 резерв, 1 бивалент.
#define fReserved6				6				// РЕЗЕРВ: раньше "на шине 1 1-Wire только один датчик" (шины 2-4 нет, флаг не использовался). Не занимать без нужды
#define fReserved7				7				// РЕЗЕРВ: раньше "на шине 2 1-Wire только один датчик" (шины 2-4 нет, флаг не использовался). Не занимать без нужды
#define fReserved8				8				// РЕЗЕРВ: раньше "на шине 3 1-Wire только один датчик" (шины 2-4 нет, флаг не использовался). Не занимать без нужды
#define fReserved9				9				// РЕЗЕРВ: раньше "на шине 4 1-Wire только один датчик" (шины 2-4 нет, флаг не использовался). Не занимать без нужды
#define fSDMultiBlock			10				// флаг Многоблочное чтение SD (CMD18). Бит прежде нигде не использовался (был резерв "СК для регенерации геоконтура"), в сохранённых настройках 0
#define fNextionOnWhileWork		11				// Включать дисплей, когда компрессор работает
#define fWebStoreOnSPIFlash		12				// флаг, что веб морда лежит на SPI Flash, иначе на SD карте
#define fReserved13				13				// РЕЗЕРВ: раньше "логировать обмен беспроводных датчиков" (радио удалено)
#define fBackupPower			14				// Использование резервного питания от генератора (ограничение мощности)
#define fSDMLogErrors			15              // РЕЗЕРВ: старый флаг журнала SDM, при загрузке очищается
//  type_optionHP.flags2:
#define f2BackupPowerAuto		0               // Автоматически определять работу от генератора (через датчик SGENERATOR)
#define f2HeatNone             2               // Независимое отключение температурной помощи котла.
#define f2HeatPause            3               // Разрешение котла в штатных паузах отопления.
#define f2HistoryDetail		1               // Детализация истории ВКЛ/ВЫКЛ компрессора: запись раз в HISTORY_DETAIL_PERIOD с вокруг пуска и останова


// Структура для хранения опций теплового насоса.
struct type_optionHP
{
 uint8_t ver;							// номер версии для сохранения
 int8_t numProf;						// Текущий номер профиля 0 стоит по дефолту
 uint16_t flags;						// Флаги опций до 16 флагов
 uint8_t nStart;						// Число попыток пуска компрессора
 uint8_t sleep;							// Время засыпания дисплея минуты
 uint8_t dim;							// Яркость дисплея %
 uint8_t  _RESERVED_;
 uint16_t tChart;						// период сбора статистики в секундах!!
 int16_t tempRHEAT;						// Значение температуры для управления дополнительным ТЭН для нагрева СО
 uint16_t pausePump;					// Время паузы  насоса при выключенном компрессоре СЕКУНДЫ
 uint16_t workPump;						// Время работы насоса при выключенном компрессоре СЕКУНДЫ
 uint16_t delayOnPump;					// Задержка включения компрессора после включения насосов (сек).
 uint16_t delayOffPump;					// Задержка выключения насосов после выключения компрессора (сек).
 uint16_t delayStartRes;				// Задержка включения ТН после внезапного сброса контроллера (сек.)
 uint16_t delayRepeadStart;				// Задержка перед повторным включениме ТН при ошибке (попытки пуска) секунды
 uint16_t delayDefrostOn;				// ДЛЯ ВОЗДУШНОГО ТН Задержка после срабатывания датчика перед включением разморозки (секунды)
 uint16_t delayDefrostOff;				// ДЛЯ ВОЗДУШНОГО ТН Задержка перед выключением разморозки (секунды)
 uint16_t delayR4WAY;					// Задержка между переключением 4-х ходового клапана и включением компрессора, для выравнивания давлений (сек). Если включены эти опции (переключение тепло-холод)
 uint16_t delayBoilerSW;                // Пауза (сек) после переключение ГВС - выравниваем температуру в контуре отопления/ГВС что бы сразу защиты не сработали
 uint16_t delayBoilerOff;               // Время (сек) на сколько блокируются защиты при переходе с ГВС на отопление и охлаждение слишком горяче после ГВС
 int16_t  rsvSun1;				// РЕЗЕРВ (раньше солнечный коллектор, не использовалось)
 uint16_t pause;                        // Минимальное время простоя компрессора в секундах
 int16_t  rsvSun2;				// РЕЗЕРВ (раньше солнечный коллектор, не использовалось)
 int16_t  rsvSun3;				// РЕЗЕРВ (раньше солнечный коллектор, не использовалось)
 int16_t  rsvSun4;				// РЕЗЕРВ (раньше солнечный коллектор, не использовалось)
 uint16_t maxBackupPower;		     	// Максимальная мощность при питании от генератора (Вт)
 int16_t  rsvSun5;				// РЕЗЕРВ (раньше солнечный коллектор, не использовалось)
 int16_t  rsvSun6;				// РЕЗЕРВ (раньше солнечный коллектор, не использовалось)
 uint16_t MinCompressorOn;              // Минимальное время работы компрессора в секундах
 uint16_t flags2;						// Флаги #2 до 16 флагов
 uint16_t dbg;						// Флаги отладки 0..15 (см. DebugFlags.h)
 uint16_t dbg2;						// Флаги отладки: старший байт - сигнатура DBG_SIG, младший - флаги 16..23
};// __attribute__((packed));


//  Работа с отдельными флагами type_DateTimeHP
#define fUpdateNTP     0                // флаг Обновление часов по NTP при старте
#define fUpdateI2C     1                // флаг Обновление часов раз в час с I2C  часами
#define fUpdateByHTTP  2                // флаг Обновление по HTTP - спец страница: define HTTP_TIME_REQUEST
// Структура для хранения настроек времени, для удобного сохранения.
struct type_DateTimeHP
{
    uint8_t flags;                        //  Флаги опций до 8 флагов
    int8_t timeZone;                      //  Часовой пояс (не используется)
    char serverNTP[NTP_SERVER_LEN+1];     //  Адрес NTP сервера
    uint32_t saveTime;                    //  дата и время сохранения настроек в eeprom
};

//  Работа с отдельными флагами type_NetworkHP
#define fDHCP         0                  // флаг Использование DHCP
#define fPass         1                  // флаг Использование паролей
#define fInitW5200    2                  // флаг Контроль связи с чипом раз 10 сек. (самотест регистров W5500)
#define fNoAck        4                  // не используется (опция «Не ждать ACK» удалена), бит зарезервирован: при загрузке настроек сбрасывается
#define fSockFast     8                  // быстрый сокет 0: раскладка буферов 4,2,2,2,2,2,0,2 КБ и 6 веб-сокетов (NetLayout.h), применяется через net.apply
#define fNoPing       5                  // флаг Запрет пинга контроллера
// Старые биты сетевой отладки очищаются при загрузке. Новая маска находится в Option.
#define fWebLogError  6					// было: логировать ошибки
#define fWebFullLog   7					// было: полный лог

// Структура для хранения сетевых настроек, для удобного сохранения.
struct type_NetworkHP
{
    uint16_t flags;                       // !save! Флаги
    IPAddress ip;                         // !save! ip адрес
    IPAddress sdns;                       // !save! сервер dns
    IPAddress gateway;                    // !save! шлюз
    IPAddress subnet;                     // !save!подсеть
    byte mac[6];                          // !save! mac адрес
    uint16_t resSocket;                   // !save! Время очистки сокетов секунды
    uint32_t resW5200;                    // !save! Время сброса чипа     секунды
    char passUser[PASS_LEN+1];            // !save! Пароль пользователя
    char passAdmin[PASS_LEN+1];           // !save! Пароль администратора
    uint16_t sizePacket;                  // !save! Размер пакета для отправки в байтах
    uint16_t port;                        // !save! порт веб сервера
    uint8_t delayAck;                     // !save! не используется (опция «Не ждать ACK» удалена), поле хранится ради формата файла
    char pingAdr[40];                     // !save! адрес для пинга, может быть в любом виде
    uint16_t pingTime;                    // !save! время пинга в секундах
    uint16_t rtr;                         // !save! таймаут повтора пакета сетевого чипа, мс (RTR_*): лежит в байтах выравнивания, размер структуры прежний; 0 в старых файлах = по умолчанию
};

// Структура для хранения переменных для паролей
struct type_SecurityHP
{
  char hashUser[80];                      // Хеш для пользователя
  uint16_t hashUserLen;                   // Длина хеша пользователя
  char hashAdmin[80];                     // Хеш для администратора
  uint16_t hashAdminLen;                  // Длина хеша администратора
};

// ---------------------------------------------------------------------------
// КОНТРАКТ ФОРМАТА СОХРАНЕНИЯ. Проверки раскладки структур, которые уходят в EEPROM целиком.
//
// Настройки пишутся сырыми байтами без имён полей: формат задан только раскладкой структур.
// Вставка или перестановка полей молча портит настройки у всех пользователей, а CRC этого не
// ловит (она считается заново при каждой записи). Размеры измерены по трём эталонным файлам
// настроек (tests/data/*.bin, версия формата 147) и совпали до байта. Закреплены и смещения
// (первое поле, последнее, характерные середины): перестановка полей одной ширины размера не
// меняет. Классы датчиков (sensorTemp, sensorDigitalInput, sensorFrequency, sensorIP) отдают
// на сохранение БЕЗЫМЯННУЮ структуру: sizeof к ней неприменим, проверить её отсюда нельзя.
// ---------------------------------------------------------------------------

// ---- Опции. Первая запись в потоке, и по её первому байту выбирается ----
// читатель старого или нового формата, см. раздел 4.3 tools/settings-format.md
static_assert(HEATING_ENABLED == (1U << fAddHeat) && HEATING_BIVALENT == (1U << fTypeRHEAT) &&
              HEATING_NONE == (1U << f2HeatNone) && HEATING_PAUSE == (1U << f2HeatPause),
              "кодирование котла не совпадает с битами опций");
static_assert(VER_SAVE >= SETTINGS_VER_HEAT_CONTROL, "формат записи не сохраняет новые признаки котла");
static_assert(sizeof(type_optionHP) == 58, "изменилась раскладка опций - это формат EEPROM");
static_assert(offsetof(type_optionHP, ver) == 0,
              "версия обязана быть первым полем: на ней держится выбор читателя");
static_assert(sizeof(type_optionHP) < 128,
              "иначе префикс длины станет двухбайтовым и версия уедет со смещения 3");
static_assert(offsetof(type_optionHP, numProf) == 1, "сдвинулся номер профиля");
static_assert(offsetof(type_optionHP, flags) == 2, "сдвинулись флаги опций");
static_assert(offsetof(type_optionHP, dbg2) == 56, "сдвинулось последнее поле опций");

// ---- Часы и NTP ----
static_assert(sizeof(type_DateTimeHP) == 68, "изменилась раскладка настроек времени");
static_assert(offsetof(type_DateTimeHP, flags) == 0, "сдвинулись флаги времени");
static_assert(offsetof(type_DateTimeHP, serverNTP) == 2, "сдвинулся адрес NTP");
static_assert(offsetof(type_DateTimeHP, saveTime) == 64, "сдвинулось время сохранения");

// ---- Сеть. Здесь же лежат пароли открытым текстом - они попадают и в EEPROM, ----
// и в скачиваемый settings.bin. Это свойство формата, а не дефект.
static_assert(sizeof(type_NetworkHP) == 120, "изменилась раскладка сетевых настроек");
static_assert(offsetof(type_NetworkHP, flags) == 0, "сдвинулись сетевые флаги");
// ВНИМАНИЕ: IPAddress занимает 8 байт, а не 4. Он наследует Printable с
// чисто виртуальным методом, поэтому несёт указатель на таблицу виртуальных
// функций. Четыре адреса в этой структуре - это 16 байт указателей, которые
// пишутся в EEPROM и при загрузке копируются обратно поверх живых объектов.
// Сейчас безвредно: виртуальные методы у этих объектов нигде не вызываются.
// В новом формате адреса надо хранить четырьмя сырыми байтами.
static_assert(offsetof(type_NetworkHP, ip) == 4, "сдвинулся ip");
static_assert(offsetof(type_NetworkHP, sdns) == 12, "сдвинулся dns");
static_assert(offsetof(type_NetworkHP, mac) == 36, "сдвинулся mac");
static_assert(offsetof(type_NetworkHP, passUser) == 48, "сдвинулся пароль пользователя");
static_assert(offsetof(type_NetworkHP, passAdmin) == 59, "сдвинулся пароль администратора");
static_assert(offsetof(type_NetworkHP, pingAdr) == 75, "сдвинулся адрес пинга");
static_assert(offsetof(type_NetworkHP, pingTime) == 116, "сдвинулось последнее поле сети");
static_assert(offsetof(type_NetworkHP, rtr) == 118, "rtr должен лежать в байтах выравнивания сразу за pingTime: тогда размер записи и старые файлы не меняются");

// ---- Уведомления и MQTT ----
static_assert(sizeof(type_messageHP) == 276, "изменилась раскладка настроек уведомлений");
static_assert(sizeof(type_mqtt) == 196, "изменилась раскладка настроек MQTT");

// ---- Электросчётчик ----
static_assert(sizeof(type_settingSDM) == 6, "изменилась раскладка настроек счётчика");

// Структура для хранения состояния ТН в момент работы.
struct type_statusHP
{
 uint32_t comp_ON;                        // Время включения компрессора
 uint32_t comp_OFF;                       // Время выключения компрессора
 uint32_t pumpCO_ON;                      // Время включения насоса системы отопления
 uint32_t pumpCO_OFF;                     // Время выключения насоса системы отопления
};

// ---- ОСНОВНОЙ КЛАСС ----
class HeatPump
  {
  public:
    void initHeatPump();                                     // Конструктор
    // Информационные функции определяющие состояние ТН
     inline MODE_HP get_modWork()     {return Status.modWork;}  // (переменная) Получить что делает сейчас ТН
     inline TYPE_STATE_HP get_State() {return Status.State;}    // (переменная) Получить состяние теплового насоса [0-Выключен 1 Стартует 2 Останавливается  3 Работает 4 Ожидание ТН (расписание - пустое место) 5 Ошибка ТН 6 - Эта ошибка возникать не должна!]
     inline int8_t get_ret()          {return Status.ret;}      // (переменная) Точка выхода из алгоритма регулирования (причина (условие) нахождения в текущем положении modWork)
    inline  MODE_HP get_modeHouse()   {return Prof.SaveON.mode;}// (настройка) Получить режим работы ДОМА (охлаждение/отопление/выключено) ЭТО НАСТРОЙКА через веб морду!
    inline  type_settingHP *get_modeHouseSettings() {return Prof.SaveON.mode == pCOOL ? &Prof.Cool : &Prof.Heat; } // Настройки для режима отопление или охлаждение
#ifdef R4WAY
    inline  boolean is_heating() { return !dRelay[R4WAY].get_Relay(); } 	// true = Режим нагрева отопления или бойлера, false = охлаждение
#else
    inline  boolean is_heating() { return true; } 	// true = Режим нагрева отопления или бойлера, false = охлаждение
#endif
    boolean IsWorkingNow() { return !(get_State() == pOFF_HP && !deferredStart.pending); }				// Включен ТН или нет
    boolean CheckAvailableWork();							// проверить есть ли работа для ТН
    sensorTemp *CheckSensors();                             // нужные алгоритму датчики температуры: NULL - все годны, иначе первый негодный
  
    void vUpdate();                                          // Итерация по управлению всем ТН - старт-стоп
    void calculatePower();                                   // Вычисление мощностей контуров и КОП
    void eraseError();                                       // стереть последнюю ошибку
    // Принимает температуру и максимум TBOILER в сотых °C, fresh подтверждает достоверный отсчёт.
    // При перегреве блокирует нагрев ГВС и снимает все команды с ТЭНа.
    void observeBoilerTemperature(int16_t temperature, int16_t limit, bool fresh);
    // Возвращает true, пока действует температурная блокировка ГВС.
    bool boilerHeatBlocked() const;
    // Допуск RHEAT: STOP фиксируется до ожиданий, поколение отвергает старые ON.
    void revokeHeating(bool stop = false);
    bool heatingRelayAllowed(uint32_t generation, bool manual = false);
    HeatingResult evaluateHeating(); // Чистая оценка опубликованных данных под IRQ.
    void serviceHeatingControl(); // Применение запроса котла и отложенной аварии вне IRQ.
    HeatingReason heatingGeneralReason(); // Общий запрет для допуска и причины события.
    void heatingRelayChanged(bool on); // Факт команды, вызывается под IRQ без IO.
    void serviceHeatingJournal(); // Отложенный вывод событий и MODW вне IRQ.
    void heatingSettingsChanged(); // Побочные действия обоих API.
    void resumeHeating(uint32_t stopGeneration);
    void serviceHeatingSafety();
    bool checkCompressorFlows(bool starting); // Общий контроль расхода с пусковой перепроверкой.
    void serviceCirculation();
    void applyCirculation();
    bool deferBoilerForCirculation(bool requested);
    void requestCompressorCirculation(bool on);
    bool circulationMustHold();
    bool compressorInputMustHold();
    uint32_t compressorInputRemaining();
    bool circulationRouteAllowed();
    void circulationRelayChanged(uint8_t relay, bool on);
    void circulationCompressorStopped();
    bool waitCirculationTail(bool routeOnly);
    uint32_t compressorPreparationRemaining(uint32_t delay);
    bool heatingCirculationReady();

    // Завершённый температурный опрос: копирование без частично обновлённых данных.
    void publishCircuitMeasurements(CircuitMeasurements<TNUMBER> &next);
    uint32_t heatingGeneration() const { return heatGeneration; }
    // Принимает свежесть отсчётов PEVA и PCON из цикла датчиков и регистрирует аварию давления.
    void checkPressureProtection(bool lowFresh, bool highFresh);
    void process_error(void);

    inline int8_t get_errcode(){return activeError.code;} // Получить код последней ошибки
    inline void   drop_error_at_boot(){ActiveErrorClear(activeError);} // Очистить аварию для более важной. ТОЛЬКО до старта планировщика
    // Копирует в event текущую аварию вместе с текстом. Значение не возвращает.
    void get_errorEvent(ErrorEvent &event) const;
    // Возвращает согласованный снимок кода, источника и детали активной аварии.
    // Если text задан, копирует туда её операторский текст: код и текст от одной аварии.
    // Замена get_errorEvent там, где ErrorEvent (188 байт) на стеке дорог: выгрузки
    // state.txt и settings.txt отдаёт веб-задача.
    ErrorEventInfo get_errorInfo(char *text = nullptr, size_t size = 0) const;
    // Возвращает снимок предупреждения. Если text задан, копирует текст в буфер размером size.
    WarningRecord get_lastWarning(char *text = nullptr, size_t size = 0) const;
    // Регистрирует предупреждение code для device. cause задаёт ключ повтора, detail заменяет текст.
    // newEpisode открывает новую серию, consoleOnly исключает отправку уведомления, errorDetail хранит исходный статус. Возврата нет.
    void set_Warning(ErrorCatalog::Code code, const char *device, uint16_t cause = 0,
                     const char *detail = nullptr, bool newEpisode = false, bool consoleOnly = false, ErrorDetail errorDetail = {});
    void     scan_OneWire(char *result_str); // Сканирование шины OneWire на предмет датчиков
    inline TEST_MODE get_testMode(){return testMode;} // Получить текущий режим работы
    void     set_testMode(TEST_MODE t);    // Установить значение текущий режим работы
    boolean  get_onBoiler(){return onBoiler;} // Получить состояние трехходового точнее если true то идет нагрев бойлера
    uint8_t  get_fSD() { return fSD;}        // Получить флаг наличия РАБОТАЮЩЕЙ СД карты
    void     set_fSD(uint8_t f) { fSD=f; }    // Установить флаг наличия РАБОТАЮЩЕЙ СД карты
    uint8_t  get_fSPIFlash() { return fSPIFlash;}     // Получить флаг наличия РАБОТАЮЩЕГО флеш диска
    void     set_fSPIFlash(uint8_t f) {fSPIFlash=f;}    // Установить флаг наличия РАБОТАЮЩЕГО флеш диска
    TYPE_SOURSE_WEB get_SourceWeb();                    // Получить источник загрузки веб морды
    uint32_t get_errorReadDS18B20();    // Получить число ошибок чтения датчиков температуры
    void     Reset_TempErrors();		// Сбросить счетчик ошибок всех датчиков
    void     resetPID();				// Инициализировать переменные ПИД регулятора

#ifdef EEV_DEF
    bool beginEEVService(bool retarget = false);
    void endEEVService();
    bool waitEEVService(bool starting = false);
#endif
    void     sendCommand(TYPE_COMMAND c);   // Послать команду на управление ТН
    inline TYPE_COMMAND isCommand()  {return command;}  // Получить текущую команду выполняемую ТН
    int8_t   runCommand();               // Выполнить команду по управлению ТН
    char *get_command_name(TYPE_COMMAND c) { return (char*)hp_commands_names[c < pEND14 ? c : pEND14]; }
    boolean is_next_command_stop();      // в очереди есть STOP/REPEAT: длинные операции пуска прерываются
    boolean takeCommand();               // CommandHP: взять следующую команду из очереди, true - есть что выполнять
    uint8_t is_pause();					// Возвращает 1, если ТН в паузе
	inline boolean is_compressor_on() { return dRelay[RCOMP].get_Relay() || dFC.isfOnOff(); }    // Проверка работает ли компрессор
    // Немедленно снимает команду компрессора. Возвращает true, если команда останова принята.
    bool stopForError();
    // Отдаёт команду останова и публикует code с источником device и деталями.
    void raise_Error(ErrorCatalog::Code code, const char *device,
                     ErrorDetail detail = {}, const char *meaning = nullptr);
    // Пишет только в журнал событие с группой source, устройством device и сообщением text. Возврата нет.
    void log_Event(const char *source, const char *device, const char *text);
    // Пишет только в журнал событие code для device. detail уточняет причину, meaning заменяет текст каталога. Возврата нет.
    void log_Event(ErrorCatalog::Code code, const char *device, ErrorDetail detail = {},
                   const char *meaning = nullptr);
    // Регистрирует отказ result от device. transport задаёт код для транспортного сбоя. Возврата нет.
    void raise_ModbusError(ModbusResult result, const char *device,
                           ErrorCatalog::Code transport = ErrorCatalog::Code::kMODBUS_EXCHANGE);
	bool    compressor_emergency_off();                                                           // аварийный останов компрессора (raise_Error): true - останов отдан
	SAFETY_WHY safety_check(SAFETY_OUT out, bool on, const char *name, const char *src);              // межблокировки выходов (Safety.h), отказ - в журнал

    // Строковые функции
    char *StateToStr();                 // Получить состояние ТН в виде строки
    char *StateToStrEN();               // Получить состояние ТН в виде английской строки
    void get_StateModworkStr(char *strReturn);
    char *TestToStr();                  // Получить режим тестирования
    int8_t save_DumpJournal(boolean f); // Записать состояние теплового насоса в журнал
    // int32_t save(void) - записи в старом формате больше нет, см. HeatPumpSettings.cpp
    int32_t load(uint8_t *buffer, uint16_t capacity, uint8_t from_RAM); // Считать настройки из i2c или RAM, на выходе код ошибки (меньше нуля)
    // ---- НОВЫЙ формат, версия 150. Каркас записи описан в Util.h ----
    int32_t save_all(bool saveCounters = false);                          // записать ВСЕ настройки новым форматом; занято — I2C_BUSY
    volatile uint8_t saving;                         // занята операция с областями настроек
    int32_t save_new(uint16_t &crc);                          // записать настройки новым форматом
    int32_t load_new(uint8_t *buffer, uint16_t capacity, uint8_t from_RAM); // прочитать новый формат
    int32_t load_fail(ErrorCatalog::Code code, uint8_t from_RAM, uint16_t cause = 0);       // ошибка загрузки настроек: в журнал ошибок (старт) или кодом возврата (файл)
    void    load_warn(SettingsDataCause cause, uint8_t from_RAM);       // замечание о загрузке без отказа
    int8_t  load_parts(void);                               // расписание, кеш профилей и текущий профиль, итог для читателей
    // Версия, по которой принимаются решения о СТАРЫХ форматах профилей и
    // расписания. Как только настройки сохранены новым форматом, Option.ver
    // становится 150, а профили и расписание могут остаться в прежней
    // раскладке - они пишутся отдельно и в другой момент. Спрашивать у них
    // Option.ver после этого бессмысленно, нужна эпоха ДО конверсии.
    // Выбор читателя по версии: байт на смещении 3 от начала блока.
    // Меньше 150 - старый формат, иначе новый. См. раздел 4.3 документа.
    int32_t load_all(uint8_t *buffer, uint16_t capacity);
    int8_t loadFromBuf(int32_t adr,byte *buf);// Считать настройки из буфера на входе адрес с какого, на выходе код ошибки (меньше нуля)
    int8_t save_motoHour();             // запись счетчиков теплового насоса в ЕЕПРОМ
    MotoHourLoad load_motoHour();             // чтение счетчиков теплового насоса в ЕЕПРОМ
    
  // ---- К Л А С С Ы ----
  // Датчики
    sensorTemp sTemp[TNUMBER];          // Датчики температуры
    #ifdef SENSOR_IP                    // Получение данных удаленного датчика
      sensorIP sIP[IPNUMBER];           // Массив удаленных датчиков
    #endif   
    sensorADC sADC[ANUMBER];            // Датчик аналоговый
    sensorDigitalInput sInput[INUMBER]; // Контактные датчики
    sensorFrequency sFrequency[FNUMBER]; // Частотные датчики
    
  // Устройства  исполнительные
    devRelay dRelay[RNUMBER];           // Реле
    #ifdef EEV_DEF
    devEEV dEEV;                        // ЭРВ
    #endif
    #ifdef FC_VACON
        devVaconFC dFC;                // Инвертор VACON
    #else
        devOmronMX2 dFC;               // Инвертор OMRON
    #endif
    #ifdef USE_ELECTROMETER_SDM
      devSDM dSDM;                      // Счетчик
    #endif

   // Сервис
   Message message;                     // Класс уведомления
   Profile Prof;                        // Текуший профиль
   Scheduler Schdlr;					// Расписание

   #ifdef MQTT
      clientMQTT clMQTT;                // MQTT клиент
   #endif
  // Сетевые настройки
    char*   get_network(char *var,char *ret);       // Получить параметр из строки
  //  inline uint16_t get_sizePacket() {return Network.sizePacket;} // Получить размер пакета при передаче
    inline uint16_t get_sizePacket() {return 2048;} // Получить размер пакета при передаче
    
    type_NetworkHP  *api_network()  { return &Network; }    // для таблицы параметров веб-API (HeatPumpSettings.cpp): поля сети приватные
    type_DateTimeHP *api_datetime() { return &DateTime; }   // то же для настроек времени
    uint8_t set_hashUser();                               // расчитать хеш для пользователя возвращает длину хеша
    uint8_t set_hashAdmin();                              // расчитать хеш для администратора возвращает длину хеша
    
   // Дата время
    boolean set_datetime(char *var, char *c);              //  Установить параметр дата и время из строки
    void    get_datetime(char *var,char *ret);             //  Получить параметр дата и время из строки
    IPAddress get_ip() { return Network.ip;}               //  Получить ip адрес
    IPAddress get_sdns() { return Network.sdns;}           //  Получить sdns адрес
    IPAddress get_subnet() { return Network.subnet;}       //  Получить subnet адрес
    IPAddress get_gateway() { return Network.gateway;}     //  Получить gateway адрес
    void set_ip(IPAddress ip) {Network.ip=ip;}             //  Установить ip адрес
    void set_sdns(IPAddress sdns) {Network.sdns=sdns;}     //  Установит sdns адрес
    void set_subnet(IPAddress subnet) {Network.subnet=subnet;}  //  Установит subnet адрес
    void set_gateway(IPAddress gateway) {Network.gateway=gateway;}//  Установит gateway адрес
    uint16_t get_port() {return Network.port;}             //  получить порт вебсервера
    inline uint16_t get_NetworkFlags() { return Network.flags; }
    uint16_t get_pingTime() {return Network.pingTime;}     //  получить время пингования сервера, 0 если не надо
    char *  get_pingAdr() {return Network.pingAdr;}         //  получить адрес сервера для пингования
    boolean get_NoPing() { return GETBIT(Network.flags,fNoPing);} //  Получить флаг блокировки пинга
    uint16_t get_netRtr() { return Rtr_Eff(Network.rtr);}  //  Таймаут повтора пакета сетевого чипа, мс
    boolean get_SockFast() { return GETBIT(Network.flags,fSockFast);} //  Получить флаг раскладки сокетов «быстрый сокет 0»
    char *  get_netMAC() {return MAC2String(Network.mac);}  //  получить мас адрес контроллера
    boolean get_DHCP() { return GETBIT(Network.flags,fDHCP);}    //  Получить использование DHCP
    byte *get_mac() { return Network.mac;}                 //  Получить mac адрес
    uint32_t socketRes() {return Diag.countResSocket;}      //  Получить число сбросов сокетов
    void add_socketRes() {Diag.countResSocket++;}          //  Добавить 1 к счетчику число сбросов сокетов
    uint32_t time_socketRes() {return Network.resSocket;}  //  Получить период сбросов сокетов
    uint32_t time_resW5200() {return Network.resW5200;}    //  Получить период сбросов W5200
    boolean get_fPass() { return GETBIT(Network.flags,fPass);}   //  Получить флаг необходимости идентификации
    boolean get_fInitW5200() { return GETBIT(Network.flags,fInitW5200);}  //  Получить флаг Контроля w5200
	inline  char* get_passUser() { return Network.passUser; }

  // Параметры ТН
   uint16_t get_delayRepeadStart(){return Option.delayRepeadStart;} // Получить время между повторными попытками старта
   void set_mode(MODE_HP b) {
       b = HouseModeAllowed(b, HouseOnlyHeat);
       if(Prof.SaveON.mode == b) return;
       Prof.SaveON.mode=b;
       revokeHeating(); // До возврата снять выход и решения прежнего режима.
   }
   void set_nextMode();                                     // Переключение на следующий режим работы отопления (последовательный перебор режимов)
   void set_profile();										// Установить рабочий профиль по текущему Prof
   int32_t switch_profile(int8_t num);                      // Сменить рабочий профиль: общий путь для расписания и веба (загрузка слота + set_profile)

   RULE_HP get_ruleCool(){return Prof.Cool.Rule;}           // Получить алгоритм охлаждения
   RULE_HP get_ruleHeat(){return Prof.Heat.Rule;}           // Получить алгоритм отопления
   boolean get_TargetCool(){return GETBIT(Prof.Cool.flags,fTarget);}  // Получить цель 0 - Дом 1 - Обратка
   boolean get_TargetHeat(){return GETBIT(Prof.Heat.flags,fTarget);}  // Получить цель 0 - Дом 1 - Обратка
   uint16_t get_timeCool(){return Prof.Cool.pid_time;}      // Получить время интегрирования охлаждения
   uint16_t get_timeHeat(){return Prof.Heat.pid_time;}      // Получить время интегрирования отопления
   uint16_t get_timeBoiler(){return Prof.Boiler.pid_time;}  // Получить время интегрирования ГВС
   
   int16_t get_targetTempCool();                           // Получить целевую температуру Охлаждения
   int16_t get_targetTempHeat();                           // Получить целевую температуру Отопления
   void    getTargetTempStr(char *rstr);					// Целевая температура в строку
   int16_t setTargetTemp(int16_t dt);                      // ИЗМЕНИТЬ целевую температуру
   int16_t setTempTargetBoiler(int16_t dt);                // ИЗМЕНИТЬ целевую температуру бойлера
   int16_t CalcTargetPID(type_settingHP &settings);			// Рассчитать подачу для PID
   boolean scheduleBoiler();                               // Проверить расписание бойлера true - нужно греть false - греть не надо

   // Опции ТН
   uint16_t get_pausePump() {return Option.pausePump;};                // Время паузы  насоса при выключенном компрессоре, секунды
   uint16_t get_workPump() {return Option.workPump;};                  // Время работы  насоса при выключенном компрессоре, секунды
   uint8_t  get_Beep() {return GETBIT(Option.flags,fBeep);};           // подача звуковых сигналов
   uint8_t  get_SDMultiBlock() {return GETBIT(Option.flags,fSDMultiBlock);};   // многоблочное чтение SD (CMD18)
   uint8_t  get_SaveON() {return GETBIT(Option.flags,fSaveON);}        // получить флаг записи состояния
   uint8_t  get_WebStoreOnSPIFlash() {return GETBIT(Option.flags,fWebStoreOnSPIFlash);}// получить флаг хранения веб морды на флеш диске
   boolean  set_WebStoreOnSPIFlash(boolean f) {if(f)SETBIT1(Option.flags,fWebStoreOnSPIFlash);else SETBIT0(Option.flags,fWebStoreOnSPIFlash);return GETBIT(Option.flags,fWebStoreOnSPIFlash);}// установить флаг хранения веб морды на флеш диске
   uint16_t get_maxBackupPower() {return Option.maxBackupPower;};      // Максимальная мощность при питании от генератора (Вт)
   uint8_t  get_BackupPower() {return GETBIT(Option.flags,fBackupPower);}// получить флаг использования генератора (ограничение мощности)
   boolean  set_BackupPower(boolean f) {
       if((get_BackupPower() != 0) == f) return f;
       if(f)SETBIT1(Option.flags,fBackupPower);else SETBIT0(Option.flags,fBackupPower);
       revokeHeating(); // Оба фронта меняют поколение; снятие генератора само не включает котёл.
       return GETBIT(Option.flags,fBackupPower);
   }
   boolean  is_BoilerHeaterAllowed() {return !GETBIT(Option.flags,fBackupPower);}// разрешен ли ТЭН бойлера: на генераторе он всегда запрещён (бойлер греет ТН)
#ifdef RBOILER
   boolean  is_boilerHeaterOnly() {return GETBIT(Prof.Boiler.flags,fBoilerHeaterOnly) && !GETBIT(Option.flags,fBackupPower) && dRelay[RBOILER].get_present();}// режим «бойлер греет только ТЭН» действует сейчас: флаг профиля, не на генераторе, реле ТЭНа есть
#else
   boolean  is_boilerHeaterOnly() {return false;}
#endif
#ifdef SGENERATOR
   void     check_fBackupPower(void) {
       const bool backup = sInput[SGENERATOR].get_Input() == sInput[SGENERATOR].get_alarmInput();
       if(backup != (get_BackupPower() != 0)) set_BackupPower(backup);
   }
#endif

   uint8_t  get_nStart() {return Option.nStart;};                      // получить максимальное число попыток пуска ТН
   uint8_t  get_sleep() {return Option.sleep;}                         //
   uint16_t get_flags() { return Option.flags; }					  // Все флаги
   void     updateNextion(bool need_init);                             // Обновить настройки дисплея
  
   inline void  set_HP_OFF(){SETBIT0(motoHour.flags,fMH_ON);Status.State=pOFF_HP;}// Сброс флага включения ТН
   inline void  set_HP_ON(){SETBIT1(motoHour.flags,fMH_ON);Status.State=pWORK_HP;}// Установка флага включения ТН
   inline bool  get_HP_ON() {return GETBIT(motoHour.flags,fMH_ON);}           // Получить значение флага включения ТН

   void     set_BoilerOFF(){SETBIT0(Prof.SaveON.flags,fBoilerON);}          // Выключить бойлер
   void     set_BoilerON() {SETBIT1(Prof.SaveON.flags,fBoilerON);}          // Включить бойлер
   boolean  get_BoilerON() {return GETBIT(Prof.SaveON.flags,fBoilerON);}    // Получить флаг включения бойлера
      
   void     set_startTime(uint32_t t){Prof.SaveON.startTime = t;}           // Запомить время включения ТН
   
   // Бойлер ТН
    int16_t get_boilerTempTarget();					          // Получить целевую температуру бойлера с учетом корректировки
    boolean get_Circulation(){return GETBIT(Prof.Boiler.flags,fCirculation);} // Нужно ли управлять циркуляционным насосом бойлера
    uint16_t get_CirculWork(){ return Prof.Boiler.Circul_Work; }            // Время  работы насоса ГВС секунды (fCirculation)
    uint16_t get_CirculPause(){ return Prof.Boiler.Circul_Pause;}           // Пауза в работе насоса ГВС  секунды (fCirculation)

      
   // Времена
   boolean get_updateNTP();                                // Получить флаг возможности синхронизации по NTP
   unsigned long get_saveTime(){return  DateTime.saveTime;}// Получить время сохранения текущих настроек
   char* get_serverNTP() {return DateTime.serverNTP;}      // Получить адрес сервера
   boolean  get_updateI2C(){return GETBIT(DateTime.flags,fUpdateI2C);}// Получить необходимость обновления часов I2C
   unsigned long timeNTP;                                  // Время обновления по NTP в тиках (0-сразу обновляемся)
   
   // Отметки времени ниже (кроме get_startTime) - время работы Uptime_s(), а не настенное (раздел 6.5): для показа даты - Uptime_ToWall
   inline uint32_t get_uptime() {return Uptime_s();}       // Получить время с последней перезагрузки в секундах
   uint32_t get_startDT(){return Uptime_ToWall(1, Uptime_s(), rtcSAM3X8.unixtime());}   // Настенные дата и время последней перезагрузки
   inline uint32_t get_startCompressor(){return startCompressor;} // Время работы при пуске компрессора, 0 - не было; нужно для старта ЭРВ
   inline uint32_t get_stopCompressor(){return stopCompressor;} // Время работы при останове компрессора, 0 - не было
   void set_stopCompressor() { stopCompressor = Uptime_s(); circulationCompressorStopped(); }
   uint32_t get_startTime(){return Prof.SaveON.startTime;} // Настенные дата и время пуска ТН (не компрессора!), хранятся в EEPROM
   inline uint32_t get_command_completed(){ return command_completed; } // Время работы при выполнении команды
   inline type_motoHour *get_motoHour(){ return &motoHour; }// Получить счетчики
     
   int8_t resetCount(boolean full);                          // Сборос сезонного счетчика моточасов
   void updateCount();                                     // Обновление счетчиков моточасов
   
  
    // Переменные
       
    int16_t  lastEEV;                                      // + значение шагов ЭРВ перед выключением  -1 - первое включение
    uint8_t num_repeat;                                   // + текущее число повторов пуска ТН
    
    
    DeferredStart deferredStart;                         // Срок пуска после сброса или аварии.
       
    bool startPump; // Разрешает плановую прокачку в паузе ТН. Текущую фазу хранит circulation.plan.
    type_SecurityHP Security;                              // хеш паролей
    boolean safeNetwork;                                   // Режим работы safeNetwork (сеть по умолчанию, паролей нет)
    boolean forceMinWeb;                                   // Грузить встроенную морду из кода, минуя SD и SPI-флеш.
                                                           // Только ОЗУ: аварийный режим обязан исчезать сам, поэтому
                                                           // настройку option_WebOnSPIFlash писать сюда НЕЛЬЗЯ.
      
   
    // Графики в памяти
    uint16_t get_tChart(){return Option.tChart;}           // Получить время накопления графиков в секундах
    void updateChart();                                    // обновить графики в памяти
    void clearChart();                                     // Очистить графики в памяти
    void get_listChart(char* ret, const char *delimiter);	       // получить список доступных графиков
    uint16_t get_chartRows() const { return chartRows; }
    uint32_t get_chartRevision() const { return chartRevision; }
    uint8_t chartObject(uint8_t index);
    static uint8_t chartDecimals(uint8_t object);
    bool readChartPoint(uint8_t index, uint16_t point, const CondensingChartSource &source, int32_t &value);
    void setChartSource(uint8_t index, const Charts_Mod_setup &setup);
    void refreshChartSources();
    volatile uint32_t chartRevision = 0;  // Меняется при сдвиге шкалы или настройке источников.
    volatile uint16_t chartRows = 0;      // Количество точек на общей шкале.
    CondensingChartSource get_condensingChartSource();    // тот же выбор датчика, что в get_temp_condensing()
    statChart Charts[sizeof(ChartsModSetup) / sizeof(ChartsModSetup[0]) + sizeof(ChartsConstSetup) / sizeof(ChartsConstSetup[0])];
    uint8_t Chart_PressTemp_PCON;
    uint8_t Chart_Temp_TCONOUT;
    uint8_t Chart_Temp_TCOMP;
    uint8_t Chart_Temp_TCONOUTG;
    uint8_t Chart_Temp_TCONING;
    uint8_t Chart_Temp_TEVAING;
    uint8_t Chart_Temp_TEVAOUTG;
    uint8_t Chart_Flow_FLOWCON;
    uint8_t Chart_Flow_FLOWEVA;

    int32_t powerOUT;                                       // Мощность выходная, Вт
    int32_t powerGEO;                                       // Мощность системы GEO, Вт
    int32_t power220;                                       // Мощность системы 220, Вт
    int32_t fullCOP;                                        // Полный СОР сотые
    int32_t COP;                                            // Чистый COP сотые
    
    // Удаленные датчики
    #ifdef SENSOR_IP
    boolean updateLinkIP();                    // Обновить ВСЕ привязки удаленных датчиков
    #endif        

   
 
    void Pumps(boolean b, uint16_t d);    // Включение/выключение насосов, задержка после включения msec
    uint8_t flags;						  // Рабочие флаги ТН

    int16_t get_temp_condensing(void);	    // Расчитать температуру конденсации
    int16_t get_temp_evaporating(void);		// Получить температуру кипения
    int16_t get_overcool(void);			    // Расчитать переохлаждение
    int8_t	Prepare_Temp(uint8_t bus);		// Запуск преобразования температуры
    // Настройки опций
    type_optionHP Option;                  // Опции теплового насоса

    uint8_t  NO_Power;					  // Нет питания основных узлов, 2 - нужно запустить после восстановления
    uint8_t  NO_Power_delay;
    boolean  HeatBoilerUrgently;		  // Срочно нужно ГВС
    void     set_HeatBoilerUrgently(boolean onoff);

  private:
    friend class devOmronMX2; // Драйвер Omron публикует отказ после собственного аварийного останова.
    friend class devVaconFC;  // Драйвер Vacon публикует отказ после собственного аварийного останова.
    // Публикует code после уже выполненного драйвером останова; доступен только двум инверторам.
    void record_StoppedError(ErrorCatalog::Code code, const char *device,
                             ErrorDetail detail = {}, const char *meaning = nullptr);
    void    StartResume(boolean start);    // Функция Запуска/Продолжения работы ТН - возвращает ок или код ошибки
    void    StopWait(boolean stop);        // Функция Останова/Ожидания ТН  - возвращает код ошибки
    int8_t  ResetFC();                     // Сброс инвертора, если он стоит в ошибке, проверяется наличие инвертора и проверка ошибки
    int16_t getPower(void);               // Получить мощность потребления ТН (нужно при ограничении мощности при питании от резерва)

    // Определяет режим работы компрессора И ПОПУТНО УПРАВЛЯЕТ ЭЛЕКТРОКОТЛОМ:
    // включает и выключает реле RHEAT по гистерезису и RBOILER в режиме турбо.
    MODE_HP EvaluateWorkMode();
    boolean configHP(MODE_HP conf);       // Конфигурация 4-х, 3-х ходового крана и включение насосов, выход - разрешение запуска компрессора
    boolean Switch_R4WAY(boolean fCool);  // Переключение реверсивного 4-х ходового клапана (true - охлаждение, false - нагрев), возврат true если переключили
    void    defrost();                    // Все что касается разморозки воздушника

    void dbg_after_load();                // Флаги отладки: из Option в зеркало dbgFlags
    void dbg_before_save();               // Флаги отладки: из зеркала в Option перед записью
    void resetSettingHP();                // Функция сброса настроек охлаждения и отопления
    void relayAllOFF();                   // Все реле выключить
    boolean boilerAddHeat(bool &resetHeater, bool &clearUrgent); // Запрос ТЭНа и отложенные действия.
    void finishSalmonella(const char *reason, bool completed); // Завершение с сохранением причины.
    boolean switchBoiler(boolean b);      // Переключение на нагрев бойлера ТН true-бойлер false-отопление/охлаждение
    boolean checkEVI();                   // Проверка и если надо включение EVI если надо то выключение возвращает состояние реле
    void buildClimateInput(ClimateIn &in, ClimateConsumer consumer); // Общий вход компрессорных режимов.
    MODE_COMP applyClimateOutput(const ClimateIn &in, const ClimateOut &out, ClimateConsumer consumer, const char *caller); // Общее исполнение.
    MODE_COMP UpdateHeat();               // Итерация нагрев  вход true - делаем, false - ТОЛЬКО проверяем выход что сделано или надо сделать
    MODE_COMP UpdateCool();               // Итерация охлаждение вход true - делаем, false - ТОЛЬКО проверяем выход что сделано или надо сделать
    MODE_COMP UpdateBoiler();             // Итерация управления бойлером возвращает что делать компрессору
    void compressorON();                  // попытка включить компрессор  с учетом всех защит
    bool startCancelled();                // ручной останов или смена состояния в ходе пуска
    bool waitWhileStarting(uint32_t ms);
    bool takeUpdateLock();                // ожидание замка UpdateHP с выходом по STOP
#ifdef EEV_DEF
    bool prepareEEVForStart();
#endif
    volatile bool compressorStartInFlight = false; // драйвер уже принял вызов ХОД
    // Возвращает режим контура для PEVA и PCON или pOFF вне отопления и ГВС.
    MODE_HP pressureWorkMode();
    // Возвращает допуск пуска по свежему PCON и состоянию верхней защиты.
    bool pressureAllowsStart();
    const char *failedRequiredPressureFilter(); // Имя датчика с отказом памяти, если он нужен управлению.
    PressureProtection pressureProtection; // Состояние защит давления и допуска повторного пуска.
    volatile bool boilerTempBlocked = false; // Блокировка ГВС, читается из задач управления и веба.
    CirculationState circulation; // только RAM, единственный учёт источников и выбега
    CircuitMeasurements<TNUMBER> circuitMeasurements; // Завершённые строгие температуры; только RAM, не EEPROM.
    HeatingDiagnostics heatingDiagnostics; // Состояние MODW и ограниченный буфер событий котла, только RAM.
    HeatingControlState heatingControl; // Отдельные памяти запроса, подачи и перепроверки расхода.
    uint32_t heatingRevision = 0; // Ревизия настроек последней оценки, отзывает старые автоматические ON.
    bool heatingFlowFault = false; // Авария из допуска передаётся сервису для регистрации вне IRQ.
    volatile MODE_HP heatNextMode = pOFF; // Последний выбранный следующий режим, отдельно от фактического.
    uint32_t heatingScanSequence = 0; // Цикл в момент последнего сканирования проводных датчиков.
    bool heatingScanSeen = false; // После сканирования провод требует нового цикла.
    volatile uint32_t heatGeneration = 0;     // Меняется при отзыве допуска и новом разрешённом пуске.
    volatile uint32_t heatStopGeneration = 0; // Только STOP/аварии: внутренние переходы пуска его не меняют.
    volatile bool heatStopped = true;        // При загрузке и после STOP нужен новый успешный StartResume.
    volatile bool heatChangingProfile = false; // Загрузка профиля не даёт ON ни по старым, ни по частичным данным.
    int16_t boilerTripLimit = 0;             // Предел TBOILER при срабатывании, в сотых °C.
    void compressorOFF();                 // попытка выключить компрессор  с учетом всех защит
    enum class BoilerDischargeResult { Completed, Interrupted };
    void finishBoilerDischarge(BoilerDischargeResult result, const char *reason); // Однократно закрыть интервал сброса тепла
    boolean check_compressor_pause();     // проверка на паузу между включениями
    int8_t check_crc16_eeprom(int32_t addr, uint16_t size);// Проверить контрольную сумму в EEPROM для данных на выходе ошибка, длина определяется из заголовка
    boolean setState(TYPE_STATE_HP st);   // установить состояние теплового насоса
          
    // Версия формата, действовавшая до перехода на новый. Нужна читателям
    // старых профилей и расписания: конверсия ставит Option.ver = 150, и без
    // этого поля сведения о прежней эпохе были бы потеряны. См. раздел 4.5
    // документа tools/settings-format.md.
    type_motoHour motoHour;               // Структура для хранения счетчиков запись каждый час
    type_motoHour motoHour_saved;
    TEST_MODE testMode;                   // Значение режима тестирования
    volatile TYPE_COMMAND command;        // Текущая команда управления ТН (pEMPTY - ничего не выполняется)
#ifdef EEV_DEF
    volatile bool eevServiceIssuing;
#endif
    CommandQueue cmdq;                    // Очередь команд, см. CommandQueue.h; все обращения под запретом прерываний
    type_status Status;                   // Описание состояния ТН

    // Ошибки и описания
    void copy_errorInfo(ErrorEventInfo &info, char *text, size_t size) const;
    ActiveError activeError{};             // Согласованное состояние активной аварии и останова
    WarningRecord lastWarning{};          // Снимок последнего предупреждения
    char lastWarningText[160]{};           // Операторский текст предупреждения без маркера и номера
    WarningEpisodes warningEpisodes{};    // Независимые ключи эпизодов для подавления чередующихся повторов
    NotifyRecent safetyWarnings{};        // Недавние правила межблокировок по источнику и причине
    uint8_t fSD;                          // Признак наличия SD карты: 0 - нет, 1 - есть, но пустая, 2 - есть, веб в наличии
    uint8_t fSPIFlash;                    // Признак наличия (физического) SPI флеш: 0 - нет, 1 - есть, но пустая, 2 - есть, веб в наличии
    boolean startWait;                    // Начало работы с ожидания
     
    // Различные времена
    type_DateTimeHP DateTime;             // структура где хранится все что касается времени и даты
    // Времена работы Uptime_s() (раздел 6.5), 0 - не было
    uint32_t startCompressor;             // пуск компрессора (для обеспечения минимального времени работы)
    uint32_t stopCompressor;              // останов компрессора (для обеспечения паузы)
    uint32_t offBoiler;                   // выключение нагрева ГВС ТН (необходимо для переключения на другие режимы на ходу)
    bool     dischargeActive = false;     // Идёт сброс тепла в СО
    uint32_t startDefrost;                // время срабатывания датчика разморозки
    uint8_t  defrostFails;                // сколько оттаек подряд не закончилось за DEFROST_WAIT_MAX
    uint32_t startSalmonella;             // время начала обеззараживания
    uint32_t doneSalmonella;              // время окончания прошлого цикла обеззараживания (0 - не было), не сохраняется
    uint32_t command_completed;			  // Время отработки команды
    boolean  compressor_in_pause;         // Компрессор в паузе
       
    // Сетевые настройки
    type_NetworkHP Network;                 // Структура для хранения сетевых настроек
  
    // Переменные пид регулятора Отопление
    PID_WORK_STRUCT pidw;
    unsigned long updatePidTime;          // время обновления ПИДа отопления
    
    // Переменные пид регулятора ГВС
    unsigned long updatePidBoiler;        // время обновления ПИДа ГВС
    boolean flagRBOILER;                  // true - идет или скоро может быть пойдет цикл догрева бойлера
    boolean heaterOnlyPrev;               // в прошлый раз режим «бойлер греет только ТЭН» действовал: при выходе из него реле ТЭНа гасится
    boolean onBoiler;                     // Если true то идет нагрев бойлера ТН (не ТЭНом)
    boolean onSalmonella;                 // Если true то идет Обеззараживание
    
  };


// Тепловой насос. Определён в Control.ino. Конструктора нет, инициализация -
// HP.initHeatPump() в setup().
extern HeatPump HP;
bool sensor_usable(sensorTemp &s);   // датчик есть в конфигурации и привязан (адрес или удалённый датчик); в DEMO всегда годен, см. HeatPump.cpp

// Лежит здесь: always_inline, и из отдельной единицы
// трансляции её иначе не позвать - компоновщику нечего вызывать. Зовут её
// расчёт перегрева, статистика и веб-API, то есть три разных модуля.
// Кеш сбрасывает sensorADC::Read (Temp = ERROR_TEMPERATURE при смене давления).
// Температура насыщения по датчику давления, СОТЫЕ градуса.
// Результат кешируется в самом объекте датчика: за один цикл опроса значение
// запрашивается несколько раз, а поиск идёт по таблице в 1080 элементов.
__attribute__((always_inline)) inline int16_t PressToTemp(const uint8_t sensor)
{
	if(HP.sADC[sensor].Temp != ERROR_TEMPERATURE) return HP.sADC[sensor].Temp;
	return HP.sADC[sensor].Temp = Freon_PressToTemp(HP.sADC[sensor].get_Value());
}

#endif
