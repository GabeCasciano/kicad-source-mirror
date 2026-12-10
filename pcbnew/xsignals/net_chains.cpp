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

#include <xsignals/net_chains.h>

#include <cmath>
#include <unordered_map>

#include <board.h>
#include <footprint.h>
#include <netinfo.h>
#include <pad.h>
#include <project.h>
#include <project/project_file.h>


int64_t NET_CHAIN_BRIDGE::Length() const
{
    if( !padA || !padB )
        return 0;

    VECTOR2D delta = VECTOR2D( padA->GetCenter() ) - VECTOR2D( padB->GetCenter() );
    return static_cast<int64_t>( std::llround( delta.EuclideanNorm() ) );
}


bool NET_CHAIN::HasMember( int aNetCode ) const
{
    for( const NETINFO_ITEM* net : members )
    {
        if( net && net->GetNetCode() == aNetCode )
            return true;
    }

    return false;
}


const NET_CHAIN* NET_CHAINS::Find( const wxString& aName ) const
{
    auto it = m_byName.find( aName );
    return it == m_byName.end() ? nullptr : &m_chains[it->second];
}


const NET_CHAIN* NET_CHAINS::ForNet( int aNetCode ) const
{
    auto it = m_byNet.find( aNetCode );
    return it == m_byNet.end() ? nullptr : &m_chains[it->second];
}


const NET_CHAIN* NET_CHAINS::Coupled( const NET_CHAIN& aChain ) const
{
    if( aChain.coupledChain.IsEmpty() )
        return nullptr;

    return Find( aChain.coupledChain );
}


void NET_CHAINS::Reindex()
{
    m_byNet.clear();
    m_byName.clear();

    for( size_t ii = 0; ii < m_chains.size(); ++ii )
    {
        m_byName[m_chains[ii].name] = ii;

        for( const NETINFO_ITEM* net : m_chains[ii].members )
            m_byNet[net->GetNetCode()] = ii;
    }
}


void NET_CHAINS::ApplyTo( BOARD& aBoard ) const
{
    for( NETINFO_ITEM* net : aBoard.GetNetInfo() )
    {
        net->SetNetChain( wxEmptyString );
        net->ClearTerminalPad( 0 );
        net->ClearTerminalPad( 1 );
    }

    std::unordered_map<KIID, PAD*> pads;

    auto padFor = [&]( const KIID& aUuid ) -> PAD*
    {
        if( aUuid == niluuid )
            return nullptr;

        if( pads.empty() )
        {
            for( FOOTPRINT* fp : aBoard.Footprints() )
            {
                for( PAD* pad : fp->Pads() )
                    pads[pad->m_Uuid] = pad;
            }
        }

        auto it = pads.find( aUuid );
        return it == pads.end() ? nullptr : it->second;
    };

    for( const NET_CHAIN& chain : m_chains )
    {
        PAD* padA = padFor( chain.terminalA );
        PAD* padB = padFor( chain.terminalB );

        for( NETINFO_ITEM* net : chain.members )
        {
            net->SetNetChain( chain.name );

            if( padA && padB )
            {
                net->SetTerminal( 0, padA );
                net->SetTerminal( 1, padB );
            }
        }
    }
}


bool XSignalsOn( const BOARD& aBoard )
{
    PROJECT* project = aBoard.GetProject();

    return project && project->GetProjectFile().m_XSignals.m_Mode != XSIGNALS_MODE::OFF;
}
