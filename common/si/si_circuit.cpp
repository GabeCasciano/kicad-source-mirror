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

#include <si/si_circuit.h>

#include <cctype>
#include <cmath>


namespace
{

std::string sanitise( const std::string& aName )
{
    std::string out;

    for( char ch : aName )
    {
        bool ok = std::isalnum( (unsigned char) ch ) || ch == '_';
        char c = ok ? ch : '_';

        if( c == '_' && !out.empty() && out.back() == '_' )
            continue;

        out += c;
    }

    if( out.empty() || out == "_" )
        out = "n";

    return out;
}


std::string lower( const std::string& aText )
{
    std::string out = aText;

    for( char& ch : out )
        ch = (char) std::tolower( (unsigned char) ch );

    return out;
}

} // namespace


SI_CIRCUIT::SI_CIRCUIT()
{
    m_names.push_back( "0" );
    m_taken = { "0", "gnd" };    // both are ground to ngspice
}


int SI_CIRCUIT::AddNode( const std::string& aName )
{
    std::string base = sanitise( aName );
    std::string name = base;

    for( int k = 1; m_taken.count( lower( name ) ); ++k )
        name = sanitise( base + "_" + std::to_string( k ) );

    m_taken.insert( lower( name ) );
    m_names.push_back( name );
    return (int) m_names.size() - 1;
}


const std::string& SI_CIRCUIT::NodeName( int aNode ) const
{
    if( aNode < 0 || aNode >= (int) m_names.size() )
        return m_names[0];

    return m_names[aNode];
}


void SiLumpShortLines( SI_CIRCUIT& aCircuit, double aMaxTd )
{
    std::vector<SI_LINE> kept;

    for( const SI_LINE& line : aCircuit.lines )
    {
        double td = line.lengthM * std::sqrt( line.p.l * line.p.c );

        if( td >= aMaxTd )
        {
            kept.push_back( line );
            continue;
        }

        double r = line.p.r * line.lengthM;
        double l = line.p.l * line.lengthM;
        double c = line.p.c * line.lengthM;
        int    lFrom = line.a;

        if( r > 0 )
        {
            int mid = aCircuit.AddNode( aCircuit.NodeName( line.a ) + "_" + aCircuit.NodeName( line.b ) + "_r" );
            aCircuit.lumped.push_back( { SI_LUMPED::KIND::R, line.a, mid, r, "" } );
            lFrom = mid;
        }

        aCircuit.lumped.push_back( { SI_LUMPED::KIND::L, lFrom, line.b, l, line.label + " (lumped)" } );
        aCircuit.lumped.push_back( { SI_LUMPED::KIND::C, line.a, 0, c / 2, "" } );
        aCircuit.lumped.push_back( { SI_LUMPED::KIND::C, line.b, 0, c / 2, "" } );
    }

    aCircuit.lines = std::move( kept );
}
