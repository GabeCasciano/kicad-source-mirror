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

#ifndef PCBNEW_IMPEDANCE_IMPEDANCE_CACHE_H
#define PCBNEW_IMPEDANCE_IMPEDANCE_CACHE_H

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>

#include <impedance/board_impedance.h>


/**
 * kicad-custom impedance profiles: analysis results by key, computed on KiCad's thread pool.
 *
 * The panel's selection bars and the routing meter ask with Get(), which never blocks: a miss
 * schedules the analysis and returns nothing, and the ready callback fires once the result is
 * stored.  Reset() starts a new generation (new stackup or profiles): results still in flight
 * for the old one are dropped.
 */
class IMPEDANCE_CACHE
{
public:
    using COMPUTE = std::function<LINE_IMPEDANCE( const IMPEDANCE_KEY& )>;

    IMPEDANCE_CACHE() = default;
    ~IMPEDANCE_CACHE();     ///< WaitIdle()

    IMPEDANCE_CACHE( const IMPEDANCE_CACHE& ) = delete;
    IMPEDANCE_CACHE& operator=( const IMPEDANCE_CACHE& ) = delete;

    /// New generation: the stored results are cleared and in-flight ones will be dropped
    void Reset( COMPUTE aCompute, const wxString& aFingerprint );

    /// Of the current generation (caller's thread only)
    const wxString& GetFingerprint() const;

    /// Non-blocking: the stored result, or nothing (the analysis is then scheduled)
    std::optional<LINE_IMPEDANCE> Get( const IMPEDANCE_KEY& aKey );

    /// The stored result, else computed on the caller's thread (and stored)
    LINE_IMPEDANCE GetBlocking( const IMPEDANCE_KEY& aKey );

    /// Called on a worker thread after each stored result (keep it short; post to the UI)
    void SetReadyCallback( std::function<void()> aCallback );

    /// Wait until no analysis is in flight (ready callbacks included)
    void WaitIdle();

private:
    std::mutex                               m_mutex;
    std::condition_variable                  m_idle;
    std::shared_ptr<const COMPUTE>           m_compute;
    wxString                                 m_fingerprint;
    uint64_t                                 m_generation = 0;
    std::map<IMPEDANCE_KEY, LINE_IMPEDANCE>  m_results;
    std::set<IMPEDANCE_KEY>                  m_pending;
    int                                      m_inFlight = 0;
    std::function<void()>                    m_ready;
};

#endif // PCBNEW_IMPEDANCE_IMPEDANCE_CACHE_H
