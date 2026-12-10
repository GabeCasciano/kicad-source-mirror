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
 * kicad-custom SI reflection analysis: the nets simulated together — feature 4's chain of a net.
 */

#ifndef PCBNEW_SI_SI_CHAIN_H
#define PCBNEW_SI_SI_CHAIN_H

#include <si/si_setup.h>

class BOARD;


/**
 * The xSignals chain of @a aNetCode (BOARD::GetNetChains().ForNet): its member nets (end A
 * first) and its series parts.  A net with no chain (xSignals off, or no series part) → just
 * that net.
 */
SI_CHAIN SiChainForNet( const BOARD& aBoard, int aNetCode );

/// The chains of both nets of a pair: P's nets, then N's
SI_CHAIN SiChainForPair( const BOARD& aBoard, int aPNetCode, int aNNetCode );

#endif // PCBNEW_SI_SI_CHAIN_H
