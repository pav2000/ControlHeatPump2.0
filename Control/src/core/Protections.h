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

#ifndef Control_Protections_h
#define Control_Protections_h

#include <stdint.h>

/*
 * Защиты выходов (раздел 6.2): чистая логика без железа (tests/test_safety.cpp).
 *
 * СОСТОЯНИЕ РЕЛЕ. Реле включает каждый источник своим битом: основной алгоритм и ручное
 * управление из API. Реле включено, если включено хоть одним. Выключение алгоритмом
 * снимает только его бит, ручное включение остаётся. Поэтому аварийный останов и общее
 * выключение снимают все биты (fR_StatusAllOff): иначе включённый вручную компрессор
 * переживал raise_Error.
 *
 * МЕЖБЛОКИРОВКИ. Safety_Allow решает, можно ли переключить выход при текущем состоянии ТН.
 * Правила (решение владельца 30.10):
 *   1. компрессор включается только при обоих насосах;
 *   2. насос не выключается под работающим компрессором и раньше выбега после его останова
 *      (входной - DELAY_BEFORE_STOP_IN_PUMP, выходной - Option.delayOffPump: те же величины,
 *      что выдерживает останов, иначе штатный останов попадал бы под запрет);
 *   3. ТЭН отопления включается только при насосе выходного контура;
 *   4. 4-ходовой клапан не переключается при работающем компрессоре.
 * Разморозка снимает правила 1 и 2: при оттайке горячим газом компрессор работает без насоса
 * выходного контура, при оттайке паром - и без вентилятора.
 *
 * Для конфигурации с RHEAT циркуляция контролируется действующим координатором:
 * запрет OFF насоса и перевода R3WAY во время нагрева/выбега выполняется до
 * изменения вывода. Остальные перечисленные правила сохраняют режим наблюдения.
 *
 * ЭТАП НАБЛЮДЕНИЯ. Пока отказ только пишется в журнал, переключение выполняется. Запрет включается,
 * когда журнал покажет, что штатная работа правил не нарушает.
 */

#define fR_StatusMain    1      // бит: включено основным алгоритмом
#define fR_StatusManual  3      // бит: включено вручную (API)
#define fR_StatusMask    ((1 << fR_StatusMain) | (1 << fR_StatusManual))
#define fR_StatusAllOff  -127   // выключить по всем источникам

// Флаги реле после команды r: fR_Status* - включить этим источником, -fR_Status* - выключить им,
// 0 - выключить алгоритмом, fR_StatusAllOff - выключить всеми. Остальные биты флагов не трогаются.
uint8_t Relay_ApplyStatus(uint8_t flags, int8_t r);

static_assert(fR_StatusMask < 0x100, "биты состояния реле лежат в байте флагов");

// Выход с точки зрения защит
enum SAFETY_OUT : uint8_t {
	SAFE_OTHER,    // Выход без специального ограничения.
	SAFE_COMP,     // Компрессор.
	SAFE_PUMP_IN,  // Насос входного контура.
	SAFE_PUMP_OUT, // Насос выходного контура.
	SAFE_HEATER,   // Электронагреватель.
	SAFE_4WAY      // Четырёхходовой клапан.
};

// Причина отказа, 0 - разрешено
enum SAFETY_WHY : uint8_t {
	SAFETY_OK,       // Переключение разрешено.
	SAFETY_NO_PUMPS, // Не включены требуемые насосы.
	SAFETY_COMP_ON,  // Компрессор работает.
	SAFETY_OVERRUN,  // Продолжается выбег насоса.
	SAFETY_NO_FLOW   // Циркуляция не подтверждена.
};

// Снимок состояния оборудования для проверки команды переключения.
struct SafetyState {
	bool     comp_on;            // компрессор работает (реле или инвертор)
	uint32_t since_comp_off;     // секунд с останова компрессора; останова не было - больше любого выбега
	bool     pump_in;            // насос входного контура включён
	bool     pump_out;           // насос выходного контура включён
	bool     defrost;            // идёт разморозка
	uint16_t overrun_in;         // выбег насоса входного контура после компрессора, с
	uint16_t overrun_out;        // выбег насоса выходного контура, с
};

// Можно ли переключить выход out в состояние on. Зовётся только при смене состояния.
SAFETY_WHY  Safety_Allow(SAFETY_OUT out, bool on, const SafetyState &s);
const char *Safety_WhyText(SAFETY_WHY w);

// Независимые проверки низкого и высокого рабочего давления.
class PressureProtection {
public:
	// Проверяет низкое давление pressure в сотых бара по свежим отсчётам valid.
	// mode и start задают участок работы, нулевой mode сбрасывает его.
	// Возвращает true один раз при подтверждении нарушения после стабилизации.
	bool ObserveLow(uint32_t now, uint8_t mode, uint32_t start, bool valid, int pressure,
	                int trip, int recover, uint32_t stabilizeMs, uint32_t confirmMs, uint32_t maxGapMs);

	// Принимает PCON pressure и valid в момент now, в том числе на остановленном ТН.
	// running разрешает подтверждать аварию. Возвращает true при новом срабатывании.
	bool ObserveHigh(uint32_t now, bool running, bool valid, int pressure,
	                 int trip, int recover, uint32_t confirmMs, uint32_t maxGapMs);

	// Возвращает допуск пуска на момент now. applicable означает режим контроля PCON.
	// trip — верхний порог, maxAgeMs — срок годности последнего измерения.
	bool CanStart(uint32_t now, bool applicable, int trip, uint32_t maxAgeMs) const;

private:
	struct LimitState {
		uint32_t since = 0;  // Начало непрерывного нарушения.
		uint32_t last = 0;   // Время последнего достоверного отсчёта.
		bool pending = false;  // Идёт подтверждение нарушения.
		bool reported = false; // Авария зарегистрирована, восстановления ещё не было.

		// Возвращает true при новом нарушении outside по достоверным отсчётам valid.
		// recovered снимает зарегистрированное состояние. Время и интервалы в миллисекундах.
		bool Update(uint32_t now, bool valid, bool outside, bool recovered,
		            uint32_t confirmMs, uint32_t maxGapMs);
	};

	LimitState low;  // Подтверждение нижней границы и восстановление.
	LimitState high; // Подтверждение верхней границы и блокировка пуска.
	uint32_t lowStart = 0; // Метка пуска компрессора для нижней защиты.
	uint32_t lowSince = 0; // Начало стабилизации в текущем режиме.
	uint8_t lowMode = 0;   // Режим нижней защиты, ноль вне контроля.
	bool lowReady = false; // Выдержка стабилизации пройдена.
	uint32_t highAt = 0;   // Время последнего опроса PCON.
	int highPressure = 0;  // Последний отсчёт PCON в сотых бара.
	bool highValid = false; // Последний отсчёт свежий и пригоден для допуска пуска.
};

// Новое предупреждение о перегреве на входе компрессора.
enum class SuperheatEvent : uint8_t {
	None, // Нового предупреждения нет.
	Low,  // Подтверждён низкий перегрев.
	High  // Подтверждён высокий перегрев.
};

// Пороги и временные интервалы контроля перегрева.
struct SuperheatLimits {
	int low;                  // Нижний порог, сотые кельвина.
	int high;                 // Верхний порог, сотые кельвина.
	int hysteresis;           // Отступ от порога для восстановления, сотые кельвина.
	uint32_t lowConfirmMs;    // Выдержка нижнего порога.
	uint32_t highConfirmMs;   // Выдержка верхнего порога.
	uint32_t stabilizeMs;     // Задержка после пуска и смены режима.
	uint32_t maxSampleGapMs;  // Наибольший допустимый интервал между измерениями.
};

class SuperheatWarning {
public:
	// Проверяет перегрев value по limits в момент now. start и mode задают участок работы.
	// mode == 0 означает останов или неподдерживаемый режим, valid подтверждает свежий замер.
	// Возвращает предупреждение только при подтверждении нового эпизода.
	SuperheatEvent Update(const SuperheatLimits &limits, uint32_t now, uint32_t start,
	                      uint8_t mode, bool valid, int value);

private:
	uint32_t compressorStart = 0; // Метка текущего пуска компрессора.
	uint32_t modeSince = 0;       // Начало работы в текущем режиме.
	uint32_t lastSample = 0;      // Время последнего достоверного измерения.
	uint32_t violationSince = 0;  // Начало подтверждения нарушения.
	uint8_t workMode = 0;         // Режим участка работы, ноль вне контроля.
	bool stabilized = false;     // Выдержка стабилизации завершена.
	SuperheatEvent pending = SuperheatEvent::None; // Граница на подтверждении.
	SuperheatEvent active = SuperheatEvent::None;  // Уже зарегистрированная граница.
};

// Итог одного топика или полного цикла MQTT.
enum class MqttResult : uint8_t {
	Ok,          // Все запрошенные публикации прошли.
	Connect,     // Сеть недоступна или соединение отклонено.
	Publish,     // Брокеру не удалось отправить топик.
	Skipped      // Отправка не началась из-за локальной занятости или подготовки данных.
};

struct MqttFailureSeries {
	uint16_t failures = 0; // Последовательные неудачные циклы до отключения.
	bool warned = false;   // Предупреждение серии уже зарегистрировано.

	// Принимает итог цикла и лимит, возвращает true при необходимости отключить отправку.
	bool Update(MqttResult result, uint16_t limit)
	{
		if(result == MqttResult::Ok) {
			failures = 0;
			warned = false;
			return false;
		}
		if(result == MqttResult::Skipped) return false;
		if(++failures < limit) return false;
		failures = 0;
		return true;
	}
};

struct NotifyFailureSeries {
	uint8_t warned = 0; // Каналы, по которым уже зарегистрирован окончательный отказ.

	// Обновляет серию по окончательному исходу канала ch, возвращает true при новом отказе.
	bool Update(uint8_t ch, bool ok)
	{
		if(ok) {
			warned &= ~ch;
			return false;
		}
		if(warned & ch) return false;
		warned |= ch;
		return true;
	}
};

struct TimedWarning {
	uint32_t since = 0;   // Начало непрерывного нарушения или восстановления, с.
	bool pending = false; // Выдержка началась.
	bool active = false;  // Предупреждение зарегистрировано.

	// Проверяет нарушение bad и восстановление good в момент now.
	// Выдержки в секундах. true означает новое предупреждение.
	bool Update(uint32_t now, bool bad, bool good, uint32_t tripS, uint32_t recoverS)
	{
		if(!(active ? good : bad)) {
			pending = false;
			return false;
		}
		if(!pending) {
			since = now;
			pending = true;
		}
		if(now - since < (active ? recoverS : tripS)) return false;
		pending = false;
		active = !active;
		return active;
	}
};

// Согласованный снимок накопительных счётчиков SPI/DMA.
struct SpiWarningSample {
	uint32_t counts[3];   // Таймауты шины, таймауты DMA, переполнения DMA.
	uint32_t generation;  // Поколение счётчиков после ручного сброса.
};

class SpiWarning {
public:
	// Закрывает окно по снимку sample в момент now. windowS задаёт длину окна.
	// limits задают пределы трёх счётчиков, windows — выдержку в окнах.
	// Возвращает маску причин нового предупреждения, иначе ноль.
	uint8_t Update(uint32_t now, const SpiWarningSample &sample, uint32_t windowS,
	               const unsigned (&limits)[3], unsigned windows)
	{
		if(!ready || sample.generation != base.generation || now - since >= 2 * windowS) {
			ready = true;
			base = sample;
			since = now;
			for(auto &n : streak) n = 0;
			return 0;
		}
		if(now - since < windowS) return 0;
		uint8_t reasons = 0;
		bool bad = false;
		for(unsigned i = 0; i < 3; ++i) {
			const bool exceeded = sample.counts[i] - base.counts[i] >= limits[i];
			bad |= exceeded;
			if(exceeded) {
				if(streak[i] < windows) ++streak[i];
				if(streak[i] >= windows) reasons |= 1 << i;
			} else streak[i] = 0;
		}
		base = sample;
		since = now;
		if(!bad) active = false;
		if(active || !reasons) return 0;
		active = true;
		return reasons;
	}

private:
	SpiWarningSample base{}; // Снимок на начало текущего окна.
	unsigned streak[3]{};    // Последовательные плохие окна по каждому типу.
	uint32_t since = 0;      // Начало текущего окна, с.
	bool ready = false;      // Начальный снимок получен.
	bool active = false;     // Предупреждение серии уже зарегистрировано.
};

// Проверяет календарную дату в диапазоне внешнего RTC. Возвращает true для допустимой даты.
inline bool ServiceDateValid(int day, int month, int year)
{
	static constexpr uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}; // Длины месяцев.
	return year >= 2000 && year <= 2099 && month >= 1 && month <= 12 && day >= 1 &&
	       day <= days[month - 1] + (month == 2 && year % 4 == 0);
}

class ServiceClockTrust {
public:
	// Подтверждает установку часов в момент now по проверенному источнику.
	void Confirm(uint32_t now)
	{
		confirmed = true;
		confirmedAt = progressAt = now;
		manualFields = 0;
	}

	// Учитывает ручную установку даты или времени. Возвращает итог достоверности часов.
	bool Manual(bool date, uint32_t now)
	{
		manualFields |= date ? 1 : 2;
		if(manualFields == 3) Confirm(now);
		return confirmed;
	}

	// Проверяет календарь valid и ход часов wall в момент now, возвращает достоверность.
	bool Trusted(uint32_t now, uint32_t wall, bool valid)
	{
		if(wall != lastWall || now == confirmedAt) progressAt = now;
		lastWall = wall;
		if(!valid || now - progressAt >= maxStallS) {
			if(confirmed) manualFields = 0;
			confirmed = false;
		}
		return confirmed;
	}

private:
	static constexpr uint32_t maxStallS = 5; // Остановка секундного счётчика при опросе раз в секунду.
	uint32_t confirmedAt = 0; // Монотонное время подтверждения источника.
	uint32_t progressAt = 0;  // Момент последнего изменения часов.
	uint32_t lastWall = 0;    // Последнее прочитанное настенное время.
	uint8_t manualFields = 0; // Вручную установленные дата и время.
	bool confirmed = false;  // Время подтверждено и часы продолжают идти.
};

// Выполняет один опрос предупреждений времени, памяти и SPI/DMA из сервисной задачи.
void ServiceWarningsPoll();
// Сбрасывает отображаемые счётчики SPI и начинает новое окно наблюдения.
void ServiceWarningsResetSpi();

// Возвращает текущий режим измерения перегрева по состоянию компрессора.
uint8_t superheatWorkMode();
// Оценивает свежую пару давления и температуры и публикует новый эпизод предупреждения.
void checkSuctionSuperheat(uint8_t mode, uint32_t start, bool valid, int16_t suction, int16_t pressure);

#endif
