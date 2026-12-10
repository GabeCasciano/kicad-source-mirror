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

#include <si/si_setup.h>

#include <algorithm>

#include <board.h>
#include <footprint.h>
#include <netinfo.h>
#include <pad.h>
#include <string_utils.h>

#include <si/si_topology.h>


std::set<int> SiSideNets( const BOARD& aBoard, const SI_CHAIN& aChain, const wxString& aNet )
{
    std::set<int> side;

    if( const NETINFO_ITEM* net = aBoard.FindNet( aNet ) )
        side.insert( net->GetNetCode() );

    for( bool grew = true; grew; )
    {
        grew = false;

        for( const SI_SERIES_PART& part : aChain.parts )
        {
            if( !part.a || !part.b )
                continue;

            int a = part.a->GetNetCode();
            int b = part.b->GetNetCode();

            if( side.count( a ) != side.count( b ) )
            {
                side.insert( a );
                side.insert( b );
                grew = true;
            }
        }
    }

    return side;
}


SI_SETUP SiDefaultSetup( const BOARD& aBoard, const SI_TOPOLOGY& aTopology, const SI_CHAIN& aChain,
                         const wxString& aNet, bool aDiffPair )
{
    SI_SETUP setup;
    setup.net = aNet;
    setup.diffPair = aDiffPair;

    std::set<const PAD*> series;

    for( const SI_SERIES_PART& part : aChain.parts )
    {
        series.insert( part.a );
        series.insert( part.b );
    }

    std::set<int>           side = SiSideNets( aBoard, aChain, aNet );
    std::vector<const PAD*> pads;

    for( const SI_TOPO_NODE& node : aTopology.nodes )
    {
        if( node.kind != SI_NODE_KIND::PAD )
            continue;

        const PAD* pad = static_cast<const PAD*>( node.item );

        if( series.count( pad ) || ( aDiffPair && !side.count( pad->GetNetCode() ) ) )
            continue;

        pads.push_back( pad );
    }

    std::sort( pads.begin(), pads.end(),
               []( const PAD* a, const PAD* b )
               {
                   return StrNumCmp( SiPadName( *a ), SiPadName( *b ), true ) < 0;
               } );

    // The driver: the part with the most pads, then the lowest reference
    const PAD* driver = nullptr;

    for( const PAD* pad : pads )
    {
        const FOOTPRINT* fp = pad->GetParentFootprint();

        if( !fp )
            continue;

        if( !driver )
        {
            driver = pad;
            continue;
        }

        const FOOTPRINT* best = driver->GetParentFootprint();

        if( fp->Pads().size() > best->Pads().size()
            || ( fp->Pads().size() == best->Pads().size()
                 && StrNumCmp( fp->GetReference(), best->GetReference(), true ) < 0 ) )
        {
            driver = pad;
        }
    }

    for( const PAD* pad : pads )
    {
        SI_ENDPOINT ep;
        ep.pad = SiPadName( *pad );
        ep.role = pad == driver ? SI_ROLE::DRIVER : SI_ROLE::RECEIVER;
        setup.endpoints.push_back( ep );
    }

    return setup;
}
