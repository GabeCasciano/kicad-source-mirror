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

/**
 * @file pdn_test_utils.h
 * kicad-custom PDN IR drop: synthetic geometry, problems and boards shared by the Pdn* suites.
 */

#ifndef PDN_TEST_UTILS_H
#define PDN_TEST_UTILS_H

#include <memory>

#include <geometry/shape_poly_set.h>
#include <math/vector2d.h>
#include <zones.h>
#include <project/pdn_settings.h>

#include <pdn/pdn_mesher.h>
#include <pdn/pdn_problem.h>


class BOARD;
class PAD;
class ZONE;


namespace PDN_TEST
{

/// Test stackups: S2 = F.Cu 35 um / core 1.53 mm / B.Cu 35 um.
/// S4 = F.Cu 35 um / 0.2 mm / In1 35 um / 1.0 mm / In2 35 um / 0.2 mm / B.Cu 35 um.
enum class STACKUP
{
    S2,
    S4
};

/// Set the board's copper layer count and a stackup with exactly these thicknesses.
void SetStackup( BOARD& aBoard, STACKUP aStackup );

/// Copper sheet resistance at 35 um and rho = 1.72e-8 ohm m: 0.491429 mohm per square.
constexpr double RHO = 1.72e-8;
constexpr double T35 = 0.035;   ///< mm

/// Axis-aligned rectangle, corners in mm.
SHAPE_POLY_SET Rect( double aX0, double aY0, double aX1, double aY1 );

/// Regular polygon of aSegments sides inscribed in the circle (centre and radius in mm).
SHAPE_POLY_SET Disc( const VECTOR2D& aCentreMm, double aRadiusMm, int aSegments = 720 );

/// Disc of aOuterMm with a hole of aInnerMm (both inscribed aSegments-gons).
SHAPE_POLY_SET Ring( const VECTOR2D& aCentreMm, double aInnerMm, double aOuterMm, int aSegments = 720 );

/// F.Cu strip 52 x 10 mm, t = 35 um; anchor 0 = [0,1] x [0,10], anchor 1 = [51,52] x [0,10].
PDN_LAYER_GEOMETRY StripLayer();

/// StripLayer with a 3.3 V source on anchor 0 and a 1 A sink on anchor 1 (R = 2.4571 mohm).
PDN_PROBLEM StripProblem();

/// Copper disc r = 11 mm (720-gon) at the origin; source disc r = 1 mm (anchor 0, 3.3 V); sink
/// ring 10..11 mm (anchor 1, 1 A).  R = rho ln(10) / (2 pi t) = 0.180093 mohm.
PDN_PROBLEM AnnulusProblem();

/// L of width 5 mm: corner square [0,5]^2, arms 20 mm beyond it along +x and +y, and 1 mm
/// full-width end anchors (0: 3.3 V source, 1: 1 A sink).  R / R_sq = 8 + 0.559.
PDN_PROBLEM LBendProblem();

/// F.Cu strip (source anchor 0 at [0,1], anchor 1 at [51,52]); a barrel of 1.33879 mohm to
/// B.Cu anchor 2 at [51,52]; B.Cu strip back to the 1 A sink, anchor 3 at [0,1].
PDN_PROBLEM TwoLayerBarrelProblem();

/// One mesh per layer of the problem.
std::vector<PDN_MESH> MeshProblem( const PDN_PROBLEM& aProblem, double aMaxEdgeMm = 0.5,
                                   double aMinAngleDeg = 20.0 );

/// One-terminal port on one anchor.
PDN_TERMINAL Terminal( int aAnchor, const wxString& aPad = wxS( "1" ) );

/// A footprint aRef at aCentreMm with one rectangular SMD pad "1" (or aNumber) of aSizeMm on
/// aLayer (F_Cu or B_Cu) and net aNetCode.
PAD* AddSmdPad( BOARD& aBoard, const wxString& aRef, const VECTOR2D& aCentreMm, const VECTOR2D& aSizeMm,
                PCB_LAYER_ID aLayer, int aNetCode, const wxString& aNumber = wxS( "1" ) );

/// A net-aNetCode zone on aLayer over the rectangle (mm), not yet filled.
ZONE* AddZone( BOARD& aBoard, PCB_LAYER_ID aLayer, int aNetCode, double aX0, double aY0, double aX1, double aY1,
               ZONE_CONNECTION aConnection = ZONE_CONNECTION::FULL );

/// S2; +3V3 zone 52 x 10 mm on F.Cu; U1 pad "1" 1 x 10 mm at x = 0.5, U2 pad "1" at x = 51.5;
/// zones filled.
std::unique_ptr<BOARD> MakeStripBoard( ZONE_CONNECTION aConnection = ZONE_CONNECTION::FULL );

/// S2; U1 SMD pad on F.Cu and U2 SMD pad on B.Cu, both at the origin (1 x 1 mm for one via,
/// 2 x 2 mm for four); +3V3 vias 0.3 / 0.6 mm at the origin or at (+-0.5, +-0.5).
std::unique_ptr<BOARD> MakeViaBoard( int aVias );

/// The strip board plus an identical GND strip on B.Cu; U1 and U2 each have pad "1" (+3V3,
/// F.Cu) and pad "2" (GND, B.Cu) at the strip ends.
std::unique_ptr<BOARD> MakeReturnStripBoard();

/// The +3V3 strip with source U1 pad "1" over x = [0, 1] and sink U2 with pad "1" over
/// [25.5, 26.5] and pad "2" over [51, 52], all full width.
std::unique_ptr<BOARD> MakeTwoPadSinkBoard();

/**
 * S4.  F.Cu +3V3 zone 40 x 30 mm made of two 18 x 30 mm halves joined by a 4 mm long, 3 mm wide
 * neck; B.Cu +3V3 zone 40 x 30 mm; 16 +3V3 stitching vias (0.3 / 0.6 mm); 12 GND vias through
 * both zones (clearance holes), tied by a GND zone on In1.Cu.  Source U1: 2 x 4 mm pad at the
 * left edge; sinks U2 / U3 / U4: 2 x 2 mm pads on the right half.  Edge.Cuts 2 mm outside.
 * Zones filled.
 */
std::unique_ptr<BOARD> MakePlaneBoard();

/// A setup entry for footprint aRef (its UUID filled in from the board)
PDN_PART_SETTINGS Part( const BOARD& aBoard, const wxString& aRef, double aValue,
                        std::vector<wxString> aPads = {} );

/// The strip boards' analysis: +3V3, source U1 at 3.3 V, sink U2 at aAmps, no return
PDN_ANALYSIS_SETTINGS StripSettings( const BOARD& aBoard, double aAmps = 1.0 );

/// The plane board's analysis "3V3": U1 at 3.3 V, U2 / U3 / U4 at 0.5 / 1.0 / 1.5 A, no return
PDN_ANALYSIS_SETTINGS PlaneSettings( const BOARD& aBoard );

PAD* FindPad( const BOARD& aBoard, const wxString& aRef, const wxString& aNumber );

} // namespace PDN_TEST

#endif // PDN_TEST_UTILS_H
