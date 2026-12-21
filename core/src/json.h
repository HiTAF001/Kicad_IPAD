/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Small JSON reader, enough for KiCad project files (.kicad_pro).
 */
#ifndef NETLOOM_JSON_H
#define NETLOOM_JSON_H

#include <string>
#include <utility>
#include <vector>

namespace kp
{

struct JValue
{
    enum Type : unsigned char
    {
        NUL,
        BOOL,
        NUM,
        STR,
        ARR,
        OBJ
    };

    Type                                        type = NUL;
    bool                                        b = false;
    double                                      n = 0.0;
    std::string                                 s;
    std::vector<JValue>                         arr;
    std::vector<std::pair<std::string, JValue>> obj;

    /// Member of an object, or nullptr.
    const JValue* Get( const char* aKey ) const;

    /// Member path, e.g. Path( { "board", "design_settings", "rules" } ).
    const JValue* Path( std::initializer_list<const char*> aKeys ) const;

    double Num( double aDefault ) const { return type == NUM ? n : aDefault; }
    bool   IsObject() const { return type == OBJ; }
    bool   IsArray() const { return type == ARR; }
    bool   IsString() const { return type == STR; }
};

/// Parse UTF-8 JSON. Returns false (with a message) on malformed input.
bool ParseJson( const char* aData, size_t aLen, JValue& aOut, std::string& aError );

/// aText as a JSON string literal with quotes (control characters, '"' and '\' escaped; other
/// UTF-8 bytes as they are).
std::string JsonQuote( const std::string& aText );

/// A value written back as compact JSON (numbers as JWriter::Num writes them).
std::string WriteJson( const JValue& aValue );

/// Compact JSON writer; commas and ':' are placed automatically.
///   JWriter w; w.BeginObject().Key( "x" ).Num( 1.5 ).Key( "ok" ).Bool( true ).EndObject();
class JWriter
{
public:
    JWriter& BeginObject();
    JWriter& EndObject();
    JWriter& BeginArray();
    JWriter& EndArray();
    JWriter& Key( const std::string& aKey );
    JWriter& Str( const std::string& aText );
    /// Integral values without a fraction, others with up to 6 decimals and no trailing zeros
    /// (enough for millimetres); NaN and infinity as null.
    JWriter& Num( double aValue );
    JWriter& Int( long long aValue );
    JWriter& Bool( bool aValue );
    JWriter& Null();
    /// Already written JSON (one value).
    JWriter& Raw( const std::string& aJson );

    const std::string& Text() const { return m_out; }

private:
    void separate();

    std::string       m_out;
    std::vector<bool> m_first; ///< per open container: nothing written in it yet
    bool              m_afterKey = false;
};

} // namespace kp

#endif
