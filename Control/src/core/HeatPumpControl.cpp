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
 * Управление тепловым насосом: приём и выполнение команд (пуск, останов,
 * сброс, смена режима), пауза, а также строковое представление состояния
 * для web-морды и журнала. Отдельная единица
 * трансляции.
 *
 * HeatPump.h тянет Constant.h, а с ним Config.h, поэтому три условия
 * (USE_UPS, EEV_DEF, EEV_PREFER_PERCENT) разрешаются так же, как в главной
 * единице трансляции. Проверено сверкой размеров методов.
 */
#include "HeatPump.h"     // HeatPump, HP, Status, dRelay, dFC, dEEV, sTemp, sADC, sInput, rtcSAM3X8, NO_Power
#include "Rtos.h"         // Tasks, _delay, SemaphoreTake/Give
#include "../log/Statistics.h"   // Stats
#include "../net/WebShared.h"    // Socket[], fABORT_SOCK

// Булевые константы для читаемости вызовов StartResume()/StopWait():
// других вызывающих у этих двух методов нет, поэтому константы живут здесь.
const boolean _stop =  true;   // Команда останов ТН
const boolean _wait =  false;  // Команда перевода в режим ожидания ТН
const boolean _start = true;   // Команда запуска ТН
const boolean _resume = false; // Команда возобновления работы ТН

// Флаги команды для очереди: останов не теряется при переполнении, а длинный пуск смотрит, нет ли его в очереди
static uint8_t commandFlags(TYPE_COMMAND c)
{
	if(c == pSTOP) return CQ_STOP | CQ_CRITICAL | CQ_MANUAL_STOP;
	if(c == pREPEAT) return CQ_STOP | CQ_CRITICAL | CQ_START;
	if(c == pSTART || c == pAUTOSTART || c == pRESUME || c == pRESTART) return CQ_START;
	if(c == pRESET) return CQ_CRITICAL;
	return 0;
}

#ifdef EEV_DEF
// Допуск и очередь пуска защищены одним запретом переключения задач.
bool HeatPump::beginEEVService(bool retarget)
{
	taskENTER_CRITICAL();
	bool ok = !IsWorkingNow() && command == pEMPTY && cmdq.count == 0 &&
	          !eevServiceIssuing && (retarget ? dEEV.stepperEEV.canRetarget() : !dEEV.stepperEEV.isBusy());
	if(ok) eevServiceIssuing = true;
	taskEXIT_CRITICAL();
	return ok;
}

void HeatPump::endEEVService()
{
	taskENTER_CRITICAL(); eevServiceIssuing = false; taskEXIT_CRITICAL();
}

// Принятый пуск не пересекается с сервисной постановкой и движением.
// STOP/REPEAT/RESET не ждут окончания движения.
bool HeatPump::waitEEVService(bool starting)
{
	const TickType_t started = xTaskGetTickCount();
	// Минимальная допустимая скорость 5 шаг/с. Запас учитывает полный ход с перебегом.
	const uint32_t timeoutTicks = ((uint32_t)dEEV.get_maxEEV() + EEV_SET_ZERO_OVERRIDE + 16) *
	                              (200 / portTICK_PERIOD_MS) + 30000 / portTICK_PERIOD_MS;
	for(;;) {
		taskENTER_CRITICAL();
		bool active = eevServiceIssuing || dEEV.stepperEEV.isBusy();
		bool interrupt = CommandQueue_Has(&cmdq, CQ_STOP | CQ_CRITICAL);
		taskEXIT_CRITICAL();
		if(interrupt || (starting && startCancelled())) return false;
		if(!active) return true;
		if((TickType_t)(xTaskGetTickCount() - started) > timeoutTicks) {
			raise_Error(starting ? ErrorCatalog::Code::kCOMP_START_BLOCKED : ErrorCatalog::Code::kCONFIG,
			            "EEV", {}, "Истекло время ожидания движения ЭРВ");
			return false;
		}
		Watchdog_SleepHere(100);
	}
}
#endif

// Поставить команду в очередь и разбудить CommandHP. Выбор "выполняется / в очереди" и постановка идут
// под одним запретом прерываний: иначе две команды, пришедшие вместе, затирали друг друга. Пробуждение -
// уведомление задачи: оно не теряется, даже если CommandHP ещё не дошла до ожидания.
void HeatPump::sendCommand(TYPE_COMMAND c)
{
	uint32_t pm = irqSave();
	TYPE_COMMAND running = command;
	bool idle = (running == pEMPTY && cmdq.count == 0);
	CqResult r = CQ_DUPLICATE;
	const uint8_t flags = commandFlags(c);
	const bool stopping = (flags & CQ_START) && (running == pSTOP || (c != pREPEAT && get_State() == pSTOPING_HP));
	if(!stopping)
		r = CommandQueue_Push(&cmdq, running, c, flags);
	const bool heatingStop = !stopping && r != CQ_FULL &&
	                         (c == pSTOP || c == pRESET || c == pWAIT || c == pREPEAT);
	// Защёлка ставится вместе с очередью: после приёма STOP старый ON уже невозможен.
	if(heatingStop) { ++heatGeneration; ++heatStopGeneration; heatStopped = true; }
	irqRestore(pm);
	if(heatingStop) revokeHeating(); // Вывод снимается до журнала, семафора и пробуждения CommandHP.
	if(stopping) journal.event(Journal::Stamp::Time, "CMD", "REJECTED", "Пуск отклонён, ТН останавливается");
	if(r == CQ_DUPLICATE) return;
	if(!idle) {
		if(r == CQ_FULL)
			journal.event(Journal::Stamp::Time, "CMD", "REJECTED", "Очередь полна, отклонена команда %s", get_command_name(c));
		else journal.jprintf("Active command: %s, queued: %s\n", get_command_name(running), get_command_name(c));
	}
	if(Tasks.xHandleUpdateCommand != NULL) xTaskNotifyGive(Tasks.xHandleUpdateCommand);
}

// В очереди есть STOP/REPEAT
boolean HeatPump::is_next_command_stop()
{
	uint32_t pm = irqSave();
	boolean r = command == pSTOP || command == pRESET || CommandQueue_Has(&cmdq, CQ_STOP);
	irqRestore(pm);
	return r;
}

// CommandHP: перейти к следующей команде. Взятие и запись в command - одной операцией: пока очередь
// непуста или команда выполняется, command != pEMPTY, и sendCommand не видит "пустого окна".
boolean HeatPump::takeCommand()
{
	uint32_t pm = irqSave();
	uint8_t c = pEMPTY;
	if(CommandQueue_Pop(&cmdq, &c)) command = static_cast<TYPE_COMMAND>(c);
	// Явные команды, включая STOP, идут первыми. Автопуск не живёт в очереди
	// отдельным запросом и не может остаться в ней после отмены таймера.
	else command = deferredStart.TakeDue(xTaskGetTickCount()) ? pAUTOSTART : pEMPTY;
	irqRestore(pm);
	return command != pEMPTY;
}
// WAIT/RESUME могут упереться в рабочую итерацию UpdateHP. Проверяем
// очередь между попытками, чтобы не отложить ручной STOP на целую минуту.
bool HeatPump::takeUpdateLock()
{
	const TickType_t started = xTaskGetTickCount();
	while(!is_next_command_stop()) {
		if(SemaphoreTake(Tasks.xCommandSemaphore, 100 / portTICK_PERIOD_MS) == pdPASS) return true; // SEM-OK: замок передан WAIT/RESUME.
		Watchdog_AliveHere();
		if(xTaskGetTickCount() - started >= 60000 / portTICK_PERIOD_MS) break;
	}
	return false; // SEM-OK: каждый успешный захват уже вернул true вызывающему.
}

// Выполнить команду по управлению ТН true-команда выполнена
int8_t HeatPump::runCommand()
{
	while(1) {
		if(command != pEMPTY)
			journal.event(Journal::Stamp::Time, "CMD", "RUN", "%s", get_command_name(command));

		switch(command)
		{
		case pEMPTY:  return true; break;     // 0 Команд нет
		case pSTART:                          // 1 Пуск теплового насоса
#ifdef EEV_DEF
			if(!waitEEVService()) break;
#endif
			deferredStart.Cancel();
			num_repeat=0;           // обнулить счетчик повторных пусков
			StartResume(_start);    // включить ТН
			break;
		case pAUTOSTART:                      // 2 Пуск теплового насоса автоматический
#ifdef EEV_DEF
			if(!waitEEVService()) break;
#endif
			StartResume(_start);    // включить ТН
			break;
		case pSTOP:                           // 3 Стоп теплового насоса
		    deferredStart.Cancel();
			StopWait(_stop);        // Выключить ТН
			break;
		case pRESET:                          // 4 Сброс контроллера
		    deferredStart.Cancel();
			StopWait(_stop);        // Выключить ТН
			log_Event("SYS", "RESET", "Штатная перезагрузка по команде");
			save_motoHour();
			Stats.SaveStats(0);
			Stats.SaveHistory(0);
			_delay(500);            // задержка что бы вывести сообщение в консоль
			Reset_Controller(RESET_PLANNED_MARK);   // плановый: в счёт аварийных перезагрузок не идёт
			break;
		case pREPEAT:
			if(NO_Power) { // Нет питания - ожидание
				NO_Power = 2;
				goto xWait;
			}
			StopWait(_stop);                            // Попытка запустит ТН (по числу пусков)
			num_repeat++;                               // увеличить счетчик повторов пуска ТН
			deferredStart.Arm(xTaskGetTickCount(), Option.delayRepeadStart * configTICK_RATE_HZ);
			journal.event(Journal::Stamp::Time, "CMD", "REPEAT", "Повторный пуск через %u с, осталось попыток: %d",
			              (unsigned)Option.delayRepeadStart, get_nStart() - num_repeat);
			break;
		case pRESTART:
			deferredStart.Arm(xTaskGetTickCount(), Option.delayStartRes * configTICK_RATE_HZ);
			journal.event(Journal::Stamp::Time, "CMD", "RESTART", "Перезапуск ТН через %u с", (unsigned)Option.delayStartRes);
			break;
		case pPROG_FC:                                             // Программировать инвертор первоначальными данными (настройка инвертора)
		    #ifndef FC_VACON  // Omron , если в Vacon будет определен метод progFC этот дефайн убрать
            dFC.progFC();
            #endif
			break;
		case pSAVE:                                                      // Сохранить настройки
			_delay(2000);              				      		 // задержка что бы вывести сообщение в консоль и на веб морду
			save_all();                                        // сохранить ВСЕ настройки, см. save_all
			break;
		case pWAIT:   // Перевод в состяние ожидания  - особенность возможна блокировка задач - используем семафор
xWait:
			if(takeUpdateLock())
			{
				Tasks.Task_vUpdate_run = false;					      // Остановить задачу обновления ТН vUpdate (Tasks.xHandleUpdate)
				StopWait(_wait);                                  // Ожидание
				SemaphoreGive(Tasks.xCommandSemaphore);                 // SEM-OK: взят через takeUpdateLock.
				Wake_UpdateHP();
			}
			else if(!is_next_command_stop()) journal.jprintf((char*)cErrorMutex,__FUNCTION__,MutexCommandBusy);
			break;
		case pRESUME:   // Восстановление работы после ожидания -особенность возможна блокировка задач - используем семафор
			if(takeUpdateLock())
			{
				Tasks.Task_vUpdate_run = false;					      // Остановить задачу обновления ТН vUpdate (Tasks.xHandleUpdate)
				StartResume(_resume);                             // восстановление ТН
				SemaphoreGive(Tasks.xCommandSemaphore);                 // SEM-OK: взят через takeUpdateLock.
				Wake_UpdateHP();
			}
			else if(!is_next_command_stop()) journal.jprintf((char*)cErrorMutex,__FUNCTION__,MutexCommandBusy);
			break;

		default:                                                         // Не известная команда
			journal.event(Journal::Stamp::Time, "CMD", "REJECTED", "Неизвестная команда %d", (int)command);
			break;
		}
		if(command != pSAVE) command_completed = Uptime_s();
		if(!takeCommand()) break;   // очередь пуста, command сброшен в pEMPTY
		_delay(1);
	}
	return activeError.code;
}

// Возвращает 1, если ТН в паузе
uint8_t HeatPump::is_pause()
{
	return ((get_State() == pWORK_HP && (get_modWork() == pOFF || !is_compressor_on())) || get_State() == pWAIT_HP);
}

// ---- Строковые функции ----
const char *strRusPause={"Пауза"};
const char *strEngPause={"Pause"};
// Получить строку состояния ТН в виде строки
char *HeatPump::StateToStr()
{
	switch ((int)get_State())  //TYPE_STATE_HP
	{
	case pOFF_HP:     return (char*)(!deferredStart.pending ? "Выключен" : "Перезапуск...");  break;   // 0 ТН выключен или Перезапуск
	case pSTARTING_HP:return (char*)"Пуск...";   break;         // 1 Стартует
	case pSTOPING_HP: return (char*)"Останов...";break;         // 2 Останавливается
	case pWORK_HP:                                              // 3 Работает
		if(!is_compressor_on()) {
			if(get_modWork() == pHEAT) return (char*)"Ожид. Нагр.";         // Включить отопление
			if(get_modWork() == pCOOL) return (char*)"Ожид. Охл.";          // Включить охлаждение
			if(get_modWork() == pBOILER) return (char*)"Ожид. ГВС";         // Включить бойлер
			return (char*)strRusPause;
		} else {
			if(get_modWork() == pOFF) return (char*)strRusPause;
			if(get_modWork() & pHEAT)    return (char*)"Отопление";
			if(get_modWork() & pCOOL)    return (char*)"Охлаждение";
			if(get_modWork() & pBOILER)  return (char*)"ГВС";
			if(get_modWork() & pDEFROST) return (char*)"Разморозка";
			return (char*)"...";
		}
	case pWAIT_HP:    return (char*)"Ожидание";         	// 4 Ожидание
	case pERROR_HP:   return (char*)"Ошибка";  				// 5 Ошибка ТН
	}
	return (char*)"...."; 							        // 6 - Эта ошибка возникать не должна!
}

// Получить строку состояния ТН в виде строки АНГЛИЙСКИЕ буквы
char *HeatPump::StateToStrEN()
{
	switch ((int)get_State())  //TYPE_STATE_HP
	{
	case pOFF_HP:     return (char*)(!deferredStart.pending ? "Off" : "Restart...");  break;   // 0 ТН выключен или Перезапуск
	case pSTARTING_HP:return (char*)"Start...";   break;         // 1 Стартует
	case pSTOPING_HP: return (char*)"Stop...";    break;         // 2 Останавливается
	case pWORK_HP:                                               // 3 Работает
		if(!is_compressor_on()) {
			if(get_modWork() == pHEAT)   return (char*)"Wait Heat";         // Включить отопление
			if(get_modWork() == pCOOL)   return (char*)"Wait Cool";         // Включить охлаждение
			if(get_modWork() == pBOILER) return (char*)"Wait Boiler";       // Включить бойлер
			return (char*)strEngPause;
		} else {
			if(get_modWork() == pOFF)    return (char*)strEngPause;
			if(get_modWork() & pHEAT)    return (char*)"Heating";
			if(get_modWork() & pCOOL)    return (char*)"Cooling";
			if(get_modWork() & pBOILER)  return (char*)"Boiler";
			if(get_modWork() & pDEFROST) return (char*)"Defrost";
			return (char*)"...";
		}
	case pWAIT_HP:    return (char*)"Wait";  break;         // 4 Ожидание
	case pERROR_HP:   return (char*)"Error"; break;       // 5 Ошибка ТН
	}
	return (char*)"Status ?"; 							   // 6 - Эта ошибка возникать не должна!
}

void HeatPump::get_StateModworkStr(char *strReturn)
{
	if(get_State() == pOFF_HP) {
		strcat(strReturn, MODE_HP_STR[0]);
	} else if(get_State() == pWAIT_HP) {
#ifdef USE_UPS
		if(NO_Power) strcat(strReturn,"No Power!");
		else
#endif
			strcat(strReturn, "...");
	} else /*if(get_State() == pWORK_HP)*/ {
		if((get_modWork() & pHEAT)) strcat(strReturn, MODE_HP_STR[1]);
		else if((get_modWork() & pCOOL)) strcat(strReturn, MODE_HP_STR[2]);
		else if((get_modWork() & pBOILER)) strcat(strReturn, MODE_HP_STR[3]);
		else if((get_modWork() & pDEFROST)) strcat(strReturn, MODE_HP_STR[4]);
		else strcat(strReturn, MODE_HP_STR[0]);
		if((get_modWork() & pCONTINUE)) strcat(strReturn, MODE_HP_STR[5]);
		strcat(strReturn, " ["); strcat(strReturn, Ret_Text(get_ret())); strcat(strReturn, "]");
	}
}

// получить режим тестирования
char * HeatPump::TestToStr()
{
 switch ((int)get_testMode())
             {
              case NORMAL:    return (char*)"NORMAL";    break;
              case SAFE_TEST: return (char*)"SAFE_TEST"; break;
              case TEST:      return (char*)"TEST";      break;
              case HARD_TEST: return (char*)"HARD_TEST"; break;
              default:        return (char*)cError;     break;    
             }    
}
// Записать состояние теплового насоса в журнал
// Параметр на входе true - вывод в журнал и консоль false - консоль
int8_t HeatPump::save_DumpJournal(boolean f)
{
	uint8_t i;
	void (Journal::*fn)(const char *format, ...) = f ? &Journal::jprintf : &Journal::printf;
	((journal).*(fn))(" modWork:%X[%s]", (int) get_modWork(), Ret_Text(Status.ret));
	for(i = 0; i < RNUMBER; i++) ((journal).*(fn))(" %s:%d", dRelay[i].get_name(), dRelay[i].get_Relay());
	if(dFC.get_present()) ((journal).*(fn))(" freqFC:%.2d", dFC.get_frequency());
	if(dFC.get_present()) ((journal).*(fn))(" Power:%.3d", dFC.get_power());
#ifdef EEV_DEF
#ifdef EEV_PREFER_PERCENT
	((journal).*(fn))(" EEV:%.2d", dEEV.calc_percent(dEEV.get_EEV()));
#else
	((journal).*(fn))(" EEV:%d", dEEV.get_EEV());
#endif
#endif
	for(i = 0; i < INUMBER; i++) ((journal).*(fn))(" %s:%d", sInput[i].get_name(), sInput[i].get_Input());
	((journal).*(fn))(cStrEnd);
	// Доп инфо
	for(i = 0; i < TNUMBER; i++) if(sTemp[i].get_present() && !(TempSetup[i].cfg_flags & 4)) ((journal).*(fn))(" %s:%.2d", sTemp[i].get_name(), sTemp[i].get_Temp());
	for(i = 0; i < ANUMBER; i++) if(sADC[i].get_present()) ((journal).*(fn))(" %s:%.2d", sADC[i].get_name(), sADC[i].get_Value());
	((journal).*(fn))(cStrEnd);
	return OK;
}
