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
 * @file pdn_test_utils.h
 * kicad-custom PDN IR drop: synthetic geometry, problems and boards shared by the Pdn* suites.
 */

#ifndef PDN_TEST_UTILS_H
#define PDN_TEST_UTILS_H

#include <geometry/shape_poly_set.h>
#include <math/vector2d.h>

#include <pdn/pdn_problem.h>


namespace PDN_TEST
{

/// Copper sheet resistance at 35 um and rho = 1.72e-8 ohm m: 0.491429 mohm per square.
constexpr double RHO = 1.72e-8;
constexpr double T35 = 0.035;   ///< mm

/// Axis-aligned rectangle, corners in mm.
SHAPE_POLY_SET Rect( double aX0, double aY0, double aX1, double aY1 );

/// Regular polygon of aSegments sides inscribed in the circle (centre and radius in mm).
SHAPE_POLY_SET Disc( const VECTOR2D& aCentreMm, double aRadiusMm, int aSegments = 720 );

/// Disc of aOuterMm with a hole of aInnerMm (both inscribed aSegments-gons).
SHAPE_POLY_SET Ring( const VECTOR2D& aCentreMm, double aInnerMm, double aOuterMm, int aSegments = 720 );

/// F.Cu strip 52 x 10 mm, t = 35 um; anchor 0 = [0,1] x [0,10], anchor 1 = [51,52] x [0,10].
PDN_LAYER_GEOMETRY StripLayer();

} // namespace PDN_TEST

#endif // PDN_TEST_UTILS_H
