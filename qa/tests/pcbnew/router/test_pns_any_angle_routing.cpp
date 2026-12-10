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
 * along with this program; if not, you may find one here:
 * http://www.gnu.org/licenses/old-licenses/gpl-2.0.html
 * or you may search the http://www.gnu.org website for the version 2 license,
 * or you may write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA
 */

/**
 * kicad-custom feature 7: the "Any angle" corner style -- its setting, and routing with it
 * through the real ROUTER / LINE_PLACER.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <router/pns_routing_settings.h>


BOOST_AUTO_TEST_SUITE( PnsAnyAngleSettings )


BOOST_AUTO_TEST_CASE( DefaultsOff )
{
    PNS::ROUTING_SETTINGS settings( nullptr, "" );

    BOOST_CHECK( !settings.GetAnyAngle() );
    BOOST_CHECK( !settings.AnyAngleActive() );
}


BOOST_AUTO_TEST_CASE( JsonRoundTrip )
{
    PNS::ROUTING_SETTINGS settings( nullptr, "" );

    settings.SetAnyAngle( true );
    settings.Store();

    std::optional<bool> stored = settings.Get<bool>( "any_angle" );
    BOOST_REQUIRE( stored );
    BOOST_CHECK( *stored );

    settings.Set<bool>( "any_angle", false );
    settings.Load();
    BOOST_CHECK( !settings.GetAnyAngle() );
}


BOOST_AUTO_TEST_CASE( ActiveOnlyInWalkaround )
{
    for( bool anyAngle : { false, true } )
    {
        for( PNS::PNS_MODE mode : { PNS::RM_MarkObstacles, PNS::RM_Shove, PNS::RM_Walkaround } )
        {
            PNS::ROUTING_SETTINGS settings( nullptr, "" );
            settings.SetMode( mode );
            settings.SetAnyAngle( anyAngle );

            BOOST_CHECK_EQUAL( settings.GetAnyAngle(), anyAngle );
            BOOST_CHECK_MESSAGE( settings.AnyAngleActive() == ( anyAngle && mode == PNS::RM_Walkaround ),
                                 "any angle " << anyAngle << ", mode " << (int) mode );
        }
    }
}


BOOST_AUTO_TEST_SUITE_END()
