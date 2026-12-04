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

// ---------------------------------------------------------------------------
// Реестр параметров веб-API: реле (relay), аналоговые датчики давления (press),
// частотные датчики расхода (flow), сухие контакты (input). Ключи
// <группа>.<ИМЯ>.<атрибут>; имя - как отдаёт get_name(). Значения идут через
// методы классов, прежние проверки (OK или код ошибки класса) сохранены.
// Устройств нет в конфигурации - ключ даёт na (в meta.devs они не перечисляются).
// ---------------------------------------------------------------------------
#define SA(nm, fl, kind, sc, hk) { nm, 0, 0, 0, 0, sc, PT_CALL, fl, kind, hk, 0 }
#define SR(nm, fl, kind, sc, hk, lo, hi) { nm, 0, (float)(lo), (float)(hi), 0, sc, PT_CALL, fl, kind, hk, 0 }

// ---- реле ----
enum { R_ON = 1, R_PRESENT, R_NOTE, R_PIN };
// Ключи, форматы и ограничения параметров реле.
static const ApiParam apiRelayTab[] = {
	SA("on",      PF_OFF, MK_BOOL, 1, R_ON),       // состояние; запись: включить вручную / выключить по всем алгоритмам, только при остановленном ТН (В-5)
	SA("present", PF_RO, MK_BOOL, 1, R_PRESENT),
	SA("note",    PF_RO, MK_TEXT, 1, R_NOTE),
	SA("pin",     PF_RO, MK_INT,  1, R_PIN),
};
// Возвращает число реле из конфигурации.
// Аргументов нет, состояние контроллера не меняется.
static uint8_t api_rl_n(void) { return RNUMBER; }
// Принимает индекс i в группе реле.
// Возвращает имя устройства для ключа API.
static const char *api_rl_name(uint8_t i) { return HP.dRelay[i].get_name(); }
// Проверяет доступность устройства из группы реле для реестра.
// Возвращает ненулевое значение, если устройство доступно.
static uint8_t api_rl_ok(uint8_t i) { return HP.dRelay[i].get_present(); }
// Читает атрибут реле с индексом dev по hook.
// Пишет значение в o и возвращает код API.
static int api_get_rl(uint8_t hook, uint8_t dev, ApiOut *o)
{
	devRelay &r = HP.dRelay[dev];
	switch(hook) {
	case R_ON:      api_put(o, r.get_Relay() ? "true" : "false"); break;
	case R_PRESENT: api_put(o, r.get_present() ? "true" : "false"); break;
	case R_NOTE:    api_put_str(o, r.get_note()); break;
	case R_PIN:     api_put_int(o, r.get_pinD()); break;
	default: return AE_FAIL;
	}
	return AE_OK;
}
// Применяет значение val к атрибуту реле dev, выбранному hook.
// Возвращает код API, остальные атрибуты не меняет.
static int api_set_rl(uint8_t hook, uint8_t dev, const char *val)
{
	if(hook != R_ON) return AE_FAIL;
	bool on;
	if(!strcmp(val, "1") || !strcmp(val, "true")) on = true; else if(!strcmp(val, "0") || !strcmp(val, "false")) on = false; else return AE_BAD_VALUE;
	return (on ? HP.dRelay[dev].set_Relay(fR_StatusManual) : HP.dRelay[dev].set_AllOFF()) == OK ? AE_OK : AE_FAIL;
}
// Операции группы реле; нулевые указатели означают отсутствие операции.
static const ApiOps apiOpsRelay = { 0, api_get_rl, api_set_rl, 0, 0, api_rl_n, api_rl_name, api_rl_ok };
// Группа параметров реле в общем реестре.
extern const ApiGroup ApiGrpRelay;
const ApiGroup ApiGrpRelay = { "relay", apiRelayTab, sizeof(apiRelayTab) / sizeof(apiRelayTab[0]), &apiOpsRelay };

// ---- аналоговые датчики давления ----
enum { P_VALUE = 1, P_TEMP, P_ADC, P_MIN, P_MAX, P_ZERO, P_TRANS, P_PIN, P_TEST, P_ECODE, P_PRESENT, P_NOTE };
// Ключи, форматы и ограничения параметров датчиков давления.
static const ApiParam apiPressTab[] = {
	SA("value",   PF_RO, MK_NUM, 100,  P_VALUE),                  // бар
	SA("temp",    PF_RO, MK_NUM, 100,  P_TEMP),                   // температура насыщения по давлению, °C (только датчики испарителя при EEV_DEF); null - нет
	SA("adc",     PF_RO, MK_INT, 1,    P_ADC),                    // отсчёты АЦП с фильтром
	SR("min",     0,     MK_NUM, 100,  P_MIN, -327.68f, 327.67f),
	SR("max",     0,     MK_NUM, 100,  P_MAX, -327.68f, 327.67f),
	SR("zero",    0,     MK_INT, 1,    P_ZERO, -32768, 32767),    // отсчёты АЦП при нуле датчика
	SR("trans",   0,     MK_NUM, 1000, P_TRANS, PRESS_TRANS_MIN, PRESS_TRANS_MAX),   // коэффициент пересчёта АЦП в бар
	SA("pin",     PF_RO, MK_INT, 1,    P_PIN),                    // канал АЦП
	SA("test",    0,     MK_NUM, 100,  P_TEST),
	SA("ecode",   PF_RO, MK_INT, 1,    P_ECODE),
	SA("present", PF_RO, MK_BOOL, 1,   P_PRESENT),
	SA("note",    PF_RO, MK_TEXT, 1,   P_NOTE),
};
// Возвращает число датчиков давления из конфигурации.
// Аргументов нет, состояние контроллера не меняется.
static uint8_t api_pr_n(void) { return ANUMBER; }
// Принимает индекс i в группе датчиков давления.
// Возвращает имя устройства для ключа API.
static const char *api_pr_name(uint8_t i) { return HP.sADC[i].get_name(); }
// Проверяет доступность устройства из группы датчиков давления для реестра.
// Возвращает ненулевое значение, если устройство доступно.
static uint8_t api_pr_ok(uint8_t i) { return HP.sADC[i].get_present() || HP.sADC[i].adcFilterFailed(); }
// Читает атрибут датчика давления с индексом dev по hook.
// Пишет значение в o и возвращает код API.
static int api_get_pr(uint8_t hook, uint8_t dev, ApiOut *o)
{
	sensorADC &s = HP.sADC[dev];
	switch(hook) {
	case P_VALUE:   if(s.adcFilterFailed()) api_put(o, "null"); else api_put_dec(o, s.get_Value(), 100); break;
	case P_TEMP:
#ifdef EEV_DEF
		if(dev < 2 && s.get_present()) { api_put_dec(o, PressToTemp(dev), 100); break; }
#endif
		api_put(o, "null"); break;
	case P_ADC:     if(s.adcFilterFailed()) api_put(o, "null"); else api_put_int(o, s.get_lastADC()); break;
	case P_MIN:     api_put_dec(o, s.get_minValue(), 100); break;
	case P_MAX:     api_put_dec(o, s.get_maxValue(), 100); break;
	case P_ZERO:    api_put_int(o, s.get_zeroValue()); break;
	case P_TRANS:   api_put_dec(o, s.get_transADC(), 1000); break;
	case P_PIN:     api_put_int(o, s.get_pinA()); break;
	case P_TEST:    api_put_dec(o, s.get_testValue(), 100); break;
	case P_ECODE:   api_put_int(o, s.get_lastErr()); break;
	case P_PRESENT: api_put(o, s.get_present() ? "true" : "false"); break;
	case P_NOTE:    api_put_str(o, s.get_note()); break;
	default: return AE_FAIL;
	}
	return AE_OK;
}
// Применяет значение val к атрибуту датчика давления dev, выбранному hook.
// Возвращает код API, остальные атрибуты не меняет.
static int api_set_pr(uint8_t hook, uint8_t dev, const char *val)
{
	sensorADC &s = HP.sADC[dev];
	float x = my_atof(val);
	if(x == ATOF_ERROR) return AE_BAD_VALUE;
	switch(hook) {
	case P_MIN:   return s.set_minValue(rd(x, 100)) == OK ? AE_OK : AE_RANGE;
	case P_MAX:   return s.set_maxValue(rd(x, 100)) == OK ? AE_OK : AE_RANGE;
	case P_ZERO:  return s.set_zeroValue((int16_t) x) == OK ? AE_OK : AE_RANGE;
	case P_TRANS: return s.set_transADC(x) == OK ? AE_OK : AE_RANGE;
	case P_TEST:  return s.set_testValue(rd(x, 100)) == OK ? AE_OK : AE_RANGE;
	}
	return AE_FAIL;
}
// Операции группы датчиков давления; нулевые указатели означают отсутствие операции.
static const ApiOps apiOpsPress = { 0, api_get_pr, api_set_pr, 0, 0, api_pr_n, api_pr_name, api_pr_ok };
// Группа параметров датчиков давления в общем реестре.
extern const ApiGroup ApiGrpPress;
const ApiGroup ApiGrpPress = { "press", apiPressTab, sizeof(apiPressTab) / sizeof(apiPressTab[0]), &apiOpsPress };

// ---- частотные датчики (расход) ----
enum { F_VALUE = 1, F_FREQ, F_MIN, F_KF, F_CAP, F_TEST, F_PIN, F_ECODE, F_NOTE, F_CHECK, F_PRESENT };
// Ключи, форматы и ограничения параметров расходомеров.
static const ApiParam apiFlowTab[] = {
	SA("value",   PF_RO, MK_NUM, 1000, F_VALUE),                  // м³/ч
	SA("freq",    PF_RO, MK_NUM, 1000, F_FREQ),                   // Гц
	SR("min",     0,     MK_NUM, 10,   F_MIN, 0.1f, 25.5f),          // м³/ч, контроль минимума
	SR("kf",      0,     MK_NUM, 100,  F_KF,  FLOW_KF_MIN / 100.0f, 327.67f),   // коэффициент пересчёта частоты, граница - та же, что у сеттера
	SR("cap",     0,     MK_INT, 1,    F_CAP, 0, 5000),           // теплоёмкость теплоносителя
	SR("test",    0,     MK_NUM, 1000, F_TEST, 0, 32.767f),
	SA("pin",     PF_RO, MK_INT, 1,    F_PIN),
	SA("ecode",   PF_RO, MK_INT, 1,    F_ECODE),
	SA("note",    PF_RO, MK_TEXT, 1,   F_NOTE),
	SA("check",   0,     MK_BOOL, 1,   F_CHECK),                  // контроль минимального потока
	SA("present", PF_RO, MK_BOOL, 1,   F_PRESENT),
};
// Возвращает число расходомеров из конфигурации.
// Аргументов нет, состояние контроллера не меняется.
static uint8_t api_fl_n(void) { return FNUMBER; }
// Принимает индекс i в группе расходомеров.
// Возвращает имя устройства для ключа API.
static const char *api_fl_name(uint8_t i) { return HP.sFrequency[i].get_name(); }
// Проверяет доступность устройства из группы расходомеров для реестра.
// Возвращает ненулевое значение, если устройство доступно.
static uint8_t api_fl_ok(uint8_t i) { return HP.sFrequency[i].get_present(); }
// Читает атрибут расходомера с индексом dev по hook.
// Пишет значение в o и возвращает код API.
static int api_get_fl(uint8_t hook, uint8_t dev, ApiOut *o)
{
	sensorFrequency &s = HP.sFrequency[dev];
	switch(hook) {
	case F_VALUE:   api_put_dec(o, s.get_Value(), 1000); break;
	case F_FREQ:    api_put_dec(o, s.get_Frequency(), 1000); break;
	case F_MIN:     api_put_dec(o, s.get_minValue() / 100, 10); break;
	case F_KF:      api_put_dec(o, (int32_t) s.get_kfValue(), 100); break;
	case F_CAP:     api_put_int(o, s.get_Capacity()); break;
	case F_TEST:    api_put_dec(o, s.get_testValue(), 1000); break;
	case F_PIN:     api_put_int(o, s.get_pinF()); break;
	case F_ECODE:   api_put_int(o, s.get_lastErr()); break;
	case F_NOTE:    api_put_str(o, s.get_note()); break;
	case F_CHECK:   api_put(o, s.get_checkFlow() ? "true" : "false"); break;
	case F_PRESENT: api_put(o, s.get_present() ? "true" : "false"); break;
	default: return AE_FAIL;
	}
	return AE_OK;
}
// Применяет значение val к атрибуту расходомера dev, выбранному hook.
// Возвращает код API, остальные атрибуты не меняет.
static int api_set_fl(uint8_t hook, uint8_t dev, const char *val)
{
	sensorFrequency &s = HP.sFrequency[dev];
	if(hook == F_CHECK) {
		if(!strcmp(val, "1") || !strcmp(val, "true")) s.set_checkFlow(true); else if(!strcmp(val, "0") || !strcmp(val, "false")) s.set_checkFlow(false); else return AE_BAD_VALUE;
		return AE_OK;
	}
	float x = my_atof(val);
	if(x == ATOF_ERROR) return AE_BAD_VALUE;
	switch(hook) {
	case F_MIN:  s.set_minValue(x); return AE_OK;
	case F_KF:   return s.set_kfValue(rd(x, 100)) ? AE_OK : AE_RANGE;
	case F_CAP:  return s.set_Capacity((uint16_t) x) == OK ? AE_OK : AE_RANGE;
	case F_TEST: return s.set_testValue(rd(x, 1000)) == OK ? AE_OK : AE_RANGE;
	}
	return AE_FAIL;
}
// Операции группы расходомеров; нулевые указатели означают отсутствие операции.
static const ApiOps apiOpsFlow = { 0, api_get_fl, api_set_fl, 0, 0, api_fl_n, api_fl_name, api_fl_ok };
// Группа параметров расходомеров в общем реестре.
extern const ApiGroup ApiGrpFlow;
const ApiGroup ApiGrpFlow = { "flow", apiFlowTab, sizeof(apiFlowTab) / sizeof(apiFlowTab[0]), &apiOpsFlow };

// ---- сухие контакты ----
enum { I_VALUE = 1, I_PRESENT, I_NOTE, I_TEST, I_ALARM, I_ECODE, I_PIN, I_TYPE };
// Ключи, форматы и ограничения параметров дискретных входов.
static const ApiParam apiInputTab[] = {
	SA("value",   PF_RO, MK_BOOL, 1, I_VALUE),
	SA("present", PF_RO, MK_BOOL, 1, I_PRESENT),
	SA("note",    PF_RO, MK_TEXT, 1, I_NOTE),
	SA("test",    0,     MK_BOOL, 1, I_TEST),       // состояние в режиме теста
	SA("alarm",   0,     MK_BOOL, 1, I_ALARM),      // при каком состоянии контакта авария
	SA("ecode",   PF_RO, MK_INT,  1, I_ECODE),
	SA("pin",     PF_RO, MK_INT,  1, I_PIN),
	SA("type",    PF_RO, MK_TEXT, 1, I_TYPE),       // Alarm - авария, Work - рабочий, Pulse - импульсный
};
// Возвращает число дискретных входов из конфигурации.
// Аргументов нет, состояние контроллера не меняется.
static uint8_t api_in_n(void) { return INUMBER; }
// Принимает индекс i в группе дискретных входов.
// Возвращает имя устройства для ключа API.
static const char *api_in_name(uint8_t i) { return HP.sInput[i].get_name(); }
// Проверяет доступность устройства из группы дискретных входов для реестра.
// Возвращает ненулевое значение, если устройство доступно.
static uint8_t api_in_ok(uint8_t i) { return HP.sInput[i].get_present(); }
// Читает атрибут дискретного входа с индексом dev по hook.
// Пишет значение в o и возвращает код API.
static int api_get_in(uint8_t hook, uint8_t dev, ApiOut *o)
{
	sensorDigitalInput &s = HP.sInput[dev];
	switch(hook) {
	case I_VALUE:   api_put(o, s.get_Input() ? "true" : "false"); break;
	case I_PRESENT: api_put(o, s.get_present() ? "true" : "false"); break;
	case I_NOTE:    api_put_str(o, s.get_note()); break;
	case I_TEST:    api_put(o, s.get_testInput() ? "true" : "false"); break;
	case I_ALARM:   api_put(o, s.get_alarmInput() ? "true" : "false"); break;
	case I_ECODE:   api_put_int(o, s.get_lastErr()); break;
	case I_PIN:     api_put_int(o, s.get_pinD()); break;
	case I_TYPE:    api_put_str(o, s.get_typeInput() == pALARM ? "Alarm" : s.get_typeInput() == pSENSOR ? "Work" : s.get_typeInput() == pPULSE ? "Pulse" : "err_type"); break;
	default: return AE_FAIL;
	}
	return AE_OK;
}
// Применяет значение val к атрибуту дискретного входа dev, выбранному hook.
// Возвращает код API, остальные атрибуты не меняет.
static int api_set_in(uint8_t hook, uint8_t dev, const char *val)
{
	sensorDigitalInput &s = HP.sInput[dev];
	int b;
	if(!strcmp(val, "1") || !strcmp(val, "true")) b = 1; else if(!strcmp(val, "0") || !strcmp(val, "false")) b = 0; else return AE_BAD_VALUE;
	if(hook == I_TEST)  return s.set_testInput(b) == OK ? AE_OK : AE_RANGE;
	if(hook == I_ALARM) return s.set_alarmInput(b) == OK ? AE_OK : AE_RANGE;
	return AE_FAIL;
}
// Операции группы дискретных входов; нулевые указатели означают отсутствие операции.
static const ApiOps apiOpsInput = { 0, api_get_in, api_set_in, 0, 0, api_in_n, api_in_name, api_in_ok };
// Группа параметров дискретных входов в общем реестре.
extern const ApiGroup ApiGrpInput;
const ApiGroup ApiGrpInput = { "input", apiInputTab, sizeof(apiInputTab) / sizeof(apiInputTab[0]), &apiOpsInput };
