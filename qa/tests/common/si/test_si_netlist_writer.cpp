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
 * kicad-custom SI reflection analysis: circuit model and ngspice netlist writer.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <si/si_circuit.h>
#include <si/si_netlist_writer.h>

#include <sstream>


namespace
{

std::vector<std::string> lines( const std::string& aText )
{
    std::vector<std::string> out;
    std::istringstream       in( aText );

    for( std::string line; std::getline( in, line ); )
        out.push_back( line );

    return out;
}


bool hasLine( const std::string& aText, const std::string& aLine )
{
    for( const std::string& line : lines( aText ) )
    {
        if( line == aLine )
            return true;
    }

    return false;
}


size_t count( const std::string& aText, const std::string& aNeedle )
{
    size_t n = 0;

    for( size_t pos = aText.find( aNeedle ); pos != std::string::npos; pos = aText.find( aNeedle, pos + 1 ) )
        ++n;

    return n;
}


SI_CIRCUIT matchedLine()
{
    SI_CIRCUIT c;
    c.title = "matched line";

    int drv = c.AddNode( "drv" );
    int rcv = c.AddNode( "rcv" );

    c.sources.push_back( { drv, 0.0, 1.0, 0.0, 100e-12, 50.0, "driver" } );
    c.lines.push_back( { drv, rcv, SiRlgc( { 50.0, 6.6667e-9 } ), 0.15, "line" } );
    c.lumped.push_back( { SI_LUMPED::KIND::R, rcv, 0, 50.0, "load" } );
    c.probes = { drv, rcv };
    c.tStop = 8e-9;
    c.tStep = 5e-12;
    return c;
}

} // namespace


BOOST_AUTO_TEST_SUITE( SiNetlistWriter )


BOOST_AUTO_TEST_CASE( WritesTxlAndSource )
{
    std::string netlist = SiWriteNetlist( matchedLine() );
    BOOST_TEST_MESSAGE( netlist );

    BOOST_CHECK( hasLine( netlist, "* matched line" ) );
    BOOST_CHECK( hasLine( netlist, "Y1 drv 0 rcv 0 txl1 LEN=0.15" ) );
    BOOST_CHECK( hasLine( netlist, "V1 drv__v 0 PWL(0 0 1.25e-10 1)" ) );
    BOOST_CHECK( hasLine( netlist, "RS1 drv__v drv 50" ) );
    BOOST_CHECK( hasLine( netlist, "R1 rcv 0 50" ) );
    BOOST_CHECK( hasLine( netlist, "* line" ) );
    BOOST_CHECK( hasLine( netlist, ".tran 5e-12 8e-09" ) );
    BOOST_CHECK( hasLine( netlist, ".save v(drv) v(rcv)" ) );
    BOOST_CHECK_EQUAL( lines( netlist ).back(), ".end" );

    std::vector<std::string> probes = SiProbeVectors( matchedLine() );
    BOOST_CHECK( probes == std::vector<std::string>( { "v(drv)", "v(rcv)" } ) );
}


BOOST_AUTO_TEST_CASE( DelayedSourceHoldsLevel )
{
    SI_CIRCUIT c = matchedLine();
    c.sources[0].delay = 500e-12;
    c.sources[0].vFrom = 3.3;
    c.sources[0].vTo = 0.0;

    BOOST_CHECK( hasLine( SiWriteNetlist( c ), "V1 drv__v 0 PWL(0 3.3 5e-10 3.3 6.25e-10 0)" ) );
}


BOOST_AUTO_TEST_CASE( IdenticalLinesShareModel )
{
    SI_CIRCUIT c = matchedLine();
    int        far = c.AddNode( "far" );
    c.lines.push_back( { c.probes[1], far, c.lines[0].p, 0.05, "" } );

    std::string netlist = SiWriteNetlist( c );
    BOOST_CHECK_EQUAL( count( netlist, ".model txl" ), 1u );
    BOOST_CHECK( hasLine( netlist, "Y2 rcv 0 far 0 txl1 LEN=0.05" ) );
}


BOOST_AUTO_TEST_CASE( NodeNamesSanitisedAndUnique )
{
    SI_CIRCUIT c;
    int        a = c.AddNode( "U1-4" );
    int        b = c.AddNode( "U1/4" );
    int        d = c.AddNode( "x__y" );

    BOOST_CHECK_GT( a, 0 );
    BOOST_CHECK_EQUAL( c.NodeName( a ), "U1_4" );
    BOOST_CHECK_EQUAL( c.NodeName( b ), "U1_4_1" );
    BOOST_CHECK_EQUAL( c.NodeName( d ), "x_y" );
    BOOST_CHECK_EQUAL( c.NodeName( 0 ), "0" );
}


BOOST_AUTO_TEST_CASE( LumpShortLinesKeepsTotals )
{
    SI_CIRCUIT c;
    int        a = c.AddNode( "a" );
    int        b = c.AddNode( "b" );

    SI_RLGC p;
    p.l = 2e-7;
    p.c = 2.22222e-10;
    c.lines.push_back( { a, b, p, 1.2e-3, "short" } );

    SiLumpShortLines( c, 10e-12 );

    BOOST_CHECK( c.lines.empty() );

    int nL = 0, nC = 0, nR = 0;

    for( const SI_LUMPED& e : c.lumped )
    {
        if( e.kind == SI_LUMPED::KIND::L )
        {
            ++nL;
            BOOST_CHECK_CLOSE( e.value, 2.4e-10, 1e-3 );
        }
        else if( e.kind == SI_LUMPED::KIND::C )
        {
            ++nC;
            BOOST_CHECK_CLOSE( e.value, 1.33333e-13, 1e-3 );
            BOOST_CHECK_EQUAL( e.b, 0 );
        }
        else
        {
            ++nR;
        }
    }

    BOOST_CHECK_EQUAL( nL, 1 );
    BOOST_CHECK_EQUAL( nC, 2 );
    BOOST_CHECK_EQUAL( nR, 0 );
}


BOOST_AUTO_TEST_CASE( LumpShortLossyLineAddsSeriesR )
{
    SI_CIRCUIT c;
    int        a = c.AddNode( "a" );
    int        b = c.AddNode( "b" );

    SI_RLGC p;
    p.r = 10.0;
    p.l = 2e-7;
    p.c = 2.22222e-10;
    c.lines.push_back( { a, b, p, 1.2e-3, "" } );

    SiLumpShortLines( c, 10e-12 );

    int nR = 0;

    for( const SI_LUMPED& e : c.lumped )
    {
        if( e.kind == SI_LUMPED::KIND::R )
        {
            ++nR;
            BOOST_CHECK_CLOSE( e.value, 0.012, 1e-6 );
        }
    }

    BOOST_CHECK_EQUAL( nR, 1 );
}


BOOST_AUTO_TEST_CASE( LongLinesStayLines )
{
    SI_CIRCUIT c = matchedLine();
    SiLumpShortLines( c, 10e-12 );
    BOOST_CHECK_EQUAL( c.lines.size(), 1u );
}


BOOST_AUTO_TEST_CASE( CoupledAndSubckt )
{
    SI_CIRCUIT c;
    int        a1 = c.AddNode( "a1" ), a2 = c.AddNode( "a2" ), b1 = c.AddNode( "b1" ), b2 = c.AddNode( "b2" );

    SI_MAXWELL m;
    m.self = { 1.0, 3.06e-7, 0.0, 1.12222e-10 };
    m.mutual = { 0.0, 5.4e-8, 0.0, -1.22222e-11 };
    c.coupled.push_back( { a1, a2, b1, b2, m, 0.1, "pair" } );
    c.subckts.push_back( { "drvmodel", ".SUBCKT drvmodel GND PIN\nR1 GND PIN 1\n.ENDS", { 0, a1 }, "" } );
    c.subckts.push_back( { "drvmodel", ".SUBCKT drvmodel GND PIN\nR1 GND PIN 1\n.ENDS", { 0, a2 }, "" } );

    std::string netlist = SiWriteNetlist( c );
    BOOST_TEST_MESSAGE( netlist );

    // ngspice 44's CPL corrupts its memory over repeated runs: a symmetric pair is written as its
    // even and odd modes, two TXL lines behind ideal mode transformers at each end
    BOOST_CHECK( netlist.find( "cpl" ) == std::string::npos );
    BOOST_CHECK( hasLine( netlist, ".model txl1 txl R=1 L=3.6e-07 G=0 C=9.99998e-11 length=1" ) );
    BOOST_CHECK( hasLine( netlist, ".model txl2 txl R=1 L=2.52e-07 G=0 C=1.244442e-10 length=1" ) );
    BOOST_CHECK( hasLine( netlist, "Ycp1e cp1__ne 0 cp1__fe 0 txl1 LEN=0.1" ) );
    BOOST_CHECK( hasLine( netlist, "Ycp1o cp1__no 0 cp1__fo 0 txl2 LEN=0.1" ) );

    // Near end: modal voltages from a1, a2; a1 and a2 draw the sum and difference of the modal currents
    BOOST_CHECK( hasLine( netlist, "Ecp1ne1 cp1__ne1 cp1__nex a1 0 0.5" ) );
    BOOST_CHECK( hasLine( netlist, "Ecp1ne2 cp1__nex 0 a2 0 0.5" ) );
    BOOST_CHECK( hasLine( netlist, "Ecp1no2 cp1__nox 0 a2 0 -0.5" ) );
    BOOST_CHECK( hasLine( netlist, "Vcp1ne cp1__ne1 cp1__ne 0" ) );
    BOOST_CHECK( hasLine( netlist, "Fcp1n1e a1 0 Vcp1ne 1" ) );
    BOOST_CHECK( hasLine( netlist, "Fcp1n2o a2 0 Vcp1no -1" ) );

    // Far end likewise, from b1 and b2
    BOOST_CHECK( hasLine( netlist, "Ecp1fo1 cp1__fo1 cp1__fox b1 0 0.5" ) );
    BOOST_CHECK( hasLine( netlist, "Fcp1f2o b2 0 Vcp1fo -1" ) );
    BOOST_CHECK_EQUAL( count( netlist, ".SUBCKT drvmodel" ), 1u );
    BOOST_CHECK( hasLine( netlist, "X1 0 a1 drvmodel" ) );
    BOOST_CHECK( hasLine( netlist, "X2 0 a2 drvmodel" ) );
}


BOOST_AUTO_TEST_CASE( NoLtraOrXspice )
{
    std::string netlist = SiWriteNetlist( matchedLine() );
    BOOST_CHECK( netlist.find( "ltra" ) == std::string::npos );
    BOOST_CHECK( netlist.find( "LTRA" ) == std::string::npos );
    BOOST_CHECK( netlist.find( "A1 " ) == std::string::npos );
}


// An exported netlist runs on its own: `ngspice -b` simulates only when something is printed
BOOST_AUTO_TEST_CASE( StandalonePrintsProbes )
{
    std::string netlist = SiWriteNetlist( matchedLine(), true );

    BOOST_CHECK( hasLine( netlist, ".print tran v(drv) v(rcv)" ) );
    BOOST_CHECK( hasLine( netlist, ".save v(drv) v(rcv)" ) );
    BOOST_CHECK_EQUAL( lines( netlist ).back(), ".end" );

    BOOST_CHECK( SiWriteNetlist( matchedLine() ).find( ".print" ) == std::string::npos );
}


BOOST_AUTO_TEST_SUITE_END()
