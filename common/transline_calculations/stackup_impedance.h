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

#ifndef TRANSLINE_CALCULATIONS_STACKUP_IMPEDANCE_H
#define TRANSLINE_CALCULATIONS_STACKUP_IMPEDANCE_H

#include <optional>
#include <vector>

#include <transline_calculations/cross_section_solver.h>


/**
 * Stackup-driven trace impedance: Z0 / Zdiff and delay of a trace or edge-coupled pair on one
 * copper layer of a board stackup, and the width that gives a target impedance.
 *
 * Plain data in, plain data out (SI units: metres, seconds, ohms), no board or UI types, so the
 * board setup, the router and DRC can all call it.  The caller maps BOARD_STACKUP onto
 * IMPEDANCE_STACKUP (one DIELECTRIC item per dielectric sub-layer).
 *
 * Computed with TRANSLINE_FIELD_SOLVER, the same kind of quasi-static field solve that
 * fabricators' calculators use (JLCPCB's runs Polar Si9000): trapezoidal traces, solder mask
 * over outer-layer traces (coated microstrip), offset striplines with different dielectrics
 * on each side.
 */
namespace STACKUP_IMPEDANCE
{

/// One item of a board stackup
struct IMPEDANCE_STACKUP_ITEM
{
    enum class TYPE
    {
        COPPER,
        DIELECTRIC,
        SOLDERMASK
    };

    TYPE   Type = TYPE::DIELECTRIC;
    double Thickness = 0.0;   ///< metres
    double EpsilonR = 1.0;    ///< dielectric and solder mask only
    double LossTangent = 0.0; ///< dielectric and solder mask only; not used by the static solve

    /// Dielectric only: a core (copper foil bonded to it) rather than a prepreg.  An inner-layer
    /// trace sits on its core, and the prepreg on its other side fills around it.
    bool IsCore = false;
};


/// A board stackup and the fabricator's process parameters that the impedance depends on
struct IMPEDANCE_STACKUP
{
    /// Every item from the top of the board to the bottom: solder mask, copper, dielectrics,
    /// copper, ..., solder mask.  Copper layers are numbered 0 (top) to n-1 (bottom) in order.
    std::vector<IMPEDANCE_STACKUP_ITEM> Items;

    /// Etch factor: the trace's top face is this much narrower than its base (the drawn width)
    double EtchReduction = 0.0;

    /// Solder mask thickness on the top face and sides of an outer-layer trace (< 0: the same as
    /// the mask item's thickness, which is the thickness on the bare dielectric)
    double SolderMaskOverTrace = -1.0;

    /// Solder mask thickness on the dielectric between the traces of a pair (< 0: the same as
    /// the mask item's thickness)
    double SolderMaskBetweenTraces = -1.0;

    /// Field solver mesh density, see TRANSLINE_FIELD_SOLVER::SetMeshDensity
    double MeshDensity = 8.0;
};


/// A trace (or an edge-coupled pair) on one copper layer
struct IMPEDANCE_LINE
{
    int SignalLayer = 0;      ///< copper layer number of the trace (0 = top)
    int TopReference = -1;    ///< reference plane above the trace (copper layer number, -1: none)
    int BottomReference = -1; ///< reference plane below the trace (copper layer number, -1: none)

    double Width = 0.0; ///< drawn (base) width, metres
    double Gap = 0.0;   ///< edge-to-edge gap of a differential pair, metres; 0: single trace
};


struct IMPEDANCE_RESULT
{
    bool Valid = false;

    double Z0 = 0.0;      ///< single trace: its impedance; pair: odd-mode impedance of one trace
    double Zdiff = 0.0;   ///< pair only: differential impedance (2 Zodd)
    double Zcommon = 0.0; ///< pair only: common-mode impedance (Zeven / 2)
    double Zeven = 0.0;   ///< pair only: even-mode impedance of one trace

    double EpsilonEff = 0.0;       ///< of the single trace, or of the pair's odd mode
    double PropagationDelay = 0.0; ///< s/m, of the single trace, or of the pair's odd mode

    double EpsilonEffEven = 0.0;       ///< pair: of the even mode; single: EpsilonEff
    double PropagationDelayEven = 0.0; ///< s/m; pair: of the even mode; single: PropagationDelay
};


/**
 * The cross-section seen by a trace on aLine.SignalLayer, oriented with the trace base (the face
 * etched from the foil) at y = 0.  Dielectrics up to each reference plane; on a side without one,
 * every item to the board surface (other copper layers count as dielectric) and then air.
 *
 * @return nothing if the line or the stackup is not usable (bad layer numbers, a reference on the
 *         wrong side of the signal layer, no reference at all, non-physical thicknesses).
 */
std::optional<TRANSLINE_CROSS_SECTION> BuildCrossSection( const IMPEDANCE_STACKUP& aStackup,
                                                          const IMPEDANCE_LINE&    aLine );

/// Impedance and delay of aLine (a pair when aLine.Gap > 0)
IMPEDANCE_RESULT Analyse( const IMPEDANCE_STACKUP& aStackup, const IMPEDANCE_LINE& aLine );

/**
 * Drawn width that gives aTargetImpedance: Z0 for a single trace, Zdiff for a pair at
 * aLine.Gap (aLine.Width is ignored).  Brackets the width, then closes in on it by false
 * position (Illinois) on the forward model: typically 8 to 12 field solves.
 *
 * @return nothing if the target can't be reached by any width the stackup allows.
 */
std::optional<double> SolveWidth( const IMPEDANCE_STACKUP& aStackup, const IMPEDANCE_LINE& aLine,
                                  double aTargetImpedance );

/**
 * Edge-to-edge gap that gives a pair of width aLine.Width the differential impedance
 * aTargetZdiff (aLine.Gap is ignored).  Zdiff rises with the gap towards twice the single-trace
 * Z0; the gap is bracketed between 0.02 and 20 times the height to the nearest plane and found
 * by false position (Illinois), as in SolveWidth.
 *
 * @return nothing if no gap in that range gives the target.
 */
std::optional<double> SolveGap( const IMPEDANCE_STACKUP& aStackup, const IMPEDANCE_LINE& aLine,
                                double aTargetZdiff );

} // namespace STACKUP_IMPEDANCE

#endif // TRANSLINE_CALCULATIONS_STACKUP_IMPEDANCE_H
