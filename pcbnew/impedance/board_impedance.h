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
class PCB_TRACK;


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


/// Impedance of a trace or an edge-coupled pair on one layer
struct LINE_IMPEDANCE
{
    bool     valid = false;
    wxString error;                         ///< when !valid; names the layer and the width
    double   z0 = 0.0;                      ///< single: Z0; pair: odd-mode Z of one trace (== z0_odd)
    std::optional<double> zdiff;            ///< pair only (2 z0_odd)
    double   eps_eff = 0.0;                 ///< single, or the pair's odd mode
    double   delay_ps_per_mm = 0.0;         ///< single, or the pair's odd mode
    double   z0_even = 0.0, z0_odd = 0.0;   ///< pair; single: both = z0
    double   delay_even_ps_per_mm = 0.0, delay_odd_ps_per_mm = 0.0; ///< pair; single: both = delay_ps_per_mm
    std::optional<int> gap;                 ///< nm, the gap analysed (pair only)
    REFERENCE_LAYERS refs{ UNDEFINED_LAYER, UNDEFINED_LAYER };
    IMPEDANCE_MODEL  model = IMPEDANCE_MODEL::NONE;
};


/// Everything Analyse needs; also the cache key
struct IMPEDANCE_KEY
{
    PCB_LAYER_ID Layer = UNDEFINED_LAYER;
    int          Width = 0;                 ///< nm
    int          Gap = 0;                   ///< nm; 0 = single trace
    PCB_LAYER_ID TopRef = UNDEFINED_LAYER, BottomRef = UNDEFINED_LAYER;

    auto operator<=>( const IMPEDANCE_KEY& ) const = default;
};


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

    // Thread-safe (they read only the snapshot taken at construction):

    LINE_IMPEDANCE     Analyse( PCB_LAYER_ID aLayer, int aWidth, std::optional<int> aGap,
                                const REFERENCE_LAYERS& aRefs ) const;
    LINE_IMPEDANCE     Analyse( const IMPEDANCE_KEY& aKey ) const;

    /// nm: the width giving aTarget (Z0, or Zdiff at aGap for a pair)
    std::optional<int> SolveWidth( PCB_LAYER_ID aLayer, std::optional<int> aGap, const REFERENCE_LAYERS& aRefs,
                                   double aTarget ) const;

    /// nm: the gap giving a pair of width aWidth the differential impedance aTargetZdiff
    std::optional<int> SolveGap( PCB_LAYER_ID aLayer, int aWidth, const REFERENCE_LAYERS& aRefs,
                                 double aTargetZdiff ) const;

    // Caller's thread (they read the board and the project):

    /**
     * Edge-to-edge gap (nm, rounded to 1 µm) to the nearest coupled segment of the track's
     * diff-pair partner net on the same layer: parallel within 1°, overlapping in projection,
     * no further than max( 4 × width, 0.5 mm ).  Arcs couple only with concentric partner arcs.
     * Nothing when the track's net isn't half of a pair, or no partner segment qualifies.
     */
    std::optional<int> FindCoupledGap( const PCB_TRACK& aTrack ) const;

    /// Layer, width, coupled gap and the references from the track's netclass profile
    IMPEDANCE_KEY      TrackKey( const PCB_TRACK& aTrack ) const;

    LINE_IMPEDANCE     AnalyseTrack( const PCB_TRACK& aTrack ) const;

private:
    void init( const BOARD_STACKUP& aStackup );

    /// Item index range [first, last] in m_stackup.Items strictly between two copper layers
    bool itemsBetween( PCB_LAYER_ID aA, PCB_LAYER_ID aB, size_t& aFirst, size_t& aLast ) const;

    /// The core line for a trace on aLayer between aRefs (no width); nothing if not analysable
    std::optional<STACKUP_IMPEDANCE::IMPEDANCE_LINE> makeLine( PCB_LAYER_ID aLayer,
                                                               const REFERENCE_LAYERS& aRefs ) const;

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
