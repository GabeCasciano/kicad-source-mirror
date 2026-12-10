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


#ifndef PCBNEW_IMPEDANCE_BOARD_IMPEDANCE_H
#define PCBNEW_IMPEDANCE_BOARD_IMPEDANCE_H

#include <map>
#include <optional>
#include <utility>
#include <vector>

#include <wx/string.h>

#include <layer_ids.h>
#include <project/impedance_settings.h>
#include <project/tuning_profiles.h>
#include <transline_calculations/stackup_impedance.h>

class BOARD;
class BOARD_CONNECTED_ITEM;
class BOARD_STACKUP;
class NETCLASS;


/// How a trace on a layer is modelled, given its reference layers
enum class IMPEDANCE_MODEL
{
    NONE,                ///< can't be analysed with these references
    MICROSTRIP,          ///< outer layer, no solder mask over it
    COATED_MICROSTRIP,   ///< outer layer under solder mask
    EMBEDDED_MICROSTRIP, ///< inner layer with one reference: open to the board surface on the other side
    STRIPLINE,           ///< two references, the same dielectric on both sides
    OFFSET_STRIPLINE     ///< two references, different dielectrics
};


/// (top, bottom) reference layers of a trace; UNDEFINED_LAYER = none on that side
using REFERENCE_LAYERS = std::pair<PCB_LAYER_ID, PCB_LAYER_ID>;


/**
 * The board side of the stackup impedance calculator (kicad-custom impedance profiles): maps
 * the board's stackup and the project's fabrication allowances onto STACKUP_IMPEDANCE, and finds
 * the reference layers of a trace.
 *
 * Construction takes a snapshot of everything the analysis reads (stackup, layer names, tuning
 * profiles and the panel's data), so the analysis methods can run on worker threads while the
 * board is edited.  Build a new one after changing the stackup or the profiles.
 */
class BOARD_IMPEDANCE
{
public:
    /// The board's stackup (or its default one) and the project's fab allowances (JLCPCB's
    /// defaults when the board has no project)
    explicit BOARD_IMPEDANCE( const BOARD& aBoard );

    BOARD_IMPEDANCE( const BOARD& aBoard, const BOARD_STACKUP& aStackup, const IMPEDANCE_FAB_ALLOWANCES& aFab );

    /// The calculator's stackup: enabled mask, copper and dielectric items (one per dielectric
    /// sub-layer), top to bottom; silk screen and paste are left out
    static STACKUP_IMPEDANCE::IMPEDANCE_STACKUP MapStackup( const BOARD_STACKUP&            aStackup,
                                                            const IMPEDANCE_FAB_ALLOWANCES& aFab );

    /// nm: everything strictly between the two copper layers (0 for the same layer, or when the
    /// stackup lacks either)
    static int DielectricHeight( const BOARD_STACKUP& aStackup, PCB_LAYER_ID aSignal, PCB_LAYER_ID aReference );

    /// "fnv1a64:<16 hex digits>" of the stackup values the impedance depends on (thicknesses, εr,
    /// core or prepreg) and the fab allowances; colours, material names and loss tangents are left out
    static wxString Fingerprint( const BOARD_STACKUP& aStackup, const IMPEDANCE_FAB_ALLOWANCES& aFab );

    const STACKUP_IMPEDANCE::IMPEDANCE_STACKUP& GetStackup() const { return m_stackup; }
    const wxString&                             GetFingerprint() const { return m_fingerprint; }
    const IMPEDANCE_FAB_ALLOWANCES&             GetFab() const { return m_fab; }

    /// The calculator's copper layer number (0 = top); -1 when the board has no such layer
    int CopperIndex( PCB_LAYER_ID aLayer ) const;

    /// The copper layer with calculator number aIndex; UNDEFINED_LAYER if out of range
    PCB_LAYER_ID CopperLayer( int aIndex ) const;

    int CopperLayerCount() const { return (int) m_copperLayers.size(); }

    /// nm, as DielectricHeight() on this adapter's stackup
    int GetDielectricHeight( PCB_LAYER_ID aSignal, PCB_LAYER_ID aReference ) const;

    /**
     * The reference layers of a trace on aLayer: from the row for that layer of aNetclass's
     * tuning profile when there is one that names at least one reference (*aFromProfile = true),
     * else the adjacent copper layers.
     */
    REFERENCE_LAYERS GetReferenceLayers( PCB_LAYER_ID aLayer, const NETCLASS* aNetclass = nullptr,
                                         bool* aFromProfile = nullptr ) const;

    /// As above for an item, with its effective netclass (aLayer: the item's layer if undefined)
    REFERENCE_LAYERS GetReferenceLayers( const BOARD_CONNECTED_ITEM& aItem, PCB_LAYER_ID aLayer = UNDEFINED_LAYER,
                                         bool* aFromProfile = nullptr ) const;

    IMPEDANCE_MODEL GetModel( PCB_LAYER_ID aLayer, const REFERENCE_LAYERS& aRefs ) const;

    /// The (snapshot of the) tuning profile linked by aNetclass; nullptr: none or not found
    const TUNING_PROFILE* FindProfile( const NETCLASS* aNetclass ) const;

    /// The (snapshot of the) tuning profile named aName; nullptr if there is none
    const TUNING_PROFILE* FindProfile( const wxString& aName ) const;

    /// The panel's data for the profile aProfile; nullptr: the profile isn't managed
    const IMPEDANCE_PROFILE_DATA* FindProfileData( const wxString& aProfile ) const;

    /// The board's name for a layer (snapshot)
    wxString LayerName( PCB_LAYER_ID aLayer ) const;

private:
    void init( const BOARD_STACKUP& aStackup );

    /// Item index range [first, last] in m_stackup.Items strictly between two copper layers
    bool itemsBetween( PCB_LAYER_ID aA, PCB_LAYER_ID aB, size_t& aFirst, size_t& aLast ) const;

    const BOARD*                         m_board;
    IMPEDANCE_FAB_ALLOWANCES             m_fab;
    STACKUP_IMPEDANCE::IMPEDANCE_STACKUP m_stackup;
    std::vector<int>                     m_itemThickness;  ///< nm, per item of m_stackup
    std::vector<size_t>                  m_copperItems;    ///< item index of each copper layer
    std::vector<PCB_LAYER_ID>            m_copperLayers;   ///< board layer of each copper layer
    std::map<PCB_LAYER_ID, int>          m_copperIndex;    ///< only layers the board has
    std::map<PCB_LAYER_ID, wxString>     m_layerNames;
    wxString                             m_fingerprint;
    std::vector<TUNING_PROFILE>          m_profiles;
    IMPEDANCE_PROJECT_DATA               m_data;
};

#endif // PCBNEW_IMPEDANCE_BOARD_IMPEDANCE_H
