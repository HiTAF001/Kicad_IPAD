/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * KiCad symbol libraries (.kicad_sym): reading, resolving derived symbols ("extends") and
 * writing a symbol the way a schematic keeps it.
 *
 * A symbol travels through the program as a small library of its own: "(kicad_symbol_lib
 * (version N) (symbol ...))" with everything it inherits filled in. The version says how the
 * text is to be read.
 */
#ifndef NETLOOM_SYM_LIBRARY_H
#define NETLOOM_SYM_LIBRARY_H

#include "schematic.h"
#include "sexpr.h"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace kp
{

/// Schematic file versions of the KiCad releases that changed how a symbol is written.
enum SchVersion : int
{
    SCH_KICAD_8 = 20231120,
    SCH_HIDE_LISTS = 20241004,     ///< "(hide yes)" in pins, pin names and pin numbers
    SCH_POWER_SCOPE = 20250227,    ///< "(power global)"
    SCH_EMPTY_TEXT = 20250318,     ///< "~" no longer means an empty text
    SCH_JUMPER_PINS = 20250425,    ///< duplicate pin numbers may be jumpers
    SCH_FIELD_HIDE = 20250610,     ///< fields are hidden beside their effects, not inside
    SCH_BODY_STYLES = 20250827,    ///< named body styles
    SCH_ROUNDED_RECT = 20250829,
    SCH_STACKED_PINS = 20250901,   ///< pin numbers like "[1-4]"
    SCH_FIELD_FLAGS = 20251028     ///< every field says show_name and do_not_autoplace
};

/**
 * A tree of KiCad tokens that can be changed and written again. Atoms keep the text they have in
 * the file (strings with their quotes), so an unchanged tree loses nothing but white space.
 */
struct Tokens
{
    std::string         text;         ///< an atom as written; empty for lists
    std::vector<Tokens> kids;         ///< members of a list, its keyword first
    bool                list = false;

    /// Copy of a parsed node; aSource is the text it was parsed from.
    static Tokens From( const N& aNode, std::string_view aSource );
    static Tokens Parse( std::string_view aText );

    static Tokens Atom( const std::string& aText );
    static Tokens Quoted( const std::string& aText );

    /// A list of a keyword and atoms as they are to be written: List( "unit", { "1" } ).
    static Tokens List( const std::string& aKey, const std::vector<std::string>& aAtoms = {} );

    std::string_view head() const { return list && !kids.empty() ? std::string_view( kids[0].text ) : std::string_view(); }

    /// The k-th argument after the keyword, without quotes and escapes; "" if there is none.
    std::string str( size_t k ) const;
    double      num( size_t k ) const;

    Tokens*       find( std::string_view aKey );
    const Tokens* find( std::string_view aKey ) const;
    void          removeAll( std::string_view aKey );
    void          add( Tokens aKid ) { kids.push_back( std::move( aKid ) ); }
};

/// The tokens in KiCad's own layout (KiCad 8 and later): tab indented, a list per line. The
/// first line carries no indentation, the others are indented as members of level aLevel.
std::string FormatTokens( const Tokens& aTokens, int aLevel );

/// The tokens with no white space but what keeps them apart.
std::string CompactTokens( const Tokens& aTokens );

/// What a symbol browser shows about a symbol.
struct SymbolInfo
{
    std::string name;        ///< as in the file (with KiCad's escapes)
    std::string parent;      ///< symbol it is derived from, "" if none
    std::string description;
    std::string keywords;
    std::string reference;   ///< "R", "#PWR"
    std::string footprint;
    bool        power = false;
};

/// The text of one symbol, "(symbol "Name" ...)", "" if the library has no such symbol.
using SymbolTextFn = std::function<std::string( const std::string& aName )>;

/// A .kicad_sym file.
class SymbolLibrary
{
public:
    /// Throws kp::ParseError (or std::runtime_error) if the text is not a symbol library.
    explicit SymbolLibrary( std::string aText );

    int                            Version() const { return m_version; }
    const std::vector<SymbolInfo>& Symbols() const { return m_symbols; }

    /// The symbol's own text (not resolved), "" if aName is not in the library.
    std::string Text( const std::string& aName ) const;

    /// The symbol as a library of its own, see above. Throws std::runtime_error.
    std::string Single( const std::string& aName ) const;

private:
    std::string             m_text;
    int                     m_version = 0;
    std::vector<SymbolInfo> m_symbols;
    std::vector<std::pair<size_t, size_t>> m_ranges; ///< begin and end of each symbol in m_text
};

/// Name, description ... of a "(symbol ...)" text; what a derived symbol leaves out stays empty.
SymbolInfo ReadSymbolInfo( const Tokens& aSymbol );

/**
 * A symbol with everything it inherits: drawing and flags of the first parent, fields as KiCad
 * resolves them (a derived symbol's empty Reference, Value, Footprint, Datasheet or Description
 * leaves the parent's). Throws std::runtime_error if a parent is missing or derived from itself.
 */
Tokens FlattenSymbol( const std::string& aName, const SymbolTextFn& aGet );

/// Wrap a symbol into a library of its own.
std::string SymbolLibraryText( const Tokens& aSymbol, int aVersion );

/**
 * Rewrite a symbol read from a library of version aFrom for a schematic of version aTo (KiCad 8
 * or later). Returns false (and changes nothing that matters) if the older format has no way
 * to say what the symbol needs.
 */
bool ConvertSymbol( Tokens& aSymbol, int aFrom, int aTo );

/// Rename a symbol together with its units; aName may have a library ("Device:R").
void RenameSymbol( Tokens& aSymbol, const std::string& aName );

/// Parse a symbol as a schematic of version aVersion would. Throws kp::ParseError.
LibSymbol ParseLibSymbol( const Tokens& aSymbol, int aVersion );

/// Same pins and same drawing? (Fields and texts may differ, they are copied when placing.)
bool SameSymbolShape( const LibSymbol& a, const LibSymbol& b );

/**
 * A library folder of KiCad 9 and later (.kicad_symdir, one .kicad_sym file per symbol, as KiCad's
 * own symbol repository keeps them) as one library text, the way KiCad joins it when it is
 * installed: the first file's header, the symbols of all files sorted by name, then ")".
 * aFiles: the texts of the folder's .kicad_sym files in file name order, LF line ends only.
 * Throws std::runtime_error if there is no symbol library in them.
 */
std::string JoinSymbolFiles( const std::vector<std::string>& aFiles );

} // namespace kp

#endif
