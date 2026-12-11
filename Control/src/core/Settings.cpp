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

// Прошивка также включает код, разработанный Vadim Kulakov (vad7@yahoo.com, vad711).

/*
 * Настройки ТН: сохранение и чтение в i2c EEPROM (формат с тегами и старый),
 * счётчики моточасов, сброс к заводским значениям, а также разбор и выдача
 * веб-параметров сети, времени и опций. Импорт файла проверяет настройки,
 * профили и расписание перед применением.
 *
 * HeatPump.h тянет Constant.h, а с ним Config.h, поэтому условия
 * (USE_SCHEDULER, NEXTION и прочие) разрешаются
 * так же, как в главной единице трансляции. Проверено сверкой размеров
 * методов.
 */
#include "HeatPump.h"     // HeatPump, HP, Status, устройства и датчики
#include "../net/Network.h"      // initW5500, setW5500PingBlocked, check_address
#include "Rtos.h"         // _delay, SemaphoreTake/Give
#include "../log/Statistics.h"   // Stats
#include "../net/WebShared.h"    // Socket[]
#include "Profile.h"      // Prof
#include "../util/Util.h"         // _itoa, ftoa
#include "../net/Message.h"      // Message
#include "../hw/Nextion.h"      // myNextion
#include "../hw/Clock.h"        // get_NTP_result
#include "Protections.h"
#include "../net/ParamRegistry.h" // таблицы параметров веб-API
#include "../hw/FcSettings.h" // проверка модели и миграция записи ПЧ
#include <stddef.h>               // offsetof

// Развёрнутый журнал загрузки включается только на старте.
bool i2cBootLog = false;
// Признак частичного чтения основного блока для итоговой строки при старте.
static bool bootSettingsPartial;

// Сохранение и загрузка настроек, счётчиков моточасов и параметров,
// задаваемых из web-морды: сеть, часы, опции, хеши паролей.

// Записи в СТАРОМ формате больше нет. Она была здесь и занимала около
// семидесяти строк; удалена вместе с переходом на новый формат (шаг 6 плана).
// Причина не в чистоте: пока функция существует, её однажды кто-нибудь
// вызовет, и на носителе окажется смесь форматов. Читатель старого формата
// остаётся - он в секции чтения старого формата ниже.

// Копирует из from в to не более have доступных и want ожидаемых байтов.
// При пустом to пропускает запись, при короткой записи сохраняет хвост назначения.
static void copy_min(void *to, const uint8_t *from, uint16_t have, uint16_t want)
{
	if(to) memcpy(to, from, have <= want ? have : want);
}

// Переносит участки старой записи в рабочую структуру без резервных байтов.
// Интервалы содержат начальное смещение и исключающую верхнюю границу.
static void legacy_spans(void *dst, const uint8_t *src, uint16_t len,
                         const uint16_t *spans, size_t count)
{
	auto *out = static_cast<uint8_t *>(dst);
	for(size_t i = 0; i < count; i += 2) {
		const uint16_t begin = spans[i], end = spans[i + 1];
		if(len > begin) memcpy(out, src + begin, min(end, len) - begin);
		out += end - begin;
	}
}

// Преобразует старую запись настроек в рабочую раскладку 153.
// Неизвестные участки коротких старых записей сохраняют текущие значения.
static void load_legacy_record(uint16_t tag, void *dst, uint16_t size,
                               const uint8_t *src, uint16_t len, uint8_t ver)
{
	static constexpr uint16_t option[] = {0, 7, 8, 28, 30, 34, 36, 38, 44, 46, 50, 53, 54, 58};
	static constexpr uint16_t date[] = {0, 63, 64, 68};
	static constexpr uint16_t net[] = {0, 1, 8, 12, 16, 20, 24, 28, 32, 70, 72, 74, 75, 115, 116, 120};
	static constexpr uint16_t message[] = {0, 34, 40, 159, 164, 270};
	static constexpr uint16_t mqtt[] = {0, 1, 2, 36, 40, 134, 140, 162, 178, 194};
	static constexpr uint16_t adc[] = {0, 5, 7, 13};
	static constexpr uint16_t eev[] = {0, 14, 15, 43, 44, 62, 66, 70};
	auto *out = static_cast<uint8_t *>(dst);
	switch(tag) {
	case NTAG_Option: {
		legacy_spans(dst, src, len, option, sizeof(option) / sizeof(*option));
		auto &opt = *static_cast<type_optionHP *>(dst);
		uint16_t flags = len >= 4 ? rec_hdr_tag(src + 2) : opt.flags;
		uint16_t flags2 = len >= 54 ? rec_hdr_tag(src + 52) : opt.flags2;
		HeatingSettingsMigrate(flags, flags2, ver, len >= 4, len >= 54);
		opt.flags = len >= 4 ? (flags & 0x3f) | ((flags & 0x1c00) >> 4) | ((flags & 0x4000) >> 5) : flags;
		opt.flags2 = flags2 & 0xf;
		break;
	}
	case NTAG_DateTime: legacy_spans(dst, src, len, date, sizeof(date) / sizeof(*date)); out[0] &= 3; break;
	case NTAG_Network:
		legacy_spans(dst, src, len, net, sizeof(net) / sizeof(*net));
		if(len >= 2) out[0] = (src[0] & 7) | ((src[0] & 0x20) >> 2) | ((src[1] & 1) << 4);
		break;
	case NTAG_Message: legacy_spans(dst, src, len, message, sizeof(message) / sizeof(*message)); out[1] &= 3; break;
	case NTAG_clMQTT: legacy_spans(dst, src, len, mqtt, sizeof(mqtt) / sizeof(*mqtt)); break;
	case NTAG_sADC: legacy_spans(dst, src, len, adc, sizeof(adc) / sizeof(*adc)); break;
	case NTAG_sTemp:
		copy_min(dst, src, len, size);
		if(len >= 14) out[13] = (src[13] & 0x1f) | ((src[13] & 0x80) >> 2);
		break;
	case NTAG_sFrequency:
		copy_min(dst, src, len, size);
		if(len >= 6) out[5] = (src[5] & 1) | ((src[5] & 0x10) >> 3);
		break;
#ifdef EEV_DEF
	case NTAG_dEEV: {
		legacy_spans(dst, src, len, eev, sizeof(eev) / sizeof(*eev));
		if(len >= 54) {
			uint16_t flags = rec_hdr_tag(src + 52);
			if(ver < 151) flags &= 0x3ff;
			auto &settings = *static_cast<type_settingsEEV *>(dst);
			settings.flags = (flags & 3) | ((flags & 0xf8) >> 1)
			               | ((flags & 0x200) >> 2) | ((flags & 0x1800) >> 3);
		}
		break;
	}
#else
	(void)eev;
#endif
	case NTAG_sIP: copy_min(dst, src, len, size); out[1] &= 3; break;
	default: copy_min(dst, src, len, size); break;
	}
}

// Переносит старую запись ПЧ в рабочую раскладку после проверки модели.
// Старый декодер восстанавливает отсутствующие калибровки и предел генератора.
static void load_legacy_drive(uint8_t *dst, uint16_t size, const uint8_t *src, uint16_t len)
{
	uint8_t old[50];
#ifndef FC_VACON
	const uint16_t flagsOffset = size == 42 ? 42 : 36;
	fcLoadSettings(old, flagsOffset + 4, src, len, configuredFcSettings, DEF_FC_MAX_FREQ_GEN);
	memcpy(dst, old, size - 2);
	memcpy(dst + size - 2, old + flagsOffset + 2, 2);
#else
	fcLoadSettings(old, size + 1, src, len, configuredFcSettings, DEF_FC_MAX_FREQ_GEN);
	memcpy(dst, old, 36);
	dst[36] = ((old[36] & 2) >> 1) | ((old[36] & 0x20) >> 4);
	memcpy(dst + 37, old + 38, size - 37);
#endif
}

// Обнуляет свободные старшие биты в рабочей записи после копирования.
// tag задаёт тип записи, dst указывает на уже проверенное назначение.
static void clear_reserved_settings_flags(uint16_t tag, void *dst)
{
	auto *bytes = static_cast<uint8_t *>(dst);
	switch(tag) {
	case NTAG_Option: {
		auto &opt = *static_cast<type_optionHP *>(dst);
		opt.flags &= 0x3ff;
		opt.flags2 &= 0x0f;
		break;
	}
	case NTAG_DateTime: bytes[0] &= 3; break;
	case NTAG_Network: bytes[0] &= 0x1f; break;
	case NTAG_Message: bytes[1] &= 3; break;
	case NTAG_sTemp: bytes[13] &= 0x3f; break;
	case NTAG_sFrequency: bytes[5] &= 3; break;
	case NTAG_sIP: bytes[1] &= 3; break;
#ifdef EEV_DEF
	case NTAG_dEEV: static_cast<type_settingsEEV *>(dst)->flags &= 0x3ff; break;
#endif
	}
}

// Присваивает изменённым записям отдельные теги нового формата.
// Записи с прежней раскладкой и END сохраняют свои теги.
static uint16_t settings_tag(uint16_t tag)
{
	switch(tag) {
	case NTAG_sInput: case NTAG_sIP: case NTAG_dSDM: case NTAG_END: return tag;
	default: return tag + NEW_TAG_OFFSET;
	}
}

// Читает тело с CRC из EEPROM либо файла в buffer ёмкостью capacity (from_RAM определяет источник).
// newFormat включает проверку пролога, size получает размер, cause — локальную причину отказа.
// Возвращает код результата из каталога, включая ноль при успехе.
static ErrorCatalog::Code read_settings_block(uint8_t *&buffer, uint16_t capacity, uint8_t from_RAM,
                                  bool newFormat, uint16_t &size, uint16_t &cause)
{
	if(from_RAM) {
		const uint32_t block = settings_file_block_size(buffer, capacity);
		if(!block) {
			cause = static_cast<uint16_t>(SettingsDataCause::Length);
			return ErrorCatalog::Code::kSETTINGS_DATA;
		}
		size = block - sizeof(size);
		buffer += sizeof(size);
	} else {
		if(!buffer || (cause = readEEPROM_I2C(I2C_SETTING_EEPROM, (byte*)&size, sizeof(size))))
			return ErrorCatalog::Code::kSETTINGS_READ;
	}
	if(newFormat && settings_head_check(size, VER_SAVE, VER_SAVE, NEW_HDR_SIZE) == SETHEAD_EMPTY) {
		cause = static_cast<uint16_t>(SettingsDataCause::Header);
		return ErrorCatalog::Code::kSETTINGS_DATA;
	}
	if(!from_RAM) {
		if(size > capacity || !settings_len_ok(size, I2C_PROFILE_EEPROM - I2C_SETTING_EEPROM)) {
			cause = static_cast<uint16_t>(SettingsDataCause::Length);
			return ErrorCatalog::Code::kSETTINGS_DATA;
		}
		if((cause = readEEPROM_I2C(I2C_SETTING_EEPROM + sizeof(size), buffer, size))) return ErrorCatalog::Code::kSETTINGS_READ;
	}
	return ErrorCatalog::Code::kOK;
}

// Загружает версии 139–152 из EEPROM или буфера файла при from_RAM.
// Принимает длину буфера и версию; возвращает длину блока или ошибку.
int32_t HeatPump::load_legacy_settings(uint8_t *buffer, uint16_t capacity, uint8_t from_RAM, uint8_t version)
{
	if(version >= SETTINGS_VER_NEW) return load_tagged_settings(buffer, capacity, from_RAM, true);

    ClimateContextWrite contextWrite; // Загрузка меняет источники и требует нового цикла.
	uint16_t size, cause = 0;
	// Файл может заменить маску отладки при применении настроек.
	const bool trace = DBG_ON(DBG_CFG);
	const auto status = read_settings_block(buffer, capacity, from_RAM, false, size, cause);
	if(status != ErrorCatalog::Code::kOK) {
		if(trace) journal.jprintf_time("CFG: блок настроек отклонён (%d), причина %u\n", (int)status, (unsigned)cause);
		return load_fail(status, from_RAM, cause);
	}
	size -= sizeof(uint16_t);
	const uint8_t *buffer_max = buffer + size;
#ifdef LOAD_VERIFICATION
	const uint16_t crc = calc_crc16(buffer, size);
	const uint16_t stored = rec_hdr_tag(buffer_max);
	if(crc != stored) {
		if(trace) journal.jprintf_time("CFG: CRC настроек рассчитана %04x, ожидалась %04x\n", (unsigned)crc, (unsigned)stored);
		return load_fail(ErrorCatalog::Code::kSETTINGS_DATA, from_RAM, static_cast<uint16_t>(SettingsDataCause::Crc));
	}
#endif
	if(!settings_legacy_valid(buffer, buffer_max, SAVE_TYPE_LIMIT, SAVE_TYPE_sIP)) {
		if(trace) journal.jprintf_time("CFG: неверная структура старого блока настроек\n");
		return load_fail(ErrorCatalog::Code::kSETTINGS_DATA, from_RAM, static_cast<uint16_t>(SettingsDataCause::Structure));
	}
	// Первые четыре записи — опции, дата, сеть, уведомления. Пятая — ПЧ.
	const uint8_t *driveRecord = buffer;
	uint16_t driveLength = 0;
	for(uint8_t i = 0; i < 4; ++i) settings_legacy_record(driveRecord, buffer_max, driveLength);
	const uint8_t *driveData = settings_legacy_record(driveRecord, buffer_max, driveLength);
	const uint16_t driveSize = fcSettingsSize(driveData, driveLength, configuredFcSettings);
	if(driveLength && !driveSize) {
		journal.jprintf_time("CFG: неподтверждённая модель ПЧ, запись %u байт\n", (unsigned)driveLength);
		return load_fail(ErrorCatalog::Code::kSETTINGS_DATA, from_RAM, static_cast<uint16_t>(SettingsDataCause::Drive));
	}
#ifdef EEV_DEF
	const type_settingsEEV *currentEEV = (const type_settingsEEV*)dEEV.get_save_addr();
	if(!eev_bounds_scan(buffer, buffer_max, true, SAVE_TYPE_dEEV, 33, 46, currentEEV->minSteps, currentEEV->maxSteps, EEV_CLOSE_STEP)) {
		if(trace) journal.jprintf_time("CFG: неверные настройки ЭРВ\n");
		return load_fail(ErrorCatalog::Code::kCONFIG, from_RAM);
	}
#endif
	const uint8_t *p = buffer;
    uint16_t optionLength = 0;
    const uint8_t *optionData = settings_legacy_record(p, buffer_max, optionLength);
    if(optionData) load_legacy_record(NTAG_Option, &Option, sizeof(Option), optionData, optionLength, version);
	else {
		Option.flags &= ~HEATING_ENABLED;
		Option.flags2 &= ~(HEATING_NONE | HEATING_PAUSE);
	}
	struct { uint16_t tag; void *dst; uint16_t size; } records[] = {
		{NTAG_DateTime, &DateTime, sizeof(DateTime)}, {NTAG_Network, &Network, sizeof(Network)},
		{NTAG_Message, message.get_save_addr(), message.get_save_size()}
	};
	for(const auto &record : records) {
		uint16_t len;
		const uint8_t *data = settings_legacy_record(p, buffer_max, len);
		if(data) load_legacy_record(record.tag, record.dst, record.size, data, len, version);
	}
	if(DateTime.timeZone < TIME_ZONE_MIN || DateTime.timeZone > TIME_ZONE_MAX) DateTime.timeZone = 0;
	p = driveRecord;
	if(driveSize) load_legacy_drive(dFC.get_save_addr(), dFC.get_save_size(), driveData, driveSize);

	int16_t type = SAVE_TYPE_LIMIT;
	while(p < buffer_max) {
		uint16_t len;
		const uint8_t *data = settings_legacy_next(p, buffer_max, len, type, SAVE_TYPE_LIMIT);
		if(!data || type == SAVE_TYPE_END) break;
		const uint8_t n = len ? data[0] : 0;
		if(type == SAVE_TYPE_sTemp) {
			if(n < TNUMBER) { load_legacy_record(NTAG_sTemp, sTemp[n].get_save_addr(), sTemp[n].get_save_size(), data, len, version); sTemp[n].after_load(); }
		} else if(type == SAVE_TYPE_sADC) {
			if(n < ANUMBER) { load_legacy_record(NTAG_sADC, sADC[n].get_save_addr(), sADC[n].get_save_size(), data, len, version); sADC[n].after_load(); }
		} else if(type == SAVE_TYPE_sInput) {
			if(n < INUMBER) copy_min(sInput[n].get_save_addr(), data, len, sInput[n].get_save_size());
		} else if(type == SAVE_TYPE_sFrequency) {
			if(n < FNUMBER) load_legacy_record(NTAG_sFrequency, sFrequency[n].get_save_addr(), sFrequency[n].get_save_size(), data, len, version);
#ifdef SENSOR_IP
		} else if(type == SAVE_TYPE_sIP) {
			if(n < IPNUMBER) { load_legacy_record(NTAG_sIP, sIP[n].get_save_addr(), sIP[n].get_save_size(), data, len, version); sIP[n].after_load(); }
#endif
#ifdef EEV_DEF
		} else if(type == SAVE_TYPE_dEEV) {
			load_legacy_record(NTAG_dEEV, dEEV.get_save_addr(), dEEV.get_save_size(), data, len, version); dEEV.after_load();
#endif
#ifdef USE_ELECTROMETER_SDM
		} else if(type == SAVE_TYPE_dSDM) {
			copy_min(dSDM.get_save_addr(), data, len, dSDM.get_save_size());
#endif
		} else if(type == SAVE_TYPE_clMQTT) {
			load_legacy_record(NTAG_clMQTT, clMQTT.get_save_addr(), clMQTT.get_save_size(), data, len, version);
		}
	}
#ifdef SENSOR_IP
	updateLinkIP();
#endif
#ifndef FC_VACON
	dFC.after_load();                                // maxFreqGen: в старых настройках его нет
#endif
	for(uint8_t i = 0; i < FNUMBER; i++) sFrequency[i].after_load();
	dbg_after_load();
	if(trace) journal.jprintf_time("CFG: настройки из %s, версия %d, %d байт, CRC16=%04x\n",
	                              from_RAM ? "файла" : "EEPROM", (int)Option.ver, size + 4,
	                              (unsigned)rec_hdr_tag(buffer + size));
	return size + 2 * sizeof(uint16_t);
}

// Каркас с тегами используется с версии 150, компактная раскладка — с 153.
static_assert(VER_SAVE >= SETTINGS_VER_NEW, "версия записи ниже порога формата с тегами");

// Восстанавливает из настроек маску отладки и нормализует сетевой RTR.
// Аргументов нет; при старой сигнатуре используются значения отладки по умолчанию.
void HeatPump::dbg_after_load()
{
	uint32_t m;
	Dbg_Unpack(Option.dbg, Option.dbg2, &m);
	Network.rtr = Rtr_Eff(Network.rtr);            // старый файл: на месте rtr лежали байты выравнивания (нули) - по умолчанию
	dbgFlags = m;
}

// Переносит рабочую маску отладки в сохраняемые поля опций.
// Аргументов и возвращаемого значения нет.
void HeatPump::dbg_before_save()
{
	uint16_t dbg, dbg2;
	Dbg_Pack(dbgFlags, &dbg, &dbg2);
	Option.dbg = dbg;
	Option.dbg2 = dbg2;
}

// Записывает профили, расписание и настройки, при saveCounters также моточасы.
// Возвращает длину блока настроек либо отрицательный код, включая занятость.
int32_t HeatPump::save_all(bool saveCounters)
{
	// Профили, расписание и настройки пишутся по частям. Общий замок
	// защищает их от пересечения с другими операциями и экспортом.
	SettingsLock lock(saving);
	if(!lock) {
		if(DBG_ON(DBG_CFG)) journal.jprintf_time("CFG: сохранение отложено, запись уже идёт\n");
		return ErrorNumber(ErrorCatalog::Code::kI2C_BUSY);
	}
	return save_all_locked(saveCounters);
}

// Сохраняет три секции при уже взятом замке, по запросу также моточасы.
// Возвращает длину блока или ошибку первой неудачной операции.
int32_t HeatPump::save_all_locked(bool saveCounters)
{
	const uint8_t sourceVersion = Option.ver;
	Prof.cache_store(Prof.get_idProfile());        // текущий профиль - в кеш, оттуда пишется область
	uint16_t crc = 0;
	int32_t ret = Prof.save_region();
	if(ret >= 0) {
		ret = Schdlr.save_locked();
		if(ret == OK) {
			ret = save_settings(crc);                     // настройки последними
			if(ret < 0) {
				const char *detail = ret == ErrorNumber(ErrorCatalog::Code::kSETTINGS_DATA) ? "Проверка записи настроек не прошла" :
				                     ret == ErrorNumber(ErrorCatalog::Code::kSETTINGS_READ) ? "Контрольное чтение настроек не удалось" : nullptr;
				set_Warning(ErrorCatalog::Code::kSETTINGS_WRITE, "settings", -ret, detail);
				ret = ErrorNumber(ErrorCatalog::Code::kSETTINGS_WRITE);
			}
		}
	}
	if(ret >= 0 && sourceVersion < VER_SAVE) {
		journal.event(Journal::Stamp::Time, "CFG", "SAVE",
		              "Storage format upgraded from %u to %u.", unsigned(sourceVersion), unsigned(VER_SAVE));
	}
	if(ret >= 0 && saveCounters) {
		const int8_t counters = save_motoHour();
		if(counters != OK) return counters;
	}
	// CRC относится к основному блоку. Профили, расписание и моточасы записаны отдельными операциями.
	if(ret >= 0) journal.event(Journal::Stamp::Time, "CFG", "SAVE",
	                           "Настройки, профили и расписание сохранены в EEPROM, CRC16=%04X", (unsigned)crc);
	return ret;
}

// Записывает основной блок 153, включая пролог и записи рабочих структур.
// Заполняет crc рассчитанной контрольной суммой и возвращает результат записи.
int32_t HeatPump::save_settings(uint16_t &crc)
{
	crc = 0xFFFF;
	uint32_t addr = I2C_SETTING_EEPROM + 2;     // впереди общая длина
	Option.numProf = Prof.get_idProfile();      // нужно для восстановления настроек
	// Планировщик НЕ останавливается: он замораживал держателей замка I2C посреди транзакции (замок при остановке
	// фиктивный), а нужен был для согласованности CRC с записанными байтами - её теперь даёт save_rec (Record_WriteStable).
	DateTime.saveTime = rtcSAM3X8.unixtime();

	uint8_t hdr[] = {NEW_SAVE_MARKER, VER_SAVE};
	if(writeEEPROM_I2C(addr, hdr, sizeof(hdr))) return ErrorNumber(ErrorCatalog::Code::kSETTINGS_WRITE);
	crc = calc_crc16(hdr, sizeof(hdr), crc);
	addr += sizeof(hdr);
	type_optionHP savedOption = Option;
	savedOption.ver = VER_SAVE;
	dbg_before_save();
	savedOption.dbg = Option.dbg;
	savedOption.dbg2 = Option.dbg2;
	int8_t result;
	if((result = save_rec(addr, settings_tag(NTAG_Option),   (uint8_t *)&savedOption, sizeof(savedOption),   crc)) != OK) return result;
	if((result = save_rec(addr, settings_tag(NTAG_DateTime), (uint8_t *)&DateTime, sizeof(DateTime), crc)) != OK) return result;
	if((result = save_rec(addr, settings_tag(NTAG_Network),  (uint8_t *)&Network,  sizeof(Network),  crc)) != OK) return result;
	if((result = save_rec(addr, settings_tag(NTAG_Message),  message.get_save_addr(), message.get_save_size(), crc)) != OK) return result;
	// Общий замок настроек защищает рабочую копию записи ПЧ с маркером модели.
	static uint8_t driveSettings[51];
	const uint16_t driveSize = dFC.get_save_size();
	memcpy(driveSettings, dFC.get_save_addr(), driveSize);
	driveSettings[driveSize] = static_cast<uint8_t>(configuredFcSettings);
	if((result = save_rec(addr, settings_tag(NTAG_FC), driveSettings, driveSize + 1, crc)) != OK) return result;

	for(uint8_t i = 0; i < TNUMBER; i++)
		if((result = save_rec(addr, settings_tag(NTAG_sTemp), sTemp[i].get_save_addr(), sTemp[i].get_save_size(), crc)) != OK) return result;
	for(uint8_t i = 0; i < ANUMBER; i++)
		if((result = save_rec(addr, settings_tag(NTAG_sADC), sADC[i].get_save_addr(), sADC[i].get_save_size(), crc)) != OK) return result;
	for(uint8_t i = 0; i < INUMBER; i++)
		if((result = save_rec(addr, settings_tag(NTAG_sInput), sInput[i].get_save_addr(), sInput[i].get_save_size(), crc)) != OK) return result;
	for(uint8_t i = 0; i < FNUMBER; i++)
		if((result = save_rec(addr, settings_tag(NTAG_sFrequency), sFrequency[i].get_save_addr(), sFrequency[i].get_save_size(), crc)) != OK) return result;
#ifdef SENSOR_IP
	for(uint8_t i = 0; i < IPNUMBER; i++)
		if((result = save_rec(addr, settings_tag(NTAG_sIP), sIP[i].get_save_addr(), sIP[i].get_save_size(), crc)) != OK) return result;
#endif
#ifdef EEV_DEF
	if((result = save_rec(addr, settings_tag(NTAG_dEEV), dEEV.get_save_addr(), dEEV.get_save_size(), crc)) != OK) return result;
#endif
#ifdef USE_ELECTROMETER_SDM
	if((result = save_rec(addr, settings_tag(NTAG_dSDM), dSDM.get_save_addr(), dSDM.get_save_size(), crc)) != OK) return result;
#endif
	if((result = save_rec(addr, settings_tag(NTAG_clMQTT), clMQTT.get_save_addr(), clMQTT.get_save_size(), crc)) != OK) return result;
	if((result = save_rec(addr, settings_tag(NTAG_END), NULL, 0, crc)) != OK) return result;

	if(writeEEPROM_I2C(addr, (uint8_t *)&crc, sizeof(crc))) return ErrorNumber(ErrorCatalog::Code::kSETTINGS_WRITE);
	addr = addr + sizeof(crc) - (I2C_SETTING_EEPROM + 2);          // превратить в длину
	if(writeEEPROM_I2C(I2C_SETTING_EEPROM, (uint8_t *)&addr, 2)) return ErrorNumber(ErrorCatalog::Code::kSETTINGS_WRITE);
	result = check_crc16_eeprom(I2C_SETTING_EEPROM + 2, addr - 2);
	if(result != OK) return result;
	addr += 2;
	Option.ver = VER_SAVE;
	if(DBG_ON(DBG_CFG)) journal.jprintf_time("CFG: настройки EEPROM записаны, версия %d, %d байт, CRC16=%04x\n",
	                                       VER_SAVE, (int)addr, (unsigned)crc);
	return addr;
}

// Возвращает числовой код code и при загрузке из EEPROM регистрирует аварию с причиной cause.
// При импорте из файла (from_RAM != 0) состояние действующей автоматики сохраняется.
int32_t HeatPump::load_fail(ErrorCatalog::Code code, uint8_t from_RAM, uint16_t cause)
{
	if(!from_RAM) {
		if(i2cBootLog) {
			const char *reason = cause == static_cast<uint16_t>(SettingsDataCause::Crc)
				? "CRC16 mismatch" : code == ErrorCatalog::Code::kSETTINGS_READ
				? "I2C read failed" : "invalid settings data";
			journal.jprintf("   Settings          ERROR, %s, code %d\n", reason, int(ErrorNumber(code)));
		}
		raise_Error(code, nameHeatPump, {ErrorDetailKind::Local, cause, 0});
	} else {
		const char *description = cause == static_cast<uint16_t>(SettingsDataCause::Crc)
			? "не совпадает CRC блока настроек" : ErrorCatalog::DescriptionOr(code, "неверный блок настроек");
		journal.event(Journal::Stamp::Time, "CFG", "RESTORE", "Файл отклонён: %s, CRC16=н/д", description);
	}
	return ErrorNumber(code);
}

// Регистрирует причину cause для частичной загрузки из EEPROM (from_RAM == 0).
void HeatPump::load_warn(SettingsDataCause cause, uint8_t from_RAM)
{
	if(!from_RAM && i2cBootLog) bootSettingsPartial = true;
	if(!from_RAM) raise_Error(ErrorCatalog::Code::kSETTINGS_DATA, nameHeatPump,
	                         {ErrorDetailKind::Local, static_cast<uint16_t>(cause), 0});
}

// Загружает расписание и кеш профилей, активирует выбранный профиль.
// Возвращает OK либо SETTINGS_PARTS; код отказавшей части сохраняет в деталях аварии.
int8_t HeatPump::load_parts(void)
{
	const int16_t schedule = Schdlr.load();
	int32_t profile = Prof.cache_load_all(DBG_ON(DBG_CFG));
	if(profile == OK) {
		profile = Prof.load(Option.numProf);
		if(profile < 0 && i2cBootLog) journal.jprintf("   Profiles          ERROR, selected profile unavailable, code %d\n", int(profile));
	}
	if(schedule >= 0 && profile >= 0) return OK;

	if(!i2cBootLog) journal.jprintf(" Settings: schedule=%d, profiles=%d\n", int(schedule), int(profile));
	// Сохраняем исходную причину в статусе операции и в деталях общей аварии загрузки.
	const int8_t result = schedule < 0 ? schedule : profile;
	raise_Error(ErrorCatalog::Code::kSETTINGS_PARTS, schedule < 0 ? "Scheduler" : "Profile",
	            {ErrorDetailKind::Local, static_cast<uint16_t>(-result), 0});
	return ErrorNumber(ErrorCatalog::Code::kSETTINGS_PARTS);
}

// Загружает новый формат из buffer/capacity (EEPROM или файл при from_RAM).
// Возвращает длину компактного блока 153 либо код ошибки.
int32_t HeatPump::load_settings(uint8_t *buffer, uint16_t capacity, uint8_t from_RAM)
{
	return load_tagged_settings(buffer, capacity, from_RAM, false);
}

// Проверяет каркас и читает записи с тегами из EEPROM или файла.
// При legacy применяет преобразование 150–152; возвращает размер блока или ошибку.
int32_t HeatPump::load_tagged_settings(uint8_t *buffer, uint16_t capacity, uint8_t from_RAM, bool legacy)
{
    ClimateContextWrite contextWrite; // Версия/опции и источники применяются как одна запись.
	uint16_t size, cause = 0;
	// Файл может заменить маску отладки при применении настроек.
	const bool trace = DBG_ON(DBG_CFG);
	const auto status = read_settings_block(buffer, capacity, from_RAM, true, size, cause);
	if(status != ErrorCatalog::Code::kOK) {
		if(trace) journal.jprintf_time("CFG: блок настроек отклонён (%d), причина %u\n", (int)status, (unsigned)cause);
		return load_fail(status, from_RAM, cause);
	}
	size -= sizeof(uint16_t);
	// Импорт формата 150+ проверяет CRC даже в сборке с отключённой
	// проверкой при загрузке настроек из EEPROM.
#ifndef LOAD_VERIFICATION
	if(from_RAM || !legacy)
#endif
	{
		const uint16_t crc = calc_crc16(buffer, size, 0xFFFF);
		const uint16_t stored = rec_hdr_tag(buffer + size);
		if(crc != stored) {
			if(trace) journal.jprintf_time("CFG: CRC настроек рассчитана %04x, ожидалась %04x\n", (unsigned)crc, (unsigned)stored);
			return load_fail(ErrorCatalog::Code::kSETTINGS_DATA, from_RAM, static_cast<uint16_t>(SettingsDataCause::Crc));
		}
	}
	uint8_t ver = buffer[NEW_OFS_VER - 2];
	const uint8_t headerSize = legacy ? LEGACY_HDR_SIZE : NEW_HDR_SIZE;
	SettingsHead head = settings_head_check(size + 2, ver, VER_SAVE, headerSize);
	if(head == SETHEAD_EMPTY || (legacy ? (ver < SETTINGS_VER_NEW || ver >= VER_SAVE || buffer[0] != 0) :
	   (ver != VER_SAVE || buffer[0] != NEW_SAVE_MARKER))) {                  // версия 0 или 0xFF - блок не наш
		if(trace) journal.jprintf_time("CFG: неизвестная версия блока %d\n", (int)ver);
		return load_fail(ErrorCatalog::Code::kSETTINGS_DATA, from_RAM, static_cast<uint16_t>(SettingsDataCause::Header));
	}

	uint8_t *p = buffer + (headerSize - 2);    // пролог уже разобран
	uint8_t *p_max = buffer + size;
	// Проверка закончена, дальше только копирование в живые структуры. Оно идёт одним блоком при остановленных
	// задачах (ReadSensor, ServiceHP и веб читают те же поля), без журнала, замков и обращений к железу.
	// Обработчики after_load (шаговик, шина 1-Wire) запоминаются и вызываются уже после блока.
	// static_assert ниже: маски по одному биту на датчик.
	static_assert(TNUMBER <= 32 && ANUMBER <= 32 && IPNUMBER <= 32, "маски after_load рассчитаны на 32 датчика");
	uint32_t afterT = 0, afterA = 0;
#ifdef SENSOR_IP
	uint32_t afterIP = 0;
#endif
#ifdef EEV_DEF
	bool afterEEV = false;
#endif
	// Контрольная сумма сошлась, но каркас записей может быть нарушен (обрубленная
	// запись, нет END, лишний тег). Из файла такой блок не принимаем, из I2C
	// читаем что получится: ТН должен стартовать.
	SettingsScan sc;
	settings_scan(p, p_max, NTAG_END, legacy ? NTAG_clMQTT : settings_tag(NTAG_clMQTT), &sc);
	bool bad_struct = sc.truncated || !sc.end_seen || (sc.unknown && head == SETHEAD_OK);
	if(bad_struct) {
		if(trace) journal.jprintf_time("CFG: структура блока: записей %d, обрезано %d, неизвестных %d, конец %d\n",
		                            sc.records, sc.truncated, sc.unknown, sc.end_seen);
		if(from_RAM) return load_fail(ErrorCatalog::Code::kSETTINGS_DATA, from_RAM, static_cast<uint16_t>(SettingsDataCause::Structure));
	}
	// Проверяем теги, размеры и индексы до изменения рабочих структур.
	const uint16_t lengths[] = {
		0, sizeof(Option), sizeof(DateTime), sizeof(Network), message.get_save_size(),
		uint16_t(dFC.get_save_size() + 1), 14, 11, 3, 9, 3, 64, 6, clMQTT.get_save_size()
	};
	const uint8_t counts[] = {0, 0, 0, 0, 0, 0, TNUMBER, ANUMBER, INUMBER, FNUMBER, IPNUMBER};
	uint32_t seen[NTAG_clMQTT + 1]{};
	bool complete = false;
	for(const uint8_t *record = p; p_max - record >= REC_HDR_SIZE;) {
		const uint16_t tag = rec_hdr_tag(record), len = rec_hdr_len(record);
		const uint8_t *data = record + REC_HDR_SIZE;
		if(tag == NTAG_END) {
			complete = len == 0 && data == p_max;
			break;
		}
		const bool truncated = len > p_max - data;
		if(tag == (legacy ? NTAG_FC : settings_tag(NTAG_FC)) &&
		   (truncated || (legacy ? !fcSettingsSize(data, len, configuredFcSettings) :
		   len != lengths[NTAG_FC] || data[len - 1] != static_cast<uint8_t>(configuredFcSettings)))) {
			journal.jprintf_time("CFG: неподтверждённая модель ПЧ, запись %u байт\n", (unsigned)len);
			return load_fail(ErrorCatalog::Code::kSETTINGS_DATA, from_RAM, static_cast<uint16_t>(SettingsDataCause::Drive));
		}
		if(truncated) break;
		if(!legacy) {
			const uint16_t kind = tag > NEW_TAG_OFFSET ? tag - NEW_TAG_OFFSET : tag;
			if(kind > NTAG_clMQTT || tag != settings_tag(kind) || len != lengths[kind]) break;
			const bool indexed = kind >= NTAG_sTemp && kind <= NTAG_sIP;
			const uint8_t index = indexed ? data[0] : 0;
			if(index >= 32 || (indexed && index >= counts[kind]) || (seen[kind] & (1UL << index))) break;
			seen[kind] |= 1UL << index;
		}
		record = data + len;
	}
	if(!legacy && (!complete || !seen[NTAG_Option] || !seen[NTAG_DateTime] ||
	               !seen[NTAG_Network] || !seen[NTAG_Message] || !seen[NTAG_FC] || !seen[NTAG_clMQTT]))
		return load_fail(ErrorCatalog::Code::kSETTINGS_DATA, from_RAM, static_cast<uint16_t>(SettingsDataCause::Structure));
#ifdef EEV_DEF
	const type_settingsEEV *currentEEV = (const type_settingsEEV*)dEEV.get_save_addr();
	if(!eev_bounds_scan(p, p_max, false, legacy ? NTAG_dEEV : settings_tag(NTAG_dEEV),
	                    legacy ? 33 : offsetof(type_settingsEEV, minSteps),
	                    legacy ? 46 : offsetof(type_settingsEEV, maxSteps), currentEEV->minSteps, currentEEV->maxSteps, EEV_CLOSE_STEP)) {
		if(trace) journal.jprintf_time("CFG: неверные настройки ЭРВ\n");
		return load_fail(ErrorCatalog::Code::kCONFIG, from_RAM);
	}
#endif
	uint16_t optionLength = 0; // Ноль также означает отсутствие записи опций.
	uint8_t suspended = TaskSuspendAll();         // 1, только если планировщик работает (при старте задач ещё нет)
	while(p_max - p >= REC_HDR_SIZE) {
		uint16_t tag = rec_hdr_tag(p);
		uint16_t len = rec_hdr_len(p);
		uint8_t *data = p + REC_HDR_SIZE;
		if(len > p_max - data) break;            // обрубленная запись - дальше читать нечего
		p = data + len;
		uint8_t n = len ? data[0] : 0;           // номер элемента массива лежит первым байтом
		if(!legacy && tag > NEW_TAG_OFFSET) tag -= NEW_TAG_OFFSET;
		const auto read = [&](void *dst, uint16_t size) {
			if(legacy) load_legacy_record(tag, dst, size, data, len, ver);
			else if(len == size) {
				memcpy(dst, data, size);
				clear_reserved_settings_flags(tag, dst);
			}
		};
		switch(tag) {
		case NTAG_END:      p = p_max; break;
		case NTAG_Option:   read(&Option, sizeof(Option)); optionLength = len; break;
		case NTAG_DateTime:
			read(&DateTime, sizeof(DateTime));
			if(DateTime.timeZone < TIME_ZONE_MIN || DateTime.timeZone > TIME_ZONE_MAX) DateTime.timeZone = 0;
			break;
		case NTAG_Network:  read(&Network, sizeof(Network));  break;
		case NTAG_Message:  read(message.get_save_addr(), message.get_save_size()); break;
		case NTAG_FC:
			if(legacy) load_legacy_drive(dFC.get_save_addr(), dFC.get_save_size(), data, len & ~1U);
			else {
				memcpy(dFC.get_save_addr(), data, len - 1);
#ifdef FC_VACON
				dFC.get_save_addr()[36] &= 3;
#endif
			}
			break;
		case NTAG_sTemp:
			if(len && n < TNUMBER) { read(sTemp[n].get_save_addr(), sTemp[n].get_save_size()); afterT |= 1UL << n; }
			break;
		case NTAG_sADC:
			if(len && n < ANUMBER) { read(sADC[n].get_save_addr(), sADC[n].get_save_size()); afterA |= 1UL << n; }
			break;
		case NTAG_sInput:
			if(len && n < INUMBER) read(sInput[n].get_save_addr(), sInput[n].get_save_size());
			break;
		case NTAG_sFrequency:
			if(len && n < FNUMBER) read(sFrequency[n].get_save_addr(), sFrequency[n].get_save_size());
			break;
#ifdef SENSOR_IP
		case NTAG_sIP:
			if(len && n < IPNUMBER) { read(sIP[n].get_save_addr(), sIP[n].get_save_size()); afterIP |= 1UL << n; }
			break;
#endif
#ifdef EEV_DEF
		case NTAG_dEEV:     read(dEEV.get_save_addr(), dEEV.get_save_size()); afterEEV = true; break;
#endif
#ifdef USE_ELECTROMETER_SDM
		case NTAG_dSDM:     read(dSDM.get_save_addr(), dSDM.get_save_size()); break;
#endif
		case NTAG_clMQTT:   read(clMQTT.get_save_addr(), clMQTT.get_save_size()); break;
		default: break;                          // незнакомый тег пропускается, сдвиг уже сделан
		}
	}
    if(legacy && !optionLength) {
        Option.flags &= ~HEATING_ENABLED;
        Option.flags2 &= ~(HEATING_NONE | HEATING_PAUSE);
    }
    Option.ver = ver; // Версия проверенного блока имеет приоритет над полем/остатком ОЗУ.
	if(suspended) xTaskResumeAll();
    if(trace) journal.jprintf("CFG RHEAT load ver=%u len=%u flags=%u flags2=%u\n", unsigned(Option.ver), unsigned(optionLength), unsigned(Option.flags), unsigned(Option.flags2));
	// после блока: обработчики, которым нужно железо или журнал
	for(uint8_t i = 0; i < TNUMBER; i++) if(afterT & (1UL << i)) sTemp[i].after_load();
	for(uint8_t i = 0; i < ANUMBER; i++) if(afterA & (1UL << i)) sADC[i].after_load();
#ifdef SENSOR_IP
	for(uint8_t i = 0; i < IPNUMBER; i++) if(afterIP & (1UL << i)) sIP[i].after_load();
#endif
#ifdef EEV_DEF
	if(afterEEV) dEEV.after_load();
#endif
#ifdef SENSOR_IP
	updateLinkIP();
#endif
#ifndef FC_VACON
	dFC.after_load();                                // maxFreqGen: в старых настройках его нет
#endif
	for(uint8_t i = 0; i < FNUMBER; i++) sFrequency[i].after_load();
	dbg_after_load();
	if(trace) journal.jprintf_time("CFG: настройки из %s, версия %d, %d байт, CRC16=%04x\n",
	                              from_RAM ? "файла" : "EEPROM", (int)Option.ver, size + 4,
	                              (unsigned)rec_hdr_tag(buffer + size));
	if(bad_struct) load_warn(SettingsDataCause::Structure, from_RAM);
	return size + 4;                             // длина всего блока: size без CRC, плюс CRC и поле длины. По ней веб ищет профили в файле
}

// Читает size байт с адреса addr и сверяет CRC16 со следующим словом EEPROM.
// Возвращает OK или код ошибки чтения либо контрольной суммы.
// Вызывается под замком настроек или при однопоточном чтении на старте.
int8_t check_crc16_eeprom(uint32_t addr, uint16_t size)
{
	// Пакетное чтение ограничивает число транзакций I2C. Статический буфер
	// экономит 64 байта стека веб-задачи.
	static uint8_t block[64];
	uint16_t crc = 0xFFFF;
	while(size) {
		const uint16_t count = size > sizeof(block) ? sizeof(block) : size;
		if(readEEPROM_I2C(addr, block, count)) return ErrorNumber(ErrorCatalog::Code::kSETTINGS_READ);
		crc = calc_crc16(block, count, crc);
		addr += count;
		size -= count;
	}
	uint16_t stored;
	if(readEEPROM_I2C(addr, (uint8_t *)&stored, sizeof(stored))) return ErrorNumber(ErrorCatalog::Code::kSETTINGS_READ);
	return crc == stored ? OK : ErrorNumber(ErrorCatalog::Code::kSETTINGS_DATA);
}

// ---- СЧЕТЧИКИ ----
// Сохраняет текущие моточасы в I2C и обновляет снимок при успехе.
// Без считанного снимка записывает всё тело перед заголовком; возвращает OK или код ошибки.
int8_t HeatPump::save_motoHour()
{
	motoHour.Header = I2C_COUNT_EEPROM_HEADER;
	if(motoHour_saved.Header != I2C_COUNT_EEPROM_HEADER) {
		type_motoHour snapshot = motoHour;
		const unsigned header = sizeof(snapshot.Header);
		uint8_t errcode = writeEEPROM_I2C(I2C_COUNT_EEPROM + header, (byte*)&snapshot + header, sizeof(snapshot) - header);
		if(!errcode) errcode = writeEEPROM_I2C(I2C_COUNT_EEPROM, &snapshot.Header, header);
		if(errcode) {
			set_Warning(ErrorCatalog::Code::kMOTO_HOUR, "counters", errcode, "Не удалось записать моточасы");
			return ErrorNumber(ErrorCatalog::Code::kMOTO_HOUR);
		}
		memcpy(&motoHour_saved, &snapshot, sizeof(snapshot));
		return OK;
	}
	uint32_t ptr = 0;
	do {
		while(ptr < sizeof(motoHour)) if(((uint8_t*)&motoHour)[ptr] == ((uint8_t*)&motoHour_saved)[ptr]) ptr++; else break;
		if(ptr == sizeof(motoHour)) break;
		uint32_t ptre = ptr + 1;
xNotEqual:
		while(ptre < sizeof(motoHour)) if(((uint8_t*)&motoHour)[ptre] != ((uint8_t*)&motoHour_saved)[ptre]) ptre++; else break;
		if(ptre < sizeof(motoHour)) {
			uint32_t ptrz = ptre + 1;
			while(ptrz < sizeof(motoHour)) if(((uint8_t*)&motoHour)[ptrz] == ((uint8_t*)&motoHour_saved)[ptrz]) ptrz++; else break;
			if(ptrz < sizeof(motoHour)) {
				if(ptrz - ptre <= 4) {
					ptre = ptrz + 1;
					goto xNotEqual;
				}
			}
		}
		uint8_t errcode;
		if((errcode = writeEEPROM_I2C(I2C_COUNT_EEPROM + ptr, (byte*)&motoHour + ptr, ptre - ptr))) {
			set_Warning(ErrorCatalog::Code::kMOTO_HOUR, "counters", errcode, "Не удалось записать моточасы");
			return ErrorNumber(ErrorCatalog::Code::kMOTO_HOUR);
		}
		ptr = ptre;
	} while(ptr < sizeof(motoHour));
	memcpy(&motoHour_saved, &motoHour, sizeof(motoHour_saved));
	return OK;
}

// Читает моточасы из EEPROM и обновляет оба снимка после полного чтения.
// Возвращает результат чтения, включая признак пустой области.
MotoHourLoad HeatPump::load_motoHour()
{
	type_motoHour loaded{};
	if(const auto raw = readEEPROM_I2C(I2C_COUNT_EEPROM, &loaded.Header, sizeof(loaded.Header))) {
		set_Warning(ErrorCatalog::Code::kMOTO_HOUR, "counter header", raw, "Не удалось прочитать заголовок моточасов");
		return MotoHourLoad::ReadFailed;
	}
	if(loaded.Header != I2C_COUNT_EEPROM_HEADER) { // заголовок плохой
		if(!i2cBootLog) journal.jprintf("Bad header counters, skip load\n");
		return MotoHourLoad::Empty;
	}
	if(const auto raw = readEEPROM_I2C(I2C_COUNT_EEPROM + sizeof(loaded.Header), (byte*)&loaded + sizeof(loaded.Header), sizeof(loaded) - sizeof(loaded.Header))) { // прочитать счетчики
		set_Warning(ErrorCatalog::Code::kMOTO_HOUR, "counters", raw, "Не удалось прочитать моточасы");
		return MotoHourLoad::ReadFailed;
	}
	memcpy(&motoHour, &loaded, sizeof(loaded));
	memcpy(&motoHour_saved, &loaded, sizeof(loaded));
	if(i2cBootLog) journal.jprintf("   Runtime counters  OK, %u bytes, marker 0x%02X\n",
	                               unsigned(sizeof(motoHour)), unsigned(loaded.Header));
	else journal.printf(" Load counters OK, read: %d bytes\n", sizeof(motoHour));
	return MotoHourLoad::Loaded;
}
// Сбрасывает сезонные счётчики, при full также общие. Возвращает статус записи моточасов.
int8_t HeatPump::resetCount(boolean full)
{
	motohour_reset(motoHour, full, rtcSAM3X8.unixtime(),
	               motohour_IN_work, motohour_OUT_work);
	return save_motoHour();
}

// Обновление счетчиков моточасов, вызывается раз в минуту
// Электрическая энергия не обновляется, Тепловая энергия обновляется
void HeatPump::updateCount()
{
	motohour_tick_minute(motoHour, is_compressor_on(), get_State() == pWORK_HP,
	                     motohour_IN_work, motohour_OUT_work);
}


// ---------------------------------------------------------------------------
// ---- НАСТРОЙКИ ТН ----
// ---------------------------------------------------------------------------
// Сброс настроек теплового насоса
// Без аргументов задаёт заводские опции, сохраняя прежнюю раскладку EEPROM.
// Котёл выключен, температурный режим резерв, независимые none и пауза очищены.
void HeatPump::resetSettingHP()
{
	Prof.initProfile();                           // Инициализировать профиль по умолчанию

	Status.modWork = pOFF;                          // Что сейчас делает ТН (7 стадий)
	Status.State = pOFF_HP;                         // Состояние ТН - выключен
	Status.ret = pNone;                             // точка выхода алгоритма
	motoHour.Header = I2C_COUNT_EEPROM_HEADER;
	motoHour.flags = 0;								// насос выключен
	motoHour.H1 = 0;                                // моточасы ТН ВСЕГО
	motoHour.H2 = 0;                                // моточасы ТН сбрасываемый счетчик (сезон)
	motoHour.C1 = 0;                                // моточасы компрессора ВСЕГО
	motoHour.C2 = 0;                                // моточасы компрессора сбрасываемый счетчик (сезон)
	motoHour.E1 = 0.0;                              // Значение потреленный энергии в момент пуска  актуально при использовании счетчика SDM120 (вычитаем текущее и получам итого)
	motoHour.E2 = 0.0;                              // Значение потреленный энергии в начале сезона актуально при использовании счетчика SDM120 (вычитаем текущее и получам итого)
	motoHour.D1 = motoHour.D2 = rtcSAM3X8.unixtime(); // Дата сброса счетчиков

	startPump = false;                              // Признак работы задачи насос
	flagRBOILER = false;                            // не идет нагрев бойлера
	heaterOnlyPrev = false;                         // режим «бойлер греет только ТЭН» не действовал
	HeatBoilerUrgently = 0;
	fSD = false;                                    // СД карта не работает
	fSPIFlash = false;                              // Признак наличия (физического) spi диска - диска нет по умолчанию

	startWait = false;                              // Начало работы с ожидания
	onBoiler = false;                               // Если true то идет нагрев бойлера
	if(onSalmonella)
		journal.event(Journal::Stamp::Time, "BOILER", "SALMONELLA", "Обеззараживание прервано сбросом настроек");
	onSalmonella = false;                           // Если true то идет Обеззараживание
	command = pEMPTY;                               // Команд на выполнение нет
	CommandQueue_Init(&cmdq);
	deferredStart.Cancel();                         // Сброс настроек отменяет отложенный пуск.
	Diag.startRAM = 0;                                   // Свободная память при старте FREE Rtos - пытаемся определить свободную память при работе
	lastEEV = -1;                                   // значение шагов ЭРВ перед выключением  -1 - первое включение
	num_repeat = 0;                                 // текущее число попыток 0 - т.е еще не было работы
	Diag.netChipResetCount = 0;                               // текущее число сбросов сетевого чипа
	Diag.num_resMutexSPI = 0;                            // текущее число сброса митекса SPI
	Diag.num_resMutexI2C = 0;                            // текущее число сброса митекса I2C
	Diag.num_semSuspended = 0;                           // попыток взять замок при остановленном планировщике
	Diag.num_resMQTT = 0;                                // число повторных инициализация MQTT клиента
	Diag.num_resPing = 0;                                // число не прошедших пингов
	Diag.num_dmaTimeout = 0;                             // чтений по DMA шины SPI с таймаутом
	Diag.num_dmaOverrun = 0;                             // переполнений приёмника SPI

	fullCOP = -1000;                                // Полный СОР  сотые -1000 признак невозможности расчета
	COP = -1000;                                    // Чистый COP сотые  -1000 признак невозможности расчета

	// Инициализация различных времен
	DateTime.saveTime = 0;                          // дата и время сохранения настроек в eeprom
	startCompressor = 0;                            // время пуска компрессора
	stopCompressor = 0;                             // время останова компрессора
	finishBoilerDischarge(BoilerDischargeResult::Interrupted, "сброс настроек");
	offBoiler = 0;                                  // время выключения нагрева ГВС ТН (необходимо для переключения на другие режимы на ходу)
	startDefrost = 0;                               // время срабатывания датчика разморозки
	timeNTP = 0;                                    // Время обновления по NTP в тиках (0-сразу обновляемся)
	startSalmonella = 0;                            // время начала обеззараживания
	doneSalmonella = 0;                             // прошлых циклов не было
	command_completed = 0;
	compressor_in_pause = false;

	safeNetwork = false;                            // режим safeNetwork
	forceMinWeb = false;                            // морда из кода принудительно

	// Установка сетевых параметров по умолчанию
	if(defaultDHCP) SETBIT1(Network.flags, fDHCP);
	else SETBIT0(Network.flags, fDHCP); // использование DHCP
	Network.ip = IPAddress(defaultIP);              // ip адрес
	Network.sdns = IPAddress(defaultSDNS);          // сервер dns
	Network.gateway = IPAddress(defaultGateway);    // шлюз
	Network.subnet = IPAddress(defaultSubnet);      // подсеть
	Network.port = defaultPort;                     // порт веб сервера по умолчанию
	memcpy(Network.mac, defaultMAC, 6);             // mac адрес
	Network.resSocket = 30;                         // Время очистки сокетов
	Network.netChipResetPeriod = 0;                           // Время сброса чипа
	Diag.countResSocket = 0;                             // Число сбросов сокетов
	SETBIT1(Network.flags, fNetChipSelfTest);           // Контроль связи с чипом раз 10 сек. (самотест регистров W5500)
	SETBIT0(Network.flags, fPass);                 // !save! Использование паролей
	strcpy(Network.passUser, "user");              // !save! Пароль пользователя
	strcpy(Network.passAdmin, "admin");            // !save! Пароль администратора
	strcpy(Network.pingAdr, PING_SERVER);         // !save! адрес для пинга
	Network.pingTime = 60 * 60;                       // !save! время пинга в секундах
	SETBIT0(Network.flags, fNoPing);               // !save! Запрет пинга контроллера
	SETBIT0(Network.flags, fSockFast);             // !save! раскладка сокетов: прежняя
	Network.rtr = RTR_DEF_MS;                      // !save! таймаут повтора пакета сетевого чипа, мс

	// Время
	DateTime.timeZone = 3;                          // Заводское смещение UTC+3.
	SETBIT1(DateTime.flags, fUpdateNTP);           // Обновление часов по NTP
	SETBIT1(DateTime.flags, fUpdateI2C);           // Обновление часов I2C

	strcpy(DateTime.serverNTP, (char*) NTP_SERVER);  // NTP сервер по умолчанию

	// Опции теплового насоса
	// Временные задержки
	Option.ver = VER_SAVE;
	Option.delayOnPump = DEF_DELAY_ON_PUMP;
	Option.delayOffPump = DEF_DELAY_OFF_PUMP;
	Option.delayStartRes = DEF_DELAY_START_RES;
	Option.delayRepeadStart = DEF_DELAY_REPEAD_START;
	Option.delayDefrostOn = DEF_DELAY_DEFROST_ON;
	Option.delayDefrostOff = DEF_DELAY_DEFROST_OFF;
	Option.delayBoilerSW = DEF_DELAY_BOILER_SW;
	Option.delayBoilerOff = DEF_DELAY_BOILER_OFF;
	Option.numProf = Prof.get_idProfile(); //  Профиль не загружен по дефолту 0 профиль
	dbgFlags = Dbg_Defaults();             //  Флаги отладки по умолчанию
	dbg_before_save();
	Option.nStart = 3;                   //  Число попыток пуска компрессора
	Option.tempRHEAT = 1000;             //  Значение температуры для управления RHEAT (по умолчанию режим резерв - 10 градусов в доме)
	Option.pausePump = 600;              //  Время паузы  насоса при выключенном компрессоре, сек
	Option.workPump = 15;                //  Время работы  насоса при выключенном компрессоре, сек
	Option.tChart = 10;                  //  период накопления статистики по умолчанию 60 секунд
	SETBIT0(Option.flags, fAddHeat);      //  Использование дополнительного тена при нагреве НЕ ИСПОЛЬЗОВАТЬ
	SETBIT0(Option.flags, fTypeRHEAT);    //  Использование дополнительного тена по умолчанию режим резерв
	SETBIT1(Option.flags, fBeep);         //  Звук
	SETBIT1(Option.flags, fNextion);      //  дисплей Nextion
	SETBIT0(Option.flags, fHistory);      //  Сброс статистика на карту
	Option.flags2 &= ~(HEATING_NONE | HEATING_PAUSE); // Новые ветви по умолчанию не включаются.
	SETBIT0(Option.flags2, f2HistoryDetail); //  Детализация истории ВКЛ/ВЫКЛ компрессора выключена
	SETBIT0(Option.flags, fSaveON);       //  флаг записи в EEPROM включения ТН
	Option.sleep = 5;                    //  Время засыпания минуты
	Option.dim = 80;                     //  Якрость %
	Option.pause = 5 * 60;               // Минимальное время простоя компрессора, секунды
    SETBIT0(Option.flags, fBackupPower); // Использование резервного питания от генератора (ограничение мощности)
	Option.maxBackupPower=3000;          // Максимальная мощность при питании от генератора (Вт)

}

// ---------------------------------------------------------------------------
// Реестр параметров веб-API: опции ТН (oHP). Ядро - net/ParamRegistry.cpp,
// протокол - tools/api/spec.md; правила таблицы - как у профиля (Profile.cpp).
//
// settings.txt и письмо читают опции через реестр (api_text_cat). Побочные эффекты записи сохранены: дисплей Nextion, очистка графиков
// при смене периода, яркость. Отличия от прежнего поведения (строгие 0/1,
// границы там, где их не было) - tools/api/spec.md, раздел 15.
// ---------------------------------------------------------------------------
// Идентификаторы побочных действий опций; значения прежних hook сохранены.
enum {
    O_TCHART = 2, // Период графиков.
    O_CWCO, // Графики при работающем компрессоре.
    O_NXT, // Включение дисплея.
    O_NXTW, // Работа дисплея вместе с ТН.
    O_NXTS, // Сон дисплея.
    O_NXTD, // Яркость дисплея.
    O_BP, // Генератор.
    O_HEATCFG, // Порог температурной помощи котла.
    O_HEATEN, // Общее разрешение котла.
    O_HEATMODE, // Независимый температурный режим.
    O_HEATPAUSE // Независимое разрешение пауз.
};

#define OO(f) offsetof(type_optionHP, f)
// Подписи индексов режима: none, резерв и бивалент, завершающий nullptr.
static const char *const apiLabAddHeat[] = { "none", "reserve", "bivalent", 0 };

// Параметры опций: типы, диапазоны, права и hook для адресных побочных действий.
static const ApiParam apiOhpTab[] = {
    { option_HEAT_ENABLED, 0, 0, 1, 0, 1, PT_CALL, 0, MK_BOOL, O_HEATEN, 0 },
    { option_HEAT_MODE, apiLabAddHeat, 0, 2, 0, 1, PT_CALL, 0, MK_INT, O_HEATMODE, 0 },
    { option_HEAT_PAUSE, 0, 0, 1, 0, 1, PT_CALL, 0, MK_BOOL, O_HEATPAUSE, 0 },
	PNH_I16(option_TEMP_RHEAT, -30, 30,    100, OO(tempRHEAT),  0, O_HEATCFG),
	PN_U16(option_PUMP_WORK,    0, 65535,  1,   OO(workPump),   0),
	PN_U16(option_PUMP_PAUSE,   0, 65535,  1,   OO(pausePump),  0),
	PN_U8 (option_ATTEMPT,      0, 255,    1,   OO(nStart),     0),
	{ option_TIME_CHART, 0, 1, 65535, 0, 1, PT_CALL, 0, MK_INT, O_TCHART, 0 },         // смена периода очищает графики при работе ТН
	{ option_Charts_when_comp_on, 0, 0, 1, 0, 1, PT_CALL, 0, MK_BOOL, O_CWCO, 0 },      // отдельная переменная, не поле Option
	PN_BIT(option_BEEP,        OO(flags), fBeep,                PT_B16, 0, 0, 0, 0),
	PN_BIT(option_SDMB,        OO(flags), fSDMultiBlock,        PT_B16, 0, 0, 0, 0),   // применяется при следующем чтении с карты (SD_ReadMode)
	{ option_NEXTION, 0, 0, 1, 0, 1, PT_CALL, 0, MK_BOOL, O_NXT, 0 },                   // дисплей перенастраивается только при смене
	PN_BIT(option_NEXTION_WORK, OO(flags), fNextionOnWhileWork, PT_B16, 0, O_NXTW, 0, 0),
	PNH_U8(option_NEXT_SLEEP,   0, 255,    1,   OO(sleep),      0, O_NXTS),
#ifdef NEXTION
	PNH_U8(option_NEXT_DIM,     1, 100,    1,   OO(dim),        0, O_NXTD),
#endif
	PN_BIT(option_History,     OO(flags), fHistory,             PT_B16, 0, 0, 0, 0),
	PN_BIT(option_HistoryDetail, OO(flags2), f2HistoryDetail,   PT_B8, 0, 0, 0, 0),
	PN_BIT(option_WebOnSPIFlash, OO(flags), fWebStoreOnSPIFlash, PT_B16, 0, 0, 0, 0),
	PN_BIT(option_SAVE_ON,     OO(flags), fSaveON,              PT_B16, 0, 0, 0, 0),
	PN_U16(option_PAUSE,        0, 200,    60,  OO(pause),      0),                     // в вебе минуты, в памяти секунды
	PN_U16(option_MinCompressorOn, 0, 65535, 1, OO(MinCompressorOn), 0),
	PN_U16(option_DELAY_ON_PUMP,  0, 900,  1,   OO(delayOnPump),  0),
	PN_U16(option_DELAY_OFF_PUMP, 0, 900,  1,   OO(delayOffPump), 0),
	PN_U16(option_DELAY_START_RES, 0, 6000, 1,  OO(delayStartRes), 0),
	PN_U16(option_DELAY_REPEAD_START, 0, 6000, 1, OO(delayRepeadStart), 0),
#ifdef DEFROST                                                                          // разморозка есть только у воздушного ТН: без неё ключей нет, и морда прячет поля
	PN_U16(option_DELAY_DEFROST_ON,  0, 600, 1, OO(delayDefrostOn), 0),
	PN_U16(option_DELAY_DEFROST_OFF, 0, 600, 1, OO(delayDefrostOff), 0),
#endif
	PN_U16(option_DELAY_BOILER_SW,  0, 1200, 1, OO(delayBoilerSW), 0),
	PN_U16(option_DELAY_BOILER_OFF, 0, 1200, 1, OO(delayBoilerOff), 0),
	PN_BIT(option_fBackupPower, OO(flags), fBackupPower,        PT_B16, 0, O_BP, PF_UW, 0),  // тумблер на главной доступен роли user
	{ option_fBackupPowerInfo, 0, 0, 1, 0, 1, PT_CALL, PF_RO, MK_BOOL, O_BP, 0 },       // работа от генератора сейчас
#ifdef SGENERATOR
	PN_BIT(option_fBackupPowerAuto, OO(flags2), f2BackupPowerAuto, PT_B8, 0, 0, 0, 0),
#endif
	PN_U16(option_maxBackupPower, 0, 10000, 1,  OO(maxBackupPower), 0),
};

static void *api_base_ohp(uint8_t) { return &HP.Option; }

// Принимает hook опции и выходной буфер API; читает текущие настройки.
// Возвращает код API без изменения разрешений, режима и опции пауз.
static int api_get_ohp(uint8_t hook, uint8_t, ApiOut *o)
{
	switch(hook) {
    case O_HEATEN: api_put(o, HP.Option.flags & HEATING_ENABLED ? "true" : "false"); break;
    case O_HEATMODE: api_put_int(o, (int)HeatingModeFor(HP.Option.flags, HP.Option.flags2)); break;
    case O_HEATPAUSE: api_put(o, HP.Option.flags2 & HEATING_PAUSE ? "true" : "false"); break;
	case O_TCHART:  api_put_int(o, HP.Option.tChart); break;
	case O_CWCO:    api_put(o, Charts_when_comp_on ? "true" : "false"); break;
	case O_NXT:     api_put(o, GETBIT(HP.Option.flags, fNextion) ? "true" : "false"); break;
	case O_BP:      api_put(o, GETBIT(HP.Option.flags, fBackupPower) ? "true" : "false"); break;
	default: return AE_FAIL;
	}
	return AE_OK;
}

// "0"/"1"/"true"/"false" -> 0/1
static bool api_bool(const char *v, int *out)
{
	if(!strcmp(v, "1") || !strcmp(v, "true")) { *out = 1; return true; }
	if(!strcmp(v, "0") || !strcmp(v, "false")) { *out = 0; return true; }
	return false;
}

// Принимает вид настройки котла и строковое значение из API.
// Возвращает код API; сначала проверяет значение, затем меняет биты и адресно пересчитывает выход.
static int api_heat_set(HeatingSetting setting, const char *value)
{
    int v;
    if(setting == HeatingSetting::Enabled || setting == HeatingSetting::Pause) {
        if(!api_bool(value, &v)) return AE_BAD_VALUE;
    } else {
        const float x = my_atof(value);
        if(x == ATOF_ERROR || x < -32768 || x > 32767 || x != (float)(int)x) return AE_BAD_VALUE;
        v = (int)x;
    }
    uint16_t flags = HP.Option.flags, flags2 = HP.Option.flags2;
    if(!HeatingSettingsSet(flags, flags2, setting, v)) return AE_RANGE;
    HP.Option.flags = flags;
    HP.Option.flags2 = flags2;
    if(DBG_ON(DBG_CFG)) journal.jprintf_time("CFG RHEAT set=%u value=%d\n", unsigned(setting), v);
    HP.heatingSettingsChanged();
    return AE_OK;
}

// Принимает hook, номер устройства и строку опций; возвращает код API.
// Выполняет прежние побочные действия, котёл обрабатывается единым проверяющим обработчиком.
static int api_set_ohp(uint8_t hook, uint8_t, const char *val)
{
	int b;
	float x;
	switch(hook) {
    case O_HEATEN: return api_heat_set(HeatingSetting::Enabled, val);
    case O_HEATMODE: return api_heat_set(HeatingSetting::Mode, val);
    case O_HEATPAUSE: return api_heat_set(HeatingSetting::Pause, val);
	case O_TCHART:
		x = my_atof(val);
		if(x == ATOF_ERROR) return AE_BAD_VALUE;
		if(x < 1 || x > 65535) return AE_RANGE;
		if(HP.get_State() == pWORK_HP) HP.clearChart();      // очистка до смены периода
		HP.Option.tChart = x;
		return AE_OK;
	case O_CWCO:
		if(!api_bool(val, &b)) return AE_BAD_VALUE;
		Charts_when_comp_on = b;
		return AE_OK;
	case O_NXT:
		if(!api_bool(val, &b)) return AE_BAD_VALUE;
		if(b != (GETBIT(HP.Option.flags, fNextion) ? 1 : 0)) {
			if(b) SETBIT1(HP.Option.flags, fNextion); else SETBIT0(HP.Option.flags, fNextion);
			HP.updateNextion(true);
		}
		return AE_OK;
	}
	return AE_FAIL;
}

static void api_after_ohp(uint8_t hook)
{
	switch(hook) {
	case O_BP: HP.revokeHeating(); break; // Оба фронта генератора снимают старое решение.
    case O_HEATCFG:
        if(DBG_ON(DBG_CFG)) journal.jprintf_time("CFG RHEAT temp_rheat=%d\n", int(HP.Option.tempRHEAT));
        HP.heatingSettingsChanged(); break; // Порог сбрасывает только температурную ветвь.
	case O_NXTW: case O_NXTS: HP.updateNextion(false); break;
#ifdef NEXTION
	case O_NXTD: myNextion.set_dim(HP.Option.dim); break;
#endif
	}
}

static const ApiOps apiOpsOhp = { api_base_ohp, api_get_ohp, api_set_ohp, api_after_ohp, 0, 0, 0, 0 };
extern const ApiGroup ApiGrpOhp;      // без предварительного extern const имела бы внутреннюю привязку
const ApiGroup ApiGrpOhp = { "ohp", apiOhpTab, sizeof(apiOhpTab) / sizeof(apiOhpTab[0]), &apiOpsOhp };


// ---------------------------------------------------------------------------
// Реестр параметров веб-API: сеть (net) и время (time). Правила - как у oHP выше.
// Пароли (net.passuser, net.passadmin): читать может только admin (флаг PF_AR),
// хеш пересчитывается после записи. Применение сетевых настроек -
// действие net.apply (WebApiGet.cpp), сами записи ничего не перенастраивают.
// ---------------------------------------------------------------------------
enum { N_IP = 1, N_DNS, N_GATEWAY, N_SUBNET, N_MAC, N_RESSOCK, N_RESW, N_PINGT, N_HASHU, N_HASHA, N_NOPING, N_RTR };

#define NO(f) offsetof(type_NetworkHP, f)
static const char *const apiLabResSock[] = { "never", "10 sec", "30 sec", "90 sec", 0 };
static const char *const apiLabResW[]    = { "never", "6 hours", "24 hours", 0 };
static const char *const apiLabPing[]    = { "never", "1 min", "5 min", "20 min", "60 min", "120 min", 0 };
static const uint16_t apiResSockSec[] = { 0, 10, 30, 90 };
static const uint32_t apiResWSec[]    = { 0, 60 * 60 * 6, 60 * 60 * 24 };
static const uint16_t apiPingSec[]    = { 0, 1 * 60, 5 * 60, 20 * 60, 60 * 60, 120 * 60 };

static const ApiParam apiNetTab[] = {
	{ net_IP,      0, 0, 0, 0, 1, PT_CALL, 0, MK_IP,  N_IP,      0 },
	{ net_DNS,     0, 0, 0, 0, 1, PT_CALL, 0, MK_IP,  N_DNS,     0 },
	{ net_GATEWAY, 0, 0, 0, 0, 1, PT_CALL, 0, MK_IP,  N_GATEWAY, 0 },
	{ net_SUBNET,  0, 0, 0, 0, 1, PT_CALL, 0, MK_IP,  N_SUBNET,  0 },
	PN_BIT(net_DHCP, NO(flags), fDHCP, PT_B8, 0, 0, 0, 0),
	{ net_MAC,     0, 0, 0, 0, 1, PT_CALL, 0, MK_MAC, N_MAC,     0 },
	{ net_RES_SOCKET, apiLabResSock, 0, 3, 0, 1, PT_CALL, 0, MK_INT, N_RESSOCK, 0 },
	{ net_CHIP_RESET_PERIOD,  apiLabResW,    0, 2, 0, 1, PT_CALL, 0, MK_INT, N_RESW,    0 },
	PN_BIT(net_PASS, NO(flags), fPass, PT_B8, 0, 0, 0, 0),
	PN_STR(net_PASSUSER,  NO(passUser),  PASS_LEN + 1, PF_AR, N_HASHU),
	PN_STR(net_PASSADMIN, NO(passAdmin), PASS_LEN + 1, PF_AR, N_HASHA),
	PN_BIT(net_CHIP_SELF_TEST, NO(flags), fNetChipSelfTest, PT_B8, 0, 0, 0, 0),
	PN_U16(net_PORT, 1, 65534, 1, NO(port), 0),
	PN_STR(net_PING_ADR, NO(pingAdr), 40, 0, 0),
	{ net_PING_TIME, apiLabPing, 0, 5, 0, 1, PT_CALL, 0, MK_INT, N_PINGT, 0 },
	PN_BIT(net_NO_PING, NO(flags), fNoPing, PT_B8, 0, N_NOPING, 0, 0),
	PNH_U16(net_RTR, RTR_MIN_MS, RTR_MAX_MS, 1, NO(rtr), 0, N_RTR),
	PN_BIT(net_SOCK_FAST, NO(flags), fSockFast, PT_B8, 0, 0, 0, 0),
};

static void *api_base_net(uint8_t) { return HP.api_network(); }

// Выбирает сохранённый адрес по идентификатору сетевого параметра.
// Возвращает ссылку на его четыре октета в текущих настройках.
static SavedIPv4 &api_ip_of(uint8_t hook)
{
	type_NetworkHP *n = HP.api_network();
	return hook == N_IP ? n->ip : hook == N_DNS ? n->sdns : hook == N_GATEWAY ? n->gateway : n->subnet;
}
// индекс в таблице значений или -1: незнакомое значение в поле даёт null (в списке такого пункта нет)
static int api_index_of(uint32_t v, const uint32_t *t, int n) { for(int i = 0; i < n; i++) if(t[i] == v) return i; return -1; }

static int api_get_net(uint8_t hook, uint8_t, ApiOut *o)
{
	type_NetworkHP *n = HP.api_network();
	int i;
	switch(hook) {
	case N_IP: case N_DNS: case N_GATEWAY: case N_SUBNET: api_put_str(o, IPAddress2String(api_ip_of(hook))); return AE_OK;
	case N_MAC: api_put_str(o, MAC2String(n->mac)); return AE_OK;
	case N_RESSOCK: i = -1; for(int k = 0; k < 4; k++) if(apiResSockSec[k] == n->resSocket) i = k; break;
	case N_RESW:    i = api_index_of(n->netChipResetPeriod, apiResWSec, 3); break;
	case N_PINGT:   i = -1; for(int k = 0; k < 6; k++) if(apiPingSec[k] == n->pingTime) i = k; break;
	default: return AE_FAIL;
	}
	if(i < 0) api_put(o, "null"); else api_put_int(o, i);
	return AE_OK;
}

static int api_set_net(uint8_t hook, uint8_t, const char *val)
{
	type_NetworkHP *n = HP.api_network();
	int i = (int)my_atof(val);               // индекс перечислений уже проверило ядро
	switch(hook) {
	case N_IP: case N_DNS: case N_GATEWAY: case N_SUBNET: {
		IPAddress ip;
		if(!parseIPAddress(val, '.', ip)) return AE_BAD_VALUE;
		api_ip_of(hook) = ip;
		return AE_OK;
	}
	case N_MAC: return parseBytes(val, ':', n->mac, 6, 16) ? AE_OK : AE_BAD_VALUE;
	case N_RESSOCK: n->resSocket = apiResSockSec[i]; return AE_OK;
	case N_RESW:    n->netChipResetPeriod = apiResWSec[i]; return AE_OK;
	case N_PINGT:   n->pingTime = apiPingSec[i]; return AE_OK;
	}
	return AE_FAIL;
}

static void api_after_net(uint8_t hook)
{
	switch(hook) {
	case N_HASHU: HP.set_hashUser(); break;
	case N_HASHA: HP.set_hashAdmin(); break;
	case N_NOPING: setW5500PingBlocked(HP.get_NoPing()); break;    // запрет пинга применяется сразу
	case N_RTR: netApplyRtr(); break;                    // таймаут повтора пишется в чип сразу, без сброса
	}
}

static const ApiOps apiOpsNet = { api_base_net, api_get_net, api_set_net, api_after_net, 0, 0, 0, 0 };
extern const ApiGroup ApiGrpNet;
const ApiGroup ApiGrpNet = { "net", apiNetTab, sizeof(apiNetTab) / sizeof(apiNetTab[0]), &apiOpsNet };

// ---- время ----
enum { TM_TIME = 1, TM_DATE, TM_NTPR, TM_NTPUPD, TM_I2CUPD };
#define DTO(f) offsetof(type_DateTimeHP, f)
static const ApiParam apiTimeTab[] = {
	{ time_DATE, 0, 0, 0, 0, 1, PT_CALL, 0, MK_STR, TM_DATE, 0 },        // дд.мм.гггг; запись корректирует часы и внешний RTC
	{ time_TIME, 0, 0, 0, 0, 1, PT_CALL, 0, MK_STR, TM_TIME, 0 },        // чч:мм
	PN_I8(time_TIME_ZONE, TIME_ZONE_MIN, TIME_ZONE_MAX, 1, DTO(timeZone), 0),
	PN_STR(time_NTP, DTO(serverNTP), NTP_SERVER_LEN + 1, PF_NE, 0),
	PN_BIT(time_UPDATE,     DTO(flags), fUpdateNTP, PT_B8, 0, TM_NTPUPD, 0, 0),
	PN_BIT(time_UPDATE_I2C, DTO(flags), fUpdateI2C, PT_B8, 0, TM_I2CUPD, 0, 0),
	{ "ntp_result", 0, 0, 0, 0, 1, PT_CALL, PF_RO, MK_TEXT, TM_NTPR, 0 },    // итог последней синхронизации: "попытка;код;чч:мм:сс" или пусто
};
static void *api_base_time(uint8_t) { return HP.api_datetime(); }
// Читает часы, календарь или результат NTP по hook и записывает строку в o.
// Возвращает код API, часы не меняет.
static int api_get_time(uint8_t hook, uint8_t, ApiOut *o)
{
	char text[40] = {};
	switch(hook) {
	case TM_TIME: NowTimeToStr(text); text[5] = '\0'; break;
	case TM_DATE: NowDateToStr(text); break;
	case TM_NTPR: get_NTP_result(text); break;
	default: return AE_FAIL;
	}
	api_put_str(o, text);
	return AE_OK;
}

// Проверяет строку val для часов или календаря, заданных hook.
// Возвращает код API. Допустимое значение устанавливает в RTC и подтверждает ручной ввод.
static int api_set_time(uint8_t hook, uint8_t, const char *val)
{
	int16_t fields[3];
	if(hook == TM_TIME) {
		if(!parseInt16_t(val, ':', fields, 2, 10) || fields[0] < 0 || fields[0] > 23 ||
		   fields[1] < 0 || fields[1] > 59) return AE_BAD_VALUE;
		rtcSAM3X8.set_time(fields[0], fields[1], 0);
		ClockManualTimeSet(false);
	} else if(hook == TM_DATE) {
		const char *sep = val;
		while(*sep && (*sep < '0' || *sep > '9')) ++sep;
		while(*sep >= '0' && *sep <= '9') ++sep;
		if(!*sep || !parseInt16_t(val, *sep, fields, 3, 10) ||
		   !ServiceDateValid(fields[0], fields[1], fields[2])) return AE_BAD_VALUE;
		rtcSAM3X8.set_date(fields[0], fields[1], fields[2]);
		ClockManualTimeSet(true);
	} else return AE_FAIL;
	return AE_OK;
}
static const ApiOps apiOpsTime = { api_base_time, api_get_time, api_set_time, 0, 0, 0, 0, 0 };
extern const ApiGroup ApiGrpTime;
const ApiGroup ApiGrpTime = { "time", apiTimeTab, sizeof(apiTimeTab) / sizeof(apiTimeTab[0]), &apiOpsTime };

/*
 * Чтение старых форматов сохранения. Назначение файла и правило правки -
 * в Settings.h. Коротко: здесь ничего не переписывается, только
 * перенесено дословно, и файл целиком предназначен к удалению.
 */

// Выбирает размеры двоичных блоков профиля для версий 139–149.
// Учитывает длину заголовка; для других версий возвращает false.
bool legacy_profile_sizes(uint8_t ver, LegacyProfileSizes *s, uint16_t hdr_size)
{
	if(ver < MIN_SAVE_VERSION || ver >= SETTINGS_VER_NEW) return false;
	s->dataProfile = 120;
	s->SaveON = 12;
	s->HeatCool = ver <= 143 ? 36 : 38;
	s->Boiler = 64;
	s->DailySwitch = 30;
	s->total = hdr_size + s->dataProfile + s->SaveON + 2 * s->HeatCool + s->Boiler + s->DailySwitch;
	return true;
}

// Расписание имеет контрольную сумму с версии 145: HP.Option.ver <= 144 ? OK : check_crc16_eeprom()
bool legacy_scheduler_has_crc(uint8_t ver)
{
	return ver > 144;
}

// Загружает настройки из EEPROM через buffer ёмкостью capacity, затем расписание и профили.
// Возвращает длину блока, ноль для пустой области или первую ошибку чтения либо миграции.
int32_t HeatPump::load_all(uint8_t *buffer, uint16_t capacity)
{
	uint8_t probe[NEW_OFS_VER + 1];
	if(readEEPROM_I2C(I2C_SETTING_EEPROM, probe, sizeof(probe))) {
		if(i2cBootLog) journal.jprintf("   Format            Stored in I2C: unknown, current write format: %u\n", unsigned(VER_SAVE));
		return load_fail(ErrorCatalog::Code::kSETTINGS_READ, 0);
	}
	const uint16_t length = rec_hdr_tag(probe);
	if(length == 0 || (length == 0xFFFF && probe[NEW_OFS_VER] == 0xFF)) {
		if(i2cBootLog) journal.jprintf("   Settings          No data\n");
		return 0;
	}
	const uint8_t version = probe[NEW_OFS_VER];
	if(i2cBootLog) journal.jprintf("   Format            Stored in I2C: %u, current write format: %u\n",
	                               unsigned(version), unsigned(VER_SAVE));
	if(version < MIN_SAVE_VERSION || version > VER_SAVE ||
	   (version == VER_SAVE && probe[2] != NEW_SAVE_MARKER)) {
		journal.jprintf_time("CFG: unsupported format or marker, supported versions %u–%u\n",
		                     unsigned(MIN_SAVE_VERSION), unsigned(VER_SAVE));
		return load_fail(ErrorCatalog::Code::kSETTINGS_DATA, 0, static_cast<uint16_t>(SettingsDataCause::Header));
	}
	bootSettingsPartial = false;
	const int32_t size = version == VER_SAVE ? load_settings(buffer, capacity, 0)
	                                       : load_legacy_settings(buffer, capacity, 0, version);
	if(size < 0) return size;
	if(i2cBootLog) {
#ifdef LOAD_VERIFICATION
		const char *crcNote = "";
#else
		const char *crcNote = version == VER_SAVE ? "" : ", CRC16 not checked";
#endif
		journal.jprintf("   Settings          %s, %u bytes%s\n",
		                bootSettingsPartial ? "Partial" : "OK", unsigned(size), crcNote);
	}
	const int8_t parts = load_parts();
	if(parts != OK) return parts;
	return bootSettingsPartial ? ErrorNumber(ErrorCatalog::Code::kSETTINGS_DATA) : size;
}

// Проверяет секцию профилей между ptr и file_end. version задаёт раскладку старых слотов.
// Возвращает длину секции с END и CRC либо -1 при отказе.
static int32_t fileProfilesLen(const uint8_t *ptr, const uint8_t *file_end, uint8_t version, bool trace)
{
	int32_t len;
	const int32_t available = file_end - ptr;
	if(available < REC_HDR_SIZE) return -1;
	const uint16_t tag = rec_hdr_tag(ptr);
	if(tag == NTAG_Profile || tag == NTAG_ProfileLegacy || tag == NTAG_END) {
		if(version == VER_SAVE && tag == NTAG_ProfileLegacy) return -1;
		ProfileScan ps;
		const uint16_t expectedTag = tag == NTAG_ProfileLegacy ? NTAG_ProfileLegacy : NTAG_Profile;
		profile_scan(ptr, file_end, expectedTag, NTAG_END,
		             1 + (tag == NTAG_ProfileLegacy ? 304 : sizeof(ProfileSlot)), I2C_PROFIL_NUM, &ps);
		len = ps.bytes + sizeof(uint16_t);               // плюс END (уже в bytes) и контрольная сумма
		if(ps.bad_len || ps.bad_slot || ps.bad_tag || ps.truncated || !ps.end_seen || len > available) {
			if(trace) journal.jprintf_time("CFG: профили файла, неверная длина %d, слот %d, тег %d, обрыв %d, END %d\n",
			                              ps.bad_len, ps.bad_slot, ps.bad_tag, ps.truncated, ps.end_seen);
			return -1;
		}
		// Контрольная сумма области: по всем байтам записей и заголовку END, как при записи в save_region
		uint16_t crc_stored;
		memcpy(&crc_stored, ptr + ps.bytes, sizeof(crc_stored));
		uint16_t crc_file = calc_crc16((unsigned char*) ptr, ps.bytes, 0xFFFF);
		if(crc_file != crc_stored) {
			if(trace) journal.jprintf_time("CFG: CRC профилей рассчитана %04x, ожидалась %04x\n", crc_file, crc_stored);
			return -1;
		}
	} else {
		if(version >= SETTINGS_VER_NEW) return -1; // Новый формат профилей содержит CRC всей области.
		LegacyProfileSizes sz;
		if(!legacy_profile_sizes(version, &sz, sizeof(uint8_t) + sizeof(uint16_t))) return -1;
		const uint16_t stride = sz.total;
		len = stride * I2C_PROFIL_NUM_LEGACY;
		if(len > available) return -1;
		for(uint8_t i = 0; i < I2C_PROFIL_NUM; ++i) {
			const auto *slot = ptr + i * stride;
			if(slot[0] != 0xaa) continue;
			if(calc_crc16(const_cast<uint8_t *>(slot + 3), stride - 3) != rec_hdr_tag(slot + 1)) return -1;
		}
	}
	if(len > I2C_SCHEDULER_EEPROM - I2C_PROFILE_EEPROM) return -1;
	return len;
}

// Отказ файла сам по себе не меняет активную аварию ТН.
static SettingsImportResult rejectImport(const char *reason, SettingsImportResult result = SettingsImportResult::Invalid)
{
	journal.event(Journal::Stamp::Time, "CFG", "RESTORE", "Файл отклонён: %s, CRC16=н/д", reason);
	return result;
}

// Проверяет формат и границы всех секций перед применением. Основные настройки и расписание
// загружает в ОЗУ, профили записывает в EEPROM. trace передан до загрузки новой маски.
SettingsImportResult restoreSettingsFile(uint8_t *ptr, int32_t buf_len, bool trace)
{
	// Ищем HEADER_BIN в собранных бинарных данных без завершающего нуля.
	const int32_t ml = sizeof(HEADER_BIN) - 1;
	int32_t k = -1;
	for(int32_t n = 0; n + ml <= buf_len; n++)
		if(memcmp(ptr + n, HEADER_BIN, ml) == 0) { k = n + ml; break; }
	if(k < 0) return rejectImport("нет заголовка настроек");
	buf_len -= k;                                                        // дальше идут бинарные данные, без текстового заголовка
	memmove(ptr, ptr + k, buf_len);
	// Версия должна находиться в теле настроек перед CRC, а весь блок — в принятом файле.
	const uint32_t block = settings_file_block_size(ptr, buf_len);
	if(block < NEW_OFS_VER + 1 + sizeof(uint16_t)) return rejectImport("неверная длина блока настроек");
	const uint8_t version = ptr[NEW_OFS_VER];
	// Порог формата остаётся 150 независимо от версии, которой сохраняет прошивка.
	if(version < MIN_SAVE_VERSION || version > VER_SAVE ||
	   (version == VER_SAVE && ptr[2] != NEW_SAVE_MARKER)) {
		char detail[96];
		m_snprintf(detail, sizeof(detail), "формат %u не поддерживается, допустимые версии %u–%u",
		           unsigned(version), unsigned(MIN_SAVE_VERSION), unsigned(VER_SAVE));
		return rejectImport(detail);
	}
	const bool newFormat = version >= SETTINGS_VER_NEW;
	const uint8_t *file_end = ptr + buf_len;
	const int32_t profilesLen = fileProfilesLen(ptr + block, file_end, version, trace);
	if(profilesLen < 0) return rejectImport("неверная секция профилей");
	uint8_t *schedule = ptr + block + profilesLen;
	uint16_t hint = 0;
	const uint16_t scheduleTag = file_end - schedule >= REC_HDR_SIZE ? rec_hdr_tag(schedule) : NTAG_END;
	if(scheduleTag == NTAG_Scheduler || scheduleTag == NTAG_SchedulerLegacy) {
		hint = rec_hdr_len(schedule);
		if(!hint) return rejectImport("пустая секция расписания");
		schedule += REC_HDR_SIZE;
	}
	if(version == VER_SAVE && (scheduleTag != NTAG_Scheduler || hint != SCHEDULER_LEN_NEW))
		return rejectImport("неверный тег или длина расписания 153");
	const uint16_t scheduleLen = HP.Schdlr.file_data_len(schedule, file_end - schedule, hint, newFormat);
	if(!scheduleLen) return rejectImport("неверная длина или CRC секции расписания");
	if(HP.IsWorkingNow()) return rejectImport("ТН запущен", SettingsImportResult::Busy);

	SettingsLock lock(HP.saving);
	if(!lock) return rejectImport("идёт другая операция с настройками", SettingsImportResult::Busy);
#ifdef EEV_DEF
	// Загрузка вызывает InitStepper; проверка раннего снимка IsWorkingNow недостаточна.
	if(!HP.beginEEVService()) return rejectImport("ТН или ЭРВ заняты", SettingsImportResult::Busy);
	struct SettingsEEVGuard { ~SettingsEEVGuard() { HP.endEEVService(); } } eevGuard;
#endif
	const int32_t len = version == VER_SAVE ? HP.load_settings(ptr, block, 1)
	                                      : HP.load_legacy_settings(ptr, block, 1, version);
	if(len <= 0) return SettingsImportResult::Invalid;
	const unsigned crc = rec_hdr_tag(ptr + block - sizeof(uint16_t));
	ptr += block;
	if(writeEEPROM_I2C(I2C_PROFILE_EEPROM, ptr, profilesLen)) {
		HP.Prof.invalidate_cache(ErrorNumber(ErrorCatalog::Code::kPROFILE_WRITE));
		HP.Prof.update_list(HP.Prof.get_idProfile());
		HP.set_Warning(ErrorCatalog::Code::kPROFILE_WRITE, "profiles", 0,
		               "Сбой записи профилей. Настройки в ОЗУ, расписание прежнее");
		return SettingsImportResult::Invalid;
	}
	int32_t profiles = HP.Prof.cache_load_all(trace);
	if(profiles == OK) profiles = HP.Prof.load(HP.Option.numProf);
	HP.Prof.update_list(HP.Prof.get_idProfile());
	if(profiles < 0) {
		HP.log_Event(static_cast<ErrorCatalog::Code>(profiles), "profiles", {},
		             "Профиль не загружен. Профили в EEPROM, настройки в ОЗУ");
		return SettingsImportResult::Invalid;
	}
	if(HP.Schdlr.loadFromBuf(schedule, file_end - schedule, scheduleLen, trace, scheduleTag != NTAG_Scheduler) != OK) {
		HP.log_Event(ErrorCatalog::Code::kSETTINGS_DATA, "SCHED", {},
		             "Сбой расписания. Настройки в ОЗУ, профили в EEPROM");
		return SettingsImportResult::Invalid;
	}
#ifdef LOAD_VERIFICATION
	const char *verification = "";
#else
	const char *verification = newFormat ? "" : " (проверка CRC отключена)";
#endif
	if(HP.save_all_locked(false) < 0) return rejectImport("не удалось сохранить восстановленные настройки");
	journal.event(Journal::Stamp::Time, "CFG", "RESTORE",
	              "Настройки, расписание и профили восстановлены%s, исходный CRC16=%04X", verification, crc);
	return SettingsImportResult::Ok;
}
