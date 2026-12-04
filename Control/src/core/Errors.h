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

#ifndef Control_Errors_h
#define Control_Errors_h

#include <stdint.h>

// Идентификатор, номер, группа, источник, способ регистрации и описание события.
#define CONTROL_ERROR_ROWS(ROW) \
	ROW(TEMP_MIN, -1, SENSORS, "TEMP", Alarm, "температура ниже допустимой границы") \
	ROW(TEMP_MAX, -2, SENSORS, "TEMP", Alarm, "температура выше допустимой границы") \
	ROW(SENSOR_MISSING, -3, SENSORS, "SENSOR", AlarmOrWarning, "Нужный датчик отсутствует, не привязан или не настроен") \
	ROW(TEMP_READ, -4, SENSORS, "TEMP", Alarm, "Чтение датчика не удалось после повторов") \
	ROW(TEMP_BUS, -5, SENSORS, "TEMP", Alarm, "Отказ OneWire или мастера DS2482") \
	ROW(PRESS_RANGE_LOW, -6, SENSORS, "PRESS", Alarm, "Показание давления ниже диапазона датчика") \
	ROW(PRESS_RANGE_HIGH, -7, SENSORS, "PRESS", Alarm, "Показание давления выше диапазона датчика") \
	ROW(FLOW_LOW, -8, SENSORS, "FLOW", Alarm, "Поток ниже уставки или сработал датчик отсутствия протока SEVA") \
	ROW(DINPUT_ALARM, -9, SENSORS, "INPUT", Alarm, "Сработал аварийный дискретный вход") \
	ROW(EEV_LIMIT, -10, CONTROL, "EEV", Alarm, "Позиция ЭРВ вне диапазона. В деталях указывается направление") \
	ROW(EEV_CONFIG, -11, CONTROL, "EEV", Alarm, "Выбранное правило ЭРВ требует другой конфигурации датчиков") \
	ROW(EEV_DRIVER, -12, CONTROL, "EEV", Alarm, "Сработала диагностика драйвера ЭРВ") \
	ROW(COMP_START_BLOCKED, -13, CONTROL, "COMP", Alarm, "Попытка пуска компрессора при активной ошибке") \
	ROW(COMP_NO_PUMP, -14, CONTROL, "COMP", Alarm, "Попытка пуска компрессора при выключенном насосе") \
	ROW(HARD_STATE, -15, CONTROL, "SYS", Alarm, "Контроллер или оборудование находится в недопустимом состоянии") \
	ROW(TEMP_DELTA_CON, -16, CONTROL, "TEMP", Alarm, "Разность температур на конденсаторе выше допустимой") \
	ROW(DEFROST_TIMEOUT, -17, CONTROL, "SYS", Alarm, "Разморозка не завершилась в срок") \
	ROW(PID_FEED_LIMIT, -18, CONTROL, "TEMP", Alarm, "Превышен предел температуры подачи при регулировании") \
	ROW(SAFETY_INTERLOCK, -19, CONTROL, "SYS", Warning, "Правило межблокировки выявило недопустимую команду в режиме наблюдения") \
	ROW(INVERTER_FAULT, -20, INVERTER, "FC", Alarm, "Инвертор сообщил собственный отказ, его код успешно прочитан") \
	ROW(FC_TRIP, -21, INVERTER, "FC", Alarm, "Привод подтвердил аварийное отключение. Собственный код отказа недоступен") \
	ROW(FC_NO_LINK, -22, INVERTER, "FC", Alarm, "Подтверждена потеря связи с ранее доступным инвертором") \
	ROW(FC_INIT, -23, INVERTER, "FC", Alarm, "Инвертор не прошёл начальную проверку связи или контрольного обмена") \
	ROW(FC_STATE, -24, INVERTER, "FC", Alarm, "Привод вернул недопустимое рабочее состояние или показание") \
	ROW(FC_BLOCK, -25, INVERTER, "FC", Alarm, "Пуск запрещён из-за блокировки инвертора") \
	ROW(FC_RESET, -26, INVERTER, "FC", Alarm, "Привод не подтвердил снятие отказа при исправном обмене") \
	ROW(FC_CONFIG, -27, INVERTER, "FC", Alarm, "Некорректно настроен способ управления приводом") \
	ROW(FC_SETPOINT, -28, INVERTER, "FC", Alarm, "Прочитанная уставка привода не совпала с записанной") \
	ROW(COMP_NO_START, -29, INVERTER, "COMP", Alarm, "После команды и штатного времени разгона пуск не подтверждён") \
	ROW(COMP_NO_STOP, -30, INVERTER, "COMP", Alarm, "Вращение сохраняется после штатной последовательности останова") \
	ROW(MODBUS_EXCEPTION, -31, MODBUS_POWER, "MODBUS", AlarmOrWarning, "В корректном ответе устройство вернуло байт исключения") \
	ROW(MODBUS_EXCHANGE, -32, MODBUS_POWER, "MODBUS", AlarmOrWarning, "Отдельная операция обмена окончательно не выполнена из-за транспортного сбоя") \
	ROW(MODBUS_UNAVAILABLE, -33, MODBUS_POWER, "MODBUS", AlarmOrWarning, "Требуемый интерфейс отсутствует или не инициализирован") \
	ROW(MODBUS_BUSY, -34, MODBUS_POWER, "MODBUS", AlarmOrWarning, "Длительное или повторяющееся ожидание локального замка мешает обмену") \
	ROW(MODBUS_UNKNOWN, -35, MODBUS_POWER, "MODBUS", AlarmOrWarning, "Не удалось классифицировать внутренний статус драйвера") \
	ROW(POWER_VOLTAGE_HIGH, -36, MODBUS_POWER, "POWER", Alarm, "Напряжение выше допустимого") \
	ROW(VOLTAGE_LOW, -37, MODBUS_POWER, "POWER", Warning, "Напряжение SDM ниже настроенного предела") \
	ROW(POWER_HIGH, -38, MODBUS_POWER, "POWER", Alarm, "Потребляемая мощность выше допустимой") \
	ROW(CONFIG, -39, SETTINGS, "CFG", AlarmOrWarning, "Некорректная конфигурация. В деталях указывается устройство или параметр") \
	ROW(CONFIG_NO_WORK, -40, SETTINGS, "CFG", Alarm, "При запуске не включён ни один рабочий режим") \
	ROW(CONFIG_COMPRESSOR, -41, SETTINGS, "CFG", Alarm, "Компрессор отсутствует в конфигурации") \
	ROW(CONFIG_PUMP, -42, SETTINGS, "CFG", Alarm, "Требуемый насос отсутствует в конфигурации") \
	ROW(SETTINGS_WRITE, -43, SETTINGS, "I2C", Warning, "Ошибка записи или контрольного чтения настроек после записи") \
	ROW(SETTINGS_READ, -44, SETTINGS, "I2C", Alarm, "Не удалось прочитать настройки") \
	ROW(SETTINGS_DATA, -45, SETTINGS, "CFG", Alarm, "Некорректный заголовок, версия, длина, структура или CRC настроек") \
	ROW(SETTINGS_PARTS, -46, SETTINGS, "CFG", Alarm, "Не удалось загрузить расписание или профиль вместе с настройками") \
	ROW(PROFILE_WRITE, -47, SETTINGS, "I2C", Warning, "Не удалось сохранить профиль") \
	ROW(PROFILE_READ, -48, SETTINGS, "I2C", Alarm, "Не удалось прочитать профиль") \
	ROW(PROFILE_DATA, -49, SETTINGS, "CFG", Alarm, "Некорректная длина или CRC профиля") \
	ROW(MOTO_HOUR, -50, STORAGE_SYSTEM, "I2C", Warning, "Ошибка чтения или записи моточасов") \
	ROW(I2C_MEMORY, -51, STORAGE_SYSTEM, "I2C", Alarm, "Память I2C недоступна или отличается от ожидаемой") \
	ROW(JOURNAL, -52, STORAGE_SYSTEM, "I2C", Warning, "Не удалось открыть, прочитать или записать журнал") \
	ROW(SD, -53, STORAGE_SYSTEM, "SD", Warning, "Ошибка инициализации, чтения или записи SD-карты") \
	ROW(MEMORY, -54, STORAGE_SYSTEM, "SYS", Alarm, "Недостаточно памяти для данных") \
	ROW(RTOS, -55, STORAGE_SYSTEM, "SYS", Alarm, "Не удалось создать обязательную задачу или ресурс FreeRTOS") \
	ROW(RESET_LOOP, -56, STORAGE_SYSTEM, "SYS", Alarm, "Автопуск отменён после серии аварийных перезагрузок") \
	ROW(I2C_BUSY, -57, INFRASTRUCTURE, "I2C", Warning, "Длительная или повторяющаяся занятость мешает обмену I2C") \
	ROW(NET, -58, INFRASTRUCTURE, "NET", Warning, "Сработал действующий порог повторных восстановлений W5500") \
	ROW(PRESS_PROT_LOW, -59, STAGE_TWO, "PRESS", Alarm, "Рабочее давление на стороне низкого давления устойчиво ниже порога защиты") \
	ROW(PRESS_PROT_HIGH, -60, STAGE_TWO, "PRESS", Alarm, "Рабочее давление на стороне высокого давления достигло порога защиты") \
	ROW(EEV_SUPERHEAT_LOW, -61, STAGE_TWO, "EEV", Warning, "Подтверждён низкий перегрев хладагента на входе компрессора") \
	ROW(EEV_SUPERHEAT_HIGH, -62, STAGE_TWO, "EEV", Warning, "Перегрев хладагента устойчиво выше допустимого") \
	ROW(MQTT, -64, STAGE_TWO, "NET", Warning, "Подтверждён устойчивый отказ отправки MQTT") \
	ROW(NOTIFY, -65, STAGE_TWO, "NET", Warning, "Подтверждён отказ отправки по каналу почты или SMS") \
	ROW(TIME, -66, STAGE_TWO, "TIME", Warning, "Контроллер не располагает достоверным временем") \
	ROW(HEAP_LOW, -67, STAGE_TWO, "SYS", Warning, "Запас доступной памяти устойчиво ниже порога") \
	ROW(IO_BUS, -68, STAGE_TWO, "SYS", Warning, "Подтверждена серия сбоев SPI/DMA") \
	ROW(ABNORMAL_RESET, -69, STORAGE_SYSTEM, "SYS", LogOnly, "Аварийная перезагрузка контроллера")

namespace ErrorCatalog {

// Числовое представление кода для сохранения и передачи через интерфейсы.
using ErrCode = int8_t;

// Каждый код описан в CONTROL_ERROR_ROWS вместе с источником и способом регистрации.
enum class Code : ErrCode {
	kOK = 0, // Активного события нет.
#define ERROR_DEF(name, code, group, source, registration, description) k##name = code,
CONTROL_ERROR_ROWS(ERROR_DEF)
#undef ERROR_DEF
};

// Число строк каталога, вычисленное из того же списка, что и enum Code.
constexpr uint8_t kEntryCount = 0
#define ERROR_DEF(name, code, group, source, registration, description) + 1
CONTROL_ERROR_ROWS(ERROR_DEF)
#undef ERROR_DEF
;

// Возвращает номер события для числовых интерфейсов и результатов операций.
constexpr ErrCode ErrorNumber(Code code) { return static_cast<ErrCode>(code); }

// Функциональная принадлежность события.
enum class Group : uint8_t {
	SENSORS,        // Датчики и защиты
	CONTROL,        // ЭРВ, компрессор и управление ТН
	INVERTER,       // Инвертор, подтверждение пуска и останова
	MODBUS_POWER,   // Шина Modbus и питание
	SETTINGS,      // Настройки, конфигурация и профили
	STORAGE_SYSTEM,// Носители и системные ошибки
	INFRASTRUCTURE,// Сеть и шины контроллера
	STAGE_TWO      // Защиты и предупреждения второго этапа
};

// Допустимый способ регистрации события.
enum class Registration : uint8_t {
	Alarm,          // Допускает аварийный останов и активную ошибку
	Warning,        // Допускает предупреждение без аварийного останова
	AlarmOrWarning, // Допускает оба пути в зависимости от места проверки
	LogOnly         // Допускает только историческую запись в журнале
};

// Проверяет, допускает ли способ регистрации аварийный путь.
constexpr bool AllowsAlarm(Registration value)
{
	return value == Registration::Alarm || value == Registration::AlarmOrWarning;
}

// Проверяет, допускает ли способ регистрации предупреждение.
constexpr bool AllowsWarning(Registration value)
{
	return value == Registration::Warning || value == Registration::AlarmOrWarning;
}

// Метаданные одной строки каталога событий.
struct Entry {
	ErrCode code; // Отрицательный номер события
	Group group; // Функциональная группа
	Registration registration; // Разрешённые способы регистрации события
	const char *source; // Короткая метка источника
	const char *description; // Описание причины для оператора
};

// Возвращает запись для отрицательного кода из справочника, иначе nullptr.
const Entry *Find(ErrCode code);
// Возвращает запись по типизированному коду события либо nullptr.
const Entry *Find(Code code);
// Возвращает описание code либо fallback, если запись отсутствует в каталоге.
const char *DescriptionOr(Code code, const char *fallback);
// Возвращает запись по индексу index в порядке каталога, иначе nullptr.
const Entry *At(uint8_t index);
// Возвращает число строк справочника.
uint8_t Count();

}

#ifndef CONTROL_DEFINE_ERROR_CATALOG
#undef CONTROL_ERROR_ROWS
#endif

enum class EventLevel : uint8_t {
	Error,   // Аварийная причина или отказ защитного действия.
	Warning, // Предупреждение из каталога, в том числе только в журнале.
	Event    // Запись только в журнал, с кодом каталога или без него.
};

// Возвращает метку записи независимо от способа её вывода в журнал.
const char *EventMarker(EventLevel level);

// Вид исходных данных, приложенных к событию.
enum class ErrorDetailKind : uint8_t {
	None, // Дополнительных данных нет
	Fault, // Собственный код отказа привода
	OmronFault, // Код и состояние отказа Omron MX2
	Exception, // Байт исключения ведомого Modbus
	Transport, // Статус транспорта Modbus
	Local, // Внутренний статус контроллера обмена
	State, // Прочитанное состояние привода
};

// Типизированная диагностическая деталь события.
struct ErrorDetail {
	ErrorDetailKind kind; // Тип дополнительных данных
	uint16_t value; // Исходный код или состояние, заданное типом
	uint16_t state; // Состояние Omron в записи отказа
};

// Краткий снимок кода, причины и источника события.
struct ErrorEventInfo {
	ErrorCatalog::ErrCode code; // Номер события или 0 при отсутствии активной аварии
	ErrorDetail detail;         // Исходные данные устройства, если они подтверждены
	char source[16];            // Короткое имя устройства или операции
};

// Полный снимок события с текстом для оператора.
struct ErrorEvent : ErrorEventInfo {
	char text[161]; // Короткое описание для оператора без номера события
};

// Состояние текущей аварии контроллера.
struct ActiveError {
	volatile ErrorCatalog::ErrCode code; // Код активной аварии или 0 при её отсутствии.
	ErrorDetail detail; // Подтверждённые исходные данные устройства.
	char source[16]; // Короткое имя устройства или операции.
	char text[161]; // Операторское описание без номера события.
	bool stopFailed; // Аварийный останов привода не подтверждён.
};

// Очищает все поля state и оставляет операторский текст «OK». Значение не возвращает.
void ActiveErrorClear(ActiveError &state);

// Возвращает имя подтверждённого исходного кода для API и MQTT либо nullptr.
const char *ErrorDetailToken(ErrorDetailKind kind);

// Возвращает значение детали, сохраняя знак состояния привода.
int32_t ErrorDetailValue(ErrorDetail detail);

// Убирает неполный символ UTF-8 с конца строки после форматирования в ограниченный буфер.
void ErrorTrimUtf8(char *text);

// Категория результата обмена Modbus.
enum class ModbusKind : uint8_t {
	Success, // Запрос выполнен
	Exception, // Ведомый вернул валидное исключение
	Transport, // Ответ потерян или повреждён
	Busy, // Замок шины занят
	Unavailable, // Интерфейс недоступен
	Local, // Запрос отклонён внутри контроллера
	EchoMismatch, // Контрольное слово Omron не совпало
};

// Обработанный результат обмена и исходный статус.
struct ModbusResult {
	ModbusKind kind; // Классификация результата
	uint8_t raw; // Исходный байт статуса или исключения

	// Возвращает true при успешном обмене.
	bool Succeeded() const { return kind == ModbusKind::Success; }
	// Возвращает код каталога для границ, на которых нужен числовой результат операции.
	ErrorCatalog::Code Code() const;
	// Возвращает числовой код операции для целочисленного результата или API.
	ErrorCatalog::ErrCode Number() const { return ErrorNumber(Code()); }
};

// Состояние контроля связи с инвертором.
struct InverterLink {
	uint8_t failures; // Число последовательных транспортных сбоев
	uint32_t lastReply; // Монотонное время последнего валидного ответа, мс

	// По типу обмена обновляет число транспортных сбоев и время последнего ответа now.
	void Observe(ModbusKind kind, uint32_t now);
};

// Возвращает код события по типу Modbus. Для транспорта можно задать код по контексту.
ErrorCatalog::Code ModbusAlarm(ModbusKind kind, ErrorCatalog::Code transport = ErrorCatalog::Code::kMODBUS_EXCHANGE);

// Возвращает исходный байт результата с типом или пустые детали для локального статуса без байта.
ErrorDetail ModbusDetail(ModbusResult result);

// Проверяет, что счётчик вырос на один с previousCount до count и остался таким после чтения.
// Возвращает true, если fault ненулевой и счётчик подтверждает текущий отказ.
bool OmronCurrentFault(uint16_t previousCount, uint16_t count, uint16_t after, uint16_t fault);

// Предупреждение и данные, по которым различаются его причины.
struct WarningRecord {
	ErrorCatalog::ErrCode code; // Номер предупреждения или 0 при его отсутствии
	uint16_t cause; // Устойчивая причина для подавления повторов
	uint32_t time; // Время регистрации в секундах Unix
	char device[16]; // Короткое имя устройства, завершённое нулём
	ErrorDetail detail; // Исходные данные события или пустая деталь.

	// Возвращает ключ уведомления по номеру, причине, устройству и типизированной детали.
	uint32_t Subject() const
	{
		uint32_t hash = 2166136261u;
		hash = (hash ^ static_cast<uint8_t>(code)) * 16777619u;
		hash = (hash ^ cause) * 16777619u;
		hash = (hash ^ static_cast<uint8_t>(detail.kind)) * 16777619u;
		hash = (hash ^ detail.value) * 16777619u;
		hash = (hash ^ detail.state) * 16777619u;
		for(const char *p = device; *p; ++p)
			hash = (hash ^ static_cast<uint8_t>(*p)) * 16777619u;
		return hash & 0xFFFFFFu;
	}
};

// Последнее предупреждение для чтения из веб-задач. Владелец публикует поля вместе под IRQ.
struct WarningSnapshot {
	WarningRecord record{}; // Метаданные последнего предупреждения.
	char text[160]{}; // Операторский текст без маркера и номера.
};

struct WarningEpisodes {
	static constexpr uint8_t Capacity = 8; // Число одновременно запоминаемых причин предупреждений.
	uint32_t subjects[Capacity]{}; // Ключи текущих или недавно зарегистрированных эпизодов.
	uint8_t count{}; // Число заполненных элементов таблицы.
	uint8_t next{}; // Позиция замены самого старого ключа после заполнения таблицы.

	// Принимает ключ и признак нового эпизода. Возвращает true, если событие надо опубликовать.
	bool Open(uint32_t subject, bool newEpisode)
	{
		for(uint8_t i = 0; i < count; ++i)
			if(subjects[i] == subject) return newEpisode;
		if(count < Capacity) subjects[count++] = subject;
		else {
			subjects[next] = subject;
			next = static_cast<uint8_t>((next + 1) % Capacity);
		}
		return true;
	}
};

// Общий признак успешного результата операции
#define OK                  0          // Ошибок нет

// Возвращает признак критичности по коду события err из каталога.
bool Error_IsCritical(int8_t err);

// Обнуление счётчика повторных пусков (num_repeat). Прежде он обнулялся только ручным
// пуском и перезагрузкой: за месяцы работы nStart разнесённых во времени эпизодических
// ошибок останавливали ТН насовсем. Теперь после REPEAT_RESET_S непрерывной работы
// (pWORK_HP) без ошибки счёт начинается заново. Время - монотонные тики, а не часы:
// NTP не сдвигает окно. Окно перезапускается любой ошибкой, выходом из работы и
// самим повтором. true - пора обнулить (окно при этом начинается заново).
#define REPEAT_RESET_S    3600 // Выдержка перед очисткой счётчика повторных пусков, с.
// Монотонная отметка для сброса серии повторных пусков.
struct RepeatWatch {
	uint32_t since_ms; // Начало интервала работы без ошибок, монотонные миллисекунды.
};
bool Error_RepeatReset(RepeatWatch &w, uint8_t num_repeat, bool work_ok, uint32_t now_ms, uint32_t limit_ms);
// fails - сбоев подряд, since_ms - с последнего ответа, running - инвертор в работе.
// Потеря: сбоев не меньше max_fails ИЛИ молчание дольше max_ms_run (в работе)
// либо max_ms_idle (остановлен).
bool   Error_LinkLost(uint8_t fails, uint32_t since_ms, bool running,
                      uint8_t max_fails, uint32_t max_ms_run, uint32_t max_ms_idle);

// Что делать после критической ошибки
enum ERROR_ACTION : uint8_t {
	ERR_ACT_Stop,      // останов без попыток пуска
	ERR_ACT_Repeat,    // повторный пуск
};

/*
 * Решение о повторном пуске после ошибки.
 *
 * Режим приходит параметром, и обе ветки проходят тест: при сборке по умолчанию он
 * выключен и не собирается, поэтому через #ifdef проверить его было бы негде.
 *
 * stop_command_failed - команда аварийного останова не принята приводом
 * nStart      - разрешённое число повторных пусков, 0 - повторов нет
 * num_repeat  - сколько повторов уже сделано
 * no_restart  - включён режим NOT_RESTART_ON_CRITICAL_ERRORS
 * err         - код ошибки
 */
ERROR_ACTION Error_Decide(bool stop_command_failed, uint8_t nStart, uint8_t num_repeat,
                          bool no_restart, int8_t err);

#endif
