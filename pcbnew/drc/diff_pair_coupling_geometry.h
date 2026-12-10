/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers.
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

#ifndef DRC_DIFF_PAIR_COUPLING_GEOMETRY_H
#define DRC_DIFF_PAIR_COUPLING_GEOMETRY_H

class PCB_ARC;
class SEG;
class SHAPE_ARC;

/**
 * The parts of segments @a p and @a n that face each other: @a p clipped to the projection of
 * @a n onto its line, and the matching part of @a n (pClip.A faces nClip.A).  False when the
 * projections don't overlap.  Parallelism is not checked.
 */
bool DiffPairCommonParallelProjection( SEG p, SEG n, SEG& pClip, SEG& nClip );

/// As above for arcs of similar radius and centre; false when they don't overlap
bool DiffPairCommonParallelProjection( const PCB_ARC& p, const PCB_ARC& n, SHAPE_ARC& pClip, SHAPE_ARC& nClip );

#endif // DRC_DIFF_PAIR_COUPLING_GEOMETRY_H
