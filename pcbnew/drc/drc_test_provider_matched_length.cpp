/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers.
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

#include <common.h>
#include <board.h>
#include <board_design_settings.h>
#include <footprint.h>
#include <pad.h>
#include <pcb_track.h>
#include <drc/drc_item.h>
#include <drc/drc_test_provider.h>
#include <drc/drc_length_report.h>
#include <drc/drc_chain_topology.h>
#include <length_delay_calculation/length_delay_calculation.h>
#include <lset.h>
#include <net_chain_bridging.h>
#include <xsignals/net_chain_totals.h>
#include <xsignals/net_chains.h>

#include <connectivity/connectivity_data.h>
#include <connectivity/from_to_cache.h>


/*
    Single-ended matched length + skew + via count test.
    Errors generated:
    - DRCE_LENGTH_OUT_OF_RANGE
    - DRCE_SKEW_OUT_OF_RANGE
    - DRCE_TOO_MANY_VIAS
    Todo: arc support
*/

class DRC_TEST_PROVIDER_MATCHED_LENGTH : public DRC_TEST_PROVIDER
{
public:
    DRC_TEST_PROVIDER_MATCHED_LENGTH () :
        m_board( nullptr )
    {}

    virtual ~DRC_TEST_PROVIDER_MATCHED_LENGTH() = default;

    virtual bool Run() override;

    virtual const wxString GetName() const override { return wxT( "length" ); };

private:

    bool runInternal( bool aDelayReportMode = false );

    using CONNECTION = DRC_LENGTH_REPORT::ENTRY;

    void checkLengths( const DRC_CONSTRAINT& aConstraint,
                       const std::vector<CONNECTION>& aMatchedConnections, bool aNetChains = false );
    void checkSkews( const DRC_CONSTRAINT& aConstraint,
                     const std::vector<CONNECTION>& aMatchedConnections );

    /// kicad-custom xSignals: net_chain_skew.  One entry per chain the matched nets belong to
    /// (its ComputeNetChainTotals total) plus one per matched net in no chain; then KiCad's skew
    /// check (checkSkews).  within_diff_pairs pairs chains by their P/N partner and plain nets by
    /// DpCoupledNet; unpaired entries are skipped.  A chain entry has no netinfo: checkSkews
    /// names the chain in its message and attaches every item of the chain.
    void checkChainSkews( const DRC_CONSTRAINT& aConstraint,
                          const std::vector<CONNECTION>& aMatchedConnections );
    void checkViaCounts( const DRC_CONSTRAINT& aConstraint,
                         const std::vector<CONNECTION>& aMatchedConnections );
    void checkStubLengths( const DRC_CONSTRAINT& aConstraint,
                           DRC_RULE* aRule,
                           const std::vector<CONNECTION>& aMatchedConnections );

    // Lazily-built shared topology view of a named chain, built from every
    // item on the board that carries that chain.  Cached for the duration of
    // a single DRC pass so two rules constraining the same chain don't
    // rebuild the graph (the topology is a property of the routed copper,
    // not of which rule matched).
    std::shared_ptr<CHAIN_TOPOLOGY> chainTopologyFor( const wxString& aChain );

private:
    BOARD*                                                  m_board;
    DRC_LENGTH_REPORT                                       m_report;
    std::map<wxString, std::shared_ptr<CHAIN_TOPOLOGY>>     m_chainTopoCache;
};

void DRC_TEST_PROVIDER_MATCHED_LENGTH::checkLengths( const DRC_CONSTRAINT& aConstraint,
                                                     const std::vector<CONNECTION>& aMatchedConnections,
                                                     bool aNetChains )
{
    for( const DRC_LENGTH_REPORT::ENTRY& ent : aMatchedConnections )
    {
        bool minViolation = false;
        bool maxViolation = false;
        int  minLen = 0;
        int  maxLen = 0;

        const bool          isTimeDomain = aConstraint.GetOption( DRC_CONSTRAINT::OPTIONS::TIME_DOMAIN );
        const EDA_DATA_TYPE dataType = isTimeDomain ? EDA_DATA_TYPE::TIME : EDA_DATA_TYPE::DISTANCE;

        if( !isTimeDomain )
        {
            if( aConstraint.GetValue().HasMin() && ent.total < aConstraint.GetValue().Min() )
            {
                minViolation = true;
                minLen = aConstraint.GetValue().Min();
            }
            else if( aConstraint.GetValue().HasMax() && ent.total > aConstraint.GetValue().Max() )
            {
                maxViolation = true;
                maxLen = aConstraint.GetValue().Max();
            }
        }
        else
        {
            if( aConstraint.GetValue().HasMin() && ent.totalDelay < aConstraint.GetValue().Min() )
            {
                minViolation = true;
                minLen = aConstraint.GetValue().Min();
            }
            else if( aConstraint.GetValue().HasMax() && ent.totalDelay > aConstraint.GetValue().Max() )
            {
                maxViolation = true;
                maxLen = aConstraint.GetValue().Max();
            }
        }

        if( ( minViolation || maxViolation ) )
        {
            std::shared_ptr<DRC_ITEM> drcItem = DRC_ITEM::Create( DRCE_LENGTH_OUT_OF_RANGE );
            wxString                  detail;

            if( minViolation )
            {
                detail = formatMsg( _( "(%s min length %s; actual %s)" ),
                                    aConstraint.GetName(),
                                    minLen,
                                    aConstraint.GetOption( DRC_CONSTRAINT::OPTIONS::TIME_DOMAIN )
                                            ? ent.totalDelay
                                            : ent.total,
                                    dataType );
            }
            else if( maxViolation )
            {
                detail = formatMsg( _( "(%s max length %s; actual %s)" ),
                                    aConstraint.GetName(),
                                    maxLen,
                                    aConstraint.GetOption( DRC_CONSTRAINT::OPTIONS::TIME_DOMAIN )
                                            ? ent.totalDelay
                                            : ent.total,
                                    dataType );
            }

            // kicad-custom: name the chain a net_chain_length violation is about.
            if( aNetChains )
                detail = wxString::Format( _( "%s on net chain '%s'" ), detail, ent.netname );

            drcItem->SetErrorDetail( detail );

            for( auto offendingTrack : ent.items )
                drcItem->AddItem( offendingTrack );

            drcItem->SetViolatingRule( aConstraint.GetParentRule() );

            reportViolation( drcItem, ( *ent.items.begin() )->GetPosition(), ( *ent.items.begin() )->GetLayer() );
        }
    }
}

void DRC_TEST_PROVIDER_MATCHED_LENGTH::checkSkews( const DRC_CONSTRAINT& aConstraint,
                                                   const std::vector<CONNECTION>& aMatchedConnections )
{
    auto checkSkewsImpl = [this, &aConstraint]( const std::vector<CONNECTION>& connections )
    {
        const bool          isTimeDomain = aConstraint.GetOption( DRC_CONSTRAINT::OPTIONS::TIME_DOMAIN );
        const EDA_DATA_TYPE dataType = isTimeDomain ? EDA_DATA_TYPE::TIME : EDA_DATA_TYPE::DISTANCE;

        double   maxLength = 0;
        wxString maxNetname;

        // The reference is compared with itself, so the minimum must not be applied to it.
        const DRC_LENGTH_REPORT::ENTRY* referenceEntry = nullptr;

        if( !isTimeDomain )
        {
            for( const DRC_LENGTH_REPORT::ENTRY& ent : connections )
            {
                if( !referenceEntry || ent.total > maxLength )
                {
                    maxLength = ent.total;
                    maxNetname = ent.netname;
                    referenceEntry = &ent;
                }
            }
        }
        else
        {
            for( const DRC_LENGTH_REPORT::ENTRY& ent : connections )
            {
                if( !referenceEntry || ent.totalDelay > maxLength )
                {
                    maxLength = ent.totalDelay;
                    maxNetname = ent.netname;
                    referenceEntry = &ent;
                }
            }
        }

        for( const DRC_LENGTH_REPORT::ENTRY& ent : connections )
        {
            int skew = isTimeDomain ? KiROUND( ent.totalDelay - maxLength )
                                    : KiROUND( ent.total - maxLength );

            bool fail_min = false;
            bool fail_max = false;

            if( aConstraint.GetValue().HasMax() && abs( skew ) > aConstraint.GetValue().Max() )
                fail_max = true;
            else if( aConstraint.GetValue().HasMin() && &ent != referenceEntry
                     && abs( skew ) < aConstraint.GetValue().Min() )
                fail_min = true;

            if( fail_min || fail_max )
            {
                std::shared_ptr<DRC_ITEM> drcItem = DRC_ITEM::Create( DRCE_SKEW_OUT_OF_RANGE );
                wxString                  msg;

                double reportTotal = isTimeDomain ? ent.totalDelay : ent.total;

                if( fail_min )
                {
                    msg.Printf( _( "(%s min skew %s; actual %s; target net length %s (from %s); actual %s)" ),
                                aConstraint.GetName(),
                                MessageTextFromValue( aConstraint.GetValue().Min(), true, dataType ),
                                MessageTextFromValue( skew, true, dataType ),
                                MessageTextFromValue( maxLength, true, dataType ),
                                maxNetname,
                                MessageTextFromValue( reportTotal, true, dataType ) );
                }
                else
                {
                    msg.Printf( _( "(%s max skew %s; actual %s; target net length %s (from %s); actual %s)" ),
                                aConstraint.GetName(),
                                MessageTextFromValue( aConstraint.GetValue().Max(), true, dataType ),
                                MessageTextFromValue( skew, true, dataType ),
                                MessageTextFromValue( maxLength, true, dataType ),
                                maxNetname,
                                MessageTextFromValue( reportTotal, true, dataType ) );
                }

                // kicad-custom: a net chain entry (no netinfo) names its chain and carries all of
                // its items.
                const bool isChain = ent.netinfo == nullptr;

                if( isChain )
                    msg = wxString::Format( _( "%s on net chain '%s'" ), msg, ent.netname );

                drcItem->SetErrorDetail( msg );

                for( BOARD_CONNECTED_ITEM* offendingTrack : ent.items )
                {
                    if( isChain )
                        drcItem->AddItem( offendingTrack );
                    else
                        drcItem->SetItems( offendingTrack );
                }

                drcItem->SetViolatingRule( aConstraint.GetParentRule() );

                reportViolation( drcItem, ( *ent.items.begin() )->GetPosition(), ( *ent.items.begin() )->GetLayer() );
            }
        }
    };

    if( aConstraint.GetOption( DRC_CONSTRAINT::OPTIONS::SKEW_WITHIN_DIFF_PAIRS ) )
    {
        // Find all pairs of nets in the matched connections
        std::map<int, CONNECTION> netcodeMap;

        for( const DRC_LENGTH_REPORT::ENTRY& ent : aMatchedConnections )
            netcodeMap[ent.netcode] = ent;

        std::vector<std::vector<CONNECTION>> matchedDiffPairs;

        for( auto& [netcode, connection] : netcodeMap )
        {
            NETINFO_ITEM* matchedNet = m_board->DpCoupledNet( connection.netinfo );

            if( matchedNet )
            {
                int matchedNetcode = matchedNet->GetNetCode();

                if( netcodeMap.count( matchedNetcode ) )
                {
                    std::vector<CONNECTION> pair{ connection, netcodeMap[matchedNetcode] };
                    matchedDiffPairs.emplace_back( std::move( pair ) );
                    netcodeMap.erase( matchedNetcode );
                }
            }
        }

        // Test all found pairs of nets
        for( const std::vector<CONNECTION>& matchedDiffPair : matchedDiffPairs )
            checkSkewsImpl( matchedDiffPair );
    }
    else
    {
        // Test all matched nets as a group
        checkSkewsImpl( aMatchedConnections );
    }
}


void DRC_TEST_PROVIDER_MATCHED_LENGTH::checkChainSkews( const DRC_CONSTRAINT&          aConstraint,
                                                        const std::vector<CONNECTION>& aMatchedConnections )
{
    const NET_CHAINS& chains = m_board->GetNetChains();

    std::vector<CONNECTION>       entries;
    std::vector<const NET_CHAIN*> entryChains;    // parallel to entries; null for a plain net
    std::map<wxString, size_t>    chainEntries;   // chain name -> index into entries

    for( const CONNECTION& conn : aMatchedConnections )
    {
        const NET_CHAIN* chain = conn.netinfo ? chains.ForNet( conn.netcode ) : nullptr;

        if( !chain )
        {
            entries.push_back( conn );
            entryChains.push_back( nullptr );
            continue;
        }

        if( chainEntries.count( chain->name ) )
            continue;

        NET_CHAIN_TOTALS totals = ComputeNetChainTotals( *m_board, *chain );
        CONNECTION       ent = conn;

        ent.netname = chain->name;
        ent.netcode = -1;
        ent.netinfo = nullptr;     // marks a chain entry for checkSkews()
        ent.total = static_cast<double>( totals.length );
        ent.totalDelay = static_cast<double>( totals.delay );
        ent.totalRoute = static_cast<double>( totals.length );
        ent.totalRouteDelay = static_cast<double>( totals.delay );
        ent.totalVia = 0;
        ent.totalViaDelay = 0;
        ent.totalPadToDie = 0;
        ent.totalPadToDieDelay = 0;
        ent.items = NetChainItems( *m_board, *chain );

        if( ent.items.empty() )
            continue;

        chainEntries[chain->name] = entries.size();
        entries.push_back( std::move( ent ) );
        entryChains.push_back( chain );
    }

    // The pairing is done here, so checkSkews() sees each group without within_diff_pairs.
    DRC_CONSTRAINT groupConstraint = aConstraint;
    groupConstraint.ClearOption( DRC_CONSTRAINT::OPTIONS::SKEW_WITHIN_DIFF_PAIRS );

    if( !aConstraint.GetOption( DRC_CONSTRAINT::OPTIONS::SKEW_WITHIN_DIFF_PAIRS ) )
    {
        checkSkews( groupConstraint, entries );
        return;
    }

    std::map<int, size_t> plainEntries;   // net code -> index into entries

    for( size_t ii = 0; ii < entries.size(); ++ii )
    {
        if( !entryChains[ii] )
            plainEntries[entries[ii].netcode] = ii;
    }

    std::vector<bool> paired( entries.size(), false );

    for( size_t ii = 0; ii < entries.size(); ++ii )
    {
        if( paired[ii] )
            continue;

        std::optional<size_t> partner;

        if( entryChains[ii] )
        {
            if( const NET_CHAIN* coupled = chains.Coupled( *entryChains[ii] ) )
            {
                auto it = chainEntries.find( coupled->name );

                if( it != chainEntries.end() && it->second != ii && !paired[it->second] )
                    partner = it->second;
            }
        }
        else if( NETINFO_ITEM* coupled = m_board->DpCoupledNet( entries[ii].netinfo ) )
        {
            auto it = plainEntries.find( coupled->GetNetCode() );

            if( it != plainEntries.end() && it->second != ii && !paired[it->second] )
                partner = it->second;
        }

        if( !partner )
            continue;

        paired[ii] = true;
        paired[*partner] = true;
        checkSkews( groupConstraint, { entries[ii], entries[*partner] } );
    }
}


void DRC_TEST_PROVIDER_MATCHED_LENGTH::checkViaCounts( const DRC_CONSTRAINT& aConstraint,
                                                       const std::vector<CONNECTION>& aMatchedConnections )
{
    for( const auto& ent : aMatchedConnections )
    {
        std::shared_ptr<DRC_ITEM> drcItem = nullptr;

        if( aConstraint.GetValue().HasMax() && ent.viaCount > aConstraint.GetValue().Max() )
        {
            drcItem = DRC_ITEM::Create( DRCE_VIA_COUNT_OUT_OF_RANGE );
            wxString msg = wxString::Format( _( "(%s max count %d; actual %d)" ),
                                             aConstraint.GetName(),
                                             aConstraint.GetValue().Max(),
                                             ent.viaCount );

            drcItem->SetErrorMessage( _( "Too many vias on a connection" ) + wxS( " " ) + msg );
        }
        else if( aConstraint.GetValue().HasMin() && ent.viaCount < aConstraint.GetValue().Min() )
        {
            drcItem = DRC_ITEM::Create( DRCE_VIA_COUNT_OUT_OF_RANGE );
            wxString msg = wxString::Format( _( "(%s min count %d; actual %d)" ),
                                             aConstraint.GetName(),
                                             aConstraint.GetValue().Min(),
                                             ent.viaCount );

            drcItem->SetErrorMessage( _( "Too few vias on a connection" ) + wxS( " " ) + msg );
        }

        if( drcItem )
        {
            for( const BOARD_CONNECTED_ITEM* offendingTrack : ent.items )
                drcItem->SetItems( offendingTrack );

            drcItem->SetViolatingRule( aConstraint.GetParentRule() );

            reportViolation( drcItem, ( *ent.items.begin() )->GetPosition(), ( *ent.items.begin() )->GetLayer() );
        }
    }
}


bool DRC_TEST_PROVIDER_MATCHED_LENGTH::Run()
{
    return runInternal( false );
}


bool DRC_TEST_PROVIDER_MATCHED_LENGTH::runInternal( bool aDelayReportMode )
{
    m_board = m_drcEngine->GetBoard();
    m_report.Clear();
    m_chainTopoCache.clear();

    if( !aDelayReportMode )
    {
        if( !reportPhase( _( "Gathering length-constrained connections..." ) ) )
            return false;
    }

    LSET boardCopperLayers = LSET::AllCuMask( m_board->GetCopperLayerCount() );
    std::map<DRC_RULE*, std::set<BOARD_CONNECTED_ITEM*> > itemSets;

    std::shared_ptr<FROM_TO_CACHE> ftCache = m_board->GetConnectivity()->GetFromToCache();

    ftCache->Rebuild( m_board );

    const size_t progressDelta = 100;
    size_t       count = 0;
    size_t       ii = 0;

    forEachGeometryItem( { PCB_TRACE_T, PCB_ARC_T, PCB_VIA_T, PCB_PAD_T }, boardCopperLayers,
            [&]( BOARD_ITEM *item ) -> bool
            {
                count++;
                return true;
            } );

    forEachGeometryItem( { PCB_TRACE_T, PCB_ARC_T, PCB_VIA_T, PCB_PAD_T }, boardCopperLayers,
            [&]( BOARD_ITEM *item ) -> bool
            {
                if( !reportProgress( ii++, count, progressDelta ) )
                    return false;

                for( DRC_CONSTRAINT_T jj : { LENGTH_CONSTRAINT, NET_CHAIN_LENGTH_CONSTRAINT,
                                             NET_CHAIN_STUB_LENGTH_CONSTRAINT,
                                             SKEW_CONSTRAINT, NET_CHAIN_SKEW_CONSTRAINT,
                                             VIA_COUNT_CONSTRAINT } )
                {
                    DRC_CONSTRAINT constraint = m_drcEngine->EvalRules( jj, item, nullptr, item->GetLayer() );

                    if( constraint.IsNull() )
                        continue;

                    BOARD_CONNECTED_ITEM* citem = static_cast<BOARD_CONNECTED_ITEM*>( item );

                    itemSets[ constraint.GetParentRule() ].insert( citem );
                }

                return true;
            } );

    LENGTH_DELAY_CALCULATION* calc = m_board->GetLengthCalculation();

    std::map< DRC_RULE*, std::vector<CONNECTION> > matches;

    for( const auto& [rule, ruleItems] : itemSets )
    {
        std::map<int, std::set<BOARD_CONNECTED_ITEM*> > netMap;

        for( BOARD_CONNECTED_ITEM* item : ruleItems )
            netMap[item->GetNetCode()].insert( item );

        for( const auto& [netCode, netItems] : netMap )
        {
            std::vector<LENGTH_DELAY_CALCULATION_ITEM> lengthItems;
            lengthItems.reserve( netItems.size() );

            CONNECTION ent;
            ent.items = netItems;
            ent.netcode = netCode;
            ent.netname = m_board->GetNetInfo().GetNetItem( ent.netcode )->GetNetname();
            ent.netinfo = m_board->GetNetInfo().GetNetItem( ent.netcode );

            ent.viaCount = 0;
            ent.totalRoute = 0;
            ent.totalVia = 0;
            ent.totalPadToDie = 0;
            ent.fromItem = nullptr;
            ent.toItem = nullptr;

            for( BOARD_CONNECTED_ITEM* item : netItems )
            {
                LENGTH_DELAY_CALCULATION_ITEM lengthItem = calc->GetLengthCalculationItem( item );

                if( lengthItem.Type() != LENGTH_DELAY_CALCULATION_ITEM::TYPE::UNKNOWN )
                    lengthItems.emplace_back( lengthItem );
            }

            constexpr PATH_OPTIMISATIONS opts = {
                .OptimiseVias = true, .MergeTracks = true, .OptimiseTracesInPads = true, .InferViaInPad = false
            };
            LENGTH_DELAY_STATS details = calc->CalculateLengthDetails( lengthItems, opts, nullptr, nullptr,
                                                                       LENGTH_DELAY_LAYER_OPT::NO_LAYER_DETAIL,
                                                                       LENGTH_DELAY_DOMAIN_OPT::WITH_DELAY_DETAIL );
            ent.viaCount = details.NumVias;
            ent.totalVia = details.ViaLength;
            ent.totalViaDelay = details.ViaDelay;
            ent.totalRoute = static_cast<double>( details.TrackLength );
            ent.totalRouteDelay = static_cast<double>( details.TrackDelay );
            ent.totalPadToDie = details.PadToDieLength;
            ent.totalPadToDieDelay = details.PadToDieDelay;
            ent.total = ent.totalRoute + ent.totalVia + ent.totalPadToDie;
            ent.totalDelay = ent.totalRouteDelay + static_cast<double>( ent.totalViaDelay )
                             + static_cast<double>( ent.totalPadToDieDelay );
            ent.matchingRule = rule;

            if( FROM_TO_CACHE::FT_PATH* ftPath = ftCache->QueryFromToPath( ent.items ) )
            {
                ent.from = ftPath->fromName;
                ent.to = ftPath->toName;
            }
            else
            {
                ent.from = ent.to = _( "<unconstrained>" );
            }

            m_report.Add( ent );
            matches[rule].push_back( ent );
        }
    }

    if( !aDelayReportMode )
    {
        if( !reportPhase( _( "Checking length constraints..." ) ) )
            return false;

        ii = 0;
        count = matches.size();

        for( std::pair< DRC_RULE* const, std::vector<CONNECTION> > it : matches )
        {
            DRC_RULE *rule = it.first;
            auto& matchedConnections = it.second;

            if( !reportProgress( ii++, count, progressDelta ) )
                return false;

            std::sort( matchedConnections.begin(), matchedConnections.end(),
                       [] ( const CONNECTION&a, const CONNECTION&b ) -> int
                       {
                           return a.netname < b.netname;
                       } );

            if( getLogReporter() )
            {
                REPORT_AUX( wxString::Format( wxT( "Length-constrained traces for rule '%s':" ),
                                              it.first->m_Name ) );

                for( const DRC_LENGTH_REPORT::ENTRY& ent : matchedConnections )
                {
                    REPORT_AUX( wxString::Format( wxT( " - net: %s, from: %s, to: %s, %d matching items, "
                                                       "total: %s (tracks: %s, vias: %s, pad-to-die: %s), "
                                                       "vias: %d" ),
                                                  ent.netname,
                                                  ent.from, ent.to,
                                                  static_cast<int>( ent.items.size() ),
                                                  MessageTextFromValue( ent.total ),
                                                  MessageTextFromValue( ent.totalRoute ),
                                                  MessageTextFromValue( ent.totalVia ),
                                                  MessageTextFromValue( ent.totalPadToDie ),
                                                  ent.viaCount ) );
                }
            }

            // Check both net-level and net-chain-level length constraints
            std::optional<DRC_CONSTRAINT> lengthConstraint = rule->FindConstraint( LENGTH_CONSTRAINT );
            std::optional<DRC_CONSTRAINT> netChainLengthConstraint = rule->FindConstraint( NET_CHAIN_LENGTH_CONSTRAINT );

            // Build per-chain aggregates (kept for the length report).  The
            // shared CHAIN_TOPOLOGY is fetched lazily from the provider's
            // cache so two rules constraining the same chain don't rebuild
            // the graph.
            std::map<wxString, CONNECTION>      chainAgg;
            std::optional<DRC_CONSTRAINT>       stubConstraint =
                    rule->FindConstraint( NET_CHAIN_STUB_LENGTH_CONSTRAINT );

            const bool needsChainAgg =
                    ( netChainLengthConstraint
                      && netChainLengthConstraint->GetSeverity() != RPT_SEVERITY_IGNORE )
                 || ( stubConstraint && stubConstraint->GetSeverity() != RPT_SEVERITY_IGNORE );

            if( needsChainAgg )
            {
                for( const CONNECTION& conn : matchedConnections )
                {
                    if( !conn.netinfo )
                        continue;

                    wxString chainName = conn.netinfo->GetNetChain();

                    if( chainName.IsEmpty() )
                        continue;

                    auto aggIt = chainAgg.find( chainName );

                    if( aggIt == chainAgg.end() )
                    {
                        CONNECTION agg = conn;
                        agg.netname = chainName;
                        chainAgg[chainName] = agg;
                    }
                    else
                    {
                        CONNECTION& agg = aggIt->second;
                        agg.total += conn.total;
                        agg.totalDelay += conn.totalDelay;
                        agg.totalRoute += conn.totalRoute;
                        agg.totalRouteDelay += conn.totalRouteDelay;
                        agg.totalVia += conn.totalVia;
                        agg.totalViaDelay += conn.totalViaDelay;
                        agg.totalPadToDie += conn.totalPadToDie;
                        agg.totalPadToDieDelay += conn.totalPadToDieDelay;
                        agg.viaCount += conn.viaCount;
                        agg.items.insert( conn.items.begin(), conn.items.end() );
                    }
                }
            }

            if( netChainLengthConstraint && netChainLengthConstraint->GetSeverity() != RPT_SEVERITY_IGNORE )
            {
                std::vector<CONNECTION> chainConnections;
                chainConnections.reserve( chainAgg.size() );

                for( auto& [chainName, agg] : chainAgg )
                {
                    CONNECTION constraintInput = agg;

                    // kicad-custom (xSignals): a chain the board built is judged on its one
                    // total (ComputeNetChainTotals), whichever of its nets the rule matched.
                    if( const NET_CHAIN* chain = m_board->GetNetChains().Find( chainName ) )
                    {
                        NET_CHAIN_TOTALS totals = ComputeNetChainTotals( *m_board, *chain );

                        constraintInput.total = static_cast<double>( totals.length );
                        constraintInput.totalDelay = static_cast<double>( totals.delay );
                        constraintInput.totalRoute = static_cast<double>( totals.length );
                        constraintInput.totalRouteDelay = static_cast<double>( totals.delay );
                        constraintInput.totalVia = 0;
                        constraintInput.totalViaDelay = 0;
                        constraintInput.totalPadToDie = 0;
                        constraintInput.totalPadToDieDelay = 0;
                        chainConnections.push_back( std::move( constraintInput ) );
                        continue;
                    }

                    std::shared_ptr<CHAIN_TOPOLOGY> topo = chainTopologyFor( chainName );

                    if( topo && topo->IsValid() )
                    {
                        // Trunk semantics: constrain the matched-length signal
                        // path between terminal pads, not the sum of all member
                        // segments.  Bridging is folded into the topology graph.
                        constraintInput.total = topo->TrunkLength();
                        constraintInput.totalDelay = topo->TrunkDelay();
                        constraintInput.totalRoute = topo->TrunkLength();
                        constraintInput.totalRouteDelay = topo->TrunkDelay();
                    }
                    else
                    {
                        // Aggregate fallback (legacy) — preserves behavior for
                        // chains without terminal pads or with looped routing.
                        // Add bridging length/delay through series passives so
                        // the time-domain rule sees a compensated chain.
                        auto [bridging, bridgingDelay] = BoardChainBridging( m_board, chainName );

                        constraintInput.total += bridging;
                        constraintInput.totalRoute += bridging;
                        constraintInput.totalDelay += bridgingDelay;
                        constraintInput.totalRouteDelay += bridgingDelay;
                    }

                    chainConnections.push_back( std::move( constraintInput ) );
                }

                checkLengths( *netChainLengthConstraint, chainConnections, true );
            }

            if( lengthConstraint && lengthConstraint->GetSeverity() != RPT_SEVERITY_IGNORE )
            {
                checkLengths( *lengthConstraint, matchedConnections );
            }

            std::optional<DRC_CONSTRAINT> skewConstraint = rule->FindConstraint( SKEW_CONSTRAINT );

            if( skewConstraint && skewConstraint->GetSeverity() != RPT_SEVERITY_IGNORE )
                checkSkews( *skewConstraint, matchedConnections );

            std::optional<DRC_CONSTRAINT> chainSkewConstraint = rule->FindConstraint( NET_CHAIN_SKEW_CONSTRAINT );

            if( chainSkewConstraint && chainSkewConstraint->GetSeverity() != RPT_SEVERITY_IGNORE )
                checkChainSkews( *chainSkewConstraint, matchedConnections );

            std::optional<DRC_CONSTRAINT> viaCountConstraint = rule->FindConstraint( VIA_COUNT_CONSTRAINT );

            if( viaCountConstraint && viaCountConstraint->GetSeverity() != RPT_SEVERITY_IGNORE )
                checkViaCounts( *viaCountConstraint, matchedConnections );

            if( stubConstraint && stubConstraint->GetSeverity() != RPT_SEVERITY_IGNORE )
                checkStubLengths( *stubConstraint, rule, matchedConnections );
        }
    }

    return !m_drcEngine->IsCancelled();
}


std::shared_ptr<CHAIN_TOPOLOGY>
DRC_TEST_PROVIDER_MATCHED_LENGTH::chainTopologyFor( const wxString& aChain )
{
    auto it = m_chainTopoCache.find( aChain );

    if( it != m_chainTopoCache.end() )
        return it->second;

    std::set<BOARD_CONNECTED_ITEM*> items;

    for( PCB_TRACK* t : m_board->Tracks() )
    {
        if( t->GetNet() && t->GetNet()->GetNetChain() == aChain )
            items.insert( t );
    }

    for( FOOTPRINT* fp : m_board->Footprints() )
    {
        for( PAD* p : fp->Pads() )
        {
            if( p->GetNet() && p->GetNet()->GetNetChain() == aChain )
                items.insert( p );
        }
    }

    auto topo = std::make_shared<CHAIN_TOPOLOGY>( m_board, aChain, items );
    m_chainTopoCache.emplace( aChain, topo );
    return topo;
}


void DRC_TEST_PROVIDER_MATCHED_LENGTH::checkStubLengths(
        const DRC_CONSTRAINT& aConstraint, DRC_RULE* aRule,
        const std::vector<CONNECTION>& aMatchedConnections )
{
    const bool isTimeDomain =
            aConstraint.GetOption( DRC_CONSTRAINT::OPTIONS::TIME_DOMAIN );
    const EDA_DATA_TYPE dataType =
            isTimeDomain ? EDA_DATA_TYPE::TIME : EDA_DATA_TYPE::DISTANCE;
    const MINOPTMAX<int>& range = aConstraint.GetValue();

    if( !range.HasMax() && !range.HasMin() )
        return;

    auto outOfRange = [&]( double aMeasured )
    {
        return ( range.HasMax() && aMeasured > range.Max() )
            || ( range.HasMin() && aMeasured < range.Min() );
    };

    // Collect the distinct chains touched by the rule's matched items, then
    // dispatch each chain through the topology if it's valid, falling back
    // to the legacy proxy otherwise.
    std::set<wxString> chainNames;

    for( const CONNECTION& conn : aMatchedConnections )
    {
        if( conn.netinfo && !conn.netinfo->GetNetChain().IsEmpty() )
            chainNames.insert( conn.netinfo->GetNetChain() );
    }

    std::set<wxString> handledByTopology;

    for( const wxString& chainName : chainNames )
    {
        std::shared_ptr<CHAIN_TOPOLOGY> topoPtr = chainTopologyFor( chainName );

        // kicad-custom (xSignals): a chain the board built has no stubs without a trunk (no
        // ends, a loop or a gap); upstream's per-net proxy below would call whole nets stubs.
        if( m_board->GetNetChains().Find( chainName ) )
            handledByTopology.insert( chainName );

        if( !topoPtr || !topoPtr->IsValid() )
            continue;

        handledByTopology.insert( chainName );

        for( const CHAIN_TOPOLOGY::STUB& stub : topoPtr->Stubs() )
        {
            const double measured = isTimeDomain ? stub.delay : stub.length;

            if( !outOfRange( measured ) )
                continue;

            std::shared_ptr<DRC_ITEM> item =
                    DRC_ITEM::Create( DRCE_NET_CHAIN_STUB_TOO_LONG );
            item->SetErrorMessage( wxString::Format(
                    _( "Stub length (%s) out of range for net chain '%s'." ),
                    MessageTextFromValue( measured, true, dataType ),
                    chainName ) );
            item->SetViolatingRule( aRule );

            for( BOARD_CONNECTED_ITEM* it : stub.items )
                item->AddItem( it );

            reportViolation( item, stub.branchPoint, stub.branchLayer );
        }
    }

    // Legacy proxy fallback for chains where the topology builder reported an
    // invalid status (no terminal pads, disconnected, or cycle).  This
    // preserves behavior on rule sets that pre-date the terminal-pad model.
    for( const CONNECTION& conn : aMatchedConnections )
    {
        NETINFO_ITEM* netInfo = m_board->GetNetInfo().GetNetItem( conn.netcode );

        if( !netInfo || netInfo->GetNetChain().IsEmpty() )
            continue;

        if( handledByTopology.count( netInfo->GetNetChain() ) )
            continue;

        const bool onTrunk =
                ( netInfo->GetTerminalPad( 0 )
                  && netInfo->GetTerminalPad( 0 )->GetNetCode() == conn.netcode )
             || ( netInfo->GetTerminalPad( 1 )
                  && netInfo->GetTerminalPad( 1 )->GetNetCode() == conn.netcode );

        if( onTrunk )
            continue;

        const double measured = isTimeDomain ? conn.totalDelay
                                             : static_cast<double>( conn.total );

        if( !outOfRange( measured ) )
            continue;

        std::shared_ptr<DRC_ITEM> item =
                DRC_ITEM::Create( DRCE_NET_CHAIN_STUB_TOO_LONG );
        item->SetErrorMessage( wxString::Format(
                _( "Stub length (%s) out of range for net chain '%s' on net '%s'." ),
                MessageTextFromValue( measured, true, dataType ),
                netInfo->GetNetChain(),
                netInfo->GetNetname() ) );
        item->SetViolatingRule( aRule );

        for( BOARD_CONNECTED_ITEM* connItem : conn.items )
            item->AddItem( connItem );

        VECTOR2I     pos;
        PCB_LAYER_ID layer = UNDEFINED_LAYER;

        if( !conn.items.empty() )
        {
            pos = ( *conn.items.begin() )->GetPosition();
            layer = ( *conn.items.begin() )->GetLayer();
        }

        reportViolation( item, pos, layer );
    }
}


namespace detail
{
    static DRC_REGISTER_TEST_PROVIDER<DRC_TEST_PROVIDER_MATCHED_LENGTH> dummy;
}
