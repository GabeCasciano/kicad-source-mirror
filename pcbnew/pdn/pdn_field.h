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

#include <vector>

#include <layer_ids.h>

#include <pdn/pdn_mesher.h>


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
};

#endif // PDN_FIELD_H
