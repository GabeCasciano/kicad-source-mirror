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

/**
 * kicad-custom SI reflection analysis: Z0 and delay of the lines a net is made of.
 */

#ifndef PCBNEW_SI_SI_LINE_PARAMS_H
#define PCBNEW_SI_SI_LINE_PARAMS_H

#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <tuple>

#include <wx/string.h>

#include <layer_ids.h>
#include <si/si_models.h>

class BOARD;
class BOARD_IMPEDANCE;


/// Where the circuit builder gets each line's model from
class SI_LINE_PARAMS_SOURCE
{
public:
    virtual ~SI_LINE_PARAMS_SOURCE() = default;

    /// A trace of width aWidth (nm) on aLayer; nothing (and *aError says why) if it can't be modelled
    virtual std::optional<SI_LINE_MODEL> Single( PCB_LAYER_ID aLayer, int aWidth, wxString* aError ) const = 0;

    /// An edge-coupled pair of such traces aGap (nm) apart, edge to edge
    virtual std::optional<SI_PAIR_MODEL> Coupled( PCB_LAYER_ID aLayer, int aWidth, int aGap,
                                                  wxString* aError ) const = 0;
};


/**
 * Feature 2's stackup impedance calculator (BOARD_IMPEDANCE, the adjacent copper layers as
 * references) plus, with copper loss, the DC resistance of the trace (the layer's copper
 * thickness from the stackup, 35 µm when it has none).  Results are memoised per
 * (layer, width, gap); the calls are thread-safe.
 */
class SI_STACKUP_LINE_PARAMS : public SI_LINE_PARAMS_SOURCE
{
public:
    SI_STACKUP_LINE_PARAMS( const BOARD& aBoard, bool aCopperLoss );
    ~SI_STACKUP_LINE_PARAMS() override;

    std::optional<SI_LINE_MODEL> Single( PCB_LAYER_ID aLayer, int aWidth, wxString* aError ) const override;
    std::optional<SI_PAIR_MODEL> Coupled( PCB_LAYER_ID aLayer, int aWidth, int aGap,
                                          wxString* aError ) const override;

private:
    struct RESULT
    {
        bool          ok = false;
        SI_PAIR_MODEL model;     ///< single traces: even == odd
        wxString      error;
    };

    const RESULT& analyse( PCB_LAYER_ID aLayer, int aWidth, int aGap ) const;

    std::unique_ptr<BOARD_IMPEDANCE> m_impedance;
    std::map<PCB_LAYER_ID, int>      m_copperThickness;   ///< nm
    bool                             m_copperLoss;

    mutable std::mutex                                           m_mutex;
    mutable std::map<std::tuple<PCB_LAYER_ID, int, int>, RESULT> m_cache;
};


/// Fixed models for exact (layer, width[, gap]) keys; for tests
class SI_FIXED_LINE_PARAMS : public SI_LINE_PARAMS_SOURCE
{
public:
    void Set( PCB_LAYER_ID aLayer, int aWidth, const SI_LINE_MODEL& aModel );
    void SetPair( PCB_LAYER_ID aLayer, int aWidth, int aGap, const SI_PAIR_MODEL& aModel );

    std::optional<SI_LINE_MODEL> Single( PCB_LAYER_ID aLayer, int aWidth, wxString* aError ) const override;
    std::optional<SI_PAIR_MODEL> Coupled( PCB_LAYER_ID aLayer, int aWidth, int aGap,
                                          wxString* aError ) const override;

private:
    std::map<std::pair<PCB_LAYER_ID, int>, SI_LINE_MODEL>            m_single;
    std::map<std::tuple<PCB_LAYER_ID, int, int>, SI_PAIR_MODEL>      m_pairs;
};

#endif // PCBNEW_SI_SI_LINE_PARAMS_H
