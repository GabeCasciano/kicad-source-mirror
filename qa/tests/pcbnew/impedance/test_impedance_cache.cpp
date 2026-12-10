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
 * @file test_impedance_cache.cpp
 * kicad-custom impedance profiles: the asynchronous result cache.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <atomic>
#include <future>

#include <impedance/impedance_cache.h>


namespace
{

IMPEDANCE_KEY key( int aWidth )
{
    IMPEDANCE_KEY k;
    k.Layer = F_Cu;
    k.Width = aWidth;
    k.BottomRef = In1_Cu;
    return k;
}


LINE_IMPEDANCE result( double aZ0 )
{
    LINE_IMPEDANCE r;
    r.valid = true;
    r.z0 = aZ0;
    return r;
}

} // namespace


BOOST_AUTO_TEST_SUITE( ImpedanceCache )


BOOST_AUTO_TEST_CASE( CachesByKey )
{
    std::atomic<int> calls = 0;
    IMPEDANCE_CACHE  cache;

    cache.Reset(
            [&]( const IMPEDANCE_KEY& aKey )
            {
                ++calls;
                return result( aKey.Width / 1000.0 );
            },
            wxS( "f1" ) );

    BOOST_CHECK_EQUAL( cache.GetFingerprint(), wxString( wxS( "f1" ) ) );
    BOOST_CHECK( !cache.Get( key( 150000 ) ).has_value() );

    cache.WaitIdle();

    std::optional<LINE_IMPEDANCE> r = cache.Get( key( 150000 ) );
    BOOST_REQUIRE( r.has_value() );
    BOOST_CHECK_CLOSE( r->z0, 150.0, 1e-9 );
    BOOST_CHECK_EQUAL( calls.load(), 1 );

    BOOST_CHECK( cache.Get( key( 150000 ) ).has_value() );
    cache.WaitIdle();
    BOOST_CHECK_EQUAL( calls.load(), 1 );

    // Blocking lookups use the stored value too
    BOOST_CHECK_CLOSE( cache.GetBlocking( key( 150000 ) ).z0, 150.0, 1e-9 );
    BOOST_CHECK_EQUAL( calls.load(), 1 );
    BOOST_CHECK_CLOSE( cache.GetBlocking( key( 120000 ) ).z0, 120.0, 1e-9 );
    BOOST_CHECK_EQUAL( calls.load(), 2 );
}


BOOST_AUTO_TEST_CASE( DistinctKeys )
{
    std::atomic<int> calls = 0;
    IMPEDANCE_CACHE  cache;

    cache.Reset(
            [&]( const IMPEDANCE_KEY& aKey )
            {
                ++calls;
                return result( aKey.Width / 1000.0 );
            },
            wxS( "f1" ) );

    cache.Get( key( 150000 ) );
    cache.Get( key( 160000 ) );
    cache.Get( key( 150000 ) );     // already in flight: not scheduled twice
    cache.WaitIdle();

    BOOST_CHECK_EQUAL( calls.load(), 2 );
    BOOST_CHECK_CLOSE( cache.Get( key( 160000 ) )->z0, 160.0, 1e-9 );
}


BOOST_AUTO_TEST_CASE( ResetDropsStale )
{
    std::promise<void>       release;
    std::shared_future<void> released = release.get_future().share();
    std::atomic<int>         oldCalls = 0, newCalls = 0;
    IMPEDANCE_CACHE          cache;

    cache.Reset(
            [&, released]( const IMPEDANCE_KEY& )
            {
                ++oldCalls;
                released.wait();
                return result( 1.0 );
            },
            wxS( "f1" ) );

    BOOST_CHECK( !cache.Get( key( 150000 ) ).has_value() );

    cache.Reset(
            [&]( const IMPEDANCE_KEY& )
            {
                ++newCalls;
                return result( 2.0 );
            },
            wxS( "f2" ) );

    release.set_value();
    cache.WaitIdle();

    // The old generation's result was dropped: the lookup schedules the new compute
    BOOST_CHECK_EQUAL( cache.GetFingerprint(), wxString( wxS( "f2" ) ) );
    BOOST_CHECK( !cache.Get( key( 150000 ) ).has_value() );
    cache.WaitIdle();

    std::optional<LINE_IMPEDANCE> r = cache.Get( key( 150000 ) );
    BOOST_REQUIRE( r.has_value() );
    BOOST_CHECK_CLOSE( r->z0, 2.0, 1e-9 );
    BOOST_CHECK_EQUAL( oldCalls.load(), 1 );
    BOOST_CHECK_EQUAL( newCalls.load(), 1 );
}


BOOST_AUTO_TEST_CASE( ReadyCallbackFires )
{
    std::atomic<int> ready = 0;
    IMPEDANCE_CACHE  cache;

    cache.Reset( []( const IMPEDANCE_KEY& aKey ) { return result( aKey.Width / 1000.0 ); }, wxS( "f1" ) );
    cache.SetReadyCallback( [&]() { ++ready; } );

    cache.Get( key( 150000 ) );
    cache.WaitIdle();

    BOOST_CHECK_GE( ready.load(), 1 );
}


BOOST_AUTO_TEST_CASE( NoComputeNoResult )
{
    IMPEDANCE_CACHE cache;

    BOOST_CHECK( !cache.Get( key( 150000 ) ).has_value() );
    cache.WaitIdle();
    BOOST_CHECK( !cache.Get( key( 150000 ) ).has_value() );
    BOOST_CHECK( !cache.GetBlocking( key( 150000 ) ).valid );
}


BOOST_AUTO_TEST_SUITE_END()
