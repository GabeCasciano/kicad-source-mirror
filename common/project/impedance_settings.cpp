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


#include <project/impedance_settings.h>

#include <algorithm>
#include <cmath>

#include <layer_ids.h>
#include <lset.h>
#include <limits>

#include <math/util.h>


namespace
{

constexpr double NM_PER_MM = 1e6;


bool isCanonicalCopperName( const wxString& aName )
{
    wxString name = aName;
    int      layer = LSET::NameToLayer( name );

    return layer >= 0 && IsCopperLayer( layer ) && LSET::Name( ToLAYER_ID( layer ) ) == aName;
}


/// An allowance in mm from the file, in nm; aDefault when missing or not a number, 0 if negative
int readAllowance( const nlohmann::json& aObject, const char* aKey, int aDefault )
{
    if( !aObject.is_object() || !aObject.contains( aKey ) || !aObject[aKey].is_number() )
        return aDefault;

    const double mm = aObject[aKey].get<double>();

    if( !std::isfinite( mm ) || std::abs( mm ) > 1.0 )
        return aDefault;

    return std::max( 0, KiROUND( mm * NM_PER_MM ) );
}


bool readBool( const nlohmann::json& aObject, const char* aKey, bool aDefault )
{
    if( aObject.contains( aKey ) && aObject[aKey].is_boolean() )
        return aObject[aKey].get<bool>();

    return aDefault;
}


std::optional<int> readNm( const nlohmann::json& aObject, const char* aKey )
{
    if( !aObject.is_object() || !aObject.contains( aKey ) || !aObject[aKey].is_number() )
        return std::nullopt;

    const double value = aObject[aKey].get<double>();

    if( !std::isfinite( value ) || value < 0.0 || value > std::numeric_limits<int>::max() )
        return std::nullopt;

    return KiROUND( value );
}

} // namespace


IMPEDANCE_ROW_DATA* IMPEDANCE_PROFILE_DATA::FindRow( const wxString& aLayer )
{
    for( IMPEDANCE_ROW_DATA& row : Rows )
    {
        if( row.Layer == aLayer )
            return &row;
    }

    return nullptr;
}


const IMPEDANCE_ROW_DATA* IMPEDANCE_PROFILE_DATA::FindRow( const wxString& aLayer ) const
{
    return const_cast<IMPEDANCE_PROFILE_DATA*>( this )->FindRow( aLayer );
}


IMPEDANCE_ROW_DATA& IMPEDANCE_PROFILE_DATA::EnsureRow( const wxString& aLayer )
{
    if( IMPEDANCE_ROW_DATA* row = FindRow( aLayer ) )
        return *row;

    IMPEDANCE_ROW_DATA& row = Rows.emplace_back();
    row.Layer = aLayer;
    return row;
}


bool IMPEDANCE_PROJECT_DATA::IsEmpty() const
{
    return Profiles.empty() && Fab == IMPEDANCE_FAB_ALLOWANCES();
}


IMPEDANCE_PROFILE_DATA* IMPEDANCE_PROJECT_DATA::Find( const wxString& aName )
{
    for( IMPEDANCE_PROFILE_DATA& profile : Profiles )
    {
        if( profile.Name == aName )
            return &profile;
    }

    return nullptr;
}


const IMPEDANCE_PROFILE_DATA* IMPEDANCE_PROJECT_DATA::Find( const wxString& aName ) const
{
    return const_cast<IMPEDANCE_PROJECT_DATA*>( this )->Find( aName );
}


IMPEDANCE_PROFILE_DATA& IMPEDANCE_PROJECT_DATA::Ensure( const wxString& aName, bool aAuto )
{
    if( IMPEDANCE_PROFILE_DATA* profile = Find( aName ) )
        return *profile;

    IMPEDANCE_PROFILE_DATA& profile = Profiles.emplace_back();
    profile.Name = aName;
    profile.Auto = aAuto;
    return profile;
}


void IMPEDANCE_PROJECT_DATA::RenameProfiles( const std::map<wxString, wxString>& aOldToNew )
{
    if( aOldToNew.empty() )
        return;

    for( IMPEDANCE_PROFILE_DATA& profile : Profiles )
    {
        auto it = aOldToNew.find( profile.Name );

        if( it != aOldToNew.end() )
            profile.Name = it->second;
    }

    // Two entries can't share a name: the first one wins
    std::set<wxString> seen;

    std::erase_if( Profiles,
                   [&]( const IMPEDANCE_PROFILE_DATA& aProfile )
                   {
                       return !seen.insert( aProfile.Name ).second;
                   } );
}


void IMPEDANCE_PROJECT_DATA::PruneProfiles( const std::set<wxString>& aExisting )
{
    std::erase_if( Profiles,
                   [&]( const IMPEDANCE_PROFILE_DATA& aProfile )
                   {
                       return !aExisting.contains( aProfile.Name );
                   } );
}


nlohmann::json IMPEDANCE_PROJECT_DATA::ToJson() const
{
    if( IsEmpty() && !m_presentInFile )
        return nlohmann::json();

    nlohmann::json js = nlohmann::json::object();
    js["version"] = VERSION;
    js["fabrication"] = { { "etch_mm", Fab.EtchReduction / NM_PER_MM },
                          { "mask_over_trace_mm", Fab.MaskOverTrace / NM_PER_MM },
                          { "mask_between_traces_mm", Fab.MaskBetweenTraces / NM_PER_MM } };

    nlohmann::json profiles = nlohmann::json::array();

    for( const IMPEDANCE_PROFILE_DATA& profile : Profiles )
    {
        nlohmann::json rows = nlohmann::json::array();

        for( const IMPEDANCE_ROW_DATA& row : profile.Rows )
        {
            nlohmann::json r = { { "layer", row.Layer.ToUTF8() },
                                 { "width_locked", row.WidthLocked },
                                 { "gap_locked", row.GapLocked } };

            if( row.LastWidth )
                r["last_computed"] = { { "width", *row.LastWidth }, { "gap", row.LastGap.value_or( 0 ) } };

            rows.push_back( r );
        }

        profiles.push_back( { { "name", profile.Name.ToUTF8() },
                              { "auto", profile.Auto },
                              { "tolerance_pct", profile.TolerancePct },
                              { "stackup_fingerprint", profile.StackupFingerprint.ToUTF8() },
                              { "rows", rows } } );
    }

    js["profiles"] = profiles;

    return js;
}


IMPEDANCE_PROJECT_DATA IMPEDANCE_PROJECT_DATA::FromJson( const nlohmann::json& aJson )
{
    IMPEDANCE_PROJECT_DATA data;

    if( !aJson.is_object() )
        return data;

    data.m_presentInFile = true;

    if( aJson.contains( "fabrication" ) )
    {
        const nlohmann::json&          fab = aJson["fabrication"];
        const IMPEDANCE_FAB_ALLOWANCES defaults;

        data.Fab.EtchReduction = readAllowance( fab, "etch_mm", defaults.EtchReduction );
        data.Fab.MaskOverTrace = readAllowance( fab, "mask_over_trace_mm", defaults.MaskOverTrace );
        data.Fab.MaskBetweenTraces =
                readAllowance( fab, "mask_between_traces_mm", defaults.MaskBetweenTraces );
    }

    if( !aJson.contains( "profiles" ) || !aJson["profiles"].is_array() )
        return data;

    for( const nlohmann::json& entry : aJson["profiles"] )
    {
        if( !entry.is_object() || !entry.contains( "name" ) || !entry["name"].is_string() )
            continue;

        const wxString name = wxString::FromUTF8( entry["name"].get<std::string>() );

        if( name.IsEmpty() || data.Find( name ) )
            continue;

        IMPEDANCE_PROFILE_DATA& profile = data.Profiles.emplace_back();
        profile.Name = name;
        profile.Auto = readBool( entry, "auto", true );

        if( entry.contains( "tolerance_pct" ) && entry["tolerance_pct"].is_number() )
        {
            const double tol = entry["tolerance_pct"].get<double>();

            if( std::isfinite( tol ) )
                profile.TolerancePct = std::clamp( tol, MIN_TOLERANCE_PCT, MAX_TOLERANCE_PCT );
        }

        if( entry.contains( "stackup_fingerprint" ) && entry["stackup_fingerprint"].is_string() )
        {
            profile.StackupFingerprint =
                    wxString::FromUTF8( entry["stackup_fingerprint"].get<std::string>() );
        }

        if( !entry.contains( "rows" ) || !entry["rows"].is_array() )
            continue;

        for( const nlohmann::json& rowJson : entry["rows"] )
        {
            if( !rowJson.is_object() || !rowJson.contains( "layer" ) || !rowJson["layer"].is_string() )
                continue;

            const wxString layer = wxString::FromUTF8( rowJson["layer"].get<std::string>() );

            if( !isCanonicalCopperName( layer ) || profile.FindRow( layer ) )
                continue;

            IMPEDANCE_ROW_DATA& row = profile.Rows.emplace_back();
            row.Layer = layer;
            row.WidthLocked = readBool( rowJson, "width_locked", false );
            row.GapLocked = readBool( rowJson, "gap_locked", false );

            if( rowJson.contains( "last_computed" ) )
            {
                const nlohmann::json& last = rowJson["last_computed"];
                row.LastWidth = readNm( last, "width" );

                if( row.LastWidth )
                    row.LastGap = readNm( last, "gap" );
            }
        }
    }

    return data;
}


void MergeProfileRenames( std::map<wxString, wxString>& aAll, const std::map<wxString, wxString>& aNew )
{
    for( const auto& [from, to] : aNew )
    {
        bool chained = false;

        for( auto& [original, current] : aAll )
        {
            if( current == from )
            {
                current = to;
                chained = true;
            }
        }

        if( !chained && !aAll.contains( from ) )
            aAll[from] = to;
    }

    std::erase_if( aAll,
                   []( const auto& aRename )
                   {
                       return aRename.first == aRename.second;
                   } );
}
