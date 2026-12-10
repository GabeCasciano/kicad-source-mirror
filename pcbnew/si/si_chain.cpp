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

#include <si/si_chain.h>

#include <algorithm>

#include <board.h>
#include <netinfo.h>
#include <xsignals/net_chains.h>


SI_CHAIN SiChainForNet( const BOARD& aBoard, int aNetCode )
{
    SI_CHAIN chain;

    const NET_CHAIN* netChain = aBoard.GetNetChains().ForNet( aNetCode );

    if( !netChain )
    {
        chain.netCodes.push_back( aNetCode );
        return chain;
    }

    for( const NETINFO_ITEM* net : netChain->members )
    {
        if( net )
            chain.netCodes.push_back( net->GetNetCode() );
    }

    for( const NET_CHAIN_BRIDGE& bridge : netChain->bridges )
        chain.parts.push_back( { bridge.footprint, bridge.padA, bridge.padB } );

    if( std::find( chain.netCodes.begin(), chain.netCodes.end(), aNetCode ) == chain.netCodes.end() )
        chain.netCodes.insert( chain.netCodes.begin(), aNetCode );

    return chain;
}


SI_CHAIN SiChainForPair( const BOARD& aBoard, int aPNetCode, int aNNetCode )
{
    SI_CHAIN chain = SiChainForNet( aBoard, aPNetCode );
    SI_CHAIN n = SiChainForNet( aBoard, aNNetCode );

    for( int code : n.netCodes )
    {
        if( std::find( chain.netCodes.begin(), chain.netCodes.end(), code ) == chain.netCodes.end() )
            chain.netCodes.push_back( code );
    }

    chain.parts.insert( chain.parts.end(), n.parts.begin(), n.parts.end() );
    return chain;
}
