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

#include <xsignals/net_chain_builder.h>

#include <algorithm>
#include <map>
#include <numeric>
#include <set>

#include <board.h>
#include <component_classes/component_class.h>
#include <footprint.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_field.h>
#include <string_utils.h>
#include <zone.h>


namespace
{

enum class FIELD_VALUE
{
    NONE,      ///< no xSignal field (or an empty / unknown value)
    FORCE,
    BLOCK,
    ARRAY
};


FIELD_VALUE fieldValue( const FOOTPRINT& aFootprint, bool* aHasField = nullptr )
{
    if( aHasField )
        *aHasField = false;

    for( const PCB_FIELD* field : aFootprint.GetFields() )
    {
        if( !field || !field->GetName().IsSameAs( XSIGNALS_FIELD, false ) )
            continue;

        if( aHasField )
            *aHasField = true;

        wxString value = field->GetText().Strip( wxString::both );

        if( value.IsSameAs( wxS( "force" ), false ) )
            return FIELD_VALUE::FORCE;

        if( value.IsSameAs( wxS( "block" ), false ) )
            return FIELD_VALUE::BLOCK;

        if( value.IsSameAs( wxS( "array" ), false ) )
            return FIELD_VALUE::ARRAY;

        return FIELD_VALUE::NONE;
    }

    return FIELD_VALUE::NONE;
}


bool isPowerPinType( const wxString& aPinType )
{
    return aPinType.IsSameAs( wxS( "power_in" ), false ) || aPinType.IsSameAs( wxS( "power_out" ), false );
}


/// Board facts the bridge rule needs, computed once per build.
struct BRIDGE_CONTEXT
{
    explicit BRIDGE_CONTEXT( BOARD& aBoard ) :
            board( aBoard )
    {
        for( const FOOTPRINT* fp : aBoard.Footprints() )
        {
            for( const PAD* pad : fp->Pads() )
            {
                if( pad->GetNetCode() > 0 && isPowerPinType( pad->GetPinType() ) )
                    powerNets.insert( pad->GetNetCode() );
            }
        }

        for( const ZONE* zone : aBoard.Zones() )
        {
            if( !zone->GetIsRuleArea() && zone->IsOnCopperLayer() && zone->GetNetCode() > 0 )
                powerNets.insert( zone->GetNetCode() );
        }
    }

    bool isPower( int aNetCode ) const { return powerNets.count( aNetCode ) > 0; }

    bool isDiffPair( const PAD* aA, const PAD* aB ) const
    {
        NETINFO_ITEM* coupled = board.DpCoupledNet( aA->GetNet() );
        return coupled && coupled->GetNetCode() == aB->GetNetCode();
    }

    BOARD&        board;
    std::set<int> powerNets;
};


bool isMarked( const FOOTPRINT& aFootprint )
{
    const COMPONENT_CLASS* cls = aFootprint.GetComponentClass();
    return cls && cls->ContainsClassName( XSIGNALS_COMPONENT_CLASS );
}


/// The element rule shared by 2-pad parts and array elements.
bool judge( const BRIDGE_CONTEXT& aCtx, const FOOTPRINT& aFootprint, const PAD* aA, const PAD* aB,
            XSIGNALS_MODE aMode )
{
    if( aMode == XSIGNALS_MODE::OFF || !aA || !aB )
        return false;

    if( aA->GetNetCode() <= 0 || aB->GetNetCode() <= 0 || aA->GetNetCode() == aB->GetNetCode() )
        return false;

    if( aFootprint.GetDNPForVariant( aCtx.board.GetCurrentVariant() ) || aFootprint.IsNetTie() )
        return false;

    switch( fieldValue( aFootprint ) )
    {
    case FIELD_VALUE::BLOCK: return false;
    case FIELD_VALUE::FORCE: return true;
    default:                 break;
    }

    if( aCtx.isPower( aA->GetNetCode() ) || aCtx.isPower( aB->GetNetCode() ) )
        return false;

    if( aCtx.isDiffPair( aA, aB ) )
        return false;

    if( aMode == XSIGNALS_MODE::AUTO )
        return true;

    return isMarked( aFootprint );
}


/// The two netted pads of a 2-pad part, or false.
bool twoNettedPads( const FOOTPRINT& aFootprint, const PAD** aA, const PAD** aB )
{
    const PAD* pads[2] = { nullptr, nullptr };
    int        count = 0;

    for( const PAD* pad : aFootprint.Pads() )
    {
        if( pad->GetNetCode() <= 0 )
            continue;

        if( count < 2 )
            pads[count] = pad;

        ++count;
    }

    if( count != 2 )
        return false;

    *aA = pads[0];
    *aB = pads[1];
    return true;
}


struct BRIDGE_CANDIDATE
{
    const FOOTPRINT* footprint;
    const PAD*       padA;
    const PAD*       padB;
    int64_t          length;
};


int findRoot( std::map<int, int>& aParent, int aNet )
{
    auto it = aParent.find( aNet );

    if( it == aParent.end() )
    {
        aParent[aNet] = aNet;
        return aNet;
    }

    if( it->second == aNet )
        return aNet;

    int root = findRoot( aParent, it->second );
    aParent[aNet] = root;
    return root;
}

} // namespace


bool NET_CHAIN_BUILDER::IsPowerNet( const BOARD& aBoard, int aNetCode )
{
    if( aNetCode <= 0 )
        return false;

    for( const FOOTPRINT* fp : aBoard.Footprints() )
    {
        for( const PAD* pad : fp->Pads() )
        {
            if( pad->GetNetCode() == aNetCode && isPowerPinType( pad->GetPinType() ) )
                return true;
        }
    }

    for( const ZONE* zone : aBoard.Zones() )
    {
        if( !zone->GetIsRuleArea() && zone->IsOnCopperLayer() && zone->GetNetCode() == aNetCode )
            return true;
    }

    return false;
}


bool NET_CHAIN_BUILDER::IsBridge( BOARD& aBoard, const FOOTPRINT& aFootprint, XSIGNALS_MODE aMode )
{
    const PAD* a = nullptr;
    const PAD* b = nullptr;

    if( !twoNettedPads( aFootprint, &a, &b ) )
        return false;

    BRIDGE_CONTEXT ctx( aBoard );
    return judge( ctx, aFootprint, a, b, aMode );
}


std::vector<std::pair<const PAD*, const PAD*>> NET_CHAIN_BUILDER::ArrayElements( const FOOTPRINT& aFootprint,
                                                                               wxString*        aNote )
{
    std::vector<std::pair<const PAD*, const PAD*>> elements;

    bool        hasField = false;
    FIELD_VALUE value = fieldValue( aFootprint, &hasField );
    bool        forced = value == FIELD_VALUE::ARRAY;

    if( !forced )
    {
        if( hasField )
            return elements;

        const wxString item = aFootprint.GetFPID().GetLibItemName();

        if( !item.StartsWith( wxS( "R_Array_Convex_" ) ) && !item.StartsWith( wxS( "R_Array_Concave_" ) ) )
            return elements;
    }

    auto fail = [&]()
    {
        if( forced && aNote )
        {
            *aNote = wxString::Format( wxS( "%s: xSignal=array needs pads 1…2N" ),
                                       aFootprint.GetReference() );
        }

        elements.clear();
        return elements;
    };

    const size_t padCount = aFootprint.Pads().size();

    if( padCount < 4 || padCount % 2 != 0 )
        return fail();

    std::map<long, const PAD*> byNumber;

    for( const PAD* pad : aFootprint.Pads() )
    {
        long number = 0;

        if( !pad->GetNumber().ToLong( &number ) || number < 1 || number > (long) padCount
                || byNumber.count( number ) )
        {
            return fail();
        }

        byNumber[number] = pad;
    }

    const long n = (long) padCount / 2;

    for( long ii = 1; ii <= n; ++ii )
        elements.emplace_back( byNumber[ii], byNumber[2 * n + 1 - ii] );

    return elements;
}


NET_CHAINS NET_CHAIN_BUILDER::Build( BOARD& aBoard, const XSIGNALS_SETTINGS& aSettings )
{
    NET_CHAINS result;

    if( aSettings.IsReadOnly() || aSettings.m_Mode == XSIGNALS_MODE::OFF )
        return result;

    const XSIGNALS_MODE mode = aSettings.m_Mode;
    BRIDGE_CONTEXT      ctx( aBoard );

    std::vector<BRIDGE_CANDIDATE>                          candidates;
    std::vector<std::pair<const FOOTPRINT*, wxString>> partNotes;

    auto addCandidate = [&]( const FOOTPRINT* aFp, const PAD* aA, const PAD* aB )
    {
        VECTOR2D delta = VECTOR2D( aA->GetCenter() ) - VECTOR2D( aB->GetCenter() );
        candidates.push_back( { aFp, aA, aB, static_cast<int64_t>( std::llround( delta.EuclideanNorm() ) ) } );
    };

    for( const FOOTPRINT* fp : aBoard.Footprints() )
    {
        wxString note;
        auto     elements = ArrayElements( *fp, &note );

        if( !note.IsEmpty() )
            partNotes.emplace_back( fp, note );

        if( !elements.empty() )
        {
            for( const auto& [a, b] : elements )
            {
                if( judge( ctx, *fp, a, b, mode ) )
                    addCandidate( fp, a, b );
            }

            continue;
        }

        const PAD* a = nullptr;
        const PAD* b = nullptr;

        if( twoNettedPads( *fp, &a, &b ) && judge( ctx, *fp, a, b, mode ) )
            addCandidate( fp, a, b );
    }

    // Several parts across one net pair: the shortest is the bridge, the rest are parallel.
    std::map<std::pair<int, int>, std::vector<const BRIDGE_CANDIDATE*>> byPair;

    for( const BRIDGE_CANDIDATE& cand : candidates )
    {
        int a = cand.padA->GetNetCode();
        int b = cand.padB->GetNetCode();
        byPair[{ std::min( a, b ), std::max( a, b ) }].push_back( &cand );
    }

    std::vector<const BRIDGE_CANDIDATE*>                  bridges;
    std::vector<std::pair<int, const FOOTPRINT*>> parallel;   // (a net of the pair, part)

    for( auto& [pair, list] : byPair )
    {
        std::stable_sort( list.begin(), list.end(),
                          []( const BRIDGE_CANDIDATE* aL, const BRIDGE_CANDIDATE* aR )
                          {
                              if( aL->length != aR->length )
                                  return aL->length < aR->length;

                              return StrNumCmp( aL->footprint->GetReference(),
                                                aR->footprint->GetReference(), true ) < 0;
                          } );

        bridges.push_back( list.front() );

        for( size_t ii = 1; ii < list.size(); ++ii )
            parallel.emplace_back( pair.first, list[ii]->footprint );
    }

    std::map<int, int> parent;

    for( const BRIDGE_CANDIDATE* bridge : bridges )
    {
        int ra = findRoot( parent, bridge->padA->GetNetCode() );
        int rb = findRoot( parent, bridge->padB->GetNetCode() );

        if( ra != rb )
            parent[std::max( ra, rb )] = std::min( ra, rb );
    }

    std::map<int, std::vector<int>> sets;

    for( const auto& [net, unused] : parent )
        sets[findRoot( parent, net )].push_back( net );

    std::vector<NET_CHAIN>& chains = result.Mutable();
    std::map<int, size_t>   chainOfRoot;

    for( auto& [root, nets] : sets )
    {
        if( nets.size() < 2 )
            continue;

        NET_CHAIN chain;

        for( int code : nets )
        {
            if( NETINFO_ITEM* net = aBoard.FindNet( code ) )
                chain.members.push_back( net );
        }

        std::sort( chain.members.begin(), chain.members.end(),
                   []( const NETINFO_ITEM* aL, const NETINFO_ITEM* aR )
                   {
                       return aL->GetNetname() < aR->GetNetname();
                   } );

        chain.name = chain.members.front()->GetNetname();
        chainOfRoot[root] = chains.size();
        chains.push_back( std::move( chain ) );
    }

    for( const BRIDGE_CANDIDATE* bridge : bridges )
    {
        auto it = chainOfRoot.find( findRoot( parent, bridge->padA->GetNetCode() ) );

        if( it != chainOfRoot.end() )
            chains[it->second].bridges.push_back( { bridge->footprint, bridge->padA, bridge->padB } );
    }

    for( const auto& [net, fp] : parallel )
    {
        auto it = chainOfRoot.find( findRoot( parent, net ) );

        if( it == chainOfRoot.end() )
            continue;

        std::vector<const FOOTPRINT*>& list = chains[it->second].parallelParts;

        if( std::find( list.begin(), list.end(), fp ) == list.end() )
            list.push_back( fp );
    }

    for( NET_CHAIN& chain : chains )
    {
        std::stable_sort( chain.bridges.begin(), chain.bridges.end(),
                          []( const NET_CHAIN_BRIDGE& aL, const NET_CHAIN_BRIDGE& aR )
                          {
                              return StrNumCmp( aL.footprint->GetReference(), aR.footprint->GetReference(),
                                                true ) < 0;
                          } );
    }

    // Notes for parts that could not be judged land on the board and on every chain they touch.
    for( const auto& [fp, note] : partNotes )
    {
        result.MutableNotes().push_back( note );

        for( NET_CHAIN& chain : chains )
        {
            for( const PAD* pad : fp->Pads() )
            {
                if( chain.HasMember( pad->GetNetCode() ) )
                {
                    chain.notes.push_back( note );
                    break;
                }
            }
        }
    }

    std::sort( chains.begin(), chains.end(),
               []( const NET_CHAIN& aL, const NET_CHAIN& aR )
               {
                   return aL.name < aR.name;
               } );

    result.Reindex();
    return result;
}
