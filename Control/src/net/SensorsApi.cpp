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

// ---- температурные и удалённые датчики ----
// ---------------------------------------------------------------------------
// Реестр параметров веб-API: температурные датчики, ключи temp.<ИМЯ>.<атрибут>,
// и удалённые датчики IP, ключи ipsens.<N>.<атрибут>. Правила - как у oHP
// (Settings.cpp); значения идут через методы классов, прежние проверки
// (OK или код ошибки класса) сохранены: отказ класса даёт range.
// Имя температурного датчика - как отдаёт get_name() (оно же в топиках MQTT).
// Флаг flag6 («тёплый пол») убран из прошивки вместе с функцией и сюда не входит.
// Приём данных от самих удалённых датчиков (set_sensorIP) - отдельный путь в
// WebApiGet.cpp, формат прежний.
// ---------------------------------------------------------------------------
enum { T_VALUE = 1, T_RAW, T_MIN, T_MAX, T_ERR, T_TEST, T_ECODE, T_ESUM, T_PRESENT, T_NOTE, T_ADDR, T_BUS, T_F1, T_F2, T_F3, T_F4, T_F5 };
#define TA(nm, fl, kind, hk) { nm, 0, 0, 0, 0, 100, PT_CALL, fl, kind, hk, 0 }
// Ключи, форматы и ограничения параметров температурных датчиков.
static const ApiParam apiTempTab[] = {
	TA("value",   PF_RO, MK_NUM,  T_VALUE),     // итог с учётом удалённого датчика; null - первого измерения ещё не было
	TA("raw",     PF_RO, MK_NUM,  T_RAW),       // показание проводного датчика
	TA("min",     PF_RO, MK_NUM,  T_MIN),       // допустимый диапазон: за ним - ошибка датчика
	TA("max",     PF_RO, MK_NUM,  T_MAX),
	TA("err",     0,     MK_NUM,  T_ERR),       // поправка (систематическая ошибка)
	TA("test",    0,     MK_NUM,  T_TEST),      // значение в режиме теста
	TA("ecode",   PF_RO, MK_INT,  T_ECODE),     // код последней ошибки
	TA("esum",    PF_RO, MK_INT,  T_ESUM),      // число ошибок чтения с момента перезагрузки
	TA("present", PF_RO, MK_BOOL, T_PRESENT),
	TA("note",    PF_RO, MK_TEXT, T_NOTE),
	TA("addr",    PF_OFF, MK_STR, T_ADDR),      // чтение: адрес OneWire или null; запись: номер из последнего сканирования (0 - отвязать); только при остановленном ТН (С-5)
	TA("bus",     PF_RO, MK_INT,  T_BUS),       // номер шины или null, если датчик не привязан
	TA("flag1",   0,     MK_BOOL, T_F1),        // игнорировать ошибки датчика
	TA("flag2",   0,     MK_BOOL, T_F2),        // не логировать ошибки
	TA("flag3",   0,     MK_BOOL, T_F3),        // игнорировать ошибки CRC
	TA("flag4",   0,     MK_BOOL, T_F4),        // участвует в средней температуре TIN
	TA("flag5",   0,     MK_BOOL, T_F5),        // участвует в минимальной температуре TIN
};
// Возвращает число датчиков температуры из конфигурации.
// Аргументов нет, состояние контроллера не меняется.
static uint8_t api_temp_n(void) { return TNUMBER; }
// Принимает индекс i в группе датчиков температуры.
// Возвращает имя устройства для ключа API.
static const char *api_temp_name(uint8_t i) { return HP.sTemp[i].get_name(); }
// Проверяет доступность устройства из группы датчиков температуры для реестра.
// Возвращает ненулевое значение, если устройство доступно.
static uint8_t api_temp_ok(uint8_t i) { return HP.sTemp[i].get_present(); }
// Читает атрибут датчика температуры с индексом dev по hook.
// Пишет значение в o и возвращает код API.
static int api_get_temp(uint8_t hook, uint8_t dev, ApiOut *o)
{
	sensorTemp &s = HP.sTemp[dev];
	switch(hook) {
	case T_VALUE: {
		const int16_t value = s.get_Temp();
		if(value == STARTTEMP) api_put(o, "null"); else api_put_dec(o, value, 100);
		break;
	}
	case T_RAW:     if(s.get_Temp() == STARTTEMP) api_put(o, "null"); else api_put_dec(o, s.get_rawTemp(), 100); break;
	case T_MIN:     api_put_dec(o, s.get_minTemp(), 100); break;
	case T_MAX:     api_put_dec(o, s.get_maxTemp(), 100); break;
	case T_ERR:     api_put_dec(o, s.get_errTemp(), 100); break;
	case T_TEST:    api_put_dec(o, s.get_testTemp(), 100); break;
	case T_ECODE:   api_put_int(o, s.get_lastErr()); break;
	case T_ESUM:    api_put_int(o, s.get_sumErrorRead()); break;
	case T_PRESENT: api_put(o, s.get_present() ? "true" : "false"); break;
	case T_NOTE:    api_put_str(o, s.get_note()); break;
	case T_ADDR:    if(!s.get_fAddress()) api_put(o, "null"); else api_put_str(o, addressToHex(s.get_address())); break;
	case T_BUS:     if(!s.get_fAddress()) api_put(o, "null"); else api_put_int(o, s.get_bus() + 1); break;
	case T_F1: case T_F2: case T_F3: case T_F4: case T_F5:
		api_put(o, s.get_setup_flag(hook - T_F1 + fTEMP_ignory_errors) ? "true" : "false"); break;
	default: return AE_FAIL;
	}
	return AE_OK;
}
// Применяет значение val к атрибуту датчика температуры dev, выбранному hook.
// Возвращает код API, остальные атрибуты не меняет.
static int api_set_temp(uint8_t hook, uint8_t dev, const char *val)
{
	sensorTemp &s = HP.sTemp[dev];
	float x = my_atof(val);
	if(hook >= T_F1 && hook <= T_F5) {
		if(!strcmp(val, "1") || !strcmp(val, "true")) s.set_setup_flag(hook - T_F1 + fTEMP_ignory_errors, 1);
		else if(!strcmp(val, "0") || !strcmp(val, "false")) s.set_setup_flag(hook - T_F1 + fTEMP_ignory_errors, 0);
		else return AE_BAD_VALUE;
		return AE_OK;
	}
	if(x == ATOF_ERROR) return AE_BAD_VALUE;
	switch(hook) {
	case T_ERR:  return s.set_errTemp(rd(x, 100)) == OK ? AE_OK : AE_RANGE;
	case T_TEST: return s.set_testTemp(rd(x, 100)) == OK ? AE_OK : AE_RANGE;
	case T_ADDR: {                                    // номер в таблице последнего сканирования: 0 - сбросить адрес
		if(x < 0 || x > TNUMBER || x != (float)(int)x) return AE_RANGE;
		uint8_t n = (uint8_t) x;
		if(n == 0) s.set_address(NULL, 0);
		else if(OW_scanTable) s.set_address(OW_scanTable[n - 1].address, OW_scanTable[n - 1].bus);
		return AE_OK; }
	}
	return AE_FAIL;
}
// Операции группы температурных датчиков; нулевые указатели означают отсутствие операции.
static const ApiOps apiOpsTemp = { 0, api_get_temp, api_set_temp, 0, 0, api_temp_n, api_temp_name, api_temp_ok };
// Группа параметров температурных датчиков в общем реестре.
extern const ApiGroup ApiGrpTemp;
const ApiGroup ApiGrpTemp = { "temp", apiTempTab, sizeof(apiTempTab) / sizeof(apiTempTab[0]), &apiOpsTemp };

#ifdef SENSOR_IP
// По имени var формирует прежний ответ для команды удалённого датчика.
// Дописывает результат в ret и возвращает указатель на него.
char* sensorIP::get_sensorIP(char *var, char *ret)
{
if(strcmp(var,ip_SENSOR_TEMP)==0)     {_ftoa(ret,(float)Temp/100.0,2); return ret;     } else
if(strcmp(var,ip_SENSOR_NUMBER)==0)   {return _itoa(num,ret);                      } else
if(strcmp(var,ip_RSSI)==0)            {_ftoa(ret,(float)RSSI/10.0,1); return ret;      } else
if(strcmp(var,ip_VCC)==0)             {_ftoa(ret,(float)VCC/1000.0,2); return ret;     } else
if(strcmp(var,ip_SENSOR_USE)==0)      {if (GETBIT(cfg.flags,fUse)) return strcat(ret,(char*)cOne); else return strcat(ret,(char*)cZero);} else
if(strcmp(var,ip_SENSOR_RULE)==0)     {if (GETBIT(cfg.flags,fRule)) return strcat(ret,(char*)cOne); else return  strcat(ret,(char*)cZero);} else
if(strcmp(var,ip_SENSOR_IP)==0)       {return strcat(ret,IPAddress2String(ip));    } else
if(strcmp(var,ip_SENSOR_COUNT)==0)    {return _itoa(count,ret);                    } else
if(strcmp(var,ip_STIME)==0)           {if(stime==0) return strcat(ret,(char*)"none"); else return _itoa(Uptime_s()-stime,ret);} else
if(strcmp(var,ip_SENSOR)==0)          {return strcat(ret,(char*)"----");           } else
return strcat(ret,(char*)"E26");
}

// ---- удалённые датчики IP: устройства "1".."IPNUMBER" ----
enum { I_TEMP = 1, I_AGE, I_IP, I_RSSI, I_VCC, I_COUNT, I_USE, I_RULE, I_LINK };
static_assert(IPNUMBER <= 8, "имена удалённых датчиков в таблице api_ip_names - увеличить при росте IPNUMBER");
// Ключи, форматы и ограничения параметров удалённых датчиков.
static const ApiParam apiIpTab[] = {
	{ "temp",  0, 0, 0, 0, 100,  PT_CALL, PF_RO, MK_NUM,  I_TEMP,  0 },       // null - данных нет или они просрочены (UPDATE_IP)
	{ "age",   0, 0, 0, 0, 1,    PT_CALL, PF_RO, MK_INT,  I_AGE,   0 },       // секунд с последнего пакета; null - пакетов не было
	{ "ip",    0, 0, 0, 0, 1,    PT_CALL, PF_RO, MK_IP,   I_IP,    0 },
	{ "rssi",  0, 0, 0, 0, 10,   PT_CALL, PF_RO, MK_NUM,  I_RSSI,  0 },       // дБ
	{ "vcc",   0, 0, 0, 0, 1000, PT_CALL, PF_RO, MK_NUM,  I_VCC,   0 },       // В
	{ "count", 0, 0, 0, 0, 1,    PT_CALL, PF_RO, MK_INT,  I_COUNT, 0 },
	{ "use",   0, 0, 0, 0, 1,    PT_CALL, 0,     MK_BOOL, I_USE,   0 },       // использовать датчик
	{ "rule",  0, 0, 0, 0, 1,    PT_CALL, 0,     MK_BOOL, I_RULE,  0 },       // усреднять с проводным (иначе заменять)
	{ "link",  0, 0, 0, 0, 1,    PT_CALL, PF_OFF, MK_STR, I_LINK,  0 },       // имя температурного датчика, с которым связан; пусто - не связан; только при остановленном ТН (С-5)
};
// Возвращает число удалённых датчиков из конфигурации.
// Аргументов нет, состояние контроллера не меняется.
static uint8_t api_ip_n(void) { return IPNUMBER; }
// Принимает индекс i в группе удалённых датчиков.
// Возвращает имя устройства для ключа API.
static const char *api_ip_name(uint8_t i) { static const char *const n[] = { "1", "2", "3", "4", "5", "6", "7", "8" }; return n[i]; }   // const
// Слот удалённого датчика доступен даже до первого пакета.
// Индекс реестр проверяет раньше; возвращает единицу.
static uint8_t api_ip_ok(uint8_t) { return 1; }
// Читает атрибут удалённого датчика с индексом dev по hook.
// Пишет значение в o и возвращает код API.
static int api_get_ip(uint8_t hook, uint8_t dev, ApiOut *o)
{
	sensorIP &s = HP.sIP[dev];
	switch(hook) {
	case I_TEMP:  if(!s.get_count() || s.get_update() > UPDATE_IP) api_put(o, "null"); else api_put_dec(o, s.get_Temp(), 100); break;
	case I_AGE:   if(!s.get_count()) api_put(o, "null"); else api_put_int(o, s.get_update()); break;
	case I_IP:    if(!s.get_count()) api_put(o, "null"); else { IPAddress a = s.get_ip(); api_put_str(o, IPAddress2String(a)); } break;
	case I_RSSI:  if(!s.get_count()) api_put(o, "null"); else api_put_dec(o, s.get_RSSI(), 10); break;
	case I_VCC:   if(!s.get_count()) api_put(o, "null"); else api_put_dec(o, s.get_VCC(), 1000); break;
	case I_COUNT: api_put_int(o, s.get_count()); break;
	case I_USE:   api_put(o, s.get_fUse() ? "true" : "false"); break;
	case I_RULE:  api_put(o, s.get_fRule() ? "true" : "false"); break;
	case I_LINK:  api_put_str(o, s.get_link() < 0 ? "" : HP.sTemp[s.get_link()].get_name()); break;
	default: return AE_FAIL;
	}
	return AE_OK;
}
// Применяет значение val к атрибуту удалённого датчика dev, выбранному hook.
// Возвращает код API, остальные атрибуты не меняет.
static int api_set_ip(uint8_t hook, uint8_t dev, const char *val)
{
	sensorIP &s = HP.sIP[dev];
	if(hook == I_USE || hook == I_RULE) {
		bool b;
		if(!strcmp(val, "1") || !strcmp(val, "true")) b = true; else if(!strcmp(val, "0") || !strcmp(val, "false")) b = false; else return AE_BAD_VALUE;
		if(hook == I_USE) s.set_fUse(b); else s.set_fRule(b);
		return AE_OK;
	}
	if(hook == I_LINK) {
		int idx = -1;
		if(*val) {                                    // имя присутствующего температурного датчика
			for(int i = 0; i < TNUMBER; i++) if(HP.sTemp[i].get_present() && !strcmp(val, HP.sTemp[i].get_name())) { idx = i; break; }
			if(idx < 0) return AE_RANGE;
		}
		s.set_link(idx);
		HP.updateLinkIP();                            // обновить ВСЕ привязки удалённых датчиков
		return AE_OK;
	}
	return AE_FAIL;
}
// Операции группы удалённых датчиков; нулевые указатели означают отсутствие операции.
static const ApiOps apiOpsIp = { 0, api_get_ip, api_set_ip, 0, 0, api_ip_n, api_ip_name, api_ip_ok };
// Группа параметров удалённых датчиков в общем реестре.
extern const ApiGroup ApiGrpIpsens;
const ApiGroup ApiGrpIpsens = { "ipsens", apiIpTab, sizeof(apiIpTab) / sizeof(apiIpTab[0]), &apiOpsIp };
#endif
