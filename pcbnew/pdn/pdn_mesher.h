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
 * @file pdn_mesher.h
 * kicad-custom PDN IR drop: one copper layer to a constrained Delaunay mesh (Ruppert refinement),
 * with the anchors' outlines as constraints and each node tagged with the anchor it lies in.
 */

#ifndef PDN_MESHER_H
#define PDN_MESHER_H

#include <array>
#include <functional>
#include <utility>
#include <vector>

#include <wx/string.h>

#include <math/vector2d.h>

#include <pdn/pdn_problem.h>


struct PDN_MESH_OPTIONS
{
    double m_MaxEdgeMm = 0.5;           ///< boundary subdivision and area cap sqrt(3)/4 h^2
    double m_MinAngleDeg = 20.0;
    double m_AnchorEdgeFactor = 0.25;   ///< anchor outlines are subdivided to h * factor
    double m_MinEdgeMm = 0.001;         ///< refinement never splits below this
    size_t m_MaxSteiner = 3'000'000;
};


struct PDN_MESH
{
    std::vector<VECTOR2D>            m_Nodes;          ///< mm, board coordinates
    std::vector<std::array<int, 3>>  m_Tris;           ///< counter-clockwise (y up)
    std::vector<int>                 m_NodeAnchor;     ///< anchor id or -1
    std::vector<std::pair<int, int>> m_AnchorLinks;    ///< anchors that share a node (overlap)
    bool                             m_Cancelled = false;
    bool                             m_FullyRefined = true;
    wxString                         m_Error;          ///< the mesher gave up (empty mesh)
};


PDN_MESH PdnMeshLayer( const PDN_LAYER_GEOMETRY& aLayer, const PDN_MESH_OPTIONS& aOptions,
                       const std::function<bool()>& aCancelled = {} );

#endif // PDN_MESHER_H
