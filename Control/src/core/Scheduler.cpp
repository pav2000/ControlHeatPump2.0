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

/*
 * Расписание: отдельная единица трансляции.
 *
 * Scheduler.h тянет Constant.h, а с ним Config.h, поэтому #ifdef
 * LOAD_VERIFICATION разрешается так же, как в главной единице трансляции.
 * Проверено сверкой размеров методов.
 */
#include "Scheduler.h"
#include "Settings.h"   // чтение старых форматов
#include "SchedulerCalc.h" // разбор календаря, проверяется на хосте
#include "Rtos.h"     // TaskSuspendAll
#include "HeatPump.h"     // HP: профиль, состояние, команды
#include "../hw/Hardware.h"     // readEEPROM_I2C / writeEEPROM_I2C
#include "../log/Journal.h"      // journal
#include "../util/Util.h"         // _crc16, urldecode, _itoa
#include "../util/DateTime.h"     // день недели и часы
#include "../net/ParamRegistry.h" // таблица параметров веб-API (внизу файла)

#define ifparam(s) if(strncmp(param, s, sizeof(s)-1) == 0)

Scheduler::Scheduler() {
	memset(&sch_data, 0, sizeof(sch_data));
	for(uint8_t i = 0; i < MAX_CALENDARS; i++) {
		strcpy(sch_data.Names[i], "Расписание 1");
		sch_data.Names[i][strlen(sch_data.Names[i]) - 1] += i;
	}
}

// Получить описание
const char* Scheduler::get_note(void)
{
	return sch_data.Flags & (1<<bScheduler_active) ? " активно" : " выключено";
}

// Возвращает указатель на запись календаря в TimeTable по его номеру
uint16_t Scheduler::Timetable_ptr(uint8_t num)
{
	return Scheduler_TimetablePtr(sch_data.Timetable, TIMETABLES_MAXSIZE, num);
}

// Установка профиля по календарю и текущему времени
// Возврат: -2 - расписание не активно, -1 - пустой календарь
int8_t Scheduler::calc_active_profile(void)
{
	// Связка: часы и текущий профиль - здесь, разбор календаря - в SchedulerCalc.
	current_hour = rtcSAM3X8.get_hours();
	if((sch_data.Flags & (1<<bScheduler_active)) == 0) {
		current_change = 0;
		return SCHDLR_NotActive;
	}
	uint8_t dw = rtcSAM3X8.get_day_of_week(); // 0 - вск
	if(dw == 0) dw = 6; else dw--;            // 0 - пон
	int8_t r = Scheduler_CalcProfile(sch_data.Timetable, TIMETABLES_MAXSIZE,
	                                 sch_data.Active, dw, current_hour, &current_change);
	return r == SCHDLR_KeepProfile ? HP.Prof.get_idProfile() : r;
}

int16_t Scheduler::get_temp_change(void)
{
	if(rtcSAM3X8.get_hours() != current_hour) calc_active_profile();
	return current_change;
}

// Вернуть строку параметра для веба, get_SCHDLR(param)
void Scheduler::web_get_param(char *param, char *result)
{
	uint8_t cnum;
	result += strlen(result);
	ifparam(WEB_SCH_On) {
		strcat(result, sch_data.Flags & (1<<bScheduler_active) ? cOne : cZero);
	} else ifparam(WEB_SCH_Active) {
		itoa(sch_data.Active, result, 10);
	} else ifparam(WEB_SCH_AutoSelectMonth) {
		if((cnum = param[sizeof(WEB_SCH_AutoSelectMonth)-1]) == '\0') cnum = sch_data.Active; else cnum -= '0';
		if(cnum >= MAX_CALENDARS) {
			strcat(result, "E33");
			return;
		}
		if(sch_data.AutoSelectMonthWeek[cnum]) itoa((sch_data.AutoSelectMonthWeek[cnum] >> 3) & 0xF, result, 10);
		else strcat(result, "-");
	} else ifparam(WEB_SCH_AutoSelectWeek) {
		if((cnum = param[sizeof(WEB_SCH_AutoSelectWeek)-1]) == '\0') cnum = sch_data.Active; else cnum -= '0';
		if(cnum >= MAX_CALENDARS) {
			strcat(result, "E33");
			return;
		}
		if(sch_data.AutoSelectMonthWeek[cnum]) itoa((sch_data.AutoSelectMonthWeek[cnum] & 0x7) + 1, result, 10);
		else strcat(result, "-");
	} else ifparam(WEB_SCH_Names) {
		uint8_t i = 0;
		for(; i < MAX_CALENDARS; i++) {
			strcat(result, sch_data.Names[i]);
			if(i == sch_data.Active) strcat(result, ":1;"); else strcat(result, ":0;");
		}
	} else ifparam(WEB_SCH_Name) { // NameX, X - номер
		if((cnum = param[sizeof(WEB_SCH_Name)-1]) == '\0') cnum = sch_data.Active; else cnum -= '0';
		if(cnum >= MAX_CALENDARS) {
			strcat(result, "E33");
			return;
		}
		strcat(result, sch_data.Names[cnum]);
	} else ifparam(WEB_SCH_Calendar) { // get_SCHDLR(CalendarX), X - расписание, если пусто, то активное.
		// Возврат: {wd+h};{profile+1|};... Если профайл -1(255), то вывод ""
		if((cnum = param[sizeof(WEB_SCH_Calendar)-1]) == '\0') cnum = sch_data.Active; else cnum -= '0';
		if(cnum >= MAX_CALENDARS) {
			strcat(result, "E33");
		} else {
			uint16_t ptr = Timetable_ptr(cnum);
			uint16_t max = ptr + sch_data.Timetable[ptr];
			if(max >= TIMETABLES_MAXSIZE) return;
			for(ptr++; ptr <= max; ptr++) {
				result += m_strlen(result);
				if(sch_data.Timetable[ptr]) itoa(sch_data.Timetable[ptr], result, 10);
				if(ptr < max) strcat(result, ";");
			}
		}
	} else ifparam(WEB_SCH_ActiveName) { // get_SCHDLR(AN)
		if(sch_data.Flags & (1<<bScheduler_active)) strcat(result, sch_data.Names[sch_data.Active]); else strcat(result, "-");
	}
}

// Фиксирует смену календаря одинаково для ручного и автоматического выбора.
void Scheduler::selectCalendar(uint8_t calendar)
{
	if(sch_data.Active == calendar) return;
	sch_data.Active = calendar;
	journal.event(Journal::Stamp::Time, "SCHED", "SELECT", "Выбран календарь %d", (int)calendar + 1);
}

// Установить параметр из веба, set_SCHDLR(param=val)
// Возврат: 0 - ok, 1 - неверный номер расписания, 2 - не хватает места для календаря
uint8_t Scheduler::web_set_param(char *param, char *val)
{
	uint8_t cnum;
	ifparam(WEB_SCH_On) {
		if(atoi(val)) { // Вкл.
			sch_data.Flags |= (1<<bScheduler_active);
		} else { // Выкл.
			sch_data.Flags &= ~(1<<bScheduler_active);
			if (HP.get_State() == pWAIT_HP) HP.sendCommand(pRESUME);   // Если расписание не активно и есть режим ожидания (т.е.изменение флага расписания) надо подать команду старт
		}
	} else ifparam(WEB_SCH_Active) {
		cnum = atoi(val);
		if(cnum >= MAX_CALENDARS) return 1;
		selectCalendar(cnum);
	} else ifparam(WEB_SCH_AutoSelectMonth) {
		if((cnum = param[sizeof(WEB_SCH_AutoSelectMonth)-1]) == '\0') cnum = sch_data.Active; else cnum -= '0';
		if(cnum >= MAX_CALENDARS) return 1;
		uint8_t n = atoi(val);
		if(n == 0) sch_data.AutoSelectMonthWeek[cnum] = 0;
		else sch_data.AutoSelectMonthWeek[cnum] = (sch_data.AutoSelectMonthWeek[cnum] & 0x7) | (n << 3);
	} else ifparam(WEB_SCH_AutoSelectWeek) {
		if((cnum = param[sizeof(WEB_SCH_AutoSelectWeek)-1]) == '\0') cnum = sch_data.Active; else cnum -= '0';
		if(cnum >= MAX_CALENDARS) return 1;
		if(sch_data.AutoSelectMonthWeek[cnum]) {
			uint8_t n = atoi(val);
			if(n > 0) n--;
			sch_data.AutoSelectMonthWeek[cnum] = (sch_data.AutoSelectMonthWeek[cnum] & ~0x7) | n;
		}
	} else ifparam(WEB_SCH_Name) { // NameX, X - номер
		if((cnum = param[sizeof(WEB_SCH_Name)-1]) == '\0') cnum = sch_data.Active; else cnum -= '0';
		if(cnum >= MAX_CALENDARS) return 1;
		urldecode(sch_data.Names[cnum], val, sizeof(sch_data.Names[0]));
	} else ifparam("Clear") {
		memset(&sch_data.Timetable, 0, sizeof(sch_data.Timetable));
	} else ifparam(WEB_SCH_Calendar) { // CalendarX=str, X - расписание, если пусто, то активное; str = length;{wday+h;profile|-1; wday+h;profile|-1; ...}
		if((cnum = param[sizeof(WEB_SCH_Calendar)-1]) == '\0') cnum = sch_data.Active; else cnum -= '0';
		if(cnum >= MAX_CALENDARS) return 1;
		int8_t r = Scheduler_SetCalendar(sch_data.Timetable, TIMETABLES_MAXSIZE, MAX_CALENDARS, cnum, val);
		if(r == 2) {
			journal.jprintf("Scheduler full: calendar %d does not fit in %d\n", cnum + 1, TIMETABLES_MAXSIZE);
			return 2;
		}
	}
	return OK;
}

// Берёт замок настроек и сохраняет расписание. Возвращает OK либо код отказа.
int8_t Scheduler::save(void)
{
    SettingsLock lock(HP.saving);
    return lock ? save_locked() : ErrorNumber(ErrorCatalog::Code::kI2C_BUSY);
}

// Записывает и проверяет расписание при уже взятом замке. Возвращает OK либо код отказа.
int8_t Scheduler::save_locked(void)
{
    // Пишем всегда НОВЫМ форматом: область опознаёт себя сама, поэтому
    // расписание, сохранённое раньше настроек, ничего не ломает.
    uint8_t hdr[REC_HDR_SIZE];
    rec_hdr_put(hdr, NTAG_Scheduler, sizeof(sch_data));
    sch_data.Flags &= 1;
    uint16_t crc16 = get_crc16((uint8_t *)&sch_data);
    int8_t err = ErrorNumber(ErrorCatalog::Code::kSETTINGS_WRITE);
    if(!writeEEPROM_I2C(I2C_SCHEDULER_EEPROM, hdr, sizeof(hdr)) &&
       !writeEEPROM_I2C(I2C_SCHEDULER_EEPROM + REC_HDR_SIZE, (byte*)&sch_data, sizeof(sch_data)) &&
       !writeEEPROM_I2C(I2C_SCHEDULER_EEPROM + REC_HDR_SIZE + sizeof(sch_data), (byte*)&crc16, sizeof(crc16))) {
        uint32_t base;
        uint16_t len;
        err = read_region(base, len);
        if(err == OK) {
            err = base == I2C_SCHEDULER_EEPROM + REC_HDR_SIZE && len == sizeof(sch_data)
                  ? check_crc16_eeprom(base, len) : ErrorNumber(ErrorCatalog::Code::kSETTINGS_DATA);
        }
    }
    if(err == OK) {
        if(DBG_ON(DBG_CFG)) journal.jprintf_time("CFG: расписание записано, %u байт, CRC16=%04X\n",
                                               (unsigned)(sizeof(sch_data) + sizeof(crc16)), (unsigned)crc16);
    } else {
        HP.set_Warning(ErrorCatalog::Code::kSETTINGS_WRITE, "schedule", -err,
                       err == ErrorNumber(ErrorCatalog::Code::kSETTINGS_WRITE) ? "Не удалось записать расписание" :
                       err == ErrorNumber(ErrorCatalog::Code::kSETTINGS_READ) ? "Контрольное чтение расписания не удалось" :
                       "Проверка записи расписания не прошла");
        return ErrorNumber(ErrorCatalog::Code::kSETTINGS_WRITE);
    }
    return OK;
}

// Привести данные, прочитанные из записи любой длины, к нынешним пределам.
// lost - при чтении записи старой длины в отброшенных календарях были данные.
// Остальное (обрезка буфера календарей) сделано при распаковке.
void Scheduler::fix_loaded(Scheduler_Data *d, bool lost)
{
	if(lost) {
		char detail[80];
		m_snprintf(detail, sizeof(detail), "Отброшены календари %d–%d", MAX_CALENDARS + 1, MAX_CALENDARS_OLD);
		HP.log_Event(ErrorCatalog::Code::kSETTINGS_DATA, "SCHED", {}, detail);
	}
	if(Scheduler_FixActive(&d->Flags, &d->Active, MAX_CALENDARS, 1 << bScheduler_active)) {
		HP.log_Event(ErrorCatalog::Code::kSETTINGS_DATA, "SCHED", {}, "Неверный номер календаря, расписание отключено");
	}
}

// Распаковать запись старой длины (9 календарей) из буфера src в d.
// Возвращает true, если в отброшенных календарях были данные.
static bool unpack_old(Scheduler_Data *d, const uint8_t *src)
{
	const uint8_t *tt  = src + 2 + MAX_CALENDARS_OLD * 32;
	const uint8_t *asw = tt + TIMETABLES_MAXSIZE;
	memcpy(d, src, 2 + MAX_CALENDARS * 32);                 // Flags, Active, имена первых календарей
	memcpy(d->Timetable, tt, TIMETABLES_MAXSIZE);
	memcpy(d->AutoSelectMonthWeek, asw, MAX_CALENDARS);
	bool lost = Scheduler_TrimTimetable(d->Timetable, TIMETABLES_MAXSIZE, MAX_CALENDARS);
	for(uint8_t i = MAX_CALENDARS; i < MAX_CALENDARS_OLD; i++) if(asw[i]) lost = true;
	return lost;
}

// Читает расписание из EEPROM в data для экспорта или применяет при пустом data.
// version задаёт эпоху старого формата, 0 использует текущую. Возвращает длину либо код отказа.
int16_t Scheduler::load(uint8_t *data, uint8_t version)
{
	uint32_t base;
	uint16_t len;
	bool legacy;
	int16_t ret = read_region(base, len, &legacy);
	if(ret != OK) {
		if(i2cBootLog) journal.jprintf("   Schedule          ERROR, invalid header, code %d\n", int(ret));
		else if(!data && DBG_ON(DBG_CFG)) journal.jprintf_time("CFG: ошибка области расписания (%d)\n", int(ret));
		return ret;
	}
const char *tag = base == I2C_SCHEDULER_EEPROM ? "untagged" : legacy ? "tag 0x5AA5" : "tag 0x5BA5";
	const char *crcNote = ", CRC16 not checked";
#ifdef LOAD_VERIFICATION
	if(base != I2C_SCHEDULER_EEPROM || legacy_scheduler_has_crc(version ? version : HP.Option.ver)) {
		ret = check_crc16_eeprom(base, len);
		crcNote = "";
		if(ret != OK) {
			if(i2cBootLog) journal.jprintf("   Schedule          ERROR, %s, %s\n", tag,
			                               ret == ErrorNumber(ErrorCatalog::Code::kSETTINGS_DATA) ? "CRC16 mismatch" : "I2C read failed");
			else if(!data && DBG_ON(DBG_CFG)) journal.jprintf_time("CFG: ошибка проверки расписания (%d)\n", int(ret));
			return ret;
		}
	}
#else
	(void)version;
#endif
	// Загрузка при старте или из сериализованного веб-API. При отказе
	// чтения действующее расписание сохраняется целиком.
	static Scheduler_Data candidate;
	Scheduler_Data *d = data ? (Scheduler_Data *) data : &candidate;
	bool lost = false, fail;
	if(len == SCHEDULER_LEN_NEW) {
		fail = readEEPROM_I2C(base, (uint8_t *) d, sizeof(*d));
	} else {                                              // прежняя длина: читаем кусками, без буфера на 800 байт
		uint8_t asw[MAX_CALENDARS_OLD];
		fail = readEEPROM_I2C(base, (uint8_t *) d, 2 + MAX_CALENDARS * 32)
		    || readEEPROM_I2C(base + 2 + MAX_CALENDARS_OLD * 32, d->Timetable, TIMETABLES_MAXSIZE)
		    || readEEPROM_I2C(base + 2 + MAX_CALENDARS_OLD * 32 + TIMETABLES_MAXSIZE, asw, sizeof(asw));
		if(!fail) {
			memcpy(d->AutoSelectMonthWeek, asw, MAX_CALENDARS);
			lost = Scheduler_TrimTimetable(d->Timetable, TIMETABLES_MAXSIZE, MAX_CALENDARS);
			for(uint8_t i = MAX_CALENDARS; i < MAX_CALENDARS_OLD; i++) if(asw[i]) lost = true;
		}
	}
	if(fail) {
		if(i2cBootLog) journal.jprintf("   Schedule          ERROR, %s, I2C read failed\n", tag);
		else if(!data && DBG_ON(DBG_CFG)) journal.jprintf_time("CFG: чтение расписания не удалось\n");
		return ErrorNumber(ErrorCatalog::Code::kSETTINGS_READ);
	}
	d->Flags = legacy ? (d->Flags >> 1) & 1 : d->Flags & 1;
	fix_loaded(d, lost);
	ret = sizeof(*d);
	if(data) {                                            // экспорт: за данными контрольная сумма уже обработанных данных
		uint16_t crc = get_crc16((uint8_t *) d);
		memcpy(data + sizeof(*d), &crc, sizeof(crc));
		ret += sizeof(crc);
	} else {
		uint8_t suspended = TaskSuspendAll();
		memcpy(&sch_data, d, sizeof(sch_data));
		if(suspended) xTaskResumeAll();
	}
	if(i2cBootLog) journal.jprintf("   Schedule          OK, %s, %u calendars%s\n", tag,
	                               unsigned(len == SCHEDULER_LEN_NEW ? MAX_CALENDARS : MAX_CALENDARS_OLD), crcNote);
	else if(!data && DBG_ON(DBG_CFG)) journal.jprintf_time("CFG: расписание прочитано, %u байт из EEPROM\n", unsigned(len));
	return ret;
}

// Проверяет секцию расписания в buf длиной avail, учитывая hint из заголовка, если он задан.
// Возвращает длину данных без CRC либо 0 при отказе.
uint16_t Scheduler::file_data_len(const uint8_t *buf, uint16_t avail, uint16_t hint, bool verify)
{
#ifdef LOAD_VERIFICATION
	verify = true;
#endif
	uint16_t len = 0;
	const uint16_t cand[2] = { SCHEDULER_LEN_NEW, SCHEDULER_LEN_OLD };
	for(uint8_t i = 0; i < 2 && !len; i++) {
		if(hint && hint != cand[i]) continue;
		if(avail < cand[i] + 2) continue;
		if(verify) {
			uint16_t crc = 0xFFFF;
			for(uint16_t k = 0; k < cand[i]; k++) crc = _crc16(crc, buf[k]);
			if(crc != rec_hdr_tag(buf + cand[i])) continue;
		}
		len = cand[i];
	}
	return len;
}

// Загружает расписание из buf длиной avail, hint задаёт ожидаемую длину или 0.
// Возвращает OK либо код ошибки формата или CRC.
int8_t Scheduler::loadFromBuf(byte *buf, uint16_t avail, uint16_t hint, bool trace, bool legacy)
{
	const uint16_t len = file_data_len(buf, avail, hint);
	if(!len) {
		if(trace) journal.jprintf_time("CFG: неверная длина или CRC расписания (%u байт, ожидается %u)\n", (unsigned)avail, (unsigned)hint);
		return ErrorNumber(ErrorCatalog::Code::kSETTINGS_DATA);
	}
	bool lost = false;
	if(len == SCHEDULER_LEN_NEW) memcpy((byte *) &sch_data, buf, sizeof(sch_data));
	else lost = unpack_old(&sch_data, buf);
	sch_data.Flags = legacy ? (sch_data.Flags >> 1) & 1 : sch_data.Flags & 1;
	fix_loaded(&sch_data, lost);
	if(trace) journal.jprintf_time("CFG: расписание из файла, %u байт, CRC16=%04X\n",
	                              (unsigned)(len + 2), (unsigned)rec_hdr_tag(buf + len));
	return OK;
}

// Рассчитать контрольную сумму для данных на входе входная сумма на выходе новая
uint16_t Scheduler::get_crc16(uint8_t *data)
{
	uint16_t crc = 0xFFFF;
	for(uint16_t i = 0; i < sizeof(sch_data); i++) crc = _crc16(crc, data[i]);
	return crc;
}

// Читает заголовок расписания из EEPROM. Возвращает OK с адресом base и длиной len
// либо код ошибки чтения или размера.
int8_t Scheduler::read_region(uint32_t &base, uint16_t &len, bool *legacy)
{
	uint8_t hdr[REC_HDR_SIZE];
	base = I2C_SCHEDULER_EEPROM;
	if(readEEPROM_I2C(base, hdr, sizeof(hdr))) return ErrorNumber(ErrorCatalog::Code::kSETTINGS_READ);
	const uint16_t tag = rec_hdr_tag(hdr);
	if(legacy) *legacy = tag != NTAG_Scheduler;
	if(tag == NTAG_Scheduler || tag == NTAG_SchedulerLegacy) {
		len = rec_hdr_len(hdr);
		if(len != SCHEDULER_LEN_NEW && len != SCHEDULER_LEN_OLD) {
			return ErrorNumber(ErrorCatalog::Code::kSETTINGS_DATA);
		}
		base += REC_HDR_SIZE;
	} else len = SCHEDULER_LEN_OLD;
	return OK;
}

bool Scheduler::UsesProfile(uint8_t profile)
{
	return Scheduler_UsesProfile(sch_data.Timetable, TIMETABLES_MAXSIZE, MAX_CALENDARS, profile);
}

// ---------------------------------------------------------------------------
// Реестр параметров веб-API: расписание. Группа sched (включено, активный календарь, его имя) и группа cal
// (cal.<номер с 0>.name / .asm / .asw / .data). Календарь .data - прежняя строка потока записей
// «{сутки<<5|час};{код};...» (разбор и сборка остались в морде), запись принимает «длина;{...};» как раньше.
// Всё идёт через прежние web_get_param / web_set_param, поэтому поведение то же.
// ---------------------------------------------------------------------------
enum { SC_ON = 1, SC_AN, SC_ACTIVE };
static const ApiParam apiSchedTab[] = {
	{ "on",          0, 0, 0, 0, 1, PT_CALL, 0, MK_BOOL, SC_ON, 0 },
	{ "active",      0, 0, MAX_CALENDARS - 1, 0, 1, PT_CALL, 0, MK_INT, SC_ACTIVE, 0 },   // номер активного календаря с 0
	{ "active_name", 0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_STR,  SC_AN, 0 },
};
static int api_get_sched(uint8_t hook, uint8_t, ApiOut *o)
{
	char t[40]; t[0] = 0;
	if(hook == SC_ON) {
		HP.Schdlr.web_get_param((char*) WEB_SCH_On, t);
		api_put(o, t[0] == '1' ? "true" : "false");
	} else if(hook == SC_ACTIVE) {
		HP.Schdlr.web_get_param((char*) WEB_SCH_Active, t);
		api_put(o, t);
	} else if(hook == SC_AN) {
		HP.Schdlr.web_get_param((char*) WEB_SCH_ActiveName, t);
		if(t[0] == '-' && !t[1]) api_put(o, "null"); else api_put_str(o, t);   // расписание выключено - имени нет
	} else return AE_FAIL;
	return AE_OK;
}
static int api_set_sched(uint8_t hook, uint8_t, const char *val)
{
	char t[4];
	if(hook == SC_ON) {
		if(!strcmp(val, "1") || !strcmp(val, "true")) strcpy(t, "1"); else if(!strcmp(val, "0") || !strcmp(val, "false")) strcpy(t, "0"); else return AE_BAD_VALUE;
		return HP.Schdlr.web_set_param((char*) WEB_SCH_On, t) == OK ? AE_OK : AE_FAIL;
	}
	if(hook == SC_ACTIVE) return HP.Schdlr.web_set_param((char*) WEB_SCH_Active, (char*) val) == OK ? AE_OK : AE_RANGE;   // границы проверило ядро
	return AE_FAIL;
}
static const ApiOps apiOpsSched = { 0, api_get_sched, api_set_sched, 0, 0, 0, 0, 0 };
extern const ApiGroup ApiGrpSched;      // без предварительного extern const имела бы внутреннюю привязку
const ApiGroup ApiGrpSched = { "sched", apiSchedTab, sizeof(apiSchedTab) / sizeof(apiSchedTab[0]), &apiOpsSched };

enum { CL_NAME = 1, CL_ASM, CL_ASW, CL_DATA };
static const ApiParam apiCalTab[] = {
	{ "name", 0, 0, 0, 0, 1, PT_CALL, 0, MK_TEXT, CL_NAME, 0 },
	{ "asm",  0, 0, 12, 0, 1, PT_CALL, 0, MK_INT, CL_ASM, 0 },     // автовыбор: месяц, 0 - нет
	{ "asw",  0, 0, 3, 0, 1, PT_CALL, 0, MK_INT, CL_ASW, 0 },      // автовыбор: декада (при asm = 0 запись игнорируется)
	{ "data", 0, 0, 0, 0, 1, PT_CALL, 0, MK_TEXT, CL_DATA, 0 },    // поток записей календаря
};
static uint8_t api_cal_n(void) { return MAX_CALENDARS; }
static const char *api_cal_name(uint8_t i) { static const char *const n[] = { "0", "1", "2", "3", "4", "5", "6", "7", "8" }; return n[i]; }   // const
static uint8_t api_cal_ok(uint8_t) { return 1; }
static_assert(MAX_CALENDARS <= 9, "имена календарей в таблице api_cal_name - увеличить при росте MAX_CALENDARS");
// Имя параметра для web_*_param: «ASM2», «Calendar0» ...
static void api_cal_param(char *dst, const char *base, uint8_t dev) { strcpy(dst, base); size_t l = strlen(dst); dst[l] = (char)('0' + dev); dst[l + 1] = 0; }
static int api_get_cal(uint8_t hook, uint8_t dev, ApiOut *o)
{
	char prm[16], t[40]; t[0] = 0;
	switch(hook) {
	case CL_NAME: api_cal_param(prm, WEB_SCH_Name, dev); HP.Schdlr.web_get_param(prm, t); api_put_str(o, t); break;
	case CL_ASM:  api_cal_param(prm, WEB_SCH_AutoSelectMonth, dev); HP.Schdlr.web_get_param(prm, t); api_put(o, t[0] == '-' ? "0" : t); break;
	case CL_ASW:  api_cal_param(prm, WEB_SCH_AutoSelectWeek, dev); HP.Schdlr.web_get_param(prm, t); api_put(o, t[0] == '-' ? "0" : t); break;
	case CL_DATA:
		if(o->cap - o->len < 2300) return AE_TOO_BIG;       // до 500 записей по 4 знака; пишется в свободную часть буфера и экранируется на месте
		{ char *b = o->p + o->len + 1; b[0] = 0;
		  api_cal_param(prm, WEB_SCH_Calendar, dev); HP.Schdlr.web_get_param(prm, b);
		  api_str_inplace(o); }
		break;
	default: return AE_FAIL;
	}
	return AE_OK;
}
static int api_set_cal(uint8_t hook, uint8_t dev, const char *val)
{
	char prm[16];
	switch(hook) {
	case CL_NAME:
		if(strlen(val) >= sizeof(HP.Schdlr.sch_data.Names[0])) return AE_RANGE;
		strcpy(HP.Schdlr.sch_data.Names[dev], val);        // текст уже раскодирован ядром
		return AE_OK;
	case CL_ASM: api_cal_param(prm, WEB_SCH_AutoSelectMonth, dev); return HP.Schdlr.web_set_param(prm, (char*) val) == OK ? AE_OK : AE_FAIL;
	case CL_ASW: api_cal_param(prm, WEB_SCH_AutoSelectWeek, dev);  return HP.Schdlr.web_set_param(prm, (char*) val) == OK ? AE_OK : AE_FAIL;
	case CL_DATA: {
		api_cal_param(prm, WEB_SCH_Calendar, dev);
		uint8_t r = HP.Schdlr.web_set_param(prm, (char*) val);   // val - рабочая копия ядра: разбор её портит
		return r == OK ? AE_OK : (r == 2 ? AE_TOO_BIG : AE_BAD_VALUE); }
	}
	return AE_FAIL;
}
static const ApiOps apiOpsCal = { 0, api_get_cal, api_set_cal, 0, 0, api_cal_n, api_cal_name, api_cal_ok };
extern const ApiGroup ApiGrpCal;
const ApiGroup ApiGrpCal = { "cal", apiCalTab, sizeof(apiCalTab) / sizeof(apiCalTab[0]), &apiOpsCal };
