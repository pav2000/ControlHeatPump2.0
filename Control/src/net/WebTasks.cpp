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

#include "../../Constant.h"
#include "../core/HeatPump.h"
#include "../core/Rtos.h"
#include "../core/Watchdog.h"
#include "../hw/Clock.h"
#include "Network.h"
#include "WebShared.h"

// Главная веб-задача обслуживает HTTP, сетевой чип, время и уведомления.
// Параметр FreeRTOS не используется, задача выполняется постоянно.
void vWeb0(void *)
{
	static unsigned long lastNetChipResetTick = 0;
	static unsigned long thisTime;
	static unsigned long nowTick = 0;
	static unsigned long lastNetChipSelfTestTick = 0;
	static unsigned long pingt = 0;
	static unsigned long narmont=0;
	static unsigned long mqttt=0;
	static boolean active = false;  // ФЛАГ Одно дополнительное действие за один цикл - распределяем нагрузку, если действие проделано то active = false и новый цикл

	HP.timeNTP = thisTime = xTaskGetTickCount();        // В первый момент не обновляем
	for(;;)
	{
		Watchdog_Beat(WDT_Web0);   // отметка живости для наблюдателя
		WEB_STORE_DEBUG_INFO(1);
		web_server(MAIN_WEB_TASK);
		WEB_STORE_DEBUG_INFO(2);
		active = true;                                                         // Можно работать в этом цикле (дополнительная нагрузка на поток)
		vTaskDelay(TIME_WEB_SERVER / portTICK_PERIOD_MS); // задержка чтения уменьшаем загрузку процессора

		if(serviceNetChipReset()) continue;                       // Сетевой сброс отложит прочий сервис на следующий цикл.

		// СЕРВИС: Этот поток работает на любых настройках, по этому сюда ставим работу с сетью
		HP.message.sendMessage();                                            // Отработать отсылку сообщений (внутри скрыта задержка после включения)
		active = HP.message.dnsUpdate();                                     // Обновить адреса через dns если надо, dnsUpdate() возвращает true если обновления не было
		if(active) active=HP.clMQTT.dnsUpdate();                             // Обновить адреса через dns если надо для MQTT если обновления не было то возвращает true
		if(xTaskGetTickCount() - thisTime > WEB0_OTHER_JOB_PERIOD)
		{
			thisTime = xTaskGetTickCount();                                      // Запомнить тики
			// 1. Проверка захваченного семафора сети ожидаем  3 времен NET_LOCK_WAIT_MS если мютекса не получаем то сбрасываем мютекс
			// Проверка доступности замков шин.
			//
			// Замок шины не отдаётся принудительно при неудачном захвате: его держит другая
			// задача, а принудительная выдача ломает взаимное исключение (две задачи окажутся
			// на шине одновременно). Настоящий дедлок поймает сторожевой таймер по отметкам
			// задач: задача перестанет отмечаться, контроллер перезагрузится и запишет в
			// журнал, кто именно встал. Здесь только диагностика: счётчики видны в get_sysInfo.
			// Во время заливки морды замок подолгу держит приём файла: проверку пропускаем, а не ждём до 99 с (Н-25),
			// и сетевую работу ниже (сброс чипа) не начинаем.
			if(webUploadBusy()) active = false;
			else if(SemaphoreTake(xWebThreadSemaphore, (3 * NET_LOCK_WAIT_MS / portTICK_PERIOD_MS)) == pdFALSE) {
				journal.jprintf_time("BUSY mutex xWebThread\n");
				active = false;
				Diag.num_resMutexSPI++;
			} else SemaphoreGive(xWebThreadSemaphore);

			if(SemaphoreTake(xI2CSemaphore, (3 * I2C_TIME_WAIT / portTICK_PERIOD_MS)) == pdFALSE) {
				journal.jprintf_time("BUSY mutex xI2CSemaphore\n");
				Diag.num_resMutexI2C++;
			} else SemaphoreGive(xI2CSemaphore);

			// 2. Чистка сокетов
			if(HP.time_socketRes() > 0) {
				WEB_STORE_DEBUG_INFO(3);
				checkSockStatus();                   // Почистить старые сокеты  если эта позиция включена
			}

			// 3. Сброс сетевого чипа по времени
			if((HP.get_netChipResetPeriod() > 0) && (active))                             // Сброс W5500 если включен и время подошло
			{
				WEB_STORE_DEBUG_INFO(4);
				nowTick = xTaskGetTickCount();
				if(lastNetChipResetTick == 0) lastNetChipResetTick = nowTick;      // Первая итерация не должна быть сразу
				if(nowTick - lastNetChipResetTick > HP.get_netChipResetPeriod() * 1000UL) {
					requestNetChipReset(NetworkResetCause::Timer); // Периодическая переинициализация чипа
					lastNetChipResetTick = nowTick;                         // Запомить время сброса
					active = false;
				}
			}
			// 4. Контроль связи с чипом раз в NETCHIP_TEST_S секунд (галочка net.init): регистры чипа против снимка после инициализации, см. netChipSelfTest.
			// Прежняя проверка читала бит линка PHYCFGR раз в минуту БЕЗ замка шины и не видела чип, у которого линк горит, а IP-стек мёртв.
			if((HP.get_netChipSelfTest()) && (thisTime - lastNetChipSelfTestTick >= NETCHIP_TEST_S * 1000UL) && (active))
			{
				WEB_STORE_DEBUG_INFO(5);
				lastNetChipSelfTestTick = thisTime;
				if(netChipSelfTest()) active = false;          // чип сброшен - остальные дела этого цикла отложены
			}
			// 5.Обновление времени 1 раз в сутки или по запросу (HP.timeNTP==0)
			if((HP.timeNTP == 0) || ((HP.get_updateNTP()) && (thisTime - HP.timeNTP > 60 * 60 * 24 * 1000UL) && (active))) // Обновление времени раз в день 60*60*24*1000 в тиках HP.timeNTP==0 признак принудительного обновления
			{
				WEB_STORE_DEBUG_INFO(6);
				HP.timeNTP = thisTime;
				set_time_NTP();                                                 // Обновить время
				active = false;
			}
			// 6. ping сервера если это необходимо
			if((HP.get_pingTime() > 0) && (thisTime - pingt > HP.get_pingTime() * 1000UL) && (active)) {
				WEB_STORE_DEBUG_INFO(7);
				pingt = thisTime;
				pingServer();
				active = false;
			}

			// 7. Отправка на народный мониторинг
			// Внеочередная отправка по кнопке из веб морды. Это ОТЛАДОЧНЫЙ режим - им пользуются, когда
			// показания не проходят, поэтому интервал здесь НЕ проверяется и жать кнопку можно подряд.
			// Ответственность за частоту на том, кто отлаживает: если с прошлой отправки не прошло
			// TIME_NARMON, сервер ответит INTERVAL...<5m, а за систематические злоупотребления банит прибор.
			// narmont все равно сдвигаем: иначе сразу за ручной отправкой могла бы уйти штатная, которую
			// никто не заказывал. На саму кнопку это не влияет.
			if ((HP.clMQTT.get_NarodMonUse())&&(HP.clMQTT.getTestNARMON())&&(active))
			{
				WEB_STORE_DEBUG_INFO(55);
				HP.clMQTT.clearTestNARMON();
				if(thisTime-narmont<=TIME_NARMON*1000UL) journal.jprintf_time("NarodMon test: less than %d sec since last send, expect INTERVAL error\n",TIME_NARMON);
				narmont=thisTime;
				sendNarodMon2022(true);          // с выводом пакета и ответа сервера в журнал
				active=false;
			}
			// Штатная отправка по времени. Период зависит от режима: после серии
			// неудач подряд отправка уходит на редкий NARMON_SLOW и продолжается
			// там до первой удачи - выключаться ей нельзя, см. noteNarodMonFailure.
			if ((HP.clMQTT.get_NarodMonUse())&&(thisTime-narmont>(HP.clMQTT.get_NarodMonSlow()?NARMON_SLOW:TIME_NARMON)*1000UL)&&(active))
			{
				WEB_STORE_DEBUG_INFO(55);
				// Посылка данных на народный мониторинг без использования MQTT потребовалось в декабре 2022 года.
				// Если пакет не доставлен (нет связи или нет ответа) - протокол предписывает повторить отправку,
				// когда связь восстановится. Повторяем через NARMON_RETRY, но не чаще: иначе прибор попадет в бан.
				// В редком режиме торопиться некуда: связи нет уже давно, и учащать нечем -
				// ждём полный NARMON_SLOW, как при удачной отправке.
				if(sendNarodMon2022(false) || HP.clMQTT.get_NarodMonSlow()) narmont=thisTime;
				else narmont=thisTime-(TIME_NARMON-NARMON_RETRY)*1000UL;
				active=false;
			}  // if ((HP.clMQTT.get_NarodMonUse()))

			// 8. Отправка на MQTT сервер
			if ((HP.clMQTT.get_MqttUse())&&(thisTime-mqttt>HP.clMQTT.get_ttime()*1000UL)&&(active))// если нужно & время отправки пришло
			{
				WEB_STORE_DEBUG_INFO(56);
				mqttt=thisTime;
				const auto result = HP.clMQTT.get_TSUse() ? sendThingSpeak() : sendMQTT();
				HP.clMQTT.finishCycle(result);
				active=false;
			}
			taskYIELD();
		} // if (xTaskGetTickCount()-thisTime>10000)

	} //for
	vTaskDelete( NULL);
}

static_assert(WDT_Web2 == WDT_Web1 + 1 && WDT_Web3 == WDT_Web1 + 2,
              "Слоты watchdog должны идти в порядке веб-потоков");

// Принимает номер веб-потока 1–3, переданный как значение параметра FreeRTOS.
// Постоянно обслуживает HTTP в своём потоке и отмечает соответствующий слот watchdog.
void vWebWorker(void *arg)
{
	const uint8_t thread = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(arg));
	for(;;) {
		Watchdog_Beat(WDT_Web1 + thread - 1);
		web_server(thread);
		vTaskDelay(TIME_WEB_SERVER / portTICK_PERIOD_MS);
	}
}
