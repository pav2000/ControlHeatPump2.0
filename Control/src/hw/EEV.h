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

#ifndef Control_EEV_h
#define Control_EEV_h

#include <stdint.h>
#include <stddef.h>
#include <string.h>

/*
 * Алгоритм «Гибрид» регулирования перегрева ЭРВ - чистая арифметика, без HP и без Arduino.
 *
 * ЗАЧЕМ ОТДЕЛЬНО. Так же, как у OverheatCalc: тест, реплей по логам и симулятор линкуются с настоящим кодом,
 * а не с его копией. Ошибка здесь тихая - вентиль едет не туда, а видно это только на работающем ТН.
 *
 * ЧТО ДЕЛАЕТ. Раз в период (eev.time) считает, на сколько шагов сдвинуть вентиль:
 *   s   = перегрев - цель, K                      (s > 0: перегрев выше цели, вентиль открывать)
 *   dx  = Kc * ((s - s_пред) + период / Ti * s)    скоростной ПИ, ограничен +-stepMax
 *   если частота компрессора есть (обе, прошлая и текущая, выше 1 Гц):
 *   dx += kff * x * (f / f_пред - 1)               прямая подача вслед за частотой, ограничена +-ffMax
 *   oh = min(перегрев испарителя, перегрев на входе компрессора); если OH2 = EEVHYB_OH2_NONE - только испарителя
 *   если oh < ohMin и с пуска прошло не меньше своей задержки (protDelay2 для OH2, protDelay для OH):
 *       dx -= 1 + (ohMin - oh) / 0,5 K
 *   acc += dx; шаг = целая часть acc; acc -= шаг   дробные шаги копятся, а не теряются
 * Итог - новое положение, ограниченное minSteps ... maxSteps. Вентиль сюда не двигается: это делает devEEV.
 *
 * ЕДИНИЦЫ. Целочисленная арифметика, результат не зависит от платформы и воспроизводим в тестах:
 *   перегрев и цель - сотые градуса; Kc, kff, ohMin - сотые доли; частота - сотые герца;
 *   накопитель - тысячные доли шага; Ti, период, protDelay - секунды.
 * Промежуточные произведения считаются в int64: Kc * (ds * Ti + период * s) не помещается в int32.
 *
 * ЗАЩИТНЫЕ ПРАВИЛА (поля настроек приходят из EEPROM и из веба, им верить нельзя):
 *   Ti < 1 считается за 1; stepMax <= 0 - значение по умолчанию 45; ffMax <= 0 или kff <= 0 отключают подачу;
 *   maxSteps < minSteps - положение не меняется; итоговый сдвиг за период ограничен stepMax + ffMax + 5 шагов.
 */


#define EEVHYB_STEP_MAX_DEFAULT	45		// stepMax = 0 (в настройках «без ограничения»): предел сдвига ПИ-части за период, шагов
#define EEVHYB_PROT_DELAY		120		// защита от низкого перегрева включается через столько секунд после пуска компрессора
#define EEVHYB_PROT_DELAY2		30		// то же для перегрева на входе компрессора (OH2): жидкость появляется раньше и опасна сразу
#define EEVHYB_OH2_NONE			32767	// «перегрева на входе нет»: проверяется только перегрев испарителя
#define EEVHYB_FREQ_MIN			100		// частота не выше 1 Гц (сотые герца) - подача по частоте отключена

struct EevHybridParams
{
	int16_t  Kc100;			// усиление, шагов на 1 K, сотые доли (300 = 3,00)
	uint16_t Ti;			// время интегрирования, с
	int16_t  ohMin100;		// нижняя граница перегрева для защиты, сотые градуса; 0 - защита выключена
	int16_t  kff100;		// доля прямой подачи по частоте, сотые доли (100 = 1,00); 0 - подача выключена
	int16_t  ffMax;			// предел прямой подачи за период, шагов
	int16_t  target100;		// цель перегрева, сотые градуса
	uint16_t period;		// период расчёта (eev.time), с
	int16_t  stepMax;		// предел сдвига ПИ-части за период, шагов (pid_max); 0 - EEVHYB_STEP_MAX_DEFAULT
	int16_t  minSteps;		// границы положения вентиля, шагов
	int16_t  maxSteps;
	uint16_t protDelay;		// задержка защиты после пуска, с (EEVHYB_PROT_DELAY)
	uint16_t protDelay2;	// то же для проверки по OH2, с (EEVHYB_PROT_DELAY2)
};

struct EevHybridState
{
	int32_t acc1000;		// накопленная дробная часть шага, тысячные доли
	int32_t sPrev100;		// прошлое отклонение перегрева от цели, сотые градуса (int32: разность двух int16 не помещается в int16)
	int16_t fPrev100;		// прошлая частота компрессора, сотые герца
};

// Сброс при пуске компрессора, возобновлении после паузы и смене алгоритма: накопитель в ноль,
// «прошлые» значения - текущие, поэтому первый период не даёт ни скачка по производной, ни подачи по частоте.
void    eevhyb_reset(EevHybridState *st, const EevHybridParams *p, int16_t overheat100, int16_t freq100);

// Один период расчёта. x - текущее положение вентиля, secSinceStart - секунд с пуска компрессора.
// overheat2_100 - перегрев на входе компрессора, сотые градуса; EEVHYB_OH2_NONE - датчика нет, проверяется
// только перегрев испарителя. Оба последних аргумента обязательные: nullptr в requested допустим.
// Возвращает ограниченное положение; requested при ненулевом указателе получает положение до ограничения (для защит).
int16_t eevhyb_step(EevHybridState *st, const EevHybridParams *p, int16_t overheat100, int16_t freq100, int16_t x, uint32_t secSinceStart, int32_t *requested, int16_t overheat2_100);


// ---------------------------------------------------------------------------
// Настройки гибрида и стартовая позиция по частоте. Здесь же, чтобы значения по умолчанию, расчёт позиции и перенос флагов
// проверялись на хосте: Hardware.h с devEEV на хосте не собирается.
// ---------------------------------------------------------------------------

// Биты флагов ЭРВ (type_settingsEEV.flags). Бит 10 - прежнее «прямое управление», удалено: в старых файлах он может
// быть установлен, поэтому НЕ ПЕРЕИСПОЛЬЗУЕТСЯ и при чтении версии ниже 151 сбрасывается.
#define EEV_FLAGBIT_DIRECT_OLD	10
#define EEV_FLAGBIT_HYBRID		11		// алгоритм «Гибрид» (иначе ПИД)
#define EEV_FLAGBIT_STARTFREQ	12		// стартовая позиция по стартовой частоте инвертора
#define EEV_SETTINGS_VER_HYBRID	151		// с этой версии формата сохранения поля гибрида и старта по частоте записаны

// Часть настроек ЭРВ, которую занимает гибрид (в EEPROM лежит в полях, освободившихся после прямого управления)
struct EevHybCfg
{
	int16_t  Kc100;			// усиление, шагов на 1 K, сотые доли
	uint16_t Ti;			// время интегрирования, с
	int16_t  ohMin100;		// защита от низкого перегрева, сотые градуса
	int16_t  kff100;		// подача по частоте, сотые доли
	int16_t  ffMax;			// предел подачи за период, шагов
	int16_t  sphz100;		// старт по частоте: шагов на герц, отопление и охлаждение, сотые доли
	int16_t  sphzb100;		// то же для ГВС
};

// Значения по умолчанию (для хода 480 шагов); усиление, предел подачи и коэффициенты старта масштабируются по maxSteps / 480
// и ограничиваются границами реестра; время и доли от клапана не зависят. maxSteps <= 0 - как для 480.
void    eevhyb_default_cfg(EevHybCfg *c, int16_t maxSteps);

// Стартовая позиция по частоте: sphz100 * freq100 / 10000, округление, в границах minSteps ... maxSteps
// (границы перепутаны - minSteps). sphz100 - шагов на герц в сотых, freq100 - стартовая частота в сотых герца.
int16_t eevhyb_start_pos(int16_t sphz100, int16_t freq100, int16_t minSteps, int16_t maxSteps);

// Чтение настроек версии ниже 151: биты 10-12 сбрасываются (10 - прежнее прямое управление, 11-12 в таких файлах
// не существовали), остальные флаги не трогаются.
uint16_t eevhyb_migrate_flags(uint8_t savedVer, uint16_t flags);

// true - в настройках этой версии полей гибрида нет, нужны значения по умолчанию
bool    eevhyb_cfg_needs_defaults(uint8_t savedVer);

/* Проверка диапазона ЭРВ до изменения действующей конфигурации. */

static inline bool eev_bounds_valid(uint8_t minSteps, int16_t maxSteps, int16_t closeStep)
{
 return maxSteps > 0 && maxSteps > minSteps && maxSteps >= closeStep;
}

static inline int16_t eev_calc_percent(int16_t pos, int16_t maxSteps)
{
 return maxSteps > 0 ? (int32_t)pos * 10000 / maxSteps : 0;
}

// Применить к снимку только известную часть записи, как load_struct/copy_min.
// Снимок содержит только два поля; частичная запись maxSteps сохраняет остальные байты.
static inline bool eev_bounds_record(const uint8_t *data, size_t len, size_t minOffset, size_t maxOffset,
                                      uint8_t *minSteps, int16_t *maxSteps, int16_t closeStep)
{
 if(len > minOffset) *minSteps = data[minOffset];
 uint8_t bytes[sizeof(*maxSteps)]; memcpy(bytes, maxSteps, sizeof(bytes));
 for(size_t i = 0; i < sizeof(bytes); ++i)
  if(maxOffset < len && i < len - maxOffset) bytes[i] = data[maxOffset + i];
 memcpy(maxSteps, bytes, sizeof(bytes));
 return eev_bounds_valid(*minSteps, *maxSteps, closeStep);
}

// true только если все встреченные записи ЭРВ и каркас безопасны. Пять первых
// записей старого формата позиционные; теги остальных записей - отрицательные int16.
static inline bool eev_bounds_scan(const uint8_t *p, const uint8_t *end, bool legacy,
                                   int16_t eevTag, size_t minOffset, size_t maxOffset,
                                   uint8_t minSteps, int16_t maxSteps, int16_t closeStep)
{
 int16_t tag = -100;
 unsigned head = legacy ? 5 : 0;
 while(p < end) {
  const size_t remaining = (size_t)(end - p);
  if(!legacy) {
   if(remaining < 4) return false;
   uint16_t t, len; memcpy(&t, p, 2); memcpy(&len, p + 2, 2); p += 4;
   if((size_t)(end - p) < len) return false;
   if(t == 0) return eev_bounds_valid(minSteps, maxSteps, closeStep);
   if(t == (uint16_t)eevTag) eev_bounds_record(p, len, minOffset, maxOffset, &minSteps, &maxSteps, closeStep);
   p += len;
  } else {
   if(!head && remaining >= 2) {
    int16_t t; memcpy(&t, p, 2);
    if(t <= 0 && t > -100) { p += 2; tag = t; if(!tag) return eev_bounds_valid(minSteps, maxSteps, closeStep); if(p == end) return false; }
   }
   if(p == end) return false;
   uint16_t len = *p++;
   if(len & 1) { if(p == end) return false; len |= (uint16_t)*p++ << 8; }
   len >>= 1;
   if((size_t)(end - p) < len) return false;
   if(head) --head;
   else if(tag == eevTag && !eev_bounds_record(p, len, minOffset, maxOffset, &minSteps, &maxSteps, closeStep)) return false;
   p += len;
  }
 }
 return !head && eev_bounds_valid(minSteps, maxSteps, closeStep); // прежние загрузчики допускают отсутствие END
}

#endif
