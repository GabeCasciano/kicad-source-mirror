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

#include <si/si_session.h>

#include <algorithm>
#include <functional>
#include <set>

#include <wx/intl.h>

#include <board.h>
#include <drc/drc_engine.h>
#include <footprint.h>
#include <json_common.h>
#include <netinfo.h>
#include <pad.h>
#include <project.h>
#include <project/project_file.h>

#include <si/si_chain.h>
#include <si/si_spice_client.h>


namespace
{

/// The project's saved section; null when there is none or it doesn't parse
nlohmann::json savedSection( PROJECT& aProject )
{
    const std::string& text = aProject.GetProjectFile().m_SiSetups;

    if( text.empty() )
        return nlohmann::json();

    nlohmann::json js = nlohmann::json::parse( text, nullptr, false );
    return js.is_discarded() ? nlohmann::json() : js;
}

} // namespace


SI_SESSION::SI_SESSION( BOARD& aBoard, PROJECT& aProject ) :
        m_board( aBoard ),
        m_project( aProject )
{
}


bool SI_SESSION::SetNet( const wxString& aNet, bool aDiffPair, wxString* aError )
{
    return load( aNet, aDiffPair, nullptr, aError );
}


bool SI_SESSION::Refresh( wxString* aError )
{
    SI_SETUP current = m_setup;

    if( load( current.net, current.diffPair, &current, aError ) )
        return true;

    m_chain = SI_CHAIN();
    m_topology = SI_TOPOLOGY();
    m_builtPads.clear();
    return false;
}


bool SI_SESSION::load( const wxString& aNet, bool aDiffPair, const SI_SETUP* aCurrent, wxString* aError )
{
    auto fail = [&]( const wxString& aMessage )
    {
        if( aError )
            *aError = aMessage;

        return false;
    };

    const NETINFO_ITEM* net = m_board.FindNet( aNet );

    if( !net || net->GetNetCode() <= 0 )
        return fail( wxString::Format( _( "There is no net %s." ), aNet ) );

    wxString pName = aNet;
    int      pCode = net->GetNetCode();
    int      nCode = -1;

    if( aDiffPair )
    {
        wxString complement, base;
        int      polarity = DRC_ENGINE::MatchDpSuffix( aNet, complement, base );
        const NETINFO_ITEM* other = polarity ? m_board.FindNet( complement ) : nullptr;

        if( !other || other->GetNetCode() <= 0 )
        {
            return fail( wxString::Format( _( "%s isn't half of a differential pair: no complementary net "
                                              "(P/N, +/-) on the board." ),
                                           aNet ) );
        }

        if( polarity > 0 )
        {
            nCode = other->GetNetCode();
        }
        else
        {
            pName = other->GetNetname();
            nCode = pCode;
            pCode = other->GetNetCode();
        }
    }

    m_warnings.clear();
    m_chain = aDiffPair ? SiChainForPair( m_board, pCode, nCode ) : SiChainForNet( m_board, pCode );
    m_topology = SiBuildTopology( m_board, m_chain.netCodes, aDiffPair );
    m_warnings = m_topology.warnings;

    SI_SETUP setup = SiDefaultSetup( m_board, m_topology, m_chain, pName, aDiffPair );

    // The current setup, or a saved one for this net; reconciled with the board
    std::vector<SI_SETUP> saved;

    if( aCurrent )
    {
        saved.push_back( *aCurrent );
    }
    else
    {
        wxString warning;
        saved = SiSetupsFromJson( savedSection( m_project ), &warning );

        if( !warning.IsEmpty() )
            m_warnings.push_back( warning );
    }

    auto it = std::find_if( saved.begin(), saved.end(),
                            [&]( const SI_SETUP& s )
                            {
                                return s.net == pName && s.diffPair == aDiffPair;
                            } );

    if( it != saved.end() )
    {
        std::vector<SI_ENDPOINT> endpoints;

        for( const SI_ENDPOINT& def : setup.endpoints )
        {
            auto old = std::find_if( it->endpoints.begin(), it->endpoints.end(),
                                     [&]( const SI_ENDPOINT& e )
                                     {
                                         return e.pad == def.pad;
                                     } );

            if( old != it->endpoints.end() )
            {
                endpoints.push_back( *old );
            }
            else
            {
                SI_ENDPOINT added = def;
                added.role = SI_ROLE::RECEIVER;
                endpoints.push_back( added );
            }
        }

        for( const SI_ENDPOINT& old : it->endpoints )
        {
            bool kept = std::any_of( endpoints.begin(), endpoints.end(),
                                     [&]( const SI_ENDPOINT& e )
                                     {
                                         return e.pad == old.pad;
                                     } );

            if( !kept )
            {
                m_warnings.push_back( wxString::Format( _( "Pad %s isn't on the net any more; dropped." ),
                                                        old.pad ) );
            }
        }

        setup = *it;
        setup.net = pName;
        setup.endpoints = std::move( endpoints );
    }

    m_setup = std::move( setup );
    return true;
}


std::vector<wxString> SI_SESSION::SeriesParts() const
{
    std::vector<wxString> refs;

    for( const SI_SERIES_PART& part : m_chain.parts )
    {
        if( part.part )
            refs.push_back( part.part->GetReference() );
    }

    return refs;
}


SI_BUILD_RESULT SI_SESSION::Build( const SI_LINE_PARAMS_SOURCE& aParams, const SI_IBIS_PROVIDER* aIbis )
{
    SI_BUILD_RESULT result;

    m_builtPads.clear();

    if( !Refresh( &result.error ) )
        return result;

    result = SiBuildCircuit( m_board, m_topology, m_chain, m_setup, aParams, aIbis );

    std::set<int> side = SiSideNets( m_board, m_chain, m_setup.net );

    for( const SI_TOPO_NODE& node : m_topology.nodes )
    {
        if( node.kind != SI_NODE_KIND::PAD )
            continue;

        const PAD*       pad = static_cast<const PAD*>( node.item );
        const FOOTPRINT* fp = pad->GetParentFootprint();

        m_builtPads.push_back( { SiPadName( *pad ), fp ? fp->GetReference() : wxString(),
                                 side.count( pad->GetNetCode() ) > 0 } );
    }

    return result;
}


std::vector<SI_PROBE_RESULT> SI_SESSION::Analyse( const SI_BUILD_RESULT& aBuild, const SI_RUN_RESULT& aRun ) const
{
    std::vector<SI_PROBE_RESULT> out;

    // The source's own 50 % point: its ramp starts at t_r and lasts t_r / 0.8
    const double sourceT50 = m_setup.tr + m_setup.tr / 0.8 / 2;

    auto wave = [&]( int aNode ) -> const std::vector<double>*
    {
        auto it = aRun.vectors.find( "v(" + aBuild.circuit.NodeName( aNode ) + ")" );
        return it != aRun.vectors.end() && it->second.size() == aRun.time.size() ? &it->second : nullptr;
    };

    auto padNode = [&]( const wxString& aPad )
    {
        auto it = aBuild.padNodes.find( aPad );
        return it != aBuild.padNodes.end() ? it->second : -1;
    };

    auto builtPad = [&]( const std::function<bool( const BUILT_PAD& )>& aMatch ) -> const BUILT_PAD*
    {
        auto it = std::find_if( m_builtPads.begin(), m_builtPads.end(), aMatch );
        return it != m_builtPads.end() ? &*it : nullptr;
    };

    for( const SI_ENDPOINT& ep : m_setup.endpoints )
    {
        if( ep.role == SI_ROLE::OFF )
            continue;

        int pNode = padNode( ep.pad );

        if( pNode < 0 || !wave( pNode ) )
            continue;

        SI_PROBE_RESULT probe;
        probe.label = ep.pad;
        probe.isDriver = ep.role == SI_ROLE::DRIVER;
        probe.t = aRun.time;
        probe.v = *wave( pNode );

        if( m_setup.diffPair )
        {
            // P − N, the N pad being the same part's pad on the other side of the pair
            const BUILT_PAD* self = builtPad( [&]( const BUILT_PAD& p )
                                              {
                                                  return p.name == ep.pad;
                                              } );
            wxString         ref = self ? self->ref : ep.pad.BeforeLast( '-' );
            const BUILT_PAD* nPad = builtPad( [&]( const BUILT_PAD& p )
                                              {
                                                  return !ref.IsEmpty() && p.ref == ref && !p.pSide;
                                              } );

            int nNode = nPad ? padNode( nPad->name ) : -1;

            if( nNode >= 0 && wave( nNode ) )
            {
                const std::vector<double>& vn = *wave( nNode );

                for( size_t i = 0; i < probe.v.size(); ++i )
                    probe.v[i] -= vn[i];

                probe.label = wxString::Format( _( "%s (diff)" ), ref );
            }
        }

        probe.metrics = SiMeasureEdge( probe.t, probe.v, sourceT50 );
        out.push_back( std::move( probe ) );
    }

    std::stable_partition( out.begin(), out.end(),
                           []( const SI_PROBE_RESULT& p )
                           {
                               return p.isDriver;
                           } );

    return out;
}


bool SI_SESSION::SaveSetup()
{
    nlohmann::json section = savedSection( m_project );
    wxString       warning;

    std::vector<SI_SETUP> saved = SiSetupsFromJson( section, &warning );

    if( !warning.IsEmpty() )
        return false;   // a newer version's section: leave it as it is

    auto it = std::find_if( saved.begin(), saved.end(),
                            [&]( const SI_SETUP& s )
                            {
                                return s.net == m_setup.net && s.diffPair == m_setup.diffPair;
                            } );

    if( it != saved.end() )
        *it = m_setup;
    else
        saved.push_back( m_setup );

    m_project.GetProjectFile().m_SiSetups = SiSetupsToJson( saved ).dump();
    return true;
}
