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

#include <transline_calculations/stackup_impedance.h>
#include <transline_calculations/units.h>

#include <algorithm>
#include <cmath>
#include <limits>


namespace TC = TRANSLINE_CALCULATIONS;


namespace STACKUP_IMPEDANCE
{

namespace
{

using ITEM = IMPEDANCE_STACKUP_ITEM;

/// Everything between the signal layer and its reference plane (or the board surface) on one side
struct SIDE
{
    std::vector<TRANSLINE_CROSS_SECTION::DIELECTRIC> Slabs;

    bool        Plane = false;
    bool        Surface = false;          ///< no plane, and no dielectric before the board surface
    const ITEM* First = nullptr;          ///< first non-empty item next to the signal layer
};


bool isUsable( const ITEM& aItem )
{
    if( !std::isfinite( aItem.Thickness ) || aItem.Thickness < 0.0 )
        return false;

    if( aItem.Type != ITEM::TYPE::COPPER && aItem.Thickness > 0.0 )
        return std::isfinite( aItem.EpsilonR ) && aItem.EpsilonR >= 1.0;

    return true;
}


/**
 * Walk from the signal layer item aSignal in direction aStep (-1 up, +1 down) to the copper
 * layer aReference, or to the end of the stackup when aReference is -1.
 */
std::optional<SIDE> collectSide( const IMPEDANCE_STACKUP& aStackup, size_t aSignal, int aStep,
                                 int aReference, const std::vector<int>& aCopperNumber )
{
    SIDE   side;
    double lastEpsR = 1.0;

    for( long k = (long) aSignal + aStep; k >= 0 && k < (long) aStackup.Items.size(); k += aStep )
    {
        const ITEM& item = aStackup.Items[k];

        if( item.Type == ITEM::TYPE::COPPER )
        {
            if( !side.First )
                return std::nullopt; // no dielectric between the trace and this copper

            if( aReference >= 0 && aCopperNumber[k] == aReference )
            {
                side.Plane = true;
                break;
            }

            // A copper layer that isn't a plane for this trace: count its thickness as the
            // dielectric around it
            if( item.Thickness > 0.0 )
                side.Slabs.push_back( { item.Thickness, lastEpsR } );

            continue;
        }

        if( item.Thickness <= 0.0 )
            continue;

        if( !side.First )
            side.First = &item;

        side.Slabs.push_back( { item.Thickness, item.EpsilonR } );
        lastEpsR = item.EpsilonR;
    }

    if( aReference >= 0 && !side.Plane )
        return std::nullopt;

    side.Surface = !side.Plane && ( !side.First || side.First->Type == ITEM::TYPE::SOLDERMASK );

    return side;
}


struct LINE_MODEL
{
    TRANSLINE_CROSS_SECTION Section;
    bool                    Pair = false;
};


/// Impedance of the mode that a target refers to: Z0 of a single trace, Zdiff of a pair
double targetImpedance( const TRANSLINE_FIELD_SOLVER& aSolver, const LINE_MODEL& aModel )
{
    const TRANSLINE_FIELD_RESULT r =
            aSolver.Solve( aModel.Section, aModel.Pair ? TRANSLINE_MODE::ODD : TRANSLINE_MODE::SINGLE );

    if( !r.Valid )
        return std::numeric_limits<double>::quiet_NaN();

    return aModel.Pair ? 2.0 * r.Z0 : r.Z0;
}

} // namespace


std::optional<TRANSLINE_CROSS_SECTION> BuildCrossSection( const IMPEDANCE_STACKUP& aStackup,
                                                          const IMPEDANCE_LINE&    aLine )
{
    std::vector<int>    copperNumber( aStackup.Items.size(), -1 );
    std::vector<size_t> copperItems;

    for( size_t i = 0; i < aStackup.Items.size(); ++i )
    {
        if( !isUsable( aStackup.Items[i] ) )
            return std::nullopt;

        if( aStackup.Items[i].Type == ITEM::TYPE::COPPER )
        {
            copperNumber[i] = (int) copperItems.size();
            copperItems.push_back( i );
        }
    }

    const int copperCount = (int) copperItems.size();

    if( aLine.SignalLayer < 0 || aLine.SignalLayer >= copperCount )
        return std::nullopt;

    if( aLine.TopReference < 0 && aLine.BottomReference < 0 )
        return std::nullopt;

    if( aLine.TopReference >= aLine.SignalLayer
        || ( aLine.BottomReference >= 0
             && ( aLine.BottomReference <= aLine.SignalLayer || aLine.BottomReference >= copperCount ) ) )
    {
        return std::nullopt;
    }

    const double thickness = aStackup.Items[copperItems[aLine.SignalLayer]].Thickness;
    const double etch = std::max( 0.0, aStackup.EtchReduction );
    const double widthTop = thickness > 0.0 ? aLine.Width - etch : aLine.Width;

    if( !std::isfinite( aLine.Width ) || !( aLine.Width > 0.0 ) || !( widthTop > 0.0 ) )
        return std::nullopt;

    if( !std::isfinite( aLine.Gap ) || aLine.Gap < 0.0 )
        return std::nullopt;

    const size_t        signal = copperItems[aLine.SignalLayer];
    std::optional<SIDE> up = collectSide( aStackup, signal, -1, aLine.TopReference, copperNumber );
    std::optional<SIDE> down = collectSide( aStackup, signal, 1, aLine.BottomReference, copperNumber );

    if( !up || !down || ( up->Surface && down->Surface ) )
        return std::nullopt;

    // The trace base is the face etched from the foil: on an outer layer it faces into the
    // board, on an inner layer it sits on its core, and the prepreg on the other side is
    // pressed around it
    bool baseUp;

    if( up->Surface || down->Surface )
        baseUp = down->Surface;
    else
        baseUp = up->First->IsCore && !down->First->IsCore;

    SIDE& base = baseUp ? *up : *down;
    SIDE& face = baseUp ? *down : *up;

    TRANSLINE_CROSS_SECTION cs;
    cs.Below = base.Slabs;
    cs.PlaneBelow = base.Plane;
    cs.Thickness = thickness;
    cs.WidthBase = aLine.Width;
    cs.WidthTop = widthTop;
    cs.Gap = aLine.Gap;

    if( face.Surface )
    {
        // Outer layer: air around the trace, and the solder mask (if any) as a conformal coat
        cs.FillEpsilonR = 1.0;
        cs.PlaneAbove = false;

        if( face.First && face.First->Type == ITEM::TYPE::SOLDERMASK )
        {
            const double c1 = face.First->Thickness;

            cs.CoatOverSubstrate = c1;
            cs.CoatOverTrace = aStackup.SolderMaskOverTrace >= 0.0 ? aStackup.SolderMaskOverTrace : c1;
            cs.CoatBetweenTraces =
                    aStackup.SolderMaskBetweenTraces >= 0.0 ? aStackup.SolderMaskBetweenTraces : c1;
            cs.CoatEpsilonR = face.First->EpsilonR;
        }
    }
    else
    {
        cs.FillEpsilonR = face.First->EpsilonR;
        cs.Above = face.Slabs;
        cs.PlaneAbove = face.Plane;
    }

    return cs;
}


IMPEDANCE_RESULT Analyse( const IMPEDANCE_STACKUP& aStackup, const IMPEDANCE_LINE& aLine )
{
    IMPEDANCE_RESULT result;

    const std::optional<TRANSLINE_CROSS_SECTION> cs = BuildCrossSection( aStackup, aLine );

    if( !cs )
        return result;

    TRANSLINE_FIELD_SOLVER solver;
    solver.SetMeshDensity( aStackup.MeshDensity );

    if( aLine.Gap > 0.0 )
    {
        const TRANSLINE_FIELD_RESULT odd = solver.Solve( *cs, TRANSLINE_MODE::ODD );
        const TRANSLINE_FIELD_RESULT even = solver.Solve( *cs, TRANSLINE_MODE::EVEN );

        if( !odd.Valid || !even.Valid )
            return result;

        result.Z0 = odd.Z0;
        result.Zdiff = 2.0 * odd.Z0;
        result.Zeven = even.Z0;
        result.Zcommon = 0.5 * even.Z0;
        result.EpsilonEff = odd.EpsilonEff;
        result.EpsilonEffEven = even.EpsilonEff;
    }
    else
    {
        const TRANSLINE_FIELD_RESULT single = solver.Solve( *cs, TRANSLINE_MODE::SINGLE );

        if( !single.Valid )
            return result;

        result.Z0 = single.Z0;
        result.EpsilonEff = single.EpsilonEff;
        result.EpsilonEffEven = single.EpsilonEff;
    }

    result.PropagationDelay = std::sqrt( result.EpsilonEff ) / TC::C0;
    result.PropagationDelayEven = std::sqrt( result.EpsilonEffEven ) / TC::C0;
    result.Valid = true;

    return result;
}


std::optional<double> SolveWidth( const IMPEDANCE_STACKUP& aStackup, const IMPEDANCE_LINE& aLine,
                                  double aTargetImpedance )
{
    if( !std::isfinite( aTargetImpedance ) || !( aTargetImpedance > 0.0 ) )
        return std::nullopt;

    const double etch = std::max( 0.0, aStackup.EtchReduction );

    // The dielectric height to the nearest plane sets the scale of useful widths
    IMPEDANCE_LINE probe = aLine;
    probe.Width = etch + 1e-3;

    const std::optional<TRANSLINE_CROSS_SECTION> probeSection = BuildCrossSection( aStackup, probe );

    if( !probeSection )
        return std::nullopt;

    auto heightTo = [&]( bool aPlane, const std::vector<TRANSLINE_CROSS_SECTION::DIELECTRIC>& aSlabs )
    {
        double h = 0.0;

        for( const TRANSLINE_CROSS_SECTION::DIELECTRIC& d : aSlabs )
            h += d.Thickness;

        return aPlane ? h : std::numeric_limits<double>::infinity();
    };

    const double hRef = std::min( heightTo( probeSection->PlaneBelow, probeSection->Below ),
                                  heightTo( probeSection->PlaneAbove, probeSection->Above ) );

    if( !std::isfinite( hRef ) || !( hRef > 0.0 ) )
        return std::nullopt;

    TRANSLINE_FIELD_SOLVER solver;
    solver.SetMeshDensity( aStackup.MeshDensity );

    LINE_MODEL model;
    model.Section = *probeSection;
    model.Pair = aLine.Gap > 0.0;

    // Impedance falls as the trace widens.  Work in u = ln( width - etch ), where it is smooth.
    auto impedanceAt = [&]( double aU )
    {
        const double width = etch + std::exp( aU );
        model.Section.WidthBase = width;
        model.Section.WidthTop = model.Section.Thickness > 0.0 ? width - etch : width;
        return targetImpedance( solver, model );
    };

    double uLo = std::log( std::max( 0.01 * hRef, 1e-6 ) );
    double uHi = std::log( 2.0 * hRef );
    double zLo = impedanceAt( uLo );
    double zHi = impedanceAt( uHi );

    if( !std::isfinite( zLo ) || zLo < aTargetImpedance )
        return std::nullopt;

    while( std::isfinite( zHi ) && zHi > aTargetImpedance )
    {
        if( uHi > std::log( 200.0 * hRef ) )
            return std::nullopt;

        uLo = uHi;
        zLo = zHi;
        uHi += std::log( 4.0 );
        zHi = impedanceAt( uHi );
    }

    if( !std::isfinite( zHi ) )
        return std::nullopt;

    // Bracketed: false position on ln Z (Illinois variant), which keeps the bracket like a
    // bisection but converges in a handful of field solves
    double fLo = std::log( zLo / aTargetImpedance );
    double fHi = std::log( zHi / aTargetImpedance );
    double uBest = std::abs( fLo ) < std::abs( fHi ) ? uLo : uHi;
    double fBest = std::min( std::abs( fLo ), std::abs( fHi ) );
    int    side = 0;

    for( int iter = 0; iter < 60 && fBest > 1e-5 && uHi - uLo > 1e-7; ++iter )
    {
        double u = uLo + ( uHi - uLo ) * fLo / ( fLo - fHi );

        if( !( u > uLo && u < uHi ) )
            u = 0.5 * ( uLo + uHi );

        const double z = impedanceAt( u );

        if( !std::isfinite( z ) )
            return std::nullopt;

        const double f = std::log( z / aTargetImpedance );

        if( std::abs( f ) < fBest )
        {
            fBest = std::abs( f );
            uBest = u;
        }

        if( f > 0.0 )
        {
            uLo = u;
            fLo = f;

            if( side == -1 )
                fHi *= 0.5;

            side = -1;
        }
        else
        {
            uHi = u;
            fHi = f;

            if( side == 1 )
                fLo *= 0.5;

            side = 1;
        }
    }

    return etch + std::exp( uBest );
}

std::optional<double> SolveGap( const IMPEDANCE_STACKUP& aStackup, const IMPEDANCE_LINE& aLine,
                                double aTargetZdiff )
{
    if( !std::isfinite( aTargetZdiff ) || !( aTargetZdiff > 0.0 ) )
        return std::nullopt;

    IMPEDANCE_LINE probe = aLine;
    probe.Gap = 0.0;

    const std::optional<TRANSLINE_CROSS_SECTION> probeSection = BuildCrossSection( aStackup, probe );

    if( !probeSection )
        return std::nullopt;

    // The gap scales with the dielectric height to the nearest plane, as the width does
    auto heightTo = [&]( bool aPlane, const std::vector<TRANSLINE_CROSS_SECTION::DIELECTRIC>& aSlabs )
    {
        double h = 0.0;

        for( const TRANSLINE_CROSS_SECTION::DIELECTRIC& d : aSlabs )
            h += d.Thickness;

        return aPlane ? h : std::numeric_limits<double>::infinity();
    };

    const double hRef = std::min( heightTo( probeSection->PlaneBelow, probeSection->Below ),
                                  heightTo( probeSection->PlaneAbove, probeSection->Above ) );

    if( !std::isfinite( hRef ) || !( hRef > 0.0 ) )
        return std::nullopt;

    TRANSLINE_FIELD_SOLVER solver;
    solver.SetMeshDensity( aStackup.MeshDensity );

    LINE_MODEL model;
    model.Section = *probeSection;
    model.Pair = true;

    // Zdiff rises as the traces move apart.  Work in u = ln( gap ).
    auto zdiffAt = [&]( double aU )
    {
        model.Section.Gap = std::exp( aU );
        return targetImpedance( solver, model );
    };

    double uLo = std::log( 0.02 * hRef );
    double uHi = std::log( 20.0 * hRef );
    double zLo = zdiffAt( uLo );
    double zHi = zdiffAt( uHi );

    if( !std::isfinite( zLo ) || !std::isfinite( zHi ) || aTargetZdiff < zLo || aTargetZdiff > zHi )
        return std::nullopt;

    // Bracketed: false position on ln Zdiff (Illinois), f rising from fLo <= 0 to fHi >= 0
    double fLo = std::log( zLo / aTargetZdiff );
    double fHi = std::log( zHi / aTargetZdiff );
    double uBest = std::abs( fLo ) < std::abs( fHi ) ? uLo : uHi;
    double fBest = std::min( std::abs( fLo ), std::abs( fHi ) );
    int    side = 0;

    for( int iter = 0; iter < 60 && fBest > 1e-5 && uHi - uLo > 1e-7; ++iter )
    {
        double u = uLo + ( uHi - uLo ) * fLo / ( fLo - fHi );

        if( !( u > uLo && u < uHi ) )
            u = 0.5 * ( uLo + uHi );

        const double z = zdiffAt( u );

        if( !std::isfinite( z ) )
            return std::nullopt;

        const double f = std::log( z / aTargetZdiff );

        if( std::abs( f ) < fBest )
        {
            fBest = std::abs( f );
            uBest = u;
        }

        if( f < 0.0 )
        {
            uLo = u;
            fLo = f;

            if( side == -1 )
                fHi *= 0.5;

            side = -1;
        }
        else
        {
            uHi = u;
            fHi = f;

            if( side == 1 )
                fLo *= 0.5;

            side = 1;
        }
    }

    return std::exp( uBest );
}

} // namespace STACKUP_IMPEDANCE
