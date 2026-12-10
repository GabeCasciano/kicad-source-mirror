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

#include <grid_angle/grid_angle_panel_model.h>

#include <cmath>

#include <wx/intl.h>


namespace
{
/// Normalised angles this close are the same grid angle
constexpr double ANGLE_EPSILON_DEG = 1e-6;


bool sameAngle( double aA, double aB )
{
    double diff = std::abs( NormalizeGridAngleDeg( aA ) - NormalizeGridAngleDeg( aB ) );

    // 180 and -179.9999999 are neighbours across the wrap
    return diff < ANGLE_EPSILON_DEG || std::abs( diff - 360.0 ) < ANGLE_EPSILON_DEG;
}
} // namespace


GRID_ANGLE_PANEL_MODEL::GRID_ANGLE_PANEL_MODEL(
        std::function<std::vector<GRID_ANGLE_PRESET>&()> aPresets ) :
        m_presets( std::move( aPresets ) )
{
}


int GRID_ANGLE_PANEL_MODEL::RowCount() const
{
    return 1 + static_cast<int>( m_presets().size() );
}


GRID_ANGLE_PRESET GRID_ANGLE_PANEL_MODEL::Row( int aRow ) const
{
    if( isSavedRow( aRow ) )
        return m_presets()[aRow - 1];

    return { _( "Board axes" ), 0.0, VECTOR2I( 0, 0 ) };
}


int GRID_ANGLE_PANEL_MODEL::SaveCurrent( double aAngleDeg, const VECTOR2I& aOrigin )
{
    if( int row = MatchRow( aAngleDeg, aOrigin ); row >= 0 )
        return row;

    double angle = NormalizeGridAngleDeg( aAngleDeg );
    m_presets().push_back( { FormatGridAngle( angle ), angle, aOrigin } );
    return RowCount() - 1;
}


bool GRID_ANGLE_PANEL_MODEL::Rename( int aRow, const wxString& aName )
{
    wxString name = aName;
    name.Trim( true ).Trim( false );

    if( !isSavedRow( aRow ) || name.IsEmpty() )
        return false;

    m_presets()[aRow - 1].m_Name = name;
    return true;
}


bool GRID_ANGLE_PANEL_MODEL::Delete( int aRow )
{
    if( !isSavedRow( aRow ) )
        return false;

    std::vector<GRID_ANGLE_PRESET>& presets = m_presets();
    presets.erase( presets.begin() + ( aRow - 1 ) );
    return true;
}


bool GRID_ANGLE_PANEL_MODEL::RowMatches( int aRow, double aAngleDeg,
                                        const VECTOR2I& aOrigin ) const
{
    if( aRow < 0 || aRow >= RowCount() )
        return false;

    GRID_ANGLE_PRESET preset = Row( aRow );
    return preset.m_Origin == aOrigin && sameAngle( preset.m_AngleDeg, aAngleDeg );
}


int GRID_ANGLE_PANEL_MODEL::MatchRow( double aAngleDeg, const VECTOR2I& aOrigin ) const
{
    for( int row = 0; row < RowCount(); ++row )
    {
        if( RowMatches( row, aAngleDeg, aOrigin ) )
            return row;
    }

    return -1;
}
