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

#ifndef PCBNEW_XSIGNALS_INSPECTOR_COLUMNS_H
#define PCBNEW_XSIGNALS_INSPECTOR_COLUMNS_H

struct PANEL_NET_INSPECTOR_SETTINGS;


/**
 * kicad-custom xSignals: the net inspector's columns with and without xSignals.
 *
 * The inspector's model columns are upstream v11's: Name, Net Chain, Netclass, Total, Net Chain
 * Length/Delay, Via Count, Via, Track, Die, Pad Count, then one per copper layer.  With xSignals
 * off it shows stock KiCad 10's columns (the same without the two chain ones) and saves its
 * layout (.kicad_prl net_inspector_panel col_order, col_hidden, col_widths, sorting_column) in
 * stock's column numbers, so stock 10 and this build read each other's layout.  With xSignals
 * on the layout is saved in model numbers, as upstream v11 does.
 */
namespace XSIGNALS_INSPECTOR
{
constexpr int NET_CHAIN_COLUMN = 1;
constexpr int NET_CHAIN_LENGTH_COLUMN = 4;

bool IsChainColumn( int aModelColumn );

/// Columns before the copper-layer ones in a saved layout: 10 with xSignals on, stock's 8 off.
int SavedStaticColumns( bool aXSignalsOn );

/// A saved column number (sorting column, col_order entry) as a model column; −1 stays −1.
int ModelFromSaved( int aSavedColumn, bool aXSignalsOn );

/// A model column as saved; −1 for a chain column with xSignals off (stock has none).
int SavedFromModel( int aModelColumn, bool aXSignalsOn );

/**
 * Bring a layout saved in the other mode (by stock KiCad 10 or this build with xSignals off,
 * or by this build with it on) into @a aXSignalsOn's form instead of letting the inspector
 * reset it: the chain columns are dropped, or inserted after Name and after Total (shown, at
 * their minimum width).  A layout of neither size (another layer count) is left alone for the
 * inspector's reset.
 *
 * @return true if @a aCfg changed.
 */
bool ConvertLayout( PANEL_NET_INSPECTOR_SETTINGS& aCfg, bool aXSignalsOn, int aCopperLayers );
} // namespace XSIGNALS_INSPECTOR

#endif // PCBNEW_XSIGNALS_INSPECTOR_COLUMNS_H
