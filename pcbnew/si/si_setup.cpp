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

#include <wx/intl.h>

#include <board.h>
#include <footprint.h>
#include <json_common.h>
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


namespace
{

const int SI_SETTINGS_VERSION = 1;

std::string utf8( const wxString& aText )
{
    return std::string( aText.ToUTF8() );
}


wxString text( const nlohmann::json& aObj, const char* aKey, const wxString& aDefault = wxEmptyString )
{
    auto it = aObj.find( aKey );
    return it != aObj.end() && it->is_string() ? wxString::FromUTF8( it->get<std::string>() ) : aDefault;
}


double number( const nlohmann::json& aObj, const char* aKey, double aDefault )
{
    auto it = aObj.find( aKey );
    return it != aObj.end() && it->is_number() ? it->get<double>() : aDefault;
}


bool flag( const nlohmann::json& aObj, const char* aKey, bool aDefault )
{
    auto it = aObj.find( aKey );
    return it != aObj.end() && it->is_boolean() ? it->get<bool>() : aDefault;
}


std::optional<double> optNumber( const nlohmann::json& aObj, const char* aKey )
{
    auto it = aObj.find( aKey );
    return it != aObj.end() && it->is_number() ? std::optional<double>( it->get<double>() ) : std::nullopt;
}


nlohmann::json optJson( const std::optional<double>& aValue )
{
    return aValue ? nlohmann::json( *aValue ) : nlohmann::json();
}


const char* roleName( SI_ROLE aRole )
{
    switch( aRole )
    {
    case SI_ROLE::DRIVER:   return "driver";
    case SI_ROLE::RECEIVER: return "receiver";
    default:                return "off";
    }
}

} // namespace


nlohmann::json SiSetupsToJson( const std::vector<SI_SETUP>& aSetups )
{
    nlohmann::json setups = nlohmann::json::array();

    for( const SI_SETUP& s : aSetups )
    {
        nlohmann::json series = nlohmann::json::object();

        for( const auto& [ref, value] : s.seriesValues )
            series[utf8( ref )] = value;

        nlohmann::json endpoints = nlohmann::json::array();

        for( const SI_ENDPOINT& ep : s.endpoints )
        {
            endpoints.push_back( { { "pad", utf8( ep.pad ) },
                                   { "role", roleName( ep.role ) },
                                   { "model", ep.kind == SI_MODEL_KIND::IBIS ? "ibis" : "simple" },
                                   { "rs", ep.rs },
                                   { "c_in", ep.cIn },
                                   { "r_term", optJson( ep.rTerm ) },
                                   { "v_term", ep.vTerm },
                                   { "r_diff", optJson( ep.rDiff ) },
                                   { "ibis",
                                     { { "file", utf8( ep.ibis.file ) },
                                       { "component", utf8( ep.ibis.component ) },
                                       { "model", utf8( ep.ibis.model ) },
                                       { "corner", utf8( ep.ibis.corner ) } } } } );
        }

        setups.push_back( { { "net", utf8( s.net ) },
                            { "diff_pair", s.diffPair },
                            { "rising", s.rising },
                            { "v_high", s.vHigh },
                            { "tr", s.tr },
                            { "copper_loss", s.copperLoss },
                            { "series", series },
                            { "endpoints", endpoints } } );
    }

    return { { "version", SI_SETTINGS_VERSION }, { "setups", setups } };
}


std::vector<SI_SETUP> SiSetupsFromJson( const nlohmann::json& aJson, wxString* aWarning )
{
    std::vector<SI_SETUP> out;

    if( !aJson.is_object() )
        return out;

    if( number( aJson, "version", SI_SETTINGS_VERSION ) > SI_SETTINGS_VERSION )
    {
        if( aWarning )
            *aWarning = _( "The reflection analysis setups were saved by a newer version; they are ignored and "
                           "kept as they are." );

        return out;
    }

    auto setups = aJson.find( "setups" );

    if( setups == aJson.end() || !setups->is_array() )
        return out;

    for( const nlohmann::json& js : *setups )
    {
        if( !js.is_object() || text( js, "net" ).IsEmpty() )
            continue;

        SI_SETUP s;
        s.net = text( js, "net" );
        s.diffPair = flag( js, "diff_pair", s.diffPair );
        s.rising = flag( js, "rising", s.rising );
        s.vHigh = number( js, "v_high", s.vHigh );
        s.tr = number( js, "tr", s.tr );
        s.copperLoss = flag( js, "copper_loss", s.copperLoss );

        if( auto series = js.find( "series" ); series != js.end() && series->is_object() )
        {
            for( const auto& [ref, value] : series->items() )
            {
                if( value.is_number() )
                    s.seriesValues[wxString::FromUTF8( ref )] = value.get<double>();
            }
        }

        if( auto endpoints = js.find( "endpoints" ); endpoints != js.end() && endpoints->is_array() )
        {
            for( const nlohmann::json& e : *endpoints )
            {
                if( !e.is_object() || text( e, "pad" ).IsEmpty() )
                    continue;

                SI_ENDPOINT ep;
                ep.pad = text( e, "pad" );

                wxString role = text( e, "role", wxS( "receiver" ) );
                ep.role = role == wxS( "driver" ) ? SI_ROLE::DRIVER
                                                  : role == wxS( "off" ) ? SI_ROLE::OFF : SI_ROLE::RECEIVER;
                ep.kind = text( e, "model" ) == wxS( "ibis" ) ? SI_MODEL_KIND::IBIS : SI_MODEL_KIND::SIMPLE;
                ep.rs = number( e, "rs", ep.rs );
                ep.cIn = number( e, "c_in", ep.cIn );
                ep.rTerm = optNumber( e, "r_term" );
                ep.vTerm = number( e, "v_term", ep.vTerm );
                ep.rDiff = optNumber( e, "r_diff" );

                if( auto ibis = e.find( "ibis" ); ibis != e.end() && ibis->is_object() )
                {
                    ep.ibis.file = text( *ibis, "file" );
                    ep.ibis.component = text( *ibis, "component" );
                    ep.ibis.model = text( *ibis, "model" );
                    ep.ibis.corner = text( *ibis, "corner", ep.ibis.corner );
                }

                s.endpoints.push_back( ep );
            }
        }

        out.push_back( s );
    }

    return out;
}
