/*
 * KiRouter - a push-and-(sometimes-)shove PCB router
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
 * kicad-custom feature 7: the any-angle walkaround.  A taut string from the line's start to its
 * end: find the first piece that collides, insert the hit obstacle's pins on this side, pull
 * the string tight, repeat.  Same contract as WALKAROUND: two sides, the shorter finished one
 * wins, STUCK gives a prefix that does not collide.
 */

#ifndef PNS_ANY_ANGLE_WALKAROUND_H
#define PNS_ANY_ANGLE_WALKAROUND_H

#include <optional>

#include "pns_algo_base.h"
#include "pns_line.h"

namespace PNS
{

class NODE;
class TIME_LIMIT;

class ANY_ANGLE_WALKAROUND : public ALGO_BASE
{
public:
    /// The dir given to every inserted pin (see ANY_ANGLE::PIN).
    enum class SIDE
    {
        NEG = -1,
        POS = +1
    };

    enum class STATUS
    {
        DONE,
        STUCK
    };

    struct RESULT
    {
        STATUS status = STATUS::STUCK;
        SIDE   side = SIDE::POS;
        LINE   line;
    };

    ANY_ANGLE_WALKAROUND( NODE* aWorld, ROUTER* aRouter );

    /// Pin insertions allowed per side (default 256).
    void SetIterationLimit( int aInsertions ) { m_iterationLimit = aInsertions; }

    /// Wall-clock limit for a whole Route() (default m_PNSProcessClusterTimeout).
    void SetTimeLimit( int aMilliseconds ) { m_timeLimit = aMilliseconds; }

    /// nullopt: the shorter finished side, ties to POS.
    void SetPreferredSide( std::optional<SIDE> aSide ) { m_preferredSide = aSide; }

    /**
     * Route aInitialPath (start and end points, with net, width, layer and an optional via at
     * the end) round the obstacles.
     */
    RESULT Route( const LINE& aInitialPath );

    /// Route on one side only.
    RESULT RouteSide( const LINE& aInitialPath, SIDE aSide );

private:
    RESULT routeSide( const LINE& aInitialPath, SIDE aSide, const TIME_LIMIT& aLimit );

    NODE*               m_world;
    int                 m_iterationLimit;
    int                 m_timeLimit;
    std::optional<SIDE> m_preferredSide;
};

} // namespace PNS

#endif // PNS_ANY_ANGLE_WALKAROUND_H
