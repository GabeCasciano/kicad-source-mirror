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

#ifndef PCBNEW_IMPEDANCE_IMPEDANCE_STATUS_VIEW_ITEM_H
#define PCBNEW_IMPEDANCE_IMPEDANCE_STATUS_VIEW_ITEM_H

#include <eda_item.h>
#include <impedance/impedance_routing_meter.h>


/**
 * kicad-custom impedance profiles: the meter drawn below-right of the cursor while routing, in
 * the style of TUNING_STATUS_VIEW_ITEM (same box, fonts and colour derivation, plus amber and a
 * bar).  Lives in the view, not in the router's preview group.
 */
class IMPEDANCE_STATUS_VIEW_ITEM : public EDA_ITEM
{
public:
    IMPEDANCE_STATUS_VIEW_ITEM();

    wxString GetClass() const override { return wxT( "IMPEDANCE_STATUS" ); }

#if defined( DEBUG )
    void Show( int nestLevel, std::ostream& os ) const override {}
#endif

    VECTOR2I GetPosition() const override { return m_pos; }
    void     SetPosition( const VECTOR2I& aPos ) override { m_pos = aPos; }

    void SetDisplay( const IMPEDANCE_ROUTING_DISPLAY& aDisplay ) { m_display = aDisplay; }
    const IMPEDANCE_ROUTING_DISPLAY& GetDisplay() const { return m_display; }

    const BOX2I      ViewBBox() const override;
    std::vector<int> ViewGetLayers() const override;
    void             ViewDraw( int aLayer, KIGFX::VIEW* aView ) const override;

private:
    VECTOR2I                  m_pos;
    IMPEDANCE_ROUTING_DISPLAY m_display;
};

#endif // PCBNEW_IMPEDANCE_IMPEDANCE_STATUS_VIEW_ITEM_H
