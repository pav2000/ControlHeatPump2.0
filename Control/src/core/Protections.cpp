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

#include "Protections.h"

// Применяет команду r к флагам источников flags.
// Возвращает изменённый байт состояния реле.
uint8_t Relay_ApplyStatus(uint8_t flags, int8_t r)
{
	if(r == fR_StatusAllOff) return flags & ~fR_StatusMask;
	if(r == 0) r = -fR_StatusMain;
	uint8_t bit = (uint8_t)(1 << (r > 0 ? r : -r));
	return r > 0 ? (flags | bit) : (flags & ~bit);
}

// Проверяет запрос on для выхода out по снимку s.
// Возвращает причину запрета или SAFETY_OK.
SAFETY_WHY Safety_Allow(SAFETY_OUT out, bool on, const SafetyState &s)
{
	switch(out) {
	case SAFE_COMP:
		if(on && !s.defrost && !(s.pump_in && s.pump_out)) return SAFETY_NO_PUMPS;
		break;
	case SAFE_PUMP_IN:
	case SAFE_PUMP_OUT:
		if(on || s.defrost) break;
		if(s.comp_on) return SAFETY_COMP_ON;
		if(s.since_comp_off < (out == SAFE_PUMP_IN ? s.overrun_in : s.overrun_out)) return SAFETY_OVERRUN;
		break;
	case SAFE_HEATER:
		if(on && !s.pump_out) return SAFETY_NO_FLOW;
		break;
	case SAFE_4WAY:
		if(s.comp_on) return SAFETY_COMP_ON;
		break;
	case SAFE_OTHER:
		break;
	}
	return SAFETY_OK;
}

// Принимает результат проверки межблокировки w.
// Возвращает постоянную строку для диагностики.
const char *Safety_WhyText(SAFETY_WHY w)
{
	switch(w) {
	case SAFETY_OK:       return "ok";
	case SAFETY_NO_PUMPS: return "pumps off";
	case SAFETY_COMP_ON:  return "compressor on";
	case SAFETY_OVERRUN:  return "pump overrun";
	case SAFETY_NO_FLOW:  return "no circulation";
	}
	return "?";
}

// Проверяет нижнюю границу давления на стабильном участке работы.
// Возвращает true один раз после подтверждения нового нарушения.
bool PressureProtection::ObserveLow(uint32_t now, uint8_t mode, uint32_t start, bool valid, int pressure,
	                                int trip, int recover, uint32_t stabilizeMs, uint32_t confirmMs, uint32_t maxGapMs)
{
	if(mode != lowMode || start != lowStart) {
		lowMode = mode;
		lowStart = start;
		lowSince = now;
		low = {};
		lowReady = false;
	}
	if(!mode) return false;
	if(!lowReady) {
		if(now - lowSince < stabilizeMs) return false;
		lowReady = true;
	}
	return low.Update(now, valid, pressure <= trip, pressure >= recover, confirmMs, maxGapMs);
}

// Проверяет верхнюю границу давления и запоминает последний отсчёт.
// Возвращает true при новом срабатывании защиты.
bool PressureProtection::ObserveHigh(uint32_t now, bool running, bool valid, int pressure,
	                                 int trip, int recover, uint32_t confirmMs, uint32_t maxGapMs)
{
	highValid = valid;
	highPressure = pressure;
	highAt = now;
	if(!running) high.pending = false;
	return high.Update(now, valid, running && pressure >= trip, pressure < recover, confirmMs, maxGapMs);
}

// Проверяет допуск пуска по свежести и уровню верхнего давления.
// Возвращает true, если пуск разрешён.
bool PressureProtection::CanStart(uint32_t now, bool applicable, int trip, uint32_t maxAgeMs) const
{
	if(high.reported) return false;
	return !applicable || (highValid && now - highAt <= maxAgeMs && highPressure < trip);
}

// Обновляет выдержку одной границы давления.
// Возвращает true при новом подтверждённом нарушении.
bool PressureProtection::LimitState::Update(uint32_t now, bool valid, bool outside, bool recovered,
	                                        uint32_t confirmMs, uint32_t maxGapMs)
{
	if(!valid || now - last > maxGapMs) pending = false;
	if(!valid) return false;
	last = now;
	if(recovered) reported = false;
	if(!outside || reported) {
		pending = false;
		return false;
	}
	if(!pending) {
		pending = true;
		since = now;
	}
	if(now - since < confirmMs) return false;
	reported = true;
	pending = false;
	return true;
}

// Обновляет контроль перегрева на входе компрессора.
// Возвращает новое предупреждение или None.
SuperheatEvent SuperheatWarning::Update(const SuperheatLimits &limits, uint32_t now, uint32_t start,
	                                    uint8_t mode, bool valid, int value)
{
	if(mode != workMode || start != compressorStart) {
		workMode = mode;
		compressorStart = start;
		modeSince = now;
		stabilized = false;
		pending = active = SuperheatEvent::None;
	}
	if(!mode) return SuperheatEvent::None;
	if(!stabilized) {
		if(now - modeSince < limits.stabilizeMs) return SuperheatEvent::None;
		stabilized = true;
	}
	if(!valid || now - lastSample > limits.maxSampleGapMs) pending = SuperheatEvent::None;
	if(!valid) return SuperheatEvent::None;
	lastSample = now;

	if((active == SuperheatEvent::Low && value >= limits.low + limits.hysteresis) ||
	   (active == SuperheatEvent::High && value <= limits.high - limits.hysteresis))
		active = SuperheatEvent::None;
	const auto side = value <= limits.low ? SuperheatEvent::Low :
	                  value >= limits.high ? SuperheatEvent::High : SuperheatEvent::None;
	if(side == SuperheatEvent::None || side == active) {
		pending = SuperheatEvent::None;
		return SuperheatEvent::None;
	}
	if(pending != side) {
		pending = side;
		violationSince = now;
	}
	const uint32_t confirm = side == SuperheatEvent::Low ? limits.lowConfirmMs : limits.highConfirmMs;
	if(now - violationSince < confirm) return SuperheatEvent::None;
	active = side;
	pending = SuperheatEvent::None;
	return active;
}

#include "HeatPump.h"
#include "Freon.h"
#include "../hw/Clock.h"
#include <SpiBus.h>

static uint32_t spiGeneration; // Меняется при ручном обнулении отображаемых счётчиков.

// Сбрасывает отображаемые счётчики SPI и помечает снимок для нового окна.
void ServiceWarningsResetSpi()
{
	const uint32_t irq = irqSave();
	spiBusStat.dmaTimeouts = 0;
	spiBusStat.dmaOverruns = 0;
	spiBusStat.dmaLate = 0;
	++spiGeneration;
	irqRestore(irq);
}

// Возвращает согласованный снимок счётчиков и поколения для сервисной задачи.
static SpiWarningSample readSpiWarningSample()
{
	const uint32_t irq = irqSave();
	const SpiWarningSample sample{{spiBusStat.busTimeouts, spiBusStat.dmaTimeouts,
	                               spiBusStat.dmaOverruns}, spiGeneration};
	irqRestore(irq);
	return sample;
}

// Проверяет память и статистику SPI, публикует подтверждённые сервисные предупреждения.
void ServiceWarningsPoll()
{
	const uint32_t now = Uptime_s();
	if(TIME_WARN_ENABLED) {
		static TimedWarning time; // Эпизод недостоверных часов.
		const bool trusted = ClockTimeTrusted(now);
		if(time.Update(now, !trusted, trusted, TIME_UNTRUSTED_CONFIRM_S, 0))
			HP.set_Warning(ErrorCatalog::Code::kTIME, "RTC", 0, nullptr, true);
	}
	if(HEAP_LOW_WARN_ENABLED) {
		static TimedWarning heap; // Эпизод малого запаса памяти.
		const int bytes = freeHeapReserve();
		if(heap.Update(now, bytes < HEAP_LOW_BYTES, bytes >= HEAP_RECOVER_BYTES,
		               HEAP_LOW_CONFIRM_S, HEAP_RECOVER_CONFIRM_S)) {
			char detail[64];
			m_snprintf(detail, sizeof(detail), "Свободно %d байт, порог %d", (int)bytes, HEAP_LOW_BYTES);
			HP.set_Warning(ErrorCatalog::Code::kHEAP_LOW, "RAM", 0, detail, true);
		}
	}
	if(IO_BUS_WARN_ENABLED) {
		static SpiWarning spi; // Счётчики последовательных неблагополучных окон.
		// Пороги для счётчиков тайм-аутов SPI, тайм-аутов DMA и переполнений DMA.
		static constexpr unsigned limits[] = {IO_BUS_TIMEOUT_LIMIT, IO_DMA_TIMEOUT_LIMIT,
		                                      IO_DMA_OVERRUN_LIMIT}; // Пороги в порядке снимка SPI.
		const uint8_t reason = spi.Update(now, readSpiWarningSample(), IO_BUS_WINDOW_S, limits, IO_BAD_WINDOWS);
		if(reason) {
			char detail[64];
			m_snprintf(detail, sizeof(detail), "Повторные сбои:%s%s%s",
			           reason & 1 ? " SPI timeout" : "", reason & 2 ? " DMA timeout" : "",
			           reason & 4 ? " SPI overrun" : "");
			HP.set_Warning(ErrorCatalog::Code::kIO_BUS, "SPI", reason, detail, true);
		}
	}
}

#if defined(EEV_DEF) && defined(TCOMPIN)
// Возвращает режим контроля перегрева при подтверждённой работе компрессора.
// Ноль означает останов, переход на охлаждение или оттайку.
uint8_t superheatWorkMode()
{
	if(!HP.is_compressor_on() || !HP.is_heating()) return 0;
	if(HP.dFC.get_present() && HP.dFC.get_frequency() <= 0) return 0;
	const uint8_t mode = HP.get_modWork() & ~pCONTINUE;
	return mode == pHEAT || mode == pBOILER ? mode : 0;
}

// Проверяет свежую пару TCOMPIN и PEVA для участка mode/start и пишет новый эпизод.
// valid подтверждает чтение обоих датчиков. Значения передаются в сотых.
void checkSuctionSuperheat(uint8_t mode, uint32_t start, bool valid, int16_t suction, int16_t pressure)
{
	static SuperheatWarning monitor; // Состояние подтверждения в задаче датчиков.
	static constexpr SuperheatLimits limits{ // Уставки и допустимый интервал между замерами.
		SUPERHEAT_LOW_CK, SUPERHEAT_HIGH_CK, SUPERHEAT_HYSTERESIS_CK,
		SUPERHEAT_LOW_CONFIRM_MS, SUPERHEAT_HIGH_CONFIRM_MS, SUPERHEAT_STABILIZE_MS,
		2 * TIME_READ_SENSOR
	};
	int value = 0;
	if(valid && mode) {
		const int16_t saturation = Freon_PressToTemp(pressure);
		valid = saturation > Freon_TempMin() && saturation < Freon_TempMax();
		value = static_cast<int>(suction) - saturation;
	}
	const auto event = monitor.Update(limits, GetTickCount(), start, mode, valid, value);
	if(event == SuperheatEvent::None) return;

	const bool low = event == SuperheatEvent::Low;
	char detail[48];
	m_snprintf(detail, sizeof(detail), "%.2d K %s %.2d K", value, low ? "<=" : ">=",
	           low ? limits.low : limits.high);
	HP.set_Warning(low ? ErrorCatalog::Code::kEEV_SUPERHEAT_LOW : ErrorCatalog::Code::kEEV_SUPERHEAT_HIGH,
	               "TCOMPIN", 0, detail, true);
}
#endif

// По текущему режиму и положению клапана определяет режим измерения PEVA и PCON.
// Возвращает отопление, ГВС или pOFF, если контроль неприменим.
MODE_HP HeatPump::pressureWorkMode()
{
	const MODE_HP mode = get_modWork() & ~pCONTINUE;
	return is_heating() && (mode == pHEAT || mode == pBOILER) ? mode : pOFF;
}

// Принимает признаки свежести PEVA и PCON и регистрирует подтверждённую аварию.
// Верхняя защита проверяется первой и обновляет допуск пуска даже при останове.
// Включённая защита без привязанного датчика не контролирует контур: пуск не блокируется
// (см. pressureAllowsStart), рассинхрон диагностируется одним предупреждением за эпизод.
void HeatPump::checkPressureProtection(bool lowFresh, bool highFresh)
{
	const uint32_t now = GetTickCount();
	constexpr uint32_t maxGapMs = 2 * TIME_READ_SENSOR; // Срок годности отсчёта давления.
	const MODE_HP mode = pressureWorkMode();
	const bool running = is_compressor_on();
	if(PRESS_PROT_HIGH_ENABLED) {
		// Статические флаги живут в задаче датчиков, состояние трогает одна задача.
		static bool highMissingWarned; // Один $WARN на эпизод отсутствия PCON.
		if(!sADC[PCON].get_present()) {
			if(!highMissingWarned) {
				highMissingWarned = true;
				set_Warning(ErrorCatalog::Code::kSENSOR_MISSING, "PCON", 0,
				            "Защита высокого давления включена, но датчик не привязан: контроль не работает", true);
			}
		} else {
			highMissingWarned = false;
			const int pressure = sADC[PCON].get_Value();
			const bool valid = highFresh && (mode != pOFF || (!running && is_heating()));
			const uint32_t irq = irqSave();
			const bool trip = pressureProtection.ObserveHigh(now, running && mode != pOFF, valid, pressure,
				PRESS_PROT_HIGH_CBAR, PRESS_PROT_HIGH_RECOVER_CBAR, PRESS_PROT_HIGH_CONFIRM_MS, maxGapMs);
			irqRestore(irq);
			if(trip) {
				char detail[48];
				m_snprintf(detail, sizeof(detail), "%.2d бар >= %.2d бар", pressure, PRESS_PROT_HIGH_CBAR);
				raise_Error(ErrorCatalog::Code::kPRESS_PROT_HIGH, "PCON", {}, detail);
				return;
			}
		}
	}
	if(PRESS_PROT_LOW_ENABLED) {
		static bool lowMissingWarned; // Как у верхней защиты: один $WARN на эпизод.
		if(!sADC[PEVA].get_present()) {
			if(!lowMissingWarned) {
				lowMissingWarned = true;
				set_Warning(ErrorCatalog::Code::kSENSOR_MISSING, "PEVA", 0,
				            "Защита низкого давления включена, но датчик не привязан: контроль не работает", true);
			}
		} else {
			lowMissingWarned = false;
			const bool confirmedRunning = running && (!dFC.get_present() || dFC.get_frequency() > 0);
			const bool valid = lowFresh && (!dFC.get_present() || dFC.get_err() == OK);
			const int pressure = sADC[PEVA].get_Value();
			if(pressureProtection.ObserveLow(now, confirmedRunning ? mode : pOFF, get_startCompressor(), valid, pressure,
			   PRESS_PROT_LOW_CBAR, PRESS_PROT_LOW_RECOVER_CBAR, PRESS_PROT_LOW_STABILIZE_MS,
			   PRESS_PROT_LOW_CONFIRM_MS, maxGapMs)) {
				char detail[48];
				m_snprintf(detail, sizeof(detail), "%.2d бар <= %.2d бар", pressure, PRESS_PROT_LOW_CBAR);
				raise_Error(ErrorCatalog::Code::kPRESS_PROT_LOW, "PEVA", {}, detail);
			}
		}
	}
}

// Отказ выделения буфера настроенного канала отличается от намеренного
// отсутствия датчика в конфигурации. Обязательность зависит от защит и ЭРВ.
const char *HeatPump::failedRequiredPressureFilter()
{
	bool needSuctionPressure = PRESS_PROT_LOW_ENABLED;
#ifdef EEV_DEF
	const auto rule = dEEV.get_ruleEEV();
	needSuctionPressure |= dEEV.get_present() && (rule == TEVAOUT_PEVA
#ifdef TCOMPIN
	                       || rule == TCOMPIN_PEVA
#endif
	                      );
#endif
	if(needSuctionPressure && sADC[PEVA].adcFilterFailed()) return sADC[PEVA].get_name();
	if(PRESS_PROT_HIGH_ENABLED && sADC[PCON].adcFilterFailed()) return sADC[PCON].get_name();
	return nullptr;
}

// Проверяет обязательные фильтры и последний отсчёт PCON.
// Возвращает true, если защита давления разрешает пуск.
bool HeatPump::pressureAllowsStart()
{
	if(failedRequiredPressureFilter()) return false;
	// Защита без привязанного датчика не может ни подтвердить, ни опровергнуть давление:
	// блокировать пуск бессмысленно (ТН остановится насовсем), рассинхрон диагностирует
	// checkPressureProtection().
	if(!PRESS_PROT_HIGH_ENABLED || !sADC[PCON].get_present()) return true;
	const uint32_t irq = irqSave();
	const bool allowed = pressureProtection.CanStart(GetTickCount(), pressureWorkMode() != pOFF,
	                                                  PRESS_PROT_HIGH_CBAR, 2 * TIME_READ_SENSOR);
	irqRestore(irq);
	return allowed;
}
