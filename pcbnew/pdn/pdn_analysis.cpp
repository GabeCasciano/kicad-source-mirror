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

#include <pdn/pdn_analysis.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <unordered_map>

#include <board.h>
#include <footprint.h>
#include <netinfo.h>
#include <pad.h>
#include <zone.h>
#include <wx/translation.h>

#include <pdn/pdn_board_model.h>


namespace
{

constexpr double NaN = std::numeric_limits<double>::quiet_NaN();
constexpr double ALPHA_CU = 0.00393;   ///< copper's temperature coefficient of resistance, 1/K


/// One part of the setup, found on the board, with its pads on the power and return nets
/// grouped by pad number.
struct PART
{
    const FOOTPRINT*                                         m_Footprint = nullptr;
    const PDN_PART_SETTINGS*                                 m_Settings = nullptr;
    std::vector<std::pair<wxString, std::vector<const PAD*>>> m_Power;
    std::vector<std::pair<wxString, std::vector<const PAD*>>> m_Return;
};


const FOOTPRINT* findFootprint( const BOARD& aBoard, const PDN_PART_SETTINGS& aPart, PDN_PREPARED& aOut )
{
    if( !aPart.m_Uuid.IsEmpty() )
    {
        for( const FOOTPRINT* fp : aBoard.Footprints() )
        {
            if( fp->m_Uuid.AsString() != aPart.m_Uuid )
                continue;

            if( !aPart.m_Ref.IsEmpty() && fp->GetReference() != aPart.m_Ref )
            {
                aOut.m_Warnings.push_back( wxString::Format( _( "%s is now %s" ), aPart.m_Ref,
                                                             fp->GetReference() ) );
            }

            return fp;
        }
    }

    if( !aPart.m_Ref.IsEmpty() )
    {
        for( const FOOTPRINT* fp : aBoard.Footprints() )
        {
            if( fp->GetReference() == aPart.m_Ref )
                return fp;
        }
    }

    aOut.m_Errors.push_back( wxString::Format( _( "%s is not on the board" ),
                                               aPart.m_Ref.IsEmpty() ? aPart.m_Uuid : aPart.m_Ref ) );
    return nullptr;
}


/// The footprint's pads on aNetCode (only aOnly's numbers, if given), grouped by number
std::vector<std::pair<wxString, std::vector<const PAD*>>> padsOnNet( const FOOTPRINT& aFootprint, int aNetCode,
                                                                    const std::vector<wxString>& aOnly )
{
    std::vector<std::pair<wxString, std::vector<const PAD*>>> pins;

    for( const PAD* pad : aFootprint.Pads() )
    {
        if( pad->GetNetCode() != aNetCode )
            continue;

        if( !aOnly.empty() && std::find( aOnly.begin(), aOnly.end(), pad->GetNumber() ) == aOnly.end() )
            continue;

        auto it = std::find_if( pins.begin(), pins.end(),
                                [&]( const auto& aPin ) { return aPin.first == pad->GetNumber(); } );

        if( it == pins.end() )
            pins.push_back( { pad->GetNumber(), { pad } } );
        else
            it->second.push_back( pad );
    }

    return pins;
}


std::vector<PART> findParts( const BOARD& aBoard, const std::vector<PDN_PART_SETTINGS>& aParts, bool aSinks,
                             const NETINFO_ITEM& aNet, const NETINFO_ITEM* aReturn, PDN_PREPARED& aOut )
{
    std::vector<PART> parts;

    for( const PDN_PART_SETTINGS& settings : aParts )
    {
        const FOOTPRINT* fp = findFootprint( aBoard, settings, aOut );

        if( !fp )
            continue;

        if( !aSinks && !( std::abs( settings.m_Value ) > 0.0 ) )
        {
            aOut.m_Errors.push_back( wxString::Format( _( "%s has no voltage: set a voltage for it" ),
                                                       fp->GetReference() ) );
            continue;
        }

        if( aSinks && !( std::abs( settings.m_Value ) > 0.0 ) )
        {
            aOut.m_Errors.push_back( wxString::Format( _( "%s draws no current: set a current for it" ),
                                                       fp->GetReference() ) );
            continue;
        }

        PART part;
        part.m_Footprint = fp;
        part.m_Settings = &settings;
        part.m_Power = padsOnNet( *fp, aNet.GetNetCode(), settings.m_Pads );

        if( part.m_Power.empty() )
        {
            aOut.m_Errors.push_back( wxString::Format( _( "%s has no pads on %s" ), fp->GetReference(),
                                                       aNet.GetNetname() ) );
            continue;
        }

        for( const wxString& number : settings.m_Pads )
        {
            auto listed = [&]( const auto& aPin ) { return aPin.first == number; };

            if( std::none_of( part.m_Power.begin(), part.m_Power.end(), listed ) )
            {
                aOut.m_Warnings.push_back( wxString::Format( _( "%s pad %s is not on %s" ), fp->GetReference(),
                                                             number, aNet.GetNetname() ) );
            }
        }

        if( aReturn )
        {
            part.m_Return = padsOnNet( *fp, aReturn->GetNetCode(), {} );

            if( part.m_Return.empty() )
            {
                aOut.m_Errors.push_back( wxString::Format( _( "%s has no pads on %s" ), fp->GetReference(),
                                                           aReturn->GetNetname() ) );
            }
        }

        parts.push_back( std::move( part ) );
    }

    return parts;
}


std::vector<PDN_TERMINAL> terminals( const std::vector<std::pair<wxString, std::vector<const PAD*>>>& aPins,
                                     const PDN_EXTRACTED& aExtracted )
{
    std::vector<PDN_TERMINAL> out;

    for( const auto& [number, pads] : aPins )
    {
        PDN_TERMINAL terminal;
        terminal.m_Pad = number;

        for( const PAD* pad : pads )
        {
            auto it = aExtracted.m_PortPads.find( pad->m_Uuid );

            if( it != aExtracted.m_PortPads.end() )
            {
                terminal.m_Anchors.insert( terminal.m_Anchors.end(), it->second.m_Anchors.begin(),
                                           it->second.m_Anchors.end() );
            }
        }

        out.push_back( std::move( terminal ) );
    }

    return out;
}


/// Extract a net and fill in its problem (geometry, barrels); returns the extraction for ports
PDN_EXTRACTED extractInto( const BOARD& aBoard, const NETINFO_ITEM& aNet, const std::vector<PART>& aParts,
                           bool aReturnPads, double aRho, double aPlatingMm, PDN_PROBLEM& aProblem,
                           PDN_PREPARED& aOut )
{
    std::set<KIID> ports;

    for( const PART& part : aParts )
    {
        for( const auto& [number, pads] : aReturnPads ? part.m_Return : part.m_Power )
        {
            for( const PAD* pad : pads )
                ports.insert( pad->m_Uuid );
        }
    }

    PDN_EXTRACTED extracted = PdnExtractNet( aBoard, aNet.GetNetCode(), ports, aRho, aPlatingMm );

    aProblem.m_Net = aNet.GetNetname();
    aProblem.m_ResistivityOhmM = aRho;
    aProblem.m_Layers = extracted.m_Layers;
    aProblem.m_Barrels = extracted.m_Barrels;
    aOut.m_StaleZones.insert( aOut.m_StaleZones.end(), extracted.m_StaleZones.begin(),
                              extracted.m_StaleZones.end() );
    return extracted;
}


wxString zoneDescription( const BOARD& aBoard, const KIID& aZone )
{
    auto describe = [&]( const ZONE* aCandidate ) -> std::optional<wxString>
    {
        if( aCandidate->m_Uuid != aZone )
            return std::nullopt;

        if( !aCandidate->GetZoneName().IsEmpty() )
            return aCandidate->GetZoneName();

        return wxString::Format( wxS( "%s (%s)" ), aCandidate->GetNetname(),
                                 aBoard.GetLayerName( aCandidate->GetFirstLayer() ) );
    };

    for( const ZONE* zone : aBoard.Zones() )
    {
        if( std::optional<wxString> text = describe( zone ) )
            return *text;
    }

    for( const FOOTPRINT* fp : aBoard.Footprints() )
    {
        for( const ZONE* zone : fp->Zones() )
        {
            if( std::optional<wxString> text = describe( zone ) )
                return *text;
        }
    }

    return aZone.AsString();
}


std::shared_ptr<PDN_FIELD> makeField( const PDN_PROBLEM& aProblem, std::vector<PDN_MESH>& aMeshes,
                                      const PDN_SOLUTION& aSolution, double aNominal, double aJScaleMax )
{
    auto field = std::make_shared<PDN_FIELD>();
    field->m_NominalVolts = aNominal;
    field->m_JScaleMax = aJScaleMax;

    for( size_t l = 0; l < aProblem.m_Layers.size() && l < aMeshes.size(); ++l )
    {
        PDN_FIELD::LAYER layer;
        layer.m_Layer = aProblem.m_Layers[l].m_Layer;
        layer.m_Mesh = std::move( aMeshes[l] );

        if( l < aSolution.m_NodeVolts.size() )
            layer.m_NodeVolts = aSolution.m_NodeVolts[l];

        if( l < aSolution.m_TriJ.size() )
            layer.m_TriJ = aSolution.m_TriJ[l];

        field->m_Layers.push_back( std::move( layer ) );
    }

    return field;
}

/// Area of a polygon set in mm^2 (outlines less holes)
double polyAreaMm2( const SHAPE_POLY_SET& aPoly )
{
    double iu2 = 0.0;

    for( int o = 0; o < aPoly.OutlineCount(); ++o )
    {
        iu2 += aPoly.COutline( o ).Area( true );

        for( int h = 0; h < aPoly.HoleCount( o ); ++h )
            iu2 -= aPoly.CHole( o, h ).Area( true );
    }

    return iu2 / ( pcbIUScale.IU_PER_MM * pcbIUScale.IU_PER_MM );
}


/// |J| is averaged over this radius for the headline peak
constexpr double J_AVERAGE_RADIUS_MM = 0.5;


/**
 * The largest |J| averaged, by area, over the triangles whose centroids lie within aRadiusMm of
 * a triangle's centroid; and that centroid (mm).  At the corners of pads and of the copper |J| is
 * singular, so the single worst triangle grows without bound as the mesh is refined and nearly
 * always sits at a pad; the average over a fixed disc converges.  Only copper triangles count,
 * so a narrow neck keeps its own density.
 */
std::pair<double, VECTOR2D> peakAveragedJ( const PDN_MESH& aMesh, const std::vector<double>& aTriJ,
                                           double aRadiusMm )
{
    const size_t          n = std::min( aMesh.m_Tris.size(), aTriJ.size() );
    std::vector<VECTOR2D> centroid( n );
    std::vector<double>   area( n );

    std::unordered_map<uint64_t, std::vector<int>> cells;

    auto cellOf = [&]( const VECTOR2D& aP )
    {
        return std::pair<int, int>( (int) std::floor( aP.x / aRadiusMm ), (int) std::floor( aP.y / aRadiusMm ) );
    };

    auto key = []( int aX, int aY ) { return ( uint64_t( uint32_t( aX ) ) << 32 ) | uint32_t( aY ); };

    for( size_t t = 0; t < n; ++t )
    {
        if( std::isnan( aTriJ[t] ) )
            continue;

        const VECTOR2D& a = aMesh.m_Nodes[aMesh.m_Tris[t][0]];
        const VECTOR2D& b = aMesh.m_Nodes[aMesh.m_Tris[t][1]];
        const VECTOR2D& c = aMesh.m_Nodes[aMesh.m_Tris[t][2]];

        centroid[t] = ( a + b + c ) / 3.0;
        area[t] = std::abs( ( b - a ).Cross( c - a ) ) / 2.0;

        const auto [cx, cy] = cellOf( centroid[t] );
        cells[key( cx, cy )].push_back( (int) t );
    }

    const double r2 = aRadiusMm * aRadiusMm;
    double       best = 0.0;
    VECTOR2D     bestPos;

    for( size_t t = 0; t < n; ++t )
    {
        if( std::isnan( aTriJ[t] ) )
            continue;

        const auto [cx, cy] = cellOf( centroid[t] );
        double     sumA = 0.0;
        double     sumJA = 0.0;

        for( int dx = -1; dx <= 1; ++dx )
        {
            for( int dy = -1; dy <= 1; ++dy )
            {
                auto it = cells.find( key( cx + dx, cy + dy ) );

                if( it == cells.end() )
                    continue;

                for( int u : it->second )
                {
                    if( ( centroid[u] - centroid[t] ).SquaredEuclideanNorm() > r2 )
                        continue;

                    sumA += area[u];
                    sumJA += area[u] * aTriJ[u];
                }
            }
        }

        if( sumA > 0.0 && sumJA / sumA > best )
        {
            best = sumJA / sumA;
            bestPos = centroid[t];
        }
    }

    return { best, bestPos };
}

} // namespace


double PdnResistivityAt( double aRho20OhmM, double aTemperatureC )
{
    return aRho20OhmM * ( 1.0 + ALPHA_CU * ( aTemperatureC - 20.0 ) );
}


PDN_RUN_OPTIONS PdnOptionsFromSettings( const PDN_ANALYSIS_SETTINGS& aSettings )
{
    PDN_RUN_OPTIONS options;

    if( aSettings.m_MeshMaxEdgeMm > 0.0 )
        options.m_Mesh.m_MaxEdgeMm = std::max( PDN_MIN_MESH_MM, aSettings.m_MeshMaxEdgeMm );

    return options;
}


PDN_PREPARED PdnPrepare( const BOARD& aBoard, const PDN_ANALYSIS_SETTINGS& aSettings,
                         const std::vector<KIID>* aCheckedStaleZones )
{
    PDN_PREPARED out;
    out.m_Options = PdnOptionsFromSettings( aSettings );
    out.m_StackupKey = PdnStackupKey( aBoard );

    const NETINFO_ITEM* net = aBoard.FindNet( aSettings.m_Net );

    if( !net || net->GetNetCode() <= 0 )
    {
        out.m_Errors.push_back( wxString::Format( _( "Net %s is not on the board" ), aSettings.m_Net ) );
        return out;
    }

    const NETINFO_ITEM* returnNet = nullptr;

    if( aSettings.m_ReturnNet == aSettings.m_Net )
    {
        out.m_Errors.push_back( wxString::Format( _( "The return net cannot be %s itself: choose another "
                                                     "return net or none" ),
                                                  aSettings.m_Net ) );
        return out;
    }

    if( !aSettings.m_ReturnNet.IsEmpty() )
    {
        returnNet = aBoard.FindNet( aSettings.m_ReturnNet );

        if( !returnNet || returnNet->GetNetCode() <= 0 )
        {
            out.m_Errors.push_back( wxString::Format( _( "Net %s is not on the board" ), aSettings.m_ReturnNet ) );
            returnNet = nullptr;
        }
    }

    const double      rho = PdnResistivityAt( aSettings.m_ResistivityOhmM, aSettings.m_TemperatureC );
    std::vector<PART> sources = findParts( aBoard, aSettings.m_Sources, false, *net, returnNet, out );
    std::vector<PART> sinks = findParts( aBoard, aSettings.m_Sinks, true, *net, returnNet, out );

    if( sources.empty() )
        out.m_Errors.push_back( _( "No source is set" ) );

    std::vector<PART> all = sources;
    all.insert( all.end(), sinks.begin(), sinks.end() );

    // Power net: sources at their voltage, sinks drawing their current
    PDN_EXTRACTED power = extractInto( aBoard, *net, all, false, rho, aSettings.m_PlatingMm, out.m_Power, out );

    for( const PART& part : sources )
    {
        PDN_SOURCE source;
        source.m_Label = part.m_Footprint->GetReference();
        source.m_Item = part.m_Footprint->m_Uuid;
        source.m_Volts = part.m_Settings->m_Value;
        source.m_Terminals = terminals( part.m_Power, power );
        out.m_Power.m_Sources.push_back( std::move( source ) );
    }

    for( const PART& part : sinks )
    {
        PDN_SINK sink;
        sink.m_Label = part.m_Footprint->GetReference();
        sink.m_Item = part.m_Footprint->m_Uuid;
        sink.m_Amps = part.m_Settings->m_Value;
        sink.m_MinVolts = part.m_Settings->m_MinVolts;
        sink.m_Terminals = terminals( part.m_Power, power );
        out.m_Power.m_Sinks.push_back( std::move( sink ) );
    }

    // Return net: the sources' return pads at 0 V, the sinks' return pads putting their current back
    if( returnNet )
    {
        PDN_PROBLEM   problem;
        PDN_EXTRACTED ret = extractInto( aBoard, *returnNet, all, true, rho, aSettings.m_PlatingMm, problem, out );
        const wxString suffix = wxString::Format( wxS( " (%s)" ), returnNet->GetNetname() );

        for( const PART& part : sources )
        {
            if( part.m_Return.empty() )
                continue;

            PDN_SOURCE source;
            source.m_Label = part.m_Footprint->GetReference() + suffix;
            source.m_Item = part.m_Footprint->m_Uuid;
            source.m_Volts = 0.0;
            source.m_Terminals = terminals( part.m_Return, ret );
            problem.m_Sources.push_back( std::move( source ) );
        }

        for( const PART& part : sinks )
        {
            if( part.m_Return.empty() )
                continue;

            PDN_SINK sink;
            sink.m_Label = part.m_Footprint->GetReference() + suffix;
            sink.m_Item = part.m_Footprint->m_Uuid;
            sink.m_Amps = -part.m_Settings->m_Value;
            sink.m_Terminals = terminals( part.m_Return, ret );
            problem.m_Sinks.push_back( std::move( sink ) );
        }

        out.m_Return = std::move( problem );
    }

    // A fill check knows better than the zones' flags (which only zone edits set)
    if( aCheckedStaleZones )
        out.m_StaleZones = *aCheckedStaleZones;

    if( !out.m_StaleZones.empty() )
    {
        wxString list;

        for( const KIID& zone : out.m_StaleZones )
            list += ( list.IsEmpty() ? wxString() : wxString( wxS( ", " ) ) ) + zoneDescription( aBoard, zone );

        out.m_Warnings.push_back( wxString::Format( _( "Zones not refilled: %s" ), list ) );
    }

    return out;
}


namespace
{

PDN_RESULT computeUnguarded( const PDN_PREPARED& aPrepared, const std::function<bool( double )>& aProgress )
{
    const auto start = std::chrono::steady_clock::now();
    PDN_RESULT result;
    double     fraction = 0.0;
    bool       cancelled = false;

    auto report = [&]( double aFraction )
    {
        fraction = aFraction;

        if( !cancelled && aProgress && !aProgress( fraction ) )
            cancelled = true;

        return !cancelled;
    };

    auto isCancelled = [&]() { return !report( fraction ); };

    auto cancelledResult = []()
    {
        PDN_RESULT r;
        r.m_Cancelled = true;
        return r;
    };

    result.m_Errors = aPrepared.m_Errors;
    result.m_Warnings = aPrepared.m_Warnings;

    if( !report( 0.1 ) )
        return cancelledResult();

    // Nothing drives the net: there is nothing to solve
    if( aPrepared.m_Power.m_Sources.empty() )
        return result;

    std::vector<const PDN_PROBLEM*> problems = { &aPrepared.m_Power };

    if( aPrepared.m_Return )
        problems.push_back( &*aPrepared.m_Return );

    size_t layerCount = 0;
    double copperMm2 = 0.0;

    for( const PDN_PROBLEM* problem : problems )
    {
        layerCount += problem->m_Layers.size();

        for( const PDN_LAYER_GEOMETRY& layer : problem->m_Layers )
            copperMm2 += polyAreaMm2( layer.m_Copper );
    }

    // Refuse before meshing what would not fit in memory: a mesh of edge h has about
    // area / (sqrt(3)/4 h^2) triangles.
    const double h = aPrepared.m_Options.m_Mesh.m_MaxEdgeMm;
    const double estimate = copperMm2 / ( std::sqrt( 3.0 ) / 4.0 * h * h );

    if( estimate > double( aPrepared.m_Options.m_MaxTriangles ) )
    {
        result.m_Errors.push_back( wxString::Format( _( "The mesh would have about %.1f million triangles: "
                                                        "use a larger mesh size" ),
                                                     estimate / 1e6 ) );
        return result;
    }

    // Mesh: 0.1 .. 0.7
    std::vector<std::vector<PDN_MESH>> meshes( problems.size() );
    size_t                             meshed = 0;

    for( size_t p = 0; p < problems.size(); ++p )
    {
        for( const PDN_LAYER_GEOMETRY& layer : problems[p]->m_Layers )
        {
            if( !report( 0.1 + 0.6 * double( meshed++ ) / double( std::max<size_t>( 1, layerCount ) ) ) )
                return cancelledResult();

            PDN_MESH mesh = PdnMeshLayer( layer, aPrepared.m_Options.m_Mesh, isCancelled );

            if( mesh.m_Cancelled || cancelled )
                return cancelledResult();

            if( !mesh.m_Error.IsEmpty() )
            {
                result.m_Errors.push_back( wxString::Format( _( "Could not mesh %s on %s: %s" ), problems[p]->m_Net,
                                                             LayerName( layer.m_Layer ), mesh.m_Error ) );
            }
            else if( !mesh.m_FullyRefined )
            {
                result.m_Warnings.push_back( wxString::Format( _( "The mesh of %s on %s hit its size limit; "
                                                                  "results there are approximate" ),
                                                               problems[p]->m_Net, LayerName( layer.m_Layer ) ) );
            }

            meshes[p].push_back( std::move( mesh ) );
        }
    }

    // Solve: 0.7 .. 0.95
    std::vector<PDN_SOLUTION> solutions;

    for( size_t p = 0; p < problems.size(); ++p )
    {
        if( !report( 0.7 + 0.25 * double( p ) / double( problems.size() ) ) )
            return cancelledResult();

        PDN_SOLUTION solution = PdnSolve( *problems[p], meshes[p], aPrepared.m_Options.m_Solver, isCancelled );

        if( solution.m_Cancelled || cancelled )
            return cancelledResult();

        result.m_Errors.insert( result.m_Errors.end(), solution.m_Errors.begin(), solution.m_Errors.end() );
        solutions.push_back( std::move( solution ) );
    }

    if( !report( 0.95 ) )
        return cancelledResult();

    const PDN_PROBLEM&  power = aPrepared.m_Power;
    const PDN_SOLUTION& powerSolution = solutions[0];
    double              nominal = 0.0;

    for( size_t s = 0; s < power.m_Sources.size(); ++s )
        nominal = s == 0 ? power.m_Sources[s].m_Volts : std::max( nominal, power.m_Sources[s].m_Volts );

    for( size_t s = 0; s < power.m_Sources.size(); ++s )
    {
        PDN_SOURCE_RESULT source;
        source.m_Label = power.m_Sources[s].m_Label;
        source.m_Item = power.m_Sources[s].m_Item;
        source.m_Volts = power.m_Sources[s].m_Volts;
        source.m_Amps = powerSolution.m_SourceAmps[s];
        result.m_TotalAmps += source.m_Amps;
        result.m_Sources.push_back( source );
    }

    // Sinks: worst pad = lowest power-pad V less the highest return-pad V
    std::map<KIID, size_t> returnSinkOf;

    if( problems.size() > 1 )
    {
        for( size_t r = 0; r < problems[1]->m_Sinks.size(); ++r )
            returnSinkOf[problems[1]->m_Sinks[r].m_Item] = r;
    }

    for( size_t k = 0; k < power.m_Sinks.size(); ++k )
    {
        const PDN_SINK& sink = power.m_Sinks[k];
        PDN_SINK_RESULT row;
        row.m_Label = sink.m_Label;
        row.m_Item = sink.m_Item;
        row.m_Amps = sink.m_Amps;
        row.m_MinVolts = sink.m_MinVolts;
        row.m_Connected = powerSolution.m_SinkConnected[k];

        double returnVolts = 0.0;
        auto   ret = returnSinkOf.find( sink.m_Item );

        if( ret != returnSinkOf.end() )
        {
            const PDN_SOLUTION& returnSolution = solutions[1];
            row.m_Connected = row.m_Connected && returnSolution.m_SinkConnected[ret->second];

            for( double v : returnSolution.m_SinkTerminalVolts[ret->second] )
            {
                if( !std::isnan( v ) )
                    returnVolts = std::max( returnVolts, v );
            }
        }

        row.m_WorstVolts = NaN;
        row.m_DropVolts = NaN;

        for( size_t t = 0; t < sink.m_Terminals.size(); ++t )
        {
            const double v = powerSolution.m_SinkTerminalVolts[k][t] - returnVolts;
            row.m_PadVolts.emplace_back( sink.m_Terminals[t].m_Pad, v );

            if( !std::isnan( v ) && ( std::isnan( row.m_WorstVolts ) || v < row.m_WorstVolts ) )
            {
                row.m_WorstVolts = v;
                row.m_WorstPad = sink.m_Terminals[t].m_Pad;
            }
        }

        if( row.m_Connected && !std::isnan( row.m_WorstVolts ) )
        {
            row.m_DropVolts = nominal - row.m_WorstVolts;

            if( row.m_MinVolts )
                row.m_Pass = row.m_WorstVolts >= *row.m_MinVolts;
        }
        else
        {
            row.m_Connected = false;
            row.m_WorstVolts = NaN;
        }

        result.m_Sinks.push_back( std::move( row ) );
    }

    // Totals, barrels and the current-density peak over both nets
    std::map<KIID, PDN_BARREL_RESULT> barrels;
    std::vector<double>               netPeakJ( problems.size(), 0.0 );

    for( size_t p = 0; p < problems.size(); ++p )
    {
        result.m_LossWatts += solutions[p].m_LossWatts;
        result.m_KclResidual = std::max( result.m_KclResidual, solutions[p].m_KclResidual );
        result.m_Unknowns += solutions[p].m_Unknowns;

        for( size_t b = 0; b < problems[p]->m_Barrels.size(); ++b )
        {
            const PDN_BARREL& barrel = problems[p]->m_Barrels[b];
            const double      amps = std::abs( solutions[p].m_BarrelAmps[b] );
            PDN_BARREL_RESULT& entry = barrels[barrel.m_Item];

            entry.m_Item = barrel.m_Item;
            entry.m_Pos = barrel.m_Pos;
            entry.m_Amps = std::max( entry.m_Amps, amps );
        }

        for( size_t l = 0; l < meshes[p].size() && l < solutions[p].m_TriJ.size(); ++l )
        {
            const auto [j, c] = peakAveragedJ( meshes[p][l], solutions[p].m_TriJ[l], J_AVERAGE_RADIUS_MM );

            netPeakJ[p] = std::max( netPeakJ[p], j );

            if( j > result.m_MaxJ )
            {
                result.m_MaxJ = j;
                result.m_MaxJLayer = problems[p]->m_Layers[l].m_Layer;
                result.m_MaxJPos = VECTOR2I( pcbIUScale.mmToIU( c.x ), pcbIUScale.mmToIU( c.y ) );
            }
        }
    }

    for( const auto& [item, barrel] : barrels )
        result.m_Barrels.push_back( barrel );

    std::stable_sort( result.m_Barrels.begin(), result.m_Barrels.end(),
                      []( const PDN_BARREL_RESULT& a, const PDN_BARREL_RESULT& b ) { return a.m_Amps > b.m_Amps; } );

    result.m_PowerField = makeField( power, meshes[0], powerSolution, nominal, netPeakJ[0] );

    if( problems.size() > 1 )
        result.m_ReturnField = makeField( *problems[1], meshes[1], solutions[1], 0.0, netPeakJ[1] );

    result.m_Seconds = std::chrono::duration<double>( std::chrono::steady_clock::now() - start ).count();
    report( 1.0 );
    return result;
}

} // namespace


PDN_RESULT PdnCompute( const PDN_PREPARED& aPrepared, const std::function<bool( double )>& aProgress )
{
    // This runs on a worker thread: an exception escaping it would end KiCad
    auto failed = [&]( const wxString& aMessage )
    {
        PDN_RESULT result;
        result.m_Errors = aPrepared.m_Errors;
        result.m_Warnings = aPrepared.m_Warnings;
        result.m_Errors.push_back( aMessage );
        return result;
    };

    PDN_RESULT result;

    try
    {
        result = computeUnguarded( aPrepared, aProgress );
    }
    catch( const std::bad_alloc& )
    {
        result = failed( _( "Not enough memory for this analysis: use a larger mesh size" ) );
    }
    catch( const std::exception& e )
    {
        result = failed( wxString::Format( _( "The analysis failed: %s" ), wxString::FromUTF8( e.what() ) ) );
    }

    result.m_StackupKey = aPrepared.m_StackupKey;
    return result;
}


PDN_RESULT PdnRun( const BOARD& aBoard, const PDN_ANALYSIS_SETTINGS& aSettings,
                   const std::function<bool( double )>& aProgress )
{
    if( aProgress && !aProgress( 0.0 ) )
    {
        PDN_RESULT result;
        result.m_Cancelled = true;
        return result;
    }

    return PdnCompute( PdnPrepare( aBoard, aSettings ), aProgress );
}
