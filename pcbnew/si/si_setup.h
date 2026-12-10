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
 * kicad-custom SI reflection analysis: what to simulate on a net — its endpoints, their models
 * and the stimulus.
 */

#ifndef PCBNEW_SI_SI_SETUP_H
#define PCBNEW_SI_SI_SETUP_H

#include <map>
#include <optional>
#include <set>
#include <vector>

#include <nlohmann/json_fwd.hpp>
#include <wx/string.h>

class BOARD;
class FOOTPRINT;
class PAD;
struct SI_TOPOLOGY;


enum class SI_ROLE
{
    DRIVER,
    RECEIVER,
    OFF
};


enum class SI_MODEL_KIND
{
    SIMPLE,
    IBIS
};


struct SI_IBIS_REF
{
    wxString file, component, model;
    wxString corner = wxT( "typ" );
};


struct SI_ENDPOINT
{
    wxString              pad;     ///< "U1-4"; in a pair, the P pad (its footprint's N pad follows it)
    SI_ROLE               role = SI_ROLE::RECEIVER;
    SI_MODEL_KIND         kind = SI_MODEL_KIND::SIMPLE;
    double                rs = 25.0;      ///< Ω, driver
    double                cIn = 2e-12;    ///< F, receiver
    std::optional<double> rTerm;          ///< Ω to vTerm, receiver
    double                vTerm = 0.0;
    std::optional<double> rDiff;          ///< Ω across P and N, receiver in a pair
    SI_IBIS_REF           ibis;
};


struct SI_SETUP
{
    wxString                   net;             ///< the net (in a pair, the P net)
    bool                       diffPair = false;
    std::vector<SI_ENDPOINT>   endpoints;
    std::map<wxString, double> seriesValues;    ///< reference → value, overriding the footprint's
    bool                       rising = true;
    double                     vHigh = 3.3;
    double                     tr = 500e-12;    ///< 10–90 %
    bool                       copperLoss = true;
};


/// A 2-pin part a net continues through (feature 4's chain bridges)
struct SI_SERIES_PART
{
    const FOOTPRINT* part = nullptr;
    const PAD*       a = nullptr;
    const PAD*       b = nullptr;
};


/// The nets simulated together, and the series parts joining them
struct SI_CHAIN
{
    std::vector<int>            netCodes;
    std::vector<SI_SERIES_PART> parts;
};


/**
 * The nets of @a aChain on @a aNet's side: @a aNet and the nets joined to it through series
 * parts.  In a pair, the P side; the rest of the chain is the N side.
 */
std::set<int> SiSideNets( const BOARD& aBoard, const SI_CHAIN& aChain, const wxString& aNet );


/**
 * Every pad of the net (in a pair, of its P side) except series parts' pads, in natural order.
 * The driver is a pad of the footprint with the most pads (ties: the lowest reference); every
 * other pad is a receiver.
 */
SI_SETUP SiDefaultSetup( const BOARD& aBoard, const SI_TOPOLOGY& aTopology, const SI_CHAIN& aChain,
                         const wxString& aNet, bool aDiffPair );

/**
 * The project file's "kicad_custom_si" section:
 * {"version": 1, "setups": [{"net", "diff_pair", "rising", "v_high", "tr", "copper_loss",
 *  "series": {ref: value}, "endpoints": [{"pad", "role", "model", "rs", "c_in", "r_term"|null,
 *  "v_term", "r_diff"|null, "ibis": {"file", "component", "model", "corner"}}]}]}
 */
nlohmann::json SiSetupsToJson( const std::vector<SI_SETUP>& aSetups );

/// The setups in a "kicad_custom_si" section; none (and *aWarning) for a newer version
std::vector<SI_SETUP> SiSetupsFromJson( const nlohmann::json& aJson, wxString* aWarning );

#endif // PCBNEW_SI_SI_SETUP_H
