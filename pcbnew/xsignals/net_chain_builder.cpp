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
#include <deque>
#include <limits>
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


/**
 * Candidates that would put a differential pair's P and N into one chain: a termination network
 * (split, RC, or a resistor after the AC caps).  Each net reachable from both legs through
 * candidate parts takes the side of the leg it is nearer to (in parts); a part between the two
 * sides, or touching a net equally near both, is refused.  Returns the refused candidates' indices.
 */
std::set<size_t> crossPairCandidates( BOARD& aBoard, const std::vector<BRIDGE_CANDIDATE>& aCandidates )
{
    std::map<int, std::vector<std::pair<int, size_t>>> adjacent;   // net → (net, candidate)

    for( size_t ii = 0; ii < aCandidates.size(); ++ii )
    {
        int a = aCandidates[ii].padA->GetNetCode();
        int b = aCandidates[ii].padB->GetNetCode();
        adjacent[a].emplace_back( b, ii );
        adjacent[b].emplace_back( a, ii );
    }

    auto distances = [&]( int aFrom )
    {
        std::map<int, int> dist{ { aFrom, 0 } };
        std::deque<int>    queue{ aFrom };

        while( !queue.empty() )
        {
            int net = queue.front();
            queue.pop_front();

            for( const auto& [next, unused] : adjacent[net] )
            {
                if( dist.emplace( next, dist[net] + 1 ).second )
                    queue.push_back( next );
            }
        }

        return dist;
    };

    std::set<size_t>                refused;
    std::set<std::pair<int, int>>   pairs;

    for( const auto& [code, unused] : adjacent )
    {
        NETINFO_ITEM* net = aBoard.FindNet( code );
        NETINFO_ITEM* coupled = net ? aBoard.DpCoupledNet( net ) : nullptr;

        if( coupled && adjacent.count( coupled->GetNetCode() ) )
            pairs.emplace( std::min( code, coupled->GetNetCode() ), std::max( code, coupled->GetNetCode() ) );
    }

    for( const auto& [p, n] : pairs )
    {
        std::map<int, int> fromP = distances( p );
        std::map<int, int> fromN = distances( n );

        if( !fromP.count( n ) )
            continue;   // no path from P to N through candidate parts

        // −1: P side, +1: N side, 0: as near to both.
        auto side = [&]( int aNet )
        {
            int dp = fromP.count( aNet ) ? fromP[aNet] : std::numeric_limits<int>::max();
            int dn = fromN.count( aNet ) ? fromN[aNet] : std::numeric_limits<int>::max();
            return dp < dn ? -1 : ( dn < dp ? 1 : 0 );
        };

        for( size_t ii = 0; ii < aCandidates.size(); ++ii )
        {
            int a = aCandidates[ii].padA->GetNetCode();
            int b = aCandidates[ii].padB->GetNetCode();

            if( !fromP.count( a ) )
                continue;   // not in this pair's component

            int sa = side( a );
            int sb = side( b );

            if( sa == 0 || sb == 0 || sa != sb )
                refused.insert( ii );
        }
    }

    return refused;
}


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


/// "U1.3" for a pad.
wxString padName( const PAD* aPad )
{
    const FOOTPRINT* fp = aPad->GetParentFootprint();
    return wxString::Format( wxS( "%s.%s" ), fp ? fp->GetReference() : wxString( wxS( "?" ) ),
                             aPad->GetNumber() );
}


/// Natural order of pads: reference, then pad number.
bool padLess( const PAD* aL, const PAD* aR )
{
    const FOOTPRINT* lf = aL->GetParentFootprint();
    const FOOTPRINT* rf = aR->GetParentFootprint();
    int              cmp = StrNumCmp( lf ? lf->GetReference() : wxString(),
                                      rf ? rf->GetReference() : wxString(), true );

    if( cmp != 0 )
        return cmp < 0;

    return StrNumCmp( aL->GetNumber(), aR->GetNumber(), true ) < 0;
}


/// The pad a signal pad is paired with inside its part: the other pad of a 2-pad part, or its
/// element partner in a resistor array.  Null otherwise.
const PAD* partnerPad( const FOOTPRINT& aFootprint, const PAD* aPad )
{
    const PAD* a = nullptr;
    const PAD* b = nullptr;

    if( twoNettedPads( aFootprint, &a, &b ) )
        return a == aPad ? b : ( b == aPad ? a : nullptr );

    for( const auto& [ea, eb] : NET_CHAIN_BUILDER::ArrayElements( aFootprint, nullptr ) )
    {
        if( ea == aPad )
            return eb;

        if( eb == aPad )
            return ea;
    }

    return nullptr;
}


int nettedPadCount( const FOOTPRINT& aFootprint )
{
    int count = 0;

    for( const PAD* pad : aFootprint.Pads() )
    {
        if( pad->GetNetCode() > 0 )
            ++count;
    }

    return count;
}


/**
 * A pad that cannot be a chain end: a one-pad part (test point), a shunt (the part's other pad
 * is on a power net and the part has no power pin of its own, e.g. a pull-up or a termination
 * to VTT), or a P↔N termination across a diff pair.
 */
bool isNotAnEnd( const BRIDGE_CONTEXT& aCtx, const FOOTPRINT& aFootprint, const PAD* aPad )
{
    if( nettedPadCount( aFootprint ) == 1 )
        return true;

    const PAD* partner = partnerPad( aFootprint, aPad );

    if( !partner || partner->GetNetCode() <= 0 )
        return false;

    if( aCtx.isPower( partner->GetNetCode() ) && !isPowerPinType( aPad->GetPinType() )
            && !isPowerPinType( partner->GetPinType() ) )
    {
        return true;
    }

    return aCtx.isDiffPair( aPad, partner );
}


/// Find "REF.PAD" on the board; null when unknown.
const PAD* findPadByName( const BOARD& aBoard, const wxString& aName )
{
    wxString ref = aName.BeforeFirst( '.' );
    wxString number = aName.AfterFirst( '.' );

    if( ref.IsEmpty() || number.IsEmpty() )
        return nullptr;

    const FOOTPRINT* fp = aBoard.FindFootprintByReference( ref.Strip( wxString::both ) );

    return fp ? fp->FindPadByNumber( number.Strip( wxString::both ) ) : nullptr;
}


/// Chain names: user override, else the shortest user-given short name, else Chain-<net>.
void nameChains( std::vector<NET_CHAIN>& aChains, const XSIGNALS_SETTINGS& aSettings,
                 std::vector<NETINFO_ITEM*>& aNameNets )
{
    aNameNets.assign( aChains.size(), nullptr );
    std::vector<bool> fromShortName( aChains.size(), false );

    for( size_t ii = 0; ii < aChains.size(); ++ii )
    {
        NET_CHAIN&            chain = aChains[ii];
        std::vector<wxString> keys;

        for( NETINFO_ITEM* net : chain.members )
        {
            if( aSettings.m_ChainNames.count( net->GetNetname() ) )
                keys.push_back( net->GetNetname() );
        }

        if( !keys.empty() )
        {
            std::sort( keys.begin(), keys.end() );
            chain.name = aSettings.m_ChainNames.at( keys.front() );

            for( NETINFO_ITEM* net : chain.members )
            {
                if( net->GetNetname() == keys.front() )
                    aNameNets[ii] = net;
            }

            if( keys.size() > 1 )
            {
                chain.notes.push_back( wxString::Format( _( "Several names are set for this chain; using "
                                                            "'%s' (from %s)." ),
                                                         chain.name, keys.front() ) );
            }

            continue;
        }

        NETINFO_ITEM* best = nullptr;

        for( NETINFO_ITEM* net : chain.members )
        {
            if( net->HasAutoGeneratedNetname() )
                continue;

            if( !best || net->GetShortNetname().length() < best->GetShortNetname().length()
                    || ( net->GetShortNetname().length() == best->GetShortNetname().length()
                         && net->GetShortNetname() < best->GetShortNetname() ) )
            {
                best = net;
            }
        }

        if( best )
        {
            chain.name = best->GetShortNetname();
            aNameNets[ii] = best;
            fromShortName[ii] = true;
        }
        else
        {
            // Members are sorted by full name.
            chain.name = wxS( "Chain-" ) + chain.members.front()->GetNetname();
            aNameNets[ii] = chain.members.front();
        }
    }

    // Two chains with the same short name both use full names.
    std::map<wxString, int> shortCount;

    for( size_t ii = 0; ii < aChains.size(); ++ii )
    {
        if( fromShortName[ii] )
            shortCount[aChains[ii].name]++;
    }

    for( size_t ii = 0; ii < aChains.size(); ++ii )
    {
        if( fromShortName[ii] && shortCount[aChains[ii].name] > 1 )
            aChains[ii].name = aNameNets[ii]->GetNetname();
    }

    // Any remaining clash (e.g. one override used twice) is made unique, with a note.
    std::set<wxString> used;

    for( NET_CHAIN& chain : aChains )
    {
        wxString base = chain.name;
        int      n = 2;

        while( used.count( chain.name ) )
            chain.name = wxString::Format( wxS( "%s_%d" ), base, n++ );

        if( chain.name != base )
        {
            chain.notes.push_back( wxString::Format( _( "The name '%s' is used by another chain; renamed "
                                                        "to '%s'." ),
                                                     base, chain.name ) );
        }

        used.insert( chain.name );
    }
}


/// Ends: from the settings, else the two remaining end pads.
void findEnds( BOARD& aBoard, const BRIDGE_CONTEXT& aCtx, NET_CHAIN& aChain, const XSIGNALS_SETTINGS& aSettings )
{
    auto onChain = [&]( const PAD* aPad )
    {
        return aPad && aChain.HasMember( aPad->GetNetCode() );
    };

    auto it = aSettings.m_Terminals.find( aChain.name );

    if( it != aSettings.m_Terminals.end() )
    {
        const PAD* a = findPadByName( aBoard, it->second.first );
        const PAD* b = findPadByName( aBoard, it->second.second );

        if( onChain( a ) && onChain( b ) && a != b )
        {
            aChain.terminalA = a->m_Uuid;
            aChain.terminalB = b->m_Uuid;
            return;
        }

        wxString bad = onChain( a ) ? it->second.second : it->second.first;
        aChain.notes.push_back( wxString::Format( _( "End %s is not a pad on this chain; using the "
                                                     "automatic ends." ),
                                                  bad ) );
    }

    std::set<const PAD*> excluded;

    for( const NET_CHAIN_BRIDGE& bridge : aChain.bridges )
    {
        excluded.insert( bridge.padA );
        excluded.insert( bridge.padB );
    }

    for( const FOOTPRINT* fp : aChain.parallelParts )
    {
        for( const PAD* pad : fp->Pads() )
            excluded.insert( pad );
    }

    std::vector<const PAD*> candidates;

    for( const FOOTPRINT* fp : aBoard.Footprints() )
    {
        for( const PAD* pad : fp->Pads() )
        {
            if( !onChain( pad ) || excluded.count( pad ) )
                continue;

            if( isNotAnEnd( aCtx, *fp, pad ) )
                continue;

            candidates.push_back( pad );
        }
    }

    std::sort( candidates.begin(), candidates.end(), padLess );

    if( candidates.size() == 2 )
    {
        aChain.terminalA = candidates[0]->m_Uuid;
        aChain.terminalB = candidates[1]->m_Uuid;
        return;
    }

    wxString list;

    for( size_t ii = 0; ii < candidates.size() && ii < 4; ++ii )
        list << ( ii ? wxS( ", " ) : wxS( "" ) ) << padName( candidates[ii] );

    if( candidates.size() > 4 )
        list << wxS( ", …" );

    aChain.notes.push_back( wxString::Format( _( "%d end pads (%s): set the ends on the xSignals page." ),
                                              (int) candidates.size(), list ) );
}


/// Members and bridges in order from end A (or from the naming net when there are no ends).
void orderChain( BOARD& aBoard, NET_CHAIN& aChain, NETINFO_ITEM* aStartNet )
{
    if( aChain.terminalA != niluuid )
    {
        if( const PAD* padA = aBoard.FindPadByUuid( aChain.terminalA ) )
        {
            if( NETINFO_ITEM* net = padA->GetNet() )
                aStartNet = net;
        }
    }

    if( !aStartNet )
        aStartNet = aChain.members.front();

    std::vector<NETINFO_ITEM*>    members;
    std::vector<NET_CHAIN_BRIDGE> bridges;
    std::set<int>                 visited;
    std::vector<bool>             used( aChain.bridges.size(), false );
    std::vector<NETINFO_ITEM*>    queue = { aStartNet };

    visited.insert( aStartNet->GetNetCode() );

    for( size_t head = 0; head < queue.size(); ++head )
    {
        NETINFO_ITEM* net = queue[head];
        members.push_back( net );

        for( size_t ii = 0; ii < aChain.bridges.size(); ++ii )
        {
            if( used[ii] )
                continue;

            NET_CHAIN_BRIDGE bridge = aChain.bridges[ii];

            if( bridge.padB->GetNetCode() == net->GetNetCode() )
                std::swap( bridge.padA, bridge.padB );

            if( bridge.padA->GetNetCode() != net->GetNetCode() )
                continue;

            int other = bridge.padB->GetNetCode();

            if( visited.count( other ) )
                continue;

            used[ii] = true;
            bridges.push_back( bridge );
            visited.insert( other );
            queue.push_back( bridge.padB->GetNet() );
        }
    }

    for( NETINFO_ITEM* net : aChain.members )
    {
        if( !visited.count( net->GetNetCode() ) )
            members.push_back( net );
    }

    for( size_t ii = 0; ii < aChain.bridges.size(); ++ii )
    {
        if( !used[ii] )
            bridges.push_back( aChain.bridges[ii] );
    }

    aChain.members = std::move( members );
    aChain.bridges = std::move( bridges );
}


/// P/N partners: X and Y pair when every diff-pair partner of X's members is in Y and back.
void pairChains( BOARD& aBoard, std::vector<NET_CHAIN>& aChains )
{
    std::map<int, int> chainOfNet;

    for( size_t ii = 0; ii < aChains.size(); ++ii )
    {
        for( NETINFO_ITEM* net : aChains[ii].members )
            chainOfNet[net->GetNetCode()] = (int) ii;
    }

    // -1: no partner at all; -2: partners spread or outside chains; else the partner chain.
    std::vector<int> target( aChains.size(), -1 );

    for( size_t ii = 0; ii < aChains.size(); ++ii )
    {
        for( NETINFO_ITEM* net : aChains[ii].members )
        {
            NETINFO_ITEM* coupled = aBoard.DpCoupledNet( net );

            if( !coupled )
                continue;

            auto it = chainOfNet.find( coupled->GetNetCode() );
            int  idx = it == chainOfNet.end() ? -2 : it->second;

            if( idx == (int) ii )
                idx = -2;

            if( target[ii] == -1 )
                target[ii] = idx;
            else if( target[ii] != idx )
                target[ii] = -2;
        }
    }

    for( size_t ii = 0; ii < aChains.size(); ++ii )
    {
        int jj = target[ii];

        if( jj >= 0 && target[jj] == (int) ii )
            aChains[ii].coupledChain = aChains[jj].name;
        else if( target[ii] == -2 || ( jj >= 0 && target[jj] != (int) ii ) )
            aChains[ii].notes.push_back( _( "The diff-pair partners of this chain's nets are not all in one "
                                            "chain; it has no P/N partner." ) );
    }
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

    // A termination network across a differential pair never joins P with N.
    std::set<size_t> crossing = crossPairCandidates( aBoard, candidates );

    for( size_t ii : crossing )
    {
        partNotes.emplace_back( candidates[ii].footprint,
                                wxString::Format( _( "%s joins the two legs of a differential pair "
                                                     "(termination); not a series part." ),
                                                  candidates[ii].footprint->GetReference() ) );
    }

    // Several parts across one net pair: the shortest is the bridge, the rest are parallel.
    std::map<std::pair<int, int>, std::vector<const BRIDGE_CANDIDATE*>> byPair;

    for( size_t ci = 0; ci < candidates.size(); ++ci )
    {
        if( crossing.count( ci ) )
            continue;

        const BRIDGE_CANDIDATE& cand = candidates[ci];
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

    std::vector<NETINFO_ITEM*> nameNets;
    nameChains( chains, aSettings, nameNets );

    for( size_t ii = 0; ii < chains.size(); ++ii )
    {
        findEnds( aBoard, ctx, chains[ii], aSettings );
        orderChain( aBoard, chains[ii], nameNets[ii] );
    }

    pairChains( aBoard, chains );

    std::sort( chains.begin(), chains.end(),
               []( const NET_CHAIN& aL, const NET_CHAIN& aR )
               {
                   return StrNumCmp( aL.name, aR.name, true ) < 0;
               } );

    result.Reindex();
    return result;
}
