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
 * kicad-custom SI reflection analysis: IBIS pins as subcircuits.
 */

#ifndef PCBNEW_SI_SI_IBIS_PROVIDER_H
#define PCBNEW_SI_SI_IBIS_PROVIDER_H

#include <map>
#include <mutex>
#include <optional>
#include <string>

#include <wx/string.h>

#include <si/si_circuit.h>
#include <si/si_setup.h>

class KIWAY;
class PROJECT;


/// Where the circuit builder gets IBIS subcircuits from
class SI_IBIS_PROVIDER
{
public:
    virtual ~SI_IBIS_PROVIDER() = default;

    /**
     * The subcircuit (pins GND, PIN) of pin @a aPin of @a aRef's component: a driver switching
     * once after @a aDelay (falling if @a aInverted) for @a aDuration, or a receiver.  Its nodes
     * are left for the caller.  Nothing, and *aError says why, when it can't be built.
     */
    virtual std::optional<SI_SUBCKT> Subckt( const SI_IBIS_REF& aRef, const wxString& aPin, bool aDriver,
                                             bool aInverted, double aDelay, double aDuration,
                                             wxString* aError ) const = 0;
};


/// The full path of an IBIS file: environment variables expanded, relative to the project folder
wxString SiResolveIbisPath( const wxString& aFile, const PROJECT& aProject );


/// KIBIS in the eeschema kiface (KIFACE_SI_IBIS_SUBCKT); results are memoised
class SI_KIWAY_IBIS_PROVIDER : public SI_IBIS_PROVIDER
{
public:
    SI_KIWAY_IBIS_PROVIDER( KIWAY& aKiway, const PROJECT& aProject );

    std::optional<SI_SUBCKT> Subckt( const SI_IBIS_REF& aRef, const wxString& aPin, bool aDriver, bool aInverted,
                                     double aDelay, double aDuration, wxString* aError ) const override;

private:
    KIWAY&         m_kiway;
    const PROJECT& m_project;

    mutable std::mutex                       m_mutex;
    mutable std::map<std::string, SI_SUBCKT> m_cache;   ///< by request
};

#endif // PCBNEW_SI_SI_IBIS_PROVIDER_H
