/*
 * Netloom - PCB design for tablets
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Base64 as KiCad writes images and embedded files.
 */
#ifndef NETLOOM_BASE64_H
#define NETLOOM_BASE64_H

#include <cstdint>
#include <string>
#include <string_view>

namespace kp
{

/// Decodes a run of base64 text piece by piece; other characters (line ends, '|', '=') are skipped.
class Base64Reader
{
public:
    explicit Base64Reader( std::string& aOut ) :
            m_out( aOut )
    {
    }

    void Add( std::string_view aText )
    {
        for( char ch : aText )
        {
            int d;

            if( ch >= 'A' && ch <= 'Z' )
                d = ch - 'A';
            else if( ch >= 'a' && ch <= 'z' )
                d = ch - 'a' + 26;
            else if( ch >= '0' && ch <= '9' )
                d = ch - '0' + 52;
            else if( ch == '+' )
                d = 62;
            else if( ch == '/' )
                d = 63;
            else
                continue;

            m_value = ( ( m_value << 6 ) | (uint32_t) d ) & 0xFFFFFF; // only the last 24 bits matter
            m_bits += 6;

            if( m_bits >= 0 )
            {
                m_out.push_back( (char) ( ( m_value >> m_bits ) & 0xFF ) );
                m_bits -= 8;
            }
        }
    }

private:
    std::string& m_out;
    uint32_t     m_value = 0;
    int          m_bits = -8;
};

} // namespace kp

#endif
