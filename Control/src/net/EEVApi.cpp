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

#ifdef EEV_DEF
// ---------------------------------------------------------------------------
// Реестр параметров веб-API: ЭРВ (eev.*). Ключ - прежняя строка eev_*: eev.trg, eev.kp ...
// Простые поля описаны смещениями в type_settingsEEV, остальное (положение, шаги с динамическими границами,
// коэффициенты ПИД с обратным знаком, текст) - через get/set. Алгоритмы два: ПИД и «Гибрид» (флаг eev.hyb, расчёт в
// EEV.cpp). Прежнее «прямое управление» и ключи ПИД2 удалены; их поля в EEPROM заняты гибридом и стартом по частоте.
// ---------------------------------------------------------------------------
static_assert(sizeof(RULE_EEV) == 1, "правило ЭРВ хранится одним байтом");
#define EO(f) offsetof(type_settingsEEV, f)
#define ES(nm, fl, kind, sc, hk, lo, hi) { nm, 0, (float)(lo), (float)(hi), 0, sc, PT_CALL, fl, kind, hk, 0 }
enum { E_POS = 1, E_POSP, E_POSPP, E_OH, E_ERR, E_MIN, E_MAX, E_TIME, E_KP, E_KI, E_KD, E_FREON, E_NAME, E_NOTE, E_REMARK, E_PINS,
       E_CTDELTA, E_MANUAL, E_PSP, E_SP, E_PHT, E_SPEED, E_RULE, E_POM, E_HYB };
static const char *const apiLabRuleEEV[] = { "TEVAOUT-T[PEVA]",
#ifdef TCOMPIN
	"TCOMPIN-T[PEVA]",
	#ifdef TEVAIN
	"TEVAOUT-TEVAIN", "TCOMPIN-TEVAIN", "TABLE[EVA,CON]",
	#endif
#endif
	"MANUAL", 0 };
#ifdef EEV_PREFER_PERCENT
	#define EPOS(nm, hk) ES(nm, 0, MK_NUM, 100, hk, 0, 100)       // положение в процентах от хода
#else
	#define EPOS(nm, hk) ES(nm, 0, MK_INT, 1, hk, 0, 8192)        // положение в шагах
#endif
// Ключи, форматы и ограничения параметров ЭРВ.
static const ApiParam apiEevTab[] = {
	ES(eev_POS,    PF_OFF, MK_INT, 1,  E_POS,   0, 8192),             // положение ЭРВ вручную: только при остановленном ТН (В-5)
	ES(eev_POSp,   PF_OFF, MK_NUM, 100, E_POSP, 0, 100),
	ES(eev_POSpp,  PF_RO, MK_TEXT, 1,  E_POSPP, 0, 0),                // «шаги (проценты%)» и ⇔ при движении
	ES(eev_OVERHEAT, PF_RO, MK_NUM, 100, E_OH,  0, 0),
	ES(eev_ERROR,  PF_RO, MK_INT, 1,   E_ERR,   0, 0),
	ES(eev_MIN,    0,     MK_INT, 1,   E_MIN,   0, 255),              // меньше максимума
	ES(eev_MAX,    PF_OFF, MK_INT, 1,   E_MAX,   0, 8192),             // не меньше минимума; смена перенастраивает драйвер
	ES(eev_TIME,   0,     MK_INT, 1,   E_TIME,  1, 1000),             // с; смена пересчитывает коэффициенты ПИД
	PN_I16(eev_TARGET,       0.01f, 50, 100, EO(tOverheat), 0),
	ES(eev_KP,     0,     MK_NUM, 1000, E_KP,   0, 32),   // в структуре хранятся отрицательными тысячными
	ES(eev_KI,     0,     MK_NUM, 1000, E_KI,   0, 32),
	ES(eev_KD,     0,     MK_NUM, 1000, E_KD,   0, 32),
	PN_I16(eev_PID2_delta,   0, 10, 100, EO(pid_zone), 0),                // зона ПИД, K; 0 - выкл.
	PN_U16(eev_PID_MAX,      0, 200, 1, EO(pid_max), 0),                  // шагов за период; 0 - без ограничения (гибрид берёт 45)
	PN_BIT(eev_HYB,          EO(flags), fEEV_Hybrid,        PT_B16, 0, E_HYB, 0, 0),   // алгоритм: 0 - ПИД, 1 - Гибрид; смена сбрасывает регулятор
	PN_I16(eev_KC,           0.1f, 10, 100, EO(hyb_Kc100), 0),            // гибрид: усиление, шагов на 1 K
	PN_U16(eev_TI,           10, 600, 1, EO(hyb_Ti), 0),                  // гибрид: время интегрирования, с
	PN_I16(eev_KFF,          0, 2, 100, EO(hyb_kff100), 0),               // гибрид: подача по частоте, 0 - выкл.
	PN_I16(eev_FFMAX,        1, 200, 1, EO(hyb_ffMax), 0),                // гибрид: предел подачи за период, шагов
	PN_I16(eev_OHMIN,        0, 10, 100, EO(hyb_ohMin100), 0),            // гибрид: нижний перегрев защиты, K; 0 - выкл.
	PN_BIT(eev_SPF,          EO(flags), fEEV_StartPosByFreq, PT_B16, 0, 0, 0, 0),  // стартовая позиция по частоте
	PN_I16(eev_SPHZ,         0, 30, 100, EO(sphz100), 0),                 // шагов на герц стартовой частоты, отопление и охлаждение
	PN_I16(eev_SPHZB,        0, 30, 100, EO(sphzb100), 0),                // то же для ГВС
	PN_I16(eev_CONST,        -5, 5, 100, EO(Correction), 0),
	#ifdef EEV_PREFER_PERCENT
	ES(eev_MANUAL, PF_OFF, MK_NUM, 100, E_MANUAL, 0, 100),
#else
	ES(eev_MANUAL, PF_OFF, MK_INT, 1, E_MANUAL, 0, 8192),
#endif
	{ eev_FREON, 0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, E_FREON, 0 },
	{ eev_RULE, apiLabRuleEEV, 0, 0, (uint16_t)EO(ruleEEV), 1, PT_E8, 0, 0, E_RULE, 0 },
	{ eev_NAME,   0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, E_NAME, 0 },
	{ eev_NOTE,   0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, E_NOTE, 0 },
	{ eev_REMARK, 0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, E_REMARK, 0 },
	{ eev_PINS,   0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, E_PINS, 0 },
	PN_BIT(eev_cCORRECT, EO(flags), fCorrectOverHeat, PT_B16, 0, 0, 0, 0),
	PN_U16(eev_cDELAY,       0, 10000, 1, EO(OHCor_Delay), 0),
	PN_U16(eev_cPERIOD,      0, 10000, 1, EO(OHCor_Period), 0),
	PN_I16(eev_cDELTA,       0, 50, 100, EO(OHCor_TDIS_TCON), 0),
	PN_I16(eev_cOH_MIN,      0, 50, 100, EO(OverheatMin), 0),
	PN_I16(eev_cOH_MAX,      0, 50, 100, EO(OverheatMax), 0),
	PN_I16(eev_cOH_START,    0, 50, 100, EO(OverHeatStart), 0),
	ES(eev_cOH_TDELTA, PF_RO, MK_NUM, 100, E_CTDELTA, 0, 0),           // null - целевая дельта не рассчитана
	PN_I16(eev_cDELTA_Thr,   0, 327.67f, 100, EO(OHCor_TDIS_TCON_Thr), 0),
	PN_U8 (eev_cOH_cDELTA_MAX, 0, 255, 1, EO(OHCor_TDIS_TCON_MAX), 0),
	PNH_U8(eev_SPEED,        5, 120, 1, EO(speedEEV), 0, E_SPEED),      // шагов в секунду
	PN_BIT(eev_CLOSE,        EO(flags), fEevClose,       PT_B16, 0, 0, 0, 0),
	PN_BIT(eev_LIGHT_START,  EO(flags), fLightStart,     PT_B16, 0, 0, 0, 0),
	PN_BIT(eev_START,        EO(flags), fStartFlagPos,   PT_B16, 0, 0, 0, 0),
	EPOS(eev_PRE_START_POS, E_PSP),
	EPOS(eev_START_POS, E_SP),
	EPOS(eev_PosAtHighTemp, E_PHT),
	PN_U8 (eev_DELAY_ON_PID, 0, 255, 1, EO(delayOnPid), 0),
	PN_U8 (eev_DELAY_START_POS, 0, 255, 1, EO(DelayStartPos), 0),
	PN_U8 (eev_DELAY_OFF,    0, 255, 1, EO(delayOff), 0),
	PN_U8 (eev_DELAY_ON,     0, 255, 1, EO(delayOn), 0),
	PN_BIT(eev_HOLD_MOTOR,   EO(flags), fHoldMotor,      PT_B16, 0, 0, 0, 0),
	PN_BIT(eev_PRESENT,      EO(flags), fPresent,        PT_B16, 0, 0, PF_RO, 0),
	PN_BIT(eev_SEEK_ZERO,    EO(flags), fOneSeekZero,    PT_B16, 0, 0, 0, 0),
	PN_BIT(eev_PID_P_ON_M,   EO(flags), fPID_PropOnMeasure, PT_B16, 0, E_POM, 0, 0),
	PN_BIT(eev_fEEVStartPosByTemp, EO(flags), fEEV_StartPosByTemp, PT_B16, 0, 0, 0, 0),
};
// Возвращает адрес структуры настроек ЭРВ для полей реестра.
// Индекс устройства не используется, данные не меняются.
static void *api_base_eev(uint8_t) { return HP.dEEV.get_save_addr(); }
// Даёт хукам типизированный адрес настроек единственного ЭРВ.
// Аргументов нет, память остаётся во владении драйвера.
static type_settingsEEV *api_eev(void) { return (type_settingsEEV *) HP.dEEV.get_save_addr(); }
// Читает вычисляемый атрибут ЭРВ по hook, индекс не используется.
// Записывает результат в o и возвращает код API.
static int api_get_eev(uint8_t hook, uint8_t, ApiOut *o)
{
	type_settingsEEV *d = api_eev();
	char t[40]; t[0] = 0;
	switch(hook) {
	case E_POS:   api_put_int(o, HP.dEEV.get_EEV()); break;
	case E_POSP:  api_put_dec(o, HP.dEEV.get_EEV() > 0 ? HP.dEEV.calc_percent(HP.dEEV.get_EEV()) : 0, 100); break;
	case E_POSPP: {
		int16_t p = HP.dEEV.get_EEV();
		_itoa(p, t); strcat(t, " (");
		char *e = dptoa(t + strlen(t), p > 0 ? HP.dEEV.calc_percent(p) : 0, 2);
		strcpy(e - 1, "%)");
		if(HP.dEEV.stepperEEV.isBusy()) strcat(t, "⇔");           // признак движения
		api_put_str(o, t); break; }
	case E_OH:    api_put_dec(o, HP.dEEV.get_Overheat(), 100); break;
	case E_ERR:   api_put_int(o, HP.dEEV.get_lastErr()); break;
	case E_MIN:   api_put_int(o, d->minSteps); break;
	case E_MAX:   api_put_int(o, d->maxSteps); break;
	case E_TIME:  api_put_int(o, d->pid_time); break;
	case E_KP:    api_put_dec(o, -d->pid.Kp, 1000); break;
	case E_KI:    api_put_dec(o, -d->pid.Ki, 1000); break;
	case E_KD:    api_put_dec(o, -d->pid.Kd, 1000); break;
	case E_FREON: api_put_str(o, noteFreon[HP.dEEV.get_typeFreon()]); break;
	case E_NAME:  api_put_str(o, HP.dEEV.get_name()); break;
	case E_NOTE:  api_put_str(o, HP.dEEV.get_note()); break;
	case E_REMARK: api_put_str(o, noteRemarkEEV[HP.dEEV.get_ruleEEV()]); break;
	case E_PINS:
		strcpy(t, "D"); _itoa(PIN_EEV1_D24, t); strcat(t, " D"); _itoa(PIN_EEV2_D25, t);
		strcat(t, " D"); _itoa(PIN_EEV3_D26, t); strcat(t, " D"); _itoa(PIN_EEV4_D27, t);
		api_put_str(o, t); break;
	case E_CTDELTA: if(HP.dEEV.get_OHCor_tdelta()) api_put_dec(o, HP.dEEV.get_OHCor_tdelta(), 100); else api_put(o, "null"); break;
#ifdef EEV_PREFER_PERCENT
	case E_MANUAL: api_put_dec(o, HP.dEEV.calc_percent(d->manualStep), 100); break;
	case E_PSP:    api_put_dec(o, HP.dEEV.calc_percent(d->preStartPos), 100); break;
	case E_SP:     api_put_dec(o, HP.dEEV.calc_percent(d->StartPos), 100); break;
	case E_PHT:    api_put_dec(o, HP.dEEV.calc_percent(d->PosAtHighTemp), 100); break;
#else
	case E_MANUAL: api_put_int(o, d->manualStep); break;
	case E_PSP:    api_put_int(o, d->preStartPos); break;
	case E_SP:     api_put_int(o, d->StartPos); break;
	case E_PHT:    api_put_int(o, d->PosAtHighTemp); break;
#endif
	default: return AE_FAIL;
	}
	return AE_OK;
}
// Принимает значение val для атрибута ЭРВ, заданного hook.
// Меняет настройку либо подаёт команду позиционирования и возвращает код API.
static int api_set_eev(uint8_t hook, uint8_t, const char *val)
{
	type_settingsEEV *d = api_eev();
	float x = my_atof(val);
	if(x == ATOF_ERROR) return AE_BAD_VALUE;
	switch(hook) {
	case E_POS: { if(x < d->minSteps || x > d->maxSteps) return AE_RANGE; if(!HP.beginEEVService(true)) return AE_BUSY; int8_t r = HP.dEEV.set_EEV(x); HP.endEEVService(); return r == OK ? AE_OK : AE_FAIL; }
	case E_POSP: { x = x * d->maxSteps / 100; if(x < d->minSteps || x > d->maxSteps) return AE_RANGE; if(!HP.beginEEVService(true)) return AE_BUSY; int8_t r = HP.dEEV.set_EEV(x); HP.endEEVService(); return r == OK ? AE_OK : AE_FAIL; }
	case E_MIN:  if(!eev_bounds_valid((uint8_t)x, d->maxSteps, EEV_CLOSE_STEP)) return AE_RANGE; d->minSteps = x; return AE_OK;
	case E_MAX: {
		int16_t xx = x;
		if(!eev_bounds_valid(d->minSteps, xx, EEV_CLOSE_STEP)) return AE_RANGE;
		if(xx != d->maxSteps) { if(!HP.beginEEVService()) return AE_BUSY; d->maxSteps = xx; HP.dEEV.InitStepper(); HP.endEEVService(); }
		return AE_OK; }
	case E_TIME: {
		uint16_t t = x;
		if(d->pid_time != t) {
			UpdatePIDbyTime(t, d->pid_time, d->pid);
			d->pid_time = t;
		}
		return AE_OK; }
	case E_KP: d->pid.Kp = -rd(x, 1000); return AE_OK;
	case E_KI: d->pid.Ki = -rd(x, 1000); return AE_OK;
	case E_KD: d->pid.Kd = -rd(x, 1000); return AE_OK;
#ifdef EEV_PREFER_PERCENT
	case E_MANUAL: { if(!HP.beginEEVService(true)) return AE_BUSY; int16_t next = HP.dEEV.calc_pos(rd(x, 100)); int8_t r = d->ruleEEV == MANUAL ? HP.dEEV.set_EEV(next) : OK; if(r == OK) d->manualStep = next; HP.endEEVService(); return r == OK ? AE_OK : AE_FAIL; }
	case E_PSP:    d->preStartPos = HP.dEEV.calc_pos(rd(x, 100)); return AE_OK;
	case E_SP:     d->StartPos = HP.dEEV.calc_pos(rd(x, 100)); return AE_OK;
	case E_PHT:    d->PosAtHighTemp = HP.dEEV.calc_pos(rd(x, 100)); return AE_OK;
#else
	case E_MANUAL: { if(x < d->minSteps || x > d->maxSteps) return AE_RANGE; if(!HP.beginEEVService(true)) return AE_BUSY; int8_t r = d->ruleEEV == MANUAL ? HP.dEEV.set_EEV(x) : OK; if(r == OK) d->manualStep = x; HP.endEEVService(); return r == OK ? AE_OK : AE_FAIL; }
	case E_PSP:    if(x < d->minSteps || x > d->maxSteps) return AE_RANGE; d->preStartPos = x; return AE_OK;
	case E_SP:     if(x < d->minSteps || x > d->maxSteps) return AE_RANGE; d->StartPos = x; return AE_OK;
	case E_PHT:    d->PosAtHighTemp = x; return AE_OK;
#endif
	}
	return AE_FAIL;
}
// Побочные эффекты записи обычных полей - те же, что были в ветках прежнего set_paramEEV
// Применяет побочное действие для сохранённой настройки с hook.
// Результата нет; настройки уже записаны ядром реестра.
static void api_after_eev(uint8_t hook)
{
	switch(hook) {
	case E_SPEED: HP.dEEV.stepperEEV.setSpeed(api_eev()->speedEEV); break;
	case E_RULE: case E_POM: HP.dEEV.resetPID(); break;
	case E_HYB:
		HP.dEEV.resetPID();
		journal.event(Journal::Stamp::Time, "EEV", "ALGORITHM", "Выбран алгоритм %s",
		              GETBIT(api_eev()->flags, fEEV_Hybrid) ? "Hybrid" : "PID");
		break;
	}
}
// Операции группы ЭРВ; нулевые указатели означают отсутствие операции.
static const ApiOps apiOpsEev = { api_base_eev, api_get_eev, api_set_eev, api_after_eev, 0 };
// Группа параметров ЭРВ в общем реестре.
extern const ApiGroup ApiGrpEev;
const ApiGroup ApiGrpEev = { "eev", apiEevTab, sizeof(apiEevTab) / sizeof(apiEevTab[0]), &apiOpsEev };

#endif
