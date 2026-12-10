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
 * kicad-custom SI reflection analysis: pcbnew's client of the eeschema kiface's ngspice
 * service (eeschema/sim/si_spice_service.h).  pcbnew never links ngspice itself.
 */

#ifndef PCBNEW_SI_SI_SPICE_CLIENT_H
#define PCBNEW_SI_SI_SPICE_CLIENT_H

#include <map>
#include <string>
#include <vector>

#include <wx/string.h>

#include <si/si_circuit.h>

class KIWAY;
class PROGRESS_REPORTER;


using SI_SPICE_RUN_FN = bool ( * )( const std::string&, std::string&, PROGRESS_REPORTER* );
using SI_IBIS_SUBCKT_FN = bool ( * )( const std::string&, std::string& );


struct SI_RUN_RESULT
{
    bool     ok = false;
    wxString error;      ///< "", "no_simulator", "busy", "netlist", "timeout", "cancelled", "no_results"
    wxString message;
    wxString log;

    std::vector<double>                        time;
    std::map<std::string, std::vector<double>> vectors;   ///< by vector name, "v(<node>)"
};


std::string   SiEncodeRunRequest( const SI_CIRCUIT& aCircuit, double aTimeoutS );
SI_RUN_RESULT SiDecodeRunResponse( const std::string& aJson );

/// Simulate through the eeschema kiface; error "no_simulator" when it can't be loaded
SI_RUN_RESULT SiRunSpice( KIWAY& aKiway, const SI_CIRCUIT& aCircuit, PROGRESS_REPORTER* aProgress,
                          double aTimeoutS = 60 );

#endif // PCBNEW_SI_SI_SPICE_CLIENT_H
