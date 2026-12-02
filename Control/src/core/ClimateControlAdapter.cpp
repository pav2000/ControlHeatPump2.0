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

#include "HeatPump.h"

// Общие форматы прежних записей FRED и ПИД.
#define STR_REDUCED "Reduced FC"
#define STR_FREQUENCY " FC> %.2f\n"

// Собирает полностью инициализированный ClimateIn для выбранного компрессорного потребителя.
// Принимает вид потребителя; возвращает вход через in, без команд оборудованию и новых требований качества.
void HeatPump::buildClimateInput(ClimateIn &in, ClimateConsumer consumer)
{
    in = ClimateIn{};
    const bool dhw = consumer == ClimateConsumer::Dhw;
    const bool cooling = consumer == ClimateConsumer::Cooling;
	in.hp_stopped       = !dhw && (get_State() == pOFF_HP || get_State() == pSTOPING_HP);
	in.comp_on          = is_compressor_on();
	in.on_boiler        = onBoiler;
	in.backup_power     = GETBIT(Option.flags, fBackupPower);
#ifdef R4WAY
	in.r4way_check      = consumer == ClimateConsumer::Heating;
	in.r4way_on         = in.r4way_check && dRelay[R4WAY].get_Relay();
#else
	in.r4way_check      = false;
	in.r4way_on         = false;
#endif
	in.now              = Uptime_s();
	in.off_boiler       = offBoiler;
	in.start_compressor = startCompressor;
	in.fc_start_time    = dFC.get_startTime();
	in.ticks            = xTaskGetTickCount();
	in.update_pid_time  = dhw ? updatePidBoiler : updatePidTime;
	// Охлаждение сохраняет период отопления: исправление этой особенности вне этапа 4.2.
	in.pid_period_ms    = (uint32_t)(dhw ? get_timeBoiler() : get_timeHeat()) * 1000;
	in.delay_boiler_off = Option.delayBoilerOff;
	in.min_compressor_on= Option.MinCompressorOn;

	in.tcomp_max        = sTemp[TCOMP].get_maxTemp();
#ifdef PCON
	in.pcon_present     = sADC[PCON].get_present();
	in.pcon             = sADC[PCON].get_Value();
	in.pcon_max         = sADC[PCON].get_maxValue();
#else
	in.pcon_present     = false;
	in.pcon             = 0;
	in.pcon_max         = 0;
#endif
	in.power220         = getPower();

	in.fc_target        = dFC.get_target();
	in.fc_step          = dhw ? dFC.get_stepFreqBoiler() : dFC.get_stepFreq();
	in.fc_min           = dhw ? dFC.get_minFreqBoiler() : (cooling ? dFC.get_minFreqCool() : dFC.get_minFreq());
	in.fc_max           = dhw ? dFC.get_maxFreqBoiler() : (cooling ? dFC.get_maxFreqCool() : dFC.get_maxFreq());
	in.fc_max_gen       = dFC.get_maxFreqGen();
	in.fc_pid_freq_step = dFC.get_PidFreqStep();
	in.fc_pid_stop      = dFC.get_PidStop();
	in.fc_power         = dFC.get_power();
	in.fc_current       = dFC.get_current();
	in.fc_dt_temp       = dhw ? dFC.get_dtTempBoiler() : dFC.get_dtTemp();
	in.fc_dt_comp_temp  = dFC.get_dtCompTemp();


    in.max_backup_power = get_maxBackupPower();
    in.max_power = dhw ? FC_MAX_POWER_BOILER : FC_MAX_POWER;
    in.max_current = dhw ? FC_MAX_CURRENT_BOILER : FC_MAX_CURRENT;
    in.dt_con_press = FC_DT_CON_PRESS;
    in.start_pid_delay = FC_START_PID_DELAY;
    // Температуры и активный профиль читаются вместе, расчёты выполняются после восстановления IRQ.
    const uint32_t irq = irqSave();
    in.feed = sTemp[TCONOUTG].get_Temp();
    in.ret_t = sTemp[TCONING].get_Temp();
    in.tin = sTemp[TIN].get_Temp();
    in.tcomp = sTemp[TCOMP].get_Temp();
    const int16_t scheduleDelta = Schdlr.get_temp_change();
    const uint8_t hour = rtcSAM3X8.get_hours();
    if(dhw) {
        const type_boilerHP st = Prof.Boiler;
        in.tboiler = sTemp[TBOILER].get_Temp();
        in.urgent = HeatBoilerUrgently;
        irqRestore(irq);
        in.use_pid = dFC.get_present() && GETBIT(st.flags, fBoilerPID);
        in.target = ClimateDhwTarget(st, hour);
        in.turbo = GETBIT(st.flags, fTurboBoiler);
        in.add_heating = GETBIT(st.flags, fAddHeating);
        in.heater_allowed = is_BoilerHeaterAllowed();
        in.tempRBOILER = st.tempRBOILER;
        in.dAddHeat = st.dAddHeat;
        in.dTemp = st.dTemp;
        in.tempInLim = st.tempInLim;
        in.pid_target = st.tempPID;
    } else {
        const type_settingHP st = cooling ? Prof.Cool : Prof.Heat;
        const int16_t outdoor = sTemp[TOUT].get_Temp();
        irqRestore(irq);
        const bool targetReturn = GETBIT(st.flags, fTarget);
        const ClimateRequirements needs = ClimateRequirementsFor(consumer,
            TargetIsTemp1(st.Rule, targetReturn), GETBIT(st.flags, fWeather));
        in.rule = st.Rule;
        in.target_is_return = targetReturn;
        in.target = ClimateHouseTarget(st, targetReturn, cooling, hour,
                                      outdoor, scheduleDelta);
        in.dt = st.dt;
        in.dTemp = st.dTemp;
        in.dTempGen = st.dTempGen;
        in.tempInLim = st.tempInLim;
        in.tempOutLim = st.tempOutLim;
        in.pid_target = ClimatePidTarget(st, (needs.temperature & NEED_TOUT) != 0,
            outdoor, TEMP_WEATHER, MIN_WEATHER, MAX_WEATHER);
    }
}

// Применяет ClimateOut к оборудованию и журналу, сохраняя порядок побочных действий.
// Принимает вход, решение, потребителя и имя исходной обёртки ошибки; возвращает команду компрессора.
MODE_COMP HeatPump::applyClimateOutput(const ClimateIn &in, const ClimateOut &out,
                                      ClimateConsumer consumer, const char *caller)
{
	if(DBG_ON(DBG_FRED)) {
		switch(out.reduce) {
		case REDUCE_BACKUP_POWER: journal.jprintf("%s %.2f (BACKUP POWER: %.3f kW)\n", STR_REDUCED, in.fc_step/100.0, (float)in.power220/1000.0); break;
		case REDUCE_FEED:         journal.jprintf("%s %.2f (FEED: %.2f)\n",   STR_REDUCED, in.fc_step/100.0, in.feed/100.0); break;
		case REDUCE_POWER:        journal.jprintf("%s %.2f (POWER: %.3f kW)\n", STR_REDUCED, in.fc_step/100.0, in.fc_power/1000.0); break;
		case REDUCE_CURRENT:      journal.jprintf("%s %.2f (CURRENT: %.2f)\n", STR_REDUCED, in.fc_step/100.0, in.fc_current/100.0); break;
		case REDUCE_TCOMP:        journal.jprintf("%s %.2f (TCOMP: %.2f)\n",  STR_REDUCED, in.fc_step/100.0, in.tcomp/100.0); break;
		case REDUCE_PCON:         journal.jprintf("%s %.2f (PCON:  %.2f)\n",  STR_REDUCED, in.fc_step/100.0, in.pcon/100.0); break;
		default: break;
		}
	}
	if(out.touch_pid_time) (consumer == ClimateConsumer::Dhw ? updatePidBoiler : updatePidTime) = in.ticks;
	if(out.set_ret) Status.ret = out.ret;
	if(out.clear_urgent) set_HeatBoilerUrgently(false);
	if(out.set_target) {
		if(!out.target_immediate) {
			if(DBG_ON(DBG_PID)) { journal.jprintf((char*)STR_FREQUENCY, out.target/100.0); }
		}
		dFC.set_target(out.target, out.target_immediate, in.fc_min, in.fc_max);
	}
	if(out.reset_pid) resetPID();
	if(out.error != ErrorCatalog::Code::kOK) raise_Error(out.error, caller);
	return out.comp;
}
