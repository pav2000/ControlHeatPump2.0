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

#ifndef CONTROL_FC_SETTINGS_H
#define CONTROL_FC_SETTINGS_H

#include <stdint.h>
#include <string.h>

// Маркер модели в конце новой записи NTAG_FC. Старые записи не имели маркера.
enum class FcSettingsModel : uint8_t {
	Omron = 0xD1, // Omron MX2.
	Vacon = 0xD2, // Vacon.
};

// Модель ПЧ, выбранная конфигурацией прошивки.
#ifdef FC_VACON
constexpr FcSettingsModel configuredFcSettings = FcSettingsModel::Vacon;
#else
constexpr FcSettingsModel configuredFcSettings = FcSettingsModel::Omron;
#endif

// Определяет формат записи bytes длиной size и проверяет её модель.
// Возвращает исходный размер структуры без маркера либо 0, если модель не доказана.
inline uint16_t fcSettingsSize(const uint8_t *bytes, uint16_t size, FcSettingsModel model)
{
	if(size & 1) {
		if(bytes[size - 1] != static_cast<uint8_t>(model)) return 0;
		--size;
	} else if(size == 44 || size == 46) {
		return 0; // Omron analog и Vacon Modbus с полем генератора или без него.
	}
	if(model == FcSettingsModel::Omron)
		return size == 38 || size == 40 || size == 44 || size == 46 ? size : 0;
	return size == 44 || size == 46 || size == 50 ? size : 0;
}

// Переносит проверенную запись src длиной size в структуру dst длиной capacity.
// Инициализирует отсутствующую калибровку и предел генератора заводскими значениями.
inline void fcLoadSettings(uint8_t *dst, uint16_t capacity, const uint8_t *src, uint16_t size,
                           FcSettingsModel model, uint16_t generatorDefault)
{
	if(model == FcSettingsModel::Omron) {
		const uint16_t sourceFlags = size >= 44 ? 42 : 36;
		const uint16_t targetFlags = capacity == 46 ? 42 : 36;
		memcpy(dst, src, 36);
		if(targetFlags == 42) {
			const int16_t calibration[] = {0, 4096, 10};
			memcpy(dst + 36, sourceFlags == 42 ? src + 36 : (const uint8_t *)calibration, sizeof(calibration));
		}
		memcpy(dst + targetFlags, src + sourceFlags, 2);
		memcpy(dst + targetFlags + 2, size == sourceFlags + 4 ? src + sourceFlags + 2
		                                                    : (const uint8_t *)&generatorDefault, 2);
	} else {
		memcpy(dst, src, 44);
		memcpy(dst + 44, size >= 46 ? src + 44 : (const uint8_t *)&generatorDefault, 2);
		if(capacity == 50) {
			const int16_t calibration[] = {0, 4095};
			memcpy(dst + 46, size == 50 ? src + 46 : (const uint8_t *)calibration, sizeof(calibration));
		}
	}
}

// Преобразует заданную частоту в код 12-битного ЦАП по двум точкам калибровки.
// При неположительной уставке или опорной частоте возвращает 0. Код ограничен диапазоном 0…4095.
inline int16_t fcDacCode(int16_t frequency, int16_t base, int16_t level0, int16_t level100)
{
	if(frequency <= 0 || base <= 0) return 0;
	if(frequency > base) frequency = base;
	const int32_t code = level0 + (int32_t)frequency * ((int32_t)level100 - level0) / base;
	return code < 0 ? 0 : code > 4095 ? 4095 : code;
}

// Ограничивает уставку Vacon диапазоном режима, затем пределом генератора при backup.
// Возвращает сотые Гц; явный ноль generator означает нулевую уставку.
inline int16_t fcVaconTarget(int16_t input, int16_t minimum, int16_t maximum, bool backup, int16_t generator)
{
	const int16_t target = input < minimum ? minimum : input > maximum ? maximum : input;
	if(!backup || target <= generator) return target;
	return generator > 0 ? generator : 0;
}

#endif
