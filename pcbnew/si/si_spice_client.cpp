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

#include <si/si_spice_client.h>

#include <json_common.h>
#include <kiface_base.h>
#include <kiface_ids.h>
#include <kiway.h>
#include <si/si_netlist_writer.h>


std::string SiEncodeRunRequest( const SI_CIRCUIT& aCircuit, double aTimeoutS )
{
    nlohmann::json request = { { "netlist", SiWriteNetlist( aCircuit ) },
                               { "vectors", SiProbeVectors( aCircuit ) },
                               { "timeout_s", aTimeoutS },
                               { "tstop_s", aCircuit.tStop } };
    return request.dump();
}


SI_RUN_RESULT SiDecodeRunResponse( const std::string& aJson )
{
    SI_RUN_RESULT result;

    try
    {
        nlohmann::json response = nlohmann::json::parse( aJson );

        result.ok = response.value( "ok", false );
        result.error = wxString::FromUTF8( response.value( "error", std::string() ) );
        result.message = wxString::FromUTF8( response.value( "message", std::string() ) );
        result.log = wxString::FromUTF8( response.value( "log", std::string() ) );

        if( response.contains( "time" ) )
            result.time = response["time"].get<std::vector<double>>();

        if( response.contains( "vectors" ) )
        {
            for( const auto& [name, data] : response["vectors"].items() )
                result.vectors[name] = data.get<std::vector<double>>();
        }
    }
    catch( const std::exception& e )
    {
        result = SI_RUN_RESULT();
        result.error = wxS( "no_results" );
        result.message = wxString::Format( wxS( "Unreadable simulator response: %s" ), e.what() );
    }

    if( !result.ok && result.error.IsEmpty() )
        result.error = wxS( "no_results" );

    return result;
}


SI_RUN_RESULT SiRunSpice( KIWAY& aKiway, const SI_CIRCUIT& aCircuit, PROGRESS_REPORTER* aProgress,
                          double aTimeoutS )
{
    SI_SPICE_RUN_FN run = nullptr;

    try
    {
        if( KIFACE* eeschema = aKiway.KiFACE( KIWAY::FACE_SCH ) )
            run = reinterpret_cast<SI_SPICE_RUN_FN>( eeschema->IfaceOrAddress( KIFACE_SI_SPICE_RUN ) );
    }
    catch( ... )
    {
        run = nullptr;
    }

    if( !run )
    {
        SI_RUN_RESULT result;
        result.error = wxS( "no_simulator" );
        result.message = wxS( "The schematic editor's simulator could not be loaded." );
        return result;
    }

    std::string response;
    run( SiEncodeRunRequest( aCircuit, aTimeoutS ), response, aProgress );
    return SiDecodeRunResponse( response );
}
