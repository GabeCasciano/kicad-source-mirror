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

#include <si/si_netlist_writer.h>

#include <algorithm>
#include <map>
#include <set>
#include <tuple>

#include <fmt/format.h>


namespace
{

std::string num( double aValue )
{
    return fmt::format( "{:.9g}", aValue );
}


void label( std::string& aOut, const std::string& aLabel )
{
    if( !aLabel.empty() )
        aOut += "* " + aLabel + "\n";
}

} // namespace


std::string SiWriteNetlist( const SI_CIRCUIT& aCircuit, bool aStandalone )
{
    std::string out = "* " + aCircuit.title + "\n";
    auto        node = [&]( int aNode ) -> const std::string&
    {
        return aCircuit.NodeName( aNode );
    };

    // Lines: one TXL model per distinct RLGC
    std::map<std::tuple<double, double, double, double>, int> txlModels;

    for( size_t i = 0; i < aCircuit.lines.size(); ++i )
    {
        const SI_LINE& line = aCircuit.lines[i];
        auto           key = std::make_tuple( line.p.r, line.p.l, line.p.g, line.p.c );
        auto           it = txlModels.find( key );

        if( it == txlModels.end() )
        {
            it = txlModels.emplace( key, (int) txlModels.size() + 1 ).first;
            out += fmt::format( ".model txl{} txl R={} L={} G={} C={} length=1\n", it->second, num( line.p.r ),
                                num( line.p.l ), num( line.p.g ), num( line.p.c ) );
        }

        label( out, line.label );
        out += fmt::format( "Y{} {} 0 {} 0 txl{} LEN={}\n", i + 1, node( line.a ), node( line.b ), it->second,
                            num( line.lengthM ) );
    }

    // Coupled pairs.  ngspice 44's CPL frees memory its run's plot still uses and corrupts later
    // runs, so a (symmetric) pair is written as its two modes instead: an even and an odd TXL line
    // with the per-line constants of each mode, behind ideal mode transformers at both ends.
    // With line voltages V1, V2 and currents I1, I2: Ve = (V1 + V2) / 2, Vo = (V1 - V2) / 2
    // (VCVS stacks drive the mode lines), and I1 = Ie + Io, I2 = Ie - Io (CCCS sinks at the
    // pair's nodes, sensed by 0 V sources in the mode lines).
    auto txlModel = [&]( const SI_RLGC& aP ) -> int
    {
        auto key = std::make_tuple( aP.r, aP.l, aP.g, aP.c );
        auto it = txlModels.find( key );

        if( it == txlModels.end() )
        {
            it = txlModels.emplace( key, (int) txlModels.size() + 1 ).first;
            out += fmt::format( ".model txl{} txl R={} L={} G={} C={} length=1\n", it->second, num( aP.r ),
                                num( aP.l ), num( aP.g ), num( aP.c ) );
        }

        return it->second;
    };

    for( size_t i = 0; i < aCircuit.coupled.size(); ++i )
    {
        const SI_COUPLED& pair = aCircuit.coupled[i];
        const SI_MAXWELL& m = pair.m;
        const SI_RLGC     even{ m.self.r, m.self.l + m.mutual.l, m.self.g, m.self.c + m.mutual.c };
        const SI_RLGC     odd{ m.self.r, m.self.l - m.mutual.l, m.self.g, m.self.c - m.mutual.c };
        const std::string cp = fmt::format( "cp{}", i + 1 );

        int evenModel = txlModel( even );
        int oddModel = txlModel( odd );

        label( out, pair.label );

        // aEnd "n" (near: a1, a2) or "f" (far: b1, b2)
        auto transformer = [&]( const char* aEnd, const std::string& aP, const std::string& aN )
        {
            for( const char* mode : { "e", "o" } )
            {
                const std::string m_ = cp + "__" + aEnd + mode;   // the mode line's node
                const double      sign = mode[0] == 'e' ? 0.5 : -0.5;

                out += fmt::format( "E{}{}{}1 {}1 {}x {} 0 0.5\n", cp, aEnd, mode, m_, m_, aP );
                out += fmt::format( "E{}{}{}2 {}x 0 {} 0 {}\n", cp, aEnd, mode, m_, aN, num( sign ) );
                out += fmt::format( "V{}{}{} {}1 {} 0\n", cp, aEnd, mode, m_, m_ );
            }

            for( const char* mode : { "e", "o" } )
            {
                out += fmt::format( "F{}{}1{} {} 0 V{}{}{} 1\n", cp, aEnd, mode, aP, cp, aEnd, mode );
                out += fmt::format( "F{}{}2{} {} 0 V{}{}{} {}\n", cp, aEnd, mode, aN, cp, aEnd, mode,
                                    mode[0] == 'e' ? "1" : "-1" );
            }
        };

        transformer( "n", node( pair.a1 ), node( pair.a2 ) );
        transformer( "f", node( pair.b1 ), node( pair.b2 ) );

        out += fmt::format( "Y{}e {}__ne 0 {}__fe 0 txl{} LEN={}\n", cp, cp, cp, evenModel, num( pair.lengthM ) );
        out += fmt::format( "Y{}o {}__no 0 {}__fo 0 txl{} LEN={}\n", cp, cp, cp, oddModel, num( pair.lengthM ) );
    }

    // Lumped parts, numbered per kind
    int counts[3] = { 0, 0, 0 };

    for( const SI_LUMPED& part : aCircuit.lumped )
    {
        static const char prefix[3] = { 'R', 'L', 'C' };
        int               kind = (int) part.kind;

        label( out, part.label );
        out += fmt::format( "{}{} {} {} {}\n", prefix[kind], ++counts[kind], node( part.a ), node( part.b ),
                            num( part.value ) );
    }

    // Sources: an ideal PWL edge behind its resistance
    for( size_t i = 0; i < aCircuit.sources.size(); ++i )
    {
        const SI_STEP_SOURCE& src = aCircuit.sources[i];
        std::string           inner = node( src.node ) + "__v";

        label( out, src.label );

        if( src.vFrom == src.vTo )
        {
            out += fmt::format( "V{} {} 0 DC {}\n", i + 1, inner, num( src.vFrom ) );
        }
        else
        {
            double      ramp = std::max( src.tr1090 / 0.8, 1e-15 );
            std::string pwl = "0 " + num( src.vFrom );

            if( src.delay > 0 )
                pwl += " " + num( src.delay ) + " " + num( src.vFrom );

            pwl += " " + num( src.delay + ramp ) + " " + num( src.vTo );
            out += fmt::format( "V{} {} 0 PWL({})\n", i + 1, inner, pwl );
        }

        out += fmt::format( "RS{} {} {} {}\n", i + 1, inner, node( src.node ), num( std::max( src.rs, 1e-3 ) ) );
    }

    // Subcircuits: each definition once, then the instances
    std::set<std::string> defined;

    for( size_t i = 0; i < aCircuit.subckts.size(); ++i )
    {
        const SI_SUBCKT& sub = aCircuit.subckts[i];

        if( defined.insert( sub.name ).second )
        {
            out += sub.text;

            if( !sub.text.empty() && sub.text.back() != '\n' )
                out += "\n";
        }

        label( out, sub.label );
        out += fmt::format( "X{}", i + 1 );

        for( int n : sub.nodes )
            out += " " + node( n );

        out += " " + sub.name + "\n";
    }

    out += fmt::format( ".tran {} {}\n", num( aCircuit.tStep ), num( aCircuit.tStop ) );

    std::string probes;

    for( const std::string& vec : SiProbeVectors( aCircuit ) )
        probes += " " + vec;

    out += ".save" + probes + "\n";

    if( aStandalone )
        out += ".print tran" + probes + "\n";

    out += ".end\n";
    return out;
}


std::vector<std::string> SiProbeVectors( const SI_CIRCUIT& aCircuit )
{
    std::vector<std::string> out;

    for( int probe : aCircuit.probes )
        out.push_back( "v(" + aCircuit.NodeName( probe ) + ")" );

    return out;
}
