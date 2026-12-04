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

// Код графиков ТН также разработан Vadim Kulakov (vad7@yahoo.com, vad711).

// Реализация кольцевого буфера графиков. Обоснование и интерфейс - в Charts.h.
//
// Единственная внешняя зависимость - mini-printf, который и так собирается
// отдельным объектным файлом. Хостовые тесты используют эту часть файла
// до подключения Rtos.h и HeatPump.h.

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "Charts.h"

// Имена величин для веб-API. Порядок обязан совпадать с enum STATS_OBJ_* -
// индексом служит само значение перечисления. Завершается NULL: по нему
// Charts_set_param определяет конец списка при поиске имени.
const char * const STATS_OBJ_names[] = {
	"Temp",
	"PressTemp",
	"Overheat",
	"Overheat2",
	"Overcool",
	"TCOMP_TCON",
	"Delta_GEO",
	"Delta_OUT",
	"Press",
	"Flow",
	"EEV",
	"Voltage",
	"Power",
	"Power_FC",
	"Power_GEO",
	"Power_OUT",
	"Current_FC",
	"Compressor",
	"COP_Full",
	"Relay",
	NULL
};

// ---------------------------------------------------------------------------
// ---- Класс ГРАФИКИ ----
// ---------------------------------------------------------------------------
// Инициализация. points - ёмкость кольца: параметр, а не макрос CHART_POINT, потому что
// модуль не должен знать конфигурацию, а тесты гоняют кольцо на разных размерах.
bool statChart::init(uint16_t points)
{
	pos = 0;                                        // текущая позиция для записи
	num = 0;                                        // число накопленных точек
	flagFULL = false;                               // false в буфере менее size точек
	size = points;
	data = (CHART_DATA_TYPE *) malloc(sizeof(CHART_DATA_TYPE) * size);
	if(data == NULL) {                              // память не выделена
		size = 0;                                   // чтобы add_Point/get_Point не трогали NULL
		return false;
	}
	clear();
	return true;
}
// Очистить статистику
void statChart::clear()
{
	pos = 0;                                        // текущая позиция для записи
	num = 0;                                        // число накопленных точек
	flagFULL = false;                               // false в буфере менее size точек
	if(size) memset(data, 0, sizeof(CHART_DATA_TYPE) * size);
}

// добавить точку в массиве
void statChart::add_Point(CHART_DATA_TYPE y)
{
	if(!size) return;
	data[pos] = y;
	if(pos < size - 1) {
		pos++;
		if(!flagFULL) num++;          // буфер пока не полный
	} else {
		pos = 0;
		if(!flagFULL) {
			flagFULL = true;
			num = size;        // буфер заполнен целиком
		}
	}
}

// получить точку нумерация 0-самая новая size-1 - самая старая, (работает кольцевой буфер)
// Без inline: определение живёт в этой единице трансляции, а зовут её из
// других файлов. Измерено, что GCC при -Os её и так не встраивал.
CHART_DATA_TYPE statChart::get_Point(uint16_t x)
{
	if(!flagFULL) return data[x];
	else {
		if((pos + x) < size) return data[pos + x];
		else return data[pos + x - size];
	}
}

bool statChart::readAligned(uint16_t rows, uint16_t point, int16_t &value)
{
	const uint16_t count = num;
	if(count > rows || point >= rows || point < rows - count) return false;
	value = get_Point(point - (rows - count));
	return true;
}

bool chart_power_milli(int32_t delta, int16_t flow, uint16_t capacity, int32_t &value)
{
	// Округление сохраняет порядок старых операций. Широкий промежуточный
	// результат нужен уже при умножении на теплоёмкость.
	const int64_t result = (int64_t(delta) * flow / 10) * capacity / 3600;
	if(result <= INT32_MIN || result > INT32_MAX) return false;
	value = result;
	return true;
}

uint8_t chart_find(const Charts_Mod_setup *setup, uint8_t count, uint8_t object, uint8_t number)
{
	for(uint8_t i = 0; i < count; i++)
		if(setup[i].object == object && setup[i].number == number) return i;
	return CHART_NOT_FOUND;
}

// ---------------------------------------------------------------------------
//  История на SD: чистые расчёты. Описание - в Charts.h.
// ---------------------------------------------------------------------------
bool HistoryDetailUpdate(HistoryDetail &d, bool starting, bool compOn, uint32_t now, uint16_t duration)
{
	if(!d.inited) {
		d.inited = true;
		d.prevStarting = starting;
		d.prevComp = compOn;
		d.hold = starting && !compOn;                        // подхватили контроллер посреди пуска
	} else {
		if(starting && !d.prevStarting && !compOn) d.hold = true;   // начало пуска
		if(compOn != d.prevComp) {                           // компрессор включился или выключился
			d.hold = false;
			d.until = now + duration;
		}
		d.prevStarting = starting;
		d.prevComp = compOn;
	}
	if(d.hold && !starting && !compOn) {                     // пуск сорвался, компрессор так и не включился
		d.hold = false;
		d.until = now + duration;
	}
	return d.hold || now < d.until;
}

bool HistoryDue(HistoryTick &t, uint32_t now, bool detailOpen, uint16_t detailPeriod)
{
	uint32_t m = now / 60;
	uint32_t s = detailPeriod ? now / detailPeriod : 0;
	if(!t.inited) {
		t.inited = true;
		t.minSlot = m;
		t.detSlot = s;
		return false;
	}
	bool due = false;
	if(m != t.minSlot) {
		t.minSlot = m;
		due = true;
	}
	if(detailOpen && detailPeriod && s != t.detSlot) due = true;
	t.detSlot = s;                                           // пока окно закрыто, слот следует за временем: при открытии записи сразу не будет
	return due;
}

uint32_t HistoryFileSize(uint16_t recLen, uint16_t days)
{
	uint32_t bytes = (uint32_t) recLen * (HISTORY_MINUTE_REC_PER_DAY + HISTORY_DETAIL_RESERVE_PER_DAY) * days;
	return (bytes / HISTORY_SD_BLOCK + 1) * HISTORY_SD_BLOCK;
}

static bool history_leap(uint16_t y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

static uint16_t history_day_of_year(uint16_t year, uint8_t month, uint8_t day)   // 1..366
{
	static const uint8_t md[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	uint16_t n = day;
	for(uint8_t m = 1; m < month && m <= 12; m++) n += md[m - 1] + (m == 2 && history_leap(year) ? 1 : 0);
	return n;
}

uint32_t HistoryMinutesToYearEnd(uint16_t year, uint8_t month, uint8_t day, uint8_t hour, uint8_t minute)
{
	uint32_t total = (history_leap(year) ? 366UL : 365UL) * 1440UL;
	uint32_t elapsed = (history_day_of_year(year, month, day) - 1UL) * 1440UL + hour * 60UL + minute;
	return elapsed >= total ? 0 : total - elapsed;
}

bool HistoryDetailAllowed(uint32_t blocksLeft, uint32_t minutesLeft, uint16_t recLen)
{
	uint32_t need = minutesLeft * (uint32_t) recLen / HISTORY_SD_BLOCK + HISTORY_DETAIL_MARGIN_BLOCKS;
	return blocksLeft > need;
}

static bool history_digits(const char *s, uint8_t n, uint16_t &v)
{
	v = 0;
	for(uint8_t i = 0; i < n; i++) {
		if(s[i] < '0' || s[i] > '9') return false;
		v = v * 10 + (s[i] - '0');
	}
	return true;
}

uint32_t HistoryStampSecond(const char *s, uint8_t len)
{
	uint16_t y, mo, d, h, mi, se = 0;
	if(len != 12 && len != 14) return 0xFFFFFFFF;
	if(!history_digits(s, 4, y) || !history_digits(s + 4, 2, mo) || !history_digits(s + 6, 2, d) ||
	   !history_digits(s + 8, 2, h) || !history_digits(s + 10, 2, mi)) return 0xFFFFFFFF;
	if(len == 14 && !history_digits(s + 12, 2, se)) return 0xFFFFFFFF;
	if(mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || se > 59) return 0xFFFFFFFF;
	return (history_day_of_year(y, (uint8_t) mo, (uint8_t) d) - 1UL) * 86400UL + h * 3600UL + mi * 60UL + se;
}

bool HistoryDecimate(uint32_t &lastStep, uint32_t second, uint32_t step)
{
	if(step == 0) return true;
	uint32_t n = second / step;
	if(n == lastStep) return false;
	lastStep = n;
	return true;
}

// Прореживание выдачи истории: из len байт оставляет строки, у которых «номер шага» (секунда года / step) новый;
// из каждого шага проходит первая запись. Строки без разбираемой метки (шапка csv) и строки-описания раскладки
// (после метки идёт ";#") проходят всегда. Сжатие на месте, возвращает длину результата. last перед первым вызовом = 0xFFFFFFFF.
uint32_t HistoryThin(char *b, uint32_t len, uint32_t step, uint32_t &last)
{
	uint32_t r = 0, w = 0;
	while(r < len) {
		char *nl = (char*) memchr(b + r, '\n', len - r);
		uint32_t ll = nl ? (uint32_t)(nl - (b + r)) + 1 : len - r;		// длина строки вместе с '\n'
		bool pass = true;
		char *sc = (char*) memchr(b + r, ';', ll);
		if(sc && !(sc + 1 < b + r + ll && sc[1] == '#')) {
			uint32_t sec = HistoryStampSecond(b + r, (uint8_t)(sc - (b + r)));
			if(sec != 0xFFFFFFFF) pass = HistoryDecimate(last, sec, step);
		}
		if(pass) {
			if(w != r) memmove(b + w, b + r, ll);
			w += ll;
		}
		r += ll;
	}
	return w;
}

uint32_t HistoryDropMarkers(char *b, uint32_t len)
{
	uint32_t r = 0, w = 0;
	while(r < len) {
		char *nl = (char*) memchr(b + r, '\n', len - r);
		uint32_t ll = nl ? (uint32_t)(nl - (b + r)) + 1 : len - r;		// длина строки вместе с '\n'
		char *sc = (char*) memchr(b + r, ';', ll);
		if(!(sc && sc + 1 < b + r + ll && sc[1] == '#')) {
			if(w != r) memmove(b + w, b + r, ll);
			w += ll;
		}
		r += ll;
	}
	return w;
}

/*
 * Графики работы ТН в оперативной памяти: список, очистка, накопление точек,
 * отдача в web-морду. Данные и графики контроллера.
 *
 * HeatPump.h тянет Constant.h, а с ним Config.h, поэтому шесть условий
 * (FLOWCON, FLOWEVA, EEV_DEF, EEV_PREFER_PERCENT, USE_ELECTROMETER_SDM,
 * TCONOUT) разрешаются так же, как в главной единице трансляции. Проверено
 * сверкой размеров методов и присутствием в бинарнике кода, существующего
 * только в одной из ветвей.
 */
#include "../core/Rtos.h"
#include "../core/HeatPump.h"     // HeatPump, HP, датчики, PressToTemp
#include "../util/Util.h"         // _itoa
#include "../net/ParamRegistry.h"   // таблицы параметров веб-API и ответ /api/chart (внизу файла)

void HeatPump::get_listChart(char* ret, const char *delimiter)
{
	for(uint8_t index = 0; index < sizeof(ChartsModSetup) / sizeof(ChartsModSetup[0]); index++) {
		if(ChartsModSetup[index].object == STATS_OBJ_Temp) strcat(ret, sTemp[ChartsModSetup[index].number].get_note());
		else if(ChartsModSetup[index].object == STATS_OBJ_Press) strcat(ret, sADC[ChartsModSetup[index].number].get_note());
		else if(ChartsModSetup[index].object == STATS_OBJ_PressTemp) {
			strcat(ret, sADC[ChartsModSetup[index].number].get_note());
			strcat(ret, ", °C");
		} else if(ChartsModSetup[index].object == STATS_OBJ_Flow) strcat(ret, sFrequency[ChartsModSetup[index].number].get_note());
		else strcat(ret, STATS_OBJ_names[ChartsModSetup[index].object]);
		strcat(ret, delimiter);
	}
	for(uint8_t index = 0; index < sizeof(ChartsConstSetup) / sizeof(ChartsConstSetup[0]); index++) {
		strcat(ret, ChartsConstSetup[index].name);
		strcat(ret, delimiter);
	}
	for(uint8_t index = 0; index < sizeof(ChartsOnFlySetup) / sizeof(ChartsOnFlySetup[0]); index++) {
		strcat(ret, ChartsOnFlySetup[index].name);
		strcat(ret, delimiter);
	}
}

// сбросить графики в ОЗУ
void HeatPump::clearChart()
{
	const uint8_t suspended = TaskSuspendAll();
	for(auto &chart : Charts) chart.clear();
	chartRows = 0;
	refreshChartSources();
	++chartRevision;
	if(suspended) xTaskResumeAll();
}

void HeatPump::refreshChartSources()
{
	// Позиции величин, из которых считаются производные графики - разности
	// и мощности: ищет одна функция, проверяемая на хосте.
	const uint8_t n = sizeof(ChartsModSetup) / sizeof(ChartsModSetup[0]);
	Chart_PressTemp_PCON = chart_find(ChartsModSetup, n, STATS_OBJ_PressTemp, PCON);
	Chart_Temp_TCONOUT   = chart_find(ChartsModSetup, n, STATS_OBJ_Temp, TCONOUT);
	Chart_Temp_TCOMP     = chart_find(ChartsModSetup, n, STATS_OBJ_Temp, TCOMP);
	Chart_Temp_TCONOUTG  = chart_find(ChartsModSetup, n, STATS_OBJ_Temp, TCONOUTG);
	Chart_Temp_TCONING   = chart_find(ChartsModSetup, n, STATS_OBJ_Temp, TCONING);
	Chart_Temp_TEVAING   = chart_find(ChartsModSetup, n, STATS_OBJ_Temp, TEVAING);
	Chart_Temp_TEVAOUTG  = chart_find(ChartsModSetup, n, STATS_OBJ_Temp, TEVAOUTG);
#ifdef FLOWCON
	Chart_Flow_FLOWCON   = chart_find(ChartsModSetup, n, STATS_OBJ_Flow, FLOWCON);
#else
	Chart_Flow_FLOWCON   = CHART_NOT_FOUND;
#endif
#ifdef FLOWEVA
	Chart_Flow_FLOWEVA   = chart_find(ChartsModSetup, n, STATS_OBJ_Flow, FLOWEVA);
#else
	Chart_Flow_FLOWEVA   = CHART_NOT_FOUND;
#endif
}

void HeatPump::setChartSource(uint8_t index, const Charts_Mod_setup &setup)
{
	if(index >= CHARTS_MOD_COUNT) return;
	const uint8_t suspended = TaskSuspendAll();
	auto &current = ChartsModSetup[index];
	if(current.object != setup.object || current.number != setup.number) {
		current = setup;
		Charts[index].clear();
		refreshChartSources();
		++chartRevision;
	}
	if(suspended) xTaskResumeAll();
}

// обновить статистику, добавить одну точку и если надо записать ее на карту.
// Все значения в графиках целочислены (сотые), выводятся в формате 0.01
void  HeatPump::updateChart()
{
	// Сырые точки одной строки и её положение обновляются вместе.
	// Долгая отправка CSV не держит планировщик и проверяет ревизию.
	const uint8_t suspended = TaskSuspendAll();
	for(uint8_t i = 0; i < sizeof(ChartsModSetup) / sizeof(ChartsModSetup[0]); i++) {
		if(ChartsModSetup[i].object == STATS_OBJ_Temp) Charts[i].add_Point(sTemp[ChartsModSetup[i].number].get_Temp());
		else if(ChartsModSetup[i].object == STATS_OBJ_Press) Charts[i].add_Point(sADC[ChartsModSetup[i].number].get_Value());
		else if(ChartsModSetup[i].object == STATS_OBJ_PressTemp) Charts[i].add_Point(PressToTemp(ChartsModSetup[i].number));
		else if(ChartsModSetup[i].object == STATS_OBJ_Flow) Charts[i].add_Point(sFrequency[ChartsModSetup[i].number].get_Value() / 10);
	}
	for(uint8_t i = 0; i < sizeof(ChartsConstSetup) / sizeof(ChartsConstSetup[0]); i++) {
		uint8_t j = sizeof(ChartsModSetup) / sizeof(ChartsModSetup[0]) + i;
		if(false) {}                                                   // начало цепочки else if: ветки ЭРВ ниже существуют только с EEV_DEF
#ifdef EEV_DEF
		else if(ChartsConstSetup[i].object == STATS_OBJ_Overheat) Charts[j].add_Point(dEEV.get_Overheat());
#ifdef EEV_PREFER_PERCENT
		else if(ChartsConstSetup[i].object == STATS_OBJ_EEV) Charts[j].add_Point(dEEV.calc_percent(dEEV.get_EEV()));
#else
		else if(ChartsConstSetup[i].object == STATS_OBJ_EEV) Charts[j].add_Point(dEEV.get_EEV());
#endif
		else if(ChartsConstSetup[i].object == STATS_OBJ_Overheat2) Charts[j].add_Point(dEEV.get_tOverheat());
#endif
		else if(ChartsConstSetup[i].object == STATS_OBJ_Compressor) Charts[j].add_Point(dFC.get_frequency());
		else if(ChartsConstSetup[i].object == STATS_OBJ_Power_FC) Charts[j].add_Point(dFC.get_power() / 10);
		else if(ChartsConstSetup[i].object == STATS_OBJ_Current_FC) Charts[j].add_Point(dFC.get_current());
#ifdef USE_ELECTROMETER_SDM
		else if(ChartsConstSetup[i].object == STATS_OBJ_Voltage) Charts[j].add_Point(dSDM.get_Voltage() * 100);
		else if(ChartsConstSetup[i].object == STATS_OBJ_Power) Charts[j].add_Point((int32_t)power220 / 10);
		else if(ChartsConstSetup[i].object == STATS_OBJ_COP_Full) Charts[j].add_Point(fullCOP);
#endif
	}
	if(chartRows < CHART_POINT) ++chartRows;
	else ++chartRevision;
	if(suspended) xTaskResumeAll();
}

CondensingChartSource HeatPump::get_condensingChartSource()
{
#ifdef EEV_DEF
	const bool pressure_present = sADC[PCON].get_present();
#else
	const bool pressure_present = false;
#endif
	return chart_condensing_source(pressure_present, is_heating(), Chart_PressTemp_PCON,
		Chart_Temp_TCONOUTG, Chart_Temp_TEVAOUTG);
}

// Единая нумерация рядов и вычисление точки для JSON и CSV.
constexpr uint8_t CHARTS_STORED = CHARTS_MOD_COUNT + CHARTS_CONST_COUNT;
constexpr uint8_t CHARTS_ALL = CHARTS_STORED + CHARTS_ONFLY_COUNT;

uint8_t HeatPump::chartObject(uint8_t index)
{
	if(index < CHARTS_MOD_COUNT) return ChartsModSetup[index].object;
	if(index < CHARTS_STORED) return ChartsConstSetup[index - CHARTS_MOD_COUNT].object;
	return ChartsOnFlySetup[index - CHARTS_STORED].object;
}

uint8_t HeatPump::chartDecimals(uint8_t object)
{
#ifndef EEV_PREFER_PERCENT
	if(object == STATS_OBJ_EEV) return 0;
#endif
	return object == STATS_OBJ_Power_GEO || object == STATS_OBJ_Power_OUT ? 3 : 2;
}

bool HeatPump::readChartPoint(uint8_t index, uint16_t point, const CondensingChartSource &source, int32_t &value)
{
	if(index >= CHARTS_ALL) return false;
	const uint16_t rows = chartRows;
	int16_t va, vb, vf;
	if(index < CHARTS_STORED) {
		if(!Charts[index].readAligned(rows, point, va)) return false;
		value = va;
		return true;
	}

	uint8_t a, b, flow = CHART_NOT_FOUND;
	int16_t offset = 0;
	uint16_t capacity = 0;
	const uint8_t object = chartObject(index);
	switch(object) {
	case STATS_OBJ_Overcool: a = Chart_PressTemp_PCON; b = Chart_Temp_TCONOUT; break;
	case STATS_OBJ_TCOMP_TCON: a = Chart_Temp_TCOMP; b = source.index; offset = source.offset; break;
	case STATS_OBJ_Delta_GEO: a = Chart_Temp_TEVAING; b = Chart_Temp_TEVAOUTG; break;
	case STATS_OBJ_Delta_OUT: a = Chart_Temp_TCONOUTG; b = Chart_Temp_TCONING; break;
#ifdef FLOWEVA
	case STATS_OBJ_Power_GEO:
		// Знак соответствует графику JSON и расчёту мощности при нагреве.
		a = Chart_Temp_TEVAING; b = Chart_Temp_TEVAOUTG;
		flow = Chart_Flow_FLOWEVA; capacity = sFrequency[FLOWEVA].get_Capacity();
		break;
#endif
#ifdef FLOWCON
	case STATS_OBJ_Power_OUT:
		a = Chart_Temp_TCONOUTG; b = Chart_Temp_TCONING;
		flow = Chart_Flow_FLOWCON; capacity = sFrequency[FLOWCON].get_Capacity();
		break;
#endif
	default: return false;
	}
	if(a == CHART_NOT_FOUND || b == CHART_NOT_FOUND ||
	   !Charts[a].readAligned(rows, point, va) || !Charts[b].readAligned(rows, point, vb)) return false;
	value = int32_t(va) - vb - offset;
	if(chartDecimals(object) == 3) {
		return flow != CHART_NOT_FOUND && Charts[flow].readAligned(rows, point, vf) &&
		       chart_power_milli(value, vf, capacity, value);
	}
	return true;
}

// ---------------------------------------------------------------------------
// Связка графиков с состоянием ТН.
//
// Кольцевой буфер лежит в модуле Charts.cpp, который о HeatPump ничего не знает.
// А эти две функции без него не имеют смысла: они читают имена и подписи прямо из
// HP.sTemp/sADC/sFrequency и перебирают датчики по TNUMBER/ANUMBER/FNUMBER из Config.h.
// Объявлены в Charts.h, зовёт их WebApiGet.
// ---------------------------------------------------------------------------

void Charts_get_param(uint8_t index, char param, char *ret)
{
	if(param == 'O') strcat(ret, STATS_OBJ_names[ChartsModSetup[index].object]);	// .object
	else if(param == 'N') {
		if(ChartsModSetup[index].object == STATS_OBJ_Temp) strcat(ret, HP.sTemp[ChartsModSetup[index].number].get_note());
		else if(ChartsModSetup[index].object == STATS_OBJ_Press) strcat(ret, HP.sADC[ChartsModSetup[index].number].get_note());
		else if(ChartsModSetup[index].object == STATS_OBJ_PressTemp) {
			strcat(ret, HP.sADC[ChartsModSetup[index].number].get_note());
			strcat(ret, ", °C");
		} else if(ChartsModSetup[index].object == STATS_OBJ_Flow) strcat(ret, HP.sFrequency[ChartsModSetup[index].number].get_note());
	} else if(param == 'X') {														// .number
		uint8_t num = ChartsModSetup[index].number;
		if(ChartsModSetup[index].object == STATS_OBJ_Temp) strcat(ret, HP.sTemp[num].get_name());
		else if(ChartsModSetup[index].object == STATS_OBJ_Press || ChartsModSetup[index].object == STATS_OBJ_PressTemp) strcat(ret, HP.sADC[num].get_name());
		else if(ChartsModSetup[index].object == STATS_OBJ_Flow) strcat(ret, HP.sFrequency[num].get_name());
	}
}

void Charts_set_param(uint8_t index, char param, char *value)
{
	uint8_t i = 0;
	auto setup = ChartsModSetup[index];
	if(param == 'O') { // .object
		for(; STATS_OBJ_names[i]; i++) if(strcmp(value, STATS_OBJ_names[i]) == 0) break;
		if(STATS_OBJ_names[i] && setup.object != i) {
			setup.number = 0;
			setup.object = i;
		}
	} else if(param == 'X') { // .number
		if(setup.object == STATS_OBJ_Temp) {
			for(i = 0; i < TNUMBER; i++) if(strcmp(value, HP.sTemp[i].get_name()) == 0) break;
			if(i < TNUMBER) setup.number = i;
		} else if(setup.object == STATS_OBJ_Press || setup.object == STATS_OBJ_PressTemp) {
			for(i = 0; i < ANUMBER; i++) if(strcmp(value, HP.sADC[i].get_name()) == 0) break;
			if(i < ANUMBER) setup.number = i;
		} else if(setup.object == STATS_OBJ_Flow) {
			for(i = 0; i < FNUMBER; i++) if(strcmp(value, HP.sFrequency[i].get_name()) == 0) break;
			if(i < FNUMBER) setup.number = i;
		}
	}
	HP.setChartSource(index, setup);
}

// ---------------------------------------------------------------------------
// Веб-API: список рядов, состав изменяемых рядов, ответ /api/chart.
// Номер ряда id считается с 0 по тому же списку, что и chart.list: сначала ChartsModSetup (их состав правится),
// затем ChartsConstSetup и ChartsOnFlySetup.
// ---------------------------------------------------------------------------

// Название ряда для списка: у рядов датчиков - описание датчика
static void api_chart_title(ApiOut *o, uint8_t i)
{
	if(i < CHARTS_MOD_COUNT) {
		uint8_t obj = ChartsModSetup[i].object, n = ChartsModSetup[i].number;
		if(obj == STATS_OBJ_Temp) api_put_str(o, HP.sTemp[n].get_note());
		else if(obj == STATS_OBJ_Press) api_put_str(o, HP.sADC[n].get_note());
		else if(obj == STATS_OBJ_PressTemp) api_put_str2(o, HP.sADC[n].get_note(), ", °C");
		else if(obj == STATS_OBJ_Flow) api_put_str(o, HP.sFrequency[n].get_note());
		else api_put_str(o, STATS_OBJ_names[obj]);
	} else if(i < CHARTS_MOD_COUNT + CHARTS_CONST_COUNT) api_put_str(o, ChartsConstSetup[i - CHARTS_MOD_COUNT].name);
	else api_put_str(o, ChartsOnFlySetup[i - CHARTS_MOD_COUNT - CHARTS_CONST_COUNT].name);
}
void api_chart_list(ApiOut *o)
{
	api_putc(o, '[');
	for(uint8_t i = 0; i < CHARTS_ALL; i++) { if(i) api_putc(o, ','); api_chart_title(o, i); }
	api_putc(o, ']');
}

// Индекс ряда по id: число с 0 или имя (EEV, OH, OH2, TT - как раньше, а также любое имя STATS_OBJ_*). -1 - нет такого.
static int chart_index(const char *x)
{
	if(*x >= '0' && *x <= '9') {
		char *end;
		const unsigned long n = strtoul(x, &end, 10);
		return !*end && n < CHARTS_ALL ? n : -1;
	}
	uint8_t obj = 255, i;
	if(!strcmp(x, "EEV")) obj = STATS_OBJ_EEV;
	else if(!strcmp(x, "OH")) obj = STATS_OBJ_Overheat;
	else if(!strcmp(x, "OH2")) obj = STATS_OBJ_Overheat2;
	else if(!strcmp(x, "TT")) obj = STATS_OBJ_TCOMP_TCON;
	else for(i = 0; STATS_OBJ_names[i]; i++) if(!strcmp(x, STATS_OBJ_names[i])) { obj = i; break; }
	if(obj == 255) return -1;
	for(i = 0; i < CHARTS_CONST_COUNT; i++) if(ChartsConstSetup[i].object == obj) return CHARTS_MOD_COUNT + i;
	for(i = 0; i < CHARTS_ONFLY_COUNT; i++) if(ChartsOnFlySetup[i].object == obj) return CHARTS_STORED + i;
	return -1;
}

// /api/chart?id=<N|имя> формирует JSON напрямую в ограниченном выходном буфере.
int api_chart(const char *q, ApiOut *o)
{
	const char *v = q;
	for(; *v; v++) if((v == q || v[-1] == '&') && v[0] == 'i' && v[1] == 'd' && v[2] == '=') break;
	if(!*v) return -1;
	v += 3;
	char id[16]; uint8_t n = 0;
	while(v[n] && v[n] != '&' && n < sizeof(id) - 1) { id[n] = v[n]; n++; }
	if(v[n] && v[n] != '&') return -1;                      // слишком длинное имя
	id[n] = 0;
	int idx = chart_index(id);
	if(idx < 0) { api_put(o, "{\"e\":\"unknown\"}"); return o->over ? -2 : 0; }
	const uint16_t mark = o->len;
	const uint32_t revision = HP.get_chartRevision();
	const uint16_t rows = HP.get_chartRows();
	const auto source = HP.get_condensingChartSource();
	const uint8_t object = HP.chartObject(idx), decimals = HP.chartDecimals(object);
	api_put(o, "{\"obj\":"); api_put_int(o, object); api_put(o, ",\"d\":[");
	bool comma = false;
	for(uint16_t row = 0; row < rows && !o->over; ++row) {
		int32_t value;
		if(!HP.readChartPoint(idx, row, source, value)) continue;
		char number[16];
		dptoa(number, value, decimals);
		if(comma) api_putc(o, ',');
		api_put(o, number);
		comma = true;
	}
	// Пока формировали ответ, ряд мог сменить источник или прокрутиться.
	if(revision != HP.get_chartRevision()) {
		o->len = mark; o->p[mark] = 0; o->over = 0;
		api_put(o, "{\"e\":\"busy\"}");
	} else api_put(o, "]}");
	return o->over ? -2 : 0;
}

enum { CC_N = 1, CC_O, CC_X };
static const ApiParam apiChartCfgTab[] = {
	{ "n", 0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, CC_N, 0 },     // описание ряда (по датчику)
	{ "o", 0, 0, 0, 0, 1, PT_CALL, 0,     MK_TEXT, CC_O, 0 },     // тип объекта: Temp, Press, Flow ...
	{ "x", 0, 0, 0, 0, 1, PT_CALL, 0,     MK_TEXT, CC_X, 0 },     // имя датчика
};
static uint8_t api_cc_n(void) { return CHARTS_MOD_COUNT; }
static_assert(CHARTS_MOD_COUNT <= 20, "имена рядов в таблице api_cc_name - увеличить при росте CHARTS_MOD_COUNT");
static const char *api_cc_name(uint8_t i)
{
	static const char *const n[] = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19" };   // const
	return n[i];
}
static uint8_t api_cc_ok(uint8_t) { return 1; }
static int api_get_cc(uint8_t hook, uint8_t dev, ApiOut *o)
{
	if(hook == CC_N) { uint8_t obj = ChartsModSetup[dev].object;
		if(obj == STATS_OBJ_Temp || obj == STATS_OBJ_Press || obj == STATS_OBJ_PressTemp || obj == STATS_OBJ_Flow) api_chart_title(o, dev); else api_put(o, "\"\"");
	} else if(hook == CC_O) api_put_str(o, STATS_OBJ_names[ChartsModSetup[dev].object]);
	else if(hook == CC_X) {
		uint8_t obj = ChartsModSetup[dev].object, num = ChartsModSetup[dev].number;
		if(obj == STATS_OBJ_Temp) api_put_str(o, HP.sTemp[num].get_name());
		else if(obj == STATS_OBJ_Press || obj == STATS_OBJ_PressTemp) api_put_str(o, HP.sADC[num].get_name());
		else if(obj == STATS_OBJ_Flow) api_put_str(o, HP.sFrequency[num].get_name());
		else api_put_str(o, "");
	} else return AE_FAIL;
	return AE_OK;
}
static int api_set_cc(uint8_t hook, uint8_t dev, const char *val)
{
	if(hook == CC_O) {                                       // имя должно быть в списке типов
		uint8_t i = 0;
		while(STATS_OBJ_names[i] && strcmp(val, STATS_OBJ_names[i])) i++;
		if(!STATS_OBJ_names[i]) return AE_BAD_VALUE;
		Charts_set_param(dev, 'O', (char *) val);
		return AE_OK;
	}
	if(hook == CC_X) {                                       // имя датчика проверяется по типу объекта
		uint8_t before = ChartsModSetup[dev].number;
		Charts_set_param(dev, 'X', (char *) val);
		if(before == ChartsModSetup[dev].number) {          // число не изменилось: то же имя или имени нет
			char t[24]; t[0] = 0;
			Charts_get_param(dev, 'X', t);
			if(strcmp(t, val)) return AE_BAD_VALUE;
		}
		return AE_OK;
	}
	return AE_FAIL;
}
static const ApiOps apiOpsChartCfg = { 0, api_get_cc, api_set_cc, 0, 0, api_cc_n, api_cc_name, api_cc_ok };
extern const ApiGroup ApiGrpChartCfg;
const ApiGroup ApiGrpChartCfg = { "chartcfg", apiChartCfgTab, sizeof(apiChartCfgTab) / sizeof(apiChartCfgTab[0]), &apiOpsChartCfg };

enum { CH_LIST = 1 };
static const ApiParam apiChartTab[] = {
	{ "list", 0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TABLE, CH_LIST, 0 },      // названия всех рядов: номер ряда = позиция в массиве
};
static int api_get_chart(uint8_t hook, uint8_t, ApiOut *o) { if(hook != CH_LIST) return AE_FAIL; api_chart_list(o); return AE_OK; }
static const ApiOps apiOpsChart = { 0, api_get_chart, 0, 0, 0, 0, 0, 0 };
extern const ApiGroup ApiGrpChart;
const ApiGroup ApiGrpChart = { "chart", apiChartTab, sizeof(apiChartTab) / sizeof(apiChartTab[0]), &apiOpsChart };
