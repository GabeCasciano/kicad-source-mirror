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

/**
 * @file track_widths_panel_model.cpp
 * kicad-custom Track Widths panel: which nets the panel shows, and the text of its tables.
 */

#include <track_widths/track_widths_panel_model.h>

#include <algorithm>

#include <board.h>
#include <netclass.h>
#include <netinfo.h>
#include <string_utils.h>


std::vector<int> TrackWidthsPanelNets( bool aHighlightOn, const std::set<int>& aHighlighted,
                                       const std::set<int>& aSelectionNets )
{
    std::vector<int> nets;

    if( aHighlightOn )
    {
        for( int net : aHighlighted )   // std::set: already ascending
        {
            if( net > 0 )
                nets.push_back( net );
        }

        if( !nets.empty() )
            return nets;
    }

    std::set<int> selected;

    for( int net : aSelectionNets )
    {
        if( net > 0 )
            selected.insert( net );
    }

    if( selected.size() == 1 )
        nets.push_back( *selected.begin() );

    return nets;
}


std::vector<TRACK_WIDTHS_NET> CollectTrackWidthsNets( const BOARD* aBoard,
                                                      const std::vector<int>& aNetCodes )
{
    std::vector<TRACK_WIDTHS_NET> nets;

    if( !aBoard )
        return nets;

    for( int code : aNetCodes )
    {
        if( nets.size() >= TRACK_WIDTHS_MAX_NETS )
            break;

        NETINFO_ITEM* net = aBoard->FindNet( code );

        if( !net )
            continue;

        std::vector<NET_LAYER_WIDTH> rows = ComputeNetTrackWidths( aBoard, code );

        if( rows.empty() )
            continue;

        NETCLASS* netclass = net->GetNetClass();

        nets.push_back( { UnescapeString( net->GetNetname() ),
                          netclass ? netclass->GetHumanReadableName() : wxString(),
                          std::move( rows ) } );
    }

    return nets;
}


TRACK_WIDTHS_VIEW BuildTrackWidthsView( const std::vector<TRACK_WIDTHS_NET>& aNets,
                                        size_t aTotalNets, PCB_LAYER_ID aActiveLayer,
                                        const std::function<wxString( PCB_LAYER_ID )>& aLayerName,
                                        const std::function<wxString( int )>& aFormat )
{
    static const wxString dash = wxS( "\u2014" );

    TRACK_WIDTHS_VIEW view;
    view.m_MoreNets = aTotalNets > aNets.size() ? static_cast<int>( aTotalNets - aNets.size() ) : 0;

    // Group nets with identical rows, keeping the order in which each group first appears
    std::vector<std::vector<const TRACK_WIDTHS_NET*>> groups;

    for( const TRACK_WIDTHS_NET& net : aNets )
    {
        auto it = std::find_if( groups.begin(), groups.end(),
                                [&]( const std::vector<const TRACK_WIDTHS_NET*>& aGroup )
                                {
                                    return aGroup.front()->m_Rows == net.m_Rows;
                                } );

        if( it != groups.end() )
            it->push_back( &net );
        else
            groups.push_back( { &net } );
    }

    for( const std::vector<const TRACK_WIDTHS_NET*>& group : groups )
    {
        TRACK_WIDTHS_SECTION section;
        std::vector<wxString> classes;

        for( const TRACK_WIDTHS_NET* net : group )
        {
            if( !section.m_Nets.IsEmpty() )
                section.m_Nets += wxS( ", " );

            section.m_Nets += net->m_NetName;

            if( std::find( classes.begin(), classes.end(), net->m_NetClass ) == classes.end() )
                classes.push_back( net->m_NetClass );
        }

        for( const wxString& netclass : classes )
        {
            if( !section.m_NetClass.IsEmpty() )
                section.m_NetClass += wxS( ", " );

            section.m_NetClass += netclass;
        }

        for( const NET_LAYER_WIDTH& width : group.front()->m_Rows )
        {
            const MINOPTMAX<int>& value = width.m_Value;
            TRACK_WIDTHS_ROW      row;

            row.m_Layer = aLayerName( width.m_Layer );
            row.m_Recommended = value.HasOpt() ? aFormat( value.Opt() ) : dash;
            row.m_Min = value.HasMin() ? aFormat( value.Min() ) : dash;
            row.m_Max = value.HasMax() ? aFormat( value.Max() ) : dash;
            row.m_Source = width.m_Source;
            row.m_Active = width.m_Layer == aActiveLayer;

            section.m_Rows.push_back( row );
        }

        view.m_Sections.push_back( std::move( section ) );
    }

    return view;
}
