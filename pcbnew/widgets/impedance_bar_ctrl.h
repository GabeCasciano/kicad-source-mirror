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

#ifndef PCBNEW_WIDGETS_IMPEDANCE_BAR_CTRL_H
#define PCBNEW_WIDGETS_IMPEDANCE_BAR_CTRL_H

#include <optional>

#include <wx/window.h>

#include <impedance/impedance_meter.h>


/**
 * kicad-custom impedance profiles: the tolerance bar of one selection group.  The bar spans
 * target ± 3 × tolerance; the tolerance band is shaded and the value's marker is drawn in its
 * zone's colour (an arrow head at the end when the value is off the bar).
 */
class IMPEDANCE_BAR_CTRL : public wxWindow
{
public:
    IMPEDANCE_BAR_CTRL( wxWindow* aParent, wxWindowID aId = wxID_ANY );

    /// Nothing: an empty bar
    void SetState( const std::optional<IMPEDANCE_METER_STATE>& aState );

protected:
    wxSize DoGetBestSize() const override;

private:
    void onPaint( wxPaintEvent& aEvent );

    std::optional<IMPEDANCE_METER_STATE> m_state;
};

#endif // PCBNEW_WIDGETS_IMPEDANCE_BAR_CTRL_H
