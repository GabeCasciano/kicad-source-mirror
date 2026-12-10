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
 * @file pdn_field.h
 * kicad-custom PDN IR drop: the solved field of one net (mesh, node volts, |J| per triangle),
 * per copper layer.  Immutable once built; shared between the runner and the UI.
 */

#ifndef PDN_FIELD_H
#define PDN_FIELD_H

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

#include <layer_ids.h>
#include <math/vector2d.h>

#include <pdn/pdn_mesher.h>


enum class PDN_QUANTITY
{
    DROP,              ///< |nominal - V|, V
    CURRENT_DENSITY    ///< |J|, A/mm^2
};


/// An RGB + alpha image in wxImage layout (rows top to bottom, board y down)
struct PDN_RASTER
{
    int                  m_W = 0;
    int                  m_H = 0;
    VECTOR2D             m_OriginMm;      ///< board position of the top-left pixel's corner
    double               m_MmPerPx = 0.0;
    std::vector<uint8_t> m_Rgb;
    std::vector<uint8_t> m_Alpha;         ///< 0 off copper and on unpowered copper
};


/// Viridis, aT clamped to 0..1
std::array<uint8_t, 3> PdnColormap( double aT );


struct PDN_FIELD
{
    struct LAYER
    {
        PCB_LAYER_ID        m_Layer = UNDEFINED_LAYER;
        PDN_MESH            m_Mesh;
        std::vector<double> m_NodeVolts;   ///< per mesh node, V; NaN on unpowered copper
        std::vector<double> m_TriJ;        ///< per triangle, |J| in A/mm^2; NaN on unpowered copper
    };

    std::vector<LAYER> m_Layers;
    double             m_NominalVolts = 0.0;   ///< the highest source voltage (0 for a return net)

    /// When above 0, the |J| colour scale ends here (the averaged peak the summary reports):
    /// single triangles at pad and copper corners are singular and would wash out the map
    double             m_JScaleMax = 0.0;

    /// Barycentric V at aMm on aLayer; nullopt off copper or on unpowered copper
    std::optional<double> VoltsAt( PCB_LAYER_ID aLayer, const VECTOR2D& aMm ) const;

    /// |J| (A/mm^2) of the triangle under aMm; nullopt off copper or on unpowered copper
    std::optional<double> CurrentDensityAt( PCB_LAYER_ID aLayer, const VECTOR2D& aMm ) const;

    /// Lowest and highest value over all layers (0, 0 when nothing is powered)
    std::pair<double, double> Range( PDN_QUANTITY aQuantity ) const;

    /// The layer mapped through Range() and PdnColormap(), its longer side aMaxPixels wide
    PDN_RASTER Rasterise( PCB_LAYER_ID aLayer, PDN_QUANTITY aQuantity, int aMaxPixels ) const;

private:
    struct GRID;

    const LAYER* layer( PCB_LAYER_ID aLayer, const GRID** aGrid ) const;
    int          triangleAt( const LAYER& aLayer, const GRID& aGrid, const VECTOR2D& aMm, double aBary[3] ) const;

    mutable std::mutex                                     m_gridMutex;
    mutable std::map<PCB_LAYER_ID, std::shared_ptr<GRID>>  m_grids;   ///< built on first probe
};

#endif // PDN_FIELD_H
