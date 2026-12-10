/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * kicad-custom SI reflection analysis: ngspice for pcbnew.
 *
 * libngspice has one instance per process and eeschema's kiface owns it, so pcbnew runs its
 * netlists through these functions (kiface entry points KIFACE_SI_SPICE_RUN and
 * KIFACE_SI_IBIS_SUBCKT, see kiface_ids.h).  JSON in, JSON out.
 */

#ifndef EESCHEMA_SIM_SI_SPICE_SERVICE_H
#define EESCHEMA_SIM_SI_SPICE_SERVICE_H

#include <string>

class PROGRESS_REPORTER;


/**
 * Run a transient netlist and return the requested vectors.
 *
 * Request  {"netlist": str, "vectors": [str], "timeout_s": num = 60}
 * Response {"ok": bool, "error": ""|"no_simulator"|"busy"|"netlist"|"timeout"|"cancelled"|"no_results",
 *           "message": str, "log": str, "time": [num], "vectors": {name: [num]}}
 *
 * Refuses ("busy") while eeschema's simulator runs.  eeschema's reporter, state listener and
 * current plot are left as they were; the run's own plot is destroyed.
 *
 * @return the response's "ok".
 */
bool SiSpiceRun( const std::string& aRequestJson, std::string& aResponseJson, PROGRESS_REPORTER* aProgress );

/**
 * An IBIS pin as a SPICE subcircuit (KIBIS), as eeschema's simulator builds it.
 *
 * Request  {"file": str, "component": str, "pin": str, "model": str ("" = the pin's model),
 *           "role": "driver"|"receiver", "corner": "typ"|"min"|"max", "inverted": bool,
 *           "delay": s, "duration": s, "cache_dir": str ("" = the user cache's ibis folder)}
 * Response {"ok": bool, "error": ""|"request"|"no_simulator"|"busy"|"ibis", "message": str,
 *           "subckt_name": str, "subckt": str, "pins": ["GND", "PIN"]}
 *
 * A driver switches once, after "delay", and stays switched for "duration" (KIBIS's
 * rectangular waveform, one cycle).  KIBIS runs ngspice to fit the driver's waveforms, so this
 * takes the simulator as SiSpiceRun does and refuses ("busy") while eeschema's runs.
 *
 * @return the response's "ok".
 */
bool SiIbisSubckt( const std::string& aRequestJson, std::string& aResponseJson );

/**
 * The address of the SI entry point for a KIFACE_ADDR_ID (KIFACE_SI_SPICE_RUN, …), or nullptr
 * for any other id.  eeschema's KIFACE::IfaceOrAddress() asks this first.
 */
void* SiKifaceAddress( int aDataId );

#endif // EESCHEMA_SIM_SI_SPICE_SERVICE_H
