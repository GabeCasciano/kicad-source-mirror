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
 * @file pdn_problem.h
 * kicad-custom PDN IR drop: the plain data an analysis is solved from.  Geometry is in board
 * internal units; nothing here refers to a BOARD, so the mesher and solver run on any thread.
 */

#ifndef PDN_PROBLEM_H
#define PDN_PROBLEM_H

#include <optional>
#include <vector>

#include <wx/string.h>

#include <geometry/shape_poly_set.h>
#include <kiid.h>
#include <layer_ids.h>
#include <math/vector2d.h>


/// An equipotential area (a pad, a via landing): every mesh node inside it is one unknown.
/// Ids are unique across the whole problem (all layers).
struct PDN_ANCHOR
{
    int            m_Id = -1;
    SHAPE_POLY_SET m_Shape;     ///< IU
};


/// One copper layer of the net.
struct PDN_LAYER_GEOMETRY
{
    PCB_LAYER_ID            m_Layer = UNDEFINED_LAYER;
    double                  m_ThicknessMm = 0.035;
    SHAPE_POLY_SET          m_Copper;       ///< IU, unfractured (outlines with holes)
    std::vector<PDN_ANCHOR> m_Anchors;
};


/// A plated barrel (via or PTH span) between two anchors.
struct PDN_BARREL
{
    int      m_AnchorA = -1;
    int      m_AnchorB = -1;
    double   m_ConductanceS = 0.0;
    KIID     m_Item = niluuid;
    VECTOR2I m_Pos;
};


/// Anchors tied together: one pad, all its copper layers.
struct PDN_TERMINAL
{
    std::vector<int> m_Anchors;
    wxString         m_Pad;
};


struct PDN_SOURCE
{
    wxString                  m_Label;
    KIID                      m_Item = niluuid;
    double                    m_Volts = 0.0;
    std::vector<PDN_TERMINAL> m_Terminals;
};


struct PDN_SINK
{
    wxString                  m_Label;
    KIID                      m_Item = niluuid;
    double                    m_Amps = 0.0;    ///< drawn from the net; < 0 = injected (return net)
    std::optional<double>     m_MinVolts;
    std::vector<PDN_TERMINAL> m_Terminals;     ///< each takes m_Amps / count
};


struct PDN_PROBLEM
{
    wxString                        m_Net;
    double                          m_ResistivityOhmM = 1.72e-8;
    std::vector<PDN_LAYER_GEOMETRY> m_Layers;
    std::vector<PDN_BARREL>         m_Barrels;
    std::vector<PDN_SOURCE>         m_Sources;
    std::vector<PDN_SINK>           m_Sinks;
};

#endif // PDN_PROBLEM_H
