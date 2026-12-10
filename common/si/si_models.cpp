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

#include <si/si_models.h>

#include <cctype>
#include <charconv>
#include <cmath>


SI_RLGC SiRlgc( const SI_LINE_MODEL& aLine )
{
    SI_RLGC p;
    p.r = aLine.rPerM;
    p.l = aLine.z0 * aLine.tdPerM;
    p.c = aLine.z0 > 0 ? aLine.tdPerM / aLine.z0 : 0.0;
    p.g = 0.0;
    return p;
}


SI_MAXWELL SiMaxwell( const SI_PAIR_MODEL& aPair )
{
    SI_RLGC    e = SiRlgc( aPair.even );
    SI_RLGC    o = SiRlgc( aPair.odd );
    SI_MAXWELL m;

    m.self.l = ( e.l + o.l ) / 2;
    m.mutual.l = ( e.l - o.l ) / 2;
    m.self.c = ( e.c + o.c ) / 2;
    m.mutual.c = ( e.c - o.c ) / 2;
    m.self.r = aPair.odd.rPerM;
    m.self.g = 0.0;
    m.mutual.r = 0.0;
    m.mutual.g = 0.0;
    return m;
}


SI_VIA_PARASITICS SiViaParasitics( double aLengthM, double aPadDiaM, double aAntipadDiaM, double aHoleDiaM,
                                   double aEpsR )
{
    // panel_via_size.cpp:250-258 (eq. 7.6 and 7.9 of Johnson & Graham), in SI units
    SI_VIA_PARASITICS v{ 0.0, 0.0 };

    if( aLengthM <= 0 )
        return v;

    if( aAntipadDiaM > aPadDiaM )
        v.c = 55.51e-12 * aEpsR * aLengthM * aPadDiaM / ( aAntipadDiaM - aPadDiaM );

    if( aHoleDiaM > 0 )
        v.l = 200e-9 * aLengthM * ( std::log( 4.0 * aLengthM / aHoleDiaM ) + 1.0 );

    return v;
}


double SiCopperRPerM( double aWidthM, double aThicknessM, double aRho )
{
    if( aWidthM <= 0 || aThicknessM <= 0 )
        return 0.0;

    return aRho / ( aWidthM * aThicknessM );
}


namespace
{

/// The multiplier of an SI prefix at aText[aPos] (advancing aPos), or nothing
std::optional<double> prefixAt( const std::string& aText, size_t& aPos )
{
    if( aPos >= aText.size() )
        return std::nullopt;

    // "µ" (micro sign, U+00B5) and "μ" (Greek mu, U+03BC) in UTF-8
    if( aText.compare( aPos, 2, "\xC2\xB5" ) == 0 || aText.compare( aPos, 2, "\xCE\xBC" ) == 0 )
    {
        aPos += 2;
        return 1e-6;
    }

    switch( aText[aPos] )
    {
    case 'p': ++aPos; return 1e-12;
    case 'n': ++aPos; return 1e-9;
    case 'u': ++aPos; return 1e-6;
    case 'm': ++aPos; return 1e-3;
    case 'k':
    case 'K': ++aPos; return 1e3;
    case 'M': ++aPos; return 1e6;
    case 'G': ++aPos; return 1e9;
    case 'R':
    case 'r': ++aPos; return 1.0;
    default: return std::nullopt;
    }
}


bool isUnitSuffix( const std::string& aRest )
{
    static const char* units[] = { "", "F", "f", "H", "h", "R", "r", "\xCE\xA9" /* Ω */,
                                   "\xE2\x84\xA6" /* Ω sign */, "ohm", "Ohm", "OHM", "ohms" };

    for( const char* unit : units )
    {
        if( aRest == unit )
            return true;
    }

    return false;
}


/// The whitespace-separated token at or after aPos (advancing aPos past it)
std::string nextToken( const std::string& aText, size_t& aPos )
{
    while( aPos < aText.size() && std::isspace( (unsigned char) aText[aPos] ) )
        ++aPos;

    size_t begin = aPos;

    while( aPos < aText.size() && !std::isspace( (unsigned char) aText[aPos] ) )
        ++aPos;

    return aText.substr( begin, aPos - begin );
}


/// One token: digits, an optional SI prefix (or "4k7" style), an optional unit
std::optional<double> parseToken( const std::string& aToken )
{
    const std::string& token = aToken;
    size_t             pos = 0;
    std::string digits;

    while( pos < token.size() && ( std::isdigit( (unsigned char) token[pos] ) || token[pos] == '.' ) )
        digits += token[pos++];

    if( digits.empty() || digits == "." )
        return std::nullopt;

    double multiplier = 1.0;

    if( std::optional<double> prefix = prefixAt( token, pos ) )
    {
        multiplier = *prefix;

        // "4k7", "4R7": the prefix is the decimal point
        if( pos < token.size() && std::isdigit( (unsigned char) token[pos] )
            && digits.find( '.' ) == std::string::npos )
        {
            digits += '.';

            while( pos < token.size() && std::isdigit( (unsigned char) token[pos] ) )
                digits += token[pos++];
        }
    }

    if( !isUnitSuffix( token.substr( pos ) ) )
        return std::nullopt;

    // locale-independent (strtod would read "2.2" as 2 under a decimal comma)
    double mantissa = 0.0;
    auto [ptr, ec] = std::from_chars( digits.data(), digits.data() + digits.size(), mantissa );

    if( ec != std::errc() || ptr != digits.data() + digits.size() )
        return std::nullopt;

    return mantissa * multiplier;
}

} // namespace


std::optional<double> SiParseComponentValue( const std::string& aValue )
{
    // The first whitespace-separated token; "4.7 k", "100 nF": a bare number joined to the prefix
    // or unit after it (but "33 1%" is 33)
    size_t      at = 0;
    std::string token = nextToken( aValue, at );
    std::string next = nextToken( aValue, at );

    bool bareNumber = !token.empty()
                      && token.find_first_not_of( "0123456789." ) == std::string::npos;

    if( bareNumber && !next.empty() && !std::isdigit( (unsigned char) next[0] ) )
    {
        if( std::optional<double> joined = parseToken( token + next ) )
            return joined;
    }

    return parseToken( token );
}
