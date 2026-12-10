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

#include <project/pdn_settings.h>


namespace
{

std::string toUtf8( const wxString& aStr )
{
    return aStr.ToStdString( wxConvUTF8 );
}


wxString fromJsonString( const nlohmann::json& aJson, const char* aKey )
{
    if( aJson.contains( aKey ) && aJson[aKey].is_string() )
        return wxString::FromUTF8( aJson[aKey].get<std::string>() );

    return wxEmptyString;
}


/// A number field: absent → default; present but not a number → nullopt (the entry is malformed).
std::optional<double> numberField( const nlohmann::json& aJson, const char* aKey, double aDefault )
{
    if( !aJson.contains( aKey ) )
        return aDefault;

    if( !aJson[aKey].is_number() )
        return std::nullopt;

    return aJson[aKey].get<double>();
}


nlohmann::json partToJson( const PDN_PART_SETTINGS& aPart, const char* aValueKey )
{
    nlohmann::json js = nlohmann::json::object();
    js["ref"] = toUtf8( aPart.m_Ref );
    js["uuid"] = toUtf8( aPart.m_Uuid );

    nlohmann::json pads = nlohmann::json::array();

    for( const wxString& pad : aPart.m_Pads )
        pads.push_back( toUtf8( pad ) );

    js["pads"] = pads;
    js[aValueKey] = aPart.m_Value;

    if( aPart.m_MinVolts )
        js["min_volts"] = *aPart.m_MinVolts;

    return js;
}


std::optional<PDN_PART_SETTINGS> partFromJson( const nlohmann::json& aJson, const char* aValueKey )
{
    if( !aJson.is_object() )
        return std::nullopt;

    PDN_PART_SETTINGS part;
    part.m_Ref = fromJsonString( aJson, "ref" );
    part.m_Uuid = fromJsonString( aJson, "uuid" );

    if( part.m_Ref.IsEmpty() && part.m_Uuid.IsEmpty() )
        return std::nullopt;

    if( aJson.contains( "pads" ) )
    {
        if( !aJson["pads"].is_array() )
            return std::nullopt;

        for( const nlohmann::json& pad : aJson["pads"] )
        {
            if( !pad.is_string() )
                return std::nullopt;

            part.m_Pads.push_back( wxString::FromUTF8( pad.get<std::string>() ) );
        }
    }

    std::optional<double> value = numberField( aJson, aValueKey, 0.0 );

    if( !value )
        return std::nullopt;

    part.m_Value = *value;

    if( aJson.contains( "min_volts" ) )
    {
        if( !aJson["min_volts"].is_number() )
            return std::nullopt;

        part.m_MinVolts = aJson["min_volts"].get<double>();
    }

    return part;
}


std::optional<PDN_ANALYSIS_SETTINGS> analysisFromJson( const nlohmann::json& aJson )
{
    if( !aJson.is_object() )
        return std::nullopt;

    PDN_ANALYSIS_SETTINGS     analysis;
    const PDN_ANALYSIS_SETTINGS defaults;

    analysis.m_Name = fromJsonString( aJson, "name" );
    analysis.m_Net = fromJsonString( aJson, "net" );
    analysis.m_ReturnNet = fromJsonString( aJson, "return_net" );

    std::optional<double> temperature = numberField( aJson, "temperature_c", defaults.m_TemperatureC );
    std::optional<double> rho = numberField( aJson, "resistivity_ohm_m", defaults.m_ResistivityOhmM );
    std::optional<double> plating = numberField( aJson, "plating_mm", defaults.m_PlatingMm );
    std::optional<double> mesh = numberField( aJson, "mesh_max_edge_mm", defaults.m_MeshMaxEdgeMm );

    if( !temperature || !rho || !plating || !mesh )
        return std::nullopt;

    analysis.m_TemperatureC = *temperature;
    analysis.m_ResistivityOhmM = *rho > 0.0 ? *rho : defaults.m_ResistivityOhmM;
    analysis.m_PlatingMm = *plating >= 0.0 ? *plating : defaults.m_PlatingMm;
    analysis.m_MeshMaxEdgeMm = *mesh > 0.0 ? *mesh : defaults.m_MeshMaxEdgeMm;

    auto readParts = [&]( const char* aKey, const char* aValueKey, std::vector<PDN_PART_SETTINGS>& aOut )
    {
        if( !aJson.contains( aKey ) || !aJson[aKey].is_array() )
            return;

        for( const nlohmann::json& entry : aJson[aKey] )
        {
            if( std::optional<PDN_PART_SETTINGS> part = partFromJson( entry, aValueKey ) )
                aOut.push_back( std::move( *part ) );
        }
    };

    readParts( "sources", "volts", analysis.m_Sources );
    readParts( "sinks", "amps", analysis.m_Sinks );

    return analysis;
}

} // namespace


nlohmann::json PDN_SETTINGS::ToJson() const
{
    if( m_readOnly )
        return m_verbatim;

    if( m_Analyses.empty() )
        return nlohmann::json::object();

    nlohmann::json js = nlohmann::json::object();
    js["version"] = VERSION;

    nlohmann::json analyses = nlohmann::json::array();

    for( const PDN_ANALYSIS_SETTINGS& a : m_Analyses )
    {
        nlohmann::json entry = nlohmann::json::object();
        entry["name"] = toUtf8( a.m_Name );
        entry["net"] = toUtf8( a.m_Net );
        entry["return_net"] = toUtf8( a.m_ReturnNet );
        entry["temperature_c"] = a.m_TemperatureC;
        entry["resistivity_ohm_m"] = a.m_ResistivityOhmM;
        entry["plating_mm"] = a.m_PlatingMm;
        entry["mesh_max_edge_mm"] = a.m_MeshMaxEdgeMm;

        nlohmann::json sources = nlohmann::json::array();

        for( const PDN_PART_SETTINGS& part : a.m_Sources )
            sources.push_back( partToJson( part, "volts" ) );

        nlohmann::json sinks = nlohmann::json::array();

        for( const PDN_PART_SETTINGS& part : a.m_Sinks )
            sinks.push_back( partToJson( part, "amps" ) );

        entry["sources"] = sources;
        entry["sinks"] = sinks;
        analyses.push_back( entry );
    }

    js["analyses"] = analyses;
    return js;
}


void PDN_SETTINGS::FromJson( const nlohmann::json& aJson )
{
    m_Analyses.clear();
    m_readOnly = false;
    m_verbatim = nlohmann::json();

    if( !aJson.is_object() )
        return;

    try
    {
        if( aJson.contains( "version" ) && aJson["version"].is_number_integer()
                && aJson["version"].get<int>() > VERSION )
        {
            m_readOnly = true;
            m_verbatim = aJson;
            return;
        }

        if( !aJson.contains( "analyses" ) || !aJson["analyses"].is_array() )
            return;

        for( const nlohmann::json& entry : aJson["analyses"] )
        {
            if( std::optional<PDN_ANALYSIS_SETTINGS> analysis = analysisFromJson( entry ) )
                m_Analyses.push_back( std::move( *analysis ) );
        }
    }
    catch( ... )
    {
        // Malformed input never throws out of here; keep what was read so far.
    }
}
