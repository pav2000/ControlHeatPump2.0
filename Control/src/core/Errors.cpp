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

#define CONTROL_DEFINE_ERROR_CATALOG
#include "Errors.h"
#undef CONTROL_DEFINE_ERROR_CATALOG
#include <stddef.h>

namespace ErrorCatalog {

// Метаданные ошибок в порядке от -1 к последнему коду.
static constexpr Entry catalog[] = {
#define ERROR_DEF(name, code, group, source, registration, description) \
	{code, Group::group, Registration::registration, source, description},
CONTROL_ERROR_ROWS(ERROR_DEF)
#undef CONTROL_ERROR_ROWS
#undef ERROR_DEF
};

// Число записей, доступных по отрицательному коду.
static constexpr size_t count = sizeof(catalog) / sizeof(catalog[0]);
static_assert(count == kEntryCount, "Error catalog count differs from Code list");
static_assert(count <= UINT8_MAX, "Error catalog index does not fit uint8_t");
static_assert(catalog[count - 1].code >= INT8_MIN, "Error catalog code does not fit ErrCode");

// Проверяет уникальность и строгое убывание отрицательных номеров начиная с index.
// Возвращает true, если оставшиеся записи упорядочены.
constexpr bool IsOrdered(size_t index)
{
	return index == count ||
	       (catalog[index].code < (index == 0 ? 0 : catalog[index - 1].code) &&
	        IsOrdered(index + 1));
}

static_assert(IsOrdered(0), "Invalid error catalog order");

// Возвращает запись по отрицательному коду или nullptr для отсутствующего кода.
const Entry *Find(ErrCode code)
{
	if(code >= 0) return nullptr;
	for(const auto &entry : catalog) {
		if(entry.code == code) return &entry;
		if(entry.code < code) break;
	}
	return nullptr;
}

// Возвращает запись по индексу index в порядке каталога, иначе nullptr.
const Entry *At(uint8_t index)
{
	return index < count ? &catalog[index] : nullptr;
}

// Возвращает число строк справочника.
uint8_t Count()
{
	return kEntryCount;
}

// Преобразует типизированный код события в номер каталога.
// Возвращает запись либо nullptr для отсутствующего кода.
const Entry *Find(Code code)
{
	return Find(ErrorNumber(code));
}

// Ищет описание по коду события.
// Возвращает указатель на описание либо переданный fallback.
const char *DescriptionOr(Code code, const char *fallback)
{
	const Entry *entry = Find(code);
	return entry ? entry->description : fallback;
}

}

// Принимает уровень события level.
// Возвращает постоянную метку для журналирования.
const char *EventMarker(EventLevel level)
{
	return level == EventLevel::Error ? "$ERROR" : level == EventLevel::Warning ? "$WARN" : "$EVENT";
}

// Сбрасывает признаки активной ошибки в state.
// Оставляет операторский текст «OK» и ничего не возвращает.
void ActiveErrorClear(ActiveError &state)
{
	state.code = 0;
	state.detail = {};
	state.source[0] = 0;
	state.text[0] = 'O'; state.text[1] = 'K'; state.text[2] = 0;
	state.stopFailed = false;
}

// Принимает вид диагностической детали kind.
// Возвращает её метку для API и MQTT либо nullptr.
const char *ErrorDetailToken(ErrorDetailKind kind)
{
	switch(kind) {
	case ErrorDetailKind::Fault: return "FAULT";
	case ErrorDetailKind::OmronFault: return "FAULT";
	case ErrorDetailKind::Exception: return "EXC";
	case ErrorDetailKind::Transport: return "RX";
	case ErrorDetailKind::Local: return "LOCAL";
	case ErrorDetailKind::State: return "STATE";
	default: return nullptr;
	}
}

// Принимает диагностическую деталь привода.
// Возвращает значение, сохраняя знак состояния привода.
int32_t ErrorDetailValue(ErrorDetail detail)
{
	return detail.kind == ErrorDetailKind::State ? static_cast<int16_t>(detail.value) : detail.value;
}

// Проверяет последний символ в строке text после форматирования.
// Удаляет неполный символ UTF-8 на месте и ничего не возвращает.
void ErrorTrimUtf8(char *text)
{
	char *end = text;
	while(*end) ++end;
	if(end == text) return;
	char *lead = end - 1;
	while(lead > text && (static_cast<uint8_t>(*lead) & 0xC0) == 0x80) --lead;
	const uint8_t byte = static_cast<uint8_t>(*lead);
	const int width = byte < 0x80 ? 1 : byte < 0xE0 ? 2 : byte < 0xF0 ? 3 : 4;
	if(end - lead < width) *lead = 0;
}

// Принимает результат обмена kind и время now.
// Обновляет число транспортных сбоев и время последнего валидного ответа.
void InverterLink::Observe(ModbusKind kind, uint32_t now)
{
	switch(kind) {
	case ModbusKind::Transport:
		if(failures < UINT8_MAX) ++failures;
		break;
	case ModbusKind::Success:
	case ModbusKind::Exception:
	case ModbusKind::EchoMismatch:
		failures = 0;
		lastReply = now;
		break;
	default: break;
	}
}

// Сопоставляет результату kind код события Modbus.
// Для транспортного сбоя возвращает переданный код transport.
ErrorCatalog::Code ModbusAlarm(ModbusKind kind, ErrorCatalog::Code transport)
{
	switch(kind) {
	case ModbusKind::Exception: return ErrorCatalog::Code::kMODBUS_EXCEPTION;
	case ModbusKind::Transport: return transport;
	case ModbusKind::Busy: return ErrorCatalog::Code::kMODBUS_BUSY;
	case ModbusKind::Unavailable: return ErrorCatalog::Code::kMODBUS_UNAVAILABLE;
	case ModbusKind::EchoMismatch: return ErrorCatalog::Code::kFC_INIT;
	default: return ErrorCatalog::Code::kMODBUS_UNKNOWN;
	}
}

// Читает результат текущей операции Modbus.
// Возвращает код каталога или kOK при успехе.
ErrorCatalog::Code ModbusResult::Code() const
{
	return Succeeded() ? ErrorCatalog::Code::kOK : ModbusAlarm(kind);
}

// Принимает результат Modbus и извлекает подтверждённый исходный байт.
// Возвращает деталь с её типом либо пустую деталь, если исходного байта нет.
ErrorDetail ModbusDetail(ModbusResult result)
{
	switch(result.kind) {
	case ModbusKind::Exception: return {ErrorDetailKind::Exception, result.raw, 0};
	case ModbusKind::Transport: return {ErrorDetailKind::Transport, result.raw, 0};
	case ModbusKind::Local: return {ErrorDetailKind::Local, result.raw, 0};
	default: return {};
	}
}

// Проверяет, что счётчик вырос на один с previousCount до count и остался таким после чтения.
// Возвращает true, если fault ненулевой и счётчик подтверждает текущий отказ.
bool OmronCurrentFault(uint16_t previousCount, uint16_t count, uint16_t after, uint16_t fault)
{
	return previousCount < 65530 && count == previousCount + 1 && after == count && fault != 0;
}

// Возвращает true, если код err требует остановки при запрете повтора критической ошибки.
bool Error_IsCritical(int8_t err)
{
	return err == ErrorNumber(ErrorCatalog::Code::kCOMP_START_BLOCKED);
}

// По состоянию ТН, результату останова и лимиту повторов выбирает останов или повторный пуск.
// stop_command_failed запрещает повтор при отказе команды, err задаёт политику критичности.
ERROR_ACTION Error_Decide(bool stop_command_failed, uint8_t nStart, uint8_t num_repeat,
                          bool no_restart, int8_t err)
{
	if(stop_command_failed) return ERR_ACT_Stop;              // привод не принял команду останова
	if(nStart == 0) return ERR_ACT_Stop;                      // повторные пуски запрещены
	if(no_restart && Error_IsCritical(err)) return ERR_ACT_Stop;
	return num_repeat < nStart ? ERR_ACT_Repeat : ERR_ACT_Stop;
}

// По числу сбоев fails и длительности since_ms проверяет предел max_fails или тайм-аут max_ms_run/max_ms_idle по running. Возвращает true при потере связи.
bool Error_LinkLost(uint8_t fails, uint32_t since_ms, bool running,
                    uint8_t max_fails, uint32_t max_ms_run, uint32_t max_ms_idle)
{
	if(fails >= max_fails) return true;
	return since_ms > (running ? max_ms_run : max_ms_idle);
}

// По num_repeat и work_ok обновляет отсчёт w на момент now_ms. Возвращает true по истечении limit_ms непрерывной работы без ошибок.
bool Error_RepeatReset(RepeatWatch &w, uint8_t num_repeat, bool work_ok, uint32_t now_ms, uint32_t limit_ms)
{
	if(!work_ok || num_repeat == 0) { w.since_ms = now_ms; return false; }   // окно идёт только при работе без ошибок и с ненулевым счётом
	if((uint32_t)(now_ms - w.since_ms) < limit_ms) return false;            // разность беззнаковая: переход тиков через ноль не ломает отсчёт
	w.since_ms = now_ms;
	return true;
}

#include "HeatPump.h"

// Копирует текст из источника длиной capacity в необязательный буфер out на size байт.
// Ограничивает копию обеими ёмкостями и завершает целым символом UTF-8. Результата нет.
static void copyErrorText(char *out, size_t size, const char *source, size_t capacity)
{
	if(!out || !size) return;
	const size_t count = size < capacity ? size : capacity;
	memcpy(out, source, count);
	out[count - 1] = '\0';
	ErrorTrimUtf8(out);
}

// Копирует в info метаданные активной аварии и при наличии text её строку размером до size байт.
// Метаданные и текст читаются под одним запретом прерываний. Результат выдаётся через буферы.
void HeatPump::copy_errorInfo(ErrorEventInfo &info, char *text, size_t size) const
{
	const uint32_t irq = irqSave();
	info.code = activeError.code;
	info.detail = info.code ? activeError.detail : ErrorDetail{};
	if(info.code) {
		memcpy(info.source, activeError.source, sizeof(info.source));
		copyErrorText(text, size, activeError.text, sizeof(activeError.text));
	} else {
		info.source[0] = 0;
		if(text && size) text[0] = 0;
	}
	irqRestore(irq);
}

// Принимает выходную запись event и заполняет её снимком метаданных и текста активной аварии.
// Оба поля читаются согласованно, возвращаемого значения нет.
void HeatPump::get_errorEvent(ErrorEvent &event) const
{
	copy_errorInfo(event, event.text, sizeof(event.text));
}

// Возвращает согласованный снимок метаданных активной аварии; если text задан, копирует туда
// её текст. Код и текст всегда от одной аварии - один захват. В отличие от get_errorEvent
// не требует ErrorEvent (188 байт) на стеке вызывающего.
ErrorEventInfo HeatPump::get_errorInfo(char *text, size_t size) const
{
	ErrorEventInfo info{};
	copy_errorInfo(info, text, size);
	return info;
}

// Возвращает снимок последнего предупреждения. В буфер text ёмкостью size копирует текст при его наличии.
// Запись и текст читаются под одним запретом прерываний.
WarningRecord HeatPump::get_lastWarning(char *text, size_t size) const
{
	const uint32_t irq = irqSave();
	const WarningRecord snapshot = lastWarning.record;
	copyErrorText(text, size, lastWarning.text, sizeof(lastWarning.text));
	irqRestore(irq);
	return snapshot;
}
