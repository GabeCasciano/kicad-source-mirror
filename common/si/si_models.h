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
 * kicad-custom SI reflection analysis: line, via and part-value maths.
 *
 * Pure C++ (no wx, no board).  Units are SI throughout: m, s, Ω, F, H.
 */

#ifndef COMMON_SI_SI_MODELS_H
#define COMMON_SI_SI_MODELS_H

#include <optional>
#include <string>


/// A uniform line: characteristic impedance (Ω), delay per metre (s/m), series resistance (Ω/m)
struct SI_LINE_MODEL
{
    double z0 = 0.0;
    double tdPerM = 0.0;
    double rPerM = 0.0;
};

/// An edge-coupled pair by its modes; rPerM is the same in both
struct SI_PAIR_MODEL
{
    SI_LINE_MODEL even, odd;
};

/// Per-metre line constants
struct SI_RLGC
{
    double r = 0, l = 0, g = 0, c = 0;
};

/// Maxwell matrices of a symmetric pair: self (diagonal) and mutual (off-diagonal) terms;
/// mutual.r = mutual.g = 0, and mutual.c is negative (Maxwell form)
struct SI_MAXWELL
{
    SI_RLGC self, mutual;
};

struct SI_VIA_PARASITICS
{
    double c;   ///< F
    double l;   ///< H
};


/// L = z0·τ, C = τ/z0, R = rPerM, G = 0
SI_RLGC SiRlgc( const SI_LINE_MODEL& aLine );

/// L_e/o = Z0e/o·τe/o and C_e/o = τe/o / Z0e/o; X11 = (Xe + Xo) / 2, X12 = (Xe − Xo) / 2;
/// R on the diagonal only
SI_MAXWELL SiMaxwell( const SI_PAIR_MODEL& aPair );

/**
 * A via barrel of length @a aLengthM (pcb_calculator's via panel, panel_via_size.cpp):
 * C = 55.51 pF/m · εr · T · D1 / (D2 − D1) (pad D1, antipad D2) and
 * L = 200 nH/m · T · ( ln( 4T / d ) + 1 ) (hole d).
 */
SI_VIA_PARASITICS SiViaParasitics( double aLengthM, double aPadDiaM, double aAntipadDiaM, double aHoleDiaM,
                                   double aEpsR );

/// DC resistance per metre of a rectangular trace, ρ / ( w · t )
double SiCopperRPerM( double aWidthM, double aThicknessM, double aRho = 1.72e-8 );

/**
 * A part value as written on a footprint: "33", "33R", "4k7", "4R7", "1M" (mega), "1m" (milli),
 * "100nF", "2.2µF", "10p", "4.7 k", "100 nF".  Only the first whitespace-separated token is read
 * (joined to the next when it is a bare number and the next starts with a letter); SI prefixes
 * p n u µ m k M G; R, k or M between digits act as the decimal point; trailing F, H, R, Ω or
 * "ohm" are ignored.  Nothing for anything else ("DNP", "").
 */
std::optional<double> SiParseComponentValue( const std::string& aValue );

#endif // COMMON_SI_SI_MODELS_H
