/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * S-expression output in the layout KiCad 9 and 10 write: a list holding only atoms on one
 * line, a list with sub-lists opened on its own line with each child indented by a tab.
 * Used by the library generators (fpgen, symgen).
 */
#ifndef NETLOOM_SEXPR_OUT_H
#define NETLOOM_SEXPR_OUT_H

#include "edit.h"

#include <string>
#include <vector>

namespace kp
{

/// A list to write: its atoms (already formatted, strings quoted) and child lists.
struct SOut
{
    std::vector<std::string> atoms;
    std::vector<SOut>        children;

    explicit SOut( const std::string& aHead ) { atoms.push_back( aHead ); }

    SOut& Atom( const std::string& aAtom )
    {
        atoms.push_back( aAtom );
        return *this;
    }

    SOut& Str( const std::string& aText ) { return Atom( QuoteString( aText ) ); }
    SOut& Num( double aValue ) { return Atom( FormatNumber( aValue ) ); }

    /// Add a child list and return it.
    SOut& Add( const std::string& aHead )
    {
        children.emplace_back( aHead );
        return children.back();
    }

    SOut& Add( const SOut& aChild )
    {
        children.push_back( aChild );
        return children.back();
    }

    void Write( std::string& aOut, int aDepth = 0 ) const
    {
        aOut.append( (size_t) aDepth, '\t' );
        aOut += '(';

        for( size_t i = 0; i < atoms.size(); ++i )
        {
            if( i )
                aOut += ' ';

            aOut += atoms[i];
        }

        if( children.empty() )
        {
            aOut += ")\n";
            return;
        }

        aOut += '\n';

        for( const SOut& c : children )
            c.Write( aOut, aDepth + 1 );

        aOut.append( (size_t) aDepth, '\t' );
        aOut += ")\n";
    }
};

/// (name x y) with KiCad number formatting.
inline SOut SXY( const char* aName, double aX, double aY )
{
    SOut s( aName );
    s.Num( aX ).Num( aY );
    return s;
}

} // namespace kp

#endif
