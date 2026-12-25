/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "kpcore.h"
#include "antenna.h"
#include "archive.h"
#include "new_project.h"
#include "calc_tools.h"
#include "copper_flow.h"
#include "picture.h"
#include "i18n.h"
#include "json.h"

#include "board.h"
#include "mesh.h"
#include "net_length.h"
#include "pick.h"
#include "camera3d.h"
#include "connectivity.h"
#include "drc.h"
#include "custom_rules.h"
#include "fab.h"
#include "page_settings.h"
#include "pdf.h"
#include "drawing_sheet.h"
#include "gerber.h"
#include "schematic.h"
#include "sch_bom.h"
#include "sch_erc.h"
#include "sch_to_pcb.h"
#include "part_models.h"
#include "scene3d.h"
#include "step_out.h"
#include "sch_pick.h"
#include "document.h"
#include "edit.h"
#include "geom.h"
#include "pair_route.h"
#include "route.h"
#include "tune.h"
#include "sexpr.h"
#include "eagle.h"
#include "project_rules.h"
#include "zone_fill.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <mutex>
#include <memory>
#include <new>
#include <set>
#include <string>
#include <unordered_map>

struct kp_board
{
    kp::Board board;
    kp::Mesh  mesh;
    kp_stats  stats {};
    std::string strings[6];
    std::string infoScratch;
    std::vector<kp::ItemRange> rangeScratch;
    kp_item     rangeKey { -1, -1, -1, -1, -1 };
    int32_t     rangeWholeNet = -1;
    std::vector<float> airwires;   // x1,y1,x2,y2 per airwire
    std::unique_ptr<kp::DesignRules>    rules; // kp_board_set_rules, else without a project (on first use)
    std::unique_ptr<kp::ClearanceRules> clearance;
    std::vector<std::string> netDisplay; // net names without KiCad escapes (filled on demand)
    std::shared_ptr<const kp::Schematic> sch; // schematic boards: the whole hierarchy
    int                                  sheet = 0;
    std::string                          schScratch;
    kp::SchPickCache                     schPick;
    struct SchSymbolEntry
    {
        int         sheet, index;
        std::string ref, value;
    };
    std::vector<SchSymbolEntry>          schSymbols; // whole hierarchy, filled on demand
    std::vector<std::string>             schSheetSymbolRefs, schSheetSymbolValues; // current sheet
    std::string                          schFieldText; // kp_board_symbol_field
    std::vector<int>   docMap;     // parse index -> document item (boards built from a kp_doc)
    const void*        docOwner = nullptr;
    uint64_t           docState = 0;
    std::unique_ptr<kp::CopperIndex> copper; // built on first use (routing, checks)
    std::weak_ptr<const kp::Schematic> crossSch;
    kp::SchPcbMatch                    crossMatch;

    const kp::CopperIndex& Copper()
    {
        if( !copper )
        {
            copper = std::make_unique<kp::CopperIndex>();
            copper->Build( board );
        }

        return *copper;
    }

    void SetRules( kp::DesignRules aRules )
    {
        clearance.reset();
        rules = std::make_unique<kp::DesignRules>( std::move( aRules ) );
        clearance = std::make_unique<kp::ClearanceRules>( board, *rules );
    }

    kp::RouteRules Rules()
    {
        std::string note;

        if( !clearance )
            SetRules( kp::ResolveRules( board, nullptr, 0, note ) );

        return { *rules, *clearance };
    }
};

struct kp_route
{
    kp::RouteResult    result;
    const kp_board*    board = nullptr;
    uint64_t           boardState = 0;
    std::vector<float> tracks, vias, conflicts, anchors, shoved;
    std::vector<int32_t> shovedOld;
};

struct kp_doc
{
    kp::Document doc;
    std::string  textScratch;
    std::string  labelScratch;
    std::string  clipScratch;
};

static void copyError( char* aDst, size_t aSize, const std::string& aMsg )
{
    if( !aDst || aSize == 0 )
        return;

    size_t n = std::min( aSize - 1, aMsg.size() );
    std::memcpy( aDst, aMsg.data(), n );
    aDst[n] = 0;
}


/// Load a board with aLoader (which fills kp::Board or throws), then build the mesh, the
/// connectivity (KiCad boards only) and the statistics.
extern "C" int32_t kp_sch_net_sheets( const kp_board* board, int32_t net, int32_t* out, int32_t max_out )
{
    if( !board || !board->sch || net <= 0 || net > (int32_t) board->sch->nets.size() )
        return 0;

    std::vector<int> sheets = kp::SchNetSheets( *board->sch, net - 1 );

    for( int32_t i = 0; out && i < (int32_t) sheets.size() && i < max_out; ++i )
        out[i] = sheets[(size_t) i];

    return (int32_t) sheets.size();
}


static void schSymbolList( const kp_board* board )
{
    kp_board* b = const_cast<kp_board*>( board );

    if( !b->schSymbols.empty() || !board->sch )
        return;

    const kp::Schematic& sch = *board->sch;

    for( size_t si = 0; si < sch.sheets.size(); ++si )
    {
        const kp::SheetNode& node = sch.sheets[si];

        if( node.screen < 0 )
            continue;

        const kp::SchScreen& sc = sch.screens[(size_t) node.screen];

        for( size_t i = 0; i < sc.symbols.size(); ++i )
        {
            const kp::SchSymbol& sym = sc.symbols[i];
            std::string          value;

            for( const kp::SchField& f : sym.fields )
            {
                if( f.name == "Value" )
                    value = kp::DisplayNetName( sch.FieldValue( node, sym, f ) );
            }

            b->schSymbols.push_back( { (int) si, (int) i, kp::SchematicShownReference( sch, node, sym ), value } );
        }
    }
}


extern "C" int32_t kp_sch_symbol_count( const kp_board* board )
{
    if( !board || !board->sch )
        return 0;

    schSymbolList( board );
    return (int32_t) board->schSymbols.size();
}


extern "C" int32_t kp_sch_symbol_entry( const kp_board* board, int32_t i, int32_t* sheet, int32_t* index,
                                        const char** reference, const char** value )
{
    if( !board || !board->sch )
        return 0;

    schSymbolList( board );

    if( i < 0 || i >= (int32_t) board->schSymbols.size() )
        return 0;

    const auto& e = board->schSymbols[(size_t) i];

    if( sheet )
        *sheet = e.sheet;
    if( index )
        *index = e.index;
    if( reference )
        *reference = e.ref.c_str();
    if( value )
        *value = e.value.c_str();

    return 1;
}


/// Return the cached symbol/footprint match between a PCB and a schematic hierarchy.
static const kp::SchPcbMatch& crossMatchFor( const kp_board* aPcb, const kp_board* aSch )
{
    kp_board* pcb = const_cast<kp_board*>( aPcb );

    if( pcb->crossSch.lock() != aSch->sch )
    {
        pcb->crossMatch = kp::MatchSchematicToBoard( *aSch->sch, aPcb->board );
        pcb->crossSch = aSch->sch;
    }

    return pcb->crossMatch;
}


/// Footprint index of a schematic symbol (by path, then by reference), -1 if none.
extern "C" int32_t kp_cross_footprint( const kp_board* aPcb, const kp_board* aSch, int32_t aSheet, int32_t aSymbol )
{
    if( !aPcb || aPcb->sch || !aSch || !aSch->sch )
        return -1;

    const kp::SchPcbMatch& match = crossMatchFor( aPcb, aSch );

    if( aSheet < 0 || aSheet >= (int32_t) match.footprintOfSymbol.size() )
        return -1;

    const auto& row = match.footprintOfSymbol[(size_t) aSheet];

    if( aSymbol < 0 || aSymbol >= (int32_t) row.size() )
        return -1;

    return row[(size_t) aSymbol];
}


/// All (sheet, symbol) units of a board footprint across the schematic hierarchy.
extern "C" int32_t kp_cross_symbols( const kp_board* aPcb, const kp_board* aSch, int32_t aFootprint, int32_t* aSheets,
                                     int32_t* aSymbols, int32_t aMaxOut )
{
    if( !aPcb || aPcb->sch || !aSch || !aSch->sch )
        return 0;

    const kp::SchPcbMatch& match = crossMatchFor( aPcb, aSch );

    if( aFootprint < 0 || aFootprint >= (int32_t) match.symbolsOfFootprint.size() )
        return 0;

    const auto& list = match.symbolsOfFootprint[(size_t) aFootprint];

    for( int32_t i = 0; i < (int32_t) list.size() && i < aMaxOut; ++i )
    {
        if( aSheets )
            aSheets[i] = list[(size_t) i].sheet;

        if( aSymbols )
            aSymbols[i] = list[(size_t) i].symbol;
    }

    return (int32_t) list.size();
}


extern "C" const char* kp_sch_netlist( kp_board* board )
{
    if( !board || !board->sch )
        return "";

    board->schScratch = kp::SchematicNetlistText( *board->sch );
    return board->schScratch.c_str();
}


static kp_board* buildWith( const std::function<void( kp_board& )>& aLoader, bool aConnectivity, char* error,
                            size_t error_size );

static kp_board* buildBoard( const char* data, size_t length, char* error, size_t error_size )
{
    if( !data || length == 0 )
    {
        copyError( error, error_size, kp::Tr( "The file is empty" ) );
        return nullptr;
    }

    switch( kp::EagleFileKind( data, length ) )
    {
    case kp::EagleKind::BOARD:
        return buildWith( [&]( kp_board& aBoard ) { kp::LoadEagleBoard( aBoard.board, data, length ); }, true, error,
                          error_size );

    case kp::EagleKind::SCHEMATIC:
        copyError( error, error_size, kp::Tr( "This is an Eagle schematic, not a board" ) );
        return nullptr;

    case kp::EagleKind::LIBRARY:
        copyError( error, error_size, kp::Tr( "Eagle libraries (.lbr) cannot be opened yet" ) );
        return nullptr;

    default: break;
    }

    return buildWith( [&]( kp_board& aBoard ) { kp::LoadBoard( aBoard.board, data, length ); }, true, error, error_size );
}

extern "C" kp_board* kp_board_load( const char* data, size_t length, char* error, size_t error_size )
{
    return buildBoard( data, length, error, error_size );
}


struct kp_fab_input
{
    std::vector<kp::FabInput> files;
    std::string               packed, problems; // kp_project_pack, kp_project_check
};

extern "C" int32_t kp_data_is_zip( const char* data, size_t length )
{
    return data && kp::LooksLikeZip( data, length ) ? 1 : 0;
}


extern "C" kp_fab_input* kp_project_unpack( const char* data, size_t length, char* error, size_t error_size )
{
    auto        out = std::make_unique<kp_fab_input>();
    std::string text;

    try
    {
        if( data && kp::UnpackProject( data, length, out->files, text ) )
            return out.release();
    }
    catch( const std::bad_alloc& )
    {
        text = kp::Tr( "The file is too large for a project." );
    }

    copyError( error, error_size, text );
    return nullptr;
}


extern "C" kp_fab_input* kp_project_new( const char* name, const char* fallback )
{
    auto out = std::make_unique<kp_fab_input>();
    out->files = kp::NewProjectFiles( kp::ProjectFileName( name ? name : "", fallback && *fallback ? fallback : "Project" ) );
    return out.release();
}


extern "C" kp_fab_input* kp_project_new_board( const kp_fab_input* files )
{
    auto out = std::make_unique<kp_fab_input>();
    out->files = { kp::NewBoardFile( files ? files->files : std::vector<kp::FabInput>(), kp_sch_guess_root( files ) ) };
    return out.release();
}


extern "C" const char* kp_project_pack( kp_fab_input* files, const char* date, size_t* length, char* error, size_t error_size )
{
    std::string text;

    if( length )
        *length = 0;

    if( !files )
        return nullptr;

    try
    {
        if( kp::PackProject( files->files, date ? date : "", files->packed, text ) )
        {
            if( length )
                *length = files->packed.size();

            return files->packed.data();
        }
    }
    catch( const std::bad_alloc& )
    {
        text = kp::Tr( "The file is too large for a project." );
    }

    copyError( error, error_size, text );
    return nullptr;
}


extern "C" const char* kp_project_check( kp_fab_input* files )
{
    if( !files )
        return "";

    files->problems.clear();

    for( const std::string& line : kp::CheckProject( files->files ) )
        files->problems += ( files->problems.empty() ? "" : "\n" ) + line;

    return files->problems.c_str();
}


extern "C" int32_t kp_data_is_fab( const char* data, size_t length )
{
    if( !data || length == 0 )
        return 0;

    return kp::LooksLikeGerber( data, length ) || kp::LooksLikeExcellon( data, length ) || kp::LooksLikeZip( data, length )
                   ? 1
                   : 0;
}

extern "C" kp_fab_input* kp_fab_input_new( void )
{
    return new( std::nothrow ) kp_fab_input();
}

extern "C" void kp_fab_input_add( kp_fab_input* input, const char* name, const char* data, size_t length )
{
    if( !input || !data )
        return;

    try
    {
        input->files.push_back( { name ? name : "", std::string( data, length ) } );
    }
    catch( const std::bad_alloc& )
    {
    }
}

extern "C" void kp_fab_input_free( kp_fab_input* input )
{
    delete input;
}

extern "C" int32_t kp_fab_input_count( const kp_fab_input* input )
{
    return input ? (int32_t) input->files.size() : 0;
}

extern "C" const char* kp_fab_input_name( const kp_fab_input* input, int32_t index )
{
    if( !input || index < 0 || index >= (int32_t) input->files.size() )
        return "";

    return input->files[(size_t) index].name.c_str();
}

extern "C" const char* kp_fab_input_data( const kp_fab_input* input, int32_t index, size_t* length )
{
    if( !input || index < 0 || index >= (int32_t) input->files.size() )
    {
        if( length )
            *length = 0;

        return "";
    }

    const std::string& d = input->files[(size_t) index].data;

    if( length )
        *length = d.size();

    return d.c_str();
}

extern "C" int32_t kp_data_eagle_kind( const char* data, size_t length )
{
    switch( kp::EagleFileKind( data, length ) )
    {
    case kp::EagleKind::BOARD: return KP_EAGLE_BOARD;
    case kp::EagleKind::SCHEMATIC: return KP_EAGLE_SCHEMATIC;
    case kp::EagleKind::LIBRARY: return KP_EAGLE_LIBRARY;
    default: return KP_EAGLE_NONE;
    }
}

extern "C" kp_fab_input* kp_eagle_convert( const char* data, size_t length, const char* base_name, char* error,
                                           size_t error_size )
{
    std::string base = base_name && *base_name ? base_name : "eagle";

    try
    {
        std::vector<std::string> warnings;
        kp::EagleKind            kind = kp::EagleFileKind( data, length );
        auto                     out = std::make_unique<kp_fab_input>();

        if( kind == kp::EagleKind::BOARD )
        {
            out->files.push_back( { base + ".kicad_pcb", kp::EagleBoardToKicad( data, length, warnings ) } );
        }
        else if( kind == kp::EagleKind::SCHEMATIC )
        {
            for( kp::SchFile& f : kp::EagleSchematicToKicad( data, length, base, warnings ) )
                out->files.push_back( { f.name, std::move( f.data ) } );
        }
        else
        {
            copyError( error, error_size, kp::Tr( "This is not an Eagle board or schematic" ) );
            return nullptr;
        }

        return out.release();
    }
    catch( const kp::ParseError& e )
    {
        copyError( error, error_size, kp::TrF( "The file could not be read: {0}", { e.what() } ) );
    }
    catch( const std::bad_alloc& )
    {
        copyError( error, error_size, kp::Tr( "Out of memory (the board is too large)" ) );
    }
    catch( const std::exception& e )
    {
        copyError( error, error_size, kp::TrF( "Error: {0}", { e.what() } ) );
    }

    return nullptr;
}

extern "C" kp_board* kp_board_load_fab( const kp_fab_input* input, char* error, size_t error_size )
{
    if( !input || input->files.empty() )
    {
        copyError( error, error_size, kp::Tr( "The file is empty" ) );
        return nullptr;
    }

    return buildWith( [&]( kp_board& aBoard ) { kp::LoadFabFiles( aBoard.board, input->files ); }, false, error,
                      error_size );
}

extern "C" int32_t kp_board_is_fab( const kp_board* board )
{
    return board && !board->sch && board->board.generator == "gerber" ? 1 : 0;
}


extern "C" int32_t kp_board_kind( const kp_board* board )
{
    if( !board )
        return KP_KIND_PCB;

    if( board->sch )
        return KP_KIND_SCHEMATIC;

    return board->board.generator == "gerber" ? KP_KIND_GERBER : KP_KIND_PCB;
}


extern "C" void kp_board_background( const kp_board* board, float* rgba )
{
    if( !rgba )
        return;

    if( board && board->sch )
    {
        // KiCad's default schematic paper colour
        rgba[0] = 245 / 255.0f;
        rgba[1] = 244 / 255.0f;
        rgba[2] = 239 / 255.0f;
        rgba[3] = 1.0f;
        return;
    }

    for( int i = 0; i < 4; ++i )
        rgba[i] = kp::BACKGROUND_COLOR[(size_t) i];
}


extern "C" int32_t kp_data_is_schematic( const char* data, size_t length )
{
    if( data && kp::EagleFileKind( data, length ) == kp::EagleKind::SCHEMATIC )
        return 1;

    return data && kp::LooksLikeSchematic( data, length ) ? 1 : 0;
}


static kp_board* buildSheet( std::shared_ptr<const kp::Schematic> aSch, int32_t aSheet, char* error,
                             size_t error_size )
{
    if( aSheet < 0 || aSheet >= (int32_t) aSch->sheets.size() )
        aSheet = 0;

    return buildWith(
            [&]( kp_board& b )
            {
                b.sch = aSch;
                b.sheet = aSheet;
                b.board = kp::Board();
                b.board.nets.push_back( std::string() );
            },
            false, error, error_size );
}


extern "C" int32_t kp_sch_guess_root( const kp_fab_input* files )
{
    if( !files )
        return -1;

    auto lower = []( std::string s )
    {
        for( char& c : s )
            c = (char) std::tolower( (unsigned char) c );

        return s;
    };

    auto base = [&]( const std::string& path )
    {
        size_t slash = path.find_last_of( "/\\" );
        return lower( slash == std::string::npos ? path : path.substr( slash + 1 ) );
    };

    auto stem = [&]( const std::string& path )
    {
        std::string b = base( path );
        size_t      dot = b.rfind( '.' );
        return dot == std::string::npos ? b : b.substr( 0, dot );
    };

    std::vector<int>      candidates;
    std::set<std::string> referenced, projects;
    std::vector<int>      refCount( files->files.size(), 0 );

    for( size_t i = 0; i < files->files.size(); ++i )
    {
        const kp::FabInput& f = files->files[i];
        std::string         b = base( f.name );

        if( b.size() > 10 && b.compare( b.size() - 10, 10, ".kicad_pro" ) == 0 )
            projects.insert( stem( f.name ) );

        if( kp::EagleFileKind( f.data.data(), f.data.size() ) == kp::EagleKind::SCHEMATIC )
        {
            candidates.push_back( (int) i );
            continue;
        }

        if( !kp::LooksLikeSchematic( f.data.data(), f.data.size() ) )
            continue;

        candidates.push_back( (int) i );

        // sheet files this one refers to: (property "Sheetfile" "x.kicad_sch") or "Sheet file"
        for( const char* key : { "\"Sheetfile\"", "\"Sheet file\"" } )
        {
            for( size_t p = f.data.find( key ); p != std::string::npos; p = f.data.find( key, p + 1 ) )
            {
                size_t q1 = f.data.find( '"', p + std::strlen( key ) );
                size_t q2 = q1 == std::string::npos ? q1 : f.data.find( '"', q1 + 1 );

                if( q2 != std::string::npos && q2 - q1 < 1024 )
                {
                    referenced.insert( base( f.data.substr( q1 + 1, q2 - q1 - 1 ) ) );
                    refCount[i]++;
                }
            }
        }
    }

    if( candidates.empty() )
        return -1;

    int best = -1;

    for( int c : candidates )
    {
        const std::string& name = files->files[(size_t) c].name;

        if( referenced.count( base( name ) ) )
            continue;

        // the project's own schematic first, then the one with the most sub-sheets
        auto score = [&]( int i ) { return std::make_pair( projects.count( stem( files->files[(size_t) i].name ) ) ? 1 : 0, refCount[(size_t) i] ); };

        if( best < 0 || score( c ) > score( best ) )
            best = c;
    }

    return best >= 0 ? best : candidates.front();
}


extern "C" kp_board* kp_board_load_sch( const kp_fab_input* files, int32_t root, int32_t sheet, char* error,
                                        size_t error_size )
{
    if( !files || files->files.empty() || root < 0 || root >= (int32_t) files->files.size() )
    {
        copyError( error, error_size, kp::Tr( "The file is empty" ) );
        return nullptr;
    }

    auto sch = std::make_shared<kp::Schematic>();

    try
    {
        const kp::FabInput& rootFile = files->files[(size_t) root];

        if( kp::EagleFileKind( rootFile.data.data(), rootFile.data.size() ) == kp::EagleKind::SCHEMATIC )
        {
            // the Eagle file holds every sheet; the other files are not needed
            std::string base = rootFile.name;
            size_t      slash = base.find_last_of( "/\\" );

            if( slash != std::string::npos )
                base = base.substr( slash + 1 );

            if( base.rfind( '.' ) != std::string::npos )
                base = base.substr( 0, base.rfind( '.' ) );

            kp::LoadEagleSchematic( *sch, rootFile.data.data(), rootFile.data.size(), base );
        }
        else
        {
            std::vector<kp::SchFile> in;

            for( const kp::FabInput& f : files->files )
                in.push_back( { f.name, f.data } );

            kp::LoadSchematic( *sch, in, (size_t) root );
        }
    }
    catch( const kp::ParseError& e )
    {
        copyError( error, error_size, kp::TrF( "The file could not be read: {0}", { e.what() } ) );
        return nullptr;
    }
    catch( const std::bad_alloc& )
    {
        copyError( error, error_size, kp::Tr( "Out of memory (the board is too large)" ) );
        return nullptr;
    }
    catch( const std::exception& e )
    {
        copyError( error, error_size, kp::TrF( "Error: {0}", { e.what() } ) );
        return nullptr;
    }

    return buildSheet( sch, sheet, error, error_size );
}


extern "C" kp_board* kp_board_sch_open_sheet( const kp_board* board, int32_t sheet, char* error, size_t error_size )
{
    if( !board || !board->sch )
    {
        copyError( error, error_size, kp::Tr( "Not a schematic" ) );
        return nullptr;
    }

    return buildSheet( board->sch, sheet, error, error_size );
}


extern "C" int32_t kp_sch_sheet_count( const kp_board* board )
{
    return board && board->sch ? (int32_t) board->sch->sheets.size() : 0;
}


extern "C" int32_t kp_sch_current_sheet( const kp_board* board )
{
    return board && board->sch ? board->sheet : -1;
}


extern "C" void kp_sch_sheet_info( const kp_board* board, int32_t sheet, kp_sheet_info* out )
{
    if( !out )
        return;

    *out = kp_sheet_info { -1, -1, 0, 0 };

    if( !board || !board->sch || sheet < 0 || sheet >= (int32_t) board->sch->sheets.size() )
        return;

    const kp::SheetNode& n = board->sch->sheets[(size_t) sheet];
    out->parent = n.parent;
    out->sheet_item = n.sheetItem;
    out->child_count = (int32_t) n.children.size();
    out->depth = 0;

    for( int p = n.parent; p >= 0; p = board->sch->sheets[(size_t) p].parent )
        ++out->depth;
}


extern "C" const char* kp_sch_sheet_name( const kp_board* board, int32_t sheet )
{
    if( !board || !board->sch || sheet < 0 || sheet >= (int32_t) board->sch->sheets.size() )
        return "";

    return board->sch->sheets[(size_t) sheet].name.c_str();
}


extern "C" const char* kp_sch_sheet_page( const kp_board* board, int32_t sheet )
{
    if( !board || !board->sch || sheet < 0 || sheet >= (int32_t) board->sch->sheets.size() )
        return "";

    return board->sch->sheets[(size_t) sheet].page.c_str();
}


extern "C" const char* kp_sch_sheet_file( const kp_board* board, int32_t sheet )
{
    if( !board || !board->sch || sheet < 0 || sheet >= (int32_t) board->sch->sheets.size() )
        return "";

    const kp::SheetNode& n = board->sch->sheets[(size_t) sheet];
    return n.screen >= 0 ? board->sch->screens[(size_t) n.screen].fileName.c_str() : "";
}


extern "C" int32_t kp_sch_sheet_for_item( const kp_board* board, int32_t sheet_item )
{
    if( !board || !board->sch )
        return -1;

    for( int c : board->sch->sheets[(size_t) board->sheet].children )
    {
        if( board->sch->sheets[(size_t) c].sheetItem == sheet_item )
            return c;
    }

    return -1;
}


extern "C" int32_t kp_sch_missing_count( const kp_board* board )
{
    return board && board->sch ? (int32_t) board->sch->missingFiles.size() : 0;
}


extern "C" const char* kp_sch_missing_file( const kp_board* board, int32_t index )
{
    if( !board || !board->sch || index < 0 || index >= (int32_t) board->sch->missingFiles.size() )
        return "";

    return board->sch->missingFiles[(size_t) index].c_str();
}


static kp_board* buildWith( const std::function<void( kp_board& )>& aLoader, bool aConnectivity, char* error,
                            size_t error_size )
{
    kp_board* b = new( std::nothrow ) kp_board();

    if( !b )
    {
        copyError( error, error_size, kp::Tr( "Out of memory" ) );
        return nullptr;
    }

    try
    {
        using clock = std::chrono::steady_clock;
        auto t0 = clock::now();

        aLoader( *b );

        auto t1 = clock::now();

        if( b->sch )
            kp::BuildSchematicMesh( *b->sch, b->sheet, b->mesh );
        else
            kp::BuildMesh( b->board, b->mesh );

        auto t2 = clock::now();

        kp::Connectivity conn;

        if( aConnectivity )
            kp::ComputeConnectivity( b->board, conn );

        b->airwires.reserve( conn.airwires.size() * 4 );

        for( const kp::Airwire& a : conn.airwires )
        {
            b->airwires.push_back( (float) a.a.x );
            b->airwires.push_back( (float) a.a.y );
            b->airwires.push_back( (float) a.b.x );
            b->airwires.push_back( (float) a.b.y );
        }

        auto t3 = clock::now();
        b->stats.unconnected = (int32_t) conn.airwires.size();
        b->stats.conn_ms = std::chrono::duration<double, std::milli>( t3 - t2 ).count();

        kp::BoardStats s = b->board.Stats();
        kp_stats&      o = b->stats;
        o.footprints = s.footprints;
        o.pads = s.pads;
        o.tracks = s.tracks;
        o.arcs = s.arcs;
        o.vias = s.vias;
        o.zones = s.zones;
        o.keepouts = s.keepouts;
        o.nets = s.nets;
        o.copper_layers = s.copperLayers;
        o.graphics = s.graphics;
        o.texts = s.texts;
        o.holes = s.holes;
        o.width_mm = s.widthMM;
        o.height_mm = s.heightMM;
        o.thickness_mm = b->board.thickness;
        o.file_version = b->board.version;
        o.warning_count = (int32_t) b->board.warnings.size();
        o.vertex_count = (int64_t) ( b->mesh.vertices.size() / 2 );
        o.triangle_count = (int64_t) ( b->mesh.indices.size() / 3 );
        o.parse_ms = std::chrono::duration<double, std::milli>( t1 - t0 ).count();
        o.mesh_ms = std::chrono::duration<double, std::milli>( t2 - t1 ).count();

        if( b->sch )
        {
            // schematic: symbols, pins, size of the page
            const kp::SheetNode& node = b->sch->sheets[(size_t) b->sheet];
            const kp::SchScreen& sc = b->sch->screens[(size_t) node.screen];
            o.footprints = (int32_t) sc.symbols.size();
            o.pads = kp::SchematicPinBase( *b->sch, sc ).back();
            o.tracks = 0;

            for( const kp::SchLine& l : sc.lines )
                o.tracks += l.kind == kp::SchLine::WIRE ? 1 : 0;

            o.graphics = (int32_t) ( sc.graphics.size() + sc.texts.size() );
            o.texts = (int32_t) sc.labels.size();
            o.copper_layers = 0;
            o.nets = 0;

            for( const kp::SchNet& n : b->sch->nets )
                o.nets += n.bus ? 0 : 1;

            o.width_mm = sc.paperW;
            o.height_mm = sc.paperH;
            o.file_version = sc.version;
            o.warning_count = (int32_t) b->sch->warnings.size();
            const kp::TitleBlock& t = b->sch->screens[0].titleBlock;
            b->board.generator = sc.generator;
            b->board.generatorVersion = sc.generatorVersion;
            b->board.titleBlock["TITLE"] = t.title;
            b->board.titleBlock["REVISION"] = t.rev;
            b->board.titleBlock["COMPANY"] = t.company;
            b->board.titleBlock["ISSUE_DATE"] = t.date;
            b->board.warnings = b->sch->warnings;
        }

        auto tb = [&]( const char* k ) -> std::string
        {
            auto it = b->board.titleBlock.find( k );
            return it == b->board.titleBlock.end() ? std::string() : it->second;
        };

        b->strings[KP_STR_GENERATOR] = b->board.generator;
        b->strings[KP_STR_GENERATOR_VERSION] = b->board.generatorVersion;
        b->strings[KP_STR_TITLE] = tb( "TITLE" );
        b->strings[KP_STR_REVISION] = tb( "REVISION" );
        b->strings[KP_STR_COMPANY] = tb( "COMPANY" );
        b->strings[KP_STR_DATE] = tb( "ISSUE_DATE" );
    }
    catch( const kp::ParseError& e )
    {
        copyError( error, error_size, kp::TrF( "The file could not be read: {0}", { e.what() } ) );
        delete b;
        return nullptr;
    }
    catch( const std::bad_alloc& )
    {
        copyError( error, error_size, kp::Tr( "Out of memory (the board is too large)" ) );
        delete b;
        return nullptr;
    }
    catch( const std::exception& e )
    {
        copyError( error, error_size, kp::TrF( "Error: {0}", { e.what() } ) );
        delete b;
        return nullptr;
    }

    return b;
}


extern "C" void kp_board_free( kp_board* board )
{
    delete board;
}


extern "C" void kp_board_stats( const kp_board* board, kp_stats* out )
{
    if( board && out )
        *out = board->stats;
}


extern "C" const char* kp_board_string( const kp_board* board, int32_t key )
{
    if( !board || key < 0 || key >= 6 )
        return "";

    return board->strings[key].c_str();
}


extern "C" const char* kp_board_warning( const kp_board* board, int32_t index )
{
    if( !board || index < 0 || index >= (int32_t) board->board.warnings.size() )
        return "";

    return board->board.warnings[(size_t) index].c_str();
}


extern "C" int32_t kp_board_slot_count( const kp_board* board )
{
    return board ? (int32_t) board->mesh.slots.size() : 0;
}


extern "C" void kp_board_slot_info( const kp_board* board, int32_t slot, kp_slot_info* out )
{
    if( !board || !out || slot < 0 || slot >= (int32_t) board->mesh.slots.size() )
        return;

    const kp::Slot& s = board->mesh.slots[(size_t) slot];
    out->kind = s.kind;
    out->side = s.side;
    out->sort_front = s.sortFront;
    out->sort_back = s.sortBack;
    out->r = s.color[0];
    out->g = s.color[1];
    out->b = s.color[2];
    out->a = s.color[3];
    out->default_visible = s.defaultVisible ? 1 : 0;
    out->index_count = s.indexCount;
    out->parent_slot = s.parentSlot;
    out->view_side = s.viewSide;
}


extern "C" const char* kp_board_slot_name( const kp_board* board, int32_t slot )
{
    if( !board || slot < 0 || slot >= (int32_t) board->mesh.slots.size() )
        return "";

    return board->mesh.slots[(size_t) slot].name.c_str();
}


extern "C" const char* kp_board_slot_display( const kp_board* board, int32_t slot )
{
    if( !board || slot < 0 || slot >= (int32_t) board->mesh.slots.size() )
        return "";

    return board->mesh.slots[(size_t) slot].display.c_str();
}


extern "C" int32_t kp_board_group_count( const kp_board* board )
{
    return board ? (int32_t) board->mesh.groups.size() : 0;
}


extern "C" void kp_board_group( const kp_board* board, int32_t index, kp_group* out )
{
    if( !board || !out || index < 0 || index >= (int32_t) board->mesh.groups.size() )
        return;

    const kp::DrawGroup& g = board->mesh.groups[(size_t) index];
    out->slot = g.slot;
    out->kind = (int32_t) g.kind;
    out->r = g.color[0];
    out->g = g.color[1];
    out->b = g.color[2];
    out->a = g.color[3];
    out->index_start = g.indexStart;
    out->index_count = g.indexCount;
    out->min_zoom = g.minZoom;
}


extern "C" int32_t kp_board_group_parts( const kp_board* board, int32_t index, kp_mesh_part* out, int32_t max_out )
{
    if( !board || index < 0 || index >= (int32_t) board->mesh.groups.size() )
        return 0;

    const kp::DrawGroup& g = board->mesh.groups[(size_t) index];

    for( uint32_t k = 0; out && k < g.partCount && k < (uint32_t) std::max( max_out, 0 ); ++k )
    {
        const kp::DrawPart& p = board->mesh.parts[(size_t) g.partStart + k];
        out[k] = { p.indexStart, p.indexCount, p.x0, p.y0, p.x1, p.y1, p.detail };
    }

    return (int32_t) g.partCount;
}


extern "C" int32_t kp_board_group_runs( const kp_board* board, int32_t index, double x0, double y0, double x1, double y1,
                                        double zoom, uint32_t* out, int32_t max_runs )
{
    if( !board || index < 0 || index >= (int32_t) board->mesh.groups.size() )
        return 0;

    const kp::DrawGroup& g = board->mesh.groups[(size_t) index];
    int32_t              runs = 0;
    uint32_t             end = 0;

    auto add = [&]( uint32_t aStart, uint32_t aCount )
    {
        if( runs == 0 || aStart != end )
        {
            if( out && runs < max_runs )
            {
                out[2 * runs] = aStart;
                out[2 * runs + 1] = 0;
            }

            ++runs;
        }

        if( out && runs <= max_runs )
            out[2 * runs - 1] += aCount;

        end = aStart + aCount;
    };

    if( g.partCount == 0 && g.indexCount )
        add( g.indexStart, g.indexCount );

    for( uint32_t k = 0; k < g.partCount; ++k )
    {
        const kp::DrawPart& p = board->mesh.parts[(size_t) g.partStart + k];

        if( p.x0 <= x1 && p.x1 >= x0 && p.y0 <= y1 && p.y1 >= y0 && ( p.detail <= 0 || p.detail * zoom >= 0.5 ) )
            add( p.indexStart, p.indexCount );
    }

    return runs;
}


extern "C" const float* kp_board_vertices( const kp_board* board, size_t* count )
{
    if( count )
        *count = board ? board->mesh.vertices.size() : 0;

    return board && !board->mesh.vertices.empty() ? board->mesh.vertices.data() : nullptr;
}


extern "C" const uint32_t* kp_board_indices( const kp_board* board, size_t* count )
{
    if( count )
        *count = board ? board->mesh.indices.size() : 0;

    return board && !board->mesh.indices.empty() ? board->mesh.indices.data() : nullptr;
}


extern "C" void kp_board_release_mesh( kp_board* board )
{
    // schematic sheets are picked by their triangles, so they keep the mesh
    if( !board || board->sch )
        return;

    std::vector<float>().swap( board->mesh.vertices );
    std::vector<uint32_t>().swap( board->mesh.indices );
}


extern "C" void kp_board_bounds( const kp_board* board, double* min_x, double* min_y, double* max_x,
                                 double* max_y )
{
    if( !board )
        return;

    const kp::BBox& b = board->mesh.bounds;

    if( min_x )
        *min_x = b.minX;
    if( min_y )
        *min_y = b.minY;
    if( max_x )
        *max_x = b.maxX;
    if( max_y )
        *max_y = b.maxY;
}


static kp::PickFilter makeFilter( const uint8_t* vis, int32_t count, uint32_t hidden, int32_t flipped )
{
    kp::PickFilter f;
    f.slotVisible = vis;
    f.slotCount = count;
    f.hiddenKinds = hidden;
    f.flipped = flipped != 0;
    return f;
}


extern "C" int32_t kp_board_pick( const kp_board* board, double x, double y, double tolerance,
                                  const uint8_t* slot_visible, int32_t slot_count, uint32_t hidden_kinds,
                                  int32_t flipped, kp_item* out, int32_t max_out )
{
    if( !board || !out || max_out <= 0 )
        return 0;

    std::vector<kp::PickHit> hits;

    if( board->sch )
    {
        kp::SchPick( *board->sch, board->sheet, board->mesh, const_cast<kp_board*>( board )->schPick, kp::Pt( x, y ),
                     tolerance, makeFilter( slot_visible, slot_count, hidden_kinds, flipped ), hits );

        for( kp::PickHit& h : hits )
            h.net = h.net + 1; // 0 = none, as for boards
    }
    else
    {
        kp::Pick( board->board, board->mesh, kp::Pt( x, y ), tolerance,
                  makeFilter( slot_visible, slot_count, hidden_kinds, flipped ), hits );
    }

    int32_t n = 0;

    for( const kp::PickHit& h : hits )
    {
        if( n >= max_out )
            break;

        out[n].type = (int32_t) h.type;
        out[n].index = h.index;
        out[n].footprint = h.footprint;
        out[n].net = h.net;
        out[n].layer = h.layer;
        ++n;
    }

    return n;
}


/// Rectangle pick for a schematic board (same arguments as kp_board_pick_rect).
extern "C" int32_t kp_sch_pick_rect_impl( const kp_board* board, double x0, double y0, double x1, double y1,
                                          int32_t inside, const uint8_t* slot_visible, int32_t slot_count,
                                          uint32_t hidden_kinds, int32_t flipped, kp_item* out, int32_t max_out )
{
    if( !board || !board->sch )
        return 0;

    std::vector<kp::PickHit> hits = kp::SchPickRect( *board->sch, board->sheet, board->mesh, x0, y0, x1, y1,
                                                     inside != 0,
                                                     makeFilter( slot_visible, slot_count, hidden_kinds, flipped ) );
    const int32_t            total = (int32_t) hits.size();

    if( out && max_out > 0 )
    {
        const int32_t n = std::min( total, max_out );

        for( int32_t i = 0; i < n; ++i )
        {
            out[i].type = (int32_t) hits[(size_t) i].type;
            out[i].index = hits[(size_t) i].index;
            out[i].footprint = hits[(size_t) i].footprint;
            out[i].net = hits[(size_t) i].net + 1; // 0 = none, as for boards
            out[i].layer = hits[(size_t) i].layer;
        }
    }

    return total;
}


static kp::ItemList boardItems( const kp_item* items, int32_t count )
{
    kp::ItemList out;

    for( int32_t i = 0; items && i < count; ++i )
        out.emplace_back( (kp::ItemType) items[i].type, items[i].index );

    return out;
}


static int32_t writeHits( const std::vector<kp::PickHit>& hits, kp_item* out, int32_t max_out )
{
    int32_t n = 0;

    for( const kp::PickHit& h : hits )
    {
        if( n < max_out )
        {
            out[n].type = (int32_t) h.type;
            out[n].index = h.index;
            out[n].footprint = h.footprint;
            out[n].net = h.net;
            out[n].layer = h.layer;
        }

        ++n;
    }

    return n;
}


extern "C" int32_t kp_board_pick_rect( const kp_board* board, double x0, double y0, double x1, double y1,
                                       int32_t inside, const uint8_t* slot_visible, int32_t slot_count,
                                       uint32_t hidden_kinds, int32_t flipped, kp_item* out, int32_t max_out )
{
    if( !board || !out || max_out <= 0 )
        return 0;

    kp::BBox r;
    r.add( kp::Pt( x0, y0 ) );
    r.add( kp::Pt( x1, y1 ) );

    if( board->sch )
    {
        const int32_t total = kp_sch_pick_rect_impl( board, x0, y0, x1, y1, inside, slot_visible, slot_count,
                                                     hidden_kinds, flipped, out, max_out );
        return std::min( total, max_out );
    }

    std::vector<kp::PickHit> hits;

    kp::PickRect( board->board, board->mesh, r, inside != 0, makeFilter( slot_visible, slot_count, hidden_kinds, flipped ),
                  hits );
    return std::min( writeHits( hits, out, max_out ), max_out );
}


extern "C" int32_t kp_board_selection_centre( const kp_board* board, const kp_item* items, int32_t count, double* x,
                                              double* y )
{
    if( !board || board->sch || !x || !y )
        return 0;

    kp::Pt c;

    if( !kp::SelectionCentre( board->board, board->mesh, boardItems( items, count ), c ) )
        return 0;

    *x = c.x;
    *y = c.y;
    return 1;
}


extern "C" int32_t kp_board_items_since( const kp_board* board, int32_t first, kp_item* out, int32_t max_out )
{
    if( !board || first < 0 )
        return 0;

    if( board->sch )
    {
        if( board->sheet < 0 || board->sheet >= (int) board->sch->sheets.size() )
            return 0;

        const kp::SheetNode& node = board->sch->sheets[(size_t) board->sheet];

        if( node.screen < 0 || node.screen >= (int) board->sch->screens.size() )
            return 0;

        const kp::SchScreen& sc = board->sch->screens[(size_t) node.screen];
        int32_t              n = 0;

        auto takeSch = [&]( kp::ItemType aType, int aIndex, int aParse )
        {
            if( aParse < 0 || aParse >= (int) board->docMap.size() || board->docMap[(size_t) aParse] < first )
                return;

            if( out && n < max_out )
            {
                out[n].type = (int32_t) aType;
                out[n].index = (int32_t) aIndex;
                out[n].footprint = -1;
                out[n].net = kp::SchItemNet( *board->sch, board->sheet, aType, aIndex ) + 1;
                out[n].layer = -1;
            }

            ++n;
        };

        for( size_t i = 0; i < sc.symbols.size(); ++i )
            takeSch( kp::ItemType::SCH_SYMBOL, (int) i, sc.symbols[i].item );

        for( size_t i = 0; i < sc.lines.size(); ++i )
            takeSch( kp::ItemType::SCH_WIRE, (int) i, sc.lines[i].item );

        for( size_t i = 0; i < sc.junctions.size(); ++i )
            takeSch( kp::ItemType::SCH_JUNCTION, (int) i, sc.junctions[i].item );

        for( size_t i = 0; i < sc.labels.size(); ++i )
            takeSch( kp::ItemType::SCH_LABEL, (int) i, sc.labels[i].item );

        for( size_t i = 0; i < sc.sheets.size(); ++i )
            takeSch( kp::ItemType::SCH_SHEET, (int) i, sc.sheets[i].item );

        int noteIdx = 0;

        for( size_t i = 0; i < sc.texts.size(); ++i, ++noteIdx )
            takeSch( kp::ItemType::SCH_NOTE, noteIdx, sc.texts[i].item );

        for( size_t i = 0; i < sc.graphics.size(); ++i, ++noteIdx )
            takeSch( kp::ItemType::SCH_NOTE, noteIdx, sc.graphics[i].item );

        for( size_t i = 0; i < sc.images.size(); ++i, ++noteIdx )
            takeSch( kp::ItemType::SCH_NOTE, noteIdx, sc.images[i].item );

        for( size_t i = 0; i < sc.noConnects.size(); ++i, ++noteIdx )
            takeSch( kp::ItemType::SCH_NOTE, noteIdx, sc.noConnects[i].item );

        for( size_t i = 0; i < sc.busEntries.size(); ++i, ++noteIdx )
            takeSch( kp::ItemType::SCH_NOTE, noteIdx, sc.busEntries[i].item );

        return n;
    }

    const kp::Board& b = board->board;
    int32_t          n = 0;

    auto take = [&]( kp::ItemType aType, size_t aIndex, int aParse, int aFootprint, int aNet, int aLayer )
    {
        if( aParse < 0 || aParse >= (int) board->docMap.size() || board->docMap[(size_t) aParse] < first )
            return;

        if( out && n < max_out )
        {
            out[n].type = (int32_t) aType;
            out[n].index = (int32_t) aIndex;
            out[n].footprint = aFootprint;
            out[n].net = aNet;
            out[n].layer = aLayer;
        }

        ++n;
    };

    for( size_t i = 0; i < b.footprints.size(); ++i )
        take( kp::ItemType::FOOTPRINT, i, b.footprints[i].docItem, (int) i, 0, b.footprints[i].layer );

    for( size_t i = 0; i < b.tracks.size(); ++i )
        take( kp::ItemType::TRACK, i, b.tracks[i].docItem, -1, b.tracks[i].net, b.tracks[i].layer );

    for( size_t i = 0; i < b.arcs.size(); ++i )
        take( kp::ItemType::ARC, i, b.arcs[i].docItem, -1, b.arcs[i].net, b.arcs[i].layer );

    for( size_t i = 0; i < b.vias.size(); ++i )
        take( kp::ItemType::VIA, i, b.vias[i].docItem, -1, b.vias[i].net, b.vias[i].layerA );

    for( size_t i = 0; i < b.zones.size(); ++i )
    {
        if( b.zones[i].footprint < 0 )
            take( kp::ItemType::ZONE, i, b.zones[i].docItem, -1, b.zones[i].net,
                  b.zones[i].layers.empty() ? -1 : b.zones[i].layers[0] );
    }

    for( size_t i = 0; i < b.shapes.size(); ++i )
    {
        if( b.shapes[i].footprint < 0 && !b.shapes[i].decoration )
            take( kp::ItemType::SHAPE, i, b.shapes[i].docItem, -1, b.shapes[i].net, b.shapes[i].layer );
    }

    for( size_t i = 0; i < b.texts.size(); ++i )
    {
        if( b.texts[i].footprint < 0 )
            take( kp::ItemType::TEXT, i, b.texts[i].docItem, -1, 0, b.texts[i].layer );
    }

    return n;
}


extern "C" int32_t kp_board_snap( const kp_board* board, double x, double y, double tolerance,
                                  const uint8_t* slot_visible, int32_t slot_count, double* out_x,
                                  double* out_y )
{
    if( !board )
        return 0;

    kp::Pt p;

    if( !kp::Snap( board->board, kp::Pt( x, y ), tolerance, makeFilter( slot_visible, slot_count, 0, 0 ), p ) )
        return 0;

    if( out_x )
        *out_x = p.x;
    if( out_y )
        *out_y = p.y;

    return 1;
}


extern "C" const char* kp_board_item_info( kp_board* board, const kp_item* item )
{
    if( !board || !item )
        return "";

    if( board->sch )
        board->infoScratch = kp::SchItemInfo( *board->sch, board->sheet, (kp::ItemType) item->type, item->index );
    else
        board->infoScratch = kp::ItemInfo( board->board, board->mesh, (kp::ItemType) item->type, item->index );

    return board->infoScratch.c_str();
}


extern "C" const char* kp_board_net_info( kp_board* board, int32_t net )
{
    if( !board )
        return "";

    if( board->sch )
        board->infoScratch = kp::SchNetInfo( *board->sch, board->sheet, net - 1 );
    else
        board->infoScratch = kp::NetInfo( board->board, net );

    return board->infoScratch.c_str();
}


extern "C" int32_t kp_board_item_bounds( const kp_board* board, const kp_item* item, int32_t whole_net,
                                         double* min_x, double* min_y, double* max_x, double* max_y )
{
    if( !board || !item )
        return 0;

    kp::BBox b;

    if( board->sch )
        b = whole_net ? kp::SchNetBounds( *board->sch, board->sheet, board->mesh, item->net - 1 )
                      : kp::SchItemBounds( *board->sch, board->sheet, board->mesh, (kp::ItemType) item->type, item->index );
    else
        b = whole_net ? kp::NetBounds( board->board, item->net )
                      : kp::ItemBounds( board->board, board->mesh, (kp::ItemType) item->type, item->index );

    if( !b.valid() )
        return 0;

    if( min_x )
        *min_x = b.minX;
    if( min_y )
        *min_y = b.minY;
    if( max_x )
        *max_x = b.maxX;
    if( max_y )
        *max_y = b.maxY;

    return 1;
}


extern "C" int32_t kp_board_item_ranges( kp_board* board, const kp_item* item, int32_t whole_net,
                                         kp_range* out, int32_t max_out )
{
    if( !board || !item )
        return 0;

    const kp_item& k = board->rangeKey;
    bool same = k.type == item->type && k.index == item->index && k.net == item->net
                && board->rangeWholeNet == whole_net;

    if( !same )
    {
        if( board->sch )
            kp::SchHighlightRanges( *board->sch, board->sheet, board->mesh, (kp::ItemType) item->type, item->index,
                                    whole_net != 0, item->net - 1, board->rangeScratch );
        else
            kp::HighlightRanges( board->board, board->mesh, (kp::ItemType) item->type, item->index,
                                 whole_net != 0, item->net, board->rangeScratch );
        board->rangeKey = *item;
        board->rangeWholeNet = whole_net;
    }

    int32_t total = (int32_t) board->rangeScratch.size();

    if( out )
    {
        for( int32_t i = 0; i < total && i < max_out; ++i )
        {
            const kp::ItemRange& r = board->rangeScratch[(size_t) i];
            out[i].index_start = r.start;
            out[i].index_count = r.count;
            out[i].slot = r.slot;
            out[i].kind = r.kind;
        }
    }

    return total;
}


static const kp::SchScreen* schScreen( const kp_board* board )
{
    if( !board || !board->sch || board->sheet < 0 || board->sheet >= (int) board->sch->sheets.size() )
        return nullptr;

    int screen = board->sch->sheets[(size_t) board->sheet].screen;
    return screen < 0 ? nullptr : &board->sch->screens[(size_t) screen];
}


/// References and values of the symbols on a schematic board's sheet.
static void schSheetSymbols( const kp_board* board )
{
    kp_board*            b = const_cast<kp_board*>( board );
    const kp::SchScreen* sc = schScreen( board );

    if( !sc || b->schSheetSymbolRefs.size() == sc->symbols.size() )
        return;

    const kp::SheetNode& node = board->sch->sheets[(size_t) board->sheet];
    b->schSheetSymbolRefs.clear();
    b->schSheetSymbolValues.clear();

    for( const kp::SchSymbol& sym : sc->symbols )
    {
        std::string value;

        for( const kp::SchField& f : sym.fields )
        {
            if( f.name == "Value" )
                value = kp::DisplayNetName( board->sch->FieldValue( node, sym, f ) );
        }

        b->schSheetSymbolRefs.push_back( kp::SchematicShownReference( *board->sch, node, sym ) );
        b->schSheetSymbolValues.push_back( value );
    }
}


extern "C" int32_t kp_board_footprint_count( const kp_board* board )
{
    if( const kp::SchScreen* sc = schScreen( board ) )
        return (int32_t) sc->symbols.size();

    return board ? (int32_t) board->board.footprints.size() : 0;
}


extern "C" const char* kp_board_footprint_ref( const kp_board* board, int32_t index )
{
    if( board && board->sch )
    {
        schSheetSymbols( board );
        return index >= 0 && index < (int32_t) board->schSheetSymbolRefs.size() ? board->schSheetSymbolRefs[(size_t) index].c_str() : "";
    }

    if( !board || index < 0 || index >= (int32_t) board->board.footprints.size() )
        return "";

    return board->board.footprints[(size_t) index].reference.c_str();
}


extern "C" const char* kp_board_symbol_field( kp_board* board, int32_t index, const char* name )
{
    const kp::SchScreen* sc = schScreen( board );

    if( !sc || !name || index < 0 || index >= (int32_t) sc->symbols.size() )
        return "";

    const kp::SheetNode& node = board->sch->sheets[(size_t) board->sheet];
    const kp::SchSymbol& sym = sc->symbols[(size_t) index];
    board->schFieldText.clear();

    for( const kp::SchField& f : sym.fields )
    {
        if( f.name == name )
            board->schFieldText = board->sch->FieldValue( node, sym, f );
    }

    return board->schFieldText.c_str();
}


extern "C" const char* kp_board_footprint_value( const kp_board* board, int32_t index )
{
    if( board && board->sch )
    {
        schSheetSymbols( board );
        return index >= 0 && index < (int32_t) board->schSheetSymbolValues.size() ? board->schSheetSymbolValues[(size_t) index].c_str() : "";
    }

    if( !board || index < 0 || index >= (int32_t) board->board.footprints.size() )
        return "";

    return board->board.footprints[(size_t) index].value.c_str();
}


extern "C" int32_t kp_board_footprint_back( const kp_board* board, int32_t index )
{
    if( !board || index < 0 || index >= (int32_t) board->board.footprints.size() )
        return 0;

    return board->board.footprints[(size_t) index].back ? 1 : 0;
}


extern "C" int32_t kp_board_net_count( const kp_board* board )
{
    if( board && board->sch )
        return (int32_t) board->sch->nets.size() + 1;

    return board ? (int32_t) board->board.nets.size() : 0;
}


extern "C" const char* kp_board_net_name( const kp_board* board, int32_t net )
{
    kp_board* b = const_cast<kp_board*>( board );

    if( board && board->sch )
    {
        if( net <= 0 || net > (int32_t) board->sch->nets.size() )
            return "";

        if( b->netDisplay.size() != board->sch->nets.size() + 1 )
        {
            b->netDisplay.assign( 1, std::string() );

            for( const kp::SchNet& n : board->sch->nets )
                b->netDisplay.push_back( kp::DisplayNetName( n.name ) );
        }

        return b->netDisplay[(size_t) net].c_str();
    }

    if( !board || net < 0 || net >= (int32_t) board->board.nets.size() )
        return "";

    if( b->netDisplay.size() != b->board.nets.size() )
    {
        b->netDisplay.clear();

        for( const std::string& n : b->board.nets )
            b->netDisplay.push_back( kp::DisplayNetName( n ) );
    }

    return b->netDisplay[(size_t) net].c_str();
}


extern "C" int32_t kp_board_footprint_pose( const kp_board* board, int32_t index, double* x, double* y,
                                            double* angle )
{
    if( const kp::SchScreen* sc = schScreen( board ) )
    {
        if( index < 0 || index >= (int32_t) sc->symbols.size() )
            return 0;

        const kp::SchSymbol& sym = sc->symbols[(size_t) index];

        if( x )
            *x = sym.pos.x;
        if( y )
            *y = sym.pos.y;
        if( angle )
            *angle = 0;

        return 1;
    }

    if( !board || index < 0 || index >= (int32_t) board->board.footprints.size() )
        return 0;

    const kp::Footprint& f = board->board.footprints[(size_t) index];

    if( x )
        *x = f.pos.x;
    if( y )
        *y = f.pos.y;
    if( angle )
        *angle = f.angle;

    return 1;
}


extern "C" void kp_set_translations( const char* const* keys, const char* const* values, int32_t count )
{
    std::unordered_map<std::string, std::string> table;

    for( int32_t i = 0; keys && values && i < count; ++i )
    {
        if( keys[i] && values[i] )
            table[keys[i]] = values[i];
    }

    kp::SetTranslations( std::move( table ) );
}


extern "C" int32_t kp_board_footprint_pad_count( const kp_board* board, int32_t index )
{
    if( const kp::SchScreen* sc = schScreen( board ) )
    {
        if( index < 0 || index >= (int32_t) sc->symbols.size() )
            return 0;

        const kp::LibSymbol* lib = board->sch->Lib( *sc, sc->symbols[(size_t) index] );
        return lib ? (int32_t) lib->pins.size() : 0;
    }

    if( !board || index < 0 || index >= (int32_t) board->board.footprints.size() )
        return 0;

    return board->board.footprints[(size_t) index].padCount;
}


extern "C" int32_t kp_board_net_pad_count( const kp_board* board, int32_t net )
{
    if( board && board->sch )
        return net > 0 && net <= (int32_t) board->sch->nets.size() ? board->sch->nets[(size_t) net - 1].pinCount : 0;

    if( !board || net <= 0 )
        return 0;

    int32_t n = 0;

    for( const kp::Pad& p : board->board.pads )
        n += p.net == net;

    return n;
}


extern "C" double kp_board_track_width( const kp_board* board, const kp_item* item )
{
    if( !board || !item )
        return 0.0;

    if( item->type == KP_ITEM_TRACK && item->index >= 0 && item->index < (int32_t) board->board.tracks.size() )
        return board->board.tracks[(size_t) item->index].width;

    if( item->type == KP_ITEM_ARC && item->index >= 0 && item->index < (int32_t) board->board.arcs.size() )
        return board->board.arcs[(size_t) item->index].width;

    return 0.0;
}


extern "C" int32_t kp_board_via_geometry( const kp_board* board, int32_t index, double* size, double* drill )
{
    if( !board || index < 0 || index >= (int32_t) board->board.vias.size() )
        return 0;

    const kp::Via& v = board->board.vias[(size_t) index];

    if( size )
        *size = v.size;
    if( drill )
        *drill = v.drill;

    return 1;
}


extern "C" int32_t kp_board_airwire_count( const kp_board* board )
{
    return board ? (int32_t) ( board->airwires.size() / 4 ) : 0;
}


extern "C" const float* kp_board_airwires( const kp_board* board, size_t* count )
{
    if( count )
        *count = board ? board->airwires.size() : 0;

    return board && !board->airwires.empty() ? board->airwires.data() : nullptr;
}


// ------------------------------------------------------------------------------------------
// Editable document
// ------------------------------------------------------------------------------------------

extern "C" kp_doc* kp_doc_create( const char* data, size_t length, char* error, size_t error_size )
{
    if( !data || length == 0 )
    {
        copyError( error, error_size, kp::Tr( "The file is empty" ) );
        return nullptr;
    }

    kp_doc* d = new( std::nothrow ) kp_doc();

    if( !d )
    {
        copyError( error, error_size, kp::Tr( "Out of memory" ) );
        return nullptr;
    }

    try
    {
        d->doc.Load( data, length );
    }
    catch( const std::exception& e )
    {
        copyError( error, error_size, kp::TrF( "The file could not be read: {0}", { e.what() } ) );
        delete d;
        return nullptr;
    }

    return d;
}


extern "C" void kp_doc_free( kp_doc* doc )
{
    delete doc;
}


extern "C" kp_board* kp_board_load_doc( kp_doc* doc, char* error, size_t error_size )
{
    if( !doc )
    {
        copyError( error, error_size, kp::Tr( "No document" ) );
        return nullptr;
    }

    std::string text = doc->doc.Text();
    kp_board*   b = buildBoard( text.data(), text.size(), error, error_size );

    if( b )
    {
        b->docMap = doc->doc.LiveItems();
        b->docOwner = doc;
        b->docState = doc->doc.StateId();
    }

    return b;
}


extern "C" const char* kp_doc_text( kp_doc* doc, size_t* length )
{
    if( !doc )
    {
        if( length )
            *length = 0;

        return "";
    }

    doc->textScratch = doc->doc.Text();

    if( length )
        *length = doc->textScratch.size();

    return doc->textScratch.c_str();
}


extern "C" int32_t kp_doc_modified( const kp_doc* doc ) { return doc && doc->doc.Modified() ? 1 : 0; }
extern "C" void    kp_doc_mark_saved( kp_doc* doc ) { if( doc ) doc->doc.MarkSaved(); }
extern "C" void    kp_doc_mark_unsaved( kp_doc* doc ) { if( doc ) doc->doc.MarkUnsaved(); }
extern "C" int32_t kp_doc_can_undo( const kp_doc* doc ) { return doc && doc->doc.CanUndo() ? 1 : 0; }
extern "C" int32_t kp_doc_can_redo( const kp_doc* doc ) { return doc && doc->doc.CanRedo() ? 1 : 0; }
extern "C" int32_t kp_doc_undo( kp_doc* doc ) { return doc && doc->doc.Undo() ? 1 : 0; }
extern "C" int32_t kp_doc_redo( kp_doc* doc ) { return doc && doc->doc.Redo() ? 1 : 0; }


extern "C" const char* kp_doc_undo_label( kp_doc* doc )
{
    if( !doc )
        return "";

    doc->labelScratch = doc->doc.UndoLabel();
    return doc->labelScratch.c_str();
}


extern "C" const char* kp_doc_redo_label( kp_doc* doc )
{
    if( !doc )
        return "";

    doc->labelScratch = doc->doc.RedoLabel();
    return doc->labelScratch.c_str();
}


extern "C" int32_t kp_doc_board_current( const kp_doc* doc, const kp_board* board )
{
    return doc && board && board->docOwner == doc && board->docState == doc->doc.StateId() ? 1 : 0;
}


template <typename F>
static int32_t runEdit( kp_doc* doc, const kp_board* board, char* error, size_t error_size, F&& op )
{
    if( !doc || !board )
    {
        copyError( error, error_size, kp::Tr( "No document" ) );
        return 0;
    }

    if( !kp_doc_board_current( doc, board ) )
    {
        copyError( error, error_size, kp::Tr( "The board view is not up to date yet; wait a moment and try again" ) );
        return 0;
    }

    try
    {
        kp::EditTarget t { doc->doc, board->board, board->docMap };
        std::string    err;

        if( !op( t, err ) )
        {
            copyError( error, error_size, err );
            return 0;
        }
    }
    catch( const std::exception& e )
    {
        doc->doc.Cancel();
        copyError( error, error_size, kp::TrF( "Edit error: {0}", { e.what() } ) );
        return 0;
    }

    return 1;
}


extern "C" int32_t kp_edit_move_footprint( kp_doc* doc, const kp_board* board, int32_t footprint, double dx,
                                           double dy, char* error, size_t error_size )
{
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err ) { return kp::MoveFootprint( t, footprint, dx, dy, err ); } );
}


extern "C" int32_t kp_edit_rotate_footprint( kp_doc* doc, const kp_board* board, int32_t footprint,
                                             double degrees, char* error, size_t error_size )
{
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err ) { return kp::RotateFootprint( t, footprint, degrees, err ); } );
}


extern "C" int32_t kp_edit_delete( kp_doc* doc, const kp_board* board, const kp_item* item, char* error,
                                   size_t error_size )
{
    if( !item )
        return 0;

    kp_item it = *item;
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    { return kp::DeleteItem( t, (kp::ItemType) it.type, it.index, err ); } );
}


extern "C" int32_t kp_edit_move_items( kp_doc* doc, const kp_board* board, const kp_item* items, int32_t count,
                                       double dx, double dy, char* error, size_t error_size )
{
    kp::ItemList list = boardItems( items, count );
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err ) { return kp::MoveItems( t, list, dx, dy, err ); } );
}


extern "C" int32_t kp_edit_rotate_items( kp_doc* doc, const kp_board* board, const kp_item* items, int32_t count,
                                         double cx, double cy, double degrees, char* error, size_t error_size )
{
    kp::ItemList list = boardItems( items, count );
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    { return kp::RotateItems( t, list, kp::Pt( cx, cy ), degrees, err ); } );
}


extern "C" int32_t kp_edit_flip_items( kp_doc* doc, const kp_board* board, const kp_item* items, int32_t count,
                                       double cx, double cy, int32_t direction, char* error, size_t error_size )
{
    kp::ItemList list = boardItems( items, count );
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    { return kp::FlipItems( t, list, kp::Pt( cx, cy ), direction, err ); } );
}


extern "C" int32_t kp_edit_delete_items( kp_doc* doc, const kp_board* board, const kp_item* items, int32_t count,
                                         char* error, size_t error_size )
{
    kp::ItemList list = boardItems( items, count );
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err ) { return kp::DeleteItems( t, list, err ); } );
}


extern "C" int32_t kp_clipboard_kind( const char* text, size_t length )
{
    return kp::ClipboardKind( text, length );
}


extern "C" const char* kp_doc_copy( kp_doc* doc, const kp_board* board, const kp_item* items, int32_t count, double x,
                                    double y, size_t* length )
{
    if( length )
        *length = 0;

    if( !doc || !board || !items || count <= 0 || !kp_doc_board_current( doc, board ) )
        return nullptr;

    try
    {
        kp::EditTarget t { doc->doc, board->board, board->docMap };
        kp::ItemList   list = boardItems( items, count );
        std::string    out, err;

        if( !kp::CopyItems( t, list, x, y, out, err ) || out.empty() )
            return nullptr;

        doc->clipScratch = std::move( out );

        if( length )
            *length = doc->clipScratch.size();

        return doc->clipScratch.c_str();
    }
    catch( ... )
    {
        return nullptr;
    }
}


extern "C" int32_t kp_edit_paste( kp_doc* doc, const kp_board* board, const char* text, size_t length, double x,
                                  double y, int32_t* first, char* error, size_t error_size )
{
    if( first )
        *first = -1;

    int32_t added = 0;
    int     firstIdx = -1;
    int32_t ok = runEdit( doc, board, error, error_size,
                          [&]( kp::EditTarget& t, std::string& err )
                          {
                              added = kp::PasteItems( t, text, length, x, y, &firstIdx, err );
                              return added > 0;
                          } );

    if( !ok )
        return 0;

    if( first )
        *first = firstIdx;

    return added;
}


extern "C" int32_t kp_edit_set_field( kp_doc* doc, const kp_board* board, int32_t footprint, const char* field,
                                      const char* value, char* error, size_t error_size )
{
    std::string f = field ? field : "";
    std::string v = value ? value : "";
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err ) { return kp::SetFootprintField( t, footprint, f, v, err ); } );
}


extern "C" int32_t kp_edit_set_ref_value( kp_doc* doc, const kp_board* board, int32_t footprint,
                                          const char* reference, const char* value, char* error,
                                          size_t error_size )
{
    std::vector<std::pair<std::string, std::string>> fields;

    if( reference )
        fields.emplace_back( "Reference", reference );

    if( value )
        fields.emplace_back( "Value", value );

    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err ) { return kp::SetFootprintFields( t, footprint, fields, err ); } );
}


extern "C" int32_t kp_edit_set_track_width( kp_doc* doc, const kp_board* board, const kp_item* item, double width,
                                            char* error, size_t error_size )
{
    if( !item )
        return 0;

    kp_item it = *item;
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    { return kp::SetTrackWidth( t, (kp::ItemType) it.type, it.index, width, err ); } );
}


extern "C" int32_t kp_edit_set_via( kp_doc* doc, const kp_board* board, int32_t via, double size, double drill,
                                    char* error, size_t error_size )
{
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err ) { return kp::SetViaSize( t, via, size, drill, err ); } );
}


extern "C" int32_t kp_board_net_find( const kp_board* board, const char* name )
{
    if( !board || !name )
        return -1;

    if( board->sch )
    {
        for( size_t i = 0; i < board->sch->nets.size(); ++i )
        {
            const std::string& n = board->sch->nets[i].name;

            if( n == name || kp::DisplayNetName( n ) == name )
                return (int32_t) i + 1;
        }

        return -1;
    }

    auto it = board->board.netByName.find( name );
    return it == board->board.netByName.end() ? -1 : it->second;
}


extern "C" int32_t kp_board_slot_layer( const kp_board* board, int32_t slot )
{
    if( !board || slot < 0 || slot >= (int32_t) board->mesh.slots.size() )
        return -1;

    return board->mesh.slots[(size_t) slot].layer;
}


extern "C" int32_t kp_board_layer_slot( const kp_board* board, int32_t layer )
{
    if( !board || layer < 0 )
        return -1;

    for( size_t i = 0; i < board->mesh.slots.size(); ++i )
    {
        if( board->mesh.slots[i].layer == layer )
            return (int32_t) i;
    }

    return -1;
}


extern "C" int32_t kp_edit_add_track( kp_doc* doc, const kp_board* board, double x1, double y1, double x2,
                                      double y2, double width, int32_t slot, int32_t net, char* error,
                                      size_t error_size )
{
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    {
                        kp::NewTrack tr;
                        tr.start = kp::Pt( x1, y1 );
                        tr.end = kp::Pt( x2, y2 );
                        tr.width = width;
                        tr.layer = kp_board_slot_layer( board, slot );
                        tr.net = net;
                        return kp::AddItems( t, { tr }, {}, kp::Tr( "Add track" ), err );
                    } );
}


extern "C" int32_t kp_edit_add_via( kp_doc* doc, const kp_board* board, double x, double y, double size,
                                    double drill, int32_t net, char* error, size_t error_size )
{
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    {
                        kp::NewVia v;
                        v.pos = kp::Pt( x, y );
                        v.size = size;
                        v.drill = drill;
                        v.net = net;
                        return kp::AddItems( t, {}, { v }, kp::Tr( "Add via" ), err );
                    } );
}


/// gap > 0: both tracks of a pair
static kp_route* buildRoute( kp_board* board, bool pair, const float* xy, int32_t point_count, int32_t slot, double width,
                             double gap, double tolerance, double snap_radius, double via_size, double via_drill,
                             double clearance, int32_t shove )
{
    if( !board || !xy || point_count < 1 )
        return nullptr;

    kp_route* r = new( std::nothrow ) kp_route();

    if( !r )
        return nullptr;

    try
    {
        kp::RouteRequest req;
        req.stroke.reserve( (size_t) point_count );

        for( int32_t i = 0; i < point_count; ++i )
            req.stroke.push_back( kp::Pt( xy[2 * i], xy[2 * i + 1] ) );

        req.layer = kp_board_slot_layer( board, slot );
        req.width = width;
        req.tolerance = tolerance;
        req.snapRadius = snap_radius;
        req.viaSize = via_size;
        req.viaDrill = via_drill;
        req.clearance = clearance;
        req.shove = shove != 0;
        r->result = pair ? kp::RoutePair( board->board, board->Copper(), req, gap, board->Rules() )
                         : kp::RoutePencil( board->board, board->Copper(), req, board->Rules() );
        r->board = board;
        r->boardState = board->docState;

        for( const kp::NewTrack& t : r->result.tracks )
            r->tracks.insert( r->tracks.end(), { (float) t.start.x, (float) t.start.y, (float) t.end.x, (float) t.end.y } );

        for( const kp::NewVia& v : r->result.vias )
            r->vias.insert( r->vias.end(), { (float) v.pos.x, (float) v.pos.y, (float) v.size } );

        for( const kp::RouteConflict& c : r->result.conflicts )
            r->conflicts.insert( r->conflicts.end(), { (float) c.pos.x, (float) c.pos.y, c.shorts ? 1.0f : 0.0f } );

        for( const kp::ShovedLine& l : r->result.shoved )
        {
            for( const kp::NewTrack& t : l.path )
            {
                r->shoved.insert( r->shoved.end(), { (float) t.start.x, (float) t.start.y, (float) t.end.x,
                                                     (float) t.end.y, (float) t.width } );
            }

            r->shovedOld.insert( r->shovedOld.end(), l.tracks.begin(), l.tracks.end() );
        }

        // the ends of each run of joined tracks
        for( size_t i = 0; i < r->result.tracks.size(); ++i )
        {
            const auto& t = r->result.tracks;

            if( i == 0 || t[i].net != t[i - 1].net )
                r->anchors.insert( r->anchors.end(), { (float) t[i].start.x, (float) t[i].start.y } );

            if( i + 1 == t.size() || t[i].net != t[i + 1].net )
                r->anchors.insert( r->anchors.end(), { (float) t[i].end.x, (float) t[i].end.y } );
        }
    }
    catch( const std::exception& e )
    {
        r->result = kp::RouteResult();
        r->result.message = e.what();
    }

    return r;
}

extern "C" kp_route* kp_route_build( kp_board* board, const float* xy, int32_t point_count, int32_t slot,
                                     double width, double tolerance, double snap_radius, double via_size,
                                     double via_drill, double clearance, int32_t shove )
{
    return buildRoute( board, false, xy, point_count, slot, width, 0.0, tolerance, snap_radius, via_size, via_drill, clearance,
                       shove );
}

extern "C" kp_route* kp_route_build_pair( kp_board* board, const float* xy, int32_t point_count, int32_t slot,
                                          double width, double gap, double tolerance, double snap_radius,
                                          double via_size, double via_drill, double clearance, int32_t shove )
{
    return buildRoute( board, true, xy, point_count, slot, width, gap, tolerance, snap_radius, via_size, via_drill,
                       clearance, shove );
}


extern "C" void kp_route_free( kp_route* route )
{
    delete route;
}


static kp::AnchorKind anchorKindOr( const kp::Anchor& a ) { return a.kind; }

extern "C" void kp_route_get_info( const kp_route* route, kp_route_info* out )
{
    if( !out )
        return;

    *out = kp_route_info {};

    if( !route )
        return;

    const kp::RouteResult& r = route->result;
    out->ok = r.ok ? 1 : 0;
    out->blocked = r.blocked ? 1 : 0;
    out->net = r.net;
    out->width = r.width;
    out->gap = r.gap;
    out->start_kind = (int32_t) anchorKindOr( r.start );
    out->end_kind = (int32_t) anchorKindOr( r.end );
    out->start_via = r.start.needsVia ? 1 : 0;
    out->end_via = r.end.needsVia ? 1 : 0;
    out->shorts = r.shorts ? 1 : 0;
    out->too_close = r.tooClose ? 1 : 0;
    out->track_count = (int32_t) r.tracks.size();
    out->via_count = (int32_t) r.vias.size();
    out->conflict_count = (int32_t) r.conflicts.size();

    for( const kp::NewTrack& t : r.tracks )
    {
        double& sum = r.partner > 0 && t.net == r.partner ? out->partner_length : out->length;
        sum += std::hypot( t.end.x - t.start.x, t.end.y - t.start.y );
    }

    out->partner = r.partner;
    out->shoved_lines = (int32_t) r.shoved.size();
    out->shoved_tracks = (int32_t) route->shovedOld.size();
}


extern "C" const char* kp_route_message( const kp_route* route )
{
    return route ? route->result.message.c_str() : "";
}


static const float* floatsOf( const std::vector<float>& v, size_t* count )
{
    if( count )
        *count = v.size();

    return v.empty() ? nullptr : v.data();
}

extern "C" const float* kp_route_tracks( const kp_route* route, size_t* count )
{
    static const std::vector<float> none;
    return floatsOf( route ? route->tracks : none, count );
}

extern "C" const float* kp_route_vias( const kp_route* route, size_t* count )
{
    static const std::vector<float> none;
    return floatsOf( route ? route->vias : none, count );
}

extern "C" const float* kp_route_conflicts( const kp_route* route, size_t* count )
{
    static const std::vector<float> none;
    return floatsOf( route ? route->conflicts : none, count );
}

extern "C" const float* kp_route_anchors( const kp_route* route, size_t* count )
{
    static const std::vector<float> none;
    return floatsOf( route ? route->anchors : none, count );
}


extern "C" const float* kp_route_shoved( const kp_route* route, size_t* count )
{
    static const std::vector<float> none;
    return floatsOf( route ? route->shoved : none, count );
}


extern "C" const int32_t* kp_route_shoved_old( const kp_route* route, size_t* count )
{
    if( count )
        *count = route ? route->shovedOld.size() : 0;

    return route && !route->shovedOld.empty() ? route->shovedOld.data() : nullptr;
}


extern "C" int32_t kp_edit_add_route( kp_doc* doc, const kp_board* board, const kp_route* route, char* error,
                                      size_t error_size )
{
    if( !route || !route->result.ok )
    {
        copyError( error, error_size, route ? route->result.message : std::string( kp::Tr( "No route" ) ) );
        return 0;
    }

    if( route->result.blocked )
    {
        copyError( error, error_size, route->result.message );
        return 0;
    }

    if( route->board != board || route->boardState != board->docState )
    {
        copyError( error, error_size, kp::Tr( "The board view is not up to date yet; wait a moment and try again" ) );
        return 0;
    }

    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    {
                        const auto& nets = board->board.nets;
                        const int   net = route->result.net, partner = route->result.partner;
                        std::string label = kp::Tr( "Draw track" );

                        if( partner > 0 )
                            label = kp::TrF( "Draw pair ({0}, {1})", { kp::DisplayNetName( nets[(size_t) net] ),
                                                                       kp::DisplayNetName( nets[(size_t) partner] ) } );
                        else if( net > 0 )
                            label = kp::TrF( "Draw track ({0})", { kp::DisplayNetName( nets[(size_t) net] ) } );

                        std::vector<kp::NewTrack> tracks = route->result.tracks;

                        for( const kp::ShovedLine& l : route->result.shoved )
                            tracks.insert( tracks.end(), l.path.begin(), l.path.end() );

                        return kp::AddItems( t, tracks, route->result.vias, label, err, route->shovedOld );
                    } );
}


struct kp_drc
{
    std::vector<kp::DrcItem> items;
    std::vector<kp_item>     refs;   // a, b per item
    std::vector<int32_t>     slots;  // layer slot per item
    std::vector<std::string> messages;
    std::string              note;
    int32_t                  errors = 0, warnings = 0, source = 0;
    double                   ms = 0;
};


static void fillItem( const kp::Board& b, const kp::DrcRef& r, kp_item& out )
{
    out = kp_item { 0, -1, -1, 0, -1 };

    if( r.type == kp::ItemType::NONE || r.index < 0 )
        return;

    out.type = (int32_t) r.type;
    out.index = r.index;

    switch( r.type )
    {
    case kp::ItemType::PAD:
        out.footprint = b.pads[(size_t) r.index].footprint;
        out.net = b.pads[(size_t) r.index].net;
        break;
    case kp::ItemType::VIA: out.net = b.vias[(size_t) r.index].net; break;
    case kp::ItemType::TRACK: out.net = b.tracks[(size_t) r.index].net; break;
    case kp::ItemType::ARC: out.net = b.arcs[(size_t) r.index].net; break;
    case kp::ItemType::ZONE:
        out.net = b.zones[(size_t) r.index].net;
        out.footprint = b.zones[(size_t) r.index].footprint;
        break;
    case kp::ItemType::SHAPE: out.footprint = b.shapes[(size_t) r.index].footprint; break;
    case kp::ItemType::FOOTPRINT: out.footprint = r.index; break;
    default: break;
    }
}


static kp_drc* runDrc( const kp_board* board, const char* project_json, size_t project_length, bool all,
                       const char* dru = nullptr, size_t dru_length = 0 );

/// The design rules of a board with its project (.kicad_pro) and custom rules (.kicad_dru) texts.
static kp::DesignRules designRules( const kp_board* board, const char* project_json, size_t project_length,
                                    const char* dru, size_t dru_length, std::string& note )
{
    kp::DesignRules rules = kp::ResolveRules( board->board, project_json, project_length, note );

    if( !dru || dru_length == 0 )
        return rules;

    auto        custom = std::make_shared<kp::CustomRules>();
    std::string err;

    if( !custom->Parse( std::string( dru, dru_length ), err ) )
    {
        note += ( note.empty() ? "" : " " ) + kp::TrF( "The custom rules (.kicad_dru) could not be read ({0}).", { err } );
        return rules;
    }

    if( !custom->Unsupported().empty() )
    {
        std::string list;

        for( const std::string& u : custom->Unsupported() )
            list += ( list.empty() ? "" : "; " ) + u;

        note += ( note.empty() ? "" : " " ) + kp::TrF( "Custom rules not applied by Netloom: {0}.", { list } );
    }

    rules.custom = std::move( custom );
    return rules;
}

extern "C" void kp_board_set_rules( kp_board* board, const char* project_json, size_t project_length, const char* dru,
                                    size_t dru_length )
{
    if( !board )
        return;

    try
    {
        std::string note;
        board->SetRules( designRules( board, project_json, project_length, dru, dru_length, note ) );
    }
    catch( ... )
    {
        board->clearance.reset();
    }
}


extern "C" kp_drc* kp_board_drc( const kp_board* board, const char* project_json, size_t project_length )
{
    return runDrc( board, project_json, project_length, false );
}


extern "C" kp_drc* kp_board_drc_all( const kp_board* board, const char* project_json, size_t project_length )
{
    return runDrc( board, project_json, project_length, true );
}


extern "C" kp_drc* kp_board_drc_rules( const kp_board* board, const char* project_json, size_t project_length,
                                       const char* dru, size_t dru_length, int32_t all )
{
    return runDrc( board, project_json, project_length, all != 0, dru, dru_length );
}


struct kp_tuner
{
    const kp_board*            board = nullptr;
    uint64_t                   boardState = 0;
    kp::DesignRules            rules;
    std::unique_ptr<kp::Tuner> tuner;
    kp::TuneResult             result;
    std::vector<float>         path[2], line[2];
};


extern "C" kp_tuner* kp_tuner_create( const kp_board* board, int32_t item_type, int32_t item_index, int32_t mode,
                                      const char* project_json, size_t project_length, const char* dru,
                                      size_t dru_length, char* error, size_t error_size )
{
    if( !board )
        return nullptr;

    try
    {
        std::unique_ptr<kp_tuner> t( new kp_tuner() );
        std::string               note;
        t->board = board;
        t->boardState = board->docState;
        t->rules = designRules( board, project_json, project_length, dru, dru_length, note );
        t->tuner.reset( new kp::Tuner( board->board, t->rules, (kp::ItemType) item_type, item_index,
                                       mode == KP_TUNE_SKEW   ? kp::TuneMode::SKEW
                                       : mode == KP_TUNE_PAIR ? kp::TuneMode::PAIR
                                                              : kp::TuneMode::SINGLE ) );

        if( t->tuner->Error().empty() )
            return t.release();

        copyError( error, error_size, t->tuner->Error() );
    }
    catch( const std::exception& e )
    {
        copyError( error, error_size, e.what() );
    }

    return nullptr;
}


extern "C" void kp_tuner_free( kp_tuner* tuner )
{
    delete tuner;
}


extern "C" void kp_tuner_defaults( const kp_tuner* tuner, kp_tune_options* out )
{
    if( !tuner || !out )
        return;

    kp::TuneOptions o = tuner->tuner->Defaults();
    *out = { o.target, o.minAmplitude, o.maxAmplitude, o.spacing, o.cornerPercent, o.side };
}


static void keepPlan( kp_tuner* tuner, kp::TuneResult aResult, kp_tune_info* out )
{
    tuner->result = std::move( aResult );

    auto points = []( const kp::Path& aPath, std::vector<float>& aOut )
    {
        aOut.clear();

        for( const kp::Pt& p : aPath )
            aOut.insert( aOut.end(), { (float) p.x, (float) p.y } );
    };

    const kp::TuneResult& r = tuner->result;
    points( r.path, tuner->path[0] );
    points( r.partnerPath, tuner->path[1] );
    points( r.baseLine, tuner->line[0] );
    points( r.mode == kp::TuneMode::PAIR ? r.partnerLine : kp::Path(), tuner->line[1] );

    if( out )
    {
        *out = { r.ok, r.reached, r.net, tuner->tuner->HasPattern(), r.bumps, r.lengthNow, tuner->tuner->LengthStraight(),
                 r.lengthNew, (int32_t) r.mode, r.partner, r.partnerNow, r.partnerNew };
    }
}


extern "C" void kp_tuner_plan( kp_tuner* tuner, const kp_tune_options* options, kp_tune_info* out )
{
    if( !tuner || !options )
        return;

    kp::TuneOptions o;
    o.target = options->target;
    o.minAmplitude = options->min_amplitude;
    o.maxAmplitude = options->max_amplitude;
    o.spacing = options->spacing;
    o.cornerPercent = options->corner_percent;
    o.side = options->side;
    keepPlan( tuner, tuner->tuner->Plan( o ), out );
}


extern "C" void kp_tuner_straighten( kp_tuner* tuner, kp_tune_info* out )
{
    if( tuner )
        keepPlan( tuner, tuner->tuner->Straighten(), out );
}


extern "C" const char* kp_tuner_message( const kp_tuner* tuner )
{
    return tuner ? tuner->result.message.c_str() : "";
}


extern "C" const float* kp_tuner_path( const kp_tuner* tuner, int32_t second, size_t* count )
{
    if( count )
        *count = tuner ? tuner->path[second ? 1 : 0].size() : 0;

    return tuner ? tuner->path[second ? 1 : 0].data() : nullptr;
}


extern "C" const float* kp_tuner_line( const kp_tuner* tuner, int32_t second, size_t* count )
{
    if( count )
        *count = tuner ? tuner->line[second ? 1 : 0].size() : 0;

    return tuner ? tuner->line[second ? 1 : 0].data() : nullptr;
}


extern "C" double kp_tuner_width( const kp_tuner* tuner )
{
    return tuner ? tuner->result.width : 0.0;
}


extern "C" int32_t kp_edit_apply_tune( kp_doc* doc, const kp_board* board, const kp_tuner* tuner, char* error,
                                       size_t error_size )
{
    if( !tuner || !tuner->result.ok )
    {
        copyError( error, error_size, tuner ? tuner->result.message : std::string() );
        return 0;
    }

    if( tuner->board != board || tuner->boardState != board->docState )
    {
        copyError( error, error_size, kp::Tr( "The board view is not up to date yet; wait a moment and try again" ) );
        return 0;
    }

    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    {
                        const std::string net = kp::DisplayNetName( board->board.nets[(size_t) tuner->result.net] );
                        return kp::ApplyTune( t, tuner->result, kp::TrF( "Tune length ({0})", { net } ), err );
                    } );
}


extern "C" double kp_board_net_length( const kp_board* board, int32_t net, kp_net_length* out )
{
    kp::NetLength l;

    if( board && net > 0 )
        l = kp::RoutedLength( board->board, net );

    if( out )
        *out = { l.tracks, l.vias, l.padToDie, l.viaCount };

    return l.Total();
}


static kp_drc* runDrc( const kp_board* board, const char* project_json, size_t project_length, bool all,
                       const char* dru, size_t dru_length )
{
    if( !board )
        return nullptr;

    kp_drc* d = new( std::nothrow ) kp_drc();

    if( !d )
        return nullptr;

    try
    {
        auto             t0 = std::chrono::steady_clock::now();
        kp::DesignRules  rules = designRules( board, project_json, project_length, dru, dru_length, d->note );
        rules.reportAllTrackErrors = all;

        kp::Connectivity conn;
        kp::ComputeConnectivity( board->board, conn );
        kp::RunDrc( board->board, rules, conn, d->items );
        d->source = (int32_t) rules.source;

        for( const kp::DrcItem& it : d->items )
        {
            kp_item a, b;
            fillItem( board->board, it.a, a );
            fillItem( board->board, it.b, b );
            d->refs.push_back( a );
            d->refs.push_back( b );
            d->slots.push_back( it.layer >= 0 ? kp_board_layer_slot( board, it.layer ) : -1 );
            d->messages.push_back( kp::DrcMessage( board->board, it ) );
            ( it.severity == kp::Severity::ERROR ? d->errors : d->warnings )++;
        }

        d->ms = std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - t0 ).count();
    }
    catch( const std::exception& e )
    {
        d->items.clear();
        d->messages.clear();
        d->note = e.what();
    }

    return d;
}


extern "C" void kp_drc_free( kp_drc* drc )
{
    delete drc;
}


extern "C" int32_t kp_drc_count( const kp_drc* drc )
{
    return drc ? (int32_t) drc->items.size() : 0;
}


extern "C" void kp_drc_get( const kp_drc* drc, int32_t index, kp_drc_item* out )
{
    if( !drc || !out || index < 0 || index >= (int32_t) drc->items.size() )
        return;

    const kp::DrcItem& it = drc->items[(size_t) index];
    *out = kp_drc_item {};
    out->code = (int32_t) it.code;
    out->severity = it.severity == kp::Severity::ERROR ? KP_SEVERITY_ERROR : KP_SEVERITY_WARNING;
    out->x = it.pos.x;
    out->y = it.pos.y;
    out->layer_slot = drc->slots[(size_t) index];
    out->a = drc->refs[(size_t) index * 2];
    out->b = drc->refs[(size_t) index * 2 + 1];
    out->actual = it.actual;
    out->required = it.required;
}


extern "C" const char* kp_drc_message( const kp_drc* drc, int32_t index )
{
    if( !drc || index < 0 || index >= (int32_t) drc->messages.size() )
        return "";

    return drc->messages[(size_t) index].c_str();
}


extern "C" int32_t kp_drc_error_count( const kp_drc* drc ) { return drc ? drc->errors : 0; }
extern "C" int32_t kp_drc_warning_count( const kp_drc* drc ) { return drc ? drc->warnings : 0; }
extern "C" int32_t kp_drc_rules_source( const kp_drc* drc ) { return drc ? drc->source : 0; }
extern "C" const char* kp_drc_note( const kp_drc* drc ) { return drc ? drc->note.c_str() : ""; }
extern "C" double kp_drc_ms( const kp_drc* drc ) { return drc ? drc->ms : 0.0; }
extern "C" int32_t kp_drc_code_count( void ) { return (int32_t) kp::DrcCode::COUNT; }

extern "C" const char* kp_drc_key( int32_t code )
{
    return code >= 0 && code < (int32_t) kp::DrcCode::COUNT ? kp::DrcKey( (kp::DrcCode) code ) : "";
}

extern "C" const char* kp_drc_title( int32_t code )
{
    return code >= 0 && code < (int32_t) kp::DrcCode::COUNT ? kp::Tr( kp::DrcTitle( (kp::DrcCode) code ) ) : "";
}


struct kp_fab
{
    std::vector<kp::FabFile> files;
    std::vector<std::string> warnings;
    std::string              zip, boardZip, date;
    bool                     ok = false;
};


extern "C" kp_fab* kp_board_fab( const kp_board* board, const char* base_name, const char* date, int32_t use_aux_origin )
{
    return kp_board_fab_preset( board, base_name, date, use_aux_origin, KP_FAB_GENERIC );
}


extern "C" kp_fab* kp_board_fab_preset( const kp_board* board, const char* base_name, const char* date, int32_t use_aux_origin,
                                        int32_t preset )
{
    if( !board )
        return nullptr;

    kp_fab* f = new( std::nothrow ) kp_fab();

    if( !f )
        return nullptr;

    try
    {
        kp::FabOptions o;

        if( base_name && *base_name )
            o.baseName = base_name;

        if( date )
            o.date = date;

        o.version = kp_core_version();
        o.useAuxOrigin = use_aux_origin != 0;
        o.preset = preset == KP_FAB_JLCPCB ? kp::FabPreset::JLCPCB
                 : preset == KP_FAB_PCBWAY ? kp::FabPreset::PCBWay
                                           : kp::FabPreset::Generic;
        f->date = o.date;
        f->ok = kp::WriteFabFiles( board->board, o, f->files, f->warnings );
    }
    catch( const std::exception& e )
    {
        f->ok = false;
        f->warnings.push_back( e.what() );
    }

    return f;
}


extern "C" void kp_fab_free( kp_fab* fab ) { delete fab; }
extern "C" int32_t kp_fab_ok( const kp_fab* fab ) { return fab && fab->ok ? 1 : 0; }
extern "C" int32_t kp_fab_file_count( const kp_fab* fab ) { return fab ? (int32_t) fab->files.size() : 0; }

extern "C" const char* kp_fab_file_name( const kp_fab* fab, int32_t i )
{
    return fab && i >= 0 && i < (int32_t) fab->files.size() ? fab->files[(size_t) i].name.c_str() : "";
}

extern "C" const char* kp_fab_file_kind( const kp_fab* fab, int32_t i )
{
    return fab && i >= 0 && i < (int32_t) fab->files.size() ? fab->files[(size_t) i].kind.c_str() : "";
}

extern "C" const char* kp_fab_file_data( const kp_fab* fab, int32_t i, size_t* length )
{
    if( !fab || i < 0 || i >= (int32_t) fab->files.size() )
    {
        if( length )
            *length = 0;

        return "";
    }

    if( length )
        *length = fab->files[(size_t) i].data.size();

    return fab->files[(size_t) i].data.data();
}

extern "C" const char* kp_fab_zip( kp_fab* fab, size_t* length )
{
    if( !fab )
    {
        if( length )
            *length = 0;

        return "";
    }

    if( fab->zip.empty() && !fab->files.empty() )
        fab->zip = kp::MakeZip( fab->files, fab->date );

    if( length )
        *length = fab->zip.size();

    return fab->zip.data();
}


/// The board files alone (what a board house's PCB upload takes); the BOM and placement go to
/// the assembly step separately.
extern "C" const char* kp_fab_zip_board( kp_fab* fab, size_t* length )
{
    if( !fab )
    {
        if( length )
            *length = 0;

        return "";
    }

    if( fab->boardZip.empty() )
    {
        std::vector<kp::FabFile> board;

        for( const kp::FabFile& f : fab->files )
        {
            if( f.kind == "gerber" || f.kind == "drill" || f.kind == "job" )
                board.push_back( f );
        }

        if( !board.empty() )
            fab->boardZip = kp::MakeZip( board, fab->date );
    }

    if( length )
        *length = fab->boardZip.size();

    return fab->boardZip.data();
}

extern "C" int32_t kp_fab_warning_count( const kp_fab* fab ) { return fab ? (int32_t) fab->warnings.size() : 0; }

extern "C" const char* kp_fab_warning( const kp_fab* fab, int32_t i )
{
    return fab && i >= 0 && i < (int32_t) fab->warnings.size() ? fab->warnings[(size_t) i].c_str() : "";
}


// ---- PDF output -------------------------------------------------------------------------------

struct kp_pdf
{
    std::string              data;
    std::vector<std::string> notes;
};


namespace
{

kp::PdfOptions pdfOptions( const kp_pdf_options* aOptions )
{
    kp::PdfOptions o;
    o.version = kp_core_version();

    if( !aOptions )
        return o;

    o.color = aOptions->color != 0;
    o.frame = aOptions->frame != 0;
    o.frameLines = aOptions->frame != 2;
    o.holes = aOptions->holes == KP_PDF_HOLES_NONE    ? kp::PdfOptions::Holes::NONE
              : aOptions->holes == KP_PDF_HOLES_MARKS ? kp::PdfOptions::Holes::MARKS
                                                      : kp::PdfOptions::Holes::ACTUAL;
    o.mirror = aOptions->mirror != 0;
    o.negative = aOptions->negative != 0;
    o.scale = std::isfinite( aOptions->scale ) && aOptions->scale > 0 ? aOptions->scale : 0.0;

    if( aOptions->paper && *aOptions->paper )
        o.paper = aOptions->paper;

    if( aOptions->title )
        o.title = aOptions->title;

    if( aOptions->date )
        o.date = aOptions->date;

    return o;
}

} // namespace


// ---- bill of materials ------------------------------------------------------------------

struct kp_bom
{
    kp::Bom                  bom;
    std::vector<std::string> references; ///< per line, as shown
    std::string              csv;

    const kp::BomLine* line( int32_t aLine ) const
    {
        return aLine >= 0 && aLine < (int32_t) bom.lines.size() ? &bom.lines[(size_t) aLine] : nullptr;
    }
};


extern "C" kp_bom* kp_sch_bom( const kp_board* schematic, int32_t group, int32_t exclude_dnp, int32_t ranges )
{
    if( !schematic || !schematic->sch )
        return nullptr;

    auto out = std::make_unique<kp_bom>();
    out->bom = kp::BuildSchematicBom( *schematic->sch, { group != 0, exclude_dnp != 0, ranges != 0 } );
    out->csv = kp::BomCsv( out->bom );

    for( const kp::BomLine& line : out->bom.lines )
        out->references.push_back( kp::BomReferences( line.references, out->bom.ranges ) );

    return out.release();
}


extern "C" void kp_bom_free( kp_bom* bom )
{
    delete bom;
}


extern "C" int32_t kp_bom_part_count( const kp_bom* bom )
{
    return bom ? bom->bom.parts : 0;
}


extern "C" int32_t kp_bom_dnp_count( const kp_bom* bom )
{
    return bom ? bom->bom.dnpParts : 0;
}


extern "C" int32_t kp_bom_unannotated_count( const kp_bom* bom )
{
    return bom ? bom->bom.unannotated : 0;
}


extern "C" int32_t kp_bom_line_count( const kp_bom* bom )
{
    return bom ? (int32_t) bom->bom.lines.size() : 0;
}


extern "C" const char* kp_bom_line_references( const kp_bom* bom, int32_t line )
{
    return bom && bom->line( line ) ? bom->references[(size_t) line].c_str() : "";
}


extern "C" const char* kp_bom_line_part( const kp_bom* bom, int32_t line, int32_t index, int32_t* sheet, int32_t* symbol )
{
    if( index < 0 || index >= kp_bom_line_quantity( bom, line ) )
        return "";

    const kp::BomLine& l = *bom->line( line );

    if( sheet )
        *sheet = l.symbols[(size_t) index].first;

    if( symbol )
        *symbol = l.symbols[(size_t) index].second;

    return l.references[(size_t) index].c_str();
}


extern "C" const char* kp_bom_line_value( const kp_bom* bom, int32_t line )
{
    return bom && bom->line( line ) ? bom->line( line )->value.c_str() : "";
}


extern "C" const char* kp_bom_line_footprint( const kp_bom* bom, int32_t line )
{
    return bom && bom->line( line ) ? bom->line( line )->footprint.c_str() : "";
}


extern "C" int32_t kp_bom_line_quantity( const kp_bom* bom, int32_t line )
{
    return bom && bom->line( line ) ? (int32_t) bom->line( line )->references.size() : 0;
}


extern "C" int32_t kp_bom_line_dnp( const kp_bom* bom, int32_t line )
{
    return bom && bom->line( line ) && bom->line( line )->dnp;
}


extern "C" int32_t kp_bom_field_count( const kp_bom* bom )
{
    return bom ? (int32_t) bom->bom.fieldNames.size() : 0;
}


extern "C" const char* kp_bom_field_name( const kp_bom* bom, int32_t field )
{
    return bom && field >= 0 && field < kp_bom_field_count( bom ) ? bom->bom.fieldNames[(size_t) field].c_str() : "";
}


extern "C" const char* kp_bom_line_field( const kp_bom* bom, int32_t line, int32_t field )
{
    if( !bom || !bom->line( line ) || field < 0 || field >= kp_bom_field_count( bom ) )
        return "";

    return bom->line( line )->fields[(size_t) field].c_str();
}


extern "C" const char* kp_bom_csv( const kp_bom* bom, size_t* length )
{
    if( length )
        *length = bom ? bom->csv.size() : 0;

    return bom ? bom->csv.c_str() : "";
}


// ---- page settings ---------------------------------------------------------------------------

/// The field of a page a KP_PAGE_* text stands for.
static std::string* pageText( kp::PageSettings& aPage, int32_t aText )
{
    switch( aText )
    {
    case KP_PAGE_PAPER: return &aPage.paper;
    case KP_PAGE_TITLE: return &aPage.title;
    case KP_PAGE_DATE: return &aPage.date;
    case KP_PAGE_REVISION: return &aPage.revision;
    case KP_PAGE_COMPANY: return &aPage.company;
    default:
        return aText >= KP_PAGE_COMMENT1 && aText < KP_PAGE_TEXT_COUNT ? &aPage.comments[(size_t) ( aText - KP_PAGE_COMMENT1 )]
                                                                       : nullptr;
    }
}


/// The page of a document with the caller's changes.
static kp::PageSettings changedPage( const kp::PageSettings& aBefore, const char* const* aTexts, double aWidth, double aHeight )
{
    kp::PageSettings p = aBefore;

    for( int32_t k = 0; aTexts && k < KP_PAGE_TEXT_COUNT; ++k )
    {
        if( aTexts[k] )
            *pageText( p, k ) = aTexts[k];
    }

    if( aWidth > 0 && aHeight > 0 )
    {
        p.width = aWidth;
        p.height = aHeight;
        p.portrait = p.paper != "User" && aHeight > aWidth;
    }

    return p;
}


extern "C" const char* kp_board_page_text( const kp_board* board, int32_t text )
{
    if( !board )
        return "";

    if( board->sch )
    {
        const kp::SchScreen&  sc = board->sch->screens[(size_t) board->sch->sheets[(size_t) board->sheet].screen];
        const kp::TitleBlock& t = sc.titleBlock;

        switch( text )
        {
        case KP_PAGE_PAPER: return sc.paper.c_str();
        case KP_PAGE_TITLE: return t.title.c_str();
        case KP_PAGE_DATE: return t.date.c_str();
        case KP_PAGE_REVISION: return t.rev.c_str();
        case KP_PAGE_COMPANY: return t.company.c_str();
        default:
            return text >= KP_PAGE_COMMENT1 && text < KP_PAGE_TEXT_COUNT ? t.comments[(size_t) ( text - KP_PAGE_COMMENT1 )].c_str() : "";
        }
    }

    if( text == KP_PAGE_PAPER )
        return board->board.paper.c_str();

    static const char* const KEYS[] = { "", "TITLE", "ISSUE_DATE", "REVISION", "COMPANY" };

    if( text < KP_PAGE_TITLE || text >= KP_PAGE_TEXT_COUNT )
        return "";

    auto it = board->board.titleBlock.find( text < KP_PAGE_COMMENT1 ? std::string( KEYS[text] )
                                                                    : "COMMENT" + std::to_string( text - KP_PAGE_COMMENT1 + 1 ) );
    return it == board->board.titleBlock.end() ? "" : it->second.c_str();
}


extern "C" void kp_board_page_size( const kp_board* board, double* width, double* height )
{
    double w = 0, h = 0;

    if( board && board->sch )
    {
        const kp::SchScreen& sc = board->sch->screens[(size_t) board->sch->sheets[(size_t) board->sheet].screen];
        w = sc.paperW;
        h = sc.paperH;
    }
    else if( board )
    {
        w = board->board.paperW;
        h = board->board.paperH;
    }

    if( width )
        *width = w;

    if( height )
        *height = h;
}


extern "C" const char* kp_paper_name( int32_t index ) { return kp::PaperName( index ); }


extern "C" int32_t kp_paper_size( const char* name, double* width, double* height )
{
    double w = 0, h = 0;

    if( !name || !kp::PaperSize( name, w, h ) )
        return 0;

    if( width )
        *width = w;

    if( height )
        *height = h;

    return 1;
}


extern "C" int32_t kp_edit_set_page( kp_doc* doc, const kp_board* board, const char* const* texts, double width, double height,
                                     char* error, size_t error_size )
{
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    {
                        const kp::PageSettings before = kp::ReadPageSettings( t.doc );
                        const kp::PageSettings after = changedPage( before, texts, width, height );

                        if( kp::SamePage( before, after ) )
                            return true;

                        if( !kp::CheckPage( after, err ) )
                            return false;

                        t.doc.Begin( kp::Tr( "Page settings" ) );
                        kp::WritePageSettings( t.doc, after );
                        t.doc.Commit();
                        return true;
                    } );
}


extern "C" void kp_board_set_project( kp_board* board, const kp_fab_input* files, const char* name )
{
    if( !board || board->sch )
        return;

    std::vector<kp::SchFile> list;

    if( files )
    {
        for( const kp::FabInput& f : files->files )
            list.push_back( { f.name, f.data } );
    }

    board->board.page = std::make_shared<kp::ProjectPage>( kp::ReadProjectPage( list, name ? name : "", "pcbnew" ) );
}


static const kp::ProjectPage* projectPage( const kp_board* board )
{
    return !board ? nullptr : board->sch ? board->sch->page.get() : board->board.page.get();
}


extern "C" const char* kp_board_drawing_sheet( const kp_board* board )
{
    const kp::ProjectPage* p = projectPage( board );
    return p ? p->fileName.c_str() : "";
}


extern "C" const char* kp_board_drawing_sheet_note( const kp_board* board )
{
    const kp::ProjectPage* p = projectPage( board );
    return p ? p->note.c_str() : "";
}


extern "C" kp_pdf* kp_sch_pdf( const kp_board* board, int32_t sheet, const kp_pdf_options* options, char* error,
                               size_t error_size )
{
    try
    {
        if( !board || !board->sch )
            throw std::runtime_error( kp::Tr( "Not a schematic" ) );

        kp::PdfOptions o = pdfOptions( options );
        o.sheet = sheet;
        std::unique_ptr<kp_pdf> pdf( new kp_pdf() );
        pdf->data = kp::SchematicPdf( *board->sch, o );
        return pdf.release();
    }
    catch( const std::exception& e )
    {
        copyError( error, error_size, e.what() );
        return nullptr;
    }
}


extern "C" kp_pdf* kp_board_pdf( const kp_board* board, const char* base_name, const char* pages,
                                 const kp_pdf_options* options, char* error, size_t error_size )
{
    try
    {
        if( !board || board->sch )
            throw std::runtime_error( kp::Tr( "Not a board" ) );

        std::vector<kp::BoardPdfPage> list( 1 );
        std::string                   name;

        for( const char* c = pages ? pages : "";; ++c )
        {
            if( *c == '~' && name.empty() && list.back().layers.empty() )
            {
                list.back().mirror = true;
                continue;
            }

            if( *c && *c != ',' && *c != ';' )
            {
                name += *c;
                continue;
            }

            if( !name.empty() )
            {
                int found = -1;

                for( size_t i = 0; i < board->board.layers.size(); ++i )
                {
                    if( board->board.layers[i].canonical == name )
                        found = (int) i;
                }

                if( found < 0 )
                    throw std::runtime_error( kp::TrF( "The board has no layer {0}", { name } ) );

                list.back().layers.push_back( found );
                name.clear();
            }

            if( *c == ';' && !list.back().layers.empty() )
                list.emplace_back();

            if( !*c )
                break;
        }

        if( list.back().layers.empty() )
            list.pop_back();

        std::unique_ptr<kp_pdf> pdf( new kp_pdf() );
        pdf->data = kp::BoardPdf( board->board, base_name && *base_name ? base_name : "board", list, pdfOptions( options ),
                                  pdf->notes );
        return pdf.release();
    }
    catch( const std::exception& e )
    {
        copyError( error, error_size, e.what() );
        return nullptr;
    }
}


extern "C" void kp_pdf_free( kp_pdf* pdf ) { delete pdf; }

extern "C" const char* kp_pdf_data( const kp_pdf* pdf, size_t* length )
{
    if( length )
        *length = pdf ? pdf->data.size() : 0;

    return pdf ? pdf->data.data() : "";
}

extern "C" int32_t kp_pdf_note_count( const kp_pdf* pdf ) { return pdf ? (int32_t) pdf->notes.size() : 0; }

extern "C" const char* kp_pdf_note( const kp_pdf* pdf, int32_t i )
{
    return pdf && i >= 0 && i < (int32_t) pdf->notes.size() ? pdf->notes[(size_t) i].c_str() : "";
}


extern "C" const char* kp_core_version( void )
{
    return "0.11.0";
}


// ---- Phase 7: schematic editing ---------------------------------------------------------------

static std::string textOf( const char* aData, size_t aLength )
{
    return aData ? std::string( aData, aLength ) : std::string();
}


#include "sch_document.h"
#include "sch_edit.h"

struct kp_sch_doc
{
    kp::SchDocument doc;
    std::string     textScratch;
    std::string     labelScratch;
    std::string     clipScratch;
};


extern "C" kp_sch_doc* kp_sch_doc_create( const kp_fab_input* files, int32_t root, char* error, size_t error_size )
{
    if( !files || files->files.empty() || root < 0 || root >= (int32_t) files->files.size() )
    {
        copyError( error, error_size, kp::Tr( "The file is empty" ) );
        return nullptr;
    }

    kp_sch_doc* d = new( std::nothrow ) kp_sch_doc();

    if( !d )
    {
        copyError( error, error_size, kp::Tr( "Out of memory" ) );
        return nullptr;
    }

    try
    {
        std::vector<kp::SchFile> in;

        for( const kp::FabInput& f : files->files )
            in.push_back( { f.name, f.data } );

        d->doc.Load( in, (size_t) root );
        d->doc.Build(); // the root sheet must read
    }
    catch( const std::exception& e )
    {
        copyError( error, error_size, kp::TrF( "The file could not be read: {0}", { e.what() } ) );
        delete d;
        return nullptr;
    }

    return d;
}


extern "C" void kp_sch_doc_free( kp_sch_doc* doc )
{
    delete doc;
}


extern "C" kp_board* kp_sch_doc_board( kp_sch_doc* doc, int32_t sheet, char* error, size_t error_size )
{
    if( !doc )
    {
        copyError( error, error_size, kp::Tr( "No document" ) );
        return nullptr;
    }

    std::shared_ptr<const kp::Schematic> sch;

    try
    {
        sch = doc->doc.Build();
    }
    catch( const std::bad_alloc& )
    {
        copyError( error, error_size, kp::Tr( "Out of memory (the board is too large)" ) );
        return nullptr;
    }
    catch( const std::exception& e )
    {
        copyError( error, error_size, kp::TrF( "The file could not be read: {0}", { e.what() } ) );
        return nullptr;
    }

    kp_board* b = buildSheet( sch, sheet, error, error_size );

    if( b )
    {
        b->docOwner = doc;
        b->docState = doc->doc.StateId();

        if( b->sheet >= 0 && b->sheet < (int) sch->sheets.size() )
        {
            const int scIdx = sch->sheets[(size_t) b->sheet].screen;

            if( scIdx >= 0 && scIdx < (int) sch->screens.size() )
            {
                const int file = sch->screens[(size_t) scIdx].file;

                if( file >= 0 && file < (int) doc->doc.FileCount() && doc->doc.FileEditable( (size_t) file ) )
                    b->docMap = doc->doc.Doc( (size_t) file ).LiveItems();
            }
        }
    }

    return b;
}


extern "C" int32_t kp_sch_doc_board_current( const kp_sch_doc* doc, const kp_board* board )
{
    return doc && board && board->sch && board->docOwner == doc && board->docState == doc->doc.StateId() ? 1 : 0;
}


extern "C" int32_t kp_sch_doc_file_count( const kp_sch_doc* doc )
{
    return doc ? (int32_t) doc->doc.FileCount() : 0;
}


extern "C" const char* kp_sch_doc_file_name( const kp_sch_doc* doc, int32_t file )
{
    return doc && file >= 0 && file < (int32_t) doc->doc.FileCount() ? doc->doc.FileName( (size_t) file ).c_str() : "";
}


extern "C" const char* kp_sch_doc_file_text( kp_sch_doc* doc, int32_t file, size_t* length )
{
    if( !doc || file < 0 || file >= (int32_t) doc->doc.FileCount() )
    {
        if( length )
            *length = 0;

        return "";
    }

    doc->textScratch = doc->doc.FileText( (size_t) file );

    if( length )
        *length = doc->textScratch.size();

    return doc->textScratch.c_str();
}


extern "C" int32_t kp_sch_doc_file_modified( const kp_sch_doc* doc, int32_t file )
{
    return doc && file >= 0 && file < (int32_t) doc->doc.FileCount() && doc->doc.FileModified( (size_t) file ) ? 1 : 0;
}


extern "C" int32_t kp_sch_doc_modified( const kp_sch_doc* doc ) { return doc && doc->doc.Modified() ? 1 : 0; }
extern "C" void    kp_sch_doc_mark_saved( kp_sch_doc* doc, int32_t file ) { if( doc ) doc->doc.MarkSaved( file ); }
extern "C" void    kp_sch_doc_mark_unsaved( kp_sch_doc* doc, int32_t file ) { if( doc ) doc->doc.MarkUnsaved( file ); }
extern "C" int32_t kp_sch_doc_can_undo( const kp_sch_doc* doc ) { return doc && doc->doc.CanUndo() ? 1 : 0; }
extern "C" int32_t kp_sch_doc_can_redo( const kp_sch_doc* doc ) { return doc && doc->doc.CanRedo() ? 1 : 0; }
extern "C" int32_t kp_sch_doc_undo( kp_sch_doc* doc ) { return doc && doc->doc.Undo() ? 1 : 0; }
extern "C" int32_t kp_sch_doc_redo( kp_sch_doc* doc ) { return doc && doc->doc.Redo() ? 1 : 0; }


extern "C" const char* kp_sch_doc_undo_label( kp_sch_doc* doc )
{
    if( !doc )
        return "";

    doc->labelScratch = doc->doc.UndoLabel();
    return doc->labelScratch.c_str();
}


extern "C" const char* kp_sch_doc_redo_label( kp_sch_doc* doc )
{
    if( !doc )
        return "";

    doc->labelScratch = doc->doc.RedoLabel();
    return doc->labelScratch.c_str();
}


template <typename F>
static int32_t runSchEdit( kp_sch_doc* doc, const kp_board* board, char* error, size_t error_size, F&& op )
{
    if( !doc || !board )
    {
        copyError( error, error_size, kp::Tr( "No document" ) );
        return 0;
    }

    if( !kp_sch_doc_board_current( doc, board ) )
    {
        copyError( error, error_size,
                   kp::Tr( "The schematic view is not up to date yet; wait a moment and try again" ) );
        return 0;
    }

    try
    {
        kp::SchEditTarget t { doc->doc, *board->sch, board->sheet };
        std::string       err;

        if( !op( t, err ) )
        {
            copyError( error, error_size, err );
            return 0;
        }
    }
    catch( const std::exception& e )
    {
        doc->doc.Cancel();
        copyError( error, error_size, kp::TrF( "Edit error: {0}", { e.what() } ) );
        return 0;
    }

    return 1;
}


static std::vector<kp::SchItemRef> schItems( const kp_item* items, int32_t count )
{
    std::vector<kp::SchItemRef> out;

    for( int32_t i = 0; items && i < count; ++i )
        out.push_back( { (kp::ItemType) items[i].type, items[i].index } );

    return out;
}


extern "C" int32_t kp_sch_edit_move( kp_sch_doc* doc, const kp_board* board, const kp_item* items, int32_t count,
                                     double dx, double dy, int32_t drag, char* error, size_t error_size )
{
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       { return kp::SchMoveItems( t, schItems( items, count ), dx, dy, drag != 0, err ); } );
}


extern "C" int32_t kp_sch_edit_rotate( kp_sch_doc* doc, const kp_board* board, const kp_item* item, char* error,
                                       size_t error_size )
{
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       {
                           std::vector<kp::SchItemRef> r = schItems( item, 1 );
                           return kp::SchRotateItem( t, r.empty() ? kp::SchItemRef() : r[0], err );
                       } );
}


extern "C" int32_t kp_sch_edit_mirror( kp_sch_doc* doc, const kp_board* board, const kp_item* item, int32_t mirror_x,
                                       char* error, size_t error_size )
{
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       {
                           std::vector<kp::SchItemRef> r = schItems( item, 1 );
                           return kp::SchMirrorItem( t, r.empty() ? kp::SchItemRef() : r[0], mirror_x != 0, err );
                       } );
}


/// Rotate schematic items 90 degrees counter-clockwise together.
extern "C" int32_t kp_sch_edit_rotate_items( kp_sch_doc* doc, const kp_board* board, const kp_item* items,
                                             int32_t count, char* error, size_t error_size )
{
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       { return kp::SchRotateItems( t, schItems( items, count ), err ); } );
}


/// Mirror schematic items together.
extern "C" int32_t kp_sch_edit_mirror_items( kp_sch_doc* doc, const kp_board* board, const kp_item* items,
                                             int32_t count, int32_t mirror_x, char* error, size_t error_size )
{
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       { return kp::SchMirrorItems( t, schItems( items, count ), mirror_x != 0, err ); } );
}


extern "C" const char* kp_sch_doc_copy( kp_sch_doc* doc, const kp_board* board, const kp_item* items, int32_t count,
                                        double x, double y, size_t* length )
{
    if( length )
        *length = 0;

    if( !doc || !board || !items || count <= 0 || !kp_sch_doc_board_current( doc, board ) )
        return nullptr;

    try
    {
        kp::SchEditTarget t { doc->doc, *board->sch, board->sheet };
        std::string       out, err;

        if( !kp::SchCopyItems( t, schItems( items, count ), x, y, out, err ) || out.empty() )
            return nullptr;

        doc->clipScratch = std::move( out );

        if( length )
            *length = doc->clipScratch.size();

        return doc->clipScratch.c_str();
    }
    catch( ... )
    {
        return nullptr;
    }
}


extern "C" int32_t kp_sch_edit_paste( kp_sch_doc* doc, const kp_board* board, const char* text, size_t length,
                                      double x, double y, int32_t* first, char* error, size_t error_size )
{
    if( first )
        *first = -1;

    int32_t added = 0;
    int     firstIdx = -1;
    int32_t ok = runSchEdit( doc, board, error, error_size,
                             [&]( kp::SchEditTarget& t, std::string& err )
                             {
                                 added = kp::SchPasteItems( t, text, length, x, y, &firstIdx, err );
                                 return added > 0;
                             } );

    if( !ok )
        return 0;

    if( first )
        *first = firstIdx;

    return added;
}


extern "C" int32_t kp_sch_edit_delete( kp_sch_doc* doc, const kp_board* board, const kp_item* items, int32_t count,
                                       char* error, size_t error_size )
{
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       { return kp::SchDeleteItems( t, schItems( items, count ), err ); } );
}


extern "C" int32_t kp_sch_edit_set_field( kp_sch_doc* doc, const kp_board* board, int32_t symbol, const char* name,
                                          const char* value, char* error, size_t error_size )
{
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       { return kp::SchSetField( t, symbol, name ? name : "", value ? value : "", err ); } );
}


extern "C" int32_t kp_sch_edit_set_label_text( kp_sch_doc* doc, const kp_board* board, int32_t label,
                                               const char* text, char* error, size_t error_size )
{
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       { return kp::SchSetLabelText( t, label, text ? text : "", err ); } );
}


extern "C" int32_t kp_sch_edit_set_page( kp_sch_doc* doc, const kp_board* board, const char* const* texts, double width,
                                         double height, int32_t all_sheets, char* error, size_t error_size )
{
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       {
                           const int              file = t.sch.screens[(size_t) t.sch.sheets[(size_t) t.sheet].screen].file;
                           const kp::PageSettings before = kp::ReadPageSettings( t.doc.Doc( (size_t) file ) );
                           const kp::PageSettings after = changedPage( before, texts, width, height );

                           if( kp::SamePage( before, after ) )
                               return true;

                           if( !kp::CheckPage( after, err ) )
                               return false;

                           t.doc.Begin( kp::Tr( "Page settings" ) );

                           for( const kp::SchScreen& sc : t.sch.screens )
                           {
                               if( ( !all_sheets && sc.file != file ) || !t.doc.FileEditable( (size_t) sc.file ) )
                                   continue;

                               const kp::PageSettings old = kp::ReadPageSettings( t.doc.Doc( (size_t) sc.file ) );
                               const kp::PageSettings now = kp::WithChanges( old, before, after );

                               if( !kp::SamePage( old, now ) )
                                   kp::WritePageSettings( t.doc.Edit( sc.file ), now );
                           }

                           t.doc.Commit();
                           return true;
                       } );
}


extern "C" int32_t kp_sch_edit_add_wire( kp_sch_doc* doc, const kp_board* board, const double* xy,
                                         int32_t point_count, char* error, size_t error_size )
{
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       {
                           std::vector<kp::Pt> pts;

                           for( int32_t i = 0; xy && i < point_count; ++i )
                               pts.emplace_back( xy[2 * i], xy[2 * i + 1] );

                           return kp::SchAddWire( t, pts, false, err );
                       } );
}


extern "C" int32_t kp_sch_edit_add_label( kp_sch_doc* doc, const kp_board* board, double x, double y,
                                          const char* text, int32_t kind, int32_t angle, char* error,
                                          size_t error_size )
{
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       {
                           kp::SchLabelKind k = kind == KP_SCH_LABEL_GLOBAL         ? kp::SchLabelKind::GLOBAL
                                                : kind == KP_SCH_LABEL_HIERARCHICAL ? kp::SchLabelKind::HIERARCHICAL
                                                                                    : kp::SchLabelKind::LOCAL;
                           return kp::SchAddLabel( t, kp::Pt( x, y ), text ? text : "", k, angle, err );
                       } );
}


extern "C" int32_t kp_sch_edit_add_bus( kp_sch_doc* doc, const kp_board* board, const double* xy,
                                        int32_t point_count, char* error, size_t error_size )
{
    std::vector<kp::Pt> pts;

    for( int32_t i = 0; xy && i < point_count; ++i )
        pts.emplace_back( xy[2 * i], xy[2 * i + 1] );

    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err ) { return kp::SchAddWire( t, pts, true, err ); } );
}


extern "C" int32_t kp_sch_edit_add_bus_entry( kp_sch_doc* doc, const kp_board* board, double x, double y, double dx,
                                              double dy, char* error, size_t error_size )
{
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       { return kp::SchAddBusEntry( t, kp::Pt( x, y ), kp::Pt( dx, dy ), err ); } );
}


/// The names last asked for, kept for the pointers given out.
static std::vector<std::string>& busNets( const kp_board* aBoard, int32_t aWire )
{
    static thread_local std::vector<std::string> names;
    names = aBoard && aBoard->sch ? kp::SchBusNets( *aBoard->sch, aBoard->sheet, aWire ) : std::vector<std::string>();
    return names;
}


/// The drawn content of the open sheet, or nullptr.
static const kp::SchScreen* openScreen( const kp_board* board )
{
    if( !board || !board->sch || board->sheet < 0 || board->sheet >= (int) board->sch->sheets.size() )
        return nullptr;

    const int screen = board->sch->sheets[(size_t) board->sheet].screen;
    return screen < 0 ? nullptr : &board->sch->screens[(size_t) screen];
}


extern "C" int32_t kp_sch_bus_net_count( const kp_board* board, int32_t wire )
{
    const kp::SchScreen* sc = openScreen( board );

    if( !sc || wire < 0 || wire >= (int32_t) sc->lines.size() || sc->lines[(size_t) wire].kind != kp::SchLine::BUS )
        return -1;

    return (int32_t) busNets( board, wire ).size();
}


extern "C" const char* kp_sch_bus_net( const kp_board* board, int32_t wire, int32_t index )
{
    const std::vector<std::string>& names = busNets( board, wire );
    return index >= 0 && index < (int32_t) names.size() ? names[(size_t) index].c_str() : "";
}


extern "C" int32_t kp_sch_edit_unfold_bus( kp_sch_doc* doc, const kp_board* board, int32_t wire, double x, double y,
                                           const char* nets, int32_t side_x, int32_t side_y, char* error,
                                           size_t error_size )
{
    std::vector<std::string> names( 1 );

    for( const char* p = nets ? nets : ""; *p; ++p )
    {
        if( *p == '\n' )
            names.emplace_back();
        else
            names.back() += *p;
    }

    names.erase( std::remove( names.begin(), names.end(), std::string() ), names.end() );
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       {
                           return kp::SchUnfoldBus( t, wire, kp::Pt( x, y ), names,
                                                    kp::Pt( side_x < 0 ? -1 : 1, side_y < 0 ? -1 : 1 ), err );
                       } );
}


extern "C" int32_t kp_sch_edit_add_sheet( kp_sch_doc* doc, const kp_board* board, double x, double y, double width,
                                          double height, const char* name, const char* file, char* error,
                                          size_t error_size )
{
    const kp::NewSheet sheet { kp::Pt( x, y ), kp::Pt( width, height ), name ? name : "", file ? file : "" };
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err ) { return kp::SchAddSheet( t, sheet, err ); } );
}


extern "C" int32_t kp_sch_edit_set_sheet_name( kp_sch_doc* doc, const kp_board* board, int32_t sheet,
                                               const char* name, char* error, size_t error_size )
{
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       { return kp::SchSetSheetName( t, sheet, name ? name : "", err ); } );
}


extern "C" int32_t kp_sch_sheet_missing_pins( const kp_board* board, int32_t sheet )
{
    return board && board->sch ? kp::SchMissingSheetPins( *board->sch, board->sheet, sheet ) : 0;
}


extern "C" int32_t kp_sch_edit_import_sheet_pins( kp_sch_doc* doc, const kp_board* board, int32_t sheet,
                                                  int32_t* added, char* error, size_t error_size )
{
    int           count = 0;
    const int32_t ok = runSchEdit( doc, board, error, error_size,
                                   [&]( kp::SchEditTarget& t, std::string& err )
                                   { return kp::SchImportSheetPins( t, sheet, &count, err ); } );

    if( added )
        *added = ok ? count : 0;

    return ok;
}


extern "C" const char* kp_sch_label_text( const kp_board* board, int32_t label )
{
    const kp::SchScreen* sc = openScreen( board );
    return sc && label >= 0 && label < (int32_t) sc->labels.size() ? sc->labels[(size_t) label].text.c_str() : "";
}


extern "C" int32_t kp_sch_label_shape( const kp_board* board, int32_t label )
{
    const kp::SchScreen* sc = openScreen( board );

    if( !sc || label < 0 || label >= (int32_t) sc->labels.size() )
        return -1;

    const kp::SchLabel& L = sc->labels[(size_t) label];

    if( L.kind != kp::SchLabel::GLOBAL && L.kind != kp::SchLabel::HIERARCHICAL )
        return -1;

    return std::min( (int32_t) L.shape, (int32_t) kp::LabelShape::PASSIVE );
}


extern "C" int32_t kp_sch_edit_set_label_shape( kp_sch_doc* doc, const kp_board* board, int32_t label, int32_t shape,
                                                char* error, size_t error_size )
{
    const int32_t kind = std::max( 0, std::min( shape, (int32_t) kp::LabelShape::PASSIVE ) );
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       { return kp::SchSetLabelShape( t, label, (kp::LabelShape) kind, err ); } );
}


extern "C" int32_t kp_sch_edit_add_no_connect( kp_sch_doc* doc, const kp_board* board, double x, double y,
                                               char* error, size_t error_size )
{
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       { return kp::SchAddNoConnect( t, kp::Pt( x, y ), err ); } );
}


extern "C" int32_t kp_sch_edit_add_symbol( kp_sch_doc* doc, const kp_board* board, const char* library,
                                           const char* symbol, size_t length, int32_t unit, double x, double y,
                                           int32_t find_place, int32_t angle, const char* reference, char* placed, size_t placed_size,
                                           char* error, size_t error_size )
{
    std::string got;
    int32_t     ok = runSchEdit( doc, board, error, error_size,
                                 [&]( kp::SchEditTarget& t, std::string& err )
                                 {
                                     kp::NewSymbol s;
                                     s.library = library ? library : "";
                                     s.text = textOf( symbol, length );
                                     s.unit = unit;
                                     s.pos = kp::Pt( x, y );
                                     s.angle = angle;
                                     s.findPlace = find_place != 0;
                                     s.reference = reference ? reference : "";
                                     return kp::SchAddSymbol( t, s, err, &got );
                                 } );

    if( placed )
        copyError( placed, placed_size, got );

    return ok;
}


extern "C" int32_t kp_sch_edit_add_junction( kp_sch_doc* doc, const kp_board* board, double x, double y,
                                             char* error, size_t error_size )
{
    return runSchEdit( doc, board, error, error_size,
                       [&]( kp::SchEditTarget& t, std::string& err )
                       { return kp::SchAddJunction( t, kp::Pt( x, y ), err ); } );
}


extern "C" int32_t kp_sch_edit_annotate( kp_sch_doc* doc, const kp_board* board, int32_t order, int32_t reset,
                                         int32_t* changed, char* error, size_t error_size )
{
    int     count = 0;
    int32_t ok = runSchEdit( doc, board, error, error_size,
                             [&]( kp::SchEditTarget& t, std::string& err )
                             { return kp::SchAnnotate( t, order, reset != 0, &count, err ); } );

    if( changed )
        *changed = ok ? count : 0;

    return ok;
}


extern "C" int32_t kp_sch_edit_route( const kp_board* board, const double* xy, int32_t point_count, double grid,
                                      double snap_radius, double* out_xy, int32_t max_points, int32_t* start_kind,
                                      int32_t* end_kind )
{
    if( start_kind )
        *start_kind = KP_SCH_ANCHOR_NONE;

    if( end_kind )
        *end_kind = KP_SCH_ANCHOR_NONE;

    if( !board || !board->sch || !xy || point_count < 2 )
        return 0;

    std::vector<kp::Pt> stroke;

    for( int32_t i = 0; i < point_count; ++i )
        stroke.emplace_back( xy[2 * i], xy[2 * i + 1] );

    kp::SchRoute r;

    try
    {
        r = kp::SchRouteStroke( *board->sch, board->sheet, stroke, grid, snap_radius );
    }
    catch( const std::exception& )
    {
        return 0;
    }

    if( start_kind )
        *start_kind = (int32_t) r.start;

    if( end_kind )
        *end_kind = (int32_t) r.end;

    for( int32_t i = 0; out_xy && i < (int32_t) r.points.size() && i < max_points; ++i )
    {
        out_xy[2 * i] = r.points[(size_t) i].x;
        out_xy[2 * i + 1] = r.points[(size_t) i].y;
    }

    return (int32_t) r.points.size();
}


extern "C" int32_t kp_sch_snap( const kp_board* board, double x, double y, double grid, double snap_radius,
                                double* out_x, double* out_y )
{
    if( !board || !board->sch )
        return -1;

    kp::SchRoute r;

    try
    {
        r = kp::SchSnapPoint( *board->sch, board->sheet, kp::Pt( x, y ), grid, snap_radius );
    }
    catch( const std::exception& )
    {
        return -1;
    }

    if( r.points.empty() )
        return -1;

    if( out_x )
        *out_x = r.points.front().x;

    if( out_y )
        *out_y = r.points.front().y;

    return (int32_t) r.start;
}


// ---- Phase 7: update PCB from schematic

struct kp_pcb_update
{
    kp::PcbUpdate plan;
    std::map<std::string, std::string> libraries; ///< fpid -> .kicad_mod text
    std::vector<std::string> needed;              ///< fpids still without text

    void listNeeded()
    {
        needed.clear();

        for( const kp::PcbUpdate::MissingFootprint& m : plan.missing )
        {
            const std::string& id = m.footprint.fpid;

            if( m.footprint.libText.empty() && !id.empty() && !libraries.count( id )
                && std::find( needed.begin(), needed.end(), id ) == needed.end() )
                needed.push_back( id );
        }
    }
};


extern "C" kp_pcb_update* kp_sch_pcb_plan( const kp_board* schematic, const kp_board* board )
{
    if( !schematic || !schematic->sch || !board || board->sch )
        return nullptr;

    kp_pcb_update* u = new kp_pcb_update();
    kp::PlanPcbUpdate( *schematic->sch, board->board, u->plan );
    u->listNeeded();
    return u;
}


extern "C" void kp_pcb_update_free( kp_pcb_update* update )
{
    delete update;
}


extern "C" void kp_pcb_update_get_counts( const kp_pcb_update* update, kp_pcb_update_counts* out )
{
    if( !out )
        return;

    *out = kp_pcb_update_counts {};

    if( !update )
        return;

    const kp::UpdateCounts& c = update->plan.counts;
    out->symbols = c.symbols;
    out->footprints = c.footprints;
    out->matched_by_path = c.matchedByPath;
    out->matched_by_reference = c.matchedByReference;
    out->reference_changes = c.referenceChanges;
    out->value_changes = c.valueChanges;
    out->association_changes = c.associationChanges;
    out->footprint_differs = c.footprintDiffers;
    out->pads_connected = c.padsConnected;
    out->pads_reconnected = c.padsReconnected;
    out->pads_disconnected = c.padsDisconnected;
    out->nets_added = c.netsAdded;
    out->nets_renamed = c.netsRenamed;
    out->nets_removed = c.netsRemoved;
    out->missing_footprints = c.missingFootprints;
    out->extra_footprints = c.extraFootprints;
    out->nets_with_items_left = c.netsWithItemsLeft;
    out->warnings = c.warnings;
    out->changes = c.changes;
    out->incomplete = update->plan.incomplete ? 1 : 0;
    out->items_reconnected = c.itemsReconnected;
    out->zones_reconnected = c.zonesReconnected;
    out->field_updates = c.fieldUpdates;
    out->attribute_changes = c.attributeChanges;
    out->pin_updates = c.pinUpdates;
    out->footprints_added = c.footprintsAdded;
}


extern "C" int32_t kp_pcb_update_count( const kp_pcb_update* update )
{
    return update ? (int32_t) update->plan.lines.size() : 0;
}


extern "C" void kp_pcb_update_get( const kp_pcb_update* update, int32_t index, kp_pcb_update_line* out )
{
    if( !out )
        return;

    *out = kp_pcb_update_line { 0, 0, -1 };

    if( !update || index < 0 || index >= (int32_t) update->plan.lines.size() )
        return;

    const kp::UpdateLine& l = update->plan.lines[(size_t) index];
    out->kind = (int32_t) l.kind;
    out->severity = (int32_t) l.severity;
    out->footprint = l.footprint;
}


extern "C" const char* kp_pcb_update_text( const kp_pcb_update* update, int32_t index )
{
    if( !update || index < 0 || index >= (int32_t) update->plan.lines.size() )
        return "";

    return update->plan.lines[(size_t) index].text.c_str();
}


extern "C" int32_t kp_edit_update_from_schematic( kp_doc* doc, const kp_board* board, const kp_board* schematic,
                                                  char* error, size_t error_size )
{
    if( !schematic || !schematic->sch )
    {
        copyError( error, error_size, kp::Tr( "No schematic" ) );
        return 0;
    }

    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    { return kp::UpdatePcbFromSchematic( t, *schematic->sch, err ); } );
}


// ---- Phase 8: boards from scratch

#include "place.h"
#include "libpack.h"
#include "sym_library.h"

extern "C" kp_doc* kp_doc_create_new_board( int32_t copper_layers, char* error, size_t error_size )
{
    std::string text = kp::NewBoardText( copper_layers );
    return kp_doc_create( text.data(), text.size(), error, error_size );
}


extern "C" int32_t kp_board_is_blank( const kp_board* board )
{
    if( !board )
        return 0;

    return ( board->sch ? kp::IsBlank( *board->sch ) : kp::IsBlank( board->board ) ) ? 1 : 0;
}


extern "C" int32_t kp_edit_start_board( kp_doc* doc, const kp_board* board, int32_t copper_layers, double width, double height,
                                        char* error, size_t error_size )
{
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    { return kp::StartBoard( t, copper_layers, width, height, err ); } );
}


extern "C" int32_t kp_edit_add_outline( kp_doc* doc, const kp_board* board, const double* xy, int32_t point_count,
                                        char* error, size_t error_size )
{
    std::vector<kp::Pt> pts;

    for( int32_t i = 0; xy && i < point_count; ++i )
        pts.emplace_back( xy[2 * i], xy[2 * i + 1] );

    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err ) { return kp::AddBoardOutline( t, pts, err ); } );
}


extern "C" int32_t kp_edit_place_footprint( kp_doc* doc, const kp_board* board, const char* lib_text, size_t lib_length,
                                            const char* fpid, double x, double y, double angle, int32_t back,
                                            const char* reference, const char* value, char* error, size_t error_size )
{
    kp::NewFootprint f;
    f.libText.assign( lib_text ? lib_text : "", lib_text ? lib_length : 0 );
    f.fpid = fpid ? fpid : "";
    f.pos = kp::Pt( x, y );
    f.angle = angle;
    f.back = back != 0;
    f.reference = reference ? reference : "";
    f.value = value ? value : "";
    const std::string id = f.fpid.empty() ? kp::Tr( "Footprint" ) : f.fpid;
    std::string       label = kp::TrF( "Add {0}", { f.reference.empty() ? id : f.reference } );

    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err ) { return kp::AddFootprints( t, { f }, label, err ); } );
}


extern "C" int32_t kp_edit_add_footprint( kp_doc* doc, const kp_board* board, const char* lib_text, size_t lib_length,
                                          const char* fpid, double x, double y, double angle, const char* reference,
                                          const char* value, char* error, size_t error_size )
{
    return kp_edit_place_footprint( doc, board, lib_text, lib_length, fpid, x, y, angle, 0, reference, value, error,
                                    error_size );
}


extern "C" int32_t kp_pcb_update_library_count( const kp_pcb_update* update )
{
    return update ? (int32_t) update->needed.size() : 0;
}


extern "C" const char* kp_pcb_update_library_id( const kp_pcb_update* update, int32_t index )
{
    return update && index >= 0 && index < (int32_t) update->needed.size() ? update->needed[(size_t) index].c_str() : "";
}


extern "C" void kp_pcb_update_set_footprint( kp_pcb_update* update, const kp_board* board, const char* fpid,
                                             const char* lib_text, size_t lib_length )
{
    if( !update || !board || !fpid || !lib_text )
        return;

    update->libraries[fpid] = std::string( lib_text, lib_length );
    kp::ResolveMissingFootprints( update->plan, board->board,
                                  [&]( const std::string& id )
                                  {
                                      auto it = update->libraries.find( id );
                                      return it == update->libraries.end() ? std::string() : it->second;
                                  } );
    update->listNeeded();
}


extern "C" int32_t kp_edit_apply_pcb_update( kp_doc* doc, const kp_board* board, const kp_pcb_update* update,
                                             char* error, size_t error_size )
{
    if( !update )
    {
        copyError( error, error_size, kp::Tr( "No document" ) );
        return 0;
    }

    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err ) { return kp::ApplyPcbUpdate( t, update->plan, err ); } );
}


extern "C" kp_board* kp_footprint_preview( const char* lib_text, size_t lib_length, char* error, size_t error_size )
{
    kp_doc* doc = kp_doc_create_new_board( 2, error, error_size );

    if( !doc )
        return nullptr;

    kp_board* empty = kp_board_load_doc( doc, error, error_size );
    kp_board* out = nullptr;

    if( empty && kp_edit_add_footprint( doc, empty, lib_text, lib_length, nullptr, 0, 0, 0, nullptr, nullptr, error,
                                        error_size ) )
    {
        size_t      len = 0;
        const char* text = kp_doc_text( doc, &len );
        out = kp_board_load( text, len, error, error_size );
    }

    if( empty )
        kp_board_free( empty );

    kp_doc_free( doc );
    return out;
}


struct kp_fp_lib_table
{
    std::vector<kp::FpLibRow> rows;
};

extern "C" kp_fp_lib_table* kp_fp_lib_table_parse( const char* data, size_t length )
{
    auto* t = new kp_fp_lib_table;

    try
    {
        t->rows = kp::ParseFpLibTable( std::string( data ? data : "", data ? length : 0 ) );
    }
    catch( const std::exception& )
    {
        t->rows.clear();
    }

    return t;
}

extern "C" void kp_fp_lib_table_free( kp_fp_lib_table* table )
{
    delete table;
}

extern "C" int32_t kp_fp_lib_table_count( const kp_fp_lib_table* table )
{
    return table ? (int32_t) table->rows.size() : 0;
}

static const kp::FpLibRow* fpRow( const kp_fp_lib_table* t, int32_t i )
{
    return t && i >= 0 && i < (int32_t) t->rows.size() ? &t->rows[(size_t) i] : nullptr;
}

extern "C" const char* kp_fp_lib_table_name( const kp_fp_lib_table* t, int32_t i )
{
    return fpRow( t, i ) ? fpRow( t, i )->name.c_str() : "";
}

extern "C" const char* kp_fp_lib_table_uri( const kp_fp_lib_table* t, int32_t i )
{
    return fpRow( t, i ) ? fpRow( t, i )->uri.c_str() : "";
}

extern "C" const char* kp_fp_lib_table_descr( const kp_fp_lib_table* t, int32_t i )
{
    return fpRow( t, i ) ? fpRow( t, i )->descr.c_str() : "";
}


// ---------------------------------------------------------------------------------------------
// Phase 9: library parts from datasheet data

#include "fpgen.h"
#include "symgen.h"

struct kp_libpack
{
    kp::LibPack pack;

    const kp::LibPack::Library* Library( int32_t aIndex ) const
    {
        return aIndex >= 0 && size_t( aIndex ) < pack.Libraries().size() ? &pack.Libraries()[size_t( aIndex )] : nullptr;
    }

    const kp::LibPack::Item* Item( int32_t aIndex ) const
    {
        return aIndex >= 0 && size_t( aIndex ) < pack.Items().size() ? &pack.Items()[size_t( aIndex )] : nullptr;
    }
};

extern "C" kp_libpack* kp_libpack_open( const void* data, size_t length, char* error, size_t error_size )
{
    try
    {
        return new kp_libpack { kp::LibPack( static_cast<const uint8_t*>( data ), length ) };
    }
    catch( const std::bad_alloc& )
    {
        copyError( error, error_size, kp::Tr( "Out of memory" ) );
    }
    catch( const std::exception& e )
    {
        copyError( error, error_size, e.what() );
    }

    return nullptr;
}

extern "C" void kp_libpack_free( kp_libpack* pack )
{
    delete pack;
}

extern "C" const char* kp_libpack_source( const kp_libpack* pack )
{
    return pack ? pack->pack.Source().c_str() : "";
}

extern "C" const char* kp_libpack_version( const kp_libpack* pack )
{
    return pack ? pack->pack.Version().c_str() : "";
}

extern "C" const char* kp_libpack_licence( const kp_libpack* pack )
{
    return pack ? pack->pack.Licence().c_str() : "";
}

extern "C" int32_t kp_libpack_library_count( const kp_libpack* pack )
{
    return pack ? int32_t( pack->pack.Libraries().size() ) : 0;
}

extern "C" const char* kp_libpack_library_name( const kp_libpack* pack, int32_t library )
{
    const auto* lib = pack ? pack->Library( library ) : nullptr;
    return lib ? lib->name.c_str() : "";
}

extern "C" int32_t kp_libpack_library_first( const kp_libpack* pack, int32_t library )
{
    const auto* lib = pack ? pack->Library( library ) : nullptr;
    return lib ? lib->first : 0;
}

extern "C" int32_t kp_libpack_library_size( const kp_libpack* pack, int32_t library )
{
    const auto* lib = pack ? pack->Library( library ) : nullptr;
    return lib ? lib->count : 0;
}

extern "C" int32_t kp_libpack_item_count( const kp_libpack* pack )
{
    return pack ? int32_t( pack->pack.Items().size() ) : 0;
}

extern "C" int32_t kp_libpack_item_library( const kp_libpack* pack, int32_t item )
{
    const auto* it = pack ? pack->Item( item ) : nullptr;
    return it ? it->library : -1;
}

extern "C" const char* kp_libpack_item_name( const kp_libpack* pack, int32_t item )
{
    const auto* it = pack ? pack->Item( item ) : nullptr;
    return it ? it->name.c_str() : "";
}

extern "C" const char* kp_libpack_item_descr( const kp_libpack* pack, int32_t item )
{
    const auto* it = pack ? pack->Item( item ) : nullptr;
    return it ? it->descr.c_str() : "";
}

extern "C" int32_t kp_libpack_find( const kp_libpack* pack, const char* id )
{
    return pack && id ? pack->pack.Find( id ) : -1;
}

extern "C" int32_t kp_libpack_search( const kp_libpack* pack, const char* query, int32_t library, int32_t* items,
                                      int32_t max )
{
    if( !pack || !items || max <= 0 )
        return 0;

    try
    {
        std::vector<int32_t> found = pack->pack.Search( query ? query : "", library, size_t( max ) );
        std::copy( found.begin(), found.end(), items );
        return int32_t( found.size() );
    }
    catch( const std::exception& )
    {
        return 0;
    }
}

extern "C" char* kp_libpack_read( const kp_libpack* pack, int32_t item, size_t* length )
{
    if( length )
        *length = 0;

    try
    {
        std::string text;

        if( !pack || !pack->pack.Read( item, text ) )
            return nullptr;

        char* out = new char[text.size() + 1];
        std::memcpy( out, text.c_str(), text.size() + 1 );

        if( length )
            *length = text.size();

        return out;
    }
    catch( const std::exception& )
    {
        return nullptr;
    }
}

extern "C" void kp_libpack_text_free( char* text )
{
    delete[] text;
}


// ---- symbol libraries ------------------------------------------------------------------------

/// A copy for kp_libpack_text_free.
static char* textCopy( const std::string& aText, size_t* aLength )
{
    char* out = new char[aText.size() + 1];
    std::memcpy( out, aText.c_str(), aText.size() + 1 );

    if( aLength )
        *aLength = aText.size();

    return out;
}


extern "C" char* kp_libpack_symbol( const kp_libpack* pack, int32_t item, size_t* length )
{
    if( length )
        *length = 0;

    const kp::LibPack::Item* it = pack ? pack->Item( item ) : nullptr;

    if( !it )
        return nullptr;

    try
    {
        const std::string library = pack->pack.Libraries()[size_t( it->library )].name;
        int               version = 0;

        // parents are in the same library
        const kp::Tokens symbol = kp::FlattenSymbol(
                it->name,
                [&]( const std::string& aName )
                {
                    std::string text;

                    if( !pack->pack.Read( pack->pack.Find( library + ":" + aName ), text ) )
                        return std::string();

                    const kp::SymbolLibrary one( std::move( text ) );
                    version = one.Version();
                    return one.Text( aName );
                } );
        return textCopy( kp::SymbolLibraryText( symbol, version ), length );
    }
    catch( const std::exception& )
    {
        return nullptr;
    }
}


struct kp_symlib
{
    kp::SymbolLibrary library;

    const kp::SymbolInfo* Symbol( int32_t aIndex ) const
    {
        const auto& all = library.Symbols();
        return aIndex >= 0 && size_t( aIndex ) < all.size() ? &all[size_t( aIndex )] : nullptr;
    }
};


extern "C" kp_symlib* kp_symlib_open( const char* text, size_t length, char* error, size_t error_size )
{
    try
    {
        return new kp_symlib { kp::SymbolLibrary( textOf( text, length ) ) };
    }
    catch( const std::exception& e )
    {
        copyError( error, error_size, e.what() );
        return nullptr;
    }
}


extern "C" void kp_symlib_free( kp_symlib* library )
{
    delete library;
}


extern "C" int32_t kp_symlib_count( const kp_symlib* library )
{
    return library ? (int32_t) library->library.Symbols().size() : 0;
}


extern "C" const char* kp_symlib_name( const kp_symlib* library, int32_t index )
{
    const kp::SymbolInfo* s = library ? library->Symbol( index ) : nullptr;
    return s ? s->name.c_str() : "";
}


extern "C" const char* kp_symlib_descr( const kp_symlib* library, int32_t index )
{
    const kp::SymbolInfo* s = library ? library->Symbol( index ) : nullptr;
    return s ? s->description.c_str() : "";
}


extern "C" const char* kp_symlib_keywords( const kp_symlib* library, int32_t index )
{
    const kp::SymbolInfo* s = library ? library->Symbol( index ) : nullptr;
    return s ? s->keywords.c_str() : "";
}


extern "C" char* kp_symlib_symbol( const kp_symlib* library, int32_t index, size_t* length, char* error,
                                   size_t error_size )
{
    if( length )
        *length = 0;

    const kp::SymbolInfo* s = library ? library->Symbol( index ) : nullptr;

    if( !s )
        return nullptr;

    try
    {
        return textCopy( library->library.Single( s->name ), length );
    }
    catch( const std::exception& e )
    {
        copyError( error, error_size, e.what() );
        return nullptr;
    }
}


extern "C" int32_t kp_symbol_unit_count( const char* symbol, size_t length )
{
    try
    {
        const kp::SymbolLibrary one( textOf( symbol, length ) );

        if( one.Symbols().empty() )
            return 0;

        const kp::Tokens tokens = kp::Tokens::Parse( one.Text( one.Symbols()[0].name ) );
        return std::max( 1, kp::ParseLibSymbol( tokens, one.Version() ).unitCount );
    }
    catch( const std::exception& )
    {
        return 0;
    }
}

struct kp_libgen
{
    bool                     ok = false;
    std::string              name, text, error;
    std::vector<std::string> warnings;
};

static kp_libgen* libgenRun( const std::function<bool( kp_libgen& )>& aWork )
{
    auto* r = new kp_libgen;

    try
    {
        r->ok = aWork( *r );
    }
    catch( const std::bad_alloc& )
    {
        r->ok = false;
        r->error = kp::Tr( "Out of memory" );
    }
    catch( const std::exception& e )
    {
        r->ok = false;
        r->error = kp::TrF( "Error: {0}", { e.what() } );
    }

    if( !r->ok )
        r->text.clear();

    return r;
}

extern "C" kp_libgen* kp_libgen_footprint( const char* json, size_t length )
{
    return libgenRun( [&]( kp_libgen& r )
                      {
                          kp::PackageSpec   spec;
                          kp::GeneratedPart part;

                          if( !kp::ParsePackageSpec( textOf( json, length ), spec, r.error )
                              || !kp::GenerateFootprint( spec, part, r.error ) )
                          {
                              return false;
                          }

                          r.name = part.name;
                          r.text = part.text;
                          r.warnings = part.warnings;
                          return true;
                      } );
}

extern "C" kp_libgen* kp_libgen_symbol( const char* json, size_t length )
{
    return libgenRun( [&]( kp_libgen& r )
                      {
                          kp::SymbolSpec    spec;
                          kp::GeneratedPart part;

                          if( !kp::ParseSymbolSpec( textOf( json, length ), spec, r.error )
                              || !kp::GenerateSymbol( spec, part, r.error ) )
                          {
                              return false;
                          }

                          r.name = part.name;
                          r.text = part.text;
                          r.warnings = part.warnings;
                          return true;
                      } );
}

extern "C" kp_libgen* kp_libgen_put_symbols( const char* library, size_t library_length, const char* symbol_lib,
                                             size_t symbol_length )
{
    return libgenRun( [&]( kp_libgen& r )
                      {
                          return kp::PutSymbolsInLibrary( textOf( library, library_length ),
                                                          textOf( symbol_lib, symbol_length ), r.text, r.error );
                      } );
}

extern "C" kp_libgen* kp_libgen_put_table_row( const char* table, size_t length, int32_t symbols, const char* name,
                                               const char* uri, const char* descr )
{
    return libgenRun( [&]( kp_libgen& r )
                      {
                          if( !name || !*name || !uri || !*uri )
                          {
                              r.error = kp::Tr( "Not a library table" );
                              return false;
                          }

                          return kp::PutLibraryRow( textOf( table, length ), symbols != 0, name, uri,
                                                    descr ? descr : "", r.text, r.error );
                      } );
}

extern "C" int32_t kp_libgen_ok( const kp_libgen* result )
{
    return result && result->ok ? 1 : 0;
}

extern "C" const char* kp_libgen_name( const kp_libgen* result )
{
    return result ? result->name.c_str() : "";
}

extern "C" const char* kp_libgen_text( const kp_libgen* result, size_t* length )
{
    if( length )
        *length = result ? result->text.size() : 0;

    return result ? result->text.c_str() : "";
}

extern "C" const char* kp_libgen_error( const kp_libgen* result )
{
    return result ? result->error.c_str() : "";
}

extern "C" int32_t kp_libgen_warning_count( const kp_libgen* result )
{
    return result ? (int32_t) result->warnings.size() : 0;
}

extern "C" const char* kp_libgen_warning( const kp_libgen* result, int32_t index )
{
    if( !result || index < 0 || index >= (int32_t) result->warnings.size() )
        return "";

    return result->warnings[(size_t) index].c_str();
}

extern "C" void kp_libgen_free( kp_libgen* result )
{
    delete result;
}

/// A one-sheet schematic showing the first symbol of a library in the middle of an A4 page.
static bool symbolPreviewSchematic( const std::string& aLibrary, std::string& aOut, std::string& aError )
{
    kp::SPool   pool;
    kp::SReader reader( aLibrary.data(), aLibrary.size() );
    kp::N       root = reader.ParseAll( pool );
    kp::N       sym;

    if( root.isList() && root.head() == "kicad_symbol_lib" )
        sym = root.find( "symbol" );

    if( !sym || !sym.arg( 0 ).isString() )
    {
        aError = kp::Tr( "Not a symbol library" );
        return false;
    }

    std::string  libId = "Preview:" + std::string( sym.str( 0 ) );
    std::string  body = kp::QuoteString( libId )
                       + aLibrary.substr( sym.arg( 0 ).end(), sym.end() - sym.arg( 0 ).end() );
    const double px = 101.6, py = 101.6;
    std::string  fields;

    for( const char* key : { "Reference", "Value" } )
    {
        for( kp::N p = sym.first(); p; p = p.next() )
        {
            if( !p.isList() || p.head() != "property" || p.str( 0 ) != key )
                continue;

            kp::N       at = p.find( "at" );
            std::string value( p.str( 1 ) );

            if( std::string( key ) == "Reference" )
                value += "?";

            fields += "\t\t(property " + kp::QuoteString( key ) + " " + kp::QuoteString( value ) + " (at "
                      + kp::FormatNumber( px + at.num( 0 ) ) + " " + kp::FormatNumber( py - at.num( 1 ) )
                      + " 0) (effects (font (size 1.27 1.27))))\n";
        }
    }

    aOut = "(kicad_sch\n\t(version 20250114)\n\t(generator \"netloom\")\n\t(generator_version \"0.9\")\n\t(uuid "
           + kp::QuoteString( kp::NewUuid() ) + ")\n\t(paper \"A4\")\n\t(lib_symbols\n\t\t(symbol " + body
           + "\n\t)\n\t(symbol\n\t\t(lib_id " + kp::QuoteString( libId ) + ")\n\t\t(at " + kp::FormatNumber( px ) + " "
           + kp::FormatNumber( py ) + " 0)\n\t\t(unit 1)\n\t\t(in_bom yes)\n\t\t(on_board yes)\n\t\t(uuid "
           + kp::QuoteString( kp::NewUuid() ) + ")\n" + fields
           + "\t)\n\t(sheet_instances\n\t\t(path \"/\" (page \"1\"))\n\t)\n)\n";
    return true;
}

extern "C" kp_board* kp_symbol_preview( const char* symbol_lib, size_t length, char* error, size_t error_size )
{
    std::string sch, err;

    try
    {
        if( !symbolPreviewSchematic( textOf( symbol_lib, length ), sch, err ) )
        {
            copyError( error, error_size, err );
            return nullptr;
        }
    }
    catch( const std::exception& e )
    {
        copyError( error, error_size, kp::TrF( "The file could not be read: {0}", { e.what() } ) );
        return nullptr;
    }

    kp_fab_input* in = kp_fab_input_new();
    kp_fab_input_add( in, "preview.kicad_sch", sch.data(), sch.size() );
    kp_board* b = kp_board_load_sch( in, 0, 0, error, error_size );
    kp_fab_input_free( in );
    return b;
}


// ---- YH0: transmission line impedance ---------------------------------------------------

#include "field_solver.h"
#include "impedance.h"
#include "materials.h"

namespace
{

kp_line_z toC( const kp::LineImpedance& aZ )
{
    return { aZ.z0, aZ.epsEff, aZ.delayPsPerCm };
}


kp_pair_z toC( const kp::PairImpedance& aZ )
{
    return { aZ.z0Even, aZ.z0Odd, aZ.zDiff, aZ.epsEffEven, aZ.epsEffOdd, aZ.delayEvenPsPerCm,
             aZ.delayOddPsPerCm };
}

} // namespace


extern "C" kp_line_z kp_calc_microstrip( double er, double h, double t, double w, double freq )
{
    return toC( kp::Microstrip( er, h, t, w, freq ) );
}


extern "C" kp_line_z kp_calc_stripline( double er, double h, double t, double w, double a, double freq )
{
    return toC( kp::Stripline( er, h, t, w, a, freq ) );
}


extern "C" kp_pair_z kp_calc_coupled_microstrip( double er, double h, double t, double w, double s,
                                                 double freq )
{
    return toC( kp::CoupledMicrostrip( er, h, t, w, s, freq ) );
}


extern "C" kp_pair_z kp_calc_coupled_stripline( double er, double h, double t, double w, double s, double a,
                                                double freq )
{
    return toC( kp::CoupledStripline( er, h, t, w, s, a, freq ) );
}


extern "C" double kp_calc_microstrip_width( double er, double h, double t, double z0, double freq )
{
    return kp::MicrostripWidth( er, h, t, z0, freq );
}


extern "C" double kp_calc_stripline_width( double er, double h, double t, double z0, double a, double freq )
{
    return kp::StriplineWidth( er, h, t, z0, a, freq );
}


extern "C" double kp_calc_coupled_microstrip_width( double er, double h, double t, double zdiff, double s,
                                                    double freq )
{
    return kp::CoupledMicrostripWidth( er, h, t, zdiff, s, freq );
}


extern "C" double kp_calc_coupled_stripline_width( double er, double h, double t, double zdiff, double s,
                                                   double a, double freq )
{
    return kp::CoupledStriplineWidth( er, h, t, zdiff, s, a, freq );
}


extern "C" kp_line_z kp_calc_covered_microstrip( double er, double h, double t, double w, double d,
                                                 double er_cover, double freq )
{
    return toC( kp::CoveredMicrostrip( er, h, t, w, d, er_cover, freq ) );
}


extern "C" double kp_calc_covered_microstrip_width( double er, double h, double t, double z0, double d,
                                                    double er_cover, double freq )
{
    return kp::CoveredMicrostripWidth( er, h, t, z0, d, er_cover, freq );
}


namespace
{

kp_line_z fieldToC( const kp::FieldResult& aR )
{
    if( !aR.ok )
        return { 0.0, 0.0, 0.0 };

    // sqrt( eps ) / c in s/m -> ps/cm
    return { aR.z0, aR.epsEff, std::sqrt( aR.epsEff ) / 299792458.0 * 1e10 };
}

} // namespace


extern "C" kp_line_z kp_field_covered_microstrip( double er, double h, double t, double w, double d,
                                                  double er_cover )
{
    return fieldToC( kp::FieldCoveredMicrostrip( er, h, t, w, d, er_cover ) );
}


extern "C" kp_line_z kp_field_coplanar( double er, double h, double t, double w, double s, int32_t grounded )
{
    return fieldToC( kp::FieldCoplanar( er, h, t, w, s, grounded != 0 ) );
}


extern "C" double kp_field_covered_microstrip_width( double er, double h, double t, double z0, double d,
                                                     double er_cover )
{
    // the closed form lands within a few percent: two or three field solutions from there
    const double guess = kp::CoveredMicrostripWidth( er, h, t, z0, d, er_cover, 1e6 );
    return kp::FieldWidth( z0, guess, h, [&]( double w )
                           { return kp::FieldCoveredMicrostrip( er, h, t, w, d, er_cover ).z0; } );
}


extern "C" double kp_field_coplanar_width( double er, double h, double t, double z0, double s, int32_t grounded )
{
    return kp::FieldWidth( z0, 0.0, h, [&]( double w )
                           { return kp::FieldCoplanar( er, h, t, w, s, grounded != 0 ).z0; } );
}


// ---- YH0: board stackup -------------------------------------------------------------------

extern "C" int32_t kp_board_stackup_count( const kp_board* board, int32_t* from_file )
{
    if( !board )
        return 0;

    if( from_file )
        *from_file = board->board.stackup.fromFile ? 1 : 0;

    return (int32_t) board->board.stackup.layers.size();
}


extern "C" kp_stackup_layer kp_board_stackup_layer( const kp_board* board, int32_t index )
{
    kp_stackup_layer r { "", "", "", 0.0, 1.0, 0.0, 0 };

    if( !board || index < 0 || index >= (int32_t) board->board.stackup.layers.size() )
        return r;

    const kp::StackupLayer& l = board->board.stackup.layers[(size_t) index];
    r.name = l.name.c_str();
    r.type = l.type.c_str();
    r.material = l.subs.empty() ? "" : l.subs.front().material.c_str();
    r.thickness = l.thickness();
    r.epsilon_r = l.epsilonR();
    r.loss_tangent = l.lossTangent();
    r.sublayers = (int32_t) l.subs.size();
    return r;
}


extern "C" kp_stackup_sub kp_board_stackup_sub( const kp_board* board, int32_t layer, int32_t sub )
{
    kp_stackup_sub r { 0.0, "", 1.0, 0.0 };

    if( !board || layer < 0 || layer >= (int32_t) board->board.stackup.layers.size() )
        return r;

    const kp::StackupLayer& l = board->board.stackup.layers[(size_t) layer];

    if( sub < 0 || sub >= (int32_t) l.subs.size() )
        return r;

    const kp::StackupLayer::Sub& s = l.subs[(size_t) sub];
    r.thickness = s.thickness;
    r.material = s.material.c_str();
    r.epsilon_r = s.epsilonR;
    r.loss_tangent = s.lossTangent;
    return r;
}


extern "C" const char* kp_board_copper_finish( const kp_board* board )
{
    return board ? board->board.stackup.copperFinish.c_str() : "";
}


extern "C" int32_t kp_edit_set_stackup( kp_doc* doc, const kp_board* board, const kp_stackup_change* changes,
                                        int32_t count, const char* copper_finish, char* error, size_t error_size )
{
    std::vector<kp::StackupChange> list;

    for( int32_t i = 0; changes && i < count; ++i )
    {
        const kp_stackup_change& c = changes[i];
        kp::StackupChange        s;
        s.layer = c.layer;
        s.sub = c.sub;
        s.thickness = c.thickness;
        s.setMaterial = c.material != nullptr;
        s.material = c.material ? c.material : "";
        s.epsilonR = c.epsilon_r;
        s.lossTangent = c.loss_tangent;
        list.push_back( s );
    }

    const std::string finish = copper_finish ? copper_finish : "";
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    { return kp::SetStackup( t, list, copper_finish ? &finish : nullptr, err ); } );
}


extern "C" int32_t kp_material_count( void )
{
    return kp::MaterialCount();
}


extern "C" kp_material kp_material_at( int32_t index )
{
    const kp::Material& m = kp::MaterialAt( index );
    return { m.name, m.kind == kp::Material::MASK ? 1 : 0, m.epsilonR, m.lossTangent, m.frequencyGHz, m.source };
}


extern "C" kp_trace_geometry kp_board_trace_geometry( const kp_board* board, const char* copper_layer )
{
    kp_trace_geometry r { KP_TRACE_NONE, 0.0, 0.0, 0.0, 1.0, 0.0 };

    if( !board || !copper_layer )
        return r;

    const kp::TraceGeometry g = kp::TraceGeometryFor( board->board.stackup, copper_layer );
    r.kind = g.kind == kp::TraceGeometry::MICROSTRIP  ? KP_TRACE_MICROSTRIP
             : g.kind == kp::TraceGeometry::STRIPLINE ? KP_TRACE_STRIPLINE
                                                      : KP_TRACE_NONE;
    r.t = g.t;
    r.h = g.h;
    r.a = g.a;
    r.epsilon_r = g.epsilonR;
    r.loss_tangent = g.lossTangent;
    return r;
}


// ---- YH0: net class target impedance -----------------------------------------------------

#include "impedance_rules.h"
#include "length_rules.h"

struct kp_zrules
{
    std::vector<kp::LengthClass>               limits;     // per class
    std::vector<std::vector<int>>              nets;       // per class, those of the board
    bool                                       viaHeight = true;
    std::vector<std::vector<std::pair<double, int>>> lengths;   // per class: length and net, on demand
    kp::Stackup                                stackup;
    std::string                                dru;
    std::vector<kp::ImpedanceClass>            classes;
    std::vector<std::string>                   layers;
    std::vector<std::vector<kp::ImpedanceWidth>> widths;   // per class, filled on demand
    std::string                                out, skipped;
};


extern "C" kp_zrules* kp_zrules_open( const kp_board* board, const char* project_json, size_t project_length,
                                      const char* dru, size_t dru_length )
{
    if( !board )
        return nullptr;

    kp_zrules* z = new( std::nothrow ) kp_zrules();

    if( !z )
        return nullptr;

    z->stackup = board->board.stackup;

    if( dru )
        z->dru.assign( dru, dru_length );

    std::string             note;
    const kp::DesignRules   rules = kp::ResolveRules( board->board, project_json, project_length, note );
    const auto              kept = kp::ReadImpedanceRules( z->dru );

    for( const kp::NetClassRule& nc : rules.classes )
    {
        kp::ImpedanceClass c;
        c.netClass = nc.name;
        z->classes.push_back( c );
    }

    for( const kp::ImpedanceClass& k : kept )
    {
        auto it = std::find_if( z->classes.begin(), z->classes.end(),
                                [&]( const kp::ImpedanceClass& c ) { return c.netClass == k.netClass; } );

        if( it != z->classes.end() )
            *it = k;
        else
            z->classes.push_back( k );   // a class the project no longer has: keep its rules
    }

    const auto keptLimits = kp::ReadLengthRules( z->dru );

    for( const kp::LengthClass& k : keptLimits )
    {
        if( std::none_of( z->classes.begin(), z->classes.end(),
                          [&]( const kp::ImpedanceClass& c ) { return c.netClass == k.netClass; } ) )
        {
            kp::ImpedanceClass c;
            c.netClass = k.netClass;
            z->classes.push_back( c );
        }
    }

    for( const kp::ImpedanceClass& c : z->classes )
    {
        kp::LengthClass l;
        l.netClass = c.netClass;

        for( const kp::LengthClass& k : keptLimits )
        {
            if( k.netClass == c.netClass )
                l = k;
        }

        z->limits.push_back( l );
    }

    z->viaHeight = rules.viaHeight;
    z->nets.resize( z->classes.size() );

    for( size_t n = 1; n < board->board.nets.size(); ++n )
    {
        const std::string& name = rules.ClassOf( (int) n ).name;

        for( size_t c = 0; c < z->classes.size(); ++c )
        {
            if( z->classes[c].netClass == name )
                z->nets[c].push_back( (int) n );
        }
    }

    for( const kp::StackupLayer& l : z->stackup.layers )
    {
        if( l.isCopper() )
            z->layers.push_back( l.name );
    }

    z->widths.resize( z->classes.size() );
    return z;
}


extern "C" int32_t kp_zrules_class_count( const kp_zrules* rules )
{
    return rules ? (int32_t) rules->classes.size() : 0;
}


extern "C" const char* kp_zrules_class_name( const kp_zrules* rules, int32_t cls )
{
    if( !rules || cls < 0 || cls >= (int32_t) rules->classes.size() )
        return "";

    return rules->classes[(size_t) cls].netClass.c_str();
}


extern "C" kp_ztarget kp_zrules_target( const kp_zrules* rules, int32_t cls )
{
    if( !rules || cls < 0 || cls >= (int32_t) rules->classes.size() )
        return { 0.0, 0.0, 0.0, 5.0 };

    const kp::ImpedanceClass& c = rules->classes[(size_t) cls];
    return { c.z0, c.zDiff, c.gap, c.tolerance };
}


extern "C" void kp_zrules_set_target( kp_zrules* rules, int32_t cls, kp_ztarget target )
{
    if( !rules || cls < 0 || cls >= (int32_t) rules->classes.size() )
        return;

    kp::ImpedanceClass& c = rules->classes[(size_t) cls];
    c.z0 = target.z0 > 0.0 ? target.z0 : 0.0;
    c.zDiff = target.z_diff > 0.0 ? target.z_diff : 0.0;
    c.gap = target.gap > 0.0 ? target.gap : 0.0;
    c.tolerance = target.tolerance >= 0.0 ? target.tolerance : 0.0;
    rules->widths[(size_t) cls].clear();
}


extern "C" kp_length_limits kp_zrules_limits( const kp_zrules* rules, int32_t cls )
{
    if( !rules || cls < 0 || cls >= (int32_t) rules->limits.size() )
        return { 0.0, 0.0, 0.0, 1, -1 };

    const kp::LengthClass& c = rules->limits[(size_t) cls];
    return { c.min, c.max, c.skew, c.inPairs ? 1 : 0, c.vias };
}


extern "C" void kp_zrules_set_limits( kp_zrules* rules, int32_t cls, kp_length_limits limits )
{
    if( !rules || cls < 0 || cls >= (int32_t) rules->limits.size() )
        return;

    kp::LengthClass& c = rules->limits[(size_t) cls];
    c.min = limits.min > 0.0 ? limits.min : 0.0;
    c.max = limits.max > 0.0 ? limits.max : 0.0;
    c.skew = limits.skew > 0.0 ? limits.skew : 0.0;
    c.inPairs = limits.skew_in_pairs != 0;
    c.vias = std::max( -1, (int) limits.max_vias );
}


extern "C" kp_class_lengths kp_zrules_lengths( kp_zrules* rules, const kp_board* board, int32_t cls )
{
    if( !rules || !board || cls < 0 || cls >= (int32_t) rules->nets.size() )
        return { 0, 0.0, 0.0 };

    if( rules->lengths.empty() )
    {
        const kp::Board&          b = board->board;
        std::vector<kp::NetItems> items( b.nets.size() );
        rules->lengths.resize( rules->nets.size() );

        auto sort = [&]( const auto& aAll, std::vector<int> kp::NetItems::*aList )
        {
            for( size_t i = 0; i < aAll.size(); ++i )
            {
                if( aAll[i].net > 0 && (size_t) aAll[i].net < items.size() )
                    ( items[(size_t) aAll[i].net].*aList ).push_back( (int) i );
            }
        };

        sort( b.tracks, &kp::NetItems::tracks );
        sort( b.arcs, &kp::NetItems::arcs );
        sort( b.vias, &kp::NetItems::vias );
        sort( b.pads, &kp::NetItems::pads );

        for( size_t c = 0; c < rules->nets.size(); ++c )
        {
            for( int n : rules->nets[c] )
            {
                const kp::NetItems& own = items[(size_t) n];

                if( !own.tracks.empty() || !own.arcs.empty() )
                    rules->lengths[c].emplace_back( kp::RoutedLength( b, own, rules->viaHeight ).Total(), n );
            }

            std::sort( rules->lengths[c].begin(), rules->lengths[c].end() );
        }
    }

    const auto& l = rules->lengths[(size_t) cls];
    return { (int32_t) l.size(), l.empty() ? 0.0 : l.front().first, l.empty() ? 0.0 : l.back().first };
}


extern "C" double kp_zrules_net_length( kp_zrules* rules, const kp_board* board, int32_t cls, int32_t index, int32_t* net )
{
    const bool known = index >= 0 && index < kp_zrules_lengths( rules, board, cls ).nets;

    if( net )
        *net = known ? rules->lengths[(size_t) cls][(size_t) index].second : 0;

    return known ? rules->lengths[(size_t) cls][(size_t) index].first : 0.0;
}


extern "C" int32_t kp_zrules_layer_count( const kp_zrules* rules )
{
    return rules ? (int32_t) rules->layers.size() : 0;
}


extern "C" kp_zwidth kp_zrules_width( kp_zrules* rules, int32_t cls, int32_t layer )
{
    kp_zwidth r { "", KP_TRACE_NONE, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };

    if( !rules || cls < 0 || cls >= (int32_t) rules->classes.size() || layer < 0
        || layer >= (int32_t) rules->layers.size() )
        return r;

    std::vector<kp::ImpedanceWidth>& w = rules->widths[(size_t) cls];

    if( w.empty() )
        w = kp::ImpedanceWidths( rules->stackup, rules->classes[(size_t) cls] );

    if( layer >= (int32_t) w.size() )
        return r;

    const kp::ImpedanceWidth& x = w[(size_t) layer];
    r.layer = x.layer.c_str();
    r.kind = x.kind == kp::TraceGeometry::MICROSTRIP  ? KP_TRACE_MICROSTRIP
             : x.kind == kp::TraceGeometry::STRIPLINE ? KP_TRACE_STRIPLINE
                                                      : KP_TRACE_NONE;
    r.width = x.width;
    r.width_min = x.widthMin;
    r.width_max = x.widthMax;
    r.pair_width = x.pairWidth;
    r.pair_min = x.pairMin;
    r.pair_max = x.pairMax;
    return r;
}


extern "C" const char* kp_zrules_dru( kp_zrules* rules, size_t* length, const char** skipped )
{
    if( !rules )
    {
        if( length )
            *length = 0;

        return "";
    }

    rules->skipped.clear();
    rules->out = kp::WriteImpedanceRules( rules->dru, rules->stackup, rules->classes, &rules->skipped );
    std::string skippedLimits;
    rules->out = kp::WriteLengthRules( rules->out, rules->limits, &skippedLimits );

    if( rules->skipped.empty() )
        rules->skipped = skippedLimits;

    if( length )
        *length = rules->out.size();

    if( skipped )
        *skipped = rules->skipped.c_str();

    return rules->out.c_str();
}


extern "C" void kp_zrules_free( kp_zrules* rules )
{
    delete rules;
}


// --- the board in 3D ---------------------------------------------------------------------------

static_assert( sizeof( kp_vertex3 ) == sizeof( kp::Vertex3 ), "kp_vertex3 mirrors kp::Vertex3" );

struct kp_part_models
{
    kp::PartModels models;
};


struct kp_scene3d
{
    struct PickBox
    {
        bool   valid = false;
        bool   invertible = false;
        double bmin[3] = { 0, 0, 0 }; ///< local mesh box when invertible, world AABB otherwise
        double bmax[3] = { 0, 0, 0 };
        double inv[9] = { 0 };        ///< inverse of the upper-left 3x3 of Instance3D::matrix
        double trans[3] = { 0, 0, 0 };
    };

    kp::Scene3D          scene;
    std::vector<PickBox> pickBoxes; ///< one per scene.instances, kept after kp_scene3d_release_meshes
    std::vector<float>   pickFace;  ///< the board's outline as triangles (x0 y0 x1 y1 x2 y2, board frame)

    const kp::Model3D* Mesh( int32_t aIndex ) const
    {
        return aIndex >= 0 && size_t( aIndex ) < scene.meshes.size() ? &scene.meshes[size_t( aIndex )] : nullptr;
    }

    double Size() const
    {
        return std::hypot( double( scene.max[0] ) - scene.min[0], double( scene.max[1] ) - scene.min[1],
                           double( scene.max[2] ) - scene.min[2] );
    }
};


/// Transform a local mesh point by a 3x4 row-major instance matrix into the 3D world frame.
static void transformPoint3D( const std::array<float, 12>& aMat, const float aPt[3], double aOut[3] )
{
    for( int r = 0; r < 3; ++r )
    {
        const float* row = &aMat[(size_t) r * 4];
        aOut[r] = double( row[0] ) * aPt[0] + double( row[1] ) * aPt[1] + double( row[2] ) * aPt[2] + double( row[3] );
    }
}


/// Build per-instance oriented bounding boxes from the scene's meshes before they can be released.
static void buildScene3DPickBoxes( kp_scene3d& aScene )
{
    const size_t nMeshes = aScene.scene.meshes.size();
    std::vector<bool>                  meshValid( nMeshes, false );
    std::vector<std::array<double, 3>> meshMin( nMeshes ), meshMax( nMeshes );

    for( size_t mi = 0; mi < nMeshes; ++mi )
    {
        const kp::Model3D& m = aScene.scene.meshes[mi];

        if( m.vertices.empty() )
            continue;

        double lo[3] = { m.vertices[0].pos[0], m.vertices[0].pos[1], m.vertices[0].pos[2] };
        double hi[3] = { lo[0], lo[1], lo[2] };

        for( const kp::Vertex3& v : m.vertices )
        {
            for( int k = 0; k < 3; ++k )
            {
                lo[k] = std::min( lo[k], double( v.pos[k] ) );
                hi[k] = std::max( hi[k], double( v.pos[k] ) );
            }
        }

        meshValid[mi] = true;
        meshMin[mi] = { lo[0], lo[1], lo[2] };
        meshMax[mi] = { hi[0], hi[1], hi[2] };
    }

    aScene.pickBoxes.clear();
    aScene.pickBoxes.resize( aScene.scene.instances.size() );

    for( size_t i = 0; i < aScene.scene.instances.size(); ++i )
    {
        const kp::Instance3D& inst = aScene.scene.instances[i];

        if( inst.mesh < 0 || size_t( inst.mesh ) >= nMeshes || !meshValid[size_t( inst.mesh )] )
            continue;

        kp_scene3d::PickBox& box = aScene.pickBoxes[i];
        const auto&          lo = meshMin[size_t( inst.mesh )];
        const auto&          hi = meshMax[size_t( inst.mesh )];
        const auto&          m = inst.matrix;

        const double a00 = m[0], a01 = m[1], a02 = m[2];
        const double a10 = m[4], a11 = m[5], a12 = m[6];
        const double a20 = m[8], a21 = m[9], a22 = m[10];

        const double c00 = a11 * a22 - a12 * a21;
        const double c01 = a12 * a20 - a10 * a22;
        const double c02 = a10 * a21 - a11 * a20;
        const double det = a00 * c00 + a01 * c01 + a02 * c02;

        box.valid = true;
        box.trans[0] = m[3];
        box.trans[1] = m[7];
        box.trans[2] = m[11];

        if( std::abs( det ) > 1e-18 )
        {
            const double invDet = 1.0 / det;
            box.invertible = true;
            box.inv[0] = c00 * invDet;
            box.inv[1] = ( a02 * a21 - a01 * a22 ) * invDet;
            box.inv[2] = ( a01 * a12 - a02 * a11 ) * invDet;
            box.inv[3] = c01 * invDet;
            box.inv[4] = ( a00 * a22 - a02 * a20 ) * invDet;
            box.inv[5] = ( a02 * a10 - a00 * a12 ) * invDet;
            box.inv[6] = c02 * invDet;
            box.inv[7] = ( a01 * a20 - a00 * a21 ) * invDet;
            box.inv[8] = ( a00 * a11 - a01 * a10 ) * invDet;

            for( int k = 0; k < 3; ++k )
            {
                box.bmin[k] = lo[size_t( k )];
                box.bmax[k] = hi[size_t( k )];
            }
        }
        else
        {
            box.invertible = false;

            for( int k = 0; k < 3; ++k )
            {
                box.bmin[k] = 1e30;
                box.bmax[k] = -1e30;
            }

            for( int corner = 0; corner < 8; ++corner )
            {
                float  pt[3] = { float( ( corner & 1 ) ? hi[0] : lo[0] ),
                                 float( ( corner & 2 ) ? hi[1] : lo[1] ),
                                 float( ( corner & 4 ) ? hi[2] : lo[2] ) };
                double w[3];
                transformPoint3D( m, pt, w );

                for( int k = 0; k < 3; ++k )
                {
                    box.bmin[k] = std::min( box.bmin[k], w[k] );
                    box.bmax[k] = std::max( box.bmax[k], w[k] );
                }
            }
        }
    }
}


extern "C" kp_part_models* kp_part_models_create( void )
{
    return new( std::nothrow ) kp_part_models;
}


extern "C" void kp_part_models_free( kp_part_models* models )
{
    delete models;
}


extern "C" int32_t kp_part_models_update( kp_part_models* models, const kp_board* board, const kp_libpack* pack )
{
    if( !models || !board || board->sch )
        return 0;

    try
    {
        return models->models.Update( board->board, pack ? &pack->pack : nullptr );
    }
    catch( const std::exception& )
    {
        return 0; // out of memory
    }
}


extern "C" void kp_part_models_search_done( kp_part_models* models )
{
    if( models )
        models->models.SearchDone();
}


extern "C" int kp_part_models_wants( const kp_part_models* models, const char* path )
{
    return models && path && models->models.Wants( path );
}


extern "C" int kp_part_models_add( kp_part_models* models, const char* path, const void* data, size_t size )
{
    if( !models || !path || !data )
        return 0;

    try
    {
        return models->models.Add( path, std::string_view( static_cast<const char*>( data ), size ) );
    }
    catch( const std::exception& )
    {
        return 0; // out of memory
    }
}


extern "C" kp_scene3d* kp_scene3d_build( const kp_board* board, const kp_libpack* models, const kp_part_models* own )
{
    if( !board || board->sch )
        return nullptr;

    try
    {
        auto     out = std::make_unique<kp_scene3d>();
        kp::Mesh fresh;
        bool     released = board->mesh.vertices.empty();

        if( released )
            kp::BuildMesh( board->board, fresh );

        kp::BuildScene3D( board->board, released ? fresh : board->mesh, models ? &models->pack : nullptr,
                          own ? &own->models : nullptr, out->scene );
        buildScene3DPickBoxes( *out );

        // the board hides what is behind it, also after the flat triangles are released
        const kp::Scene3D& sc = out->scene;

        for( uint32_t k = sc.faceStart; k < sc.faceStart + sc.faceCount && k < sc.flatIndices.size(); ++k )
        {
            const size_t v = size_t( sc.flatIndices[k] ) * 2;

            if( v + 1 < sc.flatVertices.size() )
            {
                out->pickFace.push_back( sc.flatVertices[v] );
                out->pickFace.push_back( sc.flatVertices[v + 1] );
            }
        }

        return out.release();
    }
    catch( const std::exception& )
    {
        return nullptr; // out of memory
    }
}


// ---- STEP output ------------------------------------------------------------------------------

struct kp_step
{
    std::string              data;
    std::vector<std::string> notes;
};


extern "C" kp_step* kp_board_step( const kp_board* board, const kp_scene3d* scene, const char* base_name,
                                   const kp_step_options* options, char* error, size_t error_size )
{
    try
    {
        if( !board || board->sch )
            throw std::runtime_error( kp::Tr( "Not a board" ) );

        kp::StepOptions o;

        if( base_name && *base_name )
            o.name = base_name;

        if( options )
        {
            o.parts = options->parts == KP_STEP_PARTS_NONE    ? kp::StepOptions::Parts::NONE
                      : options->parts == KP_STEP_PARTS_BOXES ? kp::StepOptions::Parts::BOXES
                                                              : kp::StepOptions::Parts::MODELS;
            o.origin = options->origin == KP_STEP_ORIGIN_DRILL  ? kp::StepOptions::Origin::DRILL
                       : options->origin == KP_STEP_ORIGIN_PAGE ? kp::StepOptions::Origin::PAGE
                                                                : kp::StepOptions::Origin::CENTRE;
            o.viaHoles = options->via_holes != 0;

            if( options->date )
                o.date = options->date;
        }

        std::unique_ptr<kp_step> step( new kp_step() );
        step->data = kp::BoardStep( board->board, scene ? &scene->scene : nullptr, o, step->notes );
        return step.release();
    }
    catch( const std::exception& e )
    {
        copyError( error, error_size, e.what() );
        return nullptr;
    }
}


extern "C" void kp_step_free( kp_step* step ) { delete step; }

extern "C" const char* kp_step_data( const kp_step* step, size_t* length )
{
    if( length )
        *length = step ? step->data.size() : 0;

    return step ? step->data.data() : "";
}

extern "C" int32_t kp_step_note_count( const kp_step* step ) { return step ? (int32_t) step->notes.size() : 0; }

extern "C" const char* kp_step_note( const kp_step* step, int32_t i )
{
    return step && i >= 0 && i < (int32_t) step->notes.size() ? step->notes[(size_t) i].c_str() : "";
}


extern "C" void kp_scene3d_free( kp_scene3d* scene )
{
    delete scene;
}


extern "C" const float* kp_scene3d_flat_vertices( const kp_scene3d* scene, size_t* count )
{
    if( count )
        *count = scene ? scene->scene.flatVertices.size() : 0;

    return scene ? scene->scene.flatVertices.data() : nullptr;
}


extern "C" const uint32_t* kp_scene3d_flat_indices( const kp_scene3d* scene, size_t* count )
{
    if( count )
        *count = scene ? scene->scene.flatIndices.size() : 0;

    return scene ? scene->scene.flatIndices.data() : nullptr;
}


extern "C" int32_t kp_scene3d_pass_count( const kp_scene3d* scene, int back )
{
    return scene ? int32_t( ( back ? scene->scene.back : scene->scene.front ).size() ) : 0;
}


extern "C" kp_face_pass kp_scene3d_pass( const kp_scene3d* scene, int back, int32_t index )
{
    if( index < 0 || index >= kp_scene3d_pass_count( scene, back ) )
        return kp_face_pass {};

    const kp::FacePass& p = ( back ? scene->scene.back : scene->scene.front )[size_t( index )];
    return { p.indexStart, p.indexCount, p.z, p.color[0], p.color[1], p.color[2], p.ref, p.test, p.write,
             p.colorWrite ? 1 : 0, p.depthWrite ? 1 : 0 };
}


extern "C" int32_t kp_scene3d_mesh_count( const kp_scene3d* scene )
{
    return scene ? int32_t( scene->scene.meshes.size() ) : 0;
}


extern "C" const kp_vertex3* kp_scene3d_mesh_vertices( const kp_scene3d* scene, int32_t mesh, size_t* count )
{
    const kp::Model3D* m = scene ? scene->Mesh( mesh ) : nullptr;

    if( count )
        *count = m ? m->vertices.size() : 0;

    return m ? reinterpret_cast<const kp_vertex3*>( m->vertices.data() ) : nullptr;
}


extern "C" const uint32_t* kp_scene3d_mesh_indices( const kp_scene3d* scene, int32_t mesh, size_t* count )
{
    const kp::Model3D* m = scene ? scene->Mesh( mesh ) : nullptr;

    if( count )
        *count = m ? m->indices.size() : 0;

    return m ? m->indices.data() : nullptr;
}


extern "C" int32_t kp_scene3d_instance_count( const kp_scene3d* scene )
{
    return scene ? int32_t( scene->scene.instances.size() ) : 0;
}


extern "C" kp_instance3d kp_scene3d_instance( const kp_scene3d* scene, int32_t index )
{
    kp_instance3d out {};
    out.mesh = out.footprint = -1;

    if( index < 0 || index >= kp_scene3d_instance_count( scene ) )
        return out;

    const kp::Instance3D& i = scene->scene.instances[size_t( index )];
    out.mesh = i.mesh;
    out.footprint = i.footprint;
    out.translucent = i.translucent ? 1 : 0;
    std::copy( i.matrix.begin(), i.matrix.end(), out.matrix );
    return out;
}


/// Intersect a world-space ray with a stored instance oriented box; sets aOutT to hit distance >= 0.
static bool rayPickBoxHit( const kp_scene3d::PickBox& aBox, const double aO[3], const double aD[3], double& aOutT )
{
    if( !aBox.valid )
        return false;

    double ro[3], rd[3];

    if( aBox.invertible )
    {
        const double ox = aO[0] - aBox.trans[0];
        const double oy = aO[1] - aBox.trans[1];
        const double oz = aO[2] - aBox.trans[2];

        for( int r = 0; r < 3; ++r )
        {
            const double* row = &aBox.inv[r * 3];
            ro[r] = row[0] * ox + row[1] * oy + row[2] * oz;
            rd[r] = row[0] * aD[0] + row[1] * aD[1] + row[2] * aD[2];
        }
    }
    else
    {
        for( int r = 0; r < 3; ++r )
        {
            ro[r] = aO[r];
            rd[r] = aD[r];
        }
    }

    double tMin = -1e30;
    double tMax = 1e30;

    for( int axis = 0; axis < 3; ++axis )
    {
        if( std::abs( rd[axis] ) < 1e-12 )
        {
            if( ro[axis] < aBox.bmin[axis] - 1e-9 || ro[axis] > aBox.bmax[axis] + 1e-9 )
                return false;

            continue;
        }

        const double invD = 1.0 / rd[axis];
        double       t0 = ( aBox.bmin[axis] - ro[axis] ) * invD;
        double       t1 = ( aBox.bmax[axis] - ro[axis] ) * invD;

        if( t0 > t1 )
            std::swap( t0, t1 );

        tMin = std::max( tMin, t0 );
        tMax = std::min( tMax, t1 );

        if( tMax < tMin - 1e-9 )
            return false;
    }

    if( tMax < 0.0 )
        return false;

    aOutT = tMin > 0.0 ? tMin : 0.0;
    return true;
}


/// Double-sided Moller-Trumbore ray-triangle intersection in world space; sets aOutT >= 0 on hit.
static bool rayTriangleHit( const double aO[3], const double aD[3], const double aV0[3], const double aV1[3],
                            const double aV2[3], double& aOutT )
{
    const double e1[3] = { aV1[0] - aV0[0], aV1[1] - aV0[1], aV1[2] - aV0[2] };
    const double e2[3] = { aV2[0] - aV0[0], aV2[1] - aV0[1], aV2[2] - aV0[2] };
    const double p[3] = { aD[1] * e2[2] - aD[2] * e2[1],
                          aD[2] * e2[0] - aD[0] * e2[2],
                          aD[0] * e2[1] - aD[1] * e2[0] };
    const double det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];

    if( std::abs( det ) < 1e-12 )
        return false;

    const double invDet = 1.0 / det;
    const double tv[3] = { aO[0] - aV0[0], aO[1] - aV0[1], aO[2] - aV0[2] };
    const double u = ( tv[0] * p[0] + tv[1] * p[1] + tv[2] * p[2] ) * invDet;

    if( u < -1e-7 || u > 1.0 + 1e-7 )
        return false;

    const double q[3] = { tv[1] * e1[2] - tv[2] * e1[1],
                          tv[2] * e1[0] - tv[0] * e1[2],
                          tv[0] * e1[1] - tv[1] * e1[0] };
    const double v = ( aD[0] * q[0] + aD[1] * q[1] + aD[2] * q[2] ) * invDet;

    if( v < -1e-7 || u + v > 1.0 + 1e-7 )
        return false;

    const double t = ( e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2] ) * invDet;

    if( t < 0.0 )
        return false;

    aOutT = t;
    return true;
}


/// Board footprint whose 3D part a world-space ray hits first (-1 if none); works after release.
extern "C" int32_t kp_scene3d_pick( const kp_scene3d* aScene, double aOx, double aOy, double aOz, double aDx,
                                    double aDy, double aDz )
{
    if( !aScene )
        return -1;

    const double len = std::sqrt( aDx * aDx + aDy * aDy + aDz * aDz );

    if( len < 1e-12 )
        return -1;

    const double o[3] = { aOx, aOy, aOz };
    const double d[3] = { aDx / len, aDy / len, aDz / len };

    struct BoxHit
    {
        double t;
        size_t instance;
    };

    // where the ray meets the board's face on its side (world: x, -y, z; the board is z 0..thickness)
    double boardT = 1e30;
    {
        const double zFace = o[2] >= aScene->scene.thickness ? aScene->scene.thickness : 0.0;
        const bool   faces = ( o[2] >= aScene->scene.thickness && d[2] < 0 ) || ( o[2] <= 0 && d[2] > 0 );
        const double t = faces ? ( zFace - o[2] ) / d[2] : -1;
        const double px = o[0] + d[0] * t, py = -( o[1] + d[1] * t );
        const std::vector<float>& f = aScene->pickFace;

        for( size_t k = 0; t > 0 && k + 5 < f.size(); k += 6 )
        {
            auto side = [&]( size_t a, size_t b )
            { return ( f[b] - f[a] ) * ( py - f[a + 1] ) - ( f[b + 1] - f[a + 1] ) * ( px - f[a] ); };
            const double s0 = side( k, k + 2 ), s1 = side( k + 2, k + 4 ), s2 = side( k + 4, k );

            if( ( s0 >= 0 && s1 >= 0 && s2 >= 0 ) || ( s0 <= 0 && s1 <= 0 && s2 <= 0 ) )
            {
                boardT = t;
                break;
            }
        }
    }

    std::vector<BoxHit> hits;
    double              bestBoxT = 1e30;
    int32_t             bestBoxFp = -1;

    for( size_t i = 0; i < aScene->scene.instances.size() && i < aScene->pickBoxes.size(); ++i )
    {
        const kp::Instance3D& inst = aScene->scene.instances[i];

        if( inst.footprint < 0 )
            continue;

        double tBox = 0.0;

        if( !rayPickBoxHit( aScene->pickBoxes[i], o, d, tBox ) || tBox > boardT )
            continue;

        hits.push_back( { tBox, i } );

        if( tBox < bestBoxT )
        {
            bestBoxT = tBox;
            bestBoxFp = inst.footprint;
        }
    }

    if( hits.empty() )
        return -1;

    std::sort( hits.begin(), hits.end(), []( const BoxHit& a, const BoxHit& b ) { return a.t < b.t; } );

    double  bestTriT = 1e30;
    int32_t bestTriFp = -1;

    for( const BoxHit& h : hits )
    {
        if( bestTriFp >= 0 && h.t > bestTriT )
            break;

        const kp::Instance3D& inst = aScene->scene.instances[h.instance];
        const kp::Model3D*    mesh = aScene->Mesh( inst.mesh );

        if( !mesh || mesh->vertices.empty() || mesh->indices.size() < 3 )
            continue;

        const size_t nv = mesh->vertices.size();

        for( size_t t = 0; t + 2 < mesh->indices.size(); t += 3 )
        {
            const uint32_t i0 = mesh->indices[t];
            const uint32_t i1 = mesh->indices[t + 1];
            const uint32_t i2 = mesh->indices[t + 2];

            if( i0 >= nv || i1 >= nv || i2 >= nv )
                continue;

            double v0[3], v1[3], v2[3];
            transformPoint3D( inst.matrix, mesh->vertices[i0].pos, v0 );
            transformPoint3D( inst.matrix, mesh->vertices[i1].pos, v1 );
            transformPoint3D( inst.matrix, mesh->vertices[i2].pos, v2 );

            double triT = 0.0;

            if( rayTriangleHit( o, d, v0, v1, v2, triT ) && triT < bestTriT && triT <= boardT )
            {
                bestTriT = triT;
                bestTriFp = inst.footprint;
            }
        }
    }

    return bestTriFp >= 0 ? bestTriFp : bestBoxFp;
}


extern "C" void kp_scene3d_release_meshes( kp_scene3d* scene )
{
    if( !scene )
        return;

    std::vector<float>().swap( scene->scene.flatVertices );
    std::vector<uint32_t>().swap( scene->scene.flatIndices );

    for( kp::Model3D& m : scene->scene.meshes )
    {
        std::vector<kp::Vertex3>().swap( m.vertices );
        std::vector<uint32_t>().swap( m.indices );
    }
}


extern "C" int32_t kp_scene3d_part_count( const kp_scene3d* scene )
{
    return scene ? scene->scene.parts : 0;
}


extern "C" int32_t kp_scene3d_missing_count( const kp_scene3d* scene )
{
    return scene ? int32_t( scene->scene.missing.size() ) : 0;
}


extern "C" const char* kp_scene3d_missing_reference( const kp_scene3d* scene, int32_t index )
{
    return index >= 0 && index < kp_scene3d_missing_count( scene ) ? scene->scene.missing[size_t( index )].c_str() : "";
}


extern "C" int kp_scene3d_outline_closed( const kp_scene3d* scene )
{
    return scene && scene->scene.outlineClosed ? 1 : 0;
}


static kp::Camera3D toCamera( const kp_camera3d& aCamera )
{
    kp::Camera3D c;
    std::copy( aCamera.target, aCamera.target + 3, c.target );
    c.yaw = aCamera.yaw;
    c.pitch = aCamera.pitch;
    c.distance = aCamera.distance;
    return c;
}


static void fromCamera( const kp::Camera3D& aCamera, kp_camera3d& aOut )
{
    std::copy( aCamera.target, aCamera.target + 3, aOut.target );
    aOut.yaw = aCamera.yaw;
    aOut.pitch = aCamera.pitch;
    aOut.distance = aCamera.distance;
}


extern "C" void kp_camera3d_fit( kp_camera3d* camera, const kp_scene3d* scene, double aspect )
{
    if( !camera || !scene )
        return;

    kp::Camera3D c = toCamera( *camera );
    c.Fit( scene->scene.min, scene->scene.max, aspect );
    fromCamera( c, *camera );
}


extern "C" void kp_camera3d_orbit( kp_camera3d* camera, double dx, double dy )
{
    if( !camera )
        return;

    kp::Camera3D c = toCamera( *camera );
    c.Orbit( dx, dy );
    fromCamera( c, *camera );
}


extern "C" void kp_camera3d_pan( kp_camera3d* camera, double dx, double dy )
{
    if( !camera )
        return;

    kp::Camera3D c = toCamera( *camera );
    c.Pan( dx, dy );
    fromCamera( c, *camera );
}


extern "C" void kp_camera3d_zoom( kp_camera3d* camera, const kp_scene3d* scene, double factor, double x, double y )
{
    if( !camera || !scene )
        return;

    kp::Camera3D c = toCamera( *camera );
    c.Zoom( factor, x, y, scene->Size() );
    fromCamera( c, *camera );
}


extern "C" kp_frame3d kp_camera3d_frame( const kp_camera3d* camera, const kp_scene3d* scene, double aspect, int metal_depth )
{
    kp_frame3d f {};

    if( !camera || !scene )
        return f;

    kp::Camera3D c = toCamera( *camera );
    double       eye[3], light[3];

    c.ViewProjection( scene->scene.min, scene->scene.max, aspect, metal_depth != 0, f.view_projection );
    c.Eye( eye );
    kp::Light3D::KeyDirection( c, light );

    for( int k = 0; k < 3; ++k )
    {
        f.eye[k] = float( eye[k] );
        f.key_light[k] = float( light[k] );
    }

    f.ambient = float( kp::Light3D::AMBIENT );
    f.key = float( kp::Light3D::KEY );
    f.head = float( kp::Light3D::HEAD );
    f.gloss = float( kp::Light3D::GLOSS );
    f.shininess = float( kp::Light3D::SHININESS );
    f.face = c.FaceInSight( scene->scene.thickness );
    return f;
}


// ---------------------------------------------------------------------------- zone filling

struct kp_zone_fill
{
    kp::ZoneFillResult result;
    std::string        note;
    std::atomic<bool>  cancel { false };
    std::atomic<int>   done { 0 }, total { 0 };
    double             ms = 0;
    int32_t            zones = 0;
    bool               ready = false;
};


extern "C" kp_zone_fill* kp_zone_fill_create( void )
{
    return new( std::nothrow ) kp_zone_fill();
}


extern "C" void kp_zone_fill_free( kp_zone_fill* fill )
{
    delete fill;
}


extern "C" int32_t kp_zone_fill_run( kp_zone_fill* fill, const kp_board* board, const char* project_json,
                                     size_t project_length, const char* dru, size_t dru_length, int32_t threads )
{
    if( !fill || !board )
        return 0;

    try
    {
        auto            t0 = std::chrono::steady_clock::now();
        kp::DesignRules rules = designRules( board, project_json, project_length, dru, dru_length, fill->note );

        kp::ZoneFillOptions options;
        options.threads = threads;
        options.cancel = &fill->cancel;
        options.done = &fill->done;
        options.total = &fill->total;
        fill->ready = kp::FillZones( board->board, rules, options, fill->result );
        fill->ms = std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - t0 ).count();
        std::set<int> zones;

        for( const kp::ZoneLayerFill& f : fill->result.layers )
            zones.insert( f.zone );

        fill->zones = (int32_t) zones.size();
    }
    catch( const std::exception& e )
    {
        fill->ready = false;
        fill->note = e.what();
    }

    return fill->ready ? 1 : 0;
}


extern "C" void kp_zone_fill_cancel( kp_zone_fill* fill )
{
    if( fill )
        fill->cancel = true;
}


extern "C" double kp_zone_fill_progress( const kp_zone_fill* fill )
{
    const int total = fill ? fill->total.load() : 0;
    return total > 0 ? std::min( 1.0, (double) fill->done.load() / total ) : 0.0;
}


extern "C" int32_t kp_zone_fill_zones( const kp_zone_fill* fill )
{
    return fill ? fill->zones : 0;
}


extern "C" int32_t kp_zone_fill_removed_islands( const kp_zone_fill* fill )
{
    return fill ? fill->result.removedIslands : 0;
}


extern "C" double kp_zone_fill_ms( const kp_zone_fill* fill )
{
    return fill ? fill->ms : 0;
}


extern "C" const char* kp_zone_fill_note( const kp_zone_fill* fill )
{
    return fill ? fill->note.c_str() : "";
}


extern "C" int32_t kp_edit_zone_fills( kp_doc* doc, const kp_board* board, const kp_zone_fill* fill, char* error,
                                       size_t error_size )
{
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    {
                        if( !fill || !fill->ready )
                        {
                            err = kp::Tr( "The zones were not filled" );
                            return false;
                        }

                        return kp::SetZoneFills( t, fill->result, err );
                    } );
}


// ---------------------------------------------------------------------------- zone editing

static bool fromCZoneSettings( const kp_zone_settings& aSrc, kp::ZoneSettings& aOut )
{
    if( aSrc.layer_count < 0 || aSrc.layer_count > 32 )
        return false;

    if( aSrc.pad_connection < 0 || aSrc.pad_connection > 3 )
        return false;

    if( aSrc.islands < 0 || aSrc.islands > 2 )
        return false;

    if( aSrc.smoothing < 0 || aSrc.smoothing > 2 )
        return false;

    aOut = kp::ZoneSettings {};
    aOut.net = aSrc.net;
    aOut.layers.assign( aSrc.layers, aSrc.layers + aSrc.layer_count );

    size_t n = 0;

    while( n < sizeof( aSrc.name ) && aSrc.name[n] != '\0' )
        ++n;

    aOut.name.assign( aSrc.name, n );
    aOut.priority = aSrc.priority;
    aOut.clearance = aSrc.clearance;
    aOut.minThickness = aSrc.min_thickness;
    aOut.padConnection = (kp::PadConnection) aSrc.pad_connection;
    aOut.thermalGap = aSrc.thermal_gap;
    aOut.thermalWidth = aSrc.thermal_width;
    aOut.islands = (kp::Zone::Islands) aSrc.islands;
    aOut.islandAreaMin = aSrc.island_area_min;
    aOut.hatch = aSrc.hatch != 0;
    aOut.hatchThickness = aSrc.hatch_thickness;
    aOut.hatchGap = aSrc.hatch_gap;
    aOut.hatchAngle = aSrc.hatch_angle;
    aOut.smoothing = (kp::Zone::Smoothing) aSrc.smoothing;
    aOut.smoothingRadius = aSrc.smoothing_radius;
    return true;
}


extern "C" int32_t kp_board_zone_settings( const kp_board* board, int32_t zone, kp_zone_settings* out )
{
    if( !board || !out || zone < 0 || zone >= (int32_t) board->board.zones.size() )
        return 0;

    const kp::Zone& z = board->board.zones[(size_t) zone];

    // only the zones kp_edit_set_zone accepts: no footprint zones, rule areas or teardrops
    if( z.footprint >= 0 || z.keepout || z.teardrop )
        return 0;

    const kp::ZoneSettings s = kp::ZoneSettingsOf( z );
    *out = kp_zone_settings {};
    out->net = s.net;
    out->layer_count = (int32_t) std::min( s.layers.size(), (size_t) 32 );

    for( int32_t i = 0; i < out->layer_count; ++i )
        out->layers[i] = s.layers[(size_t) i];

    const size_t n = std::min( s.name.size(), sizeof( out->name ) - 1 );
    std::memcpy( out->name, s.name.data(), n );
    out->name[n] = '\0';
    out->priority = s.priority;
    out->clearance = s.clearance;
    out->min_thickness = s.minThickness;
    out->pad_connection = (int32_t) s.padConnection;
    out->thermal_gap = s.thermalGap;
    out->thermal_width = s.thermalWidth;
    out->islands = (int32_t) s.islands;
    out->island_area_min = s.islandAreaMin;
    out->hatch = s.hatch ? 1 : 0;
    out->hatch_thickness = s.hatchThickness;
    out->hatch_gap = s.hatchGap;
    out->hatch_angle = s.hatchAngle;
    out->smoothing = (int32_t) s.smoothing;
    out->smoothing_radius = s.smoothingRadius;
    return 1;
}


extern "C" int32_t kp_edit_add_zone( kp_doc* doc, const kp_board* board, const double* xy, int32_t point_count,
                                     const kp_zone_settings* settings, char* error, size_t error_size )
{
    kp::ZoneSettings zs;

    if( !settings || !fromCZoneSettings( *settings, zs ) )
    {
        copyError( error, error_size, kp::Tr( "Invalid zone settings" ) );
        return 0;
    }

    kp::Path outline;

    if( xy && point_count > 0 )
    {
        outline.reserve( (size_t) point_count );

        for( int32_t i = 0; i < point_count; ++i )
            outline.emplace_back( xy[2 * i], xy[2 * i + 1] );
    }

    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err ) { return kp::AddZone( t, outline, zs, err ); } );
}


extern "C" int32_t kp_edit_set_zone( kp_doc* doc, const kp_board* board, int32_t zone,
                                     const kp_zone_settings* settings, char* error, size_t error_size )
{
    kp::ZoneSettings zs;

    if( !settings || !fromCZoneSettings( *settings, zs ) )
    {
        copyError( error, error_size, kp::Tr( "Invalid zone settings" ) );
        return 0;
    }

    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err ) { return kp::SetZoneSettings( t, zone, zs, err ); } );
}


extern "C" int32_t kp_edit_set_zone_outline( kp_doc* doc, const kp_board* board, int32_t zone, const double* xy,
                                             int32_t point_count, char* error, size_t error_size )
{
    kp::Path outline;

    if( xy && point_count > 0 )
    {
        outline.reserve( (size_t) point_count );

        for( int32_t i = 0; i < point_count; ++i )
            outline.emplace_back( xy[2 * i], xy[2 * i + 1] );
    }

    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err ) { return kp::SetZoneOutline( t, zone, outline, err ); } );
}


/* ------------------------------------------------------------------------------------------
 * Schematic ERC
 * ------------------------------------------------------------------------------------------ */

struct kp_erc
{
    std::vector<kp::ErcViolation> violations;
    int32_t                       errors = 0;
    int32_t                       warnings = 0;
    int32_t                       exclusions = 0;
    double                        ms = 0.0;
};


extern "C" kp_erc* kp_sch_erc( const kp_board* board, const char* project_json, size_t project_length )
{
    if( !board || !board->sch )
        return nullptr;

    kp_erc* e = new( std::nothrow ) kp_erc();

    if( !e )
        return nullptr;

    try
    {
        auto            t0 = std::chrono::steady_clock::now();
        kp::ErcSettings settings = kp::ResolveErcSettings( project_json, project_length );
        e->violations = kp::RunSchematicErc( *board->sch, settings );

        for( const kp::ErcViolation& v : e->violations )
        {
            if( v.severity == kp::ErcSeverity::ERROR )
                e->errors++;
            else if( v.severity == kp::ErcSeverity::WARNING )
                e->warnings++;
            else if( v.severity == kp::ErcSeverity::EXCLUSION )
                e->exclusions++;
        }

        e->ms = std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - t0 ).count();
    }
    catch( const std::exception& )
    {
        e->violations.clear();
    }

    return e;
}


extern "C" void kp_erc_free( kp_erc* erc )
{
    delete erc;
}


extern "C" int32_t kp_erc_count( const kp_erc* erc )
{
    return erc ? (int32_t) erc->violations.size() : 0;
}


extern "C" void kp_erc_get( const kp_erc* erc, int32_t index, kp_erc_violation* out )
{
    if( !erc || !out || index < 0 || index >= (int32_t) erc->violations.size() )
        return;

    const kp::ErcViolation& v = erc->violations[(size_t) index];
    *out = kp_erc_violation {};
    out->code = (int32_t) v.code;
    out->severity = v.severity == kp::ErcSeverity::ERROR     ? KP_ERC_SEVERITY_ERROR
                    : v.severity == kp::ErcSeverity::WARNING ? KP_ERC_SEVERITY_WARNING
                                                             : KP_ERC_SEVERITY_EXCLUSION;
    out->sheet = v.sheet;
    out->item_count = (int32_t) v.items.size();

    if( !v.items.empty() )
    {
        out->x = v.items[0].pos.x;
        out->y = v.items[0].pos.y;
    }
}


extern "C" void kp_erc_item( const kp_erc* erc, int32_t index, int32_t item_index, kp_erc_item_info* out )
{
    if( !out )
        return;

    *out = kp_erc_item_info { 0.0, 0.0, "", "" };

    if( !erc || index < 0 || index >= (int32_t) erc->violations.size() )
        return;

    const kp::ErcViolation& v = erc->violations[(size_t) index];

    if( item_index < 0 || item_index >= (int32_t) v.items.size() )
        return;

    const kp::ErcItem& it = v.items[(size_t) item_index];
    out->x = it.pos.x;
    out->y = it.pos.y;
    out->description = it.description.c_str();
    out->uuid = it.uuid.c_str();
}


extern "C" const char* kp_erc_message( const kp_erc* erc, int32_t index )
{
    if( !erc || index < 0 || index >= (int32_t) erc->violations.size() )
        return "";

    return erc->violations[(size_t) index].description.c_str();
}


extern "C" int32_t kp_erc_code_count( void )
{
    return (int32_t) kp::ErcCode::COUNT;
}


extern "C" const char* kp_erc_key( int32_t code )
{
    return code >= 0 && code < (int32_t) kp::ErcCode::COUNT ? kp::ErcKey( (kp::ErcCode) code ) : "";
}


extern "C" const char* kp_erc_title( int32_t code )
{
    return code >= 0 && code < (int32_t) kp::ErcCode::COUNT ? kp::Tr( kp::ErcTitle( (kp::ErcCode) code ) ) : "";
}


extern "C" int32_t kp_erc_error_count( const kp_erc* erc )
{
    return erc ? erc->errors : 0;
}


extern "C" int32_t kp_erc_warning_count( const kp_erc* erc )
{
    return erc ? erc->warnings : 0;
}


extern "C" int32_t kp_erc_exclusion_count( const kp_erc* erc )
{
    return erc ? erc->exclusions : 0;
}


extern "C" double kp_erc_ms( const kp_erc* erc )
{
    return erc ? erc->ms : 0.0;
}


// ---- texts and graphic shapes ---------------------------------------------------------------

extern "C" int32_t kp_board_drawing_count( const kp_board* board, int32_t type )
{
    if( !board || board->sch )
        return 0;

    return type == KP_ITEM_TEXT ? (int32_t) board->board.texts.size()
                                : type == KP_ITEM_SHAPE ? (int32_t) board->board.shapes.size() : 0;
}


/// The core's text properties from the C struct.
static kp::TextProps fromCTextProps( const kp::Board& aBoard, const kp_text_props& aProps )
{
    kp::TextProps p;
    p.text = aProps.text ? aProps.text : "";
    p.layer = aProps.layer;
    p.width = aProps.width;
    p.height = aProps.height;
    p.thickness = aProps.thickness;
    p.angle = aProps.angle;
    p.hAlign = (kp::HAlign) std::clamp( aProps.h_align, -1, 1 );
    p.vAlign = (kp::VAlign) std::clamp( aProps.v_align, -1, 1 );
    p.bold = aProps.bold != 0;
    p.italic = aProps.italic != 0;
    p.mirror = aProps.mirrored > 0;
    p.knockout = aProps.knockout != 0;
    p.visible = aProps.visible != 0;

    if( aProps.mirrored < 0 && p.layer >= 0 && p.layer < (int) aBoard.layers.size() )
        p.mirror = aBoard.layers[(size_t) p.layer].side < 0;

    return p;
}


extern "C" int32_t kp_doc_text_props( kp_doc* doc, const kp_board* board, const kp_item* item, kp_text_props* out )
{
    if( !doc || !board || !item || !out || item->type != KP_ITEM_TEXT || !kp_doc_board_current( doc, board ) )
        return 0;

    try
    {
        kp::EditTarget t { doc->doc, board->board, board->docMap };
        kp::TextProps  p;
        std::string    err;

        if( !kp::TextPropsOf( t, item->index, p, err ) )
            return 0;

        doc->labelScratch = p.text;
        *out = kp_text_props {};
        out->role = (int32_t) p.role;
        out->text = doc->labelScratch.c_str();
        out->layer = p.layer;
        out->width = p.width;
        out->height = p.height;
        out->thickness = p.thickness;
        out->angle = p.angle;
        out->h_align = (int32_t) p.hAlign;
        out->v_align = (int32_t) p.vAlign;
        out->bold = p.bold;
        out->italic = p.italic;
        out->mirrored = p.mirror;
        out->knockout = p.knockout;
        out->visible = p.visible;
        return 1;
    }
    catch( ... )
    {
        return 0;
    }
}


extern "C" int32_t kp_edit_add_text( kp_doc* doc, const kp_board* board, double x, double y, const kp_text_props* props,
                                     char* error, size_t error_size )
{
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    {
                        return props && kp::AddText( t, kp::Pt( x, y ), fromCTextProps( t.board, *props ), err );
                    } );
}


extern "C" int32_t kp_edit_set_text( kp_doc* doc, const kp_board* board, const kp_item* item,
                                     const kp_text_props* props, char* error, size_t error_size )
{
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    {
                        return props && item && item->type == KP_ITEM_TEXT
                               && kp::SetText( t, item->index, fromCTextProps( t.board, *props ), err );
                    } );
}


extern "C" int32_t kp_doc_shape_props( kp_doc* doc, const kp_board* board, const kp_item* item, kp_shape_props* out )
{
    if( !doc || !board || !item || !out || item->type != KP_ITEM_SHAPE || !kp_doc_board_current( doc, board ) )
        return 0;

    try
    {
        kp::EditTarget t { doc->doc, board->board, board->docMap };
        kp::ShapeProps p;
        std::string    err;
        bool           fillable = false;

        if( !kp::ShapePropsOf( t, item->index, p, fillable, err ) )
            return 0;

        *out = kp_shape_props {};
        out->layer = p.layer;
        out->width = p.width;
        out->filled = p.filled;

        switch( board->board.shapes[(size_t) item->index].type )
        {
        case kp::ShapeType::SEGMENT: out->kind = KP_SHAPE_LINE; break;
        case kp::ShapeType::RECT: out->kind = KP_SHAPE_RECT; break;
        case kp::ShapeType::CIRCLE: out->kind = KP_SHAPE_CIRCLE; break;
        case kp::ShapeType::ARC: out->kind = KP_SHAPE_ARC; break;
        default: out->kind = fillable ? KP_SHAPE_POLYGON : KP_SHAPE_CURVE; break;
        }

        return 1;
    }
    catch( ... )
    {
        return 0;
    }
}


extern "C" int32_t kp_edit_add_shape( kp_doc* doc, const kp_board* board, const double* xy, int32_t point_count,
                                      const kp_shape_props* props, char* error, size_t error_size )
{
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    {
                        std::vector<kp::Pt> pts;
                        kp::ShapeType       type = kp::ShapeType::BEZIER; // refused

                        if( !props )
                            return false;

                        for( int32_t i = 0; xy && i < point_count; ++i )
                            pts.emplace_back( xy[2 * i], xy[2 * i + 1] );

                        switch( props->kind )
                        {
                        case KP_SHAPE_LINE: type = kp::ShapeType::SEGMENT; break;
                        case KP_SHAPE_RECT: type = kp::ShapeType::RECT; break;
                        case KP_SHAPE_CIRCLE: type = kp::ShapeType::CIRCLE; break;
                        case KP_SHAPE_ARC: type = kp::ShapeType::ARC; break;
                        case KP_SHAPE_POLYGON: type = kp::ShapeType::POLY; break;
                        default: break;
                        }

                        return kp::AddShape( t, type, pts, { props->layer, props->width, props->filled != 0 }, err );
                    } );
}


extern "C" int32_t kp_edit_set_shape( kp_doc* doc, const kp_board* board, const kp_item* item,
                                      const kp_shape_props* props, char* error, size_t error_size )
{
    return runEdit( doc, board, error, error_size,
                    [&]( kp::EditTarget& t, std::string& err )
                    {
                        return props && item && item->type == KP_ITEM_SHAPE
                               && kp::SetShape( t, item->index, { props->layer, props->width, props->filled != 0 }, err );
                    } );
}


struct kp_rules
{
    kp::ProjectRules rules;
};


extern "C" kp_rules* kp_rules_open( const char* json, size_t length )
{
    kp_rules* r = new( std::nothrow ) kp_rules();

    if( !r )
        return nullptr;

    try
    {
        if( !r->rules.Open( json, length ) )
        {
            delete r;
            return nullptr;
        }
    }
    catch( ... )
    {
        delete r;
        return nullptr;
    }

    return r;
}


extern "C" void kp_rules_free( kp_rules* rules )
{
    delete rules;
}


extern "C" const char* kp_rules_text( const kp_rules* rules, size_t* length )
{
    if( !rules )
    {
        if( length )
            *length = 0;

        return "";
    }

    const std::string& t = rules->rules.Text();

    if( length )
        *length = t.size();

    return t.c_str();
}


extern "C" double kp_rules_get( const kp_rules* rules, const char* key )
{
    if( !rules )
        return std::numeric_limits<double>::quiet_NaN();

    return rules->rules.GetRule( key );
}


extern "C" double kp_rules_default( const char* key )
{
    return kp::ProjectRules::RuleDefault( key ? key : "" );
}


extern "C" int32_t kp_rules_set( kp_rules* rules, const char* key, double value, char* error, size_t error_size )
{
    if( !rules )
        return 0;

    std::string err;

    if( !rules->rules.SetRule( key, value, err ) )
    {
        copyError( error, error_size, err );
        return 0;
    }

    return 1;
}


extern "C" int32_t kp_rules_class_count( const kp_rules* rules )
{
    return rules ? rules->rules.ClassCount() : 0;
}


extern "C" const char* kp_rules_class_name( const kp_rules* rules, int32_t cls )
{
    return rules ? rules->rules.ClassName( cls ) : "";
}


extern "C" double kp_rules_class_get( const kp_rules* rules, int32_t cls, const char* key )
{
    if( !rules )
        return std::numeric_limits<double>::quiet_NaN();

    return rules->rules.GetClassValue( cls, key );
}


extern "C" int32_t kp_rules_class_set( kp_rules* rules, int32_t cls, const char* key, double value,
                                       char* error, size_t error_size )
{
    if( !rules )
        return 0;

    std::string err;

    if( !rules->rules.SetClassValue( cls, key, value, err ) )
    {
        copyError( error, error_size, err );
        return 0;
    }

    return 1;
}


extern "C" int32_t kp_rules_class_add( kp_rules* rules, const char* name, char* error, size_t error_size )
{
    if( !rules )
        return 0;

    std::string err;

    if( !rules->rules.AddClass( name, err ) )
    {
        copyError( error, error_size, err );
        return 0;
    }

    return 1;
}


extern "C" int32_t kp_rules_class_rename( kp_rules* rules, int32_t cls, const char* new_name,
                                          char* error, size_t error_size )
{
    if( !rules )
        return 0;

    std::string err;

    if( !rules->rules.RenameClass( cls, new_name, err ) )
    {
        copyError( error, error_size, err );
        return 0;
    }

    return 1;
}


extern "C" int32_t kp_rules_class_remove( kp_rules* rules, int32_t cls, char* error, size_t error_size )
{
    if( !rules )
        return 0;

    std::string err;

    if( !rules->rules.RemoveClass( cls, err ) )
    {
        copyError( error, error_size, err );
        return 0;
    }

    return 1;
}


extern "C" int32_t kp_rules_pattern_count( const kp_rules* rules )
{
    return rules ? rules->rules.PatternCount() : 0;
}


extern "C" int32_t kp_rules_pattern_get( const kp_rules* rules, int32_t index,
                                         const char** pattern, const char** net_class )
{
    if( !rules )
        return 0;

    const char* pt = "";
    const char* nc = "";

    if( !rules->rules.GetPattern( index, pt, nc ) )
        return 0;

    if( pattern )
        *pattern = pt;

    if( net_class )
        *net_class = nc;

    return 1;
}


extern "C" int32_t kp_rules_pattern_add( kp_rules* rules, const char* pattern, const char* net_class,
                                         char* error, size_t error_size )
{
    if( !rules )
        return 0;

    std::string err;

    if( !rules->rules.AddPattern( pattern, net_class, err ) )
    {
        copyError( error, error_size, err );
        return 0;
    }

    return 1;
}


extern "C" int32_t kp_rules_pattern_remove( kp_rules* rules, int32_t index, char* error, size_t error_size )
{
    if( !rules )
        return 0;

    std::string err;

    if( !rules->rules.RemovePattern( index, err ) )
    {
        copyError( error, error_size, err );
        return 0;
    }

    return 1;
}


extern "C" int32_t kp_rules_track_widths_get( const kp_rules* rules, double* out, int32_t max_count )
{
    if( !rules )
        return 0;

    std::vector<double> vals = rules->rules.TrackWidths();

    if( out && max_count > 0 )
    {
        int32_t n = std::min( max_count, (int32_t) vals.size() );

        for( int32_t i = 0; i < n; ++i )
            out[i] = vals[(size_t) i];
    }

    return (int32_t) vals.size();
}


extern "C" int32_t kp_rules_track_widths_set( kp_rules* rules, const double* widths, int32_t count,
                                              char* error, size_t error_size )
{
    if( !rules )
        return 0;

    std::string err;

    if( !rules->rules.SetTrackWidths( widths, count, err ) )
    {
        copyError( error, error_size, err );
        return 0;
    }

    return 1;
}


extern "C" int32_t kp_rules_via_sizes_get( const kp_rules* rules, double* diameters, double* drills, int32_t max_count )
{
    if( !rules )
        return 0;

    std::vector<kp::ViaSize> vals = rules->rules.ViaSizes();

    if( max_count > 0 )
    {
        int32_t n = std::min( max_count, (int32_t) vals.size() );

        for( int32_t i = 0; i < n; ++i )
        {
            if( diameters )
                diameters[i] = vals[(size_t) i].diameter;

            if( drills )
                drills[i] = vals[(size_t) i].drill;
        }
    }

    return (int32_t) vals.size();
}


extern "C" int32_t kp_rules_via_sizes_set( kp_rules* rules, const double* diameters, const double* drills,
                                           int32_t count, char* error, size_t error_size )
{
    if( !rules )
        return 0;

    std::string err;

    if( !rules->rules.SetViaSizes( diameters, drills, count, err ) )
    {
        copyError( error, error_size, err );
        return 0;
    }

    return 1;
}


extern "C" int32_t kp_rules_diff_pair_sizes_get( const kp_rules* rules, double* widths, double* gaps,
                                                 double* via_gaps, int32_t max_count )
{
    if( !rules )
        return 0;

    std::vector<kp::DiffPairSize> vals = rules->rules.DiffPairSizes();

    if( max_count > 0 )
    {
        int32_t n = std::min( max_count, (int32_t) vals.size() );

        for( int32_t i = 0; i < n; ++i )
        {
            if( widths )
                widths[i] = vals[(size_t) i].width;

            if( gaps )
                gaps[i] = vals[(size_t) i].gap;

            if( via_gaps )
                via_gaps[i] = vals[(size_t) i].viaGap;
        }
    }

    return (int32_t) vals.size();
}


extern "C" int32_t kp_rules_diff_pair_sizes_set( kp_rules* rules, const double* widths, const double* gaps,
                                                 const double* via_gaps, int32_t count,
                                                 char* error, size_t error_size )
{
    if( !rules )
        return 0;

    std::string err;

    if( !rules->rules.SetDiffPairSizes( widths, gaps, via_gaps, count, err ) )
    {
        copyError( error, error_size, err );
        return 0;
    }

    return 1;
}


// ---- footprint and symbol editor ----------------------------------------------------------

#include "part_edit.h"

struct kp_part
{
    std::unique_ptr<kp::PartEditor> editor;
    std::string                     text, name, scratch, undo, redo;
};

namespace
{

kp::PartEditor::Items partItems( const kp_item* aItems, int32_t aCount )
{
    kp::PartEditor::Items out;

    for( int32_t i = 0; aItems && i < aCount; ++i )
        out.push_back( { (kp::ItemType) aItems[i].type, aItems[i].index } );

    return out;
}


int32_t partItemsOut( const kp::PartEditor::Items& aItems, kp_item* aOut, int32_t aMax )
{
    for( int32_t i = 0; aOut && i < aMax && i < (int32_t) aItems.size(); ++i )
        aOut[i] = { (int32_t) aItems[(size_t) i].first, aItems[(size_t) i].second, -1, 0, -1 };

    return (int32_t) aItems.size();
}


/// Run an edit; exceptions become a message.
int32_t partCall( kp_part* aPart, char* aError, size_t aErrorSize, const std::function<int32_t( std::string& )>& aEdit )
{
    if( !aPart )
        return 0;

    std::string error;

    try
    {
        const int32_t done = aEdit( error );

        if( !done )
            copyError( aError, aErrorSize, error );

        return done;
    }
    catch( const std::exception& e )
    {
        copyError( aError, aErrorSize, kp::TrF( "Error: {0}", { e.what() } ) );
        return 0;
    }
}


const char* partJson( kp_part* aPart, const std::function<std::string()>& aMake )
{
    if( !aPart )
        return "[]";

    try
    {
        aPart->scratch = aMake();
    }
    catch( const std::exception& )
    {
        aPart->scratch = "[]";
    }

    return aPart->scratch.c_str();
}

} // namespace


extern "C" kp_part* kp_part_open( int32_t kind, const char* text, size_t length, const char* name, char* error,
                                  size_t error_size )
{
    try
    {
        if( !text || !length )
            throw std::runtime_error( kp::Tr( "The file is empty" ) );

        auto part = std::make_unique<kp_part>();
        part->editor = kp::PartEditor::Open( kind == KP_PART_SYMBOL ? kp::PartKind::SYMBOL : kp::PartKind::FOOTPRINT,
                                             std::string( text, length ), name ? name : "" );
        return part.release();
    }
    catch( const kp::ParseError& e )
    {
        copyError( error, error_size, kp::TrF( "The file could not be read: {0}", { e.what() } ) );
    }
    catch( const std::exception& e )
    {
        copyError( error, error_size, e.what() );
    }

    return nullptr;
}


extern "C" kp_part* kp_part_new( int32_t kind, const char* name, char* error, size_t error_size )
{
    const std::string text = kp::PartEditor::NewText( kind == KP_PART_SYMBOL ? kp::PartKind::SYMBOL : kp::PartKind::FOOTPRINT,
                                                      name ? name : "" );
    return kp_part_open( kind, text.data(), text.size(), "", error, error_size );
}


extern "C" void kp_part_free( kp_part* part )
{
    delete part;
}


extern "C" int32_t kp_part_kind( const kp_part* part )
{
    return part && part->editor->Kind() == kp::PartKind::SYMBOL ? KP_PART_SYMBOL : KP_PART_FOOTPRINT;
}


extern "C" const char* kp_part_name( kp_part* part )
{
    if( !part )
        return "";

    part->name = part->editor->Name();
    return part->name.c_str();
}


extern "C" const char* kp_part_text( kp_part* part, size_t* length )
{
    if( part )
        part->text = part->editor->Text();

    if( length )
        *length = part ? part->text.size() : 0;

    return part ? part->text.c_str() : "";
}


extern "C" int32_t kp_part_modified( const kp_part* part )
{
    return part && part->editor->Modified() ? 1 : 0;
}


extern "C" void kp_part_mark_saved( kp_part* part )
{
    if( part )
        part->editor->MarkSaved();
}


extern "C" void kp_part_mark_unsaved( kp_part* part )
{
    if( part )
        part->editor->MarkUnsaved();
}


extern "C" int32_t kp_part_undo( kp_part* part )
{
    return part && part->editor->Undo() ? 1 : 0;
}


extern "C" int32_t kp_part_redo( kp_part* part )
{
    return part && part->editor->Redo() ? 1 : 0;
}


extern "C" const char* kp_part_undo_label( kp_part* part )
{
    if( !part || !part->editor->Doc().CanUndo() )
        return nullptr;

    part->undo = part->editor->Doc().UndoLabel();
    return part->undo.c_str();
}


extern "C" const char* kp_part_redo_label( kp_part* part )
{
    if( !part || !part->editor->Doc().CanRedo() )
        return nullptr;

    part->redo = part->editor->Doc().RedoLabel();
    return part->redo.c_str();
}


extern "C" int32_t kp_part_unit_count( kp_part* part )
{
    return part ? part->editor->UnitCount() : 1;
}


extern "C" int32_t kp_part_body_style_count( kp_part* part )
{
    return part ? part->editor->BodyStyleCount() : 1;
}


extern "C" int32_t kp_part_unit( const kp_part* part )
{
    return part ? part->editor->Unit() : 1;
}


extern "C" int32_t kp_part_body_style( const kp_part* part )
{
    return part ? part->editor->BodyStyle() : 1;
}


extern "C" void kp_part_set_view( kp_part* part, int32_t unit, int32_t body_style )
{
    if( part )
        part->editor->SetView( unit, body_style );
}


extern "C" kp_board* kp_part_board( kp_part* part, double grid, char* error, size_t error_size )
{
    if( !part )
        return nullptr;

    kp_board* board = buildWith( [&]( kp_board& b ) { part->editor->Show( b.board, b.sch ); }, false, error, error_size );

    if( board )
    {
        kp::AddPartGrid( board->mesh, grid );
        board->stats.vertex_count = (int64_t) ( board->mesh.vertices.size() / 2 );
        board->stats.triangle_count = (int64_t) ( board->mesh.indices.size() / 3 );
    }

    return board;
}


extern "C" int32_t kp_part_has( kp_part* part, int32_t type, int32_t index )
{
    return part && part->editor->Has( (kp::ItemType) type, index ) ? 1 : 0;
}


extern "C" const char* kp_part_entries_json( kp_part* part )
{
    return partJson( part, [&]() { return kp::PartEntriesJson( part->editor->Entries() ); } );
}


extern "C" const char* kp_part_check_json( kp_part* part )
{
    return partJson( part, [&]() { return kp::PartProblemsJson( part->editor->Check() ); } );
}


extern "C" const char* kp_part_fields_json( kp_part* part, const kp_item* items, int32_t count )
{
    return partJson( part, [&]() { return kp::PartFieldsJson( part->editor->Fields( partItems( items, count ) ) ); } );
}


extern "C" int32_t kp_part_set( kp_part* part, const kp_item* items, int32_t count, const char* key, const char* value,
                                char* error, size_t error_size )
{
    return partCall( part, error, error_size,
                     [&]( std::string& err ) -> int32_t
                     {
                         bool       renumbered = false;
                         const bool ok = part->editor->Set( partItems( items, count ), key ? key : "", value ? value : "",
                                                            renumbered, err );
                         return !ok ? 0 : renumbered ? 2 : 1;
                     } );
}


extern "C" int32_t kp_part_move( kp_part* part, const kp_item* items, int32_t count, double dx, double dy, char* error,
                                 size_t error_size )
{
    return partCall( part, error, error_size,
                     [&]( std::string& err ) { return part->editor->Move( partItems( items, count ), dx, dy, err ) ? 1 : 0; } );
}


extern "C" int32_t kp_part_rotate( kp_part* part, const kp_item* items, int32_t count, double x, double y,
                                   int32_t degrees, char* error, size_t error_size )
{
    return partCall( part, error, error_size, [&]( std::string& err )
                     { return part->editor->Rotate( partItems( items, count ), kp::Pt( x, y ), degrees, err ) ? 1 : 0; } );
}


extern "C" int32_t kp_part_mirror( kp_part* part, const kp_item* items, int32_t count, double x, double y,
                                   int32_t left_right, char* error, size_t error_size )
{
    return partCall( part, error, error_size, [&]( std::string& err )
                     { return part->editor->Mirror( partItems( items, count ), kp::Pt( x, y ), left_right != 0, err ) ? 1 : 0; } );
}


extern "C" int32_t kp_part_delete( kp_part* part, const kp_item* items, int32_t count, char* error, size_t error_size )
{
    return partCall( part, error, error_size,
                     [&]( std::string& err ) { return part->editor->Delete( partItems( items, count ), err ) ? 1 : 0; } );
}


extern "C" int32_t kp_part_duplicate( kp_part* part, const kp_item* items, int32_t count, int32_t columns, int32_t rows,
                                      double dx, double dy, kp_item* out, int32_t max_out, char* error, size_t error_size )
{
    return partCall( part, error, error_size,
                     [&]( std::string& err ) -> int32_t
                     {
                         kp::PartEditor::Items copies;

                         if( !part->editor->Duplicate( partItems( items, count ), columns, rows, dx, dy, copies, err ) )
                             return 0;

                         return partItemsOut( copies, out, max_out );
                     } );
}


extern "C" int32_t kp_part_add( kp_part* part, const char* what, const double* xy, int32_t points, const char* text,
                                kp_item* out, char* error, size_t error_size )
{
    return partCall( part, error, error_size,
                     [&]( std::string& err ) -> int32_t
                     {
                         std::vector<kp::Pt>   pts;
                         kp::PartEditor::Items added;

                         for( int32_t i = 0; xy && i < points; ++i )
                             pts.push_back( kp::Pt( xy[2 * i], xy[2 * i + 1] ) );

                         if( !part->editor->Add( what ? what : "", pts, text ? text : "", added, err ) )
                             return 0;

                         partItemsOut( added, out, 1 );
                         return 1;
                     } );
}


extern "C" void kp_part_snap( kp_part* part, const kp_item* items, int32_t count, double grid, double* dx, double* dy )
{
    if( !part || !dx || !dy )
        return;

    try
    {
        const kp::Pt d = part->editor->SnapDelta( partItems( items, count ), kp::Pt( *dx, *dy ), grid );
        *dx = d.x;
        *dy = d.y;
    }
    catch( const std::exception& )
    {
    }
}


extern "C" void kp_part_centre( kp_part* part, const kp_item* items, int32_t count, double grid, double* x, double* y )
{
    if( !part || !x || !y )
        return;

    *x = *y = 0.0;

    try
    {
        const kp::Pt c = part->editor->Centre( partItems( items, count ), grid );
        *x = c.x;
        *y = c.y;
    }
    catch( const std::exception& )
    {
    }
}


// ---- Antennas ---------------------------------------------------------------------------------

struct kp_antenna
{
    explicit kp_antenna( const kp::Antenna& aAntenna ) : antenna( aAntenna ) {}

    kp::Antenna         antenna;
    std::mutex          lock; ///< for antenna: the calculation has its own copy
    std::string         text;
    std::atomic<double> progress{ 0.0 };
    std::atomic<bool>   cancel{ false };
};

namespace
{

const char* antennaText( kp_antenna* aAntenna, const std::function<std::string( const kp::Antenna& )>& aMake )
{
    if( !aAntenna )
        return "";

    try
    {
        std::lock_guard<std::mutex> guard( aAntenna->lock );
        aAntenna->text = aMake( aAntenna->antenna );
    }
    catch( const std::exception& )
    {
        aAntenna->text.clear();
    }

    return aAntenna->text.c_str();
}

} // namespace


extern "C" kp_antenna* kp_antenna_create( int32_t kind, double mhz, double er, double tan_d, double height, double copper )
{
    try
    {
        const kp::AntennaKind k = kind == KP_ANTENNA_PATCH        ? kp::AntennaKind::PATCH
                                  : kind == KP_ANTENNA_INVERTED_F ? kp::AntennaKind::INVERTED_F
                                                                  : kp::AntennaKind::MONOPOLE;
        return new kp_antenna( kp::Antenna( k, mhz * 1e6, { er, tan_d, height, copper } ) );
    }
    catch( const std::exception& )
    {
        return nullptr;
    }
}


extern "C" void kp_antenna_free( kp_antenna* antenna )
{
    delete antenna;
}


extern "C" const char* kp_antenna_fields_json( kp_antenna* antenna )
{
    return antennaText( antenna, []( const kp::Antenna& a ) { return kp::PartFieldsJson( a.Fields() ); } );
}


extern "C" int32_t kp_antenna_set( kp_antenna* antenna, const char* key, const char* value, char* error, size_t error_size )
{
    if( !antenna )
        return 0;

    std::lock_guard<std::mutex> guard( antenna->lock );
    std::string                 err;

    if( antenna->antenna.Set( key ? key : "", value ? value : "", err ) )
        return 1;

    copyError( error, error_size, err );
    return 0;
}


extern "C" void kp_antenna_design( kp_antenna* antenna )
{
    if( !antenna )
        return;

    std::lock_guard<std::mutex> guard( antenna->lock );
    antenna->antenna.Design();
}


extern "C" const char* kp_antenna_shape_json( kp_antenna* antenna )
{
    return antennaText( antenna, []( const kp::Antenna& a ) { return a.ShapeJson(); } );
}


extern "C" int32_t kp_antenna_run( kp_antenna* antenna, int32_t tune, double quality, int32_t threads, char* error,
                                   size_t error_size )
{
    if( !antenna )
        return -1;

    antenna->progress = 0.0;
    antenna->cancel = false;

    try
    {
        std::unique_lock<std::mutex> guard( antenna->lock );
        kp::Antenna                  own = antenna->antenna;
        guard.unlock();

        std::string err;
        const auto  tell = [&]( double aPart )
        {
            antenna->progress = aPart;
            return !antenna->cancel;
        };

        if( !own.Run( tune != 0, quality, threads, tell, err ) )
        {
            copyError( error, error_size, err );
            return err.empty() ? 0 : -1;
        }

        guard.lock();
        antenna->antenna = own;
        antenna->progress = 1.0;
        return 1;
    }
    catch( const std::exception& e )
    {
        copyError( error, error_size, kp::TrF( "Error: {0}", { e.what() } ) );
        return -1;
    }
}


extern "C" double kp_antenna_progress( const kp_antenna* antenna )
{
    return antenna ? antenna->progress.load() : 0.0;
}


extern "C" void kp_antenna_limit_steps( kp_antenna* antenna, int32_t steps )
{
    if( !antenna )
        return;

    std::lock_guard<std::mutex> guard( antenna->lock );
    antenna->antenna.LimitSteps( steps > 0 ? (uint32_t) steps : 0 );
}


extern "C" void kp_antenna_cancel( kp_antenna* antenna )
{
    if( antenna )
        antenna->cancel = true;
}


extern "C" const char* kp_antenna_result_json( kp_antenna* antenna )
{
    return antennaText( antenna, []( const kp::Antenna& a ) { return a.ResultJson(); } );
}


extern "C" const char* kp_antenna_footprint( kp_antenna* antenna, const char* name, size_t* length )
{
    const char* out = antennaText( antenna, [&]( const kp::Antenna& a ) { return a.Footprint( name ? name : "" ); } );

    if( length )
        *length = antenna ? antenna->text.size() : 0;

    return out;
}


extern "C" const char* kp_antenna_default_name( kp_antenna* antenna )
{
    return antennaText( antenna, []( const kp::Antenna& a ) { return a.DefaultName(); } );
}


// ---- voltage drop -------------------------------------------------------------------------

struct kp_flow
{
    kp::FlowResult     result;
    std::atomic<bool>  stop { false };
    std::string        text;
    std::vector<float> map;
};


namespace
{

std::string flowPadName( const kp::Board& aBoard, int aPad )
{
    const kp::Pad& p = aBoard.pads[(size_t) aPad];
    return ( p.footprint >= 0 ? aBoard.footprints[(size_t) p.footprint].reference : std::string() ) + "." + p.number;
}


/// "R2.1" before "R10.1"
bool flowBefore( const std::string& aA, const std::string& aB )
{
    size_t a = 0, b = 0;

    while( a < aA.size() && b < aB.size() )
    {
        if( isdigit( (unsigned char) aA[a] ) && isdigit( (unsigned char) aB[b] ) )
        {
            const size_t a0 = a, b0 = b;

            while( a < aA.size() && isdigit( (unsigned char) aA[a] ) )
                ++a;

            while( b < aB.size() && isdigit( (unsigned char) aB[b] ) )
                ++b;

            const std::string x = aA.substr( a0, a - a0 ), y = aB.substr( b0, b - b0 );

            if( x.size() != y.size() || x != y )
                return x.size() != y.size() ? x.size() < y.size() : x < y;
        }
        else if( aA[a] != aB[b] )
        {
            return aA[a] < aB[b];
        }
        else
        {
            ++a;
            ++b;
        }
    }

    return aA.size() - a < aB.size() - b;
}


std::string flowNumber( double aValue )
{
    char text[40];
    snprintf( text, sizeof( text ), "%.9g", std::isfinite( aValue ) ? aValue : 0.0 );

    for( char* c = text; *c; ++c )
    {
        if( *c == ',' )
            *c = '.';
    }

    return text;
}

} // namespace


extern "C" const char* kp_flow_nets_json( const kp_board* board )
{
    static thread_local std::string out;
    out = "[";

    if( board && !board->sch )
    {
        const kp::Board& b = board->board;
        std::vector<int> pads( b.nets.size(), 0 );
        std::vector<char> copper( b.nets.size(), 0 );

        for( const kp::Pad& p : b.pads )
        {
            if( p.net > 0 && p.footprint >= 0 && !p.number.empty() )
                ++pads[(size_t) p.net];
        }

        for( const kp::Track& t : b.tracks )
            copper[(size_t) t.net] = 1;

        for( const kp::ArcTrack& t : b.arcs )
            copper[(size_t) t.net] = 1;

        for( const kp::Zone& z : b.zones )
        {
            if( !z.keepout && !z.fills.empty() )
                copper[(size_t) z.net] = 1;
        }

        std::vector<int> order;

        for( size_t n = 1; n < b.nets.size(); ++n )
        {
            if( pads[n] > 1 && copper[n] )
                order.push_back( (int) n );
        }

        std::stable_sort( order.begin(), order.end(), [&]( int x, int y ) { return pads[(size_t) x] > pads[(size_t) y]; } );

        for( int n : order )
        {
            out += out.size() > 1 ? ",{" : "{";
            out += "\"net\":" + std::to_string( n ) + ",\"name\":" + kp::JsonQuoted( kp::DisplayNetName( b.nets[(size_t) n] ) )
                   + ",\"pads\":" + std::to_string( pads[(size_t) n] ) + "}";
        }
    }

    out += "]";
    return out.c_str();
}


extern "C" const char* kp_flow_pads_json( const kp_board* board, int32_t net )
{
    static thread_local std::string out;
    out = "[";

    if( board && !board->sch && net > 0 )
    {
        const kp::Board&                         b = board->board;
        std::vector<std::pair<std::string, int>> pads;

        for( size_t p = 0; p < b.pads.size(); ++p )
        {
            if( b.pads[p].net == net && b.pads[p].footprint >= 0 && !b.pads[p].number.empty() )
                pads.emplace_back( flowPadName( b, (int) p ), (int) p );
        }

        std::stable_sort( pads.begin(), pads.end(), []( const auto& x, const auto& y ) { return flowBefore( x.first, y.first ); } );

        for( const auto& p : pads )
        {
            const kp::Pt at = b.pads[(size_t) p.second].pos;
            out += out.size() > 1 ? ",{" : "{";
            out += "\"pad\":" + std::to_string( p.second ) + ",\"name\":" + kp::JsonQuoted( p.first ) + ",\"x\":" + flowNumber( at.x )
                   + ",\"y\":" + flowNumber( at.y ) + "}";
        }
    }

    out += "]";
    return out.c_str();
}


extern "C" kp_flow* kp_flow_create( void )
{
    return new kp_flow;
}


extern "C" void kp_flow_free( kp_flow* flow )
{
    delete flow;
}


extern "C" void kp_flow_stop( kp_flow* flow )
{
    if( flow )
        flow->stop = true;
}


extern "C" int32_t kp_flow_solve( kp_flow* flow, const kp_board* board, int32_t net, const int32_t* sources, int32_t source_count,
                                  const int32_t* loads, const double* amps, int32_t load_count, double celsius, char* error,
                                  size_t error_size )
{
    if( error && error_size )
        *error = 0;

    if( !flow || !board || board->sch )
        return 0;

    kp::FlowSettings s;
    s.net = net;
    s.celsius = celsius;

    if( sources )
        s.sources.assign( sources, sources + std::max( 0, source_count ) );

    for( int32_t k = 0; loads && amps && k < load_count; ++k )
        s.loads.push_back( { loads[k], amps[k] } );

    flow->stop = false;
    flow->text.clear();
    std::string text;

    bool solved = false;

    try
    {
        solved = kp::SolveCopperFlow( board->board, s, flow->result, text, [flow] { return !flow->stop; } );
    }
    catch( const std::bad_alloc& )
    {
        text = kp::Tr( "Out of memory (the board is too large)" );
    }

    if( !solved )
    {
        flow->result = kp::FlowResult();

        if( error && error_size )
            snprintf( error, error_size, "%s", text.c_str() );

        return 0;
    }

    const kp::FlowResult& r = flow->result;
    const kp::Board&      b = board->board;
    std::string&          out = flow->text;

    auto layerName = [&]( int aLayer )
    {
        const kp::Layer& l = b.layers[(size_t) aLayer];
        return kp::JsonQuoted( l.display.empty() ? l.canonical : l.display );
    };

    out = "{\"loads\":[";

    for( size_t k = 0; k < r.loads.size(); ++k )
    {
        const kp::FlowResult::Load& l = r.loads[k];
        out += k ? ",{" : "{";
        out += "\"pad\":" + std::to_string( l.pad ) + ",\"name\":" + kp::JsonQuoted( flowPadName( b, l.pad ) ) + ",\"amps\":"
               + flowNumber( l.amps ) + ",\"drop\":" + flowNumber( l.drop ) + ",\"connected\":" + ( l.connected ? "true" : "false" ) + "}";
    }

    out += "],\"amps\":" + flowNumber( r.amps ) + ",\"watts\":" + flowNumber( r.watts ) + ",\"maxDrop\":" + flowNumber( r.maxDrop );
    out += ",\"maxDensity\":" + flowNumber( r.maxDensity ) + ",\"usualDensity\":" + flowNumber( r.usualDensity );
    out += ",\"hotX\":" + flowNumber( r.hottest.x ) + ",\"hotY\":" + flowNumber( r.hottest.y ) + ",\"hotLayer\":"
           + ( r.hottestLayer >= 0 ? layerName( r.hottestLayer ) : std::string( "\"\"" ) );
    out += ",\"holes\":" + std::to_string( r.barrels.size() ) + ",\"holeAmps\":"
           + flowNumber( r.barrels.empty() ? 0.0 : r.barrels.front().amps ) + ",\"layers\":[";

    for( size_t k = 0; k < r.sheets.size(); ++k )
    {
        out += k ? ",{" : "{";
        double area = 0;

        for( const kp::NmPath& path : r.sheets[k].copper )
            area += Clipper2Lib::Area( path ) / 1e12;

        out += "\"layer\":" + std::to_string( r.sheets[k].layer ) + ",\"name\":" + layerName( r.sheets[k].layer ) + ",\"area\":"
               + flowNumber( area ) + "}";
    }

    out += "]}";
    return 1;
}


extern "C" const char* kp_flow_result_json( kp_flow* flow )
{
    return flow ? flow->text.c_str() : "";
}


extern "C" const float* kp_flow_map( kp_flow* flow, int32_t layer, int32_t what, int32_t step, int32_t* point_count )
{
    if( point_count )
        *point_count = 0;

    if( !flow || layer < 0 )
        return nullptr;

    flow->map = kp::FlowTriangles( flow->result, (size_t) layer, what == 1, step, KP_FLOW_STEPS );

    if( point_count )
        *point_count = (int32_t) ( flow->map.size() / 2 );

    return flow->map.data();
}


extern "C" void kp_flow_color( int32_t step, float* rgb )
{
    // from dark to bright, so that it can be read without telling the hues apart
    static const float RAMP[][3] = { { 60, 20, 90 }, { 140, 41, 99 }, { 211, 67, 67 }, { 246, 131, 40 }, { 252, 255, 164 } };

    if( !rgb )
        return;

    const float t = 4.0f * (float) std::clamp( step, 0, KP_FLOW_STEPS - 1 ) / ( KP_FLOW_STEPS - 1 );
    const int   a = std::min( 3, (int) t );

    for( int c = 0; c < 3; ++c )
        rgb[c] = ( RAMP[a][c] + ( RAMP[a + 1][c] - RAMP[a][c] ) * ( t - (float) a ) ) / 255.0f;
}


// ---- A picture as a footprint --------------------------------------------------------------------

struct kp_picture
{
    kp::Picture                      picture;
    std::vector<std::vector<double>> lines;
    std::string                      text;
};


extern "C" kp_picture* kp_picture_create( const uint8_t* grey, int32_t width, int32_t height )
{
    if( !grey || width < 1 || height < 1 || width > kp::Picture::MAX_SIZE || height > kp::Picture::MAX_SIZE )
        return nullptr;

    return new kp_picture { kp::Picture( grey, width, height ), {}, {} };
}


extern "C" kp_picture* kp_picture_create_rgba( const uint8_t* rgba, int32_t width, int32_t height )
{
    if( !rgba || width < 1 || height < 1 || width > kp::Picture::MAX_SIZE || height > kp::Picture::MAX_SIZE )
        return nullptr;

    return new kp_picture { kp::Picture::FromRgba( rgba, width, height ), {}, {} };
}


extern "C" int32_t kp_picture_light_on_dark( const kp_picture* picture )
{
    return picture && picture->picture.LightOnDark() ? 1 : 0;
}


extern "C" void kp_picture_free( kp_picture* picture )
{
    delete picture;
}


extern "C" int32_t kp_picture_threshold( const kp_picture* picture )
{
    return picture ? picture->picture.BestThreshold() : 128;
}


extern "C" int32_t kp_picture_trace( kp_picture* picture, const kp_picture_settings* settings, kp_picture_info* info, char* error,
                                     size_t error_size )
{
    if( info )
        *info = {};

    if( !picture || !settings )
        return 0;

    kp::PictureSettings s;
    s.threshold = settings->threshold;
    s.inverted = settings->inverted != 0;
    s.width = settings->width_mm;
    s.speck = settings->speck_mm2;

    std::string text;
    picture->lines.clear();

    if( !picture->picture.Trace( s, text ) )
    {
        if( error && error_size )
            snprintf( error, error_size, "%s", text.c_str() );

        return 0;
    }

    kp::NmPaths all;

    for( const kp::NmPiece& piece : picture->picture.Pieces() )
        kp::AppendPiece( piece, all );

    for( const kp::NmPath& path : all )
    {
        std::vector<double>& line = picture->lines.emplace_back();

        for( const kp::NmPoint& p : path )
        {
            line.push_back( p.x / 1e6 );
            line.push_back( p.y / 1e6 );
        }
    }

    if( info )
    {
        info->width_mm = picture->picture.Width();
        info->height_mm = picture->picture.Height();
        info->pieces = static_cast<int32_t>( picture->picture.Pieces().size() );
        info->points = static_cast<int32_t>( picture->picture.PointCount() );
        info->thin = picture->picture.ThinShare( 0.15 );
        std::copy_n( picture->picture.Box().begin(), 4, info->box );
    }

    return 1;
}


extern "C" int32_t kp_picture_line_count( const kp_picture* picture )
{
    return picture ? static_cast<int32_t>( picture->lines.size() ) : 0;
}


extern "C" const double* kp_picture_line( const kp_picture* picture, int32_t index, int32_t* point_count )
{
    const bool good = picture && index >= 0 && static_cast<size_t>( index ) < picture->lines.size();

    if( point_count )
        *point_count = good ? static_cast<int32_t>( picture->lines[static_cast<size_t>( index )].size() / 2 ) : 0;

    return good ? picture->lines[static_cast<size_t>( index )].data() : nullptr;
}


extern "C" const char* kp_picture_footprint( kp_picture* picture, const char* name, const char* layers, size_t* length )
{
    if( length )
        *length = 0;

    if( !picture || !layers )
        return nullptr;

    std::vector<std::string> names;
    std::string              one;

    for( const char* c = layers;; ++c )
    {
        if( *c && *c != ',' )
        {
            one += *c;
            continue;
        }

        if( !one.empty() )
            names.push_back( one );

        one.clear();

        if( !*c )
            break;
    }

    picture->text = picture->picture.Footprint( name ? name : "", names );

    if( length )
        *length = picture->text.size();

    return picture->text.c_str();
}


// ---- Calculators ------------------------------------------------------------------------------

extern "C" const char* kp_calc_tools_json( void )
{
    static const char* const KINDS[] = { "number", "value", "text", "choice" };
    static thread_local std::string out;
    out = "[";

    for( const kp::CalcTool& tool : kp::CalcTools() )
    {
        out += out.size() > 1 ? ",{" : "{";
        out += "\"id\":" + kp::JsonQuoted( tool.id ) + ",\"name\":" + kp::JsonQuoted( kp::Tr( tool.name ) );
        out += ",\"note\":" + kp::JsonQuoted( kp::Tr( tool.note ) ) + ",\"fields\":[";

        for( size_t k = 0; k < tool.fields.size(); ++k )
        {
            const kp::ToolField& f = tool.fields[k];
            out += k ? ",{" : "{";
            out += "\"key\":" + kp::JsonQuoted( f.key ) + ",\"label\":" + kp::JsonQuoted( kp::Tr( f.label ) );
            out += ",\"unit\":" + kp::JsonQuoted( f.unit ) + ",\"value\":" + kp::JsonQuoted( f.value );
            out += std::string( ",\"kind\":\"" ) + KINDS[f.kind] + "\",\"choices\":[";

            for( size_t c = 0; c < f.choices.size(); ++c )
                out += ( c ? "," : "" ) + kp::JsonQuoted( kp::Tr( f.choices[c] ) );

            out += "]}";
        }

        out += "]}";
    }

    out += "]";
    return out.c_str();
}


extern "C" const char* kp_calc_tool_run_json( int32_t tool, const char* const* values, int32_t count )
{
    static const char* const KINDS[] = { "result", "heading", "note" };
    static thread_local std::string out;
    std::vector<std::string>        texts;

    for( int32_t i = 0; values && i < count; ++i )
        texts.emplace_back( values[i] ? values[i] : "" );

    const kp::ToolResult result = kp::RunCalcTool( tool < 0 ? SIZE_MAX : static_cast<size_t>( tool ), texts );
    out = "{\"error\":" + kp::JsonQuoted( result.error ) + ",\"used\":[";

    for( size_t k = 0; k < result.used.size(); ++k )
        out += std::string( k ? "," : "" ) + ( result.used[k] ? "true" : "false" );

    out += "],\"rows\":[";

    for( size_t k = 0; k < result.rows.size(); ++k )
    {
        const kp::ToolRow& row = result.rows[k];
        char               number[40];
        std::snprintf( number, sizeof number, "%.12g", std::isfinite( row.number ) ? row.number : 0.0 );
        out += k ? ",{" : "{";
        out += std::string( "\"kind\":\"" ) + KINDS[row.kind] + "\",\"label\":" + kp::JsonQuoted( row.label );
        out += ",\"value\":" + kp::JsonQuoted( row.value ) + ",\"number\":" + number + ",\"color\":" + std::to_string( row.color ) + "}";
    }

    out += "]}";
    return out.c_str();
}
