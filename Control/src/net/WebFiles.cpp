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

#include "WebShared.h"    // Socket[], генерируемые файлы
#include "../core/HeatPump.h"     // HP - всё содержимое выгрузок
#include "Network.h"      // sendPrintfRTOS, sendConstRTOS
#include "../util/Util.h"         // _itoa, ftoa, dptoa

// BEGIN GENERATED NO-SD PAGE
// Встроенная аварийная веб-морда хранится во Flash и выдаётся при недоступности
// внешних носителей или при коротком нажатии KEY1 во время включения.
// Источник Web-min/index.html. Блок обновляет tools/mk_min_web.py pack.
const char index_noSD[] =
"<!DOCTYPE html>\n<html lang=\"ru\">\n<head>\n<meta charset=\"utf-8\">\n<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n<title>Аварийный режим. Народный контроллер ТН</title>\n<!--\n  Встроен"
"ная (аварийная) веб-морда. Лежит в прошивке, отдаётся когда морду не\n  удалось взять ни с SD карты, ни с SPI флеша, а также по короткому нажатию KEY1\n  при включении.\n\n  ПРАВИТЬ ЗДЕСЬ, а не в Control/"
"src/net/WebFiles.cpp: блок страницы собирается из этого\n  файла командой tools/mk_min_web.py pack, соответствие проверяет tools/ci.sh.\n\n  Страница обязана быть самодостаточной: в аварии носитель слома"
"н, поэтому\n  никаких внешних css, js и картинок - только один документ. Поэтому же здесь\n  нет ни jQuery, ни Highcharts: графики рисуются своим svg в десяток строк.\n\n  Работает с новым API (/api, прот"
"окол tools/api/spec.md). Клиентское ядро api.*\n  между маркерами API-CORE не пишется руками: tools/mk_min_web.py вставляет его\n  из Main/scripts.js при сборке, так что у полной и аварийной морды один "
"клиент.\n  Заливка файлов морды (POST, заголовок Title:) вне API и от него не зависит.\n  Авторизации в странице нет: режим включается физически (KEY1), в safeNetwork\n  пароль не спрашивается совсем, а "
"пароли сети видны - так доступ восстанавливают,\n  когда пароль забыт.\n-->\n<style>\n*{box-sizing:border-box}\nbody{margin:0;padding:8px;font:14px/1.45 Arial,Helvetica,sans-serif;color:#222;min-height:100"
"vh;\nbackground:linear-gradient(to bottom,#57819e 0,#a6bec8 38%,#d7cdb1 90%,#b0a196 100%);background-attachment:fixed}\nh1{margin:2px 4px 10px;font-size:19px;color:#fff;text-shadow:0 1px 2px rgba(0,0,0,"
".4)}\nh1 span{font-size:13px;font-weight:normal}\nh2{margin:0 0 6px;font-size:15px;padding-bottom:4px;border-bottom:1px solid rgba(0,0,0,.15)}\n.g{display:grid;grid-template-columns:repeat(auto-fit,minma"
"x(300px,1fr));gap:8px}\nsection{background:rgba(255,255,255,.72);border-radius:6px;padding:8px 10px}\n.r{display:flex;flex-wrap:wrap;justify-content:space-between;align-items:center;gap:6px;min-height:1"
".9em}\n.r>i{font-style:normal;color:#555}\n.r>b{text-align:right}\n.big{font-size:17px}\nhr{border:0;border-top:1px solid rgba(0,0,0,.15);margin:7px 0}\nbutton,input,select,a.b{font:inherit}\nbutton,a.b{dis"
"play:inline-block;padding:4px 9px;margin:1px 0;border:1px solid rgba(0,0,0,.25);border-radius:4px;\nbackground:#fff;color:#222;cursor:pointer;text-decoration:none}\nbutton:hover,a.b:hover{background:#ee"
"f3f7}\nbutton.d{background:#f8e3e3}\ninput[type=text]{width:140px;padding:2px 4px}\ninput[type=file]{max-width:100%}\n.e{color:#a00}\n.ok{color:#070}\n#m{position:sticky;top:0;z-index:9;margin:0 4px 8px;pad"
"ding:6px 9px;border-radius:5px;background:#fff;\nborder-left:4px solid #57819e;display:none}\n.note{font-size:12px;color:#444;font-style:italic}\n#m{white-space:pre-line}\nsvg{width:100%;height:auto;displ"
"ay:block}\n</style>\n</head>\n<body>\n<h1>Народный контроллер ТН <span id=\"hdr\">&mdash; аварийный веб-интерфейс</span></h1>\n<div id=\"m\"></div>\n<div class=\"g\">\n\n<section>\n<h2>Тепловой насос</h2>\n<div class"
"=\"r\"><i>Режим работы</i><b class=\"big\" data-k=\"state.mode\">-</b></div>\n<div class=\"r\"><i>Компрессор</i><b data-k=\"state.work\">-</b></div>\n<div class=\"r\"><i>Код ошибки</i><b data-k=\"state.errcode\">-</b"
"></div>\n<div class=\"r\"><i>Последняя ошибка</i><b class=\"e\" data-k=\"state.error\">-</b></div>\n<div class=\"r\"><i>Код предупреждения</i><b data-k=\"state.warning\">-</b></div>\n<div class=\"r\"><i>Последнее пр"
"едупреждение</i><b data-k=\"state.warning_text\">-</b></div>\n<div class=\"r\"><i>Наработка</i><b data-k=\"state.uptime\">-</b></div>\n<hr>\n<div class=\"r\"><button onclick=\"act('power.on','Пуск теплового насос"
"а?')\">Пуск</button>\n<button class=\"d\" onclick=\"act('power.off','Останов теплового насоса?')\">Стоп</button></div>\n<hr>\n<div id=\"t\"></div>\n</section>\n\n<section>\n<h2>Графики из памяти</h2>\n<div class=\"r\""
"><select id=\"c0\" onchange=\"chart(0)\"></select><b id=\"v0\"></b></div>\n<div id=\"g0\"></div>\n<div class=\"r\"><select id=\"c1\" onchange=\"chart(1)\"></select><b id=\"v1\"></b></div>\n<div id=\"g1\"></div>\n<div class"
"=\"r\"><button onclick=\"chart(0);chart(1)\">Обновить</button>\n<a class=\"b\" href=\"/chart.csv\" download>Скачать все, csv</a></div>\n</section>\n\n<section>\n<h2>Контроллер</h2>\n<div class=\"r\"><i>Версия ПО</i><"
"b data-k=\"ver.fw\">-</b></div>\n<div class=\"r\"><i>Конфигурация</i><b data-k=\"ver.config\">-</b></div>\n<div class=\"r\"><i>Свободно ОЗУ</i><b data-k=\"sys.free_ram\">-</b></div>\n<div class=\"r\"><i>Загрузка ЦП<"
"/i><b data-k=\"state.cpu\">-</b></div>\n<div class=\"r\"><i>Причина перезагрузки</i><b data-k=\"state.reset_cause\">-</b></div>\n<div class=\"r\"><i>Источник морды</i><b data-k=\"ver.web_src\">-</b></div>\n<div cl"
"ass=\"r\"><i>Режим safeNetwork</i><b id=\"safe\">-</b></div>\n<hr>\n<div class=\"r\"><button class=\"d\" onclick=\"act('reset.controller','Перезагрузить контроллер?')\">Сброс контроллера</button></div>\n<div class"
"=\"note\">Перед сбросом контроллер штатно останавливает ТН: гасит компрессор,\nдаёт насосам доработать и сохраняет счётчики и статистику. При выключенном ТН это\nоколо десяти секунд, при работающем - до м"
"инуты.</div>\n</section>\n\n<section>\n<h2>Журнал и состояние</h2>\n<div class=\"r\"><i>Системный журнал</i><a class=\"b\" href=\"/journal.txt\" download>Скачать</a></div>\n<div class=\"r\"><i>Текущее состояние</i>"
"<a class=\"b\" href=\"/state.txt\" download>Скачать</a></div>\n<div class=\"r\"><i>Настройки, текстом</i><a class=\"b\" href=\"/settings.txt\" download>Скачать</a></div>\n<hr>\n<div class=\"note\">Журнал - первое, ч"
"то нужно сохранить до любых действий: в нём\nнаписано, почему контроллер оказался в аварийном режиме.</div>\n</section>\n\n<section>\n<h2>Настройки</h2>\n<div class=\"r\"><i>Копия настроек, двоичная</i><a cla"
"ss=\"b\" href=\"/settings.bin\" download>Скачать</a></div>\n<div class=\"r\"><i>Вся память I2C</i><a class=\"b\" href=\"/settings_eeprom.bin\" download>Скачать</a></div>\n<hr>\n<div class=\"r\"><i>Восстановить из фа"
"йла</i><input type=\"file\" id=\"fs\"></div>\n<div class=\"r\"><button class=\"d\" onclick=\"restore()\">Восстановить настройки</button></div>\n<hr>\n<div class=\"r\"><button onclick=\"save()\">Записать настройки в па"
"мять</button></div>\n<div class=\"note\">Восстановление из файла пишет настройки, профили и расписание.\nПосле него сделайте сброс контроллера.</div>\n</section>\n\n<section>\n<h2>Сеть</h2>\n<div class=\"r\"><i>"
"DHCP</i><b><input type=\"checkbox\" data-k=\"net.dhcp\"></b></div>\n<div class=\"r\"><i>Адрес</i><b><input type=\"text\" data-k=\"net.ip\"></b></div>\n<div class=\"r\"><i>Маска</i><b><input type=\"text\" data-k=\"net."
"subnet\"></b></div>\n<div class=\"r\"><i>Шлюз</i><b><input type=\"text\" data-k=\"net.gateway\"></b></div>\n<div class=\"r\"><i>DNS</i><b><input type=\"text\" data-k=\"net.dns\"></b></div>\n<div class=\"r\"><i>Порт</i>"
"<b><input type=\"text\" data-k=\"net.port\" style=\"width:70px\"></b></div>\n<div class=\"r\"><i>MAC</i><b data-k=\"net.mac\">-</b></div>\n<div class=\"r\"><button onclick=\"netsave()\">Применить</button>\n<button onc"
"lick=\"save()\">Записать в память</button></div>\n<hr>\n<div class=\"r\"><i>Проверка паролей</i><b><input type=\"checkbox\" data-k=\"net.pass\"></b></div>\n<div class=\"r\"><i>Пароль пользователя</i><b><input type"
"=\"text\" data-k=\"net.passuser\" autocomplete=\"off\"></b></div>\n<div class=\"r\"><i>Пароль администратора</i><b><input type=\"text\" data-k=\"net.passadmin\" autocomplete=\"off\"></b></div>\n<div class=\"r\"><button"
" class=\"d\" onclick=\"nopass()\">Отключить пароли</button></div>\n<div class=\"note\">Новый адрес и пароли заработают после записи в память и сброса контроллера.\nПароли показаны открыто: в этом режиме стран"
"ица нужна, чтобы вернуть доступ, если пароль забыт.</div>\n</section>\n\n<section>\n<h2>Веб-интерфейс</h2>\n<div class=\"r\"><i>Грузить морду с</i><b><select id=\"ws\" onchange=\"setws(this.value)\">\n<option val"
"ue=\"1\">SPI Flash</option><option value=\"0\">SD карты</option></select></b></div>\n<div class=\"note\">Выбор действует до перезагрузки. Чтобы он сохранился, нажмите\n\"Записать настройки в память\" в карточке"
" \"Настройки\".</div>\n<hr>\n<div class=\"r\"><i>Файлы морды</i><input type=\"file\" id=\"fw\" multiple></div>\n<div class=\"r\"><button class=\"d\" onclick=\"upweb('SPI_FLASH')\">Записать в SPI Flash</button></div>\n<"
"div class=\"r\"><button onclick=\"upweb('SD_CARD')\">Записать на SD карту</button></div>\n<div class=\"note\">Запись в SPI Flash стирает весь диск целиком - выбирайте сразу\nвсе файлы морды. На SD карту файлы"
" пишутся поверх существующих.<br>\nНе закрывайте страницу до сообщения об окончании.</div>\n</section>\n\n</div>\n<script>\nvar urlupdate=5000;\n/*API-CORE*/\n// ----------------------------------------------"
"-----------------------------------------------\n// Клиент нового API контроллера (/api/...). Протокол - tools/api/spec.md.\n// Блок самодостаточен: tools/mk_min_web.py берёт его между маркерами API-COR"
"E и вставляет в\n// аварийную страницу (вариант C). Зависит только от urlcontrol, urlupdate, NeedLogin/LPString\n// (есть ниже в scripts.js, в аварийной странице их нет - там и авторизации нет) и необяз"
"ательных\n// shLinkState(ok), shLogin(). Значения в страницу вставлять через textContent / value.\n// ---------------------------------------------------------------------------------------------\nvar AP"
"I_PROTO = 4;                   // версия протокола, с которой работает эта морда\nvar api = {\n\ttimeout: 3500,                     // не короче серверного ожидания мьютекса (3000 мс), иначе повторы на з"
"анятый контроллер\n\tver: null,                         // ответ /api/ver после api.init\n\tmeta: {},                          // группа -> описание полей\n\tpollers: [], pollTimer: null, pollBusy: 0, pollA"
"gain: 0,\n\tmetaWait: {}, verWait: null          // запросы meta и ver в пути: очереди ожидающих\n};\n\n// Текст числа так, как он пришёл от контроллера: api.raw['heat.temp1'] = '20.5', api.raw['fc.max'] ="
" '110.00'. Прежнее значение (if.) для\n// вычисляемых ключей прошивка сверяет по ТЕКСТУ своего ответа, а JSON.parse теряет запись числа (110.00 -> 110, «0.5» и «0.500» одно и то же),\n// поэтому формат "
"нельзя угадать по числу и по meta.dec: у fc.* нули на конце есть, у eev.kp/ki/kd нет.\napi.raw = {};\napi.rawOf = function(text, d) {\n\tfor(var k in d) if(typeof d[k] == 'number') {\n\t\tvar m = new RegExp("
"'\"' + k.replace(/[.*+?^${}()|[\\]\\\\]/g, '\\\\$&') + '\":(-?[0-9][0-9.eE+-]*)').exec(text);\n\t\tif(m && Number(m[1]) === d[k]) api.raw[k] = m[1];\n\t}\n};\n\n// Очередь и повтор запросов к контроллеру. У контролл"
"ера мало веб-сокетов (4-7), а браузер открывает до 6 соединений: лишнее получает отказ (Connection refused)\n// и без повтора остаётся ошибкой. api.limit - сколько запросов в пути одновременно (0 - без"
" очереди); api.autoLimit() выставляет его по числу веб-сокетов\n// контроллера (sys.web_socks - 2, при 7 и больше очередь выключена). Обрыв и отказ соединения (onerror) повторяются с паузами api.retrie"
"s, мс: запрос до\n// контроллера мог не дойти либо ответ мог оборваться. Таймаут не повторяется - контроллер занят. Повтор: чтения (get, meta, ver) и запись set, где каждый ключ защищён if.<ключ>\n// (с"
"равнение с прежним значением), действия do не повторяются. api.stat - сколько повторов и неудач, видно в консоли.\napi.retries = [150, 300, 600];\napi.limit = 0;\napi.queue = []; api.inflight = 0;\napi.st"
"at = {retry: 0, fail: 0, queued: 0};\n\n// Запрос it: {url, tmo, hi (вне очереди вперёд), retry, cb(r, net)}; r - XMLHttpRequest, net - обрыв или таймаут\napi.req = function(it) { it.n = 0; api.enter(it)"
"; };\napi.enter = function(it) {\n\tif(api.limit > 0 && api.inflight >= api.limit) {\n\t\tapi.stat.queued++;\n\t\tif(it.hi) {\n\t\t\tvar pos = 0;\n\t\t\twhile(pos < api.queue.length && api.queue[pos].hi) pos++;\n\t\t\tapi"
".queue.splice(pos, 0, it);   // действия впереди чтений, между собой в порядке отправки\n\t\t} else api.queue.push(it);\n\t\treturn;\n\t}\n\tapi.run(it);\n};\napi.pump = function() { while(api.queue.length && (ap"
"i.limit <= 0 || api.inflight < api.limit)) api.run(api.queue.shift()); };\napi.run = function(it) {\n\tvar r = new XMLHttpRequest(), fin = false;\n\tapi.inflight++;\n\tfunction end(net, tmo) {\n\t\tif(fin) retu"
"rn;\n\t\tfin = true; api.inflight--;\n\t\ttry {\n\t\t\tif(net && !tmo && it.retry && it.n < api.retries.length) {\n\t\t\t\tvar d = api.retries[it.n++] * (0.8 + Math.random() * 0.4);\t\t// разброс, чтобы вкладки не пов"
"торяли в такт\n\t\t\t\tapi.stat.retry++;\n\t\t\t\tit.hi = true;\n\t\t\t\tsetTimeout(function() { api.enter(it); }, d);\n\t\t\t} else {\n\t\t\t\tif(net) api.stat.fail++;\n\t\t\t\tit.cb(r, net);\n\t\t\t}\n\t\t} finally { api.pump(); }\n\t}\n"
"\tr.open('GET', it.url, true);\n\tr.timeout = it.tmo;\n\tr.onload = function() { end(false, false); };\n\tr.onerror = function() { end(true, false); };\n\tr.ontimeout = function() { end(true, true); };\n\tr.send"
"(null);\n};\n// Можно ли повторить запрос после обрыва: чтения всегда, запись только если каждый ключ защищён if.<ключ>, действия никогда\napi.retryOk = function(verb, query) {\n\tif(verb == 'get' || verb "
"== 'meta' || verb == 'ver') return true;\n\tif(verb != 'set') return false;\n\tvar names = {}, guard = {}, n = 0;\n\tquery.split('&').forEach(function(p) {\n\t\tvar k = p.split('=')[0];\n\t\tif(k.indexOf('if.') ="
"= 0) guard[k.substr(3)] = 1; else if(k) names[k] = 1;\n\t});\n\tfor(var k in names) { n++; if(!guard[k]) return false; }\n\treturn n > 0;\n};\n// Лимит запросов по числу веб-сокетов контроллера; ручное значен"
"ие localStorage 'apiLimit' (0 - выключено) сильнее\napi.autoLimit = function() {\n\tvar o = null;\n\ttry { o = localStorage.getItem('apiLimit'); } catch(e) {}\n\tif(o !== null && o !== '' && !isNaN(+o)) { ap"
"i.limit = +o; api.pump(); return; }\n\tapi.call('get', 'k=sys.web_socks', function(j) {\n\t\tvar n = j && j.d ? +j.d['sys.web_socks'] : 0;\n\t\tif(n > 0) { api.limit = n >= 7 ? 0 : Math.max(1, n - 2); api.pum"
"p(); }\n\t});\n};\n// Файл с контроллера по тому же пути (очередь и повтор те же): cb(текст, код); код 0 - нет связи\napi.fetchText = function(path, tmo, cb) {\n\tapi.req({url: (typeof urlcontrol == 'string'"
" ? urlcontrol : '') + '/' + path, tmo: tmo, retry: true, cb: function(r, net) {\n\t\tif(net) cb(null, 0); else cb(r.responseText, r.status);\n\t}});\n};\n\n// Один запрос. cb(json, err): err = {code, net}, js"
"on - разобранное тело. Ошибки по ключам внутри json.e.\napi.call = function(verb, query, cb, tmo) {\n\tvar auth = (typeof NeedLogin != 'undefined' && NeedLogin == 2) ? '&&' + LPString : '';\n\tapi.req({\n\t\t"
"url: (typeof urlcontrol == 'string' ? urlcontrol : '') + '/api/' + verb + (query ? '?' + query : '') + auth,\n\t\ttmo: tmo || api.timeout, hi: verb == 'set' || verb == 'do', retry: api.retryOk(verb, quer"
"y || ''),\n\t\tcb: function(r, net) {\n\t\t\tvar j = null;\n\t\t\tif(net) { if(window.shLinkState) shLinkState(false); cb(null, {code: 0, net: true}); return; }\n\t\t\tif(window.shLinkState) shLinkState(true);\n\t\t\tif"
"(r.status == 401) { if(window.shLogin) shLogin(); cb(null, {code: 401}); return; }\n\t\t\ttry { j = JSON.parse(r.responseText); } catch(e) {}\n\t\t\tif(j && j.d && (verb == 'get' || verb == 'set')) api.rawOf("
"r.responseText, j.d);\n\t\t\tif(r.status != 200 || j === null) cb(null, {code: r.status});\n\t\t\telse cb(j, null);\n\t\t}\n\t});\n};\n\n// Значение в строку запроса: булево - 1/0, пустое - пустая строка\napi.enc = fu"
"nction(v) { return encodeURIComponent(v === true ? 1 : v === false ? 0 : v == null ? '' : v); };\n\n// Чтение: o.k - массив ключей, o.g - группа (необязательно), o.a - атрибуты группы устройств.\n// Длин"
"ный список режется на запросы по 40 ключей / 1200 знаков. cb(d, e, err): значения тех пачек, что пришли, приходят и при сбое другой\n// (err - последний сбой). Ответ «не поместилось» (прошивка: e[\"*\"] "
"= too_big, весь ответ; e[ключ] = too_big, один ключ) не теряется:\n// пачка делится пополам, а ключ из пачки повторяется один; когда делить уже нечего, ошибка остаётся в e.\napi.get = function(o, cb) {\n"
"\tvar parts = [], cur = [], len = 0, D = {}, E = {}, fail = null, left = 0;\n\t(o.k || []).forEach(function(k) {\n\t\tif(cur.length && (cur.length >= 40 || len + k.length > 1200)) { parts.push(cur); cur = ["
"]; len = 0; }\n\t\tcur.push(k); len += k.length + 1;\n\t});\n\tif(cur.length) parts.push(cur);\n\tif(o.g && !parts.length) parts.push([]);\n\tif(!parts.length) { cb(D, E, null); return; }\n\tfunction run(ks, withG"
") {\t\t// withG - пачка несёт группу (g, a): только первая\n\t\tvar q = (ks.length ? 'k=' + ks.join(',') : '') + (withG ? (ks.length ? '&' : '') + 'g=' + o.g + (o.a ? '&a=' + o.a : '') : '');\n\t\tleft++;\n\t\ta"
"pi.call('get', q, function(j, err) {\n\t\t\tvar x, big = [];\n\t\t\tif(err) fail = err;\n\t\t\telse if(j.e && j.e['*'] == 'too_big' && ks.length > 1) {\n\t\t\t\tvar h = ks.length >> 1;\n\t\t\t\trun(ks.slice(0, h), withG); "
"run(ks.slice(h), false);\n\t\t\t} else {\n\t\t\t\tfor(x in j.d) D[x] = j.d[x];\n\t\t\t\tfor(x in j.e) { if(j.e[x] == 'too_big' && x != '*' && ks.length > 1) big.push(x); else E[x] = j.e[x]; }\n\t\t\t\tbig.forEach(functi"
"on(k) { run([k], false); });\n\t\t\t}\n\t\t\tif(--left == 0) cb(D, E, fail);\n\t\t});\n\t}\n\tparts.forEach(function(ks, i) { run(ks, !!o.g && i == 0); });\n};\n\n// Запись: pairs - {ключ: значение}, olds - {ключ: ожид"
"аемое прежнее значение} (E3: при расхождении ключ даст conflict).\n// Пачки по 20 пар / 1200 знаков уходят по очереди. cb(d, e, err): d - значения, прочитанные ПОСЛЕ записи.\napi.set = function(pairs, c"
"b, olds) {\n\tvar groups = [], cur = [], len = 0, D = {}, E = {}, fail = null;\n\tObject.keys(pairs).forEach(function(k) {\n\t\tvar s = k + '=' + api.enc(pairs[k]) + (olds && olds[k] !== undefined ? '&if.' +"
" k + '=' + api.enc(olds[k]) : '');\n\t\tif(cur.length && (cur.length >= 20 || len + s.length > 1200)) { groups.push(cur); cur = []; len = 0; }\n\t\tcur.push(s); len += s.length + 1;\n\t});\n\tif(cur.length) gro"
"ups.push(cur);\n\t(function next() {\n\t\tvar g = groups.shift();\n\t\tif(!g) { cb(D, E, fail); return; }\n\t\tapi.call('set', g.join('&'), function(j, err) {\n\t\t\tif(err) { fail = err; Object.keys(pairs).forEach("
"function(k) { if(!(k in D) && !(k in E)) E[k] = 'net'; }); groups = []; }\n\t\t\telse { var x; for(x in j.d) D[x] = j.d[x]; for(x in j.e) E[x] = j.e[x]; }\n\t\t\tnext();\n\t\t});\n\t})();\n};\n\n// Действие: cb(резул"
"ьтат, код ошибки или '', err)\napi['do'] = function(action, cb, p, tmo) {\t\t// tmo - свой тайм-аут для долгих действий (скан шины OneWire до 9 с)\n\tapi.call('do', 'a=' + action + (p !== undefined ? '&p='"
" + api.enc(p) : ''), function(j, err) {\n\t\tif(err) { cb(null, 'net', err); return; }\n\t\tcb(j.d[action], j.e[action] || '', null);\n\t}, tmo);\n};\n\n// Описание полей группы: api.meta[g] = {sch, m: {ключ: {t"
", dec, min, max, o, na, w}}, devs}\napi.metaOf = function(g, cb) {\n\tif(api.meta[g]) { cb(api.meta[g]); return; }\n\tvar ck = null;\n\ttry { if(api.ver) ck = sessionStorage.getItem('am.' + g + '.' + api.ver"
".sch); } catch(e) {}\n\tif(ck) { try { api.meta[g] = JSON.parse(ck); cb(api.meta[g]); return; } catch(e) {} }\n\tvar w = api.metaWait[g];\t\t// запрос уже в пути - не повторяем, ждём его ответа\n\tif(w) { w.p"
"ush(cb); return; }\n\tw = api.metaWait[g] = [cb];\n\tapi.call('meta', 'g=' + g, function(j, err) {\n\t\tdelete api.metaWait[g];\n\t\tif(j) {\n\t\t\tapi.meta[g] = j;\n\t\t\ttry { if(api.ver) sessionStorage.setItem('am.'"
" + g + '.' + api.ver.sch, JSON.stringify(j)); } catch(e) {}\n\t\t}\n\t\tw.forEach(function(f) { f(j); });\n\t});\n};\n\n// Проверка версии протокола и состава сборки. cb(ver). При несовпадении версии - сообщение"
" вместо тихих сбоев.\napi.init = function(cb) {\n\tif(api.ver) { cb(api.ver); return; }\n\tif(api.verWait) { api.verWait.push(cb); return; }\t\t// запрос в пути: шапка, страница и stLoadK зовут init почти од"
"новременно\n\tvar w = api.verWait = [cb];\n\tapi.call('ver', '', function(j, err) {\n\t\tapi.verWait = null;\n\t\tif(j) {\n\t\t\tapi.ver = j;\n\t\t\tapi.autoLimit();\n\t\t\tif(j.proto != API_PROTO) {\n\t\t\t\tvar m = 'Версия пр"
"отокола контроллера (' + j.proto + ') не совпадает с версией морды (' + API_PROTO + '): ' +\n\t\t\t\t\t(j.proto > API_PROTO ? 'обновите файлы веб-морды.' : 'обновите прошивку контроллера.');\n\t\t\t\tif(window.s"
"tToast) stToast(m, true); else alert(m);\n\t\t\t}\n\t\t}\n\t\tw.forEach(function(f) { f(j || null); });\n\t});\n};\n\n// Опрос: единый таймер на страницу. spec.k - ключи, cb(d, e) получает значения своих ключей.\n// "
"Один запрос за тик (ключи всех подписчиков), скрытая вкладка не опрашивает и обновляется сразу при возвращении.\napi.poll = function(spec, cb) {\n\tapi.pollers.push({k: spec.k || [], cb: cb});\n\tif(api.po"
"llBusy) api.pollAgain = 1; else api.pollTick();\n};\napi.pollTick = function() {\n\tclearTimeout(api.pollTimer);\n\tapi.pollTimer = setTimeout(api.pollTick, urlupdate);\n\tif(document.hidden || api.pollBusy |"
"| !api.pollers.length) return;\n\tvar seen = {}, keys = [];\n\tapi.pollers.forEach(function(p) { p.k.forEach(function(k) { if(!seen[k]) { seen[k] = 1; keys.push(k); } }); });\n\tapi.pollBusy = 1;\n\tapi.get({"
"k: keys}, function(D, E, err) {\n\t\tapi.pollBusy = 0;\n\t\tif(!err || Object.keys(D).length) api.pollers.forEach(function(p) {\t\t// сбой одной пачки не отбрасывает значения остальных (шапка, страница)\n\t\t\tva"
"r d = {}, e = {};\n\t\t\tp.k.forEach(function(k) { if(k in D) d[k] = D[k]; if(k in E) e[k] = E[k]; });\n\t\t\ttry { p.cb(d, e); } catch(x) { if(window.console) console.error(x); }\t\t// сбой одной страницы не д"
"олжен обрывать шапку и остальных\n\t\t});\n\t\tif(api.pollAgain) { api.pollAgain = 0; api.pollTick(); }\n\t});\n};\ndocument.addEventListener('visibilitychange', function() { if(!document.hidden && api.pollers."
"length) api.pollTick(); });\n/*END API-CORE*/\n</script>\n<script>\nvar E=function(i){return document.getElementById(i)},T=60,CH=[0,0],TS=[];\nvar ERR={conflict:\"значение изменилось\",range:\"вне допустимых "
"границ\",bad_value:\"неверное значение\",forbidden:\"нет прав\",\nbusy:\"недоступно: ТН работает\",na:\"недоступно в этой сборке\",unknown:\"неизвестный параметр\",too_big:\"слишком длинное значение\",\nfail:\"контро"
"ллер не смог выполнить\",net:\"нет связи\"};\nvar FMT={\"state.work\":function(v){return v?\"включён\":\"остановлен\"}};\n\n// Сообщения - только текстом, строки через перевод строки (#m{white-space:pre-line})\nfu"
"nction say(s,bad){var e=E(\"m\");e.textContent=s;e.style.borderLeftColor=bad?\"#a00\":\"#57819e\";e.style.display=\"block\"}\nfunction lost(){say(\"Контроллер не отвечает\",1)}\n\n// Значения в элементы с data-k: "
"поля ввода получают value, остальные textContent; null и ошибка - прочерк\nfunction fill(d,e){var k,a,i,v,f;\nfor(k in d){v=d[k];a=document.querySelectorAll('[data-k=\"'+k+'\"]');\nfor(i=0;i<a.length;i++){"
"if(a[i].tagName==\"INPUT\"){if(a[i].type==\"checkbox\")a[i].defaultChecked=a[i].checked=v===true;else a[i].defaultValue=a[i].value=v===null?\"\":v}\nelse a[i].textContent=v===null?\"-\":FMT[k]?FMT[k](v):v}}\nfo"
"r(k in e||{}){a=document.querySelectorAll('[data-k=\"'+k+'\"]');for(i=0;i<a.length;i++)if(a[i].tagName!=\"INPUT\")a[i].textContent=\"-\"}}\n\n// Действие: подтверждение, затем api.do; cb(результат) после успе"
"ха\nfunction act(a,ask,cb){if(ask&&!confirm(ask))return;\napi[\"do\"](a,function(v,e,err){if(err||e)say(\"Не выполнено: \"+(ERR[e]||e||\"нет связи\"),1);else{say(\"Выполнено\");if(cb)cb(v)}})}\n\n// Запись настро"
"ек в память: save.all отдаёт число записанных байт, при отказе - ошибку\nfunction save(){if(!confirm(\"Записать текущие настройки в память контроллера?\"))return;\napi[\"do\"](\"save.all\",function(v,e,err){s"
"ay(!err&&!e&&v>=0?\"Настройки записаны в память\":\"Ошибка записи настроек\"+(e?\": \"+(ERR[e]||e):\"\"),err||e||!(v>=0))})}\n\n// Датчики: набор зависит от конфигурации, поэтому список и подписи берём один раз"
" (g=temp, атрибуты value и note)\nfunction sensors(){api.get({g:\"temp\",a:\"value,note\"},function(d,e,err){var k,m,h=\"\";\nif(err)return;\nfor(k in d)if((m=/^temp\\.(.+)\\.value$/.exec(k))&&TS.length<12)TS.pu"
"sh(m[1]);\nfor(k=0;k<TS.length;k++){h+='<div class=\"r\"><i></i><b data-k=\"temp.'+TS[k]+'.value\">-</b></div>'}\nE(\"t\").innerHTML=h;\nvar r=E(\"t\").children;\nfor(k=0;k<TS.length;k++)r[k].firstChild.textConte"
"nt=d[\"temp.\"+TS[k]+\".note\"]||TS[k];\nfill(d,e);poll()})}\n\nfunction poll(){var c=[\"state.mode\",\"state.work\",\"state.errcode\",\"state.error\",\"state.warning\",\"state.warning_text\",\"state.uptime\",\"state.cpu\","
"\"sys.free_ram\"],i;\nfor(i=0;i<TS.length;i++)c.push(\"temp.\"+TS[i]+\".value\");\napi.poll({k:c},fill)}\n\n// Графики: ключ chart.list (названия), точки - /api/chart?id=<номер с 0>. Рисуем своим svg.\nfunction "
"charts(){api.get({k:[\"chart.list\",\"ohp.time_chart\"]},function(d,e,err){\nif(err)return;T=parseInt(d[\"ohp.time_chart\"])||60;\nvar l=d[\"chart.list\"]||[],h='<option value=\"\">---</option>',i;\nfor(i=0;i<l.le"
"ngth;i++){var o=document.createElement(\"option\");o.value=i;o.textContent=l[i];h+=o.outerHTML}\nE(\"c0\").innerHTML=h;E(\"c1\").innerHTML=h;\nif(l.length>1){E(\"c0\").value=0;E(\"c1\").value=1}\nchart(0);chart(1)"
"})}\n\nfunction chart(k){var n=E(\"c\"+k).value;CH[k]=n;\nif(n===\"\"){E(\"g\"+k).innerHTML=\"\";E(\"v\"+k).textContent=\"\";return}\napi.call(\"chart\",\"id=\"+n,function(j,err){var v=[],a=(j&&j.d)||[],i;\nfor(i=0;i<a.le"
"ngth;i++)if(typeof a[i]==\"number\")v.push(a[i]);\nE(\"v\"+k).textContent=v.length?v[v.length-1]:\"\";E(\"g\"+k).innerHTML=draw(v)})}\n\nfunction draw(v){var W=320,H=100,L=30,B=14,n=v.length,i,mn,mx,p=\"\";\nif(!n)"
"return '<svg viewBox=\"0 0 320 40\"><text x=\"4\" y=\"24\" font-size=\"12\" fill=\"#666\">нет данных</text></svg>';\nmn=mx=v[0];for(i=1;i<n;i++){if(v[i]<mn)mn=v[i];if(v[i]>mx)mx=v[i]}\nif(mx-mn<.01){mx+=.5;mn-=.5"
"}\nfor(i=0;i<n;i++)p+=(L+(W-L-4)*(n<2?0:i/(n-1))).toFixed(1)+\",\"+\n((H-B)-(H-B-6)*(v[i]-mn)/(mx-mn)).toFixed(1)+\" \";\nvar g=\"\",y,j;\nfor(j=0;j<3;j++){y=6+(H-B-6)*j/2;g+='<line x1=\"'+L+'\" y1=\"'+y+'\" x2=\"'+"
"(W-4)+'\" y2=\"'+y+\n'\" stroke=\"#000\" stroke-opacity=\".12\"/><text x=\"'+(L-3)+'\" y=\"'+(y+4)+\n'\" font-size=\"9\" fill=\"#555\" text-anchor=\"end\">'+(mx-(mx-mn)*j/2).toFixed(1)+\"</text>\"}\nreturn '<svg viewBox=\"0"
" 0 '+W+\" \"+(H+3)+'\">'+g+'<polyline fill=\"none\" stroke=\"#1b5e8c\" stroke-width=\"1.6\" points=\"'+p+\n'\"/><text x=\"'+L+'\" y=\"'+H+'\" font-size=\"9\" fill=\"#555\">-'+Math.round((n-1)*T/60)+\n' мин</text><text x=\""
"'+(W-4)+'\" y=\"'+H+'\" font-size=\"9\" fill=\"#555\" text-anchor=\"end\">сейчас</text></svg>'}\n\n// Сеть и пароли: поля с data-k=\"net.*\". Границы и длины - из meta группы net\nfunction netload(){var els=documen"
"t.querySelectorAll(\"input[data-k^='net.']\"),ks=[\"net.mac\"],i;\nfor(i=0;i<els.length;i++)ks.push(els[i].getAttribute(\"data-k\"));\napi.get({k:ks},function(d,e,err){if(err){lost();return}fill(d,e)});\napi.g"
"et({k:[\"ohp.wspif\"]},function(d){if(d[\"ohp.wspif\"]!=null)E(\"ws\").value=d[\"ohp.wspif\"]?1:0});\napi.metaOf(\"net\",function(m){if(!m)return;\nfor(i=0;i<els.length;i++){var f=m.m[els[i].getAttribute(\"data-k\""
")];if(!f)continue;\nif(f.t==\"str\"&&f.max)els[i].maxLength=f.max}})}\n\n// Отправляются только изменённые поля (defaultValue хранит прочитанное значение); ответ - по ключам\nfunction netsave(){var els=docu"
"ment.querySelectorAll(\"input[data-k^='net.']\"),p={},n=0,i,el,v;\nfor(i=0;i<els.length;i++){el=els[i];v=el.type==\"checkbox\"?el.checked:el.value;\nif(el.type==\"checkbox\"?(v===el.defaultChecked):(v===el.de"
"faultValue))continue;p[el.getAttribute(\"data-k\")]=v;n++}\nif(!n){say(\"Изменений нет\");return}\nif(!confirm(\"Применить сетевые настройки?\"))return;\napi.set(p,function(d,e,err){var s=[],k;\nif(err){lost();"
"return}\nfor(k in p)s.push(k.substr(4)+(e[k]?\": \"+(ERR[e[k]]||e[k]):\" = \"+d[k]));\nsay(s.join(\"\\n\")+\"\\nЧтобы настройки сохранились, нажмите \\\"Записать в память\\\", затем сброс контроллера.\",Object.keys(e"
").length);\nnetload()})}\n\nfunction nopass(){if(!confirm(\"Отключить проверку паролей?\"))return;\napi.set({\"net.pass\":0},function(d,e,err){say(err||e[\"net.pass\"]?\"Не выполнено\":\"Проверка паролей отключена"
"\",err||e[\"net.pass\"]);netload()})}\n\nfunction setws(v){api.set({\"ohp.wspif\":v},function(d,e,err){say(err||e[\"ohp.wspif\"]?\"Не выполнено\":\"Источник морды выбран\",err||e[\"ohp.wspif\"])})}\n\n// Загрузка файл"
"ов. Title: имя файла или метка начала/конца записи морды. Вне API, формат прежний.\nfunction post(ttl,body,ok,bad){var x=new XMLHttpRequest();x.open(\"POST\",\"/\",true);\nx.setRequestHeader(\"Title\",ttl);\nx"
".onload=function(){if(x.responseText){say(x.responseText,1);if(bad)bad()}else ok()};\nx.onerror=function(){say(\"Обрыв связи при записи\",1);if(bad)bad()};x.send(body)}\n\nfunction restore(){var f=E(\"fs\")."
"files;if(!f.length){say(\"Файл не выбран\",1);return}\nif(!confirm(\"Записать настройки из файла в память контроллера?\"))return;\nsay(\"Запись настроек . . .\");\npost(\"*SETTINGS*\",f[0],function(){say(\"Настро"
"йки записаны. Сделайте сброс контроллера.\")})}\n\nfunction upweb(dst){var f=E(\"fw\").files;if(!f.length){say(\"Файлы не выбраны\",1);return}\nif(!confirm(\"Записать \"+f.length+\" файл(ов)? \"+(dst==\"SPI_FLASH\""
"?\"Диск SPI Flash будет стёрт целиком.\":\"Файлы на SD будут перезаписаны.\")))return;\nsay(\"Подготовка . . .\");\npost(\"*\"+dst+\"*\",\"\",function(){one(f,0,dst)})}\n\nfunction one(f,i,dst){if(i>=f.length){post(\""
"*\"+dst+\"_END*\",\"\",function(){\nsay(\"Готово, записано файлов: \"+f.length+\". Сделайте сброс контроллера.\")});return}\nsay(\"Запись \"+(i+1)+\" из \"+f.length+\": \"+f[i].name);\npost(encodeURIComponent(f[i].name"
"),f[i],function(){one(f,i+1,dst)})}\n\n// Версия протокола и режим safeNetwork приходят в /api/ver; остальное разовое - ключами ver.*, state.reset_cause\napi.init(function(v){\nif(!v){lost();return}\nE(\"sa"
"fe\").textContent=v.safe_net?\"да\":\"нет\";\napi.get({k:[\"ver.fw\",\"ver.config\",\"ver.web_src\",\"state.reset_cause\"]},fill);\nsensors();charts();netload()});\n</script>\n</body>\n</html>\n"
;
// END GENERATED NO-SD PAGE


// Генерация различных файлов для выгрузки
#define STR_END   strcat(Socket[thread].outBuf,"\r\n")      // Макрос на конец строки

// Значение параметра из реестра (раздел 6.7): name - строка STRCONST, ключ = sect + "." + name строчными
#define TXT_VAL(sect, name)  api_text_cat(Socket[thread].outBuf, sizeof(Socket[thread].outBuf) - 2, sect, name)

// Строки «подпись значение» таблицей: подписи здесь, значения - из реестра. Буфер уходит в сокет, когда заполнится.
struct TxtKey {
	const char *label; // Подпись в текстовой выгрузке.
	const char *name;  // Имя параметра в реестре указанного раздела.
};
// Дописывает n строк таблицы t из раздела API sect в буфер веб-потока thread.
// При заполнении отправляет буфер клиенту, значения не возвращает.
static void txt_keys(uint8_t thread, const char *sect, const TxtKey *t, uint8_t n)
{
	for(uint8_t i = 0; i < n; i++) {
		if(strlen(Socket[thread].outBuf) > sizeof(Socket[thread].outBuf) - 512) {
			sendBufferRTOS(thread, (byte*)Socket[thread].outBuf, strlen(Socket[thread].outBuf));
			Socket[thread].outBuf[0] = 0;
		}
		strcat(Socket[thread].outBuf, t[i].label);
		TXT_VAL(sect, t[i].name);
		STR_END;
	}
}
// Дописывает таблицу с известным размером в буфер потока thread.
// Значения берёт из раздела API sect, возвращаемого значения нет.
template <size_t N>
static void txt_keys(uint8_t thread, const char *sect, const TxtKey (&table)[N])
{
	txt_keys(thread, sect, table, N);
}
#define TXT_KEYS(sect, ...) do { static const TxtKey t_[] = { __VA_ARGS__ }; txt_keys(thread, sect, t_, sizeof(t_) / sizeof(t_[0])); } while(0)
extern uint16_t sendPacketRTOS(uint8_t thread, const uint8_t * buf, uint16_t len);

// Формирует HTTP-заголовок вложения в buffer из строки типа attachment и имени file.
// Завершает заголовок пустой строкой, значение не возвращает.
static void attachmentHeader(char *buffer, const char *attachment, const char *file)
{
	strcpy(buffer, WEB_HEADER_OK_CT);
	strcat(buffer, attachment);
	strcat(buffer, file);
	strcat(buffer, "\"\r\n\r\n");
}

// Отправляет заголовок текстового вложения name_file и сведения о сборке.
// Использует сокет потока thread, значение не возвращает.
void get_Header(uint8_t thread, const char *name_file)
{
	attachmentHeader(Socket[thread].outBuf, WEB_HEADER_TEXT_ATTACH, name_file);
	sendPacketRTOS(thread, (byte*)Socket[thread].outBuf, strlen(Socket[thread].outBuf));
	char tb_[NOW_TIME_LEN], db_[NOW_DATE_LEN];
	sendPrintfRTOS(thread, " ------ Народный контроллер теплового насоса ver. %s  сборка %s %s ------\r\nКонфигурация: %s: %s\r\nСоздание файла: %s %s \r\n\r\n", VERSION,__DATE__,__TIME__,CONFIG_NAME,CONFIG_NOTE,NowTimeToStr(tb_),NowDateToStr(db_));
}

// Сформировать значения счётчиков в текстовый буфере (отсылки нет),
// используется для получения состояния ТН в виде txt и получения состояния при отсылке по почте
void get_Counts(char *tempBuf)
{

       strcpy(tempBuf,"\n  Сохраненные в ЕЕПРОМ значения внутренних счетчиков\r\n");
       strcat(tempBuf,"-- Глобальные счетчики (Всего за весь период) --\r\n");
       strcat(tempBuf,"Дата сброса общих счетчиков: ");                                 DecodeTimeDate(HP.get_motoHour()->D1,tempBuf); strcat(tempBuf,"\r\n");
       strcat(tempBuf,"Моточасы ТН ВСЕГО [ч]: ");                                       _itoa(HP.get_motoHour()->H1/60,tempBuf);  strcat(tempBuf,"\r\n");
       strcat(tempBuf,"Моточасы компрессора ВСЕГО [ч]: ");                              _itoa(HP.get_motoHour()->C1/60,tempBuf); strcat(tempBuf,"\r\n");
       strcat(tempBuf,"Потребленная энергия ВСЕГО [кВт*ч]: ");                          _dtoa(tempBuf, HP.get_motoHour()->E1 / 1000, 3); strcat(tempBuf,"\r\n");
       strcat(tempBuf,"Выработанная энергия ВСЕГО [кВт*ч]: ");                          _dtoa(tempBuf, HP.get_motoHour()->P1 / 1000, 3); strcat(tempBuf,"\r\n");

       strcat(tempBuf,"-- Сезонные счетчики --\r\n");
       strcat(tempBuf,"Дата сброса сезонных счетчиков: ");                              DecodeTimeDate(HP.get_motoHour()->D2,tempBuf); strcat(tempBuf,"\r\n");
       strcat(tempBuf,"Моточасы ТН сбрасываемый счетчик (сезон) [ч]: ");                _itoa(HP.get_motoHour()->H2/60,tempBuf);strcat(tempBuf,"\r\n");
       strcat(tempBuf,"Моточасы компрессора сбрасываемый счетчик (сезон) [ч]: ");       _itoa(HP.get_motoHour()->C2/60,tempBuf); strcat(tempBuf,"\r\n");
       strcat(tempBuf,"Потребленная энергия сбрасываемый счетчик (сезон) [кВт*ч]: ");   _dtoa(tempBuf, HP.get_motoHour()->E2 / 1000, 3); strcat(tempBuf,"\r\n");
       strcat(tempBuf,"Выработанная энергия сбрасываемый счетчик (сезон) [кВт*ч]: ");   _dtoa(tempBuf, HP.get_motoHour()->P2 / 1000, 3); strcat(tempBuf,"\r\n");
}

// Дописывает температуру датчика в buf с точностью текстового отчёта.
// web выбирает формат state.txt/settings.txt; письмо использует целые сотые.
static void appendReportTemperatureValue(char *buf, sensorTemp &sensor, bool web)
{
	const int16_t value = sensor.get_Temp();
	if(web) _ftoa(buf, (float)value / 100.0, 2);
	else _dtoa(buf, value, 2);
}

// Дописывает строку датчика sensor в buf; wide добавляет имя и адрес.
// web сохраняет веб-формат температуры и вывод отсутствующего датчика.
// В письме вызывающий пропускает отсутствующие датчики и завершает строку через SMTP.
void appendReportTemperature(char *buf, sensorTemp &sensor, bool wide, bool web)
{
	const char *name = sensor.get_name();
	if(wide) {
		strcat(buf, name);
		for(size_t width = strlen(name); width < 8; ++width) strcat(buf, " ");
		strcat(buf, "[");
		strcat(buf, addressToHex(sensor.get_address()));
		strcat(buf, "] ");
		strcat(buf, sensor.get_note());
		strcat(buf, ": ");
	} else {
		strcat(buf, sensor.get_note());
		strcat(buf, " (");
		strcat(buf, name);
		strcat(buf, "): ");
	}

	if(web && !sensor.get_present()) {
		strcat(buf, " absent\r\n");
		return;
	}
	appendReportTemperatureValue(buf, sensor, web);

	const auto error = sensor.get_lastErr();
	if(error != OK) {
		strcat(buf, " error:");
		_itoa(error, buf);
	}
	if(web) strcat(buf, "\r\n");
}

// Отправляет HTTP-заголовок и текст отчёта state.txt в сокет потока thread.
// Состояние теплового насоса читает из HP, значение не возвращает.
void get_txtState(uint8_t thread)
{   uint8_t i,j; 
    int16_t x; 
     get_Header(thread, "state.txt");
     // Текст аварии и текст предупреждения нужны по очереди, поэтому помещаются в один
     // буфер: ErrorEvent на стеке занимает 188 байт, а это веб-задача.
     char warningText[160];
     const ErrorEventInfo error = HP.get_errorInfo(warningText, sizeof(warningText));
     if(error.code) sendPrintfRTOS(thread, "\n  1. Тепловой насос\r\nСостояниеТН: %s\r\nПоследняя ошибка: %d %s\r\n", HP.StateToStr(), error.code, warningText);
     else sendPrintfRTOS(thread, "\n  1. Тепловой насос\r\nСостояниеТН: %s\r\nПоследняя ошибка: -\r\n", HP.StateToStr());
     const WarningRecord warning = HP.get_lastWarning(warningText, sizeof(warningText));
     if(warning.code) sendPrintfRTOS(thread, "Последнее предупреждение: %d %s\r\n", warning.code, warningText);
     else sendPrintfRTOS(thread, "Последнее предупреждение: -\r\n");
     
     // Состояние ТН
     strcpy(Socket[thread].outBuf,"Режим работы:");strcat(Socket[thread].outBuf,HP.TestToStr()); 
     strcat(Socket[thread].outBuf,"\r\nПоследняя перезагрузка: ");DecodeTimeDate(HP.get_startDT(),Socket[thread].outBuf); 
     strcat(Socket[thread].outBuf,"\r\nВремя с последней перезагрузки: "); TimeIntervalToStr(HP.get_uptime(),Socket[thread].outBuf);  
     strcat(Socket[thread].outBuf,"\r\nПричина последней перезагрузки: ");strcat(Socket[thread].outBuf,ResetCause()); 
       
     strcat(Socket[thread].outBuf,"\r\n\r\n  2. Датчики температуры\r\n");
     for(i = 0; i < TNUMBER; ++i)
         appendReportTemperature(Socket[thread].outBuf, HP.sTemp[i], true, true);
      if (HP.get_modeHouse() ==pCOOL) strcat(Socket[thread].outBuf,"Внимание! ТН в режиме охлаждения роли испарителя и конденсатора меняются местами");
      sendBufferRTOS(thread,(byte*)Socket[thread].outBuf,strlen(Socket[thread].outBuf));
      
      strcpy(Socket[thread].outBuf,"\n  3. Аналоговые датчики\r\n"); // Новый пакет
      for(i=0;i<ANUMBER;i++)   // Информация по  датчикам температуры
         {   
            strcat(Socket[thread].outBuf,HP.sADC[i].get_name()); if((x=8-strlen(HP.sADC[i].get_name()))>0) { for(j=0;j<x;j++)  strcat(Socket[thread].outBuf," "); }
            strcat(Socket[thread].outBuf,HP.sADC[i].get_note());  strcat(Socket[thread].outBuf,": "); 
            if (HP.sADC[i].get_present()) 
                { 
                  _ftoa(Socket[thread].outBuf,(float)HP.sADC[i].get_Value()/100.0,2); if (HP.sADC[i].get_lastErr()!=OK ) { strcat(Socket[thread].outBuf," error:"); _itoa(HP.sADC[i].get_lastErr(),Socket[thread].outBuf); }
                  STR_END; 
      
                } 
            else strcat(Socket[thread].outBuf," absent\r\n"); 
         }
   
       strcat(Socket[thread].outBuf,"\n  4. Датчики 'сухой контакт'\r\n");
       for(i=0;i<INUMBER;i++)  
           {
            strcat(Socket[thread].outBuf,HP.sInput[i].get_name()); if((x=8-strlen(HP.sInput[i].get_name()))>0) { for(j=0;j<x;j++)  strcat(Socket[thread].outBuf," "); }
            strcat(Socket[thread].outBuf,HP.sInput[i].get_note());  strcat(Socket[thread].outBuf,": "); 
      
            if (HP.sInput[i].get_present()) 
                { 
                  _itoa(HP.sInput[i].get_Input(),Socket[thread].outBuf); 
                  strcat(Socket[thread].outBuf," alarm:"); _itoa(HP.sInput[i].get_alarmInput(),Socket[thread].outBuf); STR_END;   
                }
                else strcat(Socket[thread].outBuf," absent\r\n");      
           }
       
              
       strcat(Socket[thread].outBuf,"\n  5. Реле\r\n");
       for(i=0;i<RNUMBER;i++)  
           {
            strcat(Socket[thread].outBuf,HP.dRelay[i].get_name()); if((x=8-strlen(HP.dRelay[i].get_name()))>0) { for(j=0;j<x;j++)  strcat(Socket[thread].outBuf," "); }
            strcat(Socket[thread].outBuf,HP.dRelay[i].get_note());  strcat(Socket[thread].outBuf,": "); 
      
            if (HP.dRelay[i].get_present()) _itoa(HP.dRelay[i].get_Relay(),Socket[thread].outBuf); 
            else strcat(Socket[thread].outBuf," absent"); 
            STR_END;         
           }
       #ifdef EEV_DEF
        strcat(Socket[thread].outBuf,"\n  6. ЭРВ - ");  strcat(Socket[thread].outBuf,HP.dEEV.get_note()); STR_END;
        if (HP.dEEV.get_present()) 
         {
             strcat(Socket[thread].outBuf,"Минимальное положение (шаги): ");  _itoa(HP.dEEV.get_minEEV(),Socket[thread].outBuf); STR_END;
             strcat(Socket[thread].outBuf,"Полное открыте (шаги):");  _itoa(HP.dEEV.get_maxEEV(),Socket[thread].outBuf);STR_END;
             strcat(Socket[thread].outBuf,"Правило управления ЭРВ: ");
             HP.dEEV.get_ruleEEVtext(Socket[thread].outBuf); STR_END;
             strcat(Socket[thread].outBuf,"\nТекущее положение: ");
#ifdef EEV_PREFER_PERCENT
			_dtoa(Socket[thread].outBuf, HP.dEEV.calc_percent(HP.dEEV.get_EEV()), 2);
#else
			_itoa(HP.dEEV.get_EEV(),Socket[thread].outBuf);
#endif
            STR_END;
             strcat(Socket[thread].outBuf,"Текущий перегрев (градусы): ");  _ftoa(Socket[thread].outBuf,(float)HP.dEEV.get_Overheat()/100.0,2); STR_END;
         }  
        #else
        strcat(Socket[thread].outBuf,"\n  6. EEV absent\r\n");    
        #endif
         
       strcat(Socket[thread].outBuf,"\n  7. Частотный преобразователь\r\n");
       if (HP.dFC.get_present()) 
         {
#ifdef FC_VACON
             strcat(Socket[thread].outBuf,"Целевая скорость [%]: ");    _ftoa(Socket[thread].outBuf,(float)HP.dFC.get_target()/100.0,2); STR_END;
             strcat(Socket[thread].outBuf,"Текущая частота [Гц]: ");    _ftoa(Socket[thread].outBuf,(float)HP.dFC.get_frequency()/100.0,2); STR_END;
#else
              strcat(Socket[thread].outBuf,"Целевая частота [Гц]: ");    _ftoa(Socket[thread].outBuf,(float)HP.dFC.get_target()/100.0,2); STR_END;
              strcat(Socket[thread].outBuf,"Текущая частота [Гц]: ");    _ftoa(Socket[thread].outBuf,(float)HP.dFC.get_frequency()/100.0,2); STR_END;
#endif
              strcat(Socket[thread].outBuf,"Текущая мощность [кВт]: ");  _ftoa(Socket[thread].outBuf,(float)HP.dFC.get_power()/1000.0,3); STR_END;
#ifdef FC_ANALOG_CONTROL // Аналоговое управление
              strcat(Socket[thread].outBuf,"ЦАП дискреты: ");            _itoa(HP.dFC.get_DAC(),Socket[thread].outBuf); STR_END;
#endif
              }
        else strcat(Socket[thread].outBuf,"FC absent\r\n");    

        strcat(Socket[thread].outBuf,"\n  8. Электросчетчик SDM\r\n");
         #ifdef USE_ELECTROMETER_SDM
           TXT_KEYS("sdm",
           	{ "Текущее входное напряжение [В]: ", sdm_VOLTAGE },
           	{ "Текущий потребляемый ток ТН [А]: ", sdm_CURRENT },
           	{ "Текущая потребляемая активная мощность ТН [Вт]: ", sdm_ACPOWER },
           	{ "Коэффициент мощности: ", sdm_POW_FACTOR },
           	{ "Угол фазы (градусы): ", sdm_PHASE },
           	{ "Суммарная активная энергия [кВт/ч]: ", sdm_ACENERGY },
           	{ "Cостояние связи со счетчиком: ", sdm_LINK });
         #else
           strcat(Socket[thread].outBuf,"SDM absent\r\n");
         #endif  
   
   strcat(Socket[thread].outBuf,"\n  9. Частотные датчики потока\r\n");
     for(i=0;i<FNUMBER;i++)  
           {
            strcat(Socket[thread].outBuf,HP.sFrequency[i].get_name()); if((x=8-strlen(HP.sFrequency[i].get_name()))>0) { for(j=0;j<x;j++)  strcat(Socket[thread].outBuf," "); }
            strcat(Socket[thread].outBuf,HP.sFrequency[i].get_note());  strcat(Socket[thread].outBuf,": "); 
            if (HP.sFrequency[i].get_present()) _ftoa(Socket[thread].outBuf,(float)HP.sFrequency[i].get_Value()/1000.0,3);
            else strcat(Socket[thread].outBuf," absent"); 
            STR_END;         
           }
        
  sendBufferRTOS(thread,(byte*)Socket[thread].outBuf,strlen(Socket[thread].outBuf));  
 
  get_Counts(Socket[thread].outBuf); // Счетчики
  sendBufferRTOS(thread,(byte*)Socket[thread].outBuf,strlen(Socket[thread].outBuf));     
   
}


// Подписи и ключи разделов settings.txt в порядке вывода.
static const TxtKey txt_boilerEnabled[] = {
	{ "Бойлер:", boil_BOILER_ON }
};

static const TxtKey txt_climateTarget[] = {
	{ "Алгоритм работы отопления: ", hp_RULE },
	{ "Целевая температура дома (C°): ", hp_TEMP1 },
	{ "Целевая температура обратки (C°):", hp_TEMP2 },
	{ "Что является целью: ", hp_TARGET },
	{ "Гистерезис целевой температуры (C°): ", hp_DTEMP }
};

static const TxtKey txt_nightTariff[] = {
	{ "Добавка к целевой температуре по часам (C°): ", ADD_DELTA_TEMP },
	{ "Начальный час добавки к целевой температуре: ", ADD_DELTA_HOUR },
	{ "Конечный час добавки к целевой температуре: ", ADD_DELTA_END_HOUR }
};

static const TxtKey txt_climatePid[] = {
	{ "Целевая температура подачи ПИД ТН (C°): ", hp_TEMP_PID },
	{ "Постоянная интегрирования времени в секундах ПИД ТН: ", hp_HP_TIME },
	{ "Пропорциональная составляющая ПИД ТН: ", hp_HP_PRO },
	{ "Интегральная составляющая ПИД ТН: ", hp_HP_IN },
	{ "Дифференциальная составляющая ПИД ТН: ", hp_HP_DIF }
};

static const TxtKey txt_weather[] = {
	{ "Использование погодозависимости: ", hp_WEATHER },
	{ "Коэффициент погодозависимости: ", hp_K_WEATHER }
};

static const TxtKey txt_climateLimits[] = {
	{ "Tемпература подачи максимальная (C°): ", hp_TEMP_IN },
	{ "Tемпература обратки минимальная (C°): ", hp_TEMP_OUT },
	{ "Максимальная разность температур конденсатора (C°): ", hp_D_TEMP }
};

static const TxtKey txt_boilerTarget[] = {
	{ "Целевая температура бойлера (C°): ", boil_TEMP_TARGET },
	{ "Гистерезис целевой температуры (C°): ", boil_DTARGET }
};

static const TxtKey txt_boilerHeater[] = {
	{ "Бойлер греет только ТЭН (ТН бойлер не греет): ", boil_fHeaterOnly },
	{ "Ускоренный нагрев ГВС (одновременное использование ТЭНа и ТН для нагрева): ", boil_TURBO_BOILER },
	{ "Использование ТЭНа для догрева бойлера до высоких температур: ", boil_ADD_HEATING },
	{ "Значение температуры для включения догрева бойлера (C°): ", boil_TEMP_RBOILER },
	{ "Гистерезис температуры догрева бойлера, если догрев не по расписанию °C: ", boil_dAddHeat },
	{ "Включать догрев, если компрессор не нагрел бойлер до температуры догрева: ", boil_fAddHeatingForce }
};

static const TxtKey txt_boilerPid[] = {
	{ "Использовать ПИД управление инвертором: ", boil_fBoilerPID },
	{ "Целевая температура подачи (C°): ", boil_BOIL_TEMP },
	{ "Постоянная интегрирования времени (сек.): ", boil_BOIL_TIME },
	{ "Пропорциональная составляющая: ", boil_BOIL_PRO },
	{ "Интегральная составляющая: ", boil_BOIL_IN },
	{ "Дифференциальная составляющая: ", boil_BOIL_DIF }
};

static const TxtKey txt_boilerLimits[] = {
	{ "Tемпература подачи максимальная (C°): ", boil_TEMP_MAX }
};

static const TxtKey txt_boilerOptions[] = {
	{ "Греть совместно с отоплением, если ТН работает на отопление: ", boil_TOGETHER_HEAT },
	{ "Профилактика сальмонеллы (1 раз в неделю): ", boil_SALMONELLA },
	{ "Длительная обработка сальмонеллы: ", boil_fSalmonellaHold },
	{ "Управления циркуляционным насосом ГВС: ", boil_CIRCULATION },
	{ "Время работы насоса ГВС (мин.): ", boil_CIRCUL_WORK },
	{ "Пауза в работе насоса ГВС (мин.): ", boil_CIRCUL_PAUSE },
	{ "При нагреве бойлера сбрасывать ""избыточное"" тепло систему отопления: ", boil_RESET_HEAT },
	{ "Время сброса тепла (мин.): ", boil_RESET_TIME }
};

static const TxtKey txt_boilerSchedule[] = {
	{ "Использование расписания: ", boil_SCHEDULER_ON },
	{ "Работа по расписанию только для ТЭНа: ", boil_SCHEDULER_ADDHEAT },
	{ "", boil_SCHEDULER }
};

static const TxtKey txt_heatPumpOptions[] = {
	{ "Расположение файлов веб-сервера на SPI Flash (иначе на SD карте): ", option_WebOnSPIFlash },
	{ "Сохранение состояния ТН в ЕЕПРОМ, для восстановления его после сброса: ", option_SAVE_ON },
	{ "Число попыток пуска компрессора: ", option_ATTEMPT },
	{ "Интервал накопления точек графиков в памяти, сек.: ", option_TIME_CHART },
	{ "Графики в памяти пишутся только во время работы компрессора: ", option_Charts_when_comp_on },
	{ "Запись истории на SD карту (раз в минуту): ", option_History },
	{ "Детализация ВКЛ/ВЫКЛ компрессора в истории (10 с, 5 мин): ", option_HistoryDetail }
};

static const TxtKey txt_heatingCircuit[] = {
	{ "Использование дополнительного ТЭНа отопления: ", option_ADD_HEAT },
	{ "Температура для управления дополнительным ТЭНом (C°): ", option_TEMP_RHEAT },
	{ "Время работы насоса отопления при выключенном компрессоре (сек): ", option_PUMP_WORK },
	{ "Время паузы насоса отопления при выключенном компрессоре (сек): ", option_PUMP_PAUSE }
};

static const TxtKey txt_delays[] = {
	{ "Минимальное время простоя компрессора (мин): ", option_PAUSE },
	{ "Задержка включения компрессора после включения насосов (сек): ", option_DELAY_ON_PUMP },
	{ "Задержка выключения насосов после выключения компрессора (сек): ", option_DELAY_OFF_PUMP },
	{ "Задержка включения ТН после внезапного сброса контроллера (сек): ", option_DELAY_START_RES },
	{ "Задержка перед повторным включением ТН при ошибке (попытки пуска) (сек): ", option_DELAY_REPEAD_START },
	{ "Задержка между переключением реверсивного клапана и включением компрессора (сек): ", option_DELAY_R4WAY },
	{ "Пауза после переключение ГВС (сек): ", option_DELAY_BOILER_SW },
	{ "Время на сколько блокируются защиты при переходе с ГВС (сек): ", option_DELAY_BOILER_OFF }
};

#ifdef DEFROST
static const TxtKey txt_defrost[] = {
	{ "Задержка после срабатывания датчика перед включением разморозки (сек): ", option_DELAY_DEFROST_ON },
	{ "Задержка перед выключением разморозки (сек): ", option_DELAY_DEFROST_OFF }
};
#endif

static const TxtKey txt_backupPower[] = {
	{ "Использование резервного питания от генератора (ограничение мощности): ", option_fBackupPower },
	{ "Максимальная мощность при питании от генератора (вт.): ", option_maxBackupPower }
};

static const TxtKey txt_panel[] = {
	{ "Генерация звукового сигнала: ", option_BEEP },
	{ "Многоблочное чтение SD карты: ", option_SDMB },
	{ "Использование Nextion дисплея: ", option_NEXTION },
	{ "Включать дисплей при пуске компрессора: ", option_NEXTION_WORK },
	{ "Время засыпания дисплея Nextion (мин.): ", option_NEXT_SLEEP },
	{ "Яркость дисплея Nextion в %: ", option_NEXT_DIM }
};

static const TxtKey txt_networkAddress[] = {
	{ "Использование DHCP: ", net_DHCP },
	{ "IP адрес контроллера: ", net_IP },
	{ "DNS сервер: ", net_DNS },
	{ "Шлюз: ", net_GATEWAY },
	{ "Маска подсети: ", net_SUBNET },
	{ "MAC адрес контроллера: ", net_MAC }
};

static const TxtKey txt_networkAccess[] = {
	{ "Запрет пинга контроллера: ", net_NO_PING },
	{ "Использование паролей: ", net_PASS },
	{ "Пароль пользователя (user): ", net_PASSUSER },
	{ "Пароль администратора (admin): ", net_PASSADMIN }
};

static const TxtKey txt_networkWatchdog[] = {
	{ "Проверка ping до сервера: ", net_PING_TIME },
	{ "Адрес пингуемого сервера: ", net_PING_ADR },
	{ "Контроль связи с чипом Wiznet W5xxx раз 10 сек.: ", net_INIT_W5200 },
	{ "Время очистки сокетов Wiznet W5xxx: ", net_RES_SOCKET }
};

static const TxtKey txt_clock[] = {
	{ "Установленная дата: ", time_DATE },
	{ "Установленное время: ", time_TIME },
	{ "Адрес NTP сервера: ", time_NTP },
	{ "Синхронизация времени по NTP раз в сутки: ", time_UPDATE },
	{ "Синхронизация раз в час с I2C часами: ", time_UPDATE_I2C }
};

static const TxtKey txt_notification[] = {
	{ "Сброс контроллера: ", mess_MESS_RESET },
	{ "Возникновение ошибок: ", mess_MESS_ERROR },
	{ "Сигнал «жизни» (ежедневно в 12-00): ", mess_MESS_LIFE },
	{ "Достижение граничной температуры: ", mess_MESS_TEMP },
	{ " Граничная температура в доме (если меньше то посылается уведомление): ", mess_MESS_TIN },
	{ " Граничная температура бойлера (если меньше то посылается уведомление): ", mess_MESS_TBOILER },
	{ " Граничная температура компрессора (если больше то посылается уведомление): ", mess_MESS_TCOMP },
	{ "Проблемы с SD картой и SPI flash: ", mess_MESS_SD },
	{ "Прочие уведомления: ", mess_MESS_WARNING }
};

static const TxtKey txt_mail[] = {
	{ "Посылать уведомления по почте: ", mess_MAIL },
	{ "Адрес smtp сервера: ", mess_SMTP_SERVER },
	{ "Порт smtp сервера: ", mess_SMTP_PORT },
	{ "Необходимость авторизации на сервере: ", mess_MAIL_AUTH },
	{ "Логин для входа: ", mess_SMTP_LOGIN },
	{ "Пароль для входа: ", mess_SMTP_PASS },
	{ "Адрес отправителя: ", mess_SMTP_MAILTO },
	{ "Адрес получателя: ", mess_SMTP_RCPTTO },
	{ "Добавлять в уведомление информацию о состоянии ТН: ", mess_MAIL_INFO }
};

static const TxtKey txt_sms[] = {
	{ "Посылать уведомления по SMS: ", mess_SMS },
	{ "Телефон получателя: ", mess_SMS_PHONE },
	{ "Сервис отправки SMS: ", mess_SMS_SERVICE },
	{ "Адрес сервиса отправки SMS: ", mess_SMS_IP }
};

static const TxtKey txt_mqtt[] = {
	{ "Включить отправку на сервер MQTT: ", mqtt_USE_MQTT },
	{ "Отправка на сервер ThingSpeak: ", mqtt_USE_TS },
	{ "Включить отсылку дополнительных данных: ", mqtt_BIG_MQTT },
	{ "Включить передачу данных с электросчетчика SDM120: ", mqtt_SDM_MQTT },
	{ "Включить передачу данных об инверторе: ", mqtt_FC_MQTT },
	{ "Включить передачу данных об эффективности ТН: ", mqtt_COP_MQTT },
	{ "Интервал передачи данных [1...1000] (минут): ", mqtt_TIME_MQTT },
	{ "Адрес MQTT сервера: ", mqtt_ADR_MQTT },
	{ "Порт MQTT сервера: ", mqtt_PORT_MQTT },
	{ "Логин для входа: ", mqtt_LOGIN_MQTT },
	{ "Пароль для входа: ", mqtt_PASSWORD_MQTT },
	{ "Идентификатор клиента: ", mqtt_ID_MQTT }
};

static const TxtKey txt_narodmon[] = {
	{ "Включить передачу данных: ", mqtt_USE_NARMON },
	{ "Посылать расширенный набор данных: ", mqtt_BIG_NARMON },
	{ "Адрес сервиса: ", mqtt_ADR_NARMON },
	{ "Порт сервиса: ", mqtt_PORT_NARMON },
	{ "Логин для входа (получается при регистрации): ", mqtt_LOGIN_NARMON },
	{ "Личный код для передачи (смотреть в разделе API MQTT сервиса): ", mqtt_PASSWORD_NARMON },
	{ "Имя устройства (корень всех топиков): ", mqtt_ID_NARMON }
};

#ifdef EEV_DEF
static const TxtKey txt_eevPosition[] = {
	{ "Минимальное положение (шаги): ", eev_MIN },
	{ "Полное открыте (шаги):", eev_MAX }
};
#endif

#ifdef EEV_DEF
static const TxtKey txt_eevControl[] = {
	{ "Целевой перегрев (C°): ", eev_TARGET },
	{ "ПИД, период (сек): ", eev_TIME },
	{ "Пропорциональная составляющая: ", eev_KP },
	{ "Интегральная составляющая: ", eev_KI },
	{ "Дифференциальная составляющая: ", eev_KD },
	{ "Ограничение сдвига за период, 0 - нет (шаги): ", eev_PID_MAX },
	{ "Гибрид, усиление (шагов на 1 K): ", eev_KC },
	{ "Гибрид, время интегрирования (сек): ", eev_TI },
	{ "Гибрид, подача по частоте: ", eev_KFF },
	{ "Гибрид, предел подачи за период (шаги): ", eev_FFMAX },
	{ "Гибрид, защита от низкого перегрева (C°): ", eev_OHMIN },
	{ "Стартовая позиция по стартовой частоте: ", eev_SPF },
	{ "Старт по частоте, отопление и охлаждение (шагов на Гц): ", eev_SPHZ },
	{ "Старт по частоте, ГВС (шагов на Гц): ", eev_SPHZB },
	{ "Ручное управление, открытие ЭРВ (шаги): ", eev_MANUAL },
	{ "Поправка (C°): ", eev_CONST }
};
#endif

#ifdef EEV_DEF
static const TxtKey txt_eevCorrection[] = {
	{ "Флаг включения корректировки перегрева от разности температур конденсатора и испарителя: ", eev_cCORRECT },
	{ "Задержка после старта компрессора (сек): ", eev_cDELAY },
	{ "Период в циклах ЭРВ, сколько пропустить (циклы): ", eev_cPERIOD },
	{ "Температура нагнетания - конденсации (C°): ", eev_cDELTA },
	{ "Стартовый перегрев (C°): ", eev_cOH_START },
	{ "Минимальный перегрев (C°): ", eev_cOH_MIN },
	{ "Максимальный перегрев (C°): ", eev_cOH_MAX }
};
#endif

#ifdef EEV_DEF
static const TxtKey txt_eevOptions[] = {
	{ "Ошибка при которой происходит уменьшение ПИД ЭРВ (C°): ", eev_PID2_delta },
	{ "Скорость шагового двигателя ЭРВ (импульсы в сек.): ", eev_SPEED },
	{ "ПУСКОВАЯ позиция ЭРВ - то что при старте компрессора, при раскрутке (шаги): ", eev_PRE_START_POS },
	{ "СТАРТОВАЯ позиция ЭРВ после раскрутки компрессора т.е. позиция скоторой начинается работа ПИД (шаги): ", eev_START_POS },
	{ "Задержка включения ЭРВ после включения компрессора (сек.): ", eev_DELAY_ON_PID },
	{ "Время после старта компрессора когда ЭРВ выходит на стартовую позицию - облегчение пуска вначале ЭРВ (сек.): ", eev_DELAY_START_POS },
	{ "Задержка закрытия ЭРВ после выключения насосов (се.к): ", eev_DELAY_OFF },
	{ "Задержка между открытием ЭРВ и включением компрессора, для выравнивания давлений (сек.): ", eev_DELAY_ON },
	{ "Флаг удержания мотора шагового двигателя ЭРВ: ", eev_HOLD_MOTOR },
	{ "Закрытие ЭРВ при выключении компрессора: ", eev_CLOSE },
	{ "Всегда начинать работу ЭРВ со стратовой позиции: ", eev_START },
	{ "Использовать спецальную позицию ЭРВ при пуске компрессора: ", eev_LIGHT_START }
};
#endif

static const TxtKey txt_fcFrequency[] = {
	{ "Текущая частота (гц): ", fc_cFC }
};

#ifdef FC_ANALOG_CONTROL
static const TxtKey txt_fcDac[] = {
	{ "Отсчеты ЦАП соответсвующие частоте 0 гц (отсчеты): ", fc_LEVEL0 },
	{ "Отсчеты ЦАП соответсвующие максимальной частоте (отсчеты): ", fc_LEVEL100 }
};
#endif

#ifndef FC_ANALOG_CONTROL
static const TxtKey txt_fcModbus[] = {
	{ "Блокировка инвертора: ", fc_BLOCK },
	{ "Флаг автоматического сброса не критичной ошибки инвертора: ", fc_AUTO_RESET_FAULT }
};
#endif

static const TxtKey txt_fcPid[] = {
	{ "Время обновления алгоритма пид регулятора (сек): ", fc_UPTIME },
	{ "Проценты от уровня защит (мощность, ток, давление, температура) при которой происходит блокировка роста частоты (%): ", fc_PID_STOP }
};

static const TxtKey txt_fcProtection[] = {
	{ "Защита по температуре нагнетания - сколько градусов не доходит до максимальной и при этом происходит уменьшение частоты (C°): ", fc_DT_COMP_TEMP },
	{ "Превышение температуры от уставок (подача) при которой срабатыват защита, уменьшается частота ((C°): ", fc_DT_TEMP },
	{ "Превышение температуры от уставок (подача) при которой срабатыват защита ГВС, уменьшается частота (C°): ", fc_DT_TEMP_BOILER }
};

static const TxtKey txt_fcStart[] = {
	{ "Стартовая частота инвертора (гц): ", fc_START_FREQ },
	{ "Стартовая частота инвертора ГВС (гц): ", fc_START_FREQ_BOILER }
};

static const TxtKey txt_fcMin[] = {
	{ "Минимальная частота инвертора (гц): ", fc_MIN_FREQ },
	{ "Mинимальная частота инвертора при охлаждении (гц): ", fc_MIN_FREQ_COOL },
	{ "Минимальная частота инвертора при нагреве ГВС (гц): ", fc_MIN_FREQ_BOILER },
	{ "Минимальная частота инвертора РУЧНОЙ РЕЖИМ (гц): ", fc_MIN_FREQ_USER }
};

static const TxtKey txt_fcMax[] = {
	{ "Максимальная частота инвертора (гц): ", fc_MAX_FREQ },
	{ "Максимальная частота инвертора в режиме охлаждения (гц): ", fc_MAX_FREQ_COOL },
	{ "Максимальная частота инвертора в режиме ГВС (гц): ", fc_MAX_FREQ_BOILER },
	{ "Максимальная частота инвертора РУЧНОЙ РЕЖИМ (гц): ", fc_MAX_FREQ_USER }
};

static const TxtKey txt_fcStep[] = {
	{ "Максимальный шаг (на увеличение) изменения частоты при ПИД регулировании (Гц): ", fc_PID_FREQ_STEP },
	{ "Шаг уменьшения инвертора при достижении максимальной температуры, мощности и тока (гц): ", fc_STEP_FREQ },
	{ "Шаг уменьшения инвертора при достижении максимальной температуры, мощности и тока ГВС (гц): ", fc_STEP_FREQ_BOILER }
};

#ifdef USE_ELECTROMETER_SDM
static const TxtKey txt_meterLimits[] = {
	{ "MAX напряжение при контроле входного напряжения (В): ", sdm_MAX_VOLTAGE },
	{ "MIN напряжение при контроле входного напряжения (В): ", sdm_MIN_VOLTAGE },
	{ "MAX максимальная мощность при контроле мощности (Вт): ", sdm_MAX_POWER }
};
#endif

// Общие настройки, климат, ГВС и активный профиль в отчёте.
// thread задаёт веб-поток. Передаёт сформированный блок клиенту.
static void sendSettingsClimate(uint8_t thread)
{
     strcpy(Socket[thread].outBuf,"\n  1. Общие настройки\r\n");
     strcat(Socket[thread].outBuf,"Режим работы :");
     switch ((MODE_HP)HP.get_modeHouse() )   // режим работы отопления
                   {
                    case pOFF:  strcat(Socket[thread].outBuf,"Выключено\r\n"); break;
                    case pHEAT: strcat(Socket[thread].outBuf,"Отопление\r\n"); break;
                    case pCOOL: strcat(Socket[thread].outBuf,"Охлаждение\r\n"); break;
                    default:    strcat(Socket[thread].outBuf,"Выключено\r\n"); break;
                   }
     txt_keys(thread, "boiler", txt_boilerEnabled);


     strcat(Socket[thread].outBuf,"\n  1.1 Отопление\r\n");
     txt_keys(thread, "heat", txt_climateTarget);

     strcat(Socket[thread].outBuf,"  - Использование ночного тарифа -\r\n");
     txt_keys(thread, "heat", txt_nightTariff);

     if (HP.get_ruleHeat()!=pHYSTERESIS)
         {
         strcat(Socket[thread].outBuf," - ПИД -\r\n");
         txt_keys(thread, "heat", txt_climatePid);
         }

     strcat(Socket[thread].outBuf,"  - Опции -\r\n");
     txt_keys(thread, "heat", txt_weather);

     strcat(Socket[thread].outBuf," - Защиты - \r\n");
     txt_keys(thread, "heat", txt_climateLimits);
     sendBufferRTOS(thread,(byte*)Socket[thread].outBuf,strlen(Socket[thread].outBuf));

     strcpy(Socket[thread].outBuf,"\n  1.2 Охлаждение\r\n");
     txt_keys(thread, "cool", txt_climateTarget);

     if (HP.get_ruleCool()!=pHYSTERESIS)
         {
         strcat(Socket[thread].outBuf," - ПИД -\r\n");
         txt_keys(thread, "cool", txt_climatePid);
         }
     strcat(Socket[thread].outBuf," - Опции -\r\n");
     txt_keys(thread, "cool", txt_weather);

     strcat(Socket[thread].outBuf," - Защиты -\r\n");
     txt_keys(thread, "cool", txt_climateLimits);
     sendBufferRTOS(thread,(byte*)Socket[thread].outBuf,strlen(Socket[thread].outBuf));

     strcpy(Socket[thread].outBuf,"\n  1.3 ГВС\r\n");
     txt_keys(thread, "boiler", txt_boilerTarget);

     strcat(Socket[thread].outBuf," - Использование ночного тарифа - \r\n");
     txt_keys(thread, "boiler", txt_nightTariff);

     strcat(Socket[thread].outBuf," - Встроенный ТЭН -\r\n");
     txt_keys(thread, "boiler", txt_boilerHeater);


     if (HP.dFC.get_present()) // Только для инвертора
         {
         strcat(Socket[thread].outBuf," - ПИД -\r\n");
         txt_keys(thread, "boiler", txt_boilerPid);
         }

     strcat(Socket[thread].outBuf," - Защиты при работе теплового насоса -\r\n");
     txt_keys(thread, "boiler", txt_boilerLimits);

     strcat(Socket[thread].outBuf," - Опции -\r\n");
     txt_keys(thread, "boiler", txt_boilerOptions);


     strcat(Socket[thread].outBuf," - Расписание работы -\r\n");
     txt_keys(thread, "boiler", txt_boilerSchedule);
     sendBufferRTOS(thread,(byte*)Socket[thread].outBuf,strlen(Socket[thread].outBuf));

     strcpy(Socket[thread].outBuf,"\n  1.4 Текущий профиль ТН\r\n");
     HP.Prof.info_txt(Socket[thread].outBuf);
     sendBufferRTOS(thread,(byte*)Socket[thread].outBuf,strlen(Socket[thread].outBuf));
}

// Опции и задержки теплового насоса в отчёте.
// thread задаёт веб-поток. Передаёт сформированный блок клиенту.
static void sendSettingsOptions(uint8_t thread)
{
     strcpy(Socket[thread].outBuf,"\n  1.5 Опции ТН\r\n");
     txt_keys(thread, "ohp", txt_heatPumpOptions);


     strcat(Socket[thread].outBuf," - Настройки контура отопления -\r\n");
     txt_keys(thread, "ohp", txt_heatingCircuit);

     strcat(Socket[thread].outBuf," - Времена и задержки -\r\n");
     txt_keys(thread, "ohp", txt_delays);
#ifdef DEFROST     // ключи разморозки есть только у воздушного ТН
     txt_keys(thread, "ohp", txt_defrost);
#endif

     strcat(Socket[thread].outBuf," - Дополнительное оборудование -\r\n");
     txt_keys(thread, "ohp", txt_backupPower);
     strcat(Socket[thread].outBuf,"Включённые флаги отладки: ");
     for(uint8_t i = 0; i < DbgCount; i++) if(dbgFlags & DbgTable[i].bit) { strcat(Socket[thread].outBuf, DbgTable[i].name); strcat(Socket[thread].outBuf, " "); }
     STR_END;
     txt_keys(thread, "ohp", txt_panel);
     sendBufferRTOS(thread,(byte*)Socket[thread].outBuf,strlen(Socket[thread].outBuf));
}

// Настройки сети и часов в отчёте.
// thread задаёт веб-поток. Передаёт сформированный блок клиенту.
static void sendSettingsNetwork(uint8_t thread)
{
     strcpy(Socket[thread].outBuf,"\n\n  1.6 Сетевые настройки\r\n");
     txt_keys(thread, "net", txt_networkAddress);

     txt_keys(thread, "net", txt_networkAccess);

     txt_keys(thread, "net", txt_networkWatchdog);
     strcat(Socket[thread].outBuf,"Время сброса Wiznet W5xxx: "); strcat(Socket[thread].outBuf,nameWiznet);strcat(Socket[thread].outBuf,": "); TXT_VAL("net", net_RES_W5200); STR_END;
     strcat(Socket[thread].outBuf,"\n  1.7 Настройки даты и времени\r\n");
     txt_keys(thread, "time", txt_clock);

     sendBufferRTOS(thread,(byte*)Socket[thread].outBuf,strlen(Socket[thread].outBuf));
}

// Настройки уведомлений и телеметрии в отчёте.
// thread задаёт веб-поток. Оставляет буфер открытым для следующего раздела.
static void sendSettingsServices(uint8_t thread)
{
     strcpy(Socket[thread].outBuf,"\n  1.8 Уведомления\r\n");
     txt_keys(thread, "message", txt_notification);
     strcat(Socket[thread].outBuf," - Настройка отправки почты -\r\n");
     txt_keys(thread, "message", txt_mail);
     strcat(Socket[thread].outBuf," - Настройка отправки SMS -\r\n");
     txt_keys(thread, "message", txt_sms);
     TXT_VAL("message", mess_SMS_NAMEP1); strcat(Socket[thread].outBuf,": "); TXT_VAL("message", mess_SMS_P1); STR_END;
     TXT_VAL("message", mess_SMS_NAMEP2); strcat(Socket[thread].outBuf,": "); TXT_VAL("message", mess_SMS_P2); STR_END;
     sendBufferRTOS(thread,(byte*)Socket[thread].outBuf,strlen(Socket[thread].outBuf));

      // MQTT
     strcpy(Socket[thread].outBuf,"\n  1.9 Настройка MQTT\r\n");
     txt_keys(thread, "mqtt", txt_mqtt);
     strcat(Socket[thread].outBuf," - Сервис <Народный мониторинг> -\r\n");
     txt_keys(thread, "mqtt", txt_narodmon);
}

// Температурные, аналоговые и дискретные входы в отчёте.
// thread задаёт веб-поток. Дописывает датчики к блоку MQTT и передаёт блоки клиенту.
static void sendSettingsSensors(uint8_t thread)
{
	uint8_t i, j;
	int16_t x;
     strcat(Socket[thread].outBuf,"\n  2.1 Датчики температуры\r\n");
     for(i=0;i<TNUMBER;i++)   // Информация по  датчикам температуры
         {
              strcat(Socket[thread].outBuf,HP.sTemp[i].get_name()); if((x=8-strlen(HP.sTemp[i].get_name()))>0) { for(j=0;j<x;j++)  strcat(Socket[thread].outBuf," "); }
              strcat(Socket[thread].outBuf,"["); strcat(Socket[thread].outBuf,addressToHex(HP.sTemp[i].get_address())); strcat(Socket[thread].outBuf,"] ");
              strcat(Socket[thread].outBuf,HP.sTemp[i].get_note());  strcat(Socket[thread].outBuf,": ");

              if (HP.sTemp[i].get_present())
                {
                  strcat(Socket[thread].outBuf," T=");      appendReportTemperatureValue(Socket[thread].outBuf, HP.sTemp[i], true);
                  strcat(Socket[thread].outBuf,", Tmin=");  _ftoa(Socket[thread].outBuf,(float)HP.sTemp[i].get_minTemp()/100.0,2);
                  strcat(Socket[thread].outBuf,", Tmax=");  _ftoa(Socket[thread].outBuf,(float)HP.sTemp[i].get_maxTemp()/100.0,2);
                  strcat(Socket[thread].outBuf,", Terr=");  _ftoa(Socket[thread].outBuf,(float)HP.sTemp[i].get_errTemp()/100.0,2);
                  strcat(Socket[thread].outBuf,", Ttest="); _ftoa(Socket[thread].outBuf,(float)HP.sTemp[i].get_testTemp()/100.0,2);
                  if (HP.sTemp[i].get_lastErr()!=OK) { strcat(Socket[thread].outBuf," error:"); _itoa(HP.sTemp[i].get_lastErr(),Socket[thread].outBuf); }  STR_END;
                }
                else strcat(Socket[thread].outBuf," absent \r\n");
         }

     sendBufferRTOS(thread,(byte*)Socket[thread].outBuf,strlen(Socket[thread].outBuf));


      strcpy(Socket[thread].outBuf,"\n  2.2 Аналоговые датчики\r\n");
      for(i=0;i<ANUMBER;i++)   // Информация по  аналоговым датчикам - например давление
         {
            strcat(Socket[thread].outBuf,HP.sADC[i].get_name()); if((x=8-strlen(HP.sADC[i].get_name()))>0) { for(j=0;j<x;j++)  strcat(Socket[thread].outBuf," "); }
            strcat(Socket[thread].outBuf,HP.sADC[i].get_note());  strcat(Socket[thread].outBuf,": ");
            if (HP.sADC[i].get_present())
                {
                  strcat(Socket[thread].outBuf," P=");    _ftoa(Socket[thread].outBuf,(float)HP.sADC[i].get_Value()/100.0,2);
                  strcat(Socket[thread].outBuf," Pmin="); _ftoa(Socket[thread].outBuf,(float)HP.sADC[i].get_minValue()/100.0,2);
                  strcat(Socket[thread].outBuf," Pmax="); _ftoa(Socket[thread].outBuf,(float)HP.sADC[i].get_maxValue()/100.0,2);
                  strcat(Socket[thread].outBuf," Ptest=");_ftoa(Socket[thread].outBuf,(float)HP.sADC[i].get_testValue()/100.0,2);
                  strcat(Socket[thread].outBuf," Zero="); _itoa(HP.sADC[i].get_zeroValue(),Socket[thread].outBuf);
                  strcat(Socket[thread].outBuf," Kof=");  _ftoa(Socket[thread].outBuf,(float)HP.sADC[i].get_transADC(),3);
                  strcat(Socket[thread].outBuf," Pin=AD");_itoa(HP.sADC[i].get_pinA(),Socket[thread].outBuf);
                  if (HP.sADC[i].get_lastErr()!=OK ) { strcat(Socket[thread].outBuf," error:"); _itoa(HP.sADC[i].get_lastErr(),Socket[thread].outBuf); }  STR_END;
                }
            else strcat(Socket[thread].outBuf," absent \r\n");
         }


       strcat(Socket[thread].outBuf,"\n  2.3 Датчики сухой контакт\r\n");
       for(i=0;i<INUMBER;i++)
           {
            strcat(Socket[thread].outBuf,HP.sInput[i].get_name()); if((x=8-strlen(HP.sInput[i].get_name()))>0) { for(j=0;j<x;j++)  strcat(Socket[thread].outBuf," "); }
            strcat(Socket[thread].outBuf,HP.sInput[i].get_note());  strcat(Socket[thread].outBuf,": ");

            if (HP.sInput[i].get_present())
                {
                 strcat(Socket[thread].outBuf," In=");       _itoa(HP.sInput[i].get_Input(),Socket[thread].outBuf);
                 strcat(Socket[thread].outBuf," Alarm=");    _itoa(HP.sInput[i].get_alarmInput(),Socket[thread].outBuf);
                 strcat(Socket[thread].outBuf," Test=");     _itoa(HP.sInput[i].get_testInput(),Socket[thread].outBuf);
                 strcat(Socket[thread].outBuf," Pin=");      _itoa(HP.sInput[i].get_pinD(),Socket[thread].outBuf);
                 strcat(Socket[thread].outBuf," Type=");
                 switch((int)HP.sInput[i].get_typeInput())
                   {
                    case pALARM: strcat(Socket[thread].outBuf,"Alarm"); break;                // 0 Аварийный датчик, его срабатываение приводит к аварии и останове Тн
                    case pSENSOR:strcat(Socket[thread].outBuf,"Work");  break;                // 1 Обычный датчик, его значение используется в алгоритмах ТН
                    case pPULSE: strcat(Socket[thread].outBuf,"Pulse"); break;                // 2 Импульсный висит на прерывании и считает частоты - выходная величина ЧАСТОТА
                    default:     strcat(Socket[thread].outBuf,"err_type"); break;             // Ошибка??
                   }
                  if (HP.sInput[i].get_lastErr()!=OK) { strcat(Socket[thread].outBuf," error:"); _itoa(HP.sInput[i].get_lastErr(),Socket[thread].outBuf);}   STR_END;
                }
                else strcat(Socket[thread].outBuf," absent \r\n");
           }

     sendBufferRTOS(thread,(byte*)Socket[thread].outBuf,strlen(Socket[thread].outBuf));
}

// Реле и электронный регулирующий вентиль в отчёте.
// thread задаёт веб-поток. Передаёт сформированный блок клиенту.
static void sendSettingsRelaysAndEev(uint8_t thread)
{
	uint8_t i, j;
	int16_t x;
        strcpy(Socket[thread].outBuf,"\n  3.1 Реле\r\n");
        for(i=0;i<RNUMBER;i++)
           {
            strcat(Socket[thread].outBuf,HP.dRelay[i].get_name()); if((x=8-strlen(HP.dRelay[i].get_name()))>0) { for(j=0;j<x;j++)  strcat(Socket[thread].outBuf," "); }
            strcat(Socket[thread].outBuf,HP.dRelay[i].get_note());
            strcat(Socket[thread].outBuf," Pin:"); _itoa(HP.dRelay[i].get_pinD(),Socket[thread].outBuf); strcat(Socket[thread].outBuf," Status: ");

            if (HP.dRelay[i].get_present()) { _itoa(HP.dRelay[i].get_Relay(),Socket[thread].outBuf); STR_END;}
            else strcat(Socket[thread].outBuf," absent \r\n");
           }

       #ifdef EEV_DEF
       strcat(Socket[thread].outBuf,"\n  3.2 ЭРВ - ");  strcat(Socket[thread].outBuf,HP.dEEV.get_note()); STR_END;
        if (HP.dEEV.get_present())
         {
			 strcat(Socket[thread].outBuf,"Ноги куда присоединен ЭРВ: ");
			 strcat(Socket[thread].outBuf,"D"); _itoa(PIN_EEV1_D24,Socket[thread].outBuf);
			 strcat(Socket[thread].outBuf," D");_itoa(PIN_EEV2_D25,Socket[thread].outBuf);
			 strcat(Socket[thread].outBuf," D");_itoa(PIN_EEV3_D26,Socket[thread].outBuf);
			 strcat(Socket[thread].outBuf," D");_itoa(PIN_EEV4_D27,Socket[thread].outBuf);STR_END;

			 txt_keys(thread, "eev", txt_eevPosition);
			 strcat(Socket[thread].outBuf,"Формула перегрева: ");
 			 HP.dEEV.get_ruleEEVtext(Socket[thread].outBuf); STR_END;
             strcat(Socket[thread].outBuf,"Алгоритм ЭРВ: ");
             strcat(Socket[thread].outBuf, GETBIT(HP.dEEV.get_flags(), fEEV_Hybrid) ? "Гибрид" : "ПИД"); STR_END;
             txt_keys(thread, "eev", txt_eevControl);
             strcat(Socket[thread].outBuf,"Используемый фреон: ");
             strcat(Socket[thread].outBuf, noteFreon[HP.dEEV.get_typeFreon()]); STR_END;
             strcat(Socket[thread].outBuf,"Текущее положение: ");
#ifdef EEV_PREFER_PERCENT
			_dtoa(Socket[thread].outBuf, HP.dEEV.calc_percent(HP.dEEV.get_EEV()), 2);
#else
			_itoa(HP.dEEV.get_EEV(),Socket[thread].outBuf);
#endif
             STR_END;
             strcat(Socket[thread].outBuf,"Текущий перегрев (градусы): ");   _ftoa(Socket[thread].outBuf,(float)HP.dEEV.get_Overheat()/100.0,2); STR_END;
             strcat(Socket[thread].outBuf," - Корректировка перегрева -\r\n");
             txt_keys(thread, "eev", txt_eevCorrection);

             strcat(Socket[thread].outBuf," - Глобальные настройки -\r\n");
             txt_keys(thread, "eev", txt_eevOptions);
         }
        #else
            strcat(Socket[thread].outBuf,"\n  3.2 EEV absent \r\n");
        #endif
       sendBufferRTOS(thread,(byte*)Socket[thread].outBuf,strlen(Socket[thread].outBuf));
}

// Параметры инвертора в отчёте.
// thread задаёт веб-поток. Передаёт сформированный блок клиенту.
static void sendSettingsDrive(uint8_t thread)
{
       strcpy(Socket[thread].outBuf,"\n  3.3 Частотный преобразователь\r\n");
       if (HP.dFC.get_present())
         {
         txt_keys(thread, "fc", txt_fcFrequency);
         #ifdef FC_ANALOG_CONTROL // Аналоговое управление
              strcat(Socket[thread].outBuf," - Аналоговое управление -\r\n");
              txt_keys(thread, "fc", txt_fcDac);
          #else
             strcat(Socket[thread].outBuf," - Управление идет через Modbus - \r\n");
             txt_keys(thread, "fc", txt_fcModbus);
          #endif
	       txt_keys(thread, "fc", txt_fcPid);

           strcat(Socket[thread].outBuf," - Граничные температуры - \r\n");
	       txt_keys(thread, "fc", txt_fcProtection);

	       strcat(Socket[thread].outBuf," - Стартовые частоты - \r\n");
	       txt_keys(thread, "fc", txt_fcStart);

	       strcat(Socket[thread].outBuf," - Минимальные частоты - \r\n");
	       txt_keys(thread, "fc", txt_fcMin);

	       strcat(Socket[thread].outBuf," - Максимальные частоты - \r\n");
	       txt_keys(thread, "fc", txt_fcMax);

           strcat(Socket[thread].outBuf," - Ограничение ПИД регулятора - \r\n");
	       txt_keys(thread, "fc", txt_fcStep);
	     }
        else strcat(Socket[thread].outBuf,"FC absent \r\n");
        sendBufferRTOS(thread,(byte*)Socket[thread].outBuf,strlen(Socket[thread].outBuf));
}

// Параметры электросчётчика и датчиков потока в отчёте.
// thread задаёт веб-поток. Передаёт сформированный блок клиенту.
static void sendSettingsMeterAndFlow(uint8_t thread)
{
	uint8_t i, j;
	int16_t x;
       strcpy(Socket[thread].outBuf,"\n  3.4. Электросчетчик SDM120\r\n");
         #ifdef USE_ELECTROMETER_SDM
           txt_keys(thread, "sdm", txt_meterLimits);
        #else
           strcat(Socket[thread].outBuf,"SDM120 absent\r\n");
         #endif

        strcat(Socket[thread].outBuf,"\n  3.5. Частотные датчики потока\r\n");
        for(i=0;i<FNUMBER;i++)
           {
            strcat(Socket[thread].outBuf,HP.sFrequency[i].get_name()); if((x=8-strlen(HP.sFrequency[i].get_name()))>0) { for(j=0;j<x;j++)  strcat(Socket[thread].outBuf," "); }
            strcat(Socket[thread].outBuf,HP.sFrequency[i].get_note());  strcat(Socket[thread].outBuf,": ");
            if (HP.sFrequency[i].get_present())
            {
             strcat(Socket[thread].outBuf," Контроль мин. потока: ");  if (HP.sFrequency[i].get_checkFlow())  strcat(Socket[thread].outBuf,(char*)cOne);else strcat(Socket[thread].outBuf,(char*)cZero);
             strcat(Socket[thread].outBuf,", Минимальный поток (куб/ч)="); _ftoa(Socket[thread].outBuf,(float)HP.sFrequency[i].get_minValue()/1000.0,3);
             strcat(Socket[thread].outBuf,", Коэффициент (имп*л)=");       _ftoa(Socket[thread].outBuf,(float)HP.sFrequency[i].get_kfValue()/100.0,3);
             strcat(Socket[thread].outBuf,", Теплоемкость, Дж/(кг*град)="); _ftoa(Socket[thread].outBuf,(float)HP.sFrequency[i].get_Capacity(),3);
             strcat(Socket[thread].outBuf,", Тест (куб/ч)="); _ftoa(Socket[thread].outBuf,(float)HP.sFrequency[i].get_testValue()/1000,3);

            }
            else strcat(Socket[thread].outBuf," absent");
            STR_END;
           }

     sendBufferRTOS(thread,(byte*)Socket[thread].outBuf,strlen(Socket[thread].outBuf));
}

// Формирует текстовый отчёт о настройках в буфере веб-потока thread.
// Передаёт отчёт клиенту этого потока, значения не возвращает.
void get_txtSettings(uint8_t thread)
{
     get_Header(thread, "settings.txt");
     // Один буфер на текст аварии и на текст предупреждения, см. get_txtState.
     char warningText[160];
     const ErrorEventInfo error = HP.get_errorInfo(warningText, sizeof(warningText));
     if(error.code) sendPrintfRTOS(thread, "Состояние ТН: %s\r\nПоследняя ошибка: %d %s\r\n", HP.StateToStr(), error.code, warningText);
     else sendPrintfRTOS(thread, "Состояние ТН: %s\r\nПоследняя ошибка: -\r\n", HP.StateToStr());
     const WarningRecord warning = HP.get_lastWarning(warningText, sizeof(warningText));
     if(warning.code) sendPrintfRTOS(thread, "Последнее предупреждение: %d %s\r\n", warning.code, warningText);
     else sendPrintfRTOS(thread, "Последнее предупреждение: -\r\n");
	sendSettingsClimate(thread);
	sendSettingsOptions(thread);
	sendSettingsNetwork(thread);
	sendSettingsServices(thread);
	sendSettingsSensors(thread);
	sendSettingsRelaysAndEev(thread);
	sendSettingsDrive(thread);
	sendSettingsMeterAndFlow(thread);
}

// Выгрузка ВСЕЙ микросхемы I2C-памяти одним файлом.
//
// Кнопка "Прочитать всю EEPROM" в морде (Web/files.html) ссылается на
// settings_eeprom.bin; без этого обработчика запрос провалился бы в поиск файла на
// SD и получил 404.
//
// В отличие от settings.bin здесь отдаётся чип целиком, включая журнал и
// незанятые области, - тем и полезно при разборе неисправностей.
bool get_binEEPROM(uint8_t thread)
{
	int len;
	strcpy(Socket[thread].outBuf, WEB_HEADER_OK_CT);
	strcat(Socket[thread].outBuf, WEB_HEADER_BIN_ATTACH);
	strcat(Socket[thread].outBuf, "settings_eeprom.bin\"\r\n\r\n");
	len = strlen(Socket[thread].outBuf);
	if(sendPacketRTOS(thread, (byte*)Socket[thread].outBuf, len) != len) {
		journal.jprintf_time("CFG: не удалось начать скачивание EEPROM\n");
		return false;
	}

	const uint32_t total = I2C_JOURNAL_EEPROM_NEXT;   // размер чипа в байтах
	for(uint32_t adr = 0; adr < total; adr += W5200_MAX_LEN) {
		uint16_t n = total - adr > W5200_MAX_LEN ? W5200_MAX_LEN : (uint16_t)(total - adr);
		if(readEEPROM_I2C(adr, (byte*)Socket[thread].outBuf, n)) {
			journal.jprintf_time("CFG: ошибка чтения EEPROM по адресу 0x%X\n", (unsigned)adr);
			return false;
		}
		if(sendBufferRTOS(thread, (uint8_t*)Socket[thread].outBuf, n) != n) {
			journal.jprintf_time("CFG: скачивание EEPROM прервано на смещении %u\n", (unsigned)adr);
			return false;
		}
	}
	if(DBG_ON(DBG_CFG)) journal.jprintf_time("CFG: выгружено %u байт EEPROM\n", (unsigned)total);
	return true;
}

// Собирает настройки, профили и расписание в buffer ёмкостью capacity до отправки.
// Возвращает число подготовленных байтов либо отрицательный код.
static int32_t read_binSettings(uint8_t *buffer, uint16_t capacity)
{
	SettingsLock lock(HP.saving);
	if(!lock) return ErrorNumber(ErrorCatalog::Code::kI2C_BUSY);
	uint16_t size;
	if(readEEPROM_I2C(I2C_SETTING_EEPROM, (byte*)&size, sizeof(size))) return ErrorNumber(ErrorCatalog::Code::kSETTINGS_READ);
	if(size + sizeof(size) < NEW_OFS_VER + 1 + sizeof(uint16_t) ||
	   !settings_len_ok(size, I2C_PROFILE_EEPROM - I2C_SETTING_EEPROM) ||
	   !settings_len_ok(size, capacity)) return ErrorNumber(ErrorCatalog::Code::kSETTINGS_DATA);
	const uint16_t settingsSize = size + sizeof(size);
	memcpy(buffer, &size, sizeof(size));
	if(readEEPROM_I2C(I2C_SETTING_EEPROM + sizeof(size), buffer + sizeof(size), size)) return ErrorNumber(ErrorCatalog::Code::kSETTINGS_READ);
#ifdef LOAD_VERIFICATION
	const uint16_t settingsCRC = calc_crc16(buffer + sizeof(size), size - sizeof(uint16_t));
	if(settingsCRC != rec_hdr_tag(buffer + settingsSize - sizeof(uint16_t))) return ErrorNumber(ErrorCatalog::Code::kSETTINGS_DATA);
#endif
	const uint8_t version = buffer[NEW_OFS_VER];
	const int32_t profilesSize = HP.Prof.region_len(version);
	if(profilesSize <= 0) return profilesSize < 0 ? profilesSize : ErrorNumber(ErrorCatalog::Code::kPROFILE_DATA);
	const uint32_t scheduleOffset = settingsSize + profilesSize;
	const uint16_t scheduleCapacity = HP.Schdlr.get_data_size() + sizeof(uint16_t);
	if(scheduleOffset + scheduleCapacity > capacity) return ErrorNumber(ErrorCatalog::Code::kSETTINGS_DATA);

	uint8_t *profiles = buffer + settingsSize;
	if(readEEPROM_I2C(I2C_PROFILE_EEPROM, profiles, profilesSize)) return ErrorNumber(ErrorCatalog::Code::kPROFILE_READ);
	const uint16_t tag = rec_hdr_tag(profiles);
	if(tag == NTAG_Profile || tag == NTAG_END) {
		const uint16_t content = profilesSize - sizeof(uint16_t);
		if(calc_crc16(profiles, content) != rec_hdr_tag(profiles + content)) return ErrorNumber(ErrorCatalog::Code::kPROFILE_DATA);
	}
	const int16_t scheduleSize = HP.Schdlr.load(buffer + scheduleOffset, version);
	if(scheduleSize < 0) return scheduleSize;
	if(scheduleSize != scheduleCapacity) return ErrorNumber(ErrorCatalog::Code::kSETTINGS_DATA);
	if(DBG_ON(DBG_CFG)) journal.jprintf_time("CFG: экспорт, настройки %u, профили %u, расписание %u байт\n",
	                                        (unsigned)settingsSize, (unsigned)profilesSize, (unsigned)scheduleSize);
	return scheduleOffset + scheduleSize;
}

// Отправляет settings.bin в сокет потока thread. Возвращает true после полной отправки.
bool get_binSettings(uint8_t thread)
{
	char *buffer = Socket[thread].outBuf;
	attachmentHeader(buffer, WEB_HEADER_BIN_ATTACH, "settings.bin");
	strcat(buffer, "Ver. ");
	strcat(buffer, VERSION);
	strcat(buffer, " ");
	strcat(buffer, HEADER_BIN);
	const uint16_t headerSize = strlen(buffer);
	const int32_t dataSize = read_binSettings((uint8_t*)buffer + headerSize,
	                                         sizeof(Socket[thread].outBuf) - headerSize);
	if(dataSize < 0) {
		journal.jprintf_time("CFG: выгрузка настроек не удалась (%d)\n", (int)dataSize);
		static const char busy[] = "HTTP/1.1 503 Service Unavailable\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
		static const char failed[] = "HTTP/1.1 500 Internal Server Error\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
		sendConstRTOS(thread, dataSize == ErrorNumber(ErrorCatalog::Code::kI2C_BUSY) ? busy : failed);
		return false;
	}
	const uint16_t total = headerSize + dataSize;
	if(sendBufferRTOS(thread, (uint8_t*)buffer, total) == total) return true;
	journal.jprintf_time("CFG: скачивание настроек прервано\n");
	return false;
}

// Отправляет CSV со снимком графиков в сокет потока thread.
// Прерывает отправку при смене ревизии графика, значения не возвращает.
void get_csvChart(uint8_t thread)
{
	const uint32_t revision = HP.get_chartRevision();
	const uint16_t points = HP.get_chartRows();
	const auto source = HP.get_condensingChartSource();
	// заголовок
	attachmentHeader(Socket[thread].outBuf, WEB_HEADER_TEXT_ATTACH, "chart.csv");
	sendPacketRTOS(thread, (byte*) Socket[thread].outBuf, strlen(Socket[thread].outBuf));

	strcpy(Socket[thread].outBuf,"Point;");
	HP.get_listChart(Socket[thread].outBuf, ";");
	Socket[thread].outBuf[strlen(Socket[thread].outBuf) - 1] = '\0';
	if(revision != HP.get_chartRevision()) return;
	STR_END;
	if(sendPacketRTOS(thread, (byte*) Socket[thread].outBuf, strlen(Socket[thread].outBuf)) == 0) return; // передать пакет, при ошибке выйти

	for(uint16_t point = 0; point < points; ++point) {
		if(revision != HP.get_chartRevision()) return;
		itoa(point + 1, Socket[thread].outBuf, 10);
		constexpr uint8_t stored = CHARTS_MOD_COUNT + CHARTS_CONST_COUNT;
		for(uint8_t i = 0; i < stored + CHARTS_ONFLY_COUNT; ++i) {
			strcat(Socket[thread].outBuf, ";");
			int32_t value;
			if(HP.readChartPoint(i, point, source, value)) {
				const uint8_t decimals = i < stored ? 2 : HP.chartDecimals(HP.chartObject(i));
				dptoa(Socket[thread].outBuf + strlen(Socket[thread].outBuf), value, decimals);
			}
		}
		// Не отправляем строку, если шкала или источники изменились при расчёте.
		if(revision != HP.get_chartRevision()) return;
		STR_END;
		if(sendPacketRTOS(thread, (byte*) Socket[thread].outBuf, strlen(Socket[thread].outBuf)) == 0) return;
	}
}

// Получить индексный файл при отсутвии SD карты
// выдача массива index_noSD в index_noSD
int16_t get_indexNoSD(uint8_t thread)
{
    uint16_t n,i=0;
       if(DBG_ON(DBG_HTTP)) { journal.jprintf("WEB: встроенная страница из памяти\n"); }
   	strcpy(Socket[thread].outBuf, WEB_HEADER_OK_CT);
   	strcat(Socket[thread].outBuf, WEB_HEADER_TXT_KEEP);
   	strcat(Socket[thread].outBuf, WEB_HEADER_END);
   	sendPacketRTOS(thread, (byte*)Socket[thread].outBuf, strlen(Socket[thread].outBuf));
    n=sizeof(index_noSD);              // сколько надо передать байт
    while (n>0)                        // Пока есть не отправленные данные
      {
       if(n>=W5200_MAX_LEN)
           {
            memcpy(Socket[thread].outBuf,index_noSD+i,W5200_MAX_LEN);
            if(sendPacketRTOS(thread,(byte*)Socket[thread].outBuf,W5200_MAX_LEN)==0) return 0 ;                      // не последний пакет
            i=i+W5200_MAX_LEN;n=n-W5200_MAX_LEN;
           }
       else 
           {
            memcpy(Socket[thread].outBuf,(index_noSD+i),n);
            if(sendPacketRTOS(thread,(byte*)Socket[thread].outBuf,n)==0) return 0; else return sizeof(index_noSD);  // последний пакет
           }
     } // while (n>0)
  return n;
}   

// Выдать файл журнала в виде файла
void get_txtJournal(uint8_t thread)
{
   get_Header(thread, "journal.txt");
   sendPrintfRTOS(thread, "  Системный журнал (размер %d из %d байт)\r\n", (int)(journal.available()),JOURNAL_LEN);
   STORE_DEBUG_INFO(17);
   journal.send_Data(thread);
}

// Сгенерировать тестовый файл
#define SIZE_TEST 2*1024*1024  // размер теста в байтах, реально передается округление до целого числа sizeof(Socket[thread].outBuf)
void get_datTest(uint8_t thread)
{
   uint16_t j;
   unsigned long startTick;
   // Заголовок
   strcpy(Socket[thread].outBuf, WEB_HEADER_OK_CT);
   strcat(Socket[thread].outBuf, "application/x-binary\r\nContent-Length:");
   _itoa((SIZE_TEST/sizeof(Socket[thread].outBuf))*sizeof(Socket[thread].outBuf),Socket[thread].outBuf);  //реальный размер передачи
   strcat(Socket[thread].outBuf,"\r\nContent-Disposition: attachment; filename=\"test.dat\"\r\n\r\n");
   sendPacketRTOS(thread,(byte*)Socket[thread].outBuf,strlen(Socket[thread].outBuf));
   
   // Генерация файла используется выходной буфер
   memset(Socket[thread].outBuf,0x55,sizeof(Socket[thread].outBuf));   // Заполнение буфера
   startTick=GetTickCount();                                      // Запомнить время старта
   for(j=0;j<SIZE_TEST/sizeof(Socket[thread].outBuf);j++)  
   {
    if (sendBufferRTOS(thread,(byte*)(Socket[thread].outBuf),sizeof(Socket[thread].outBuf))==0) break;
   }
   startTick=GetTickCount()-startTick;
   journal.jprintf("Download test.dat speed:%d bytes/sec\n",(int)(SIZE_TEST*1000/startTick));

}
