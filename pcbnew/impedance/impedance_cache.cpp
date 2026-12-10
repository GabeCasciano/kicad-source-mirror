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

#include <impedance/impedance_cache.h>

#include <thread_pool.h>


IMPEDANCE_CACHE::~IMPEDANCE_CACHE()
{
    WaitIdle();
}


void IMPEDANCE_CACHE::Reset( COMPUTE aCompute, const wxString& aFingerprint )
{
    std::lock_guard<std::mutex> lock( m_mutex );

    ++m_generation;
    m_results.clear();
    m_pending.clear();
    m_compute = aCompute ? std::make_shared<const COMPUTE>( std::move( aCompute ) ) : nullptr;
    m_fingerprint = aFingerprint;
}


const wxString& IMPEDANCE_CACHE::GetFingerprint() const
{
    return m_fingerprint;
}


std::optional<LINE_IMPEDANCE> IMPEDANCE_CACHE::Get( const IMPEDANCE_KEY& aKey )
{
    std::shared_ptr<const COMPUTE> compute;
    uint64_t                       generation = 0;

    {
        std::lock_guard<std::mutex> lock( m_mutex );

        if( auto it = m_results.find( aKey ); it != m_results.end() )
            return it->second;

        if( !m_compute || m_pending.count( aKey ) )
            return std::nullopt;

        m_pending.insert( aKey );
        ++m_inFlight;
        compute = m_compute;
        generation = m_generation;
    }

    GetKiCadThreadPool().detach_task(
            [this, compute, generation, aKey]()
            {
                LINE_IMPEDANCE result;

                try
                {
                    result = ( *compute )( aKey );
                }
                catch( ... )
                {
                    result = LINE_IMPEDANCE();
                }

                std::function<void()> ready;

                {
                    std::lock_guard<std::mutex> lock( m_mutex );

                    if( generation == m_generation )
                    {
                        m_results[aKey] = std::move( result );
                        m_pending.erase( aKey );
                        ready = m_ready;
                    }
                }

                if( ready )
                    ready();

                // Notify under the lock: once it is released this task touches nothing of the
                // cache, which WaitIdle() (the destructor) may then destroy
                std::lock_guard<std::mutex> lock( m_mutex );
                --m_inFlight;
                m_idle.notify_all();
            } );

    return std::nullopt;
}


LINE_IMPEDANCE IMPEDANCE_CACHE::GetBlocking( const IMPEDANCE_KEY& aKey )
{
    std::shared_ptr<const COMPUTE> compute;
    uint64_t                       generation = 0;

    {
        std::lock_guard<std::mutex> lock( m_mutex );

        if( auto it = m_results.find( aKey ); it != m_results.end() )
            return it->second;

        compute = m_compute;
        generation = m_generation;
    }

    if( !compute )
        return LINE_IMPEDANCE();

    LINE_IMPEDANCE result = ( *compute )( aKey );

    std::lock_guard<std::mutex> lock( m_mutex );

    if( generation == m_generation )
        m_results[aKey] = result;

    return result;
}


void IMPEDANCE_CACHE::SetReadyCallback( std::function<void()> aCallback )
{
    std::lock_guard<std::mutex> lock( m_mutex );
    m_ready = std::move( aCallback );
}


void IMPEDANCE_CACHE::WaitIdle()
{
    std::unique_lock<std::mutex> lock( m_mutex );
    m_idle.wait( lock, [this]() { return m_inFlight == 0; } );
}
