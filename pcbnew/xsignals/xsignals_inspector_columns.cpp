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

#include "xsignals_inspector_columns.h"

#include <vector>

#include <project/board_project_settings.h>


namespace XSIGNALS_INSPECTOR
{
namespace
{
constexpr int NAME_COLUMN = 0;
constexpr int TOTAL_COLUMN = 3;     ///< model number of Total Length / Total Delay
constexpr int STOCK_STATIC = 8;
constexpr int CHAIN_STATIC = 10;


int modelFromStock( int aStockColumn )
{
    if( aStockColumn <= NAME_COLUMN )
        return aStockColumn;                                  // Name; −1 = none

    if( aStockColumn <= 2 )
        return aStockColumn + 1;                              // Netclass, Total

    return aStockColumn + 2;                                  // Via Count … Pad Count, layers
}


int stockFromModel( int aModelColumn )
{
    if( aModelColumn <= NAME_COLUMN )
        return aModelColumn;

    if( IsChainColumn( aModelColumn ) )
        return -1;

    if( aModelColumn < NET_CHAIN_LENGTH_COLUMN )
        return aModelColumn - 1;

    return aModelColumn - 2;
}
} // namespace


bool IsChainColumn( int aModelColumn )
{
    return aModelColumn == NET_CHAIN_COLUMN || aModelColumn == NET_CHAIN_LENGTH_COLUMN;
}


int SavedStaticColumns( bool aXSignalsOn )
{
    return aXSignalsOn ? CHAIN_STATIC : STOCK_STATIC;
}


int ModelFromSaved( int aSavedColumn, bool aXSignalsOn )
{
    return aXSignalsOn ? aSavedColumn : modelFromStock( aSavedColumn );
}


int SavedFromModel( int aModelColumn, bool aXSignalsOn )
{
    return aXSignalsOn ? aModelColumn : stockFromModel( aModelColumn );
}


bool ConvertLayout( PANEL_NET_INSPECTOR_SETTINGS& aCfg, bool aXSignalsOn, int aCopperLayers )
{
    // The layout is in the other mode's form when it has that mode's size.
    const size_t otherSize = (size_t) ( SavedStaticColumns( !aXSignalsOn ) + aCopperLayers );

    if( aCfg.col_order.size() != otherSize || aCfg.col_hidden.size() != otherSize )
        return false;

    const bool withWidths = aCfg.col_widths.size() == otherSize;

    std::vector<int>  order;
    std::vector<bool> hidden;
    std::vector<int>  widths;

    auto add = [&]( int aColumn, bool aHidden, int aWidth )
    {
        order.push_back( aColumn );
        hidden.push_back( aHidden );

        if( withWidths )
            widths.push_back( aWidth );
    };

    for( size_t ii = 0; ii < otherSize; ++ii )
    {
        const int  saved = aCfg.col_order[ii];
        const bool isHidden = aCfg.col_hidden[ii];
        const int  width = withWidths ? aCfg.col_widths[ii] : 0;

        if( aXSignalsOn )
        {
            // Stock → model numbers; the chain columns follow Name and Total, shown, at their
            // minimum width (0: the inspector widens a column to fit its title).
            const int model = modelFromStock( saved );
            add( model, isHidden, width );

            if( model == NAME_COLUMN )
                add( NET_CHAIN_COLUMN, false, 0 );
            else if( model == TOTAL_COLUMN )
                add( NET_CHAIN_LENGTH_COLUMN, false, 0 );
        }
        else if( !IsChainColumn( saved ) )
        {
            add( stockFromModel( saved ), isHidden, width );
        }
    }

    aCfg.col_order = std::move( order );
    aCfg.col_hidden = std::move( hidden );

    if( withWidths )
        aCfg.col_widths = std::move( widths );

    aCfg.sorting_column = aXSignalsOn ? modelFromStock( aCfg.sorting_column )
                                      : stockFromModel( aCfg.sorting_column );

    return true;
}
} // namespace XSIGNALS_INSPECTOR
