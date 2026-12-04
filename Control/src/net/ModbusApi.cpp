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

#include "../../Constant.h"
#include "../core/HeatPump.h"
#include "ParamRegistry.h"

// Форматирует запрошенное показание для API и MQTT, buf должен вмещать число.
// Возвращает false и оставляет buf пустым для показаний, требующих связи.
bool devSDM::formatReading(SdmReading reading, char *buf)
{
	*buf = 0;
	switch(reading) {
	case SdmReading::Voltage:
#if defined(SDM_MAX_VOLTAGE) || defined(SDM_MIN_VOLTAGE) || (SDM_READ_PERIOD > 0)
		ftoa(buf, Voltage, 2);
#else
		ftoa(buf, readDisplayRegister(SDM_VOLTAGE, Voltage), 2);
#endif
		return true;
	case SdmReading::Current: ftoa(buf, readDisplayRegister(SDM_CURRENT), 3); return true;
	case SdmReading::Power:   ftoa(buf, AcPower, 2); return true;
	case SdmReading::Energy:  ftoa(buf, readDisplayRegister(SDM_AC_ENERGY), 3); return true;
	default: break;
	}
	if(!get_link()) return false;
	switch(reading) {
	case SdmReading::PowerFactor: ftoa(buf, readDisplayRegister(SDM_POW_FACTOR), 2); return true;
	case SdmReading::Phase:       ftoa(buf, readDisplayRegister(SDM_PHASE), 2); return true;
	case SdmReading::Frequency:   ftoa(buf, readDisplayRegister(SDM_FREQUENCY, 50), 2); return true;
	default: return false;
	}
}

#ifdef USE_ELECTROMETER_SDM
// Хуки базовых атрибутов счётчика; остальные хуки выбирают одно из SdmReading.
enum {
	SD_NAME = 1,      // Имя модели.
	SD_NOTE,          // Описание.
	SD_ERR,           // Число ошибок.
	SD_MAXP,          // Порог мощности.
	SD_MAXV,          // Верхний порог напряжения.
	SD_MINV,          // Нижний порог напряжения.
	SD_LINK,          // Состояние связи.
	SD_READING        // Начало диапазона показаний.
};
#define DA(nm, fl, kind, sc, hk, lo, hi) { nm, 0, (float)(lo), (float)(hi), 0, sc, PT_CALL, fl, kind, hk, 0 }
// Ключи, форматы и ограничения параметров счётчика SDM.
static const ApiParam apiSdmTab[] = {
	DA(sdm_NAME,        PF_RO, MK_TEXT, 1,   SD_NAME,     0, 0),
	DA(sdm_NOTE,        PF_RO, MK_TEXT, 1,   SD_NOTE,     0, 0),
	DA(sdm_ERRORS,      PF_RO, MK_INT,  1,   SD_ERR,      0, 0),
	DA(sdm_MAX_POWER,   0,     MK_INT,  1,   SD_MAXP,     0, 30000),   // Вт, контроль мощности
	DA(sdm_VOLTAGE,     PF_RO, MK_NUM,  100, SD_READING + uint8_t(SdmReading::Voltage),     0, 0),
	DA(sdm_CURRENT,     PF_RO, MK_NUM,  1000, SD_READING + uint8_t(SdmReading::Current), 0, 0),
	DA(sdm_ACPOWER,     PF_RO, MK_NUM,  100, SD_READING + uint8_t(SdmReading::Power),  0, 0),
	DA(sdm_ACENERGY,    PF_RO, MK_NUM,  1000, SD_READING + uint8_t(SdmReading::Energy), 0, 0),
	DA(sdm_MAX_VOLTAGE, 0,     MK_INT,  1,   SD_MAXV,     0, 400),     // В; null - контроль выключен в сборке
	DA(sdm_MIN_VOLTAGE, 0,     MK_INT,  1,   SD_MINV,     0, 400),
	DA(sdm_LINK,        PF_RO, MK_BOOL, 1,   SD_LINK,     0, 0),
	DA(sdm_POW_FACTOR,  PF_RO, MK_NUM,  100, SD_READING + uint8_t(SdmReading::PowerFactor),       0, 0),
	DA(sdm_PHASE,       PF_RO, MK_NUM,  100, SD_READING + uint8_t(SdmReading::Phase),    0, 0),
	DA(sdm_FREQ,        PF_RO, MK_NUM,  100, SD_READING + uint8_t(SdmReading::Frequency),     0, 0),
};
// Читает атрибут или показание по hook и записывает его в o.
// Возвращает код API; нечисловое или недоступное показание передаёт как null.
static int api_get_sdm(uint8_t hook, uint8_t, ApiOut *o)
{
	auto &sdm = HP.dSDM;
	const auto &cfg = *reinterpret_cast<const type_settingSDM *>(sdm.get_save_addr());
	switch(hook) {
	case SD_NAME: api_put_str(o, sdm.get_name()); return AE_OK;
	case SD_NOTE: api_put_str(o, sdm.get_note()); return AE_OK;
	case SD_ERR:  api_put_int(o, sdm.get_numErr()); return AE_OK;
	case SD_MAXP: api_put_int(o, cfg.maxPower); return AE_OK;
	case SD_MAXV:
#ifdef SDM_MAX_VOLTAGE
		api_put_int(o, cfg.maxVoltage);
#else
		api_put(o, "null");
#endif
		return AE_OK;
	case SD_MINV:
#ifdef SDM_MIN_VOLTAGE
		api_put_int(o, cfg.minVoltage);
#else
		api_put(o, "null");
#endif
		return AE_OK;
	case SD_LINK: api_put(o, sdm.get_link() ? "true" : "false"); return AE_OK;
	default: break;
	}
	if(hook < SD_READING || hook > SD_READING + uint8_t(SdmReading::Frequency)) return AE_FAIL;
	char text[28];
	bool numeric = sdm.formatReading(SdmReading(hook - SD_READING), text) && *text;
	for(const char *p = text; *p && numeric; ++p)
		numeric = (*p >= '0' && *p <= '9') || *p == '.' || (*p == '-' && p == text);
	api_put(o, numeric ? text : "null");
	return AE_OK;
}

// Сохраняет в настройках порог, выбранный hook; диапазон val проверяет реестр.
// Возвращает код API, остальные настройки не меняет.
static int api_set_sdm(uint8_t hook, uint8_t, const char *val)
{
	auto &cfg = *reinterpret_cast<type_settingSDM *>(HP.dSDM.get_save_addr());
	const uint16_t limit = atoi(val);
	switch(hook) {
	case SD_MAXP: cfg.maxPower = limit; return AE_OK;
	case SD_MAXV: cfg.maxVoltage = limit; return AE_OK;
	case SD_MINV: cfg.minVoltage = limit; return AE_OK;
	default: return AE_FAIL;
	}
}
// Операции группы счётчика SDM; нулевые указатели означают отсутствие операции.
static const ApiOps apiOpsSdm = { 0, api_get_sdm, api_set_sdm, 0, 0, 0, 0, 0 };
// Группа параметров счётчика SDM в общем реестре.
extern const ApiGroup ApiGrpSdm;
const ApiGroup ApiGrpSdm = { "sdm", apiSdmTab, sizeof(apiSdmTab) / sizeof(apiSdmTab[0]), &apiOpsSdm };
#endif
