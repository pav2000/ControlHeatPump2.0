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

//  описание вспомогательных Классов данных, предназначенных для получения информации о ТН
/*
 * Системный журнал: отдельная единица трансляции.
 *
 * Заголовок Journal.h тянет Constant.h, а вместе с ним Config.h - поэтому
 * условные дефайны разрешаются здесь так же, как в главной единице трансляции.
 * Это ровно та ловушка, что ломала Freon, DateTime и stepOne;
 * проверено сверкой таблицы символов, а не рассуждением.
 *
 */
#include "Journal.h"
#include "../core/HeatPump.h"
#include "../hw/Hardware.h"     // readEEPROM_I2C / writeEEPROM_I2C, eepromI2C
#include "../core/Rtos.h"         // _delay, замки шин
#include "../core/Watchdog.h"     // Watchdog_AliveHere
#include "../net/ParamRegistry.h" // ApiOut, api_put_str
#include "../net/WebShared.h"    // Socket[] - журнал одалживает выходной буфер
#include "mini-printf.h"  // m_vsnprintf


#define bufI2C Socket[0].outBuf

// Замки журнала. Схема и порядок захвата описаны в Journal.h (_lock).
#define JOURNAL_LOCK_WAIT  100     // мсек. Дольше ждать нельзя: строку проще потерять, чем остановить задачу
static SemaphoreHandle_t xJournalSemaphore;        // L1: pbuf, кольцо, учёт потерь
static SemaphoreHandle_t xJournalWriteSemaphore;   // L2: писатель в EEPROM, Format

static inline bool lockTake(SemaphoreHandle_t h, TickType_t wait)
{
	if(h == NULL) return true;                      // замок не создан (нехватка памяти): работаем как раньше
	return SemaphoreTake(h, wait) == pdTRUE;
}
static inline void lockGive(SemaphoreHandle_t h) { if(h != NULL) SemaphoreGive(h); }  // SEM-OK: обёртка, замок взял вызывающий

void Journal::CreateLocks(void)
{
	xJournalSemaphore = xSemaphoreCreateMutex();     // мьютекс: нужна передача приоритета
	xJournalWriteSemaphore = xSemaphoreCreateMutex();
}

// L1 берётся на форматирование и постановку одной строки. При ОСТАНОВЛЕННОМ планировщике SemaphoreTake
// отказывает сразу, и это верно: держатель L1 мог быть вытеснен посреди pbuf или Ring_Put, а писать
// поверх него нельзя. Строка не пишется, а засчитывается в потери - Drain покажет их в журнале.
bool Journal::_lock(void)
{
	if(lockTake(xJournalSemaphore, JOURNAL_LOCK_WAIT / portTICK_PERIOD_MS)) return true;
	JournalRing_Lose(&ring);
	return false;
}
void Journal::_unlock(void) { lockGive(xJournalSemaphore); }

// Согласованная пара/тройка bufferHead, bufferTail, full: пишет один писатель (под L2), читает кто угодно.
// Замок не годится: читает и веб-поток, и писатель держит L2 долго, а правится три слова.
// irqSave/irqRestore - в Rtos.h

// ---------------------------------------------------------------------------
// ---- Класс системный журнал пишет в консоль и в память ----
//  Журнал лежит в микросхеме I2C, какая именно - выбирается в Config.h
// ---------------------------------------------------------------------------
// Восстанавливает границы I2C-журнала при старте.
// Создаёт пустой журнал, если два полных прохода подтвердили отсутствие границ.
// При сбое I2C регистрирует предупреждение и оставляет память без записи.
void Journal::Init()
{
	err = JournalStatus::Ok;
	bufferTail = bufferHead = -1;
	full = 0;
	// Отложенная запись: до старта шедулера _post пишет напрямую, но состояние
	// должно быть готово с самого начала.
	JournalRing_Init(&ring, ringbuf, sizeof(ringbuf));
	writeLockTimeouts = 0;
	lostReported = 0;

	uint8_t eepStatus = 0;

	if((eepStatus = eepromI2C.begin(I2C_SPEED)) != 0)  // Инициализация памяти; код возврата, а не результат сравнения (приоритет операций)
	{
		err = JournalStatus::OpenFailed;
		HP.set_Warning(ErrorCatalog::Code::kJOURNAL, "journal", static_cast<uint16_t>(err), "Не удалось открыть I2C-журнал", false, true);
		return;
	}

	if(checkREADY() == false) // Проверка наличия журнал
	{
		if(err != JournalStatus::Ok) return;
		SerialDbg.print("I2C journal not found! ");
		Format();
		return;
	}

	// Каждый проход проверяет обе границы заново.
	for(uint8_t pass = 0; pass < 2; ++pass) {
		bufferTail = bufferHead = -1;
		for(uint16_t i = 0; i < JOURNAL_LEN / NET_CHUNK_SIZE; i++)   // поиск журнала начала и конца, для ускорения читаем по NET_CHUNK_SIZE байт
		{
			char *ptr;
			Watchdog_AliveHere();
			SerialDbg.print(".");
			if(readEEPROM_I2C(I2C_JOURNAL_START + i * NET_CHUNK_SIZE, (byte*) &bufI2C,NET_CHUNK_SIZE)) {
				bufferTail = bufferHead = -1;
				err = JournalStatus::ReadFailed;
				HP.set_Warning(ErrorCatalog::Code::kJOURNAL, "journal", static_cast<uint16_t>(err), "Не удалось прочитать I2C-журнал", false, true);
				return;
			}
			if((ptr = (char*) memchr(bufI2C, I2C_JOURNAL_HEAD, NET_CHUNK_SIZE)) != NULL) {
				bufferHead=i*NET_CHUNK_SIZE+(ptr-bufI2C);
			}
			if((ptr = (char*) memchr(bufI2C, I2C_JOURNAL_TAIL ,NET_CHUNK_SIZE)) != NULL) {
				bufferTail=i*NET_CHUNK_SIZE+(ptr-bufI2C);
			}
			if((bufferTail >= 0) && (bufferHead >= 0)) break;
		}
		if(bufferTail >= 0 && bufferHead >= 0) break;
	}
	if(bufferTail < 0 || bufferHead < 0) {
		SerialDbg.println("I2C journal boundaries missing after two scans.");
		Format();
		return;
	}
	if(bufferTail < bufferHead) full = 1;                   // Буфер полный
	jprintf("\nSTART ---\nFound I2C journal: size %d bytes, head=0x%x, tail=0x%x\n", JOURNAL_LEN, (unsigned int)(bufferHead), (unsigned int)(bufferTail));
}

  
// Записать признак "форматирования" журнала - журналом можно пользоваться
void Journal::writeREADY()
{  
    uint16_t  w=I2C_JOURNAL_READY; 
    if (writeEEPROM_I2C(I2C_JOURNAL_START-2, (byte*)&w,sizeof(w))) 
       { err=JournalStatus::WriteFailed; }
}
// Проверить наличие журнала
boolean Journal::checkREADY()
{  
    uint16_t  w=0x0; 
    if (readEEPROM_I2C(I2C_JOURNAL_START-2, (byte*)&w,sizeof(w))) 
       { err=JournalStatus::ReadFailed;
         HP.set_Warning(ErrorCatalog::Code::kJOURNAL, "journal", static_cast<uint16_t>(err), "Не удалось прочитать заголовок I2C-журнала", false, true);
        }
    if (w!=I2C_JOURNAL_READY) return false; else return true;
}

// Форматирование журнала (инициализация I2C памяти уже проведена), sizeof(buf)=NET_CHUNK_SIZE
void Journal::Format(void)
{
	// L2: писатель (Drain/FlushAll) не должен работать с границами, пока их сбрасывают.
	// До старта шедулера SemaphoreTake пропускает (Init зовёт Format первым делом).
	if(!lockTake(xJournalWriteSemaphore, I2C_TIME_WAIT / portTICK_PERIOD_MS)) return;
	err = JournalStatus::Ok;
	printf("Formating I2C journal ");
	uint8_t buf[] = { I2C_JOURNAL_HEAD, I2C_JOURNAL_TAIL };
	if(writeEEPROM_I2C(I2C_JOURNAL_START, (uint8_t*)buf, sizeof(buf))) {
		err = JournalStatus::WriteFailed;
	}
	if(err == JournalStatus::Ok) writeREADY();
	const bool failed = err == JournalStatus::WriteFailed;
	const uint32_t pm = irqSave();
	full = 0;
	bufferHead = failed ? -1 : 0;
	bufferTail = failed ? -1 : 1;
	irqRestore(pm);
	if(!failed) {
		if(lockTake(xJournalSemaphore, JOURNAL_LOCK_WAIT / portTICK_PERIOD_MS)) {
			recentNext = recentSize = 0;
			lockGive(xJournalSemaphore);
		}
		jprintf("\nFormat I2C journal (size %d bytes) - Ok\n", JOURNAL_LEN);
	}
	lockGive(xJournalWriteSemaphore);
	if(failed) HP.set_Warning(ErrorCatalog::Code::kJOURNAL, "journal", static_cast<uint16_t>(JournalStatus::WriteFailed),
	                          "Не удалось записать заголовок I2C-журнала", false, true);
}
    
// Форматирует format с args под L1, добавляет запрошенную отметку времени.
// Пишет в подключённую консоль и, при toJournal, в журнал. Ничего не возвращает.
void Journal::_vpost(Stamp stamp, bool toJournal, const char *format, va_list args)
{
	if(!toJournal && !Is_otg_vbus_high()) return;
	if(!_lock()) return;
	const uint8_t offset = _stamp(stamp);
	m_vsnprintf(pbuf + offset, PRINTF_BUF - offset, format, args);
	if(!toJournal || Is_otg_vbus_high()) SerialDbg.print(pbuf);
	if(toJournal) _post(pbuf);
	_unlock();
}

// Принимает формат и аргументы, выводит строку в подключённую консоль.
// Возвращаемого значения нет.
void Journal::printf(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	_vpost(Stamp::None, false, format, args);
	va_end(args);
}

// Форматирует строку из format и аргументов без отметки времени.
// Выводит её в консоль и журнал, значения не возвращает.
void Journal::jprintf(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	_vpost(Stamp::None, true, format, args);
	va_end(args);
}

// Добавляет запрошенную отметку stamp и пробел в pbuf под замком L1.
// Возвращает смещение текста записи, для Stamp::None возвращает ноль.
uint8_t Journal::_stamp(Stamp stamp)
{
	if(stamp == Stamp::None) return 0;
	uint8_t offset = 0;
	if(stamp == Stamp::DateTime) {
		NowDateToStr(pbuf);
		offset = NOW_DATE_LEN;
		pbuf[offset - 1] = ' ';
	}
	NowTimeToStr(pbuf + offset);
	offset += NOW_TIME_LEN;
	pbuf[offset - 1] = ' ';
	return offset;
}

// Форматирует строку из format и аргументов с отметкой времени.
// Выводит её в консоль и журнал, значения не возвращает.
void Journal::jprintf_time(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	_vpost(Stamp::Time, true, format, args);
	va_end(args);
}

// Форматирует строку из format и аргументов с датой и временем.
// Выводит её в консоль и журнал, значения не возвращает.
void Journal::jprintf_date(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	_vpost(Stamp::DateTime, true, format, args);
	va_end(args);
}

// Собирает одну запись в общем буфере. Оба этапа форматирования оставляют место для перевода строки.
void Journal::event(Stamp stamp, const char *source, const char *action, const char *format, ...)
{
	if(!_lock()) return;
	size_t offset = _stamp(stamp);
	offset += m_snprintf(pbuf + offset, PRINTF_BUF - offset - 1, "%s %s %s  — ",
	                     EventMarker(EventLevel::Event), source, action);
	va_list ap;
	va_start(ap, format);
	m_vsnprintf(pbuf + offset, PRINTF_BUF - offset - 1, format, ap);
	va_end(ap);
	_postEvent();
	_unlock();
}

// Добавляет время к записи каталога. Регистрация и подавление повторов уже выполнены вызывающим.
void Journal::catalogEvent(const char *line, const char *suffix)
{
	if(!_lock()) return;
	const uint8_t offset = _stamp(Stamp::Time);
	m_snprintf(pbuf + offset, PRINTF_BUF - offset - 1, "%s%s", line, suffix);
	_postEvent();
	_unlock();
}

// Сохраняет копию записи для списка недавних событий. Служебные символы внутри текста
// заменяются пробелами, чтобы событие всегда оставалось одной строкой.
void Journal::_postEvent()
{
	ErrorTrimUtf8(pbuf);
	const size_t len = m_strlen(pbuf);
	for(size_t i = 0; i < len; ++i) if(static_cast<uint8_t>(pbuf[i]) < ' ') pbuf[i] = ' ';
	auto &line = recent[recentNext];
	if(len < sizeof(line)) {
		memcpy(line, pbuf, len + 1);
	} else {
		// Сокращаем только копию для веба и оставляем место для многоточия и нуля.
		constexpr char ellipsis[] = "…";
		const size_t limit = sizeof(line) - sizeof(ellipsis);
		memcpy(line, pbuf, limit);
		line[limit] = '\0';
		ErrorTrimUtf8(line);
		memcpy(line + m_strlen(line), ellipsis, sizeof(ellipsis));
	}
	recentNext = (recentNext + 1) % RecentCount;
	if(recentSize < RecentCount) ++recentSize;
	pbuf[len] = '\n';
	pbuf[len + 1] = '\0';
	if(Is_otg_vbus_high()) SerialDbg.print(pbuf);
	_post(pbuf);
}

// Собирает согласованный снимок прямо в выходном буфере веб-потока.
// Замок отпускается до передачи по сети. Обращений к EEPROM здесь нет.
bool Journal::recentEvents(ApiOut &out) const
{
	if(!lockTake(xJournalSemaphore, JOURNAL_LOCK_WAIT / portTICK_PERIOD_MS)) return false;
	api_put(&out, "{\"items\":[");
	uint8_t index = (recentNext + RecentCount - recentSize) % RecentCount;
	for(uint8_t n = 0; n < recentSize; ++n) {
		if(n) api_putc(&out, ',');
		api_put_str(&out, recent[index]);
		if(++index == RecentCount) index = 0;
	}
	api_put(&out, "]}");
	lockGive(xJournalSemaphore);
	return true;
}

// отдать журнал в сеть клиенту  Возвращает число записанных байт
int32_t Journal::send_Data(uint8_t thread)
{
	// SEM-BORROW: xWebThreadSemaphore - замок сети принадлежит web_server; на чтение EEPROM он отпускается и берётся обратно, при потере выставляется fLOCK_LOST
	// Свежие строки лежат в кольце и в EEPROM ещё не попали. Перед отдачей
	// журнала кольцо выгружается целиком, иначе последние записи - как раз
	// самые интересные при разборе аварии - в файл не попадут.
	FlushAll();
	int32_t num, len, sum = 0;
	// Снимок границ: писатель двигает их во время долгой отправки, замок на неё не держат
	uint32_t pm = irqSave();
	const int32_t head = bufferHead, tail = bufferTail;
	const int32_t avail = full ? JOURNAL_LEN - 2 : bufferTail - 1;
	irqRestore(pm);
	if(head < 0 || tail < 0) return 0;
	num = head + 1;                           // Начинаем с начала журнала, num позиция в буфере пропуская символ начала
	for(uint16_t i = 0; i < (JOURNAL_LEN / NET_CHUNK_SIZE + 1); i++) // Передаем пакетами по NET_CHUNK_SIZE байт, может быть два неполных пакета!!
	{
		__asm__ volatile ("" ::: "memory");
		if((num > tail))                                              // Текущая позиция больше хвоста (начало передачи)
		{
			if(JOURNAL_LEN - num >= NET_CHUNK_SIZE) len = NET_CHUNK_SIZE;	else len = JOURNAL_LEN - num;   // Контроль достижения границы буфера
		} else {                                                        // Текущая позиция меньше хвоста (конец передачи)
			if(tail - num >= NET_CHUNK_SIZE) len = NET_CHUNK_SIZE; else len = tail - num;     // Контроль достижения хвоста журнала
		}
		// Кусок 2 КБ читается из EEPROM по I2C около 50 мс, весь журнал - около 3 с. Всё это время замок сети держал бы этот поток, и остальные
		// веб-потоки (и страницы морды) вставали бы за ним (замер: запрос API 3 -> 130 мс, ожидание замка до 1-3 с). Буфер у потока свой, I2C
		// защищён своим замком, поэтому замок сети на чтение отдаётся.
		if(GETBIT(Socket[thread].flags, fLOCK_LOST)) return 0;                                  // замка уже нет: отдавать нечего
		SemaphoreGive(xWebThreadSemaphore);
		taskYIELD();
		const bool bad = readEEPROM_I2C(I2C_JOURNAL_START + num, (byte*) Socket[thread].outBuf, len);   // чтение из памяти
		if(SemaphoreTake(xWebThreadSemaphore, NET_LOCK_WAIT_MS) != pdPASS) {
			SETBIT1(Socket[thread].flags, fLOCK_LOST);                                          // web_server по этому флагу не отдаёт чужой замок
			jprintf("Cant take SEM while sending journal!\n");
			return 0;
		}
		if(bad)
		{
			err = JournalStatus::ReadFailed;
			HP.set_Warning(ErrorCatalog::Code::kJOURNAL, "journal", static_cast<uint16_t>(err), "Не удалось прочитать I2C-журнал", false, true);
			return 0;                                                                           // SEM-OK: замок сети взят обратно и принадлежит web_server
		}
		if(sendPacketRTOS(thread, (byte*) Socket[thread].outBuf, len) == 0) return 0;        // SEM-OK: замок вернулся к web_server, при ошибке выход
		_delay(2);
		sum = sum + len;                                                                        // сколько байт передано
		if(sum >= avail) break;                                                                 // Все передано уходим
		num = num + len;                                                                        // Указатель на переданные данные
		if(num >= JOURNAL_LEN) num = 0;                                                         // переходим на начало
	}  // for
	return sum;                                                                                 // SEM-OK: замок сети у web_server, как и вошли
}

// Возвращает размер журнала
int32_t Journal::available(void)
{
	const uint32_t pm = irqSave();
	const int32_t size = full ? JOURNAL_LEN - 2 : bufferTail > 0 ? bufferTail - 1 : 0;
	irqRestore(pm);
	return size;
}
                 
// чтобы print работал для это класса
size_t Journal::write (uint8_t c)
  {
  SerialDbg.print(char(c));
  return 1;   // one byte output
  }  // end of myOutputtingClass::write
         
// Положить в кольцо всю строку вместе с отметкой времени.
//
// До старта шедулера писать отложенно нельзя: выгружать кольцо некому,
// а журнал загрузки нужен целиком - пишем сразу. При ОСТАНОВЛЕННОМ планировщике (между vTaskSuspendAll и
// xTaskResumeAll) прямая запись в EEPROM недопустима: замок I2C тогда не берётся, а держатель может стоять
// посреди транзакции. Кольцо замков не использует, поэтому строка кладётся в него и уйдёт позже.
void Journal::_post(char *line)
{
	if(xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED) { _write(line); return; }

	JournalRing_Put(&ring, line, (uint16_t) m_strlen(line));
}

// Забрать порцию данных под L1. Писатель обращается к EEPROM после отпускания L1.
// reportLoss включает запись о потерях один раз за вызов Drain.
uint16_t Journal::_take(uint8_t *chunk, bool reportLoss)
{
	if(!lockTake(xJournalSemaphore, JOURNAL_LOCK_WAIT / portTICK_PERIOD_MS)) return 0;
	if(reportLoss && ring.lost != lostReported) {
		lostReported = ring.lost;
		char lbuf[56];
		int n = m_snprintf(lbuf, sizeof(lbuf), "  ^ журнал: потеряно строк %u\n", (unsigned) lostReported);
		if(n > 0) JournalRing_Put(&ring, lbuf, (uint16_t) n);
	}
	uint16_t n = JournalRing_Get(&ring, chunk, JOURNAL_DRAIN_CHUNK);
	lockGive(xJournalSemaphore);
	return n;
}

// Выгрузить кольцо целиком. Вызывается перед чтением журнала из веб-потока.
// L2 исключает второго писателя (Drain из ServiceHP) и Format.
void Journal::FlushAll(void)
{
	if(xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) return;
	if(!lockTake(xJournalWriteSemaphore, I2C_TIME_WAIT / portTICK_PERIOD_MS)) return;
	uint8_t chunk[JOURNAL_DRAIN_CHUNK + 2];  // +NUL и +байт HEAD, который _write дописывает за данными
	// Предел на случай, если кто-то пишет быстрее, чем мы выгружаем
	for(uint16_t guard = 0; guard < JOURNAL_RING_SIZE / JOURNAL_DRAIN_CHUNK + 4; guard++) {
		uint16_t n = _take(chunk, false);
		if(!n) break;
		chunk[n] = 0;
		_write((char*) chunk);
	}
	lockGive(xJournalWriteSemaphore);
}

// Выгрузить пачку из кольца в EEPROM. Вызывается раз в секунду из vServiceHP.
// Несколько страниц за вызов: одна страница в секунду - слишком медленно,
// при всплеске записей кольцо переполнится. Между записями мьютекс шины
// отпускается, поэтому задачи с высоким приоритетом не ждут всю пачку.
// Если писатель занят (FlushAll или Format), пачка пропускается до следующей секунды.
void Journal::Drain(void)
{
	if(!lockTake(xJournalWriteSemaphore, JOURNAL_LOCK_WAIT / portTICK_PERIOD_MS)) return;
	uint8_t chunk[JOURNAL_DRAIN_CHUNK + 2];  // +NUL и +байт HEAD, который _write дописывает за данными
	for(uint8_t k = 0; k < JOURNAL_DRAIN_CHUNKS; k++) {
		uint16_t n = _take(chunk, k == 0);
		if(!n) break;
		chunk[n] = 0;
		_write((char*) chunk);
	}
	lockGive(xJournalWriteSemaphore);
}

void Journal::_write(char *dataPtr)
{
	int32_t numBytes;
	if(bufferHead < 0 || bufferTail < 0 || dataPtr == NULL || (numBytes = strlen(dataPtr)) == 0) return;  // Записывать нечего
	if(numBytes > PRINTF_BUF) numBytes = PRINTF_BUF; // Ограничиваем размер
	// Запись в I2C память
	if(SemaphoreTake(xI2CSemaphore, I2C_TIME_WAIT / portTICK_PERIOD_MS) == pdFALSE) {  // Если шедулер запущен то захватываем семафор
		// Число последовательных отказов захвата I²C для регистрации предупреждения.
		constexpr uint8_t warningAfter = 3;
		if(writeLockTimeouts < warningAfter && ++writeLockTimeouts == warningAfter)
			HP.set_Warning(ErrorCatalog::Code::kI2C_BUSY, "journal", 0, nullptr, true, true);
		return;
	}
	writeLockTimeouts = 0;
	__asm__ volatile ("" ::: "memory");
	JournalPlan pl;
	Journal_PlanWrite(numBytes, bufferTail, full, JOURNAL_LEN, &pl);
	dataPtr[numBytes] = I2C_JOURNAL_TAIL;
	if(pl.put_head) dataPtr[numBytes + 1] = I2C_JOURNAL_HEAD;
	const bool failed = eepromI2C.write(I2C_JOURNAL_START + bufferTail, (byte*)dataPtr, pl.len1) ||
	                    (pl.len2 && eepromI2C.write(I2C_JOURNAL_START, (byte*)dataPtr + pl.len1, pl.len2));
	if(!failed) {
		uint32_t pm = irqSave();
		bufferTail = pl.tail;
		if(pl.put_head) bufferHead = pl.head;
		full = pl.full_after;
		irqRestore(pm);
	}
	const bool firstFailure = failed && err != JournalStatus::WriteFailed;
	if(failed) err = JournalStatus::WriteFailed;
	else if(err == JournalStatus::WriteFailed) err = JournalStatus::Ok;
	SemaphoreGive(xI2CSemaphore);
	if(firstFailure) HP.set_Warning(ErrorCatalog::Code::kJOURNAL, "journal", static_cast<uint16_t>(JournalStatus::WriteFailed),
	                                "Не удалось записать I2C-журнал", true, true);
}

    
