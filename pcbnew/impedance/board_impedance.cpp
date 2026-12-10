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


#include <impedance/board_impedance.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

#include <board.h>
#include <board_connected_item.h>
#include <board_design_settings.h>
#include <board_stackup_manager/board_stackup.h>
#include <board_stackup_manager/stackup_predefined_prms.h>
#include <connectivity/connectivity_data.h>
#include <drc/drc_engine.h>
#include <geometry/eda_angle.h>
#include <wx/intl.h>
#include <lset.h>
#include <netclass.h>
#include <netinfo.h>
#include <pcb_track.h>
#include <project.h>
#include <project/project_file.h>


using ITEM = STACKUP_IMPEDANCE::IMPEDANCE_STACKUP_ITEM;

namespace
{

constexpr double M_PER_NM = 1e-9;

/// Bump when the model behind a computed width changes, so stored widths are recomputed
const char* const MODEL_VERSION = "v1-mesh8";


struct MAPPED_ITEM
{
    ITEM         Item;
    int          ThicknessNm = 0;
    PCB_LAYER_ID Layer = UNDEFINED_LAYER; ///< copper only
};


std::vector<MAPPED_ITEM> mapItems( const BOARD_STACKUP& aStackup )
{
    std::vector<MAPPED_ITEM> items;

    for( const BOARD_STACKUP_ITEM* item : aStackup.GetList() )
    {
        if( !item->IsEnabled() )
            continue;

        switch( item->GetType() )
        {
        case BS_ITEM_TYPE_SOLDERMASK:
        {
            // A mask of no thickness is no mask: the layer is bare
            if( item->GetThickness() <= 0 )
                break;

            MAPPED_ITEM& m = items.emplace_back();
            m.Item.Type = ITEM::TYPE::SOLDERMASK;
            m.ThicknessNm = item->GetThickness();
            m.Item.EpsilonR = std::max( 1.0, item->GetEpsilonR() );
            m.Item.LossTangent = item->GetLossTangent();
            break;
        }

        case BS_ITEM_TYPE_COPPER:
        {
            MAPPED_ITEM& m = items.emplace_back();
            m.Item.Type = ITEM::TYPE::COPPER;
            m.ThicknessNm = std::max( 0, item->GetThickness() );
            m.Layer = item->GetBrdLayerId();
            break;
        }

        case BS_ITEM_TYPE_DIELECTRIC:
        {
            // Each sub-layer is its own slab: the field solver handles layered dielectrics
            for( int sub = 0; sub < item->GetSublayersCount(); ++sub )
            {
                MAPPED_ITEM& m = items.emplace_back();
                m.Item.Type = ITEM::TYPE::DIELECTRIC;
                m.ThicknessNm = std::max( 0, item->GetThickness( sub ) );
                m.Item.EpsilonR = std::max( 1.0, item->GetEpsilonR( sub ) );
                m.Item.LossTangent = item->GetLossTangent( sub );
                m.Item.IsCore = item->GetTypeName() == KEY_CORE;
            }

            break;
        }

        default:
            break;
        }
    }

    for( MAPPED_ITEM& m : items )
        m.Item.Thickness = m.ThicknessNm * M_PER_NM;

    return items;
}


void applyFab( STACKUP_IMPEDANCE::IMPEDANCE_STACKUP& aStackup, const IMPEDANCE_FAB_ALLOWANCES& aFab )
{
    aStackup.EtchReduction = std::max( 0, aFab.EtchReduction ) * M_PER_NM;
    aStackup.SolderMaskOverTrace = std::max( 0, aFab.MaskOverTrace ) * M_PER_NM;
    aStackup.SolderMaskBetweenTraces = std::max( 0, aFab.MaskBetweenTraces ) * M_PER_NM;
}


uint64_t fnv1a64( const std::string& aText )
{
    uint64_t hash = 14695981039346656037ULL;

    for( unsigned char c : aText )
    {
        hash ^= c;
        hash *= 1099511628211ULL;
    }

    return hash;
}

} // namespace


BOARD_IMPEDANCE::BOARD_IMPEDANCE( const BOARD& aBoard ) :
        m_board( &aBoard )
{
    if( PROJECT* project = aBoard.GetProject() )
        m_fab = project->GetProjectFile().m_ImpedanceData.Fab;

    init( aBoard.GetStackupOrDefault() );
}


BOARD_IMPEDANCE::BOARD_IMPEDANCE( const BOARD& aBoard, const BOARD_STACKUP& aStackup,
                                  const IMPEDANCE_FAB_ALLOWANCES& aFab ) :
        m_board( &aBoard ),
        m_fab( aFab )
{
    init( aStackup );
}


void BOARD_IMPEDANCE::init( const BOARD_STACKUP& aStackup )
{
    const std::vector<MAPPED_ITEM> items = mapItems( aStackup );
    const LSET                     enabled = m_board->GetEnabledLayers();

    for( const MAPPED_ITEM& m : items )
    {
        if( m.Item.Type == ITEM::TYPE::COPPER )
        {
            m_copperItems.push_back( m_stackup.Items.size() );
            m_copperLayers.push_back( m.Layer );

            if( m.Layer != UNDEFINED_LAYER && enabled.Contains( m.Layer ) )
                m_copperIndex[m.Layer] = (int) m_copperLayers.size() - 1;
        }

        m_stackup.Items.push_back( m.Item );
        m_itemThickness.push_back( m.ThicknessNm );
    }

    applyFab( m_stackup, m_fab );
    m_fingerprint = Fingerprint( aStackup, m_fab );

    for( PCB_LAYER_ID layer : LSET::AllCuMask().Seq() )
        m_layerNames[layer] = m_board->GetLayerName( layer );

    if( PROJECT* project = m_board->GetProject() )
    {
        PROJECT_FILE& file = project->GetProjectFile();

        if( file.TuningProfileParameters() )
            m_profiles = file.TuningProfileParameters()->GetTuningProfiles();

        m_data = file.m_ImpedanceData;
    }
}


STACKUP_IMPEDANCE::IMPEDANCE_STACKUP BOARD_IMPEDANCE::MapStackup( const BOARD_STACKUP&            aStackup,
                                                                  const IMPEDANCE_FAB_ALLOWANCES& aFab )
{
    STACKUP_IMPEDANCE::IMPEDANCE_STACKUP stackup;

    for( const MAPPED_ITEM& m : mapItems( aStackup ) )
        stackup.Items.push_back( m.Item );

    applyFab( stackup, aFab );
    return stackup;
}


int BOARD_IMPEDANCE::DielectricHeight( const BOARD_STACKUP& aStackup, PCB_LAYER_ID aSignal,
                                       PCB_LAYER_ID aReference )
{
    if( aSignal == aReference )
        return 0;

    const std::vector<MAPPED_ITEM> items = mapItems( aStackup );
    std::optional<size_t>          a, b;

    for( size_t i = 0; i < items.size(); ++i )
    {
        if( items[i].Item.Type != ITEM::TYPE::COPPER )
            continue;

        if( items[i].Layer == aSignal )
            a = i;
        else if( items[i].Layer == aReference )
            b = i;
    }

    if( !a || !b )
        return 0;

    int height = 0;

    for( size_t i = std::min( *a, *b ) + 1; i < std::max( *a, *b ); ++i )
        height += items[i].ThicknessNm;

    return height;
}


wxString BOARD_IMPEDANCE::Fingerprint( const BOARD_STACKUP& aStackup, const IMPEDANCE_FAB_ALLOWANCES& aFab )
{
    std::string text;

    for( const MAPPED_ITEM& m : mapItems( aStackup ) )
    {
        text += std::to_string( static_cast<int>( m.Item.Type ) ) + ':' + std::to_string( m.ThicknessNm );

        if( m.Item.Type != ITEM::TYPE::COPPER )
            text += ':' + std::to_string( std::llround( m.Item.EpsilonR * 1e4 ) );

        text += m.Item.IsCore ? ":c;" : ";";
    }

    text += "fab:" + std::to_string( aFab.EtchReduction ) + ':' + std::to_string( aFab.MaskOverTrace ) + ':'
            + std::to_string( aFab.MaskBetweenTraces ) + ';' + MODEL_VERSION;

    return wxString::Format( wxS( "fnv1a64:%016llx" ), static_cast<unsigned long long>( fnv1a64( text ) ) );
}


int BOARD_IMPEDANCE::CopperIndex( PCB_LAYER_ID aLayer ) const
{
    auto it = m_copperIndex.find( aLayer );
    return it == m_copperIndex.end() ? -1 : it->second;
}


PCB_LAYER_ID BOARD_IMPEDANCE::CopperLayer( int aIndex ) const
{
    if( aIndex < 0 || aIndex >= (int) m_copperLayers.size() )
        return UNDEFINED_LAYER;

    return m_copperLayers[aIndex];
}


bool BOARD_IMPEDANCE::itemsBetween( PCB_LAYER_ID aA, PCB_LAYER_ID aB, size_t& aFirst, size_t& aLast ) const
{
    auto itemOf = [&]( PCB_LAYER_ID aLayer ) -> std::optional<size_t>
    {
        for( size_t i = 0; i < m_copperLayers.size(); ++i )
        {
            if( m_copperLayers[i] == aLayer )
                return m_copperItems[i];
        }

        return std::nullopt;
    };

    std::optional<size_t> a = itemOf( aA );
    std::optional<size_t> b = itemOf( aB );

    if( !a || !b || *a == *b )
        return false;

    aFirst = std::min( *a, *b ) + 1;
    aLast = std::max( *a, *b ) - 1;
    return true;
}


int BOARD_IMPEDANCE::GetDielectricHeight( PCB_LAYER_ID aSignal, PCB_LAYER_ID aReference ) const
{
    size_t first = 0, last = 0;

    if( !itemsBetween( aSignal, aReference, first, last ) )
        return 0;

    int height = 0;

    for( size_t i = first; i <= last && i < m_itemThickness.size(); ++i )
        height += m_itemThickness[i];

    return height;
}


REFERENCE_LAYERS BOARD_IMPEDANCE::GetReferenceLayers( PCB_LAYER_ID aLayer, const NETCLASS* aNetclass,
                                                      bool* aFromProfile ) const
{
    if( aFromProfile )
        *aFromProfile = false;

    if( const TUNING_PROFILE* profile = FindProfile( aNetclass ) )
    {
        for( const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& entry : profile->m_TrackPropagationEntries )
        {
            if( entry.GetSignalLayer() != aLayer )
                continue;

            if( entry.GetTopReferenceLayer() == UNDEFINED_LAYER && entry.GetBottomReferenceLayer() == UNDEFINED_LAYER )
                break;

            if( aFromProfile )
                *aFromProfile = true;

            return { entry.GetTopReferenceLayer(), entry.GetBottomReferenceLayer() };
        }
    }

    const int index = CopperIndex( aLayer );

    if( index < 0 )
        return { UNDEFINED_LAYER, UNDEFINED_LAYER };

    return { CopperLayer( index - 1 ), CopperLayer( index + 1 ) };
}


REFERENCE_LAYERS BOARD_IMPEDANCE::GetReferenceLayers( const BOARD_CONNECTED_ITEM& aItem, PCB_LAYER_ID aLayer,
                                                      bool* aFromProfile ) const
{
    if( aLayer == UNDEFINED_LAYER )
        aLayer = aItem.GetLayer();

    return GetReferenceLayers( aLayer, aItem.GetEffectiveNetClass(), aFromProfile );
}


IMPEDANCE_MODEL BOARD_IMPEDANCE::GetModel( PCB_LAYER_ID aLayer, const REFERENCE_LAYERS& aRefs ) const
{
    const int index = CopperIndex( aLayer );
    const int top = aRefs.first == UNDEFINED_LAYER ? -1 : CopperIndex( aRefs.first );
    const int bottom = aRefs.second == UNDEFINED_LAYER ? -1 : CopperIndex( aRefs.second );

    if( index < 0 || ( aRefs.first != UNDEFINED_LAYER && top < 0 )
        || ( aRefs.second != UNDEFINED_LAYER && bottom < 0 ) || ( top < 0 && bottom < 0 )
        || ( top >= 0 && top >= index ) || ( bottom >= 0 && bottom <= index ) )
    {
        return IMPEDANCE_MODEL::NONE;
    }

    if( top >= 0 && bottom >= 0 )
    {
        // Thickness-weighted dielectric constant of the dielectric on one side
        auto side = [&]( PCB_LAYER_ID aRef, int& aHeight, double& aEpsR )
        {
            size_t first = 0, last = 0;
            double weighted = 0.0;
            double dielectric = 0.0;

            aHeight = 0;
            itemsBetween( aLayer, aRef, first, last );

            for( size_t i = first; i <= last; ++i )
            {
                aHeight += m_itemThickness[i];

                if( m_stackup.Items[i].Type != ITEM::TYPE::COPPER )
                {
                    weighted += m_stackup.Items[i].EpsilonR * m_itemThickness[i];
                    dielectric += m_itemThickness[i];
                }
            }

            aEpsR = dielectric > 0.0 ? weighted / dielectric : 1.0;
        };

        int    hTop = 0, hBottom = 0;
        double eTop = 1.0, eBottom = 1.0;

        side( aRefs.first, hTop, eTop );
        side( aRefs.second, hBottom, eBottom );

        if( std::abs( hTop - hBottom ) <= 1000 && std::abs( eTop - eBottom ) <= 1e-6 )
            return IMPEDANCE_MODEL::STRIPLINE;

        return IMPEDANCE_MODEL::OFFSET_STRIPLINE;
    }

    const bool openAbove = top < 0;
    const bool outer = openAbove ? index == 0 : index == (int) m_copperLayers.size() - 1;

    if( !outer )
        return IMPEDANCE_MODEL::EMBEDDED_MICROSTRIP;

    // The item on the open side of an outer layer is its solder mask, if it has one
    const size_t item = m_copperItems[index];
    const bool   masked = openAbove ? item > 0 && m_stackup.Items[item - 1].Type == ITEM::TYPE::SOLDERMASK
                                    : item + 1 < m_stackup.Items.size()
                                              && m_stackup.Items[item + 1].Type == ITEM::TYPE::SOLDERMASK;

    return masked ? IMPEDANCE_MODEL::COATED_MICROSTRIP : IMPEDANCE_MODEL::MICROSTRIP;
}


const TUNING_PROFILE* BOARD_IMPEDANCE::FindProfile( const NETCLASS* aNetclass ) const
{
    if( !aNetclass || !aNetclass->HasTuningProfile() )
        return nullptr;

    return FindProfile( aNetclass->GetTuningProfile() );
}


const TUNING_PROFILE* BOARD_IMPEDANCE::FindProfile( const wxString& aName ) const
{
    for( const TUNING_PROFILE& profile : m_profiles )
    {
        if( profile.m_ProfileName == aName )
            return &profile;
    }

    return nullptr;
}


const IMPEDANCE_PROFILE_DATA* BOARD_IMPEDANCE::FindProfileData( const wxString& aProfile ) const
{
    return m_data.Find( aProfile );
}


wxString BOARD_IMPEDANCE::LayerName( PCB_LAYER_ID aLayer ) const
{
    auto it = m_layerNames.find( aLayer );
    return it == m_layerNames.end() ? LSET::Name( aLayer ) : it->second;
}


namespace
{

/// s/m → ps/mm
constexpr double PS_PER_MM_PER_S_PER_M = 1e9;

} // namespace


LINE_IMPEDANCE BOARD_IMPEDANCE::Analyse( PCB_LAYER_ID aLayer, int aWidth, std::optional<int> aGap,
                                         const REFERENCE_LAYERS& aRefs ) const
{
    LINE_IMPEDANCE result;
    result.refs = aRefs;

    auto fail = [&]( const wxString& aReason )
    {
        result.error = wxString::Format( _( "Can't analyse a %g mm track on %s: %s" ), aWidth / 1e6,
                                         LayerName( aLayer ), aReason );
        return result;
    };

    const int index = CopperIndex( aLayer );
    const int top = aRefs.first == UNDEFINED_LAYER ? -1 : CopperIndex( aRefs.first );
    const int bottom = aRefs.second == UNDEFINED_LAYER ? -1 : CopperIndex( aRefs.second );

    if( index < 0 )
        return fail( _( "layer not on this board" ) );

    if( aRefs.first == UNDEFINED_LAYER && aRefs.second == UNDEFINED_LAYER )
        return fail( _( "no reference layer" ) );

    if( ( aRefs.first != UNDEFINED_LAYER && top < 0 ) || ( aRefs.second != UNDEFINED_LAYER && bottom < 0 ) )
        return fail( _( "reference layer not on this board" ) );

    result.model = GetModel( aLayer, aRefs );

    if( result.model == IMPEDANCE_MODEL::NONE )
        return fail( _( "references on the wrong side" ) );

    const bool pair = aGap && *aGap > 0;

    if( aWidth <= m_fab.EtchReduction || aWidth <= 0 )
        return fail( _( "width too small for the etch allowance" ) );

    STACKUP_IMPEDANCE::IMPEDANCE_LINE line;
    line.SignalLayer = index;
    line.TopReference = top;
    line.BottomReference = bottom;
    line.Width = aWidth * 1e-9;
    line.Gap = pair ? *aGap * 1e-9 : 0.0;

    const STACKUP_IMPEDANCE::IMPEDANCE_RESULT r = STACKUP_IMPEDANCE::Analyse( m_stackup, line );

    if( !r.Valid )
        return fail( _( "the stackup can't be analysed" ) );

    result.valid = true;
    result.z0 = r.Z0;
    result.eps_eff = r.EpsilonEff;
    result.delay_ps_per_mm = r.PropagationDelay * PS_PER_MM_PER_S_PER_M;
    result.z0_odd = r.Z0;
    result.delay_odd_ps_per_mm = result.delay_ps_per_mm;

    if( pair )
    {
        result.zdiff = r.Zdiff;
        result.z0_even = r.Zeven;
        result.delay_even_ps_per_mm = r.PropagationDelayEven * PS_PER_MM_PER_S_PER_M;
        result.gap = *aGap;
    }
    else
    {
        result.z0_even = r.Z0;
        result.delay_even_ps_per_mm = result.delay_ps_per_mm;
    }

    return result;
}


LINE_IMPEDANCE BOARD_IMPEDANCE::Analyse( const IMPEDANCE_KEY& aKey ) const
{
    return Analyse( aKey.Layer, aKey.Width, aKey.Gap > 0 ? std::optional<int>( aKey.Gap ) : std::nullopt,
                    { aKey.TopRef, aKey.BottomRef } );
}


std::optional<STACKUP_IMPEDANCE::IMPEDANCE_LINE> BOARD_IMPEDANCE::makeLine( PCB_LAYER_ID            aLayer,
                                                                           const REFERENCE_LAYERS& aRefs ) const
{
    if( GetModel( aLayer, aRefs ) == IMPEDANCE_MODEL::NONE )
        return std::nullopt;

    STACKUP_IMPEDANCE::IMPEDANCE_LINE line;
    line.SignalLayer = CopperIndex( aLayer );
    line.TopReference = aRefs.first == UNDEFINED_LAYER ? -1 : CopperIndex( aRefs.first );
    line.BottomReference = aRefs.second == UNDEFINED_LAYER ? -1 : CopperIndex( aRefs.second );
    return line;
}


std::optional<int> BOARD_IMPEDANCE::SolveWidth( PCB_LAYER_ID aLayer, std::optional<int> aGap,
                                                const REFERENCE_LAYERS& aRefs, double aTarget ) const
{
    std::optional<STACKUP_IMPEDANCE::IMPEDANCE_LINE> line = makeLine( aLayer, aRefs );

    if( !line )
        return std::nullopt;

    line->Gap = aGap && *aGap > 0 ? *aGap * 1e-9 : 0.0;

    std::optional<double> w = STACKUP_IMPEDANCE::SolveWidth( m_stackup, *line, aTarget );

    if( !w || !( *w * 1e9 < std::numeric_limits<int>::max() ) )
        return std::nullopt;

    return KiROUND( *w * 1e9 );
}


std::optional<int> BOARD_IMPEDANCE::SolveGap( PCB_LAYER_ID aLayer, int aWidth, const REFERENCE_LAYERS& aRefs,
                                              double aTargetZdiff ) const
{
    std::optional<STACKUP_IMPEDANCE::IMPEDANCE_LINE> line = makeLine( aLayer, aRefs );

    if( !line || aWidth <= 0 )
        return std::nullopt;

    line->Width = aWidth * 1e-9;

    std::optional<double> g = STACKUP_IMPEDANCE::SolveGap( m_stackup, *line, aTargetZdiff );

    if( !g || !( *g * 1e9 < std::numeric_limits<int>::max() ) )
        return std::nullopt;

    return KiROUND( *g * 1e9 );
}


std::optional<int> BOARD_IMPEDANCE::FindCoupledGap( const PCB_TRACK& aTrack ) const
{
    if( aTrack.Type() != PCB_TRACE_T && aTrack.Type() != PCB_ARC_T )
        return std::nullopt;

    const NETINFO_ITEM* net = aTrack.GetNet();

    if( !net || net->GetNetCode() <= 0 )
        return std::nullopt;

    wxString partnerName, baseName;

    if( DRC_ENGINE::MatchDpSuffix( net->GetNetname(), partnerName, baseName ) == 0 )
        return std::nullopt;

    const NETINFO_ITEM* partner = m_board->FindNet( partnerName );

    if( !partner || partner->GetNetCode() <= 0 || !m_board->GetConnectivity() )
        return std::nullopt;

    const int    width = aTrack.GetWidth();
    const double reach = std::max( 4.0 * width, (double) pcbIUScale.mmToIU( 0.5 ) );
    const bool   isArc = aTrack.Type() == PCB_ARC_T;

    std::optional<double> best;

    for( BOARD_CONNECTED_ITEM* item :
         m_board->GetConnectivity()->GetNetItems( partner->GetNetCode(), { PCB_TRACE_T, PCB_ARC_T } ) )
    {
        const PCB_TRACK* other = static_cast<const PCB_TRACK*>( item );

        if( other->GetLayer() != aTrack.GetLayer() || ( other->Type() == PCB_ARC_T ) != isArc )
            continue;

        const double halfWidths = 0.5 * ( width + other->GetWidth() );
        double       gap = 0.0;

        if( isArc )
        {
            const PCB_ARC* a = static_cast<const PCB_ARC*>( &aTrack );
            const PCB_ARC* b = static_cast<const PCB_ARC*>( other );

            if( ( a->GetCenter() - b->GetCenter() ).EuclideanNorm() > pcbIUScale.mmToIU( 0.001 ) )
                continue;

            // The partner's middle must lie within the arc's sweep, or the arc's within the partner's
            auto within = []( const PCB_ARC* aArc, const VECTOR2I& aPoint )
            {
                EDA_ANGLE start = aArc->GetArcAngleStart();
                EDA_ANGLE sweep = aArc->GetAngle();
                EDA_ANGLE at = EDA_ANGLE( aPoint - aArc->GetCenter() );

                if( sweep < ANGLE_0 )
                {
                    start += sweep;
                    sweep = -sweep;
                }

                EDA_ANGLE delta = ( at - start ).Normalize();
                return delta <= sweep;
            };

            if( !within( a, b->GetMid() ) && !within( b, a->GetMid() ) )
                continue;

            gap = std::abs( a->GetRadius() - b->GetRadius() ) - halfWidths;
        }
        else
        {
            const VECTOR2D a0( aTrack.GetStart() ), a1( aTrack.GetEnd() );
            const VECTOR2D b0( other->GetStart() ), b1( other->GetEnd() );
            const VECTOR2D dirA = a1 - a0, dirB = b1 - b0;
            const double   lenA = dirA.EuclideanNorm(), lenB = dirB.EuclideanNorm();

            if( lenA <= 0.0 || lenB <= 0.0 )
                continue;

            const VECTOR2D unitA = dirA / lenA;

            // Parallel within 1 degree (either direction)
            if( std::abs( unitA.Cross( dirB / lenB ) ) > std::sin( M_PI / 180.0 ) )
                continue;

            // Overlapping in projection onto the track
            const double t0 = ( b0 - a0 ).Dot( unitA );
            const double t1 = ( b1 - a0 ).Dot( unitA );
            const double lo = std::max( 0.0, std::min( t0, t1 ) );
            const double hi = std::min( lenA, std::max( t0, t1 ) );

            if( hi - lo <= 0.0 )
                continue;

            // Centre-line distance at the middle of the overlap
            const VECTOR2D mid = a0 + unitA * ( 0.5 * ( lo + hi ) );
            const double   distance = std::abs( unitA.Cross( b0 - mid ) );

            gap = distance - halfWidths;
        }

        if( gap <= 0.0 || gap > reach )
            continue;

        if( !best || gap < *best )
            best = gap;
    }

    if( !best )
        return std::nullopt;

    return KiROUND( *best / 1000.0 ) * 1000;
}


IMPEDANCE_KEY BOARD_IMPEDANCE::TrackKey( const PCB_TRACK& aTrack ) const
{
    IMPEDANCE_KEY key;
    key.Layer = aTrack.GetLayer();
    key.Width = aTrack.GetWidth();
    key.Gap = FindCoupledGap( aTrack ).value_or( 0 );

    const REFERENCE_LAYERS refs = GetReferenceLayers( aTrack, key.Layer );
    key.TopRef = refs.first;
    key.BottomRef = refs.second;
    return key;
}


LINE_IMPEDANCE BOARD_IMPEDANCE::AnalyseTrack( const PCB_TRACK& aTrack ) const
{
    return Analyse( TrackKey( aTrack ) );
}
