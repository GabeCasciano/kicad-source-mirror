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

#ifndef TRANSLINE_CALCULATIONS_CROSS_SECTION_SOLVER_H
#define TRANSLINE_CALCULATIONS_CROSS_SECTION_SOLVER_H

#include <vector>


/**
 * Cross-section of a PCB trace, or of an edge-coupled pair, for the 2D field solver.
 *
 * The trace sits with its base (the face it was etched from) at y = 0 and its top face at
 * y = Thickness.  Dielectrics are horizontal slabs listed outwards from the trace.  All lengths
 * are in metres.
 *
 * The model is the one used by fabricators' field-solver impedance tools (e.g. Polar Si9000
 * "Coated Microstrip", "Offset Stripline" and their edge-coupled variants): trapezoidal traces,
 * any number of dielectric layers on each side, a reference plane on one or both sides, and an
 * optional conformal coating (solder mask) over a trace on an outer surface.
 */
struct TRANSLINE_CROSS_SECTION
{
    struct DIELECTRIC
    {
        double Thickness = 0.0;
        double EpsilonR = 1.0;
    };

    /// Dielectrics under the trace base, from the trace outwards
    std::vector<DIELECTRIC> Below;

    /// Dielectrics over the copper layer (starting at y = Thickness), from the trace outwards
    std::vector<DIELECTRIC> Above;

    /// A reference plane closes the stack after the last dielectric of Below / Above.  Without
    /// one the stack ends in air.  At least one plane is required.
    bool PlaneBelow = true;
    bool PlaneAbove = false;

    /// Permittivity around the trace inside the copper layer: the resin of the prepreg pressed
    /// around an inner-layer trace, or air (1.0) on an outer layer
    double FillEpsilonR = 1.0;

    double Thickness = 0.0; ///< Copper thickness
    double WidthBase = 0.0; ///< Width of the trace base (y = 0)
    double WidthTop = 0.0;  ///< Width of the top face; etching makes it narrower than the base
    double Gap = 0.0;       ///< Edge-to-edge gap between the bases of a differential pair

    /// Conformal coating (solder mask) over a trace on an outer surface (no dielectric and no
    /// plane above).  Thicknesses are measured from the surface they cover.
    double CoatOverSubstrate = 0.0;  ///< C1: on the bare dielectric beside the trace
    double CoatOverTrace = 0.0;      ///< C2: on the top face and sides of the trace
    double CoatBetweenTraces = -1.0; ///< C3: on the dielectric between the traces of a pair (< 0: C1)
    double CoatEpsilonR = 1.0;
};


/// Propagation mode solved for
enum class TRANSLINE_MODE
{
    SINGLE, ///< One trace on its own (Gap ignored)
    ODD,    ///< Pair driven differentially; Z0 is the odd-mode impedance of one trace
    EVEN    ///< Pair driven in common; Z0 is the even-mode impedance of one trace
};


struct TRANSLINE_FIELD_RESULT
{
    bool   Valid = false;
    double Z0 = 0.0;          ///< Characteristic impedance of the mode, ohms
    double EpsilonEff = 0.0;  ///< Effective permittivity of the mode
    double Capacitance = 0.0; ///< Capacitance per length of one trace, F/m
    double Inductance = 0.0;  ///< Inductance per length of one trace, H/m
};


/**
 * Quasi-static (TEM) 2D field solver for PCB transmission line cross-sections.
 *
 * Solves Laplace's equation div( eps grad V ) = 0 on a graded rectilinear finite-difference
 * mesh (box integration, so dielectric interfaces need no special treatment), once with the
 * dielectrics and once in vacuum.  From the two capacitances per length C and C0:
 *
 *     Z0 = 1 / ( c0 sqrt( C C0 ) ),   eps_eff = C / C0
 *
 * This is the standard quasi-static method; see e.g. D. M. Pozar, "Microwave Engineering",
 * 4th ed., section 3.8 (finite-difference solution of a transmission line cross-section), and
 * C. Wei, R. F. Harrington, J. R. Mautz, T. K. Sarkar, "Multiconductor Transmission Lines in
 * Multilayered Dielectric Media", IEEE Trans. MTT 32(4), 1984, for the C / C0 formulation.
 *
 * Losses and dispersion are not modelled (the quasi-static limit, as in fabricators' tools).
 */
class TRANSLINE_FIELD_SOLVER
{
public:
    TRANSLINE_FIELD_RESULT Solve( const TRANSLINE_CROSS_SECTION& aSection, TRANSLINE_MODE aMode ) const;

    /**
     * Mesh density: the number of mesh cells across the smallest feature of the cross-section
     * (trace width, thickness, gap or dielectric height).  Higher is slower and more accurate.
     */
    void SetMeshDensity( double aCellsPerFeature ) { m_cellsPerFeature = aCellsPerFeature; }

private:
    double m_cellsPerFeature = 8.0;
};

#endif // TRANSLINE_CALCULATIONS_CROSS_SECTION_SOLVER_H
