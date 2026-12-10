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
 * @file pdn_solver.h
 * kicad-custom PDN IR drop: P1 finite elements on each layer's mesh (sheet conductance t/rho),
 * barrels as conductances between anchors, every anchor one equipotential unknown, sources as
 * fixed voltages and sinks as currents.  No Eigen in this header.
 */

#ifndef PDN_SOLVER_H
#define PDN_SOLVER_H

#include <functional>
#include <vector>

#include <wx/string.h>

#include <pdn/pdn_mesher.h>
#include <pdn/pdn_problem.h>


struct PDN_SOLVER_OPTIONS
{
    /// Above this many unknowns: conjugate gradients.  The direct factorisation cannot be
    /// cancelled part-way, so it is kept to systems it finishes in about a second.
    size_t m_DirectLimit = 250'000;
    double m_IterativeTolerance = 1e-10;   ///< relative residual of the iterative solve
};


struct PDN_SOLUTION
{
    bool                             m_Cancelled = false;
    std::vector<std::vector<double>> m_NodeVolts;          ///< [layer][node]; NaN on unpowered copper
    std::vector<std::vector<double>> m_TriJ;               ///< [layer][tri] |J| A/mm^2; NaN unpowered
    std::vector<double>              m_BarrelAmps;         ///< per PDN_BARREL, A to B
    std::vector<double>              m_SourceAmps;         ///< per PDN_SOURCE, delivered
    std::vector<std::vector<double>> m_SinkTerminalVolts;  ///< [sink][terminal]; NaN if unpowered
    std::vector<bool>                m_SinkConnected;
    double                           m_LossWatts = 0.0;
    double                           m_KclResidual = 0.0;
    size_t                           m_Unknowns = 0;
    std::vector<wxString>            m_Errors;
};


/// aMeshes is parallel to aProblem.m_Layers.
PDN_SOLUTION PdnSolve( const PDN_PROBLEM& aProblem, const std::vector<PDN_MESH>& aMeshes,
                       const PDN_SOLVER_OPTIONS& aOptions, const std::function<bool()>& aCancelled = {} );

#endif // PDN_SOLVER_H
