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

#include "si_test_sim.h"

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <cmath>
#include <limits>

#include <reporter.h>
#include <sim/ngspice.h>
#include <si/si_models.h>
#include <si/si_netlist_writer.h>


namespace
{

/// Collects ngspice's output so a failed run can be shown
class SI_TEST_REPORTER : public REPORTER
{
public:
    REPORTER& Report( const wxString& aText, SEVERITY aSeverity = RPT_SEVERITY_UNDEFINED ) override
    {
        m_text << aText << wxT( "\n" );
        return *this;
    }

    bool HasMessage() const override { return !m_text.IsEmpty(); }

    wxString m_text;
};

} // namespace


const std::vector<double>& SI_TEST_WAVES::Wave( const std::string& aNode ) const
{
    auto it = v.find( aNode );
    BOOST_REQUIRE_MESSAGE( it != v.end(), "no wave for node " << aNode );
    return it->second;
}


double SI_TEST_WAVES::At( const std::string& aNode, double aT ) const
{
    const std::vector<double>& w = Wave( aNode );

    if( aT <= t.front() )
        return w.front();

    for( size_t i = 1; i < t.size(); ++i )
    {
        if( t[i] >= aT )
        {
            double f = ( t[i] > t[i - 1] ) ? ( aT - t[i - 1] ) / ( t[i] - t[i - 1] ) : 1.0;
            return w[i - 1] + f * ( w[i] - w[i - 1] );
        }
    }

    return w.back();
}


double SI_TEST_WAVES::Max( const std::string& aNode, double aT0, double aT1 ) const
{
    const std::vector<double>& w = Wave( aNode );
    double                     m = -std::numeric_limits<double>::infinity();

    for( size_t i = 0; i < t.size(); ++i )
    {
        if( t[i] >= aT0 && t[i] <= aT1 )
            m = std::max( m, w[i] );
    }

    return m;
}


double SI_TEST_WAVES::Min( const std::string& aNode, double aT0, double aT1 ) const
{
    const std::vector<double>& w = Wave( aNode );
    double                     m = std::numeric_limits<double>::infinity();

    for( size_t i = 0; i < t.size(); ++i )
    {
        if( t[i] >= aT0 && t[i] <= aT1 )
            m = std::min( m, w[i] );
    }

    return m;
}


double SI_TEST_WAVES::FirstCrossing( const std::string& aNode, double aLevel ) const
{
    const std::vector<double>& w = Wave( aNode );

    for( size_t i = 1; i < t.size(); ++i )
    {
        double a = w[i - 1] - aLevel;
        double b = w[i] - aLevel;

        if( a == 0.0 )
            return t[i - 1];

        if( ( a < 0 ) != ( b < 0 ) )
            return t[i - 1] + ( t[i] - t[i - 1] ) * a / ( a - b );
    }

    return std::numeric_limits<double>::quiet_NaN();
}


SI_TEST_WAVES SiTestSimulateText( const std::string& aNetlist, const std::vector<std::string>& aNodes )
{
    static SI_TEST_REPORTER reporter;     // outlives every run (the simulator is a singleton)

    std::shared_ptr<NGSPICE> ngspice =
            std::dynamic_pointer_cast<NGSPICE>( SIMULATOR::CreateInstance( "ngspice" ) );
    BOOST_REQUIRE( ngspice );

    reporter.m_text.Clear();
    ngspice->SetReporter( &reporter );
    ngspice->Clean();

    BOOST_REQUIRE_MESSAGE( ngspice->LoadNetlist( aNetlist ), "netlist rejected:\n" << aNetlist );

    if( ngspice->Run() )
    {
        do
        {
            wxMilliSleep( 20 );
        } while( ngspice->IsRunning() );
    }

    SI_TEST_WAVES waves;
    waves.t = ngspice->GetRealVector( "time" );
    BOOST_REQUIRE_MESSAGE( !waves.t.empty(), "no time vector; ngspice said:\n" << reporter.m_text );

    for( const std::string& node : aNodes )
    {
        std::vector<double> w = ngspice->GetRealVector( "v(" + node + ")" );
        BOOST_REQUIRE_MESSAGE( w.size() == waves.t.size(), "no vector v(" << node << ")" );
        waves.v[node] = std::move( w );
    }

    return waves;
}


SI_TEST_WAVES SiTestSimulate( const SI_CIRCUIT& aCircuit )
{
    std::vector<std::string> nodes;

    for( int probe : aCircuit.probes )
        nodes.push_back( aCircuit.NodeName( probe ) );

    return SiTestSimulateText( SiWriteNetlist( aCircuit ), nodes );
}


SI_CIRCUIT SiTestLineCircuit( double aRs, double aRl, double aLengthM, double aZ0, double aTdPerM )
{
    SI_CIRCUIT c;
    c.title = "SI test line";

    int src = c.AddNode( "src" );
    int load = c.AddNode( "load" );

    c.sources.push_back( { src, 0.0, 1.0, 0.0, 100e-12, aRs, "driver" } );
    c.lines.push_back( { src, load, SiRlgc( { aZ0, aTdPerM } ), aLengthM, "line" } );
    c.lumped.push_back( { SI_LUMPED::KIND::R, load, 0, aRl, "load" } );
    c.probes = { src, load };
    c.tStep = 5e-12;
    c.tStop = 8e-9;
    return c;
}
