/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef QA_XSIGNALS_TEST_BOARD_H
#define QA_XSIGNALS_TEST_BOARD_H

#include <cstdint>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include <wx/string.h>

#include <board.h>
#include <drc/drc_item.h>
#include <layer_ids.h>
#include <project/xsignals_settings.h>
#include <settings/settings_manager.h>
#include <xsignals/net_chains.h>

class FOOTPRINT;
class NETINFO_ITEM;
class PCB_TRACK;
class PCB_VIA;
class ZONE;


/**
 * A board with a default project for the xSignals tests.  All coordinates in mm.
 *
 * Layout convention: 0.5 × 0.5 mm SMD rectangle pads, 0.2 mm tracks between consecutive pad
 * centres.  KiCad drops the 0.25 mm of each track end that lies inside a pad, so a series line
 * from x = 0 to x = E through k parts totals E − 0.5·(k+1) mm.
 */
struct XSIGNALS_BOARD
{
    XSIGNALS_BOARD();
    ~XSIGNALS_BOARD();

    /// The net called @a aName, created on first use.
    NETINFO_ITEM* Net( const wxString& aName );

    struct PAD_SPEC
    {
        double   x;
        double   y;
        wxString net;
        wxString pinType = wxS( "passive" );
    };

    /// A footprint with one pad per spec (numbered 1…n), placed at the first pad.
    FOOTPRINT* Part( const wxString& aRef, const std::vector<PAD_SPEC>& aPads, PCB_LAYER_ID aLayer = F_Cu );

    /// The footprint called @a aRef (BOOST_REQUIREs it exists).
    FOOTPRINT* Fp( const wxString& aRef );

    /**
     * A series line: an end pad on U1 at (0, y) and on U2 at (aEndX, y), part k (R1, R2, …
     * numbered across the board) with pads at (x_k, y) and (x_k + 1, y) between aNets[k] and
     * aNets[k+1], and tracks between consecutive pad centres.  U1 and U2 also carry a GND
     * power_in pad so they never bridge.
     */
    void AddSeriesLine( const std::vector<wxString>& aNets, double aY, const std::vector<double>& aPartX,
                        double aEndX, const wxString& aPartPrefix = wxS( "R" ) );

    /// A signal pad on the end part @a aRef (U1, U2, …; created with a GND power_in pad).
    void EndPad( const wxString& aRef, double aX, double aY, const wxString& aNet );

    PCB_TRACK* Track( double aX1, double aY1, double aX2, double aY2, const wxString& aNet,
                      PCB_LAYER_ID aLayer = F_Cu );

    /// A through via (F.Cu to B.Cu).
    PCB_VIA* Via( double aX, double aY, const wxString& aNet );

    /// A filled-area outline (copper zone) on F.Cu over the given rectangle.
    ZONE* Zone( const wxString& aNet, double aX1, double aY1, double aX2, double aY2 );

    /// Set a footprint field (created when missing).
    static void SetField( FOOTPRINT* aFootprint, const wxString& aName, const wxString& aValue );

    /// Give a footprint the static component class @a aClass.
    void SetComponentClass( FOOTPRINT* aFootprint, const wxString& aClass );

    /// Project setting + RebuildNetChains().
    void SetMode( XSIGNALS_MODE aMode );

    XSIGNALS_SETTINGS& Settings();

    /// Tuning profile "TD" on the Default netclass, time-domain tuning on, ps/mm per layer.
    void SetTimeDomainProfile( double aFCuPsPerMm, double aBCuPsPerMm );

    /// Remove every tuning profile (no time-domain tuning).
    void ClearTimeDomainProfile();

    /// Run DRC with the given rules; returns only the violations with error code @a aErrorCode.
    std::vector<DRC_ITEM> RunDrc( const std::string& aDru, int aErrorCode );

    /// The chain called @a aName (BOOST_REQUIREs it exists).
    const NET_CHAIN& Chain( const wxString& aName );

    /// Write @a aBasePath + .kicad_pcb, .kicad_pro and (if aDru is not empty) .kicad_dru.
    void Save( const wxString& aBasePath, const std::string& aDru = std::string() );

    SETTINGS_MANAGER       m_settings;
    std::unique_ptr<BOARD> m_board;

private:
    FOOTPRINT* endFootprint( const wxString& aRef, double aX, double aY );

    int m_nextPart = 1;
};


inline int64_t XsMm( double aMm )
{
    return static_cast<int64_t>( std::llround( aMm * 1e6 ) );
}

inline int64_t XsPs( double aPs )
{
    return static_cast<int64_t>( std::llround( aPs * 1e6 ) );
}


#define CHECK_IU( a, b ) BOOST_CHECK_LE( std::llabs( (int64_t) ( a ) - (int64_t) ( b ) ), 2 )
#define CHECK_AS( a, b ) BOOST_CHECK_LE( std::llabs( (int64_t) ( a ) - (int64_t) ( b ) ), 1000 )

#endif // QA_XSIGNALS_TEST_BOARD_H
