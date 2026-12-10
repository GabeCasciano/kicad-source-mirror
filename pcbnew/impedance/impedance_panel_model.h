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

#ifndef PCBNEW_IMPEDANCE_IMPEDANCE_PANEL_MODEL_H
#define PCBNEW_IMPEDANCE_IMPEDANCE_PANEL_MODEL_H

#include <optional>
#include <vector>

#include <wx/string.h>

#include <impedance/impedance_recompute.h>
#include <project/impedance_settings.h>
#include <project/tuning_profiles.h>

class BOARD;
class PROJECT_FILE;


/// One row of the panel's grid
struct IMPEDANCE_ROW_VIEW
{
    PCB_LAYER_ID          Layer = UNDEFINED_LAYER;
    wxString              LayerName, TopRef, BottomRef, Model;   ///< refs: "—" for none
    int                   Width = 0, Gap = 0;                    ///< nm
    bool                  WidthLocked = false, GapLocked = false;
    std::optional<double> Impedance, DelayPsPerMm;               ///< from the latest solution
    IMPEDANCE_ROW_STATUS  Status = IMPEDANCE_ROW_STATUS::OK;
    wxString              StatusText, Tooltip;                   ///< "…" while not solved yet
};


/// One profile as the panel shows it
struct IMPEDANCE_PROFILE_VIEW
{
    wxString                        Name;
    bool                            Differential = false;
    double                          Target = 0.0, TolerancePct = 10.0;
    bool                            Auto = false, Managed = false, CanDelete = false;
    std::vector<wxString>           Netclasses;      ///< linking this profile, sorted
    IMPEDANCE_ROW_STATUS            Worst = IMPEDANCE_ROW_STATUS::OK;
    std::vector<IMPEDANCE_ROW_VIEW> Rows;            ///< in copper order
};


/// "✓", "⚠ min", "✗ tol", …
wxString ImpedanceStatusText( IMPEDANCE_ROW_STATUS aStatus );

/// "Within tolerance", "At minimum width", …
wxString ImpedanceStatusDescription( IMPEDANCE_ROW_STATUS aStatus );

/// "µstrip", "coated µs", "embedded µs", "stripline", "offset stripline"; "—" for none
wxString ImpedanceModelText( IMPEDANCE_MODEL aModel );


/**
 * kicad-custom impedance profiles: what the Impedance panel shows and edits, without wx widgets.
 *
 * Edits write the project's tuning profiles and the panel's data directly.  They return true when
 * the profile now needs a solve (it is managed with Auto on).  Editing a stock profile makes it
 * managed with Auto off, so its values stay as they are until Auto is turned on.
 */
class IMPEDANCE_PANEL_MODEL
{
public:
    explicit IMPEDANCE_PANEL_MODEL( BOARD& aBoard );

    std::vector<wxString> ProfileNames() const;

    IMPEDANCE_PROFILE_VIEW View( const wxString& aProfile, const std::vector<IMPEDANCE_ROW_SOLUTION>& aLatest ) const;

    /// A row per copper layer (adjacent references, width 0); managed, Auto on.  false: empty or
    /// duplicate name
    bool AddProfile( const wxString& aName, TUNING_PROFILE::PROFILE_TYPE aType, double aTarget );

    /// Rows and locks copied; the stackup fingerprint and the last computed values are not
    bool DuplicateProfile( const wxString& aFrom, const wxString& aName );

    /// false while a netclass links the profile (the panel never edits netclasses)
    bool DeleteProfile( const wxString& aName );

    bool SetType( const wxString& aProfile, TUNING_PROFILE::PROFILE_TYPE aType );
    bool SetTarget( const wxString& aProfile, double aOhms );
    bool SetTolerance( const wxString& aProfile, double aPct );        ///< no solve needed → false
    bool SetAuto( const wxString& aProfile, bool aAuto );              ///< on: adopts the current values
    bool SetWidth( const wxString& aProfile, PCB_LAYER_ID aLayer, int aWidth );   ///< locks
    bool SetGap( const wxString& aProfile, PCB_LAYER_ID aLayer, int aGap );       ///< locks
    bool Unlock( const wxString& aProfile, PCB_LAYER_ID aLayer, bool aWidth );    ///< hands it to the solver
    bool SetReferences( const wxString& aProfile, PCB_LAYER_ID aLayer, REFERENCE_LAYERS aRefs );
    bool AddRow( const wxString& aProfile, PCB_LAYER_ID aLayer );       ///< adjacent references
    bool RemoveRow( const wxString& aProfile, PCB_LAYER_ID aLayer );

    /// The managed auto profiles to solve
    std::vector<wxString> SetFabAllowances( const IMPEDANCE_FAB_ALLOWANCES& aFab );

    void     SetPendingChanges( std::vector<IMPEDANCE_CHANGE> aChanges );
    void     AcknowledgeChanges();
    wxString BannerText() const;                                        ///< empty when none

private:
    PROJECT_FILE*           projectFile() const;
    TUNING_PROFILES*        profiles() const;
    IMPEDANCE_PROJECT_DATA* data() const;
    TUNING_PROFILE*         findProfile( const wxString& aName ) const;
    bool                    needsSolve( const wxString& aProfile );   ///< Auto: also re-plans it
    std::vector<wxString>   linkedNetclasses( const wxString& aProfile ) const;
    wxString                layerName( PCB_LAYER_ID aLayer ) const;

    /// The profile's data entry; a stock profile becomes managed with Auto off
    IMPEDANCE_PROFILE_DATA& manage( const wxString& aProfile );

    BOARD&                        m_board;
    std::vector<IMPEDANCE_CHANGE> m_pending;
};

#endif // PCBNEW_IMPEDANCE_IMPEDANCE_PANEL_MODEL_H
