/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Desktop test tool for the core. It uses only the public C API (the same one the iPad app
 * uses) and contains a small software rasteriser that mimics the Metal renderer (per-slot
 * stencil, straight alpha blending, label zoom thresholds, highlight dimming), so the output
 * PNG shows what the app will draw.
 *
 *   kpcli stats  <board>                    (a board may also be a Gerber / drill / zip file,
 *                                            or a folder of fabrication files)
 *   kpcli check  <board>...                 (exit code != 0 if any board fails to load)
 *   kpcli pick   <board> <x> <y> [tol]      (items under a point, with their descriptions)
 *   kpcli render <board> <out.png> [width] [options]
 *        --back                 view from the bottom side
 *        --view x0 y0 x1 y1     render only this window (mm)
 *        --pick x y             select the item at (x, y) and highlight it
 *        --net                  with --pick: highlight the item's whole net
 *        --no-labels            hide pad/net labels
 *        --no-ratsnest          hide airwires
 *   kpcli edit <in> <out> <op>...           apply edits, save, reload and verify
 *       ops: move REF DX DY | rotate REF DEG | delete REF | field REF NAME VALUE |
 *            width TRACK W | via VIA SIZE DRILL | del KIND INDEX | undo | redo
 *        ops: move REF DX DY | rotate REF DEG | delete REF | field REF NAME VALUE |
 *             width TRACK_INDEX W | undo | redo
 */
#include "kpcore.h"
#include "board.h"
#include "copper_flow.h"
#include "copper_poly.h"
#include "libpack.h"
#include "sym_library.h"
#include "document.h"
#include "drawing_sheet.h"
#include "image_tiles.h"
#include "jpeg_image.h"
#include "json.h"
#include "model_pack.h"
#include "render3d.h"
#include "schematic.h"
#include "vec_list.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <zlib.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

static bool readFile( const char* aPath, std::string& aOut )
{
    std::ifstream f( aPath, std::ios::binary );

    if( !f )
        return false;

    aOut.assign( std::istreambuf_iterator<char>( f ), std::istreambuf_iterator<char>() );
    return true;
}


static int g_sheet = 0; // schematic sheet to open (--sheet N)
static kp_board* g_board = nullptr; // drawn by cmdRender instead of a file

/// A schematic and every .kicad_sch file below its folder (candidates for its sub-sheets).
static kp_board* loadSchematic( const char* aPath )
{
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path        root = fs::absolute( aPath, ec );
    fs::path        dir = root.parent_path();
    kp_fab_input*   in = kp_fab_input_new();
    std::string     data;
    int             rootIndex = 0, count = 0;

    if( readFile( root.string().c_str(), data ) )
    {
        kp_fab_input_add( in, root.filename().string().c_str(), data.data(), data.size() );
        ++count;
    }

    for( auto it = fs::recursive_directory_iterator( dir, ec ); it != fs::recursive_directory_iterator(); it.increment( ec ) )
    {
        if( ec || it.depth() > 3 )
            continue;

        const fs::path& p = it->path();

        // the project file and drawing sheets as well: border, title block, text variables
        if( ( p.extension() != ".kicad_sch" && p.extension() != ".kicad_pro" && p.extension() != ".kicad_wks" )
            || fs::equivalent( p, root, ec ) )
            continue;

        if( readFile( p.string().c_str(), data ) )
        {
            kp_fab_input_add( in, fs::relative( p, dir, ec ).generic_string().c_str(), data.data(), data.size() );
            ++count;
        }
    }

    char      err[512] = { 0 };
    kp_board* b = count ? kp_board_load_sch( in, rootIndex, g_sheet, err, sizeof( err ) ) : nullptr;
    kp_fab_input_free( in );

    if( !b )
        fprintf( stderr, "%s: %s\n", aPath, err );

    return b;
}


/// sheetframe <root.kicad_sch>: every line, fill and text of the pages, for tools/oracle/wks_check.py
/// (made for schematics that are empty but for their border and title block).
static int cmdSheetFrame( const char* aPath )
{
    namespace fs = std::filesystem;
    std::error_code          ec;
    std::vector<kp::SchFile> files;
    std::string              data;
    const fs::path           root = fs::absolute( aPath, ec );

    if( !readFile( root.string().c_str(), data ) )
        return 1;

    files.push_back( { root.filename().string(), data } );

    for( const auto& e : fs::directory_iterator( root.parent_path(), ec ) )
    {
        if( e.is_regular_file() && !fs::equivalent( e.path(), root, ec ) && readFile( e.path().string().c_str(), data ) )
            files.push_back( { e.path().filename().string(), data } );
    }

    kp::Schematic sch;
    kp::LoadSchematic( sch, files, 0 );

    for( size_t s = 0; s < sch.sheets.size(); ++s )
    {
        printf( "page %s\n", sch.sheets[s].name.c_str() );
        std::vector<kp::VecPaint> paint;
        kp::PaintSchematicSheet( sch, (int) s, true, paint );

        for( const kp::VecPaint& p : paint )
        {
            for( const kp::VecPrim& v : p.prims )
            {
                if( v.kind == kp::VecPrim::Kind::TEXT )
                {
                    const kp::TextLayout& l = v.layout;
                    const char* const     h[] = { "left", "center", "right" };
                    const char* const     a[] = { "top", "center", "bottom" };
                    std::string           shown = v.text;

                    for( size_t at = 0; ( at = shown.find( '\n', at ) ) != std::string::npos; at += 2 )
                        shown.replace( at, 1, "\\n" );

                    printf( "text %.4f %.4f %.4f %.4f %.4f %.1f %s %s %d %s\n", l.pos.x, l.pos.y, l.sizeX, l.sizeY, l.thickness, l.angle,
                            h[l.hAlign == kp::HAlign::LEFT ? 0 : l.hAlign == kp::HAlign::CENTER ? 1 : 2],
                            a[l.vAlign == kp::VAlign::TOP ? 0 : l.vAlign == kp::VAlign::CENTER ? 1 : 2], l.italic ? 1 : 0, shown.c_str() );
                    continue;
                }

                for( const kp::Path& ring : v.rings )
                {
                    printf( v.kind == kp::VecPrim::Kind::FILL ? "fill" : v.closed ? "loop %.4f" : "line %.4f", v.width );

                    for( const kp::Pt& q : ring )
                        printf( " %.4f %.4f", q.x, q.y );

                    printf( "\n" );
                }
            }
        }
    }

    for( const std::string& w : sch.warnings )
        fprintf( stderr, "%s\n", w.c_str() );

    return 0;
}


/// The root sheet the app would pick among the schematic and project files below a folder.
static int cmdRoot( const char* aDir )
{
    namespace fs = std::filesystem;
    std::error_code          ec;
    kp_fab_input*            in = kp_fab_input_new();
    std::vector<std::string> names;
    std::string              data;

    for( auto it = fs::recursive_directory_iterator( aDir, ec ); it != fs::recursive_directory_iterator(); it.increment( ec ) )
    {
        if( ec || it.depth() > 3 )
            continue;

        const fs::path& p = it->path();

        if( ( p.extension() == ".kicad_sch" || p.extension() == ".kicad_pro" ) && readFile( p.string().c_str(), data ) )
        {
            names.push_back( fs::relative( p, aDir, ec ).generic_string() );
            kp_fab_input_add( in, names.back().c_str(), data.data(), data.size() );
        }
    }

    int root = kp_sch_guess_root( in );
    printf( "%s\n", root >= 0 ? names[(size_t) root].c_str() : "(none)" );
    kp_fab_input_free( in );
    return root >= 0 ? 0 : 1;
}


/// A .kicad_pcb, or fabrication files: one Gerber / drill / zip file, or a folder of them.
static kp_board* load( const char* aPath )
{
    std::string data;
    char        err[512] = { 0 };
    std::error_code ec;

    if( std::filesystem::is_directory( aPath, ec ) )
    {
        kp_fab_input* in = kp_fab_input_new();
        std::vector<std::filesystem::path> files;

        for( const auto& e : std::filesystem::directory_iterator( aPath, ec ) )
        {
            if( e.is_regular_file() )
                files.push_back( e.path() );
        }

        std::sort( files.begin(), files.end() );

        for( const auto& f : files )
        {
            if( readFile( f.string().c_str(), data ) )
                kp_fab_input_add( in, f.filename().string().c_str(), data.data(), data.size() );
        }

        kp_board* b = kp_board_load_fab( in, err, sizeof( err ) );
        kp_fab_input_free( in );

        if( !b )
            fprintf( stderr, "%s: %s\n", aPath, err );

        return b;
    }

    if( !readFile( aPath, data ) )
    {
        fprintf( stderr, "cannot read %s\n", aPath );
        return nullptr;
    }

    kp_board*   b = nullptr;
    std::string ext = std::filesystem::path( aPath ).extension().string();

    // library files are shown the way the app previews them
    if( ext == ".kicad_mod" || ext == ".kicad_sym" )
    {
        b = ext == ".kicad_mod" ? kp_footprint_preview( data.data(), data.size(), err, sizeof( err ) )
                                : kp_symbol_preview( data.data(), data.size(), err, sizeof( err ) );

        if( !b )
            fprintf( stderr, "%s: %s\n", aPath, err );

        return b;
    }

    if( kp_data_is_schematic( data.data(), data.size() ) )
        return loadSchematic( aPath );

    if( kp_data_is_fab( data.data(), data.size() ) )
    {
        kp_fab_input* in = kp_fab_input_new();
        kp_fab_input_add( in, std::filesystem::path( aPath ).filename().string().c_str(), data.data(), data.size() );
        b = kp_board_load_fab( in, err, sizeof( err ) );
        kp_fab_input_free( in );
    }
    else
    {
        b = kp_board_load( data.data(), data.size(), err, sizeof( err ) );
    }

    if( !b )
        fprintf( stderr, "%s: %s\n", aPath, err );

    return b;
}


/// Length of every net with tracks, as KiCad's length rules count it.
static int cmdLengths( const char* aPath )
{
    std::string data;
    char        err[256] = "";

    if( !readFile( aPath, data ) )
    {
        fprintf( stderr, "cannot read %s\n", aPath );
        return 1;
    }

    kp_board* b = kp_board_load( data.data(), data.size(), err, sizeof( err ) );

    if( !b )
    {
        fprintf( stderr, "%s\n", err );
        return 1;
    }

    for( int32_t n = 1; n < kp_board_net_count( b ); ++n )
    {
        kp_net_length l;
        const double  total = kp_board_net_length( b, n, &l );

        if( total > 0 )
            printf( "%.4f = %.4f + vias %.4f (%d) + die %.4f\t%s\n", total, l.tracks, l.vias, l.via_count, l.pad_to_die,
                    kp_board_net_name( b, n ) );
    }

    kp_board_free( b );
    return 0;
}


static int cmdStats( const char* aPath )
{
    kp_board* b = load( aPath );

    if( !b )
        return 1;

    kp_stats s;
    kp_board_stats( b, &s );
    printf( "file: %s\n", aPath );
    printf( "version: %d  generator: %s %s\n", s.file_version, kp_board_string( b, KP_STR_GENERATOR ),
            kp_board_string( b, KP_STR_GENERATOR_VERSION ) );
    printf( "title: %s\n", kp_board_string( b, KP_STR_TITLE ) );
    printf( "footprints: %d  pads: %d  tracks: %d  arcs: %d  vias: %d  zones: %d (+%d keepout)\n",
            s.footprints, s.pads, s.tracks, s.arcs, s.vias, s.zones, s.keepouts );
    printf( "nets: %d  copper layers: %d  graphics: %d  texts: %d  holes: %d\n", s.nets,
            s.copper_layers, s.graphics, s.texts, s.holes );
    printf( "size: %.2f x %.2f mm, thickness %.2f mm\n", s.width_mm, s.height_mm, s.thickness_mm );
    printf( "mesh: %lld vertices, %lld triangles, %d groups\n", (long long) s.vertex_count,
            (long long) s.triangle_count, kp_board_group_count( b ) );
    printf( "time: parse %.1f ms, mesh %.1f ms, connectivity %.1f ms\n", s.parse_ms, s.mesh_ms, s.conn_ms );
    printf( "unconnected (airwires): %d\n", s.unconnected );

    {
        size_t       nf = 0;
        const float* aw = kp_board_airwires( b, &nf );

        for( size_t k = 0; k + 3 < nf && k < 40; k += 4 )
            printf( "  airwire (%.3f, %.3f) -> (%.3f, %.3f)\n", aw[k], aw[k + 1], aw[k + 2], aw[k + 3] );
    }

    for( int i = 0; i < s.warning_count; ++i )
        printf( "warning: %s\n", kp_board_warning( b, i ) );

    printf( "slots:\n" );

    for( int i = 0; i < kp_board_slot_count( b ); ++i )
    {
        kp_slot_info si;
        kp_board_slot_info( b, i, &si );
        printf( "  %2d %-16s %-22s kind=%d side=%+d front=%d back=%d idx=%u parent=%d view=%+d\n", i,
                kp_board_slot_name( b, i ), kp_board_slot_display( b, i ), si.kind, si.side,
                si.sort_front, si.sort_back, si.index_count, si.parent_slot, si.view_side );
    }

    kp_board_free( b );
    return 0;
}


static void printItem( kp_board* b, const kp_item& it )
{
    static const char* names[] = { "none",       "pad",          "via",          "track",     "arc",
                                   "footprint",  "zone",         "shape",        "text",      "sch-symbol",
                                   "sch-pin",    "sch-wire",     "sch-junction", "sch-label", "sch-sheet",
                                   "sch-note",   "sch-sheet-pin" };
    const char* name = it.type >= 0 && it.type < (int) ( sizeof( names ) / sizeof( names[0] ) ) ? names[it.type] : "?";
    printf( "-- %s #%d (net %d, fp %d, layer %d)\n", name, it.index, it.net, it.footprint, it.layer );
    printf( "%s\n", kp_board_item_info( b, &it ) );
}


/// kpcli pickrect <board> x0 y0 x1 y1 in|touch: the drag selection, one line per item with a key
/// an oracle can match (footprint reference, uuid, or the item's first point).
/// mm -> nm as KiCad stores it (file values have at most 6 decimals), for exact keys.
static long long nmOf( double aMM )
{
    return std::llround( aMM * 1e6 );
}


static int cmdPickRect( char** argv )
{
    if( std::string( argv[0] ).find( ".kicad_sch" ) != std::string::npos )
    {
        fprintf( stderr, "pickrect is for boards; use schpickrect for a schematic\n" );
        return 2;
    }

    kp_board* b = load( argv[0] );

    if( !b )
        return 1;

    std::ifstream     f( argv[0], std::ios::binary );
    const std::string data( ( std::istreambuf_iterator<char>( f ) ), std::istreambuf_iterator<char>() );
    kp::Board         board;
    kp::LoadBoard( board, data.data(), data.size() );

    std::vector<kp_item> hits( 100000 );
    int n = kp_board_pick_rect( b, atof( argv[1] ), atof( argv[2] ), atof( argv[3] ), atof( argv[4] ),
                                !strcmp( argv[5], "in" ), nullptr, 0, 0, 0, hits.data(), (int32_t) hits.size() );

    for( int i = 0; i < n; ++i )
    {
        const kp_item& it = hits[(size_t) i];
        const size_t   k = (size_t) it.index;

        switch( it.type )
        {
        case KP_ITEM_FOOTPRINT:
            printf( "footprint %s %lld %lld\n", board.footprints[k].reference.c_str(), nmOf( board.footprints[k].pos.x ),
                    nmOf( board.footprints[k].pos.y ) );
            break;
        case KP_ITEM_TRACK: printf( "track %s\n", board.tracks[k].uuid.c_str() ); break;
        case KP_ITEM_ARC: printf( "arc %s\n", board.arcs[k].uuid.c_str() ); break;
        case KP_ITEM_VIA: printf( "via %s\n", board.vias[k].uuid.c_str() ); break;
        case KP_ITEM_ZONE: printf( "zone %s\n", board.zones[k].uuid.c_str() ); break;
        case KP_ITEM_SHAPE:
        {
            // start and end (corners of a rectangle), first point of a polygon: two edges of an
            // outline often start at the same point
            const kp::Shape& sh = board.shapes[k];

            if( sh.type == kp::ShapeType::POLY && !sh.poly.empty() )
                printf( "shape %lld %lld\n", nmOf( sh.poly[0].x ), nmOf( sh.poly[0].y ) );
            else if( sh.type == kp::ShapeType::RECT )
                printf( "shape %lld %lld %lld %lld\n", nmOf( std::min( sh.start.x, sh.end.x ) ),
                        nmOf( std::min( sh.start.y, sh.end.y ) ), nmOf( std::max( sh.start.x, sh.end.x ) ),
                        nmOf( std::max( sh.start.y, sh.end.y ) ) );
            else
                printf( "shape %lld %lld %lld %lld\n", nmOf( sh.start.x ), nmOf( sh.start.y ), nmOf( sh.end.x ),
                        nmOf( sh.end.y ) );

            break;
        }
        case KP_ITEM_TEXT: printf( "text %lld %lld\n", nmOf( board.texts[k].pos.x ), nmOf( board.texts[k].pos.y ) ); break;
        default: printf( "other %d %d\n", it.type, it.index ); break;
        }
    }

    kp_board_free( b );
    return 0;
}


/// Pick at a grid of points on every sheet (or the board) and describe what is hit: a
/// robustness sweep for the pick / info / highlight code.
static int cmdPickSweep( const char* aPath, int aSteps )
{
    kp_board* root = load( aPath );

    if( !root )
        return 1;

    const int sheets = std::max( 1, (int) kp_sch_sheet_count( root ) );
    long      hits = 0, infos = 0, ranges = 0;

    for( int s = 0; s < sheets; ++s )
    {
        char      err[256] = "";
        kp_board* b = kp_sch_sheet_count( root ) ? kp_board_sch_open_sheet( root, s, err, sizeof( err ) ) : root;

        if( !b )
            continue;

        double x0, y0, x1, y1;
        kp_board_bounds( b, &x0, &y0, &x1, &y1 );

        for( int i = 0; i <= aSteps; ++i )
        {
            for( int j = 0; j <= aSteps; ++j )
            {
                double  x = x0 + ( x1 - x0 ) * i / aSteps, y = y0 + ( y1 - y0 ) * j / aSteps;
                kp_item items[8];
                int     n = kp_board_pick( b, x, y, 1.0, nullptr, 0, 0, 0, items, 8 );
                hits += n;

                for( int k = 0; k < n; ++k )
                {
                    infos += strlen( kp_board_item_info( b, &items[k] ) ) > 0;
                    ranges += kp_board_item_ranges( b, &items[k], 0, nullptr, 0 );
                    double a, c, d, e;
                    kp_board_item_bounds( b, &items[k], 0, &a, &c, &d, &e );

                    if( items[k].net > 0 )
                    {
                        ranges += kp_board_item_ranges( b, &items[k], 1, nullptr, 0 );
                        kp_board_item_bounds( b, &items[k], 1, &a, &c, &d, &e );
                        infos += strlen( kp_board_net_info( b, items[k].net ) ) > 0;
                        int32_t sh[4];
                        kp_sch_net_sheets( b, items[k].net, sh, 4 );
                    }
                }
            }
        }

        for( int f = 0; f < kp_board_footprint_count( b ); ++f )
        {
            double x, y, a;
            infos += kp_board_footprint_pose( b, f, &x, &y, &a ) && kp_board_footprint_ref( b, f )[0];
        }

        if( b != root )
            kp_board_free( b );
    }

    for( int i = 0; i < kp_sch_symbol_count( root ); ++i )
    {
        int32_t     sheet, index;
        const char *ref, *value;
        kp_sch_symbol_entry( root, i, &sheet, &index, &ref, &value );
    }

    printf( "%d sheet(s): %ld hits, %ld descriptions, %ld highlight ranges\n", sheets, hits, infos, ranges );
    kp_board_free( root );
    return 0;
}


static int cmdPick( const char* aPath, double x, double y, double tol )
{
    kp_board* b = load( aPath );

    if( !b )
        return 1;

    kp_item items[16];
    int     n = kp_board_pick( b, x, y, tol, nullptr, 0, 0, 0, items, 16 );
    printf( "%d item(s) at (%.3f, %.3f)\n", n, x, y );

    for( int i = 0; i < n; ++i )
        printItem( b, items[i] );

    if( n > 0 && items[0].net > 0 )
    {
        printf( "-- net\n%s\n", kp_board_net_info( b, items[0].net ) );
        int r1 = kp_board_item_ranges( b, &items[0], 0, nullptr, 0 );
        int r2 = kp_board_item_ranges( b, &items[0], 1, nullptr, 0 );
        printf( "highlight ranges: item=%d net=%d\n", r1, r2 );
    }

    kp_board_free( b );
    return 0;
}


extern "C" int32_t kp_sch_pick_rect_impl( const kp_board* board, double x0, double y0, double x1, double y1,
                                          int32_t inside, const uint8_t* slot_visible, int32_t slot_count,
                                          uint32_t hidden_kinds, int32_t flipped, kp_item* out, int32_t max_out );


/// Pick schematic items inside or touched by a rectangle on one sheet.
static int cmdSchPickRect( const char* aPath, int aSheet, double aX0, double aY0, double aX1, double aY1,
                           bool aInside )
{
    kp_board* root = load( aPath );

    if( !root )
        return 1;

    if( kp_sch_sheet_count( root ) <= 0 )
    {
        fprintf( stderr, "%s: not a schematic\n", aPath );
        kp_board_free( root );
        return 1;
    }

    char      err[256] = { 0 };
    kp_board* b = aSheet == 0 ? root : kp_board_sch_open_sheet( root, aSheet, err, sizeof( err ) );

    if( !b )
    {
        fprintf( stderr, "%s: sheet %d: %s\n", aPath, aSheet, err );
        kp_board_free( root );
        return 1;
    }

    const int32_t total = kp_sch_pick_rect_impl( b, aX0, aY0, aX1, aY1, aInside ? 1 : 0, nullptr, 0, 0, 0, nullptr,
                                                 0 );
    std::vector<kp_item> items( (size_t) std::max<int32_t>( 0, total ) );

    if( total > 0 )
        kp_sch_pick_rect_impl( b, aX0, aY0, aX1, aY1, aInside ? 1 : 0, nullptr, 0, 0, 0, items.data(), total );

    printf( "%d item(s) in (%.3f, %.3f)-(%.3f, %.3f) [%s]\n", total, aX0, aY0, aX1, aY1,
            aInside ? "inside" : "touch" );

    for( int32_t i = 0; i < total; ++i )
        printItem( b, items[(size_t) i] );

    if( b != root )
        kp_board_free( b );

    kp_board_free( root );
    return 0;
}


struct Raster
{
    int                  w, h;
    double               x0, y0, scale; // world -> pixel
    bool                 back;
    double               mirrorX;       // world x mirror axis for bottom view
    std::vector<float>   color;
    std::vector<uint8_t> stencil;

    void toPx( double x, double y, double& px, double& py ) const
    {
        if( back )
            x = mirrorX - x;

        px = ( x - x0 ) * scale;
        py = ( y - y0 ) * scale;
    }

    void fill( const float* V, const uint32_t* I, uint32_t start, uint32_t count, uint8_t ref, float r,
               float g, float bl, float a )
    {
        for( uint32_t t = start; t + 2 < start + count + 0; t += 3 )
        {
            double ax, ay, bx, by, cx, cy;
            toPx( V[I[t] * 2], V[I[t] * 2 + 1], ax, ay );
            toPx( V[I[t + 1] * 2], V[I[t + 1] * 2 + 1], bx, by );
            toPx( V[I[t + 2] * 2], V[I[t + 2] * 2 + 1], cx, cy );

            double area = ( bx - ax ) * ( cy - ay ) - ( by - ay ) * ( cx - ax );

            if( std::fabs( area ) < 1e-12 )
                continue;

            int minx = std::max( 0, (int) std::floor( std::min( { ax, bx, cx } ) ) );
            int maxx = std::min( w - 1, (int) std::ceil( std::max( { ax, bx, cx } ) ) );
            int miny = std::max( 0, (int) std::floor( std::min( { ay, by, cy } ) ) );
            int maxy = std::min( h - 1, (int) std::ceil( std::max( { ay, by, cy } ) ) );

            for( int y = miny; y <= maxy; ++y )
            {
                double py = y + 0.5;

                for( int x = minx; x <= maxx; ++x )
                {
                    double px = x + 0.5;
                    double w0 = ( bx - ax ) * ( py - ay ) - ( by - ay ) * ( px - ax );
                    double w1 = ( cx - bx ) * ( py - by ) - ( cy - by ) * ( px - bx );
                    double w2 = ( ax - cx ) * ( py - cy ) - ( ay - cy ) * ( px - cx );

                    bool inside = area > 0 ? ( w0 >= 0 && w1 >= 0 && w2 >= 0 )
                                           : ( w0 <= 0 && w1 <= 0 && w2 <= 0 );

                    if( !inside )
                        continue;

                    size_t p = (size_t) y * w + x;

                    if( stencil[p] == ref )
                        continue;

                    stencil[p] = ref;
                    float* c = &color[p * 3];
                    c[0] = r * a + c[0] * ( 1 - a );
                    c[1] = g * a + c[1] * ( 1 - a );
                    c[2] = bl * a + c[2] * ( 1 - a );
                }
            }
        }
    }
};


/// The parts of every draw group: they cover its triangles in order, their boxes hold them, and the triangles
/// of the items, body and round ends, are the same as those of the groups.
static int cmdPartCheck( const char* aPath )
{
    kp_board* b = load( aPath );

    if( !b )
        return 1;

    size_t          nv = 0, ni = 0;
    const float*    V = kp_board_vertices( b, &nv );
    const uint32_t* I = kp_board_indices( b, &ni );
    size_t          bad = 0, partCount = 0, fine = 0;

    auto area = [&]( size_t aFrom, size_t aCount )
    {
        double sum = 0;

        for( size_t k = aFrom; k + 2 < aFrom + aCount && k + 2 < ni; k += 3 )
        {
            const float *p = V + 2 * size_t( I[k] ), *q = V + 2 * size_t( I[k + 1] ), *r = V + 2 * size_t( I[k + 2] );
            sum += std::fabs( double( q[0] - p[0] ) * ( r[1] - p[1] ) - double( q[1] - p[1] ) * ( r[0] - p[0] ) ) / 2;
        }

        return sum;
    };

    for( size_t k = 0; k < ni; ++k )
        bad += I[k] >= nv / 2;

    if( bad )
    {
        printf( "%zu indices point nowhere\n", bad );
        kp_board_free( b );
        return 1;
    }

    double groupArea = 0, itemArea = 0;

    for( int i = 0; i < kp_board_group_count( b ); ++i )
    {
        kp_group g;
        kp_board_group( b, i, &g );
        std::vector<kp_mesh_part> list( (size_t) kp_board_group_parts( b, i, nullptr, 0 ) );
        kp_board_group_parts( b, i, list.data(), (int32_t) list.size() );
        uint32_t at = g.index_start;
        bool     round = false;

        for( const kp_mesh_part& p : list )
        {
            bad += p.index_start != at || p.index_count == 0 || p.index_count % 3 != 0;
            bad += round && p.detail == 0; // the round ends come last
            round = round || p.detail > 0;
            fine += p.detail > 0 ? p.index_count / 3 : 0;
            at += p.index_count;

            for( uint32_t k = p.index_start; k < at; ++k )
            {
                const float *v = V + 2 * size_t( I[k] );
                bad += v[0] < p.x0 || v[0] > p.x1 || v[1] < p.y0 || v[1] > p.y1;
            }
        }

        bad += at != g.index_start + g.index_count;
        partCount += list.size();

        if( g.kind == KP_KIND_TRACK || g.kind == KP_KIND_TEXT || g.kind == KP_KIND_PAD )
            groupArea += area( g.index_start, g.index_count );
    }

    kp_stats s;
    kp_board_stats( b, &s );

    for( const auto& [type, count] : { std::pair<int, int>( KP_ITEM_TRACK, s.tracks ), { KP_ITEM_ARC, s.arcs },
                                       { KP_ITEM_TEXT, kp_board_drawing_count( b, KP_ITEM_TEXT ) }, { KP_ITEM_PAD, s.pads } } )
    {
        for( int k = 0; k < count; ++k )
        {
            kp_item item = {};
            item.type = type;
            item.index = k;
            std::vector<kp_range> ranges( (size_t) kp_board_item_ranges( b, &item, 0, nullptr, 0 ) );
            kp_board_item_ranges( b, &item, 0, ranges.data(), (int32_t) ranges.size() );

            for( const kp_range& r : ranges )
                itemArea += area( r.index_start, r.index_count );
        }
    }

    bad += std::fabs( itemArea - groupArea ) > 1e-6 * groupArea;
    printf( "groups=%d parts=%zu triangles=%zu round=%zu items=%.4f groups=%.4f mm2 bad=%zu\n", kp_board_group_count( b ), partCount,
            ni / 3, fine, itemArea, groupArea, bad );
    kp_board_free( b );
    return bad ? 1 : 0;
}


static int cmdRender( int argc, char** argv )
{
    const char* path = argv[0];
    const char* outPath = argv[1];
    int         width = 1600;
    bool        back = false, haveView = false, havePick = false, wholeNet = false, labels = true;
    bool        ratsnest = true, parts = false;
    double      vx0 = 0, vy0 = 0, vx1 = 0, vy1 = 0, pickX = 0, pickY = 0;

    for( int i = 2; i < argc; ++i )
    {
        std::string a = argv[i];

        if( a == "--back" )
            back = true;
        else if( a == "--net" )
            wholeNet = true;
        else if( a == "--no-labels" )
            labels = false;
        else if( a == "--no-ratsnest" )
            ratsnest = false;
        else if( a == "--parts" )
            parts = true;
        else if( a == "--sheet" && i + 1 < argc )
            g_sheet = atoi( argv[++i] );
        else if( a == "--view" && i + 4 < argc )
        {
            haveView = true;
            vx0 = atof( argv[++i] );
            vy0 = atof( argv[++i] );
            vx1 = atof( argv[++i] );
            vy1 = atof( argv[++i] );
        }
        else if( a == "--pick" && i + 2 < argc )
        {
            havePick = true;
            pickX = atof( argv[++i] );
            pickY = atof( argv[++i] );
        }
        else
            width = atoi( argv[i] );
    }

    kp_board* b = g_board ? g_board : load( path );

    if( !b )
        return 1;

    double bx0, by0, bx1, by1;
    kp_board_bounds( b, &bx0, &by0, &bx1, &by1 );
    double x0 = bx0, y0 = by0, x1 = bx1, y1 = by1;

    if( haveView )
    {
        x0 = std::min( vx0, vx1 );
        x1 = std::max( vx0, vx1 );
        y0 = std::min( vy0, vy1 );
        y1 = std::max( vy0, vy1 );
    }
    else
    {
        double mw = ( x1 - x0 ) * 0.03 + 0.5, mh = ( y1 - y0 ) * 0.03 + 0.5;
        x0 -= mw;
        x1 += mw;
        y0 -= mh;
        y1 += mh;
    }

    const int SS = 2;
    int       W = width;
    int       H = std::max( 16, (int) std::lround( width * ( y1 - y0 ) / ( x1 - x0 ) ) );

    Raster R;
    R.w = W * SS;
    R.h = H * SS;
    R.scale = R.w / ( x1 - x0 );
    R.back = back;
    R.mirrorX = x0 + x1; // mirror the view window onto itself
    R.x0 = x0;
    R.y0 = y0;
    R.color.resize( (size_t) R.w * R.h * 3 );
    R.stencil.assign( (size_t) R.w * R.h, 0 );

    float bg[4];
    kp_board_background( b, bg );

    for( size_t i = 0; i < (size_t) R.w * R.h; ++i )
    {
        R.color[i * 3 + 0] = bg[0];
        R.color[i * 3 + 1] = bg[1];
        R.color[i * 3 + 2] = bg[2];
    }

    double zoom = W / ( x1 - x0 ); // output pixels per mm (what the app calls zoom)

    size_t          nv = 0, ni = 0;
    const float*    V = kp_board_vertices( b, &nv );
    const uint32_t* I = kp_board_indices( b, &ni );

    int                       nslots = kp_board_slot_count( b );
    std::vector<kp_slot_info> slots( (size_t) nslots );

    for( int i = 0; i < nslots; ++i )
        kp_board_slot_info( b, i, &slots[(size_t) i] );

    int                   ng = kp_board_group_count( b );
    std::vector<kp_group> groups( (size_t) ng );
    std::map<uint32_t, int> groupAt; // by its first index

    for( int i = 0; i < ng; ++i )
    {
        kp_board_group( b, i, &groups[(size_t) i] );

        if( groups[(size_t) i].index_count )
            groupAt[groups[(size_t) i].index_start] = i;
    }

    auto sortKey = [&]( int slot )
    { return back ? slots[(size_t) slot].sort_back : slots[(size_t) slot].sort_front; };

    std::stable_sort( groups.begin(), groups.end(),
                      [&]( const kp_group& a, const kp_group& c ) { return sortKey( a.slot ) < sortKey( c.slot ); } );

    auto slotShown = [&]( int slot ) -> bool
    {
        const kp_slot_info& s = slots[(size_t) slot];

        if( s.view_side != 0 && s.view_side != ( back ? -1 : 1 ) )
            return false;

        return true;
    };

    int    drawnGroups = 0;
    size_t drawnTriangles = 0, drawCalls = 0;
    std::map<int, size_t> drawnOfKind;

    for( const kp_group& g : groups )
    {
        bool isLabel = g.kind >= KP_KIND_LABEL0 && g.kind <= KP_KIND_LABEL4;

        if( !slotShown( g.slot ) || zoom < g.min_zoom || ( isLabel && !labels ) )
            continue;

        ++drawnGroups;

        // like the apps: only the parts in view, and no round ends that are smaller than half a pixel
        std::vector<uint32_t> runs { g.index_start, g.index_count };

        if( parts )
        {
            const int at = groupAt[g.index_start];
            runs.assign( 2 * (size_t) kp_board_group_runs( b, at, x0, y0, x1, y1, zoom, nullptr, 0 ), 0 );
            kp_board_group_runs( b, at, x0, y0, x1, y1, zoom, runs.data(), (int32_t) ( runs.size() / 2 ) );
        }

        for( size_t k = 0; k + 1 < runs.size(); k += 2 )
        {
            R.fill( V, I, runs[k], runs[k + 1], (uint8_t) ( g.slot % 255 + 1 ), g.r, g.g, g.b, g.a );
            drawnTriangles += runs[k + 1] / 3;
            drawnOfKind[g.kind] += runs[k + 1] / 3;
            ++drawCalls;
        }
    }

    if( parts )
    {
        printf( "triangles %zu of %zu in %zu draw calls, by kind:", drawnTriangles, ni / 3, drawCalls );

        for( const auto& [kind, count] : drawnOfKind )
            printf( " %d: %zu", kind, count );

        printf( "\n" );
    }

    if( ratsnest )
    {
        size_t       nf = 0;
        const float* aw = kp_board_airwires( b, &nf );
        double       hw = 1.0 * SS / R.scale; // ~1 output pixel wide, in mm

        for( size_t k = 0; k + 3 < nf; k += 4 )
        {
            double ax = aw[k], ay = aw[k + 1], bx = aw[k + 2], by = aw[k + 3];
            double dx = bx - ax, dy = by - ay, len = std::hypot( dx, dy );

            if( len <= 0 )
                continue;

            double nx = -dy / len * hw, ny = dx / len * hw;
            float  quad[8] = { (float) ( ax + nx ), (float) ( ay + ny ), (float) ( ax - nx ), (float) ( ay - ny ),
                               (float) ( bx - nx ), (float) ( by - ny ), (float) ( bx + nx ), (float) ( by + ny ) };
            uint32_t idx[6] = { 0, 1, 2, 0, 2, 3 };
            R.fill( quad, idx, 0, 6, 254, 0.0f, 248 / 255.0f, 1.0f, 0.75f );
        }
    }

    if( havePick )
    {
        kp_item items[8];
        int     n = kp_board_pick( b, pickX, pickY, 0.2, nullptr, 0, 0, back, items, 8 );

        if( n > 0 )
        {
            printf( "selected: %s\n", kp_board_item_info( b, &items[0] ) );

            // dim everything (and reset the stencil, like the full-screen quad in the app)
            for( size_t i = 0; i < (size_t) R.w * R.h; ++i )
            {
                R.color[i * 3 + 0] = R.color[i * 3 + 0] * 0.35f;
                R.color[i * 3 + 1] = R.color[i * 3 + 1] * 0.35f + ( 16 / 255.0f ) * 0.65f;
                R.color[i * 3 + 2] = R.color[i * 3 + 2] * 0.35f + ( 35 / 255.0f ) * 0.65f;
                R.stencil[i] = 0;
            }

            int                   total = kp_board_item_ranges( b, &items[0], wholeNet, nullptr, 0 );
            std::vector<kp_range> ranges( (size_t) total );
            kp_board_item_ranges( b, &items[0], wholeNet, ranges.data(), total );

            std::stable_sort( ranges.begin(), ranges.end(),
                              [&]( const kp_range& a, const kp_range& c ) { return sortKey( a.slot ) < sortKey( c.slot ); } );

            for( const kp_range& r : ranges )
            {
                const kp_slot_info& s = slots[(size_t) r.slot];
                float               mix = 0.45f;
                R.fill( V, I, r.index_start, r.index_count, (uint8_t) ( r.slot % 255 + 1 ),
                        s.r + ( 1 - s.r ) * mix, s.g + ( 1 - s.g ) * mix, s.b + ( 1 - s.b ) * mix,
                        std::max( s.a, 0.85f ) );
            }

            printf( "highlight: %d range(s)%s\n", total, wholeNet ? " (whole net)" : "" );
        }
        else
        {
            printf( "nothing at (%.3f, %.3f)\n", pickX, pickY );
        }
    }

    std::vector<uint8_t> img( (size_t) W * H * 3 );

    for( int y = 0; y < H; ++y )
    {
        for( int x = 0; x < W; ++x )
        {
            for( int ch = 0; ch < 3; ++ch )
            {
                float sum = 0;

                for( int sy = 0; sy < SS; ++sy )
                    for( int sx = 0; sx < SS; ++sx )
                        sum += R.color[( (size_t) ( y * SS + sy ) * R.w + ( x * SS + sx ) ) * 3 + ch];

                img[( (size_t) y * W + x ) * 3 + ch] =
                        (uint8_t) std::clamp( (int) std::lround( sum / ( SS * SS ) * 255 ), 0, 255 );
            }
        }
    }

    int ok = stbi_write_png( outPath, W, H, 3, img.data(), W * 3 );
    printf( "%s: %dx%d (zoom %.1f px/mm), %d/%d groups, %zu triangles -> %s\n", path, W, H, zoom, drawnGroups,
            ng, ni / 3, ok ? outPath : "WRITE FAILED" );
    kp_board_free( b );
    return ok ? 0 : 1;
}


static int cmdCheck( int argc, char** argv )
{
    int failed = 0;

    for( int i = 0; i < argc; ++i )
    {
        kp_board* b = load( argv[i] );

        if( !b )
        {
            ++failed;
            continue;
        }

        kp_stats s;
        kp_board_stats( b, &s );

        // exercise picking and highlighting at a few points
        double x0, y0, x1, y1;
        kp_board_bounds( b, &x0, &y0, &x1, &y1 );
        int picks = 0, ranges = 0;

        for( int k = 0; k < 25; ++k )
        {
            double  px = x0 + ( x1 - x0 ) * ( ( k % 5 ) + 0.5 ) / 5;
            double  py = y0 + ( y1 - y0 ) * ( ( k / 5 ) + 0.5 ) / 5;
            kp_item it[4];
            int     n = kp_board_pick( b, px, py, 0.5, nullptr, 0, 0, k & 1, it, 4 );
            picks += n;

            for( int j = 0; j < n; ++j )
            {
                (void) kp_board_item_info( b, &it[j] );
                ranges += kp_board_item_ranges( b, &it[j], 0, nullptr, 0 );

                if( it[j].net > 0 )
                {
                    ranges += kp_board_item_ranges( b, &it[j], 1, nullptr, 0 );
                    (void) kp_board_net_info( b, it[j].net );
                }
            }
        }

        printf( "OK  v%-8d fp=%-5d pads=%-6d trk=%-6d via=%-5d zone=%-3d tri=%-8lld picks=%-3d unc=%-4d warn=%d  %.0f+%.0f+%.0f ms  %s\n",
                s.file_version, s.footprints, s.pads, s.tracks + s.arcs, s.vias, s.zones,
                (long long) s.triangle_count, picks, s.unconnected, s.warning_count, s.parse_ms, s.mesh_ms,
                s.conn_ms, argv[i] );
        (void) ranges;
        kp_board_free( b );
    }

    printf( "%d/%d loaded\n", argc - failed, argc );
    return failed ? 1 : 0;
}


static int findFootprint( const kp_board* b, const char* ref )
{
    for( int i = 0; i < kp_board_footprint_count( b ); ++i )
    {
        if( !strcmp( kp_board_footprint_ref( b, i ), ref ) )
            return i;
    }

    return -1;
}


/// Board items from "fp:R1,track:3,via:0,..." (kinds fp, track, arc, via, zone, shape, text; a
/// footprint by reference or "fp#N") or "rect:x0:y0:x1:y1:in|touch" (kp_board_pick_rect).
static bool parseItems( const kp_board* b, const std::string& aSpec, std::vector<kp_item>& aOut )
{
    aOut.clear();

    if( aSpec.rfind( "since:", 0 ) == 0 )
    {
        int                  first = atoi( aSpec.c_str() + 6 );
        std::vector<kp_item> hits( 100000 );
        int                  n = kp_board_items_since( b, first, hits.data(), (int32_t) hits.size() );
        aOut.assign( hits.begin(), hits.begin() + n );
        return n > 0;
    }

    if( aSpec.rfind( "rect:", 0 ) == 0 )
    {
        double x0, y0, x1, y1;
        char   mode[16] = {};

        if( sscanf( aSpec.c_str() + 5, "%lf:%lf:%lf:%lf:%15s", &x0, &y0, &x1, &y1, mode ) != 5 )
            return false;

        std::vector<kp_item> hits( 100000 );
        int n = kp_board_pick_rect( b, x0, y0, x1, y1, !strcmp( mode, "in" ), nullptr, 0, 0, 0, hits.data(),
                                    (int32_t) hits.size() );
        aOut.assign( hits.begin(), hits.begin() + n );
        return true;
    }

    size_t pos = 0;

    while( pos <= aSpec.size() )
    {
        size_t      comma = aSpec.find( ',', pos );
        std::string one = aSpec.substr( pos, comma == std::string::npos ? std::string::npos : comma - pos );
        size_t      colon = one.find_first_of( ":#" );

        if( colon == std::string::npos )
            return false;

        std::string kind = one.substr( 0, colon ), arg = one.substr( colon + 1 );
        kp_item     it { KP_ITEM_NONE, atoi( arg.c_str() ), -1, 0, -1 };

        if( kind == "fp" )
        {
            it.type = KP_ITEM_FOOTPRINT;
            it.index = one[colon] == '#' ? atoi( arg.c_str() ) : findFootprint( b, arg.c_str() );
            it.footprint = it.index;
        }
        else if( kind == "track" )
            it.type = KP_ITEM_TRACK;
        else if( kind == "arc" )
            it.type = KP_ITEM_ARC;
        else if( kind == "via" )
            it.type = KP_ITEM_VIA;
        else if( kind == "zone" )
            it.type = KP_ITEM_ZONE;
        else if( kind == "shape" )
            it.type = KP_ITEM_SHAPE;
        else if( kind == "text" )
            it.type = KP_ITEM_TEXT;
        else
            return false;

        aOut.push_back( it );

        if( comma == std::string::npos )
            break;

        pos = comma + 1;
    }

    return true;
}


/// Board layer index of a layer name, -1 if there is none.
static int layerByName( const kp_board* b, const char* aName )
{
    for( int32_t k = 0; k < kp_board_slot_count( b ); ++k )
    {
        if( !strcmp( kp_board_slot_name( b, k ), aName ) && kp_board_slot_layer( b, k ) >= 0 )
            return kp_board_slot_layer( b, k );
    }

    return -1;
}


/// The KEY=VALUE arguments of a text or shape at argv[i]; false on a key or layer it does not know.
/// "\\n" in a text is a new line.
static bool drawingKeys( const kp_board* b, int argc, char** argv, int& i, kp_text_props& aText, std::string& aString,
                         kp_shape_props& aShape )
{
    for( ; i < argc && strchr( argv[i], '=' ); ++i )
    {
        const char* eq = strchr( argv[i], '=' );
        std::string key( argv[i], eq - argv[i] ), value = eq + 1;
        const double num = atof( value.c_str() );

        if( key == "text" )
        {
            for( size_t p; ( p = value.find( "\\n" ) ) != std::string::npos; )
                value.replace( p, 2, "\n" );

            aString = value;
        }
        else if( key == "layer" )
        {
            aText.layer = aShape.layer = layerByName( b, value.c_str() );

            if( aText.layer < 0 )
                return false;
        }
        else if( key == "w" ) aText.width = num;
        else if( key == "h" ) aText.height = num;
        else if( key == "th" ) aText.thickness = num;
        else if( key == "angle" ) aText.angle = num;
        else if( key == "ha" ) aText.h_align = (int32_t) num;
        else if( key == "va" ) aText.v_align = (int32_t) num;
        else if( key == "bold" ) aText.bold = (int32_t) num;
        else if( key == "italic" ) aText.italic = (int32_t) num;
        else if( key == "mirror" ) aText.mirrored = (int32_t) num;
        else if( key == "knockout" ) aText.knockout = (int32_t) num;
        else if( key == "visible" ) aText.visible = (int32_t) num;
        else if( key == "width" ) aShape.width = num;
        else if( key == "fill" ) aShape.filled = (int32_t) num;
        else return false;
    }

    aText.text = aString.c_str();
    return true;
}


/// The addtext, settext, addshape and setshape operations of "kpcli edit".
static bool drawingOp( kp_doc* doc, const kp_board* b, const std::string& aOp, int argc, char** argv, int& i, char* err,
                       size_t aErrSize )
{
    kp_text_props  text {};
    kp_shape_props shape {};
    std::string    string;

    if( aOp == "addtext" && i + 1 < argc )
    {
        const double x = atof( argv[i] ), y = atof( argv[i + 1] );
        text.width = text.height = 1.0;
        text.mirrored = -1;
        text.visible = 1;
        text.layer = -1;
        i += 2;
        return drawingKeys( b, argc, argv, i, text, string, shape )
               && kp_edit_add_text( doc, b, x, y, &text, err, aErrSize );
    }

    if( aOp == "settext" || aOp == "setshape" )
    {
        const bool isText = aOp == "settext";
        kp_item    item { isText ? KP_ITEM_TEXT : KP_ITEM_SHAPE, atoi( argv[i++] ), -1, 0, -1 };

        if( !( isText ? kp_doc_text_props( doc, b, &item, &text ) : kp_doc_shape_props( doc, b, &item, &shape ) ) )
        {
            snprintf( err, aErrSize, "no properties" );
            return false;
        }

        if( isText )
            string = text.text;

        if( !drawingKeys( b, argc, argv, i, text, string, shape ) )
            return false;

        return isText ? kp_edit_set_text( doc, b, &item, &text, err, aErrSize ) != 0
                      : kp_edit_set_shape( doc, b, &item, &shape, err, aErrSize ) != 0;
    }

    if( aOp == "addshape" && i + 1 < argc )
    {
        static const char* kinds[] = { "line", "rect", "circle", "arc", "poly" };
        const std::string  kind = argv[i];
        const int          n = atoi( argv[i + 1] );
        std::vector<double> xy;
        shape.kind = -1;
        shape.layer = -1;

        for( int k = 0; k < 5; ++k )
        {
            if( kind == kinds[k] )
                shape.kind = k;
        }

        for( i += 2; (int) xy.size() < 2 * n && i < argc; ++i )
            xy.push_back( atof( argv[i] ) );

        return (int) xy.size() == 2 * n && drawingKeys( b, argc, argv, i, text, string, shape )
               && kp_edit_add_shape( doc, b, xy.data(), n, &shape, err, aErrSize );
    }

    return false;
}


/// kpcli drawings <board>: the editable properties of every text and graphic shape, one JSON line each.
static int cmdDrawings( char** argv )
{
    std::string data;
    char        err[512] = { 0 };

    if( !readFile( argv[0], data ) )
        return 1;

    kp_doc*   doc = kp_doc_create( data.data(), data.size(), err, sizeof( err ) );
    kp_board* b = doc ? kp_board_load_doc( doc, err, sizeof( err ) ) : nullptr;

    if( !b )
    {
        fprintf( stderr, "%s\n", err );
        kp_doc_free( doc );
        return 1;
    }

    auto layerName = [&]( int32_t aLayer )
    {
        const int32_t slot = kp_board_layer_slot( b, aLayer );
        return slot < 0 ? "?" : kp_board_slot_name( b, slot );
    };

    auto quoted = []( const char* s )
    {
        std::string out = "\"";

        for( ; *s; ++s )
        {
            char hex[8];

            if( *s == '"' || *s == '\\' )
                out += std::string( "\\" ) + *s;
            else if( (unsigned char) *s < 0x20 )
            {
                snprintf( hex, sizeof( hex ), "\\u%04x", *s );
                out += hex;
            }
            else
                out += *s;
        }

        return out + "\"";
    };

    for( int32_t i = 0; i < kp_board_drawing_count( b, KP_ITEM_TEXT ); ++i )
    {
        kp_item       item { KP_ITEM_TEXT, i, -1, 0, -1 };
        kp_text_props p;

        if( kp_doc_text_props( doc, b, &item, &p ) )
        {
            printf( "{\"kind\": \"text\", \"index\": %d, \"role\": %d, \"text\": %s, \"layer\": %s, \"w\": %.6f, "
                    "\"h\": %.6f, \"th\": %.6f, \"angle\": %.6f, \"ha\": %d, \"va\": %d, \"bold\": %d, \"italic\": %d, "
                    "\"mirror\": %d, \"knockout\": %d, \"visible\": %d}\n",
                    i, p.role, quoted( p.text ).c_str(), quoted( layerName( p.layer ) ).c_str(), p.width, p.height,
                    p.thickness, p.angle, p.h_align, p.v_align, p.bold, p.italic, p.mirrored, p.knockout, p.visible );
        }
    }

    for( int32_t i = 0; i < kp_board_drawing_count( b, KP_ITEM_SHAPE ); ++i )
    {
        kp_item        item { KP_ITEM_SHAPE, i, -1, 0, -1 };
        kp_shape_props p;

        if( kp_doc_shape_props( doc, b, &item, &p ) )
        {
            printf( "{\"kind\": \"shape\", \"index\": %d, \"shape\": %d, \"layer\": %s, \"width\": %.6f, \"fill\": %d}\n",
                    i, p.kind, quoted( layerName( p.layer ) ).c_str(), p.width, p.filled );
        }
    }

    kp_board_free( b );
    kp_doc_free( doc );
    return 0;
}


static int cmdCopy( int argc, char** argv )
{
    if( argc < 5 )
    {
        fprintf( stderr, "usage: kpcli copy <board> <spec> <x> <y> <out.txt>\n" );
        return 2;
    }

    const char* inPath = argv[0];
    const char* spec = argv[1];
    double      x = atof( argv[2] );
    double      y = atof( argv[3] );
    const char* outPath = argv[4];

    std::string data;

    if( !readFile( inPath, data ) )
    {
        fprintf( stderr, "cannot read %s\n", inPath );
        return 1;
    }

    char    err[512] = { 0 };
    kp_doc* doc = kp_doc_create( data.data(), data.size(), err, sizeof( err ) );

    if( !doc )
    {
        fprintf( stderr, "%s\n", err );
        return 1;
    }

    kp_board* b = kp_board_load_doc( doc, err, sizeof( err ) );

    if( !b )
    {
        fprintf( stderr, "%s\n", err );
        kp_doc_free( doc );
        return 1;
    }

    std::vector<kp_item> sel;

    if( !parseItems( b, spec, sel ) || sel.empty() )
    {
        fprintf( stderr, "no items matched %s\n", spec );
        kp_board_free( b );
        kp_doc_free( doc );
        return 1;
    }

    size_t      len = 0;
    const char* clip = kp_doc_copy( doc, b, sel.data(), (int32_t) sel.size(), x, y, &len );

    if( !clip || len == 0 )
    {
        fprintf( stderr, "copy failed\n" );
        kp_board_free( b );
        kp_doc_free( doc );
        return 1;
    }

    std::ofstream out( outPath, std::ios::binary );

    if( !out )
    {
        fprintf( stderr, "cannot write %s\n", outPath );
        kp_board_free( b );
        kp_doc_free( doc );
        return 1;
    }

    out.write( clip, (std::streamsize) len );
    out.close();
    printf( "copied %zu items (%zu bytes, kind=%d) to %s\n", sel.size(), len, kp_clipboard_kind( clip, len ), outPath );

    kp_board_free( b );
    kp_doc_free( doc );
    return 0;
}


/// "paper=A3;portrait=1;title=...;date=...;rev=...;company=...;c1=..." or "paper=User;size=300x200"
/// as the values of kp_edit_set_page.
struct PageSpec
{
    std::vector<std::string> values = std::vector<std::string>( KP_PAGE_TEXT_COUNT );
    const char*              texts[KP_PAGE_TEXT_COUNT] = {};
    double                   width = 0, height = 0;

    PageSpec( const kp_board* aBoard, std::string aSpec )
    {
        // "@file": UTF-8 whatever the command line of the system can carry
        if( std::string text; !aSpec.empty() && aSpec[0] == '@' && readFile( aSpec.c_str() + 1, text ) )
            aSpec = text;

        static const char* const NAMES[] = { "paper", "title", "date", "rev", "company" };
        kp_board_page_size( aBoard, &width, &height );
        int portrait = height > width;

        for( size_t s = 0; s < aSpec.size(); )
        {
            const size_t      e = std::min( aSpec.find( ';', s ), aSpec.size() ), eq = aSpec.find( '=', s );
            const std::string name = aSpec.substr( s, eq - s );
            const std::string value = eq < e ? aSpec.substr( eq + 1, e - eq - 1 ) : std::string();
            int               text = name.size() == 2 && name[0] == 'c' ? KP_PAGE_COMMENT1 + name[1] - '1' : -1;

            for( int k = 0; k < 5; ++k )
                text = name == NAMES[k] ? k : text;

            if( name == "portrait" )
                portrait = atoi( value.c_str() );
            else if( name == "size" )
                sscanf( value.c_str(), "%lfx%lf", &width, &height );
            else if( text >= 0 && text < KP_PAGE_TEXT_COUNT )
            {
                values[(size_t) text] = value;
                texts[text] = values[(size_t) text].c_str();
            }

            s = e + 1;
        }

        const char* paper = texts[KP_PAGE_PAPER] ? texts[KP_PAGE_PAPER] : kp_board_page_text( aBoard, KP_PAGE_PAPER );

        if( strcmp( paper, "User" ) && kp_paper_size( paper, &width, &height ) && portrait )
            std::swap( width, height );
    }
};


static int cmdEdit( int argc, char** argv )
{
    const char* inPath = argv[0];
    const char* outPath = argv[1];
    std::string data;

    if( !readFile( inPath, data ) )
    {
        fprintf( stderr, "cannot read %s\n", inPath );
        return 1;
    }

    char    err[512] = { 0 };
    kp_doc* doc = kp_doc_create( data.data(), data.size(), err, sizeof( err ) );

    if( !doc )
    {
        fprintf( stderr, "%s\n", err );
        return 1;
    }

    kp_board* b = kp_board_load_doc( doc, err, sizeof( err ) );

    if( !b )
    {
        fprintf( stderr, "%s\n", err );
        return 1;
    }

    kp_stats s0;
    kp_board_stats( b, &s0 );
    int             failures = 0;
    kp_tune_options tune = {};

    for( int i = 2; i < argc; )
    {
        std::string op = argv[i++];
        int         ok = 0;
        err[0] = 0;

        if( op == "move" && i + 2 < argc + 0 )
        {
            int fp = findFootprint( b, argv[i] );
            ok = kp_edit_move_footprint( doc, b, fp, atof( argv[i + 1] ), atof( argv[i + 2] ), err, sizeof( err ) );
            printf( "move %s %s %s: %s %s\n", argv[i], argv[i + 1], argv[i + 2], ok ? "ok" : "FAILED", err );
            i += 3;
        }
        else if( op == "rotate" && i + 1 < argc + 0 )
        {
            int fp = findFootprint( b, argv[i] );
            ok = kp_edit_rotate_footprint( doc, b, fp, atof( argv[i + 1] ), err, sizeof( err ) );
            printf( "rotate %s %s: %s %s\n", argv[i], argv[i + 1], ok ? "ok" : "FAILED", err );
            i += 2;
        }
        else if( op == "delete" && i < argc )
        {
            kp_item it { 5, findFootprint( b, argv[i] ), -1, 0, -1 };
            it.footprint = it.index;
            ok = kp_edit_delete( doc, b, &it, err, sizeof( err ) );
            printf( "delete %s: %s %s\n", argv[i], ok ? "ok" : "FAILED", err );
            i += 1;
        }
        else if( op == "field" && i + 2 < argc + 0 )
        {
            int fp = findFootprint( b, argv[i] );
            ok = kp_edit_set_field( doc, b, fp, argv[i + 1], argv[i + 2], err, sizeof( err ) );
            printf( "field %s %s=%s: %s %s\n", argv[i], argv[i + 1], argv[i + 2], ok ? "ok" : "FAILED", err );
            i += 3;
        }
        else if( op == "width" && i + 1 < argc + 0 )
        {
            kp_item it { 3, atoi( argv[i] ), -1, 0, -1 };
            ok = kp_edit_set_track_width( doc, b, &it, atof( argv[i + 1] ), err, sizeof( err ) );
            printf( "width #%s %s: %s %s\n", argv[i], argv[i + 1], ok ? "ok" : "FAILED", err );
            i += 2;
        }
        else if( op == "tuneopt" && i + 4 < argc + 0 )
        {
            // tuneopt MIN MAX SPACING PERCENT SIDE (for the tune ops that follow)
            tune = { 0, atof( argv[i] ), atof( argv[i + 1] ), atof( argv[i + 2] ), atoi( argv[i + 3] ), atoi( argv[i + 4] ) };
            ok = 1;
            i += 5;
        }
        else if( ( ( op == "tune" || op == "tuneskew" || op == "tunepair" ) && i + 1 < argc + 0 )
                 || ( op == "untune" && i < argc ) )
        {
            // tune ITEM LENGTH | +MORE: meanders on the line of a track (ITEM = its index, or a and the
            // index of an arc of a pattern); untune ITEM: the plain line again
            // tuneskew ITEM DIFFERENCE: the shorter track of a pair, to the other one's length + DIFFERENCE
            // tunepair ITEM LENGTH | +MORE: both tracks of a pair together
            const bool  arc = argv[i][0] == 'a';
            const char* what = argv[i];
            std::string pro, dru, path = inPath;
            auto        t0 = std::chrono::steady_clock::now();

            if( path.size() > 10 && path.compare( path.size() - 10, 10, ".kicad_pcb" ) == 0 )
            {
                readFile( ( path.substr( 0, path.size() - 10 ) + ".kicad_pro" ).c_str(), pro );
                readFile( ( path.substr( 0, path.size() - 10 ) + ".kicad_dru" ).c_str(), dru );
            }

            kp_tuner* t = kp_tuner_create( b, arc ? KP_ITEM_ARC : KP_ITEM_TRACK, atoi( argv[i] + ( arc ? 1 : 0 ) ),
                                           op == "tuneskew" ? KP_TUNE_SKEW : op == "tunepair" ? KP_TUNE_PAIR : KP_TUNE_SINGLE,
                                           pro.data(), pro.size(), dru.data(), dru.size(), err, sizeof( err ) );
            kp_tune_info info = {};

            if( t )
            {
                auto            t1 = std::chrono::steady_clock::now();
                kp_tune_options o;
                kp_tuner_defaults( t, &o );

                if( tune.spacing > 0 )
                    o = tune;

                if( op != "untune" )
                {
                    kp_tuner_plan( t, &o, &info ); // for the lengths as they are

                    if( !strcmp( argv[i + 1], "rule" ) ) // the length the .kicad_dru asks for
                        ;
                    else if( op == "tuneskew" )
                        o.target = info.partner_now + atof( argv[i + 1] );
                    else if( argv[i + 1][0] == '+' && op == "tunepair" )
                        o.target = std::max( info.length_now, info.partner_now ) + atof( argv[i + 1] + 1 );
                    else
                        o.target = argv[i + 1][0] == '+' ? info.length_straight + atof( argv[i + 1] + 1 ) : atof( argv[i + 1] );

                    kp_tuner_plan( t, &o, &info );
                }
                else
                {
                    kp_tuner_straighten( t, &info );
                }

                auto   t2 = std::chrono::steady_clock::now();
                size_t points = 0;
                kp_tuner_path( t, 0, &points );
                ok = kp_edit_apply_tune( doc, b, t, err, sizeof( err ) );
                printf( "%s %s net=%s: %.4f -> %.4f mm (straight %.4f, wanted %.4f) reached=%d bumps=%d points=%zu "
                        "[%.0f + %.1f ms] msg='%s'\n",
                        op.c_str(), what, kp_board_net_name( b, info.net ), info.length_now, info.length_new,
                        info.length_straight, o.target, info.reached, info.bumps, points / 2,
                        std::chrono::duration<double, std::milli>( t1 - t0 ).count(),
                        std::chrono::duration<double, std::milli>( t2 - t1 ).count(), kp_tuner_message( t ) );

                if( info.partner > 0 )
                    printf( "pair mode=%d %s: %.4f -> %.4f mm, difference %.4f -> %.4f mm\n", info.mode,
                            kp_board_net_name( b, info.partner ), info.partner_now, info.partner_new,
                            info.length_now - info.partner_now, info.length_new - info.partner_new );

                kp_tuner_free( t );
            }

            printf( "%s %s: %s %s\n", op.c_str(), what, ok ? "ok" : "FAILED", err );
            i += op == "untune" ? 1 : 2;
        }
        else if( op == "del" && i + 1 < argc + 0 )
        {
            // del <track|arc|via|zone|shape|text|pad> <index>
            static const std::pair<const char*, int> kinds[] = {
                { "pad", KP_ITEM_PAD },     { "via", KP_ITEM_VIA },     { "track", KP_ITEM_TRACK },
                { "arc", KP_ITEM_ARC },     { "zone", KP_ITEM_ZONE },   { "shape", KP_ITEM_SHAPE },
                { "text", KP_ITEM_TEXT }
            };
            int type = 0;

            for( const auto& k : kinds )
            {
                if( !strcmp( argv[i], k.first ) )
                    type = k.second;
            }

            kp_item it { type, atoi( argv[i + 1] ), -1, 0, -1 };
            ok = type && kp_edit_delete( doc, b, &it, err, sizeof( err ) );
            printf( "del %s #%s: %s %s\n", argv[i], argv[i + 1], ok ? "ok" : "FAILED", err );
            i += 2;
        }
        else if( op == "via" && i + 2 < argc + 0 )
        {
            ok = kp_edit_set_via( doc, b, atoi( argv[i] ), atof( argv[i + 1] ), atof( argv[i + 2] ), err, sizeof( err ) );
            printf( "via #%s %s/%s: %s %s\n", argv[i], argv[i + 1], argv[i + 2], ok ? "ok" : "FAILED", err );
            i += 3;
        }
        else if( op == "track" && i + 6 < argc + 0 )
        {
            // track X1 Y1 X2 Y2 WIDTH LAYER NET
            int slot = -1;

            for( int k = 0; k < kp_board_slot_count( b ); ++k )
            {
                if( !strcmp( kp_board_slot_name( b, k ), argv[i + 5] ) && kp_board_slot_layer( b, k ) >= 0 )
                    slot = k;
            }

            int net = kp_board_net_find( b, argv[i + 6] );
            ok = kp_edit_add_track( doc, b, atof( argv[i] ), atof( argv[i + 1] ), atof( argv[i + 2] ),
                                    atof( argv[i + 3] ), atof( argv[i + 4] ), slot, net < 0 ? 0 : net, err,
                                    sizeof( err ) );
            printf( "track %s,%s-%s,%s %s %s: %s %s\n", argv[i], argv[i + 1], argv[i + 2], argv[i + 3],
                    argv[i + 5], argv[i + 6], ok ? "ok" : "FAILED", err );
            i += 7;
        }
        else if( op == "startboard" && i + 2 < argc )
        {
            // startboard LAYERS WIDTH HEIGHT (of a board that nothing is on yet)
            const int    count = atoi( argv[i] );
            const double w = atof( argv[i + 1] ), h = atof( argv[i + 2] );
            i += 3;
            ok = kp_edit_start_board( doc, b, count, w, h, err, sizeof( err ) );
            printf( "startboard %d layers %g x %g: %s %s\n", count, w, h, ok ? "ok" : "FAILED", err );
        }
        else if( op == "outline" && i < argc )
        {
            // outline N x0 y0 x1 y1 ... (2 points = rectangle)
            int                 n = atoi( argv[i++] );
            std::vector<double> xy;

            for( int k = 0; k < 2 * n && i < argc; ++k )
                xy.push_back( atof( argv[i++] ) );

            ok = kp_edit_add_outline( doc, b, xy.data(), (int32_t) xy.size() / 2, err, sizeof( err ) );
            printf( "outline %d points: %s %s\n", n, ok ? "ok" : "FAILED", err );
        }
        else if( ( op == "addtext" || op == "settext" || op == "addshape" || op == "setshape" ) && i < argc )
        {
            // addtext X Y KEY=VALUE ... | settext INDEX KEY=VALUE ... | addshape KIND N X0 Y0 ... KEY=VALUE ... |
            // setshape INDEX KEY=VALUE ...
            ok = drawingOp( doc, b, op, argc, argv, i, err, sizeof( err ) );
            printf( "%s: %s %s\n", op.c_str(), ok ? "ok" : "FAILED", err );
        }
        else if( ( op == "place" || op == "placeback" ) && i + 5 < argc + 0 )
        {
            // place [--back] FILE.kicad_mod FPID REF X Y ANGLE [--back]
            // placeback FILE.kicad_mod FPID REF X Y ANGLE
            int32_t back = ( op == "placeback" ) ? 1 : 0;

            if( !strcmp( argv[i], "--back" ) && i + 6 < argc + 0 )
            {
                back = 1;
                ++i;
            }

            const char* file = argv[i];
            const char* fpid = argv[i + 1];
            const char* ref = argv[i + 2];
            const char* sx = argv[i + 3];
            const char* sy = argv[i + 4];
            const char* sang = argv[i + 5];
            i += 6;

            if( i < argc && !strcmp( argv[i], "--back" ) )
            {
                back = 1;
                ++i;
            }

            std::string lib;
            ok = readFile( file, lib )
                 && kp_edit_place_footprint( doc, b, lib.data(), lib.size(), fpid, atof( sx ), atof( sy ),
                                             atof( sang ), back, ref, nullptr, err, sizeof( err ) );
            printf( "%s %s %s at %s,%s %s%s: %s %s\n", op.c_str(), fpid, ref, sx, sy, sang,
                    back && op == "place" ? " --back" : "", ok ? "ok" : "FAILED", err );
        }
        else if( op == "addvia" && i + 4 < argc + 0 )
        {
            // addvia X Y SIZE DRILL NET
            int net = kp_board_net_find( b, argv[i + 4] );
            ok = kp_edit_add_via( doc, b, atof( argv[i] ), atof( argv[i + 1] ), atof( argv[i + 2] ),
                                  atof( argv[i + 3] ), net < 0 ? 0 : net, err, sizeof( err ) );
            printf( "addvia %s,%s %s: %s %s\n", argv[i], argv[i + 1], argv[i + 4], ok ? "ok" : "FAILED", err );
            i += 5;
        }
        else if( ( op == "route" || op == "shove" || op == "pair" ) && i + 2 < argc + 0 )
        {
            // route LAYER WIDTH N x0 y0 ... (pencil stroke, N points), committed unless blocked
            // shove LAYER WIDTH CLEARANCE N x0 y0 ... (the same, pushing other nets' tracks aside)
            // pair LAYER WIDTH GAP CLEARANCE N x0 y0 ... (both tracks of a pair, pushing too)
            // width (and via; route: and clearance) and gap 0, clearance -1: those of the .kicad_dru and .kicad_pro next to the board
            bool        pair = op == "pair";
            bool        push = op == "shove" || pair;
            const char* layerName = argv[i];
            int         slot = -1;

            for( int k = 0; k < kp_board_slot_count( b ); ++k )
            {
                if( !strcmp( kp_board_slot_name( b, k ), argv[i] ) && kp_board_slot_layer( b, k ) >= 0 )
                    slot = k;
            }

            double             width = atof( argv[i + 1] );
            double             gap = pair && i + 4 < argc ? atof( argv[i + 2] ) : 0.0;
            i += pair ? 1 : 0;
            double             clearance = push && i + 3 < argc ? atof( argv[i + 2] ) : width > 0 ? 0.2 : -1;
            int                n = push ? ( i + 3 < argc ? atoi( argv[i + 3] ) : 0 ) : atoi( argv[i + 2] );
            std::vector<float> xy;
            i += push ? 4 : 3;

            for( int k = 0; k < 2 * n && i < argc; ++k )
                xy.push_back( (float) atof( argv[i++] ) );

            const int32_t points = (int32_t) xy.size() / 2;

            std::string pro, dru, path = inPath;

            if( path.size() > 10 && path.compare( path.size() - 10, 10, ".kicad_pcb" ) == 0 )
            {
                readFile( ( path.substr( 0, path.size() - 10 ) + ".kicad_pro" ).c_str(), pro );
                readFile( ( path.substr( 0, path.size() - 10 ) + ".kicad_dru" ).c_str(), dru );
            }

            kp_board_set_rules( b, pro.empty() ? nullptr : pro.data(), pro.size(), dru.data(), dru.size() );

            const double via = width > 0 ? 0.6 : 0.0;
            kp_route*    r = pair ? kp_route_build_pair( b, xy.data(), points, slot, width, gap, 0.3, 0.5, via, 0.3,
                                                         clearance, 1 )
                                  : kp_route_build( b, xy.data(), points, slot, width, 0.3, 0.5, via, 0.3, clearance,
                                                    push ? 1 : 0 );
            kp_route_info info;
            kp_route_get_info( r, &info );
            static const char* kinds[] = { "none", "pad", "via", "track-end", "track-mid" };
            printf( "route %s w=%g: ok=%d blocked=%d net=%s start=%s%s end=%s%s tracks=%d vias=%d len=%.3f "
                    "shorts=%d close=%d pushed=%d/%d msg='%s'\n",
                    layerName, info.width > 0 ? info.width : width, info.ok, info.blocked,
                    info.net > 0 ? kp_board_net_name( b, info.net ) : "-", kinds[info.start_kind],
                    info.start_via ? "+via" : "", kinds[info.end_kind], info.end_via ? "+via" : "",
                    info.track_count, info.via_count, info.length, info.shorts, info.too_close, info.shoved_lines,
                    info.shoved_tracks, kp_route_message( r ) );

            if( info.partner > 0 )
                printf( "  pair %s + %s w=%g gap=%g: %.6f and %.6f mm\n", kp_board_net_name( b, info.net ),
                        kp_board_net_name( b, info.partner ), info.width, info.gap, info.length, info.partner_length );

            size_t       cnt = 0;
            const float* t = kp_route_tracks( r, &cnt );

            for( size_t k = 0; k + 3 < cnt; k += 4 )
                printf( "  seg (%.6f, %.6f) -> (%.6f, %.6f)\n", t[k], t[k + 1], t[k + 2], t[k + 3] );

            const float* s = kp_route_shoved( r, &cnt );

            for( size_t k = 0; k + 4 < cnt; k += 5 )
                printf( "  pushed (%.6f, %.6f) -> (%.6f, %.6f) w=%g\n", s[k], s[k + 1], s[k + 2], s[k + 3], s[k + 4] );

            const float* c = kp_route_conflicts( r, &cnt );

            for( size_t k = 0; k + 2 < cnt; k += 3 )
                printf( "  conflict (%.3f, %.3f) %s\n", c[k], c[k + 1], c[k + 2] > 0 ? "short" : "clearance" );

            ok = kp_edit_add_route( doc, b, r, err, sizeof( err ) );
            printf( "  commit: %s %s\n", ok ? "ok" : "FAILED", err );
            kp_route_free( r );
        }
        else if( op == "zone" && i + 2 < argc + 0 )
        {
            // zone NET LAYERS N x0 y0 ... (NET = "-" for no net; LAYERS = comma list)
            const char* netName = argv[i++];
            const char* layerSpec = argv[i++];
            int         n = atoi( argv[i++] );
            std::vector<double> xy;

            for( int k = 0; k < 2 * n && i < argc; ++k )
                xy.push_back( atof( argv[i++] ) );

            kp_zone_settings s {};
            s.net = !strcmp( netName, "-" ) ? 0 : kp_board_net_find( b, netName );
            s.clearance = 0.5;
            s.min_thickness = 0.25;
            s.pad_connection = 1; // THERMAL
            s.thermal_gap = 0.5;
            s.thermal_width = 0.5;
            s.islands = 0; // ALWAYS
            s.island_area_min = 10.0;
            s.hatch_thickness = 1.0;
            s.hatch_gap = 1.5;

            std::string spec = layerSpec;
            size_t      pos = 0;

            while( pos <= spec.size() )
            {
                size_t      comma = spec.find( ',', pos );
                std::string lname = comma == std::string::npos ? spec.substr( pos ) : spec.substr( pos, comma - pos );

                if( !lname.empty() && s.layer_count < 32 )
                {
                    int layer = -1;

                    for( int k = 0; k < kp_board_slot_count( b ); ++k )
                    {
                        int l = kp_board_slot_layer( b, k );

                        if( l >= 0 && lname == kp_board_slot_name( b, k ) )
                        {
                            layer = l;
                            break;
                        }
                    }

                    s.layers[s.layer_count++] = layer;
                }

                if( comma == std::string::npos )
                    break;

                pos = comma + 1;
            }

            ok = kp_edit_add_zone( doc, b, xy.data(), (int32_t) xy.size() / 2, &s, err, sizeof( err ) );
            printf( "zone %s %s %d points: %s %s\n", netName, layerSpec, n, ok ? "ok" : "FAILED", err );
        }
        else if( op == "zoneset" && i < argc )
        {
            // zoneset INDEX key=value ...
            int              idx = atoi( argv[i++] );
            kp_zone_settings s {};
            (void) kp_board_zone_settings( b, idx, &s );
            bool bad = false;

            while( i < argc && strchr( argv[i], '=' ) )
            {
                std::string arg = argv[i++];
                size_t      eq = arg.find( '=' );
                std::string key = arg.substr( 0, eq );
                std::string val = arg.substr( eq + 1 );

                if( key == "net" )
                {
                    s.net = val == "-" ? 0 : kp_board_net_find( b, val.c_str() );
                }
                else if( key == "layers" )
                {
                    s.layer_count = 0;
                    size_t pos = 0;

                    while( pos <= val.size() )
                    {
                        size_t      comma = val.find( ',', pos );
                        std::string lname = comma == std::string::npos ? val.substr( pos ) : val.substr( pos, comma - pos );

                        if( !lname.empty() && s.layer_count < 32 )
                        {
                            int layer = -1;

                            for( int k = 0; k < kp_board_slot_count( b ); ++k )
                            {
                                int l = kp_board_slot_layer( b, k );

                                if( l >= 0 && lname == kp_board_slot_name( b, k ) )
                                {
                                    layer = l;
                                    break;
                                }
                            }

                            s.layers[s.layer_count++] = layer;
                        }

                        if( comma == std::string::npos )
                            break;

                        pos = comma + 1;
                    }
                }
                else if( key == "name" )
                {
                    size_t n = std::min( val.size(), sizeof( s.name ) - 1 );
                    memcpy( s.name, val.data(), n );
                    s.name[n] = '\0';
                }
                else if( key == "priority" )
                    s.priority = atoi( val.c_str() );
                else if( key == "clearance" )
                    s.clearance = atof( val.c_str() );
                else if( key == "min" )
                    s.min_thickness = atof( val.c_str() );
                else if( key == "thermal_gap" )
                    s.thermal_gap = atof( val.c_str() );
                else if( key == "thermal_width" )
                    s.thermal_width = atof( val.c_str() );
                else if( key == "connect" )
                {
                    if( val == "none" )
                        s.pad_connection = 0;
                    else if( val == "thermal" )
                        s.pad_connection = 1;
                    else if( val == "solid" )
                        s.pad_connection = 2;
                    else if( val == "tht" )
                        s.pad_connection = 3;
                    else
                        bad = true;
                }
                else if( key == "islands" )
                {
                    if( val == "always" )
                        s.islands = 0;
                    else if( val == "never" )
                        s.islands = 1;
                    else if( val == "area" )
                        s.islands = 2;
                    else
                        bad = true;
                }
                else if( key == "island_area" )
                    s.island_area_min = atof( val.c_str() );
                else if( key == "hatch" )
                    s.hatch = atoi( val.c_str() ) != 0 ? 1 : 0;
                else if( key == "hatch_thickness" )
                    s.hatch_thickness = atof( val.c_str() );
                else if( key == "hatch_gap" )
                    s.hatch_gap = atof( val.c_str() );
                else if( key == "hatch_angle" )
                    s.hatch_angle = atof( val.c_str() );
                else if( key == "smoothing" )
                {
                    if( val == "none" )
                        s.smoothing = 0;
                    else if( val == "chamfer" )
                        s.smoothing = 1;
                    else if( val == "fillet" )
                        s.smoothing = 2;
                    else
                        bad = true;
                }
                else if( key == "radius" )
                    s.smoothing_radius = atof( val.c_str() );
                else
                    bad = true;
            }

            if( bad )
            {
                snprintf( err, sizeof( err ), "bad zoneset option" );
                ok = 0;
            }
            else
            {
                ok = kp_edit_set_zone( doc, b, idx, &s, err, sizeof( err ) );
            }

            printf( "zoneset #%d: %s %s\n", idx, ok ? "ok" : "FAILED", err );
        }
        else if( op == "zoneoutline" && i + 1 < argc + 0 )
        {
            // zoneoutline INDEX N x0 y0 ...
            int                 idx = atoi( argv[i++] );
            int                 n = atoi( argv[i++] );
            std::vector<double> xy;

            for( int k = 0; k < 2 * n && i < argc; ++k )
                xy.push_back( atof( argv[i++] ) );

            ok = kp_edit_set_zone_outline( doc, b, idx, xy.data(), (int32_t) xy.size() / 2, err, sizeof( err ) );
            printf( "zoneoutline #%d %d points: %s %s\n", idx, n, ok ? "ok" : "FAILED", err );
        }
        else if( op == "moveitems" && i + 2 < argc + 0 )
        {
            std::vector<kp_item> sel;
            ok = parseItems( b, argv[i], sel )
                 && kp_edit_move_items( doc, b, sel.data(), (int32_t) sel.size(), atof( argv[i + 1] ),
                                        atof( argv[i + 2] ), err, sizeof( err ) );
            printf( "moveitems %s (%zu) %s %s: %s %s\n", argv[i], sel.size(), argv[i + 1], argv[i + 2],
                    ok ? "ok" : "FAILED", err );
            i += 3;
        }
        else if( op == "rotateitems" && i + 1 < argc + 0 )
        {
            // about the selection centre, as the app turns a selection
            std::vector<kp_item> sel;
            double               cx = 0, cy = 0;
            ok = parseItems( b, argv[i], sel )
                 && kp_board_selection_centre( b, sel.data(), (int32_t) sel.size(), &cx, &cy )
                 && kp_edit_rotate_items( doc, b, sel.data(), (int32_t) sel.size(), cx, cy, atof( argv[i + 1] ), err,
                                          sizeof( err ) );
            printf( "rotateitems %s (%zu) %s about %.6f %.6f: %s %s\n", argv[i], sel.size(), argv[i + 1], cx, cy,
                    ok ? "ok" : "FAILED", err );
            i += 2;
        }
        else if( op == "flipitems" && i + 1 < argc + 0 )
        {
            // about the selection centre, as the app flips a selection
            std::vector<kp_item> sel;
            double               cx = 0, cy = 0;
            std::string          dirArg = argv[i + 1];
            int32_t              dir = dirArg == "tb" ? KP_FLIP_TOP_BOTTOM : ( dirArg == "lr" ? KP_FLIP_LEFT_RIGHT : -1 );
            ok = dir >= 0 && parseItems( b, argv[i], sel )
                 && kp_board_selection_centre( b, sel.data(), (int32_t) sel.size(), &cx, &cy )
                 && kp_edit_flip_items( doc, b, sel.data(), (int32_t) sel.size(), cx, cy, dir, err, sizeof( err ) );
            printf( "flipitems %s (%zu) %s about %.6f %.6f: %s %s\n", argv[i], sel.size(), argv[i + 1], cx, cy,
                    ok ? "ok" : "FAILED", err );
            i += 2;
        }
        else if( op == "deleteitems" && i < argc )
        {
            std::vector<kp_item> sel;
            ok = parseItems( b, argv[i], sel )
                 && kp_edit_delete_items( doc, b, sel.data(), (int32_t) sel.size(), err, sizeof( err ) );
            printf( "deleteitems %s (%zu): %s %s\n", argv[i], sel.size(), ok ? "ok" : "FAILED", err );
            i += 1;
        }
        else if( op == "paste" && i + 2 < argc + 0 )
        {
            std::string clip;
            int32_t     first = -1;
            int32_t     added = 0;

            if( !readFile( argv[i], clip ) )
                snprintf( err, sizeof( err ), "cannot read %s", argv[i] );
            else
                added = kp_edit_paste( doc, b, clip.data(), clip.size(), atof( argv[i + 1] ), atof( argv[i + 2] ),
                                       &first, err, sizeof( err ) );

            ok = added > 0;
            printf( "paste %s %s %s: %s (%d items, first=%d) %s\n", argv[i], argv[i + 1], argv[i + 2],
                    ok ? "ok" : "FAILED", added, first, err );
            i += 3;
        }
        else if( op == "undo" )
        {
            ok = kp_doc_undo( doc );
            printf( "undo: %s\n", ok ? "ok" : "nothing to undo" );
        }
        else if( op == "page" && i < argc )
        {
            // page "paper=A3;title=..."
            PageSpec page( b, argv[i] );
            ok = kp_edit_set_page( doc, b, page.texts, page.width, page.height, err, sizeof( err ) );
            printf( "page %s: %s %s\n", argv[i], ok ? "ok" : "FAILED", err );
            i += 1;
        }
        else if( op == "redo" )
        {
            ok = kp_doc_redo( doc );
            printf( "redo: %s\n", ok ? "ok" : "nothing to redo" );
        }
        else
        {
            fprintf( stderr, "bad op %s\n", op.c_str() );
            return 2;
        }

        failures += !ok;

        // rebuild the board from the edited document, as the app does
        kp_board* nb = kp_board_load_doc( doc, err, sizeof( err ) );

        if( !nb )
        {
            fprintf( stderr, "rebuild failed: %s\n", err );
            return 1;
        }

        kp_board_free( b );
        b = nb;
    }

    size_t      len = 0;
    const char* text = kp_doc_text( doc, &len );
    std::ofstream out( outPath, std::ios::binary );
    out.write( text, (std::streamsize) len );
    out.close();

    kp_stats s1;
    kp_board_stats( b, &s1 );
    printf( "saved %s (%zu bytes, modified=%d). footprints %d -> %d, pads %d -> %d, unconnected %d -> %d\n",
            outPath, len, kp_doc_modified( doc ), s0.footprints, s1.footprints, s0.pads, s1.pads, s0.unconnected,
            s1.unconnected );

    // the saved file must load again
    kp_board* check = load( outPath );

    if( !check )
        return 1;

    kp_board_free( check );
    kp_board_free( b );
    kp_doc_free( doc );
    return failures ? 3 : 0;
}


/// kpcli sch2pcb <root.kicad_sch> <board.kicad_pcb> [out.kicad_pcb]: the plan of "Update PCB from
/// Schematic"; with an output file the update is applied and the board saved.
static int cmdSch2Pcb( int argc, char** argv )
{
    const char*        fpDir = nullptr; // --fp-dir DIR: library folders <Lib>.pretty
    std::vector<char*> args;

    for( int i = 0; i < argc; ++i )
    {
        if( !strcmp( argv[i], "--fp-dir" ) && i + 1 < argc )
            fpDir = argv[++i];
        else
            args.push_back( argv[i] );
    }

    argc = (int) args.size();
    argv = args.data();

    static const char* severity[] = { "action", "info", "warning" };
    std::string        data;

    if( !readFile( argv[1], data ) )
    {
        fprintf( stderr, "cannot read %s\n", argv[1] );
        return 1;
    }

    char    err[512] = { 0 };
    kp_doc* doc = kp_doc_create( data.data(), data.size(), err, sizeof( err ) );

    if( !doc )
    {
        fprintf( stderr, "%s\n", err );
        return 1;
    }

    kp_board* board = kp_board_load_doc( doc, err, sizeof( err ) );
    kp_board* sch = loadSchematic( argv[0] );

    if( !board || !sch )
    {
        if( !board )
            fprintf( stderr, "%s\n", err );

        return 1;
    }

    kp_pcb_update* update = kp_sch_pcb_plan( sch, board );

    // missing footprints from <fp-dir>/<Lib>.pretty/<Name>.kicad_mod
    if( fpDir )
    {
        for( bool more = true; more; )
        {
            more = false;

            for( int i = 0; i < kp_pcb_update_library_count( update ); ++i )
            {
                std::string id = kp_pcb_update_library_id( update, i ), text;
                size_t      colon = id.find( ':' );
                std::string path = std::string( fpDir ) + "/" + id.substr( 0, colon ) + ".pretty/"
                                   + id.substr( colon + 1 ) + ".kicad_mod";

                if( colon != std::string::npos && readFile( path.c_str(), text ) )
                {
                    kp_pcb_update_set_footprint( update, board, id.c_str(), text.data(), text.size() );
                    more = true;
                    break;
                }
            }
        }
    }

    kp_pcb_update_counts c;
    kp_pcb_update_get_counts( update, &c );

    for( int i = 0; i < kp_pcb_update_count( update ); ++i )
    {
        kp_pcb_update_line l;
        kp_pcb_update_get( update, i, &l );
        printf( "%d\t%s\t%s\n", l.kind, severity[l.severity], kp_pcb_update_text( update, i ) );
    }

    printf( "symbols %d, footprints %d: matched by path %d, by reference %d\n", c.symbols, c.footprints,
            c.matched_by_path, c.matched_by_reference );
    printf( "changes %d: reference %d, value %d, association %d, pads connected %d, reconnected %d, disconnected %d, "
            "nets added %d, renamed %d, removed %d, tracks and vias reconnected %d, zones reconnected %d, "
            "fields %d, attributes %d, pin functions %d, footprints added %d\n",
            c.changes, c.reference_changes, c.value_changes, c.association_changes, c.pads_connected,
            c.pads_reconnected, c.pads_disconnected, c.nets_added, c.nets_renamed, c.nets_removed,
            c.items_reconnected, c.zones_reconnected, c.field_updates, c.attribute_changes, c.pin_updates,
            c.footprints_added );
    printf( "report only: missing footprints %d, extra footprints %d, other footprint ids %d, nets with items left %d, "
            "warnings %d\n",
            c.missing_footprints, c.extra_footprints, c.footprint_differs, c.nets_with_items_left, c.warnings );
    int rc = 0;

    if( argc >= 3 )
    {
        if( c.changes == 0 )
        {
            printf( "nothing to change, %s not written\n", argv[2] );
        }
        else if( !kp_edit_apply_pcb_update( doc, board, update, err, sizeof( err ) ) )
        {
            fprintf( stderr, "%s\n", err );
            rc = 1;
        }
        else
        {
            size_t        len = 0;
            const char*   text = kp_doc_text( doc, &len );
            std::ofstream out( argv[2], std::ios::binary );
            out.write( text, (std::streamsize) len );
            out.close();
            printf( "saved %s (%zu bytes), undo step \"%s\"\n", argv[2], len, kp_doc_undo_label( doc ) );

            kp_board* check = load( argv[2] );

            if( !check )
                rc = 1;
            else
                kp_board_free( check );
        }
    }

    kp_pcb_update_free( update );
    kp_board_free( sch );
    kp_board_free( board );
    kp_doc_free( doc );
    return rc;
}


/// kpcli cross <board.kicad_pcb> <root.kicad_sch> [--symbols] [--check]: cross-probe footprints
/// to schematic symbols, or schematic symbols to board footprints with --symbols.
static int cmdCross( int aArgc, char** aArgv )
{
    bool               bySymbols = false;
    bool               check = false;
    std::vector<char*> args;

    for( int i = 0; i < aArgc; ++i )
    {
        if( !strcmp( aArgv[i], "--symbols" ) )
            bySymbols = true;
        else if( !strcmp( aArgv[i], "--check" ) )
            check = true;
        else
            args.push_back( aArgv[i] );
    }

    if( args.size() < 2 )
    {
        fprintf( stderr, "usage: kpcli cross <board.kicad_pcb> <root.kicad_sch> [--symbols] [--check]\n" );
        return 2;
    }

    kp_board* board = load( args[0] );
    kp_board* sch = loadSchematic( args[1] );

    if( !board || !sch )
    {
        kp_board_free( board );
        kp_board_free( sch );
        return 1;
    }

    struct SymEntry
    {
        int32_t     sheet, symbol;
        std::string ref;
    };

    const int32_t                  symCount = kp_sch_symbol_count( sch );
    std::vector<SymEntry>          symEntries;
    std::map<std::pair<int32_t, int32_t>, std::string> symRefs;

    for( int32_t i = 0; i < symCount; ++i )
    {
        int32_t     sheet = 0, sym = 0;
        const char* ref = "";
        const char* val = "";

        if( kp_sch_symbol_entry( sch, i, &sheet, &sym, &ref, &val ) )
        {
            symEntries.push_back( { sheet, sym, ref ? ref : "" } );
            symRefs[{ sheet, sym }] = ref ? ref : "";
        }
    }

    const int32_t fpCount = kp_board_footprint_count( board );

    if( !bySymbols )
    {
        int32_t matchedFp = 0;
        int32_t totalSyms = 0;

        for( int32_t f = 0; f < fpCount; ++f )
        {
            const char* fpRef = kp_board_footprint_ref( board, f );
            int32_t     n = kp_cross_symbols( board, sch, f, nullptr, nullptr, 0 );

            printf( "fp %d\t%s\t", f, fpRef ? fpRef : "" );

            if( n <= 0 )
            {
                printf( "-\n" );
                continue;
            }

            ++matchedFp;
            totalSyms += n;
            std::vector<int32_t> sheets( (size_t) n ), syms( (size_t) n );
            kp_cross_symbols( board, sch, f, sheets.data(), syms.data(), n );

            for( int32_t j = 0; j < n; ++j )
            {
                auto        it = symRefs.find( { sheets[(size_t) j], syms[(size_t) j] } );
                const char* r = it != symRefs.end() ? it->second.c_str() : "";
                printf( "%s%d:%d:%s", j ? " " : "", sheets[(size_t) j], syms[(size_t) j], r );
            }

            printf( "\n" );
        }

        printf( "summary footprints=%d matched=%d symbols=%d\n", fpCount, matchedFp, totalSyms );
    }
    else
    {
        int32_t           matchedSym = 0;
        std::set<int32_t> matchedFps;

        for( const SymEntry& e : symEntries )
        {
            int32_t fp = kp_cross_footprint( board, sch, e.sheet, e.symbol );

            if( fp >= 0 )
            {
                const char* fpRef = kp_board_footprint_ref( board, fp );
                printf( "sym %d:%d\t%s\t%d:%s\n", e.sheet, e.symbol, e.ref.c_str(), fp, fpRef ? fpRef : "" );
                ++matchedSym;
                matchedFps.insert( fp );
            }
            else
            {
                printf( "sym %d:%d\t%s\t-\n", e.sheet, e.symbol, e.ref.c_str() );
            }
        }

        printf( "summary symbols=%d matched=%d footprints=%zu\n", symCount, matchedSym, matchedFps.size() );
    }

    int rc = 0;

    if( check )
    {
        int32_t matchedFp = 0;
        int32_t matchedSym = 0;
        int32_t mismatches = 0;

        for( int32_t f = 0; f < fpCount; ++f )
        {
            int32_t n = kp_cross_symbols( board, sch, f, nullptr, nullptr, 0 );

            if( n <= 0 )
                continue;

            ++matchedFp;
            std::vector<int32_t> sheets( (size_t) n ), syms( (size_t) n );
            kp_cross_symbols( board, sch, f, sheets.data(), syms.data(), n );

            for( int32_t j = 0; j < n; ++j )
            {
                int32_t back = kp_cross_footprint( board, sch, sheets[(size_t) j], syms[(size_t) j] );

                if( back != f )
                {
                    fprintf( stderr, "mismatch: fp %d -> sym %d:%d -> fp %d\n", f, sheets[(size_t) j],
                             syms[(size_t) j], back );
                    ++mismatches;
                }
            }
        }

        for( const SymEntry& e : symEntries )
        {
            int32_t fp = kp_cross_footprint( board, sch, e.sheet, e.symbol );

            if( fp < 0 )
                continue;

            ++matchedSym;
            int32_t              n = kp_cross_symbols( board, sch, fp, nullptr, nullptr, 0 );
            std::vector<int32_t> sheets( (size_t) n ), syms( (size_t) n );
            kp_cross_symbols( board, sch, fp, sheets.data(), syms.data(), n );
            bool found = false;

            for( int32_t j = 0; j < n; ++j )
            {
                if( sheets[(size_t) j] == e.sheet && syms[(size_t) j] == e.symbol )
                    found = true;
            }

            if( !found )
            {
                fprintf( stderr, "mismatch: sym %d:%d -> fp %d does not list it back\n", e.sheet, e.symbol, fp );
                ++mismatches;
            }
        }

        printf( "check %s matched=%d/%d symbols=%d mismatches=%d\n",
                ( mismatches == 0 && matchedFp > 0 ) ? "ok" : "FAILED", matchedFp, fpCount, matchedSym, mismatches );

        if( mismatches > 0 || matchedFp == 0 )
            rc = 1;
    }

    kp_board_free( sch );
    kp_board_free( board );
    return rc;
}


/// kpcli pick3d <board.kicad_pcb> [--models <pack.nlpack>] [--min-rate PCT]: cast straight-down
/// rays from z = +50 mm onto each footprint's 3D part, before and after releasing scene meshes.
static int cmdPick3D( int aArgc, char** aArgv )
{
    const char*        modelsPath = nullptr;
    double             minRate = 0.0;
    std::vector<char*> args;

    for( int i = 0; i < aArgc; ++i )
    {
        if( !strcmp( aArgv[i], "--models" ) && i + 1 < aArgc )
            modelsPath = aArgv[++i];
        else if( !strcmp( aArgv[i], "--min-rate" ) && i + 1 < aArgc )
            minRate = atof( aArgv[++i] );
        else
            args.push_back( aArgv[i] );
    }

    if( args.empty() )
    {
        fprintf( stderr, "usage: kpcli pick3d <board.kicad_pcb> [--models <pack.nlpack>] [--min-rate PCT]\n" );
        return 2;
    }

    kp_board* board = load( args[0] );

    if( !board )
        return 1;

    std::string packBytes;
    kp_libpack* pack = nullptr;

    if( modelsPath )
    {
        if( !readFile( modelsPath, packBytes ) )
        {
            fprintf( stderr, "cannot read %s\n", modelsPath );
            kp_board_free( board );
            return 1;
        }

        char err[256] = { 0 };
        pack = kp_libpack_open( packBytes.data(), packBytes.size(), err, sizeof( err ) );

        if( !pack )
        {
            fprintf( stderr, "%s: %s\n", modelsPath, err );
            kp_board_free( board );
            return 1;
        }
    }

    kp_scene3d* scene = kp_scene3d_build( board, pack, nullptr );

    if( !scene )
    {
        fprintf( stderr, "no 3D view of %s\n", args[0] );
        kp_libpack_free( pack );
        kp_board_free( board );
        return 1;
    }

    const int32_t     fpCount = kp_board_footprint_count( board );
    std::vector<char> hasPart( (size_t) std::max( fpCount, 0 ), 0 );

    for( int32_t k = 0; k < kp_scene3d_instance_count( scene ); ++k )
    {
        kp_instance3d inst = kp_scene3d_instance( scene, k );

        if( inst.footprint >= 0 && inst.footprint < fpCount )
            hasPart[(size_t) inst.footprint] = 1;
    }

    auto sweep = [&]( const char* aLabel ) -> double
    {
        int32_t tested = 0;
        int32_t hits = 0;
        int32_t direct = 0;
        int32_t occluded = 0;
        int32_t backs = 0;
        int32_t seenThrough = 0; // back-side parts picked by a ray from above

        for( int32_t f = 0; f < fpCount; ++f )
        {
            if( !hasPart[(size_t) f] )
                continue;

            double x = 0.0, y = 0.0, angle = 0.0;

            if( !kp_board_footprint_pose( board, f, &x, &y, &angle ) )
                continue;

            ++tested;

            // from the part's own side: the board hides a back-side part from above
            const bool back = kp_board_footprint_back( board, f ) != 0;
            backs += back ? 1 : 0;
            int32_t    hit = kp_scene3d_pick( scene, x, -y, back ? -50.0 : 50.0, 0.0, 0.0, back ? 1.0 : -1.0 );

            if( back && kp_scene3d_pick( scene, x, -y, 50.0, 0.0, 0.0, -1.0 ) == f )
                ++seenThrough;

            if( hit == f )
            {
                ++hits;
                ++direct;
            }
            else if( hit >= 0 )
            {
                ++hits;
                ++occluded;
            }
            else
            {
                const char* ref = kp_board_footprint_ref( board, f );
                printf( "  miss (%s): fp %d (%s) at (%.3f, %.3f)\n", aLabel, f, ref ? ref : "", x, y );
            }
        }

        const double rate = tested > 0 ? 100.0 * double( hits ) / double( tested ) : 0.0;
        printf( "pick3d %s: hits=%d/%d (%.1f%%, direct=%d, occluded=%d, footprints=%d, back=%d, seen through the "
                "board=%d)\n", aLabel, hits, tested, rate, direct, occluded, fpCount, backs, seenThrough );
        return seenThrough > 0 ? 0.0 : rate;
    };

    const double rateMeshes = sweep( "meshes" );
    const bool   missEmptyMeshes = kp_scene3d_pick( scene, 1e6, 1e6, 50.0, 0.0, 0.0, -1.0 ) == -1;
    kp_scene3d_release_meshes( scene );
    const double rateReleased = sweep( "released" );
    const bool   missEmptyReleased = kp_scene3d_pick( scene, 1e6, 1e6, 50.0, 0.0, 0.0, -1.0 ) == -1;

    kp_scene3d_free( scene );
    kp_libpack_free( pack );
    kp_board_free( board );
    return ( rateMeshes >= minRate && rateReleased >= minRate && missEmptyMeshes && missEmptyReleased ) ? 0 : 1;
}


/// KPCLI_STRINGS=path/to/Core.strings: use that translation table (like the app does).
static void loadTranslations()
{
    const char* path = getenv( "KPCLI_STRINGS" );
    std::string data;

    if( !path || !readFile( path, data ) )
        return;

    std::vector<std::string> keys, values;
    size_t                   i = 0;

    auto readQuoted = [&]( std::string& out ) -> bool
    {
        i = data.find( '"', i );

        if( i == std::string::npos )
            return false;

        for( ++i; i < data.size() && data[i] != '"'; ++i )
        {
            if( data[i] == '\\' && i + 1 < data.size() )
            {
                ++i;
                out += data[i] == 'n' ? '\n' : data[i];
            }
            else
            {
                out += data[i];
            }
        }

        ++i;
        return true;
    };

    while( true )
    {
        size_t comment = data.find( "/*", i );
        size_t quote = data.find( '"', i );

        if( comment != std::string::npos && comment < quote )
        {
            i = data.find( "*/", comment );
            i = i == std::string::npos ? data.size() : i + 2;
            continue;
        }

        std::string k, v;

        if( !readQuoted( k ) || !readQuoted( v ) )
            break;

        keys.push_back( k );
        values.push_back( v );
    }

    std::vector<const char*> kp, vp;

    for( size_t n = 0; n < keys.size(); ++n )
    {
        kp.push_back( keys[n].c_str() );
        vp.push_back( values[n].c_str() );
    }

    kp_set_translations( kp.data(), vp.data(), (int32_t) kp.size() );
}


static int cmdDrc( int argc, char** argv )
{
    // drc <board> [--pro file.kicad_pro | --no-pro] [--dru file.kicad_dru | --no-dru] [--quiet]
    //     [--lengths]: the length rules' violations as a table, for tools/oracle/length_check.py
    const char* path = argv[0];
    std::string pro, dru;
    bool        lengths = false, quiet = false, noPro = false, all = false, noDru = false;
    std::string proPath, druPath;

    for( int i = 1; i < argc; ++i )
    {
        std::string a = argv[i];

        if( a == "--pro" && i + 1 < argc )
            proPath = argv[++i];
        else if( a == "--no-pro" )
            noPro = true;
        else if( a == "--dru" && i + 1 < argc )
            druPath = argv[++i];
        else if( a == "--no-dru" )
            noDru = true;
        else if( a == "--quiet" )
            quiet = true;
        else if( a == "--all" )
            all = true;
        else if( a == "--lengths" )
            lengths = quiet = true;
    }

    if( proPath.empty() && !noPro )
    {
        std::string p = path;

        if( p.size() > 10 && p.compare( p.size() - 10, 10, ".kicad_pcb" ) == 0 )
            proPath = p.substr( 0, p.size() - 10 ) + ".kicad_pro";
    }

    if( !proPath.empty() && !readFile( proPath.c_str(), pro ) )
        pro.clear();

    // the custom rules KiCad keeps next to the project
    if( druPath.empty() && !noDru )
    {
        std::string p = path;

        if( p.size() > 10 && p.compare( p.size() - 10, 10, ".kicad_pcb" ) == 0 )
            druPath = p.substr( 0, p.size() - 10 ) + ".kicad_dru";
    }

    if( !druPath.empty() && !readFile( druPath.c_str(), dru ) )
        dru.clear();

    kp_board* b = load( path );

    if( !b )
        return 1;

    kp_drc* d = kp_board_drc_rules( b, pro.empty() ? nullptr : pro.data(), pro.size(), dru.empty() ? nullptr : dru.data(),
                                    dru.size(), all );
    int     n = kp_drc_count( d );
    std::map<std::string, int> counts;

    for( int i = 0; i < n; ++i )
    {
        kp_drc_item it;
        kp_drc_get( d, i, &it );
        counts[kp_drc_key( it.code )]++;

        const std::string key = kp_drc_key( it.code );
        const char*       kind = key == "length_out_of_range" ? "length" : key == "skew_out_of_range" ? "skew"
                                 : key == "too_many_vias" ? "vias" : nullptr;

        if( lengths && kind )
        {
            const std::string text = kp_drc_message( d, i );
            auto part = [&]( const char* aBefore )
            {
                const size_t at = text.find( aBefore );

                if( at == std::string::npos )
                    return std::string();

                const size_t from = at + strlen( aBefore );
                const size_t to = std::min( text.find( " · ", from ), text.find( " — ", from ) );
                return text.substr( from, to == std::string::npos ? to : to - from );
            };

            printf( "LEN\t%s\t%s\t%s\t%s\t%.4f\t%.4f\t%s\n", kind, kp_board_net_name( b, it.a.net ),
                    part( "rule " ).c_str(), it.severity == KP_SEVERITY_ERROR ? "error" : "warning", it.actual,
                    it.required, part( "compared with " ).c_str() );
        }

        if( !quiet )
            printf( "%-22s %s (%.4f, %.4f) actual=%.4f req=%.4f | %s\n", kp_drc_key( it.code ),
                    it.severity == KP_SEVERITY_ERROR ? "E" : "W", it.x, it.y, it.actual, it.required,
                    kp_drc_message( d, i ) );
    }

    static const char* src[] = { "defaults", "board", "project" };
    printf( "summary rules=%s errors=%d warnings=%d time=%.1fms note='%s'\n", src[kp_drc_rules_source( d )],
            kp_drc_error_count( d ), kp_drc_warning_count( d ), kp_drc_ms( d ), kp_drc_note( d ) );

    for( const auto& [k, c] : counts )
        printf( "count %s %d\n", k.c_str(), c );

    kp_drc_free( d );
    kp_board_free( b );
    return 0;
}


static std::string jsonEscape( const char* aText )
{
    std::string out = "\"";

    if( aText )
    {
        for( const unsigned char* p = (const unsigned char*) aText; *p; ++p )
        {
            unsigned char c = *p;

            if( c == '"' )
                out += "\\\"";
            else if( c == '\\' )
                out += "\\\\";
            else if( c == '\b' )
                out += "\\b";
            else if( c == '\f' )
                out += "\\f";
            else if( c == '\n' )
                out += "\\n";
            else if( c == '\r' )
                out += "\\r";
            else if( c == '\t' )
                out += "\\t";
            else if( c < 0x20 )
            {
                char buf[8];
                snprintf( buf, sizeof( buf ), "\\u%04x", (unsigned) c );
                out += buf;
            }
            else
                out += (char) c;
        }
    }

    out += "\"";
    return out;
}


static std::string sheetPathOf( const kp_board* aBoard, int32_t aSheet )
{
    std::vector<std::string> names;

    for( int32_t s = aSheet; s > 0; )
    {
        kp_sheet_info info;
        kp_sch_sheet_info( aBoard, s, &info );
        names.push_back( kp_sch_sheet_name( aBoard, s ) );
        s = info.parent;
    }

    std::string path = "/";

    for( auto it = names.rbegin(); it != names.rend(); ++it )
        path += *it + "/";

    return path;
}


static int cmdErc( int argc, char** argv )
{
    // erc <root.kicad_sch> [--json OUT] [--pro file.kicad_pro | --no-pro] [--quiet]
    const char* path = argv[0];
    std::string jsonPath, proPath, pro;
    bool        noPro = false, quiet = false;

    for( int i = 1; i < argc; ++i )
    {
        std::string a = argv[i];

        if( a == "--json" && i + 1 < argc )
            jsonPath = argv[++i];
        else if( a == "--pro" && i + 1 < argc )
            proPath = argv[++i];
        else if( a == "--no-pro" )
            noPro = true;
        else if( a == "--quiet" )
            quiet = true;
    }

    if( proPath.empty() && !noPro )
    {
        std::string p = path;

        if( p.size() > 10 && p.compare( p.size() - 10, 10, ".kicad_sch" ) == 0 )
            proPath = p.substr( 0, p.size() - 10 ) + ".kicad_pro";
    }

    if( !proPath.empty() && !readFile( proPath.c_str(), pro ) )
        pro.clear();

    kp_board* b = loadSchematic( path );

    if( !b )
        return 1;

    kp_erc* e = kp_sch_erc( b, pro.empty() ? nullptr : pro.data(), pro.size() );

    if( !e )
    {
        kp_board_free( b );
        return 1;
    }

    const int32_t nSheets = kp_sch_sheet_count( b );
    const int32_t n = kp_erc_count( e );
    std::map<std::string, int> counts;
    std::vector<std::vector<int32_t>> bySheet( (size_t) std::max( 1, nSheets ) );

    for( int32_t i = 0; i < n; ++i )
    {
        kp_erc_violation v;
        kp_erc_get( e, i, &v );
        const char* key = kp_erc_key( v.code );

        if( v.severity != KP_ERC_SEVERITY_EXCLUSION )
            counts[key]++;

        if( v.sheet >= 0 && v.sheet < (int32_t) bySheet.size() )
            bySheet[(size_t) v.sheet].push_back( i );

        if( !quiet )
        {
            const char* sev = v.severity == KP_ERC_SEVERITY_ERROR     ? "E"
                              : v.severity == KP_ERC_SEVERITY_WARNING ? "W"
                                                                      : "X";
            std::string sp = sheetPathOf( b, v.sheet );
            printf( "[%s] %-26s %s (%.4f, %.4f) | %s", sp.c_str(), key, sev, v.x, v.y, kp_erc_message( e, i ) );

            for( int32_t k = 0; k < v.item_count; ++k )
            {
                kp_erc_item_info it;
                kp_erc_item( e, i, k, &it );
                printf( "%s%s", k == 0 ? ": " : " ; ", it.description );
            }

            printf( "\n" );
        }
    }

    printf( "erc: %d errors, %d warnings", kp_erc_error_count( e ), kp_erc_warning_count( e ) );

    if( kp_erc_exclusion_count( e ) > 0 )
        printf( ", %d exclusions", kp_erc_exclusion_count( e ) );

    printf( "\n" );

    for( const auto& [k, c] : counts )
        printf( "count %s %d\n", k.c_str(), c );

    if( !jsonPath.empty() )
    {
        std::ofstream o( jsonPath, std::ios::binary );

        if( !o )
        {
            fprintf( stderr, "cannot write %s\n", jsonPath.c_str() );
            kp_erc_free( e );
            kp_board_free( b );
            return 1;
        }

        std::filesystem::path src( path );
        o << "{\n";
        o << "  \"source\": " << jsonEscape( src.filename().string().c_str() ) << ",\n";
        o << "  \"coordinate_units\": \"mm\",\n";
        o << "  \"checks\": [";

        const int32_t nc = kp_erc_code_count();

        for( int32_t c = 0; c < nc; ++c )
            o << ( c ? ", " : "" ) << jsonEscape( kp_erc_key( c ) );

        o << "],\n";
        o << "  \"sheets\": [\n";

        bool firstSheet = true;

        for( int32_t s = 0; s < nSheets; ++s )
        {
            if( !firstSheet )
                o << ",\n";

            firstSheet = false;
            o << "    {\n";
            o << "      \"path\": " << jsonEscape( sheetPathOf( b, s ).c_str() ) << ",\n";
            o << "      \"violations\": [";

            const auto& vs = bySheet[(size_t) s];

            for( size_t vi = 0; vi < vs.size(); ++vi )
            {
                const int32_t idx = vs[vi];
                kp_erc_violation v;
                kp_erc_get( e, idx, &v );
                const char* sevStr = v.severity == KP_ERC_SEVERITY_ERROR     ? "error"
                                     : v.severity == KP_ERC_SEVERITY_WARNING ? "warning"
                                                                             : "exclusion";

                if( vi > 0 )
                    o << ",";

                o << "\n        {\n";
                o << "          \"type\": " << jsonEscape( kp_erc_key( v.code ) ) << ",\n";
                o << "          \"severity\": " << jsonEscape( sevStr ) << ",\n";
                o << "          \"description\": " << jsonEscape( kp_erc_message( e, idx ) ) << ",\n";
                o << "          \"items\": [";

                for( int32_t k = 0; k < v.item_count; ++k )
                {
                    kp_erc_item_info it;
                    kp_erc_item( e, idx, k, &it );
                    char posBuf[96];
                    snprintf( posBuf, sizeof( posBuf ), "{\"x\": %.4f, \"y\": %.4f}", it.x, it.y );

                    if( k > 0 )
                        o << ",";

                    o << "\n            {\"description\": " << jsonEscape( it.description )
                      << ", \"pos\": " << posBuf
                      << ", \"uuid\": " << jsonEscape( it.uuid ) << "}";
                }

                o << ( v.item_count > 0 ? "\n          ]" : "]" ) << "\n";
                o << "        }";
            }

            o << ( !vs.empty() ? "\n      ]\n" : "]\n" );
            o << "    }";
        }

        o << "\n  ]\n}\n";
    }

    kp_erc_free( e );
    kp_board_free( b );
    return 0;
}


static int cmdPdf( int argc, char** argv )
{
    // pdf <board|schematic> <out.pdf> [--layers "B.Cu,Edge.Cuts;F.SilkS"] [--bw] [--no-frame|--no-frame-lines] [--mirror] [--negative]
    //     [--holes none|marks|actual] [--scale S] [--paper A4] [--sheet N] [--date ISO]
    kp_pdf_options o {};
    o.color = o.frame = 1;
    o.holes = KP_PDF_HOLES_ACTUAL;
    o.scale = 1.0;
    std::string layers;
    int32_t     sheet = -1;

    for( int i = 2; i < argc; ++i )
    {
        std::string a = argv[i];
        const char* v = i + 1 < argc ? argv[i + 1] : nullptr;

        if( a == "--bw" )
            o.color = 0;
        else if( a == "--no-frame" )
            o.frame = 0;
        else if( a == "--no-frame-lines" )
            o.frame = 2;
        else if( a == "--mirror" )
            o.mirror = 1;
        else if( a == "--negative" )
            o.negative = 1;
        else if( !v )
            return fprintf( stderr, "pdf: unknown option or missing value: %s\n", a.c_str() ), 2;
        else if( a == "--layers" )
            layers = v, ++i;
        else if( a == "--holes" )
            o.holes = !strcmp( v, "none" ) ? KP_PDF_HOLES_NONE : !strcmp( v, "marks" ) ? KP_PDF_HOLES_MARKS : KP_PDF_HOLES_ACTUAL, ++i;
        else if( a == "--scale" )
            o.scale = atof( v ), ++i;
        else if( a == "--paper" )
            o.paper = v, ++i;
        else if( a == "--date" )
            o.date = v, ++i;
        else if( a == "--sheet" )
            sheet = atoi( v ), ++i;
        else
            return fprintf( stderr, "pdf: unknown option %s\n", a.c_str() ), 2;
    }

    kp_board* b = load( argv[0] );

    if( !b )
        return 1;

    std::string base = argv[0];
    base = base.substr( base.find_last_of( "/\\" ) + 1 );
    base = base.substr( 0, base.rfind( '.' ) );

    if( kp_sch_sheet_count( b ) == 0 )
    {
        // the project's drawing sheet for the border and title block
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path        board = fs::absolute( argv[0], ec );
        kp_fab_input*   files = kp_fab_input_new();
        std::string     data;

        for( const auto& e : fs::directory_iterator( board.parent_path(), ec ) )
        {
            if( ( e.path().extension() == ".kicad_pro" || e.path().extension() == ".kicad_wks" )
                && readFile( e.path().string().c_str(), data ) )
                kp_fab_input_add( files, e.path().filename().string().c_str(), data.data(), data.size() );
        }

        kp_board_set_project( b, files, board.filename().string().c_str() );
        kp_fab_input_free( files );
    }

    char    error[512] = "";
    kp_pdf* pdf = kp_sch_sheet_count( b ) > 0 ? kp_sch_pdf( b, sheet, &o, error, sizeof( error ) )
                                              : kp_board_pdf( b, base.c_str(), layers.c_str(), &o, error, sizeof( error ) );
    kp_board_free( b );

    if( !pdf )
    {
        fprintf( stderr, "pdf: %s\n", error );
        return 1;
    }

    for( int32_t i = 0; i < kp_pdf_note_count( pdf ); ++i )
        printf( "note: %s\n", kp_pdf_note( pdf, i ) );

    size_t      n = 0;
    const char* data = kp_pdf_data( pdf, &n );
    FILE*       f = fopen( argv[1], "wb" );
    bool        ok = f && fwrite( data, 1, n, f ) == n;

    if( f )
        ok = fclose( f ) == 0 && ok;

    printf( "%s: %zu bytes\n", argv[1], n );
    kp_pdf_free( pdf );
    return ok ? 0 : 1;
}


/// Read back a PDF of ours: every object is where the table says, every stream inflates; prints
/// each page's size and the box of its path points in mm (from the bottom left corner).
static int cmdPdfCheck( const char* aPath )
{
    std::string d;

    if( FILE* f = fopen( aPath, "rb" ) )
    {
        char   buf[65536];
        size_t n;

        while( ( n = fread( buf, 1, sizeof( buf ), f ) ) > 0 )
            d.append( buf, n );

        fclose( f );
    }

    auto fail = [&]( const std::string& aWhat )
    {
        fprintf( stderr, "pdfcheck: %s\n", aWhat.c_str() );
        return 1;
    };

    size_t start = d.rfind( "startxref\n" );

    if( d.compare( 0, 5, "%PDF-" ) != 0 || start == std::string::npos )
        return fail( "not a PDF" );

    size_t pos = (size_t) atoll( d.c_str() + start + 10 );
    int    count = 0;

    if( pos >= d.size() || sscanf( d.c_str() + pos, "xref\n0 %d\n", &count ) != 1 )
        return fail( "no object table" );

    pos = d.find( '\n', pos + 5 ) + 1;
    std::vector<std::string> objects( 1 ), streams( 1 );

    for( int i = 1; i < count; ++i )
    {
        size_t      at = (size_t) atoll( d.c_str() + pos + 20 * (size_t) i );
        std::string head = std::to_string( i ) + " 0 obj\n";

        if( at + head.size() > d.size() || d.compare( at, head.size(), head ) != 0 )
            return fail( "object " + std::to_string( i ) + " is not where the table says" );

        at += head.size();
        size_t      end = d.find( "\nendobj\n", at ), body = d.find( "stream\n", at );
        std::string text;

        if( body < end )
        {
            size_t l = d.find( "/Length ", at );
            size_t length = (size_t) atoll( d.c_str() + l + 8 );
            uLongf size = (uLongf) ( 1 << 20 );
            int    rc = Z_BUF_ERROR;

            for( ; rc == Z_BUF_ERROR && size < ( 1u << 30 ); size *= 4 )
            {
                text.resize( size );
                uLongf got = size;
                rc = uncompress( reinterpret_cast<Bytef*>( &text[0] ), &got,
                                 reinterpret_cast<const Bytef*>( d.data() + body + 7 ), (uLong) length );

                if( rc == Z_OK )
                {
                    text.resize( got );
                    break;
                }
            }

            if( rc != Z_OK || d.compare( body + 7 + length, 11, "\nendstream\n" ) != 0 )
                return fail( "stream " + std::to_string( i ) + " is broken" );

            end = body;
        }

        objects.push_back( d.substr( at, end - at ) );
        streams.push_back( std::move( text ) );
    }

    int pages = 0;

    for( const std::string& o : objects )
    {
        double w = 0, h = 0;
        size_t box = o.find( "/MediaBox [0 0 " ), contents = o.find( "/Contents " );

        if( box == std::string::npos || contents == std::string::npos )
            continue;

        sscanf( o.c_str() + box, "/MediaBox [0 0 %lf %lf]", &w, &h );
        const std::string&  text = streams.at( (size_t) atoi( o.c_str() + contents + 10 ) );
        std::vector<double> stack;
        double              x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
        int                 paths = 0, texts = 0;

        for( size_t k = 0; k < text.size(); )
        {
            size_t      e = std::min( text.find_first_of( " \n", k ), text.size() );
            std::string t = text.substr( k, e - k );
            k = e + 1;

            if( t.empty() )
                continue;

            if( isdigit( (unsigned char) t.back() ) && t[0] != '/' )
            {
                stack.push_back( atof( t.c_str() ) );
                continue;
            }

            if( t == "m" || t == "l" || t == "c" )
            {
                for( size_t j = stack.size() % 2; j + 1 < stack.size(); j += 2 )
                {
                    x0 = std::min( x0, stack[j] );
                    x1 = std::max( x1, stack[j] );
                    y0 = std::min( y0, stack[j + 1] );
                    y1 = std::max( y1, stack[j + 1] );
                }
            }

            paths += t == "S" || t == "f" || t == "f*";
            texts += t == "Tj";
            stack.clear();
        }

        printf( "page %d: %.2f x %.2f mm, drawing %.3f,%.3f - %.3f,%.3f, %d paths, %d texts\n", ++pages, w / 72 * 25.4,
                h / 72 * 25.4, x0 / 1e4, y0 / 1e4, x1 / 1e4, y1 / 1e4, paths, texts );
    }

    printf( "%d pages, %d objects\n", pages, count - 1 );
    return pages ? 0 : 1;
}


static int cmdFab( int argc, char** argv )
{
    // fab <board> <outdir> [--aux] [--preset generic|jlcpcb|pcbway]
    const char* path = argv[0];
    std::string dir = argv[1];
    bool        aux = false;
    int32_t     preset = KP_FAB_GENERIC;

    for( int i = 2; i < argc; ++i )
    {
        if( !strcmp( argv[i], "--aux" ) )
        {
            aux = true;
        }
        else if( !strcmp( argv[i], "--preset" ) && i + 1 < argc )
        {
            std::string p = argv[++i];

            if( p == "jlcpcb" )
                preset = KP_FAB_JLCPCB;
            else if( p == "pcbway" )
                preset = KP_FAB_PCBWAY;
            else if( p != "generic" )
            {
                fprintf( stderr, "unknown preset %s (generic, jlcpcb, pcbway)\n", p.c_str() );
                return 2;
            }
        }
        else
        {
            fprintf( stderr, "usage: kpcli fab <board> <outdir> [--aux] [--preset generic|jlcpcb|pcbway]\n" );
            return 2;
        }
    }

    kp_board* b = load( path );

    if( !b )
        return 1;

    std::string base = path;
    size_t      slash = base.find_last_of( '/' );

    if( slash != std::string::npos )
        base = base.substr( slash + 1 );

    if( base.size() > 10 && base.compare( base.size() - 10, 10, ".kicad_pcb" ) == 0 )
        base.resize( base.size() - 10 );

    kp_fab* f = kp_board_fab_preset( b, base.c_str(), "2026-11-01T12:00:00+03:00", aux ? 1 : 0, preset );

    for( int i = 0; i < kp_fab_file_count( f ); ++i )
    {
        size_t      len = 0;
        const char* data = kp_fab_file_data( f, i, &len );
        std::string out = dir + "/" + kp_fab_file_name( f, i );
        std::ofstream o( out, std::ios::binary );
        o.write( data, (std::streamsize) len );
        printf( "%-9s %8zu %s\n", kp_fab_file_kind( f, i ), len, kp_fab_file_name( f, i ) );
    }

    size_t      zl = 0;
    const char* z = kp_fab_zip( f, &zl );
    std::ofstream zo( dir + "/" + base + "-fab.zip", std::ios::binary );
    zo.write( z, (std::streamsize) zl );
    printf( "zip       %8zu %s-fab.zip  ok=%d\n", zl, base.c_str(), kp_fab_ok( f ) );

    if( preset != KP_FAB_GENERIC )
    {
        const char*   bz = kp_fab_zip_board( f, &zl );
        std::ofstream bo( dir + "/" + base + "-gerbers.zip", std::ios::binary );
        bo.write( bz, (std::streamsize) zl );
        printf( "zip       %8zu %s-gerbers.zip\n", zl, base.c_str() );
    }

    for( int i = 0; i < kp_fab_warning_count( f ); ++i )
        printf( "warning: %s\n", kp_fab_warning( f, i ) );

    kp_fab_free( f );
    kp_board_free( b );
    return 0;
}


/// Sheets of a schematic: index, page, path of sheet names.
static int cmdSheets( const char* aPath )
{
    kp_board* b = load( aPath );

    if( !b )
        return 1;

    int n = kp_sch_sheet_count( b );

    for( int i = 0; i < n; ++i )
    {
        std::string path;

        for( int s = i; s > 0; )
        {
            kp_sheet_info info;
            kp_sch_sheet_info( b, s, &info );
            path = std::string( "/" ) + kp_sch_sheet_name( b, s ) + path;
            s = info.parent;
        }

        printf( "%d\t%s\t%s\t%s\n", i, kp_sch_sheet_page( b, i ), path.empty() ? "/" : path.c_str(), kp_sch_sheet_file( b, i ) );
    }

    for( int i = 0; i < kp_sch_missing_count( b ); ++i )
        printf( "missing\t%s\n", kp_sch_missing_file( b, i ) );

    kp_board_free( b );
    return 0;
}


static kp_sch_doc* loadSchDoc( const char* aRootPath, char* aErr, size_t aErrSize )
{
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path        root = fs::absolute( aRootPath, ec );
    fs::path        dir = root.parent_path();
    kp_fab_input*   in = kp_fab_input_new();
    std::string     data;

    if( !readFile( root.string().c_str(), data ) )
    {
        snprintf( aErr, aErrSize, "cannot read %s", aRootPath );
        kp_fab_input_free( in );
        return nullptr;
    }

    kp_fab_input_add( in, root.filename().string().c_str(), data.data(), data.size() );
    std::vector<fs::path> pageFiles; // go last

    for( auto it = fs::recursive_directory_iterator( dir, ec ); it != fs::recursive_directory_iterator();
         it.increment( ec ) )
    {
        if( ec || it.depth() > 3 )
            continue;

        const fs::path& p = it->path();

        if( p.extension() == ".kicad_pro" || p.extension() == ".kicad_wks" )
            pageFiles.push_back( p );

        if( p.extension() != ".kicad_sch" || fs::equivalent( p, root, ec ) )
            continue;

        if( readFile( p.string().c_str(), data ) )
            kp_fab_input_add( in, fs::relative( p, dir, ec ).generic_string().c_str(), data.data(), data.size() );
    }

    for( const fs::path& p : pageFiles )
    {
        if( readFile( p.string().c_str(), data ) )
            kp_fab_input_add( in, fs::relative( p, dir, ec ).generic_string().c_str(), data.data(), data.size() );
    }

    kp_sch_doc* doc = kp_sch_doc_create( in, 0, aErr, aErrSize );
    kp_fab_input_free( in );
    return doc;
}


/// Every file below a folder, with paths from it.
static bool readFolder( const std::string& aFolder, kp_fab_input* aOut )
{
    namespace fs = std::filesystem;
    std::error_code          ec;
    std::vector<std::string> names;

    for( fs::recursive_directory_iterator it( aFolder, ec ), end; !ec && it != end; it.increment( ec ) )
    {
        if( it->is_regular_file() )
            names.push_back( fs::relative( it->path(), aFolder ).generic_u8string() );
    }

    std::sort( names.begin(), names.end() );

    for( const std::string& name : names )
    {
        std::string data;

        if( !readFile( ( aFolder + "/" + name ).c_str(), data ) )
            return false;

        kp_fab_input_add( aOut, name.c_str(), data.data(), data.size() );
    }

    return !ec && !names.empty();
}


/// kpcli project pack <folder> <out.netloom> | unpack <file> <folder> | check <folder or file>
static int cmdProject( int argc, char** argv )
{
    const std::string what = argv[0];
    char              err[512] = { 0 };
    std::string       data;
    kp_fab_input*     files = nullptr;

    if( std::filesystem::is_directory( argv[1] ) )
    {
        files = kp_fab_input_new();

        if( !readFolder( argv[1], files ) )
        {
            fprintf( stderr, "cannot read %s\n", argv[1] );
            kp_fab_input_free( files );
            return 1;
        }
    }
    else if( !readFile( argv[1], data ) || !( files = kp_project_unpack( data.data(), data.size(), err, sizeof( err ) ) ) )
    {
        printf( "refused: %s\n", err );
        return 1;
    }

    int result = 0;

    if( what == "check" )
    {
        printf( "%s\n", kp_project_check( files ) );
    }
    else if( what == "pack" && argc >= 3 )
    {
        size_t      length = 0;
        const char* packed = kp_project_pack( files, "2026-01-02T03:04:06", &length, err, sizeof( err ) );

        if( packed )
            std::ofstream( argv[2], std::ios::binary ).write( packed, (std::streamsize) length );
        else
            fprintf( stderr, "%s\n", err );

        result = packed ? 0 : 1;
    }
    else if( what == "unpack" && argc >= 3 )
    {
        for( int32_t i = 0; i < kp_fab_input_count( files ); ++i )
        {
            size_t                      length = 0;
            const char*                 content = kp_fab_input_data( files, i, &length );
            const std::filesystem::path path = std::filesystem::path( argv[2] ) / std::filesystem::u8path( kp_fab_input_name( files, i ) );

            std::filesystem::create_directories( path.parent_path() );
            std::ofstream( path, std::ios::binary ).write( content, (std::streamsize) length );
        }
    }

    kp_fab_input_free( files );
    return result;
}


/// kpcli newproject <folder> <name>: writes the files of a new project into the folder.
static int cmdNewProject( const char* aFolder, const char* aName )
{
    kp_fab_input* files = kp_project_new( aName, "Project" );

    for( int32_t i = 0; i < kp_fab_input_count( files ); ++i )
    {
        size_t                      length = 0;
        const char*                 content = kp_fab_input_data( files, i, &length );
        const std::filesystem::path path = std::filesystem::path( aFolder ) / std::filesystem::u8path( kp_fab_input_name( files, i ) );

        std::filesystem::create_directories( path.parent_path() );
        std::ofstream( path, std::ios::binary ).write( content, (std::streamsize) length );
        printf( "%s\n", kp_fab_input_name( files, i ) );
    }

    kp_fab_input_free( files );
    return 0;
}


/// kpcli newprojecttest <symbols.kicad_sym> <footprint.kicad_mod>: a project from scratch, parts placed on
/// its sheet, the board's layers and outline, and the parts put on the board.
static int cmdNewProjectTest( const char* aSymbols, const char* aFootprint )
{
    int  failed = 0;
    char err[512] = { 0 };

    auto check = [&]( bool aOk, const std::string& aWhat )
    {
        if( !aOk )
        {
            printf( "FAILED: %s %s\n", aWhat.c_str(), err );
            ++failed;
        }
    };

    static const char* names[][2] = { { "Lamp", "Lamp" }, { "  my/board:2. ", "my_board_2" }, { "", "Proje" }, { "///", "Proje" },
                                      { "..", "Proje" }, { "\xC4\xB1\xC5\x9F\xC4\xB1k", "\xC4\xB1\xC5\x9F\xC4\xB1k" }, { "a\"b\nc", "a_b_c" } };

    for( const auto& [typed, wanted] : names )
    {
        kp_fab_input*     files = kp_project_new( typed, "Proje" );
        const std::string got = kp_fab_input_name( files, 0 );
        check( got == std::string( wanted ) + ".kicad_pro", "name [" + std::string( typed ) + "] gives [" + got + "]" );
        kp_fab_input_free( files );
    }

    // the board that a project with only its schematic still needs
    static const char* sheet_text = "(kicad_sch (version 20260101) (generator \"x\") (paper \"A4\") (lib_symbols))";
    static const char* root_text = "(kicad_sch (version 20260101) (generator \"x\") (paper \"A4\") (lib_symbols)"
                                   " (sheet (property \"Sheetfile\" \"a.kicad_sch\")))";
    static const std::vector<std::vector<std::string>> projects = {
        { "lamp.kicad_pcb", "a.kicad_sch", "lamp.kicad_sch" }, { "p/lamp.kicad_pcb", "p/a.kicad_sch", "p/lamp.kicad_sch" },
        { "p/lamp.kicad_pcb", "old/x.kicad_pro", "p/lamp.kicad_pro", "a.kicad_sch", "p/lamp.kicad_sch" },
        { "Desk v1.2.kicad_pcb", "Desk v1.2.kicad_pro", "a.kicad_sch", "lamp.kicad_sch" }, { "Project.kicad_pcb" } };

    for( const std::vector<std::string>& project : projects )
    {
        kp_fab_input* have = kp_fab_input_new();

        for( size_t i = 1; i < project.size(); ++i )
        {
            const std::string text = project[i].find( ".kicad_pro" ) != std::string::npos    ? "{}"
                                     : project[i].find( "lamp.kicad_sch" ) != std::string::npos ? root_text
                                                                                                 : sheet_text;
            kp_fab_input_add( have, project[i].c_str(), text.data(), text.size() );
        }

        size_t            size = 0;
        kp_fab_input*     made = kp_project_new_board( have );
        const std::string name = kp_fab_input_name( made, 0 );
        const char*       text = kp_fab_input_data( made, 0, &size );
        kp_board*         board = kp_board_load( text, size, err, sizeof( err ) );
        check( name == project[0], "the missing board [" + name + "] instead of [" + project[0] + "]" );
        check( board && kp_board_is_blank( board ), "the missing board is empty" );
        kp_board_free( board );
        kp_fab_input_free( made );
        kp_fab_input_free( have );
    }

    kp_fab_input* files = kp_project_new( "Lamp", "" );
    check( kp_fab_input_count( files ) == 3 && !*kp_project_check( files ), "three files that KiCad misses nothing in" );

    size_t        length = 0;
    const char*   text = kp_fab_input_data( files, 1, &length );
    kp_fab_input* sheets = kp_fab_input_new();
    kp_fab_input_add( sheets, kp_fab_input_name( files, 1 ), text, length );
    kp_board* sheet = kp_board_load_sch( sheets, 0, 0, err, sizeof( err ) );
    check( sheet && kp_board_is_blank( sheet ), "an empty schematic" );
    kp_board_free( sheet );

    // part after part at the same place: each one finds room beside the others
    std::string symbols;
    check( readFile( aSymbols, symbols ), "symbols to place" );
    kp_symlib*  lib = kp_symlib_open( symbols.data(), symbols.size(), err, sizeof( err ) );
    char*       symbol = kp_symlib_symbol( lib, 0, &length, err, sizeof( err ) );
    kp_sch_doc* sch = kp_sch_doc_create( sheets, 0, err, sizeof( err ) );

    for( int i = 0; i < 12; ++i )
    {
        sheet = kp_sch_doc_board( sch, 0, err, sizeof( err ) );
        check( symbol && kp_sch_edit_add_symbol( sch, sheet, "Parts", symbol, length, 1, 148.59, 105.41, 1, i % 4 * 90, "",
                                                 nullptr, 0, err, sizeof( err ) ),
               "place symbol " + std::to_string( i + 1 ) );
        kp_board_free( sheet );
    }

    sheet = kp_sch_doc_board( sch, 0, err, sizeof( err ) );
    const int32_t count = kp_board_footprint_count( sheet );
    check( count == 12 && !kp_board_is_blank( sheet ), "twelve symbols" );
    std::vector<std::array<double, 4>> boxes;

    for( int32_t i = 0; i < count; ++i )
    {
        kp_item item {};
        item.type = KP_ITEM_SCH_SYMBOL;
        item.index = i;
        item.net = -1;
        std::array<double, 4> a {};
        check( kp_board_item_bounds( sheet, &item, 0, &a[0], &a[1], &a[2], &a[3] ) != 0, "the symbol's place" );

        for( const std::array<double, 4>& b : boxes )
            check( a[0] >= b[2] || a[2] <= b[0] || a[1] >= b[3] || a[3] <= b[1], "symbol " + std::to_string( i + 1 ) + " lies on another" );

        boxes.push_back( a );
    }

    check( count > 0 && boxes[0][0] < 148.59 && boxes[0][2] > 148.59, "the first one in the middle" );

    for( int32_t i = 0; i < count; ++i )
    {
        check( kp_sch_edit_set_field( sch, sheet, i, "Footprint", "Test:Test_DIP", err, sizeof( err ) ) != 0, "choose a footprint" );
        kp_board_free( sheet );
        sheet = kp_sch_doc_board( sch, 0, err, sizeof( err ) );
    }

    // on a board of its size, on a wide one, and on one without an outline
    std::string footprint;
    check( readFile( aFootprint, footprint ), "a footprint to place" );

    for( double side : { 30.0, 200.0, 0.0 } )
    {
        const std::string what = " on a board of " + std::to_string( (int) side ) + " mm";
        text = kp_fab_input_data( files, 2, &length );
        kp_doc*   pcb = kp_doc_create( text, length, err, sizeof( err ) );
        kp_board* board = kp_board_load_doc( pcb, err, sizeof( err ) );

        if( side > 0 )
        {
            check( kp_edit_start_board( pcb, board, 2, side, 30, err, sizeof( err ) ) != 0, "start the board" );
            kp_board_free( board );
            board = kp_board_load_doc( pcb, err, sizeof( err ) );
        }

        kp_pcb_update* update = kp_sch_pcb_plan( sheet, board );
        kp_pcb_update_set_footprint( update, board, "Test:Test_DIP", footprint.data(), footprint.size() );
        check( kp_edit_apply_pcb_update( pcb, board, update, err, sizeof( err ) ) != 0, "put the parts" + what );
        kp_pcb_update_free( update );
        kp_board_free( board );
        board = kp_board_load_doc( pcb, err, sizeof( err ) );
        check( kp_board_footprint_count( board ) == count, "every part" + what );
        boxes.clear();

        for( int32_t i = 0; i < kp_board_footprint_count( board ); ++i )
        {
            kp_item item {};
            item.type = KP_ITEM_FOOTPRINT;
            item.index = i;
            item.net = -1;
            std::array<double, 4> a {};
            check( kp_board_item_bounds( board, &item, 0, &a[0], &a[1], &a[2], &a[3] ) != 0, "the part's place" );

            for( const std::array<double, 4>& b : boxes )
                check( a[0] >= b[2] || a[2] <= b[0] || a[1] >= b[3] || a[3] <= b[1], "part " + std::to_string( i + 1 ) + " lies on another" + what );

            check( side <= 0 || a[1] > 105 + 15, "part " + std::to_string( i + 1 ) + " below the outline" + what );
            boxes.push_back( a );
        }

        kp_board_free( board );
        kp_doc_free( pcb );
    }

    kp_board_free( sheet );
    kp_sch_doc_free( sch );
    kp_libpack_text_free( symbol );
    kp_symlib_free( lib );
    kp_fab_input_free( sheets );

    text = kp_fab_input_data( files, 2, &length );
    kp_doc* doc = kp_doc_create( text, length, err, sizeof( err ) );

    for( int layers : { 6, 4, 2 } )
    {
        kp_board* board = kp_board_load_doc( doc, err, sizeof( err ) );
        kp_stats  s {};
        kp_board_stats( board, &s );
        check( board && kp_board_is_blank( board ) && s.copper_layers == 2, "an empty board" );
        check( kp_edit_start_board( doc, board, layers, 50, 30, err, sizeof( err ) ) != 0, "start the board" );

        kp_board* started = kp_board_load_doc( doc, err, sizeof( err ) );
        kp_board_stats( started, &s );
        check( started && !kp_board_is_blank( started ) && s.copper_layers == layers && std::fabs( s.width_mm - 50 ) < 0.1
                       && std::fabs( s.height_mm - 30 ) < 0.1,
               "layers and outline for " + std::to_string( layers ) );
        check( !kp_edit_start_board( doc, started, 2, 50, 30, err, sizeof( err ) ), "started only once" );
        check( kp_doc_undo( doc ) && !kp_doc_can_undo( doc ), "one step back" );
        kp_board_free( board );
        kp_board_free( started );
    }

    kp_doc_free( doc );
    kp_fab_input_free( files );
    printf( failed ? "%d checks failed\n" : "new project ok\n", failed );
    return failed ? 1 : 0;
}


/// kpcli projecttest <folder>: a project goes into one file and comes back byte for byte, and what is
/// not whole or reaches out of its folder is refused.
static int cmdProjectTest( char** argv )
{
    char          err[512] = { 0 };
    size_t        length = 0;
    int           bad = 0;
    kp_fab_input* files = kp_fab_input_new();

    auto expect = [&]( bool aOk, const std::string& aWhat )
    {
        printf( "%s: %s\n", aOk ? "ok" : "FAILED", aWhat.c_str() );
        bad += aOk ? 0 : 1;
    };

    if( !readFolder( argv[0], files ) )
        return 1;

    const std::string binary( "\0\1\2\xff\r\n\0", 7 );
    kp_fab_input_add( files, "lib.pretty/\xc5\x9f\xc4\xb1 ().kicad_mod", binary.data(), binary.size() );
    kp_fab_input_add( files, "empty.txt", "", 0 );

    auto pack = [&]( kp_fab_input* aFiles )
    {
        const char* p = kp_project_pack( aFiles, "2026-01-02T03:04:06", &length, err, sizeof( err ) );
        return p ? std::string( p, length ) : std::string();
    };
    auto refused = [&]( const std::string& aZip )
    {
        kp_fab_input* f = kp_project_unpack( aZip.data(), aZip.size(), err, sizeof( err ) );
        kp_fab_input_free( f );
        return !f && err[0];
    };

    const std::string zip = pack( files );
    kp_fab_input*     back = kp_project_unpack( zip.data(), zip.size(), err, sizeof( err ) );
    const int32_t     count = kp_fab_input_count( files );
    bool              same = back && kp_fab_input_count( back ) == count;

    for( int32_t i = 0; same && i < count; ++i )
    {
        size_t      a = 0, b = 0;
        const char* da = kp_fab_input_data( files, i, &a );
        const char* db = kp_fab_input_data( back, i, &b );
        same = std::string( kp_fab_input_name( files, i ) ) == kp_fab_input_name( back, i ) && a == b && !memcmp( da, db, a );
    }

    expect( same, std::to_string( count ) + " files come back byte for byte" );
    expect( pack( files ) == zip, "the same files give the same archive" );

    // every kind of damage: a byte changed anywhere in the headers or the data, a cut end
    int missed = 0;

    for( size_t p = 0; p < zip.size(); p += std::max<size_t>( 1, zip.size() / 700 ) )
    {
        std::string hurt = zip;
        hurt[p] = char( hurt[p] ^ 0x41 );
        kp_fab_input* f = kp_project_unpack( hurt.data(), hurt.size(), err, sizeof( err ) );

        // a changed date, attribute or name is not damage of a file; changed contents are
        for( int32_t i = 0; f && i < kp_fab_input_count( f ); ++i )
        {
            size_t      a = 0, b = 0;
            const char* df = kp_fab_input_data( f, i, &a );
            bool        known = false;

            for( int32_t k = 0; k < count && !known; ++k )
            {
                const char* dk = kp_fab_input_data( files, k, &b );
                known = a == b && !memcmp( df, dk, a );
            }

            // the manifest under another name is the only other file there is
            missed += known || std::string( df, a ).find( "\"format\"" ) != std::string::npos ? 0 : 1;
        }

        kp_fab_input_free( f );
    }

    expect( missed == 0, "no damaged contents are taken for whole" );
    expect( refused( zip.substr( 0, zip.size() - 1 ) ) && refused( zip.substr( 0, zip.size() / 2 ) ) && refused( "" ), "a cut file is refused" );

    // paths that would leave the folder; same length, so the archive stays whole otherwise
    for( const char* evil : { "../a.kicad_sch", "/ab/.kicad_sch", "a/../b.kicad_s", "C:/abc.kicad_s", "..\\a.kicad_sch" } )
    {
        kp_fab_input* one = kp_fab_input_new();
        kp_fab_input_add( one, "xx/x.kicad_sch", "(kicad_sch)", 11 );
        kp_fab_input_add( one, "y.kicad_sch", "(kicad_sch)", 11 );
        std::string z = pack( one );

        for( size_t p = z.find( "xx/x.kicad_sch" ); p != std::string::npos; p = z.find( "xx/x.kicad_sch" ) )
            z.replace( p, 14, evil );

        expect( refused( z ), std::string( "refused: " ) + evil );
        kp_fab_input_free( one );
    }

    // sizes that would fill the memory
    std::string bomb = zip;

    for( size_t p = bomb.find( "PK\x01\x02" ); p != std::string::npos; p = bomb.find( "PK\x01\x02", p + 4 ) )
        bomb.replace( p + 24, 4, "\xff\xff\xff\x7f" );

    expect( refused( bomb ), "refused: sizes that cannot be" );

    // a zipped folder, a manifest from the future
    kp_fab_input* nested = kp_fab_input_new();
    kp_fab_input_add( nested, "top/a.kicad_sch", "(kicad_sch)", 11 );
    kp_fab_input_add( nested, "top/sub/b.kicad_sch", "(kicad_sch)", 11 );
    std::string   z = pack( nested );
    kp_fab_input* flat = kp_project_unpack( z.data(), z.size(), err, sizeof( err ) );
    expect( flat && !strcmp( kp_fab_input_name( flat, 0 ), "a.kicad_sch" ) && !strcmp( kp_fab_input_name( flat, 1 ), "sub/b.kicad_sch" ),
            "the folder around everything goes" );
    kp_fab_input_free( flat );
    kp_fab_input_free( nested );
    kp_fab_input_free( back );
    kp_fab_input_free( files );
    return bad ? 1 : 0;
}


/// kpcli unsaved <board> <schematic> <footprint>: work of an earlier session is modified until it is
/// saved, whatever is undone, and its text is the one that was kept.
static int cmdUnsaved( char** argv )
{
    std::string data;
    char        err[512] = { 0 };
    size_t      length = 0;
    int         bad = 0;

    auto expect = [&]( bool aOk, const char* aWhat )
    {
        printf( "%s: %s\n", aOk ? "ok" : "FAILED", aWhat );
        bad += aOk ? 0 : 1;
    };

    if( !readFile( argv[0], data ) )
        return 1;

    if( kp_doc* doc = kp_doc_create( data.data(), data.size(), err, sizeof( err ) ) )
    {
        kp_board* b = kp_board_load_doc( doc, err, sizeof( err ) );

        expect( !kp_doc_modified( doc ), "a board just opened is not modified" );
        kp_doc_mark_unsaved( doc );
        expect( kp_doc_modified( doc ) && !kp_doc_can_undo( doc ), "a recovered board is modified, with nothing to undo" );

        const char* text = kp_doc_text( doc, &length );
        expect( std::string( text, length ) == data, "its text is the kept one" );

        expect( b && kp_edit_rotate_footprint( doc, b, 0, 90, err, sizeof( err ) ), "it can be edited" );
        expect( kp_doc_undo( doc ) && kp_doc_modified( doc ), "undo does not make it saved" );
        kp_doc_mark_saved( doc );
        expect( !kp_doc_modified( doc ), "saving does" );
        kp_board_free( b );
        kp_doc_free( doc );
    }
    else
    {
        expect( false, err );
    }

    if( kp_sch_doc* doc = loadSchDoc( argv[1], err, sizeof( err ) ) )
    {
        const int32_t last = kp_sch_doc_file_count( doc ) - 1;

        expect( !kp_sch_doc_modified( doc ), "a schematic just opened is not modified" );
        kp_sch_doc_mark_unsaved( doc, last );
        expect( kp_sch_doc_modified( doc ) && kp_sch_doc_file_modified( doc, last ), "a recovered sheet is modified" );
        expect( last < 1 || !kp_sch_doc_file_modified( doc, 0 ), "the other sheets are not" );
        kp_sch_doc_mark_saved( doc, -1 );
        expect( !kp_sch_doc_modified( doc ), "saving makes it saved" );
        kp_sch_doc_free( doc );
    }
    else
    {
        expect( false, err );
    }

    if( !readFile( argv[2], data ) )
        return 1;

    if( kp_part* part = kp_part_open( KP_PART_FOOTPRINT, data.data(), data.size(), "", err, sizeof( err ) ) )
    {
        expect( !kp_part_modified( part ), "a footprint just opened is not modified" );
        kp_part_mark_unsaved( part );
        expect( kp_part_modified( part ) != 0, "a recovered footprint is modified" );
        kp_part_mark_saved( part );
        expect( !kp_part_modified( part ), "saving makes it saved" );
        kp_part_free( part );
    }
    else
    {
        expect( false, err );
    }

    return bad ? 1 : 0;
}


static bool parseSchItemsSpec( kp_board* b, const std::string& aSpec, std::vector<kp_item>& aOut )
{
    aOut.clear();

    if( aSpec.rfind( "since:", 0 ) == 0 )
    {
        const int            first = atoi( aSpec.c_str() + 6 );
        const int32_t        total = kp_board_items_since( b, first, nullptr, 0 );
        std::vector<kp_item> hits( (size_t) std::max<int32_t>( 0, total ) );

        if( total > 0 )
            kp_board_items_since( b, first, hits.data(), total );

        aOut = std::move( hits );
        return !aOut.empty();
    }

    if( aSpec.rfind( "rect:", 0 ) == 0 )
    {
        double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        char   mode[16] = {};

        if( sscanf( aSpec.c_str() + 5, "%lf:%lf:%lf:%lf:%15s", &x0, &y0, &x1, &y1, mode ) != 5 )
            return false;

        const bool           inside = ( !strcmp( mode, "inside" ) || !strcmp( mode, "in" ) );
        const int32_t        total = kp_sch_pick_rect_impl( b, x0, y0, x1, y1, inside ? 1 : 0, nullptr, 0, 0, 0,
                                                            nullptr, 0 );
        std::vector<kp_item> hits( (size_t) std::max<int32_t>( 0, total ) );

        if( total > 0 )
            kp_sch_pick_rect_impl( b, x0, y0, x1, y1, inside ? 1 : 0, nullptr, 0, 0, 0, hits.data(), total );

        aOut = std::move( hits );
        return !aOut.empty();
    }

    static const std::pair<const char*, int> kinds[] = {
        { "symbol", KP_ITEM_SCH_SYMBOL },     { "pin", KP_ITEM_SCH_PIN },       { "wire", KP_ITEM_SCH_WIRE },
        { "junction", KP_ITEM_SCH_JUNCTION }, { "label", KP_ITEM_SCH_LABEL },   { "sheet", KP_ITEM_SCH_SHEET },
        { "note", KP_ITEM_SCH_NOTE },         { "sheetpin", KP_ITEM_SCH_SHEET_PIN }
    };

    size_t start = 0;

    while( start <= aSpec.size() )
    {
        size_t      plus = aSpec.find( '+', start );
        std::string one = aSpec.substr( start, plus == std::string::npos ? std::string::npos : plus - start );
        start = plus == std::string::npos ? aSpec.size() + 1 : plus + 1;
        size_t      sep = one.find_first_of( ":@" );
        int         type = 0;

        for( const auto& k : kinds )
        {
            if( sep != std::string::npos && one.compare( 0, sep, k.first ) == 0 && strlen( k.first ) == sep )
                type = k.second;
        }

        if( type && one[sep] == ':' )
        {
            aOut.push_back( { type, atoi( one.c_str() + sep + 1 ), -1, 0, -1 } );
            continue;
        }

        if( type && one[sep] == '@' )
        {
            double  x = 0, y = 0;
            kp_item hits[32];
            sscanf( one.c_str() + sep + 1, "%lf,%lf", &x, &y );
            int  n = kp_board_pick( b, x, y, 0.05, nullptr, 0, 0, 0, hits, 32 );
            bool found = false;

            for( int k = 0; k < n && !found; ++k )
            {
                if( hits[k].type == type )
                {
                    aOut.push_back( hits[k] );
                    found = true;
                }
            }

            if( !found )
                return false;

            continue;
        }

        int match = -1;

        for( int f = 0; f < kp_board_footprint_count( b ); ++f )
        {
            if( one == kp_board_footprint_ref( b, f ) )
                match = f;
        }

        if( match < 0 )
            return false;

        aOut.push_back( { KP_ITEM_SCH_SYMBOL, match, -1, 0, -1 } );
    }

    return !aOut.empty();
}


/// kpcli schcopy <root.kicad_sch> <sheet> <spec> <x> <y> <out.txt>
static int cmdSchCopy( int argc, char** argv )
{
    if( argc < 6 )
    {
        fprintf( stderr, "usage: kpcli schcopy <root.kicad_sch> <sheet> <spec> <x> <y> <out.txt>\n" );
        return 2;
    }

    const char* rootPath = argv[0];
    const int   sheet = atoi( argv[1] );
    const char* spec = argv[2];
    const double x = atof( argv[3] );
    const double y = atof( argv[4] );
    const char* outPath = argv[5];

    char        err[512] = { 0 };
    kp_sch_doc* doc = loadSchDoc( rootPath, err, sizeof( err ) );

    if( !doc )
    {
        fprintf( stderr, "%s: %s\n", rootPath, err );
        return 1;
    }

    kp_board* b = kp_sch_doc_board( doc, sheet, err, sizeof( err ) );

    if( !b )
    {
        fprintf( stderr, "%s: sheet %d: %s\n", rootPath, sheet, err );
        kp_sch_doc_free( doc );
        return 1;
    }

    std::vector<kp_item> sel;

    if( !parseSchItemsSpec( b, spec, sel ) || sel.empty() )
    {
        fprintf( stderr, "no items matched %s\n", spec );
        kp_board_free( b );
        kp_sch_doc_free( doc );
        return 1;
    }

    size_t      len = 0;
    const char* clip = kp_sch_doc_copy( doc, b, sel.data(), (int32_t) sel.size(), x, y, &len );

    if( !clip || len == 0 )
    {
        fprintf( stderr, "copy failed\n" );
        kp_board_free( b );
        kp_sch_doc_free( doc );
        return 1;
    }

    std::ofstream out( outPath, std::ios::binary );

    if( !out )
    {
        fprintf( stderr, "cannot write %s\n", outPath );
        kp_board_free( b );
        kp_sch_doc_free( doc );
        return 1;
    }

    out.write( clip, (std::streamsize) len );
    out.close();
    printf( "copied %zu items (%zu bytes, kind=%d) to %s\n", sel.size(), len, kp_clipboard_kind( clip, len ), outPath );

    kp_board_free( b );
    kp_sch_doc_free( doc );
    return 0;
}


/*
 * Schematic edits through kp_sch_doc, as the app makes them:
 *   kpcli schedit <root.kicad_sch> <outdir> [--all] [--sheet N] ops...
 *   ops: move ITEM DX DY | drag ITEM DX DY | rotate ITEM | mirror ITEM x|y | delete ITEM |
 *        field REF NAME VALUE | labeltext ITEM TEXT | label X Y TEXT [global|hier] [ANGLE] |
 *        wire X1 Y1 X2 Y2 [X3 Y3 ...] | junction X Y | noconnect X Y |
 *        symbol LIB.kicad_sym NAME X Y [ANGLE [UNIT [REF]]] | annotate [x|y] [reset] |
 *        paste CLIP.txt X Y | route X0 Y0 X1 Y1 ... (pencil stroke: preview, then add) |
 *        bus X1 Y1 X2 Y2 ... | busentry X Y DX DY | unfold ITEM X Y NET[,NET ...] SIDEX SIDEY |
 *        addsheet X Y W H NAME [FILE|-] | sheetname ITEM NAME | sheetpins ITEM | labelshape ITEM 0..4 |
 *        sheet N | undo | redo | save DIR (all files as they are now, to outdir/DIR)
 *   ITEM: a symbol reference ("R1", "U2A"), KIND:INDEX or KIND@X,Y (the item of that kind
 *        picked there) with KIND symbol, pin, wire, junction, label, sheet, note, sheetpin;
 *        several items joined with "+".
 * Changed files (all schematic files with --all) are written to outdir under their relative
 * names; the edited project must load again.
 */
static int cmdSchEdit( int argc, char** argv )
{
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path        outDir = argv[1];
    bool            all = false;
    int             sheet = 0;

    char        err[512] = { 0 };
    kp_sch_doc* doc = loadSchDoc( argv[0], err, sizeof( err ) );

    if( !doc )
    {
        fprintf( stderr, "%s: %s\n", argv[0], err );
        return 1;
    }

    int i = 2;

    for( ; i < argc && argv[i][0] == '-' && argv[i][1] == '-'; ++i )
    {
        if( !strcmp( argv[i], "--all" ) )
            all = true;
        else if( !strcmp( argv[i], "--sheet" ) && i + 1 < argc )
            sheet = atoi( argv[++i] );
    }

    kp_board* b = kp_sch_doc_board( doc, sheet, err, sizeof( err ) );

    if( !b )
    {
        fprintf( stderr, "%s\n", err );
        kp_sch_doc_free( doc );
        return 1;
    }

    auto isNum = []( const char* s )
    {
        char* e = nullptr;
        strtod( s, &e );
        return e && e != s && *e == 0;
    };

    auto items = [&]( const std::string& aSpec, std::vector<kp_item>& aOut )
    {
        return parseSchItemsSpec( b, aSpec, aOut );
    };

    // the schematic files to a folder under their relative names: all of them or the changed ones
    auto writeFiles = [&]( const fs::path& aDir, bool aAll )
    {
        for( int f = 0; f < kp_sch_doc_file_count( doc ); ++f )
        {
            if( !aAll && !kp_sch_doc_file_modified( doc, f ) )
                continue;

            size_t      len = 0;
            const char* text = kp_sch_doc_file_text( doc, f, &len );
            fs::path    out = aDir / kp_sch_doc_file_name( doc, f );
            fs::create_directories( out.parent_path(), ec );
            std::ofstream o( out, std::ios::binary );
            o.write( text, (std::streamsize) len );
            printf( "wrote %s (%zu bytes%s)\n", out.string().c_str(), len, kp_sch_doc_file_modified( doc, f ) ? ", modified" : "" );
        }
    };

    int failures = 0;

    while( i < argc )
    {
        std::string          op = argv[i++];
        std::vector<kp_item> sel;
        int                  ok = 0;
        std::string          desc = op;
        err[0] = 0;

        auto need = [&]( int n ) { return i + n <= argc; };

        if( ( op == "move" || op == "drag" ) && need( 3 ) )
        {
            desc += std::string( " " ) + argv[i] + " " + argv[i + 1] + " " + argv[i + 2];
            ok = items( argv[i], sel ) && kp_sch_edit_move( doc, b, sel.data(), (int32_t) sel.size(), atof( argv[i + 1] ),
                                                            atof( argv[i + 2] ), op == "drag", err, sizeof( err ) );
            i += 3;
        }
        else if( op == "rotate" && need( 1 ) )
        {
            desc += std::string( " " ) + argv[i];
            ok = items( argv[i], sel ) && kp_sch_edit_rotate( doc, b, sel.data(), err, sizeof( err ) );
            i += 1;
        }
        else if( op == "mirror" && need( 2 ) )
        {
            desc += std::string( " " ) + argv[i] + " " + argv[i + 1];
            ok = items( argv[i], sel ) && kp_sch_edit_mirror( doc, b, sel.data(), argv[i + 1][0] == 'x', err, sizeof( err ) );
            i += 2;
        }
        else if( op == "rotateitems" && need( 1 ) )
        {
            // several items turned together, about their middle (KiCad's rotate of a selection)
            desc += std::string( " " ) + argv[i];
            ok = items( argv[i], sel ) && kp_sch_edit_rotate_items( doc, b, sel.data(), (int32_t) sel.size(), err,
                                                                   sizeof( err ) );
            i += 1;
        }
        else if( op == "mirroritems" && need( 2 ) )
        {
            desc += std::string( " " ) + argv[i] + " " + argv[i + 1];
            ok = items( argv[i], sel ) && kp_sch_edit_mirror_items( doc, b, sel.data(), (int32_t) sel.size(),
                                                                   argv[i + 1][0] == 'x', err, sizeof( err ) );
            i += 2;
        }
        else if( op == "delete" && need( 1 ) )
        {
            desc += std::string( " " ) + argv[i];
            ok = items( argv[i], sel ) && kp_sch_edit_delete( doc, b, sel.data(), (int32_t) sel.size(), err, sizeof( err ) );
            i += 1;
        }
        else if( op == "field" && need( 3 ) )
        {
            desc += std::string( " " ) + argv[i] + " " + argv[i + 1] + "=" + argv[i + 2];
            ok = items( argv[i], sel ) && sel[0].type == KP_ITEM_SCH_SYMBOL
                 && kp_sch_edit_set_field( doc, b, sel[0].index, argv[i + 1], argv[i + 2], err, sizeof( err ) );
            i += 3;
        }
        else if( op == "labeltext" && need( 2 ) )
        {
            desc += std::string( " " ) + argv[i] + " " + argv[i + 1];
            ok = items( argv[i], sel ) && sel[0].type == KP_ITEM_SCH_LABEL
                 && kp_sch_edit_set_label_text( doc, b, sel[0].index, argv[i + 1], err, sizeof( err ) );
            i += 2;
        }
        else if( op == "label" && need( 3 ) )
        {
            double      x = atof( argv[i] ), y = atof( argv[i + 1] );
            std::string text = argv[i + 2];
            int         kind = KP_SCH_LABEL_LOCAL, angle = 0;
            i += 3;

            if( i < argc && ( !strcmp( argv[i], "global" ) || !strcmp( argv[i], "hier" ) || !strcmp( argv[i], "local" ) ) )
            {
                kind = !strcmp( argv[i], "global" ) ? KP_SCH_LABEL_GLOBAL : !strcmp( argv[i], "hier" ) ? KP_SCH_LABEL_HIERARCHICAL : KP_SCH_LABEL_LOCAL;
                ++i;
            }

            if( i < argc && isNum( argv[i] ) )
                angle = atoi( argv[i++] );

            desc += " " + text;
            ok = kp_sch_edit_add_label( doc, b, x, y, text.c_str(), kind, angle, err, sizeof( err ) );
        }
        else if( op == "busentry" && need( 4 ) )
        {
            desc += std::string( " " ) + argv[i] + "," + argv[i + 1];
            ok = kp_sch_edit_add_bus_entry( doc, b, atof( argv[i] ), atof( argv[i + 1] ), atof( argv[i + 2] ),
                                            atof( argv[i + 3] ), err, sizeof( err ) );
            i += 4;
        }
        else if( op == "unfold" && need( 6 ) )
        {
            desc += std::string( " " ) + argv[i] + " " + argv[i + 3];
            ok = items( argv[i], sel ) && sel[0].type == KP_ITEM_SCH_WIRE;

            if( ok )
            {
                desc += " of";

                for( int32_t k = 0; k < kp_sch_bus_net_count( b, sel[0].index ); ++k )
                    desc += std::string( " " ) + kp_sch_bus_net( b, sel[0].index, k );

                std::string nets = argv[i + 3];
                std::replace( nets.begin(), nets.end(), ',', '\n' );
                ok = kp_sch_edit_unfold_bus( doc, b, sel[0].index, atof( argv[i + 1] ), atof( argv[i + 2] ), nets.c_str(),
                                             atoi( argv[i + 4] ), atoi( argv[i + 5] ), err, sizeof( err ) );
            }

            i += 6;
        }
        else if( op == "addsheet" && need( 6 ) )
        {
            desc += std::string( " " ) + argv[i + 4];
            ok = kp_sch_edit_add_sheet( doc, b, atof( argv[i] ), atof( argv[i + 1] ), atof( argv[i + 2] ),
                                        atof( argv[i + 3] ), argv[i + 4], strcmp( argv[i + 5], "-" ) ? argv[i + 5] : "", err,
                                        sizeof( err ) );
            i += 6;
        }
        else if( op == "page" && need( 2 ) )
        {
            // page one|all "paper=A3;title=..."
            PageSpec page( b, argv[i + 1] );
            desc += std::string( " " ) + argv[i] + " " + argv[i + 1];
            ok = kp_sch_edit_set_page( doc, b, page.texts, page.width, page.height, !strcmp( argv[i], "all" ), err, sizeof( err ) );
            i += 2;
        }
        else if( op == "sheetname" && need( 2 ) )
        {
            desc += std::string( " " ) + argv[i] + " " + argv[i + 1];
            ok = items( argv[i], sel ) && sel[0].type == KP_ITEM_SCH_SHEET
                 && kp_sch_edit_set_sheet_name( doc, b, sel[0].index, argv[i + 1], err, sizeof( err ) );
            i += 2;
        }
        else if( op == "sheetpins" && need( 1 ) )
        {
            int32_t added = 0;
            ok = items( argv[i], sel ) && sel[0].type == KP_ITEM_SCH_SHEET;
            const int32_t missing = ok ? kp_sch_sheet_missing_pins( b, sel[0].index ) : 0;
            ok = ok && kp_sch_edit_import_sheet_pins( doc, b, sel[0].index, &added, err, sizeof( err ) );
            desc += std::string( " " ) + argv[i] + " " + std::to_string( added ) + "/" + std::to_string( missing );
            i += 1;
        }
        else if( op == "labelshape" && need( 2 ) )
        {
            desc += std::string( " " ) + argv[i] + " " + argv[i + 1];
            ok = items( argv[i], sel ) && sel[0].type == KP_ITEM_SCH_LABEL
                 && kp_sch_edit_set_label_shape( doc, b, sel[0].index, atoi( argv[i + 1] ), err, sizeof( err ) );
            i += 2;
        }
        else if( op == "wire" || op == "route" || op == "bus" )
        {
            std::vector<double> xy;

            while( i < argc && isNum( argv[i] ) )
                xy.push_back( atof( argv[i++] ) );

            char buf[64];

            for( size_t k = 0; k + 1 < xy.size(); k += 2 )
            {
                snprintf( buf, sizeof( buf ), " %g,%g", xy[k], xy[k + 1] );
                desc += buf;
            }

            if( op == "route" )
            {
                double out[8];
                int    sk = 0, ek = 0;
                int    n = kp_sch_edit_route( b, xy.data(), (int32_t) xy.size() / 2, 1.27, 1.0, out, 4, &sk, &ek );
                desc += " ->";

                for( int k = 0; k < n; ++k )
                {
                    snprintf( buf, sizeof( buf ), " %g,%g", out[2 * k], out[2 * k + 1] );
                    desc += buf;
                }

                snprintf( buf, sizeof( buf ), " [start %d end %d]", sk, ek );
                desc += buf;
                xy.assign( out, out + 2 * std::min( n, 4 ) );
            }

            ok = xy.size() >= 4
                 && ( op == "bus" ? kp_sch_edit_add_bus( doc, b, xy.data(), (int32_t) xy.size() / 2, err, sizeof( err ) )
                                  : kp_sch_edit_add_wire( doc, b, xy.data(), (int32_t) xy.size() / 2, err, sizeof( err ) ) );
        }
        else if( ( op == "junction" || op == "noconnect" || op == "snapjunction" || op == "snapnoconnect" )
                 && need( 2 ) )
        {
            double x = atof( argv[i] ), y = atof( argv[i + 1] );
            desc += std::string( " " ) + argv[i] + "," + argv[i + 1];

            // the app's tap: snap to the nearest connection point first (1 mm, as kp_sch_edit_route here)
            if( op == "snapjunction" || op == "snapnoconnect" )
            {
                char buf[64];
                int  kind = kp_sch_snap( b, x, y, 1.27, 1.0, &x, &y );
                snprintf( buf, sizeof( buf ), " -> %g,%g [kind %d]", x, y, kind );
                desc += buf;
            }

            ok = ( op == "junction" || op == "snapjunction" ) ? kp_sch_edit_add_junction( doc, b, x, y, err, sizeof( err ) )
                                                               : kp_sch_edit_add_no_connect( doc, b, x, y, err, sizeof( err ) );
            i += 2;
        }
        else if( ( op == "symbol" || op == "placesymbol" ) && need( 4 ) )
        {
            const fs::path    file = argv[i];
            const std::string name = argv[i + 1];
            const double      x = atof( argv[i + 2] ), y = atof( argv[i + 3] );
            int               angle = 0, unit = 1;
            std::string       ref, text;
            char              placed[64] = { 0 };
            i += 4;

            if( i < argc && isNum( argv[i] ) )
                angle = atoi( argv[i++] );

            if( i < argc && isNum( argv[i] ) )
            {
                unit = atoi( argv[i++] );

                // "U3" or "U?", not the next op
                if( i < argc && std::string( argv[i] ).find_first_of( "0123456789?" ) != std::string::npos )
                    ref = argv[i++];
            }

            desc += " " + name;
            ok = readFile( file.string().c_str(), text );
            kp_symlib* lib = ok ? kp_symlib_open( text.data(), text.size(), err, sizeof( err ) ) : nullptr;
            int32_t    index = kp_symlib_count( lib ) - 1;

            while( index >= 0 && name != kp_symlib_name( lib, index ) )
                --index;

            size_t length = 0;
            char*  one = kp_symlib_symbol( lib, index, &length, err, sizeof( err ) );
            ok = one && kp_sch_edit_add_symbol( doc, b, file.stem().string().c_str(), one, length, unit, x, y,
                                                op == "placesymbol", angle, ref.c_str(), placed, sizeof( placed ), err, sizeof( err ) );
            desc += std::string( " = " ) + placed;
            kp_libpack_text_free( one );
            kp_symlib_free( lib );
        }
        else if( op == "annotate" )
        {
            int32_t order = 0;
            int32_t reset = 0;

            if( i < argc && ( !strcmp( argv[i], "x" ) || !strcmp( argv[i], "y" ) ) )
            {
                order = !strcmp( argv[i], "y" ) ? 1 : 0;
                desc += std::string( " " ) + argv[i++];
            }

            if( i < argc && !strcmp( argv[i], "reset" ) )
            {
                reset = 1;
                desc += std::string( " " ) + argv[i++];
            }

            int32_t changed = 0;
            ok = kp_sch_edit_annotate( doc, b, order, reset, &changed, err, sizeof( err ) );
            desc += " (" + std::to_string( changed ) + " changed)";
        }
        else if( op == "paste" && need( 3 ) )
        {
            std::string clip;
            int32_t     first = -1;
            int32_t     added = 0;
            desc += std::string( " " ) + argv[i] + " " + argv[i + 1] + " " + argv[i + 2];

            if( !readFile( argv[i], clip ) )
                snprintf( err, sizeof( err ), "cannot read %s", argv[i] );
            else
                added = kp_sch_edit_paste( doc, b, clip.data(), clip.size(), atof( argv[i + 1] ), atof( argv[i + 2] ),
                                           &first, err, sizeof( err ) );

            ok = added > 0;
            desc += " (" + std::to_string( added ) + " items, first=" + std::to_string( first ) + ")";
            i += 3;

            if( ok )
                desc += std::string( " [" ) + kp_sch_doc_undo_label( doc ) + "]";

            printf( "%s: %s %s\n", desc.c_str(), ok ? "ok" : "FAILED", err );
            failures += !ok;

            kp_board* nb = kp_sch_doc_board( doc, sheet, err, sizeof( err ) );

            if( !nb )
            {
                fprintf( stderr, "rebuild failed: %s\n", err );
                return 1;
            }

            kp_board_free( b );
            b = nb;

            if( ok && first >= 0 )
            {
                const int32_t        total = kp_board_items_since( b, first, nullptr, 0 );
                std::vector<kp_item> pasted( (size_t) std::max<int32_t>( 0, total ) );

                if( total > 0 )
                    kp_board_items_since( b, first, pasted.data(), total );

                printf( "pasted %d item(s) since %d:\n", total, first );

                for( int32_t k = 0; k < total; ++k )
                    printItem( b, pasted[(size_t) k] );
            }

            continue;
        }
        else if( op == "sheet" && need( 1 ) )
        {
            sheet = atoi( argv[i++] );
            ok = 1;
        }
        else if( op == "save" && need( 1 ) )
        {
            desc += std::string( " " ) + argv[i];
            writeFiles( outDir / argv[i++], true );
            ok = 1;
        }
        else if( op == "undo" )
        {
            desc += std::string( " (" ) + kp_sch_doc_undo_label( doc ) + ")";
            ok = kp_sch_doc_undo( doc );
        }
        else if( op == "redo" )
        {
            desc += std::string( " (" ) + kp_sch_doc_redo_label( doc ) + ")";
            ok = kp_sch_doc_redo( doc );
        }
        else
        {
            fprintf( stderr, "bad op %s\n", op.c_str() );
            return 2;
        }

        if( ok && op != "undo" && op != "redo" && op != "sheet" && op != "save" )
            desc += std::string( " [" ) + kp_sch_doc_undo_label( doc ) + "]";

        printf( "%s: %s %s\n", desc.c_str(), ok ? "ok" : "FAILED", err );
        failures += !ok;

        // a fresh board of the edited document, as the app builds it
        kp_board* nb = kp_sch_doc_board( doc, sheet, err, sizeof( err ) );

        if( !nb )
        {
            fprintf( stderr, "rebuild failed: %s\n", err );
            return 1;
        }

        kp_board_free( b );
        b = nb;
    }

    // write the files, then the project must load again
    kp_fab_input* again = kp_fab_input_new();

    for( int f = 0; f < kp_sch_doc_file_count( doc ); ++f )
    {
        size_t      len = 0;
        const char* text = kp_sch_doc_file_text( doc, f, &len );
        kp_fab_input_add( again, kp_sch_doc_file_name( doc, f ), text, len );
    }

    writeFiles( outDir, all );
    kp_board* check = kp_board_load_sch( again, 0, 0, err, sizeof( err ) );
    kp_fab_input_free( again );

    if( !check )
    {
        fprintf( stderr, "edited schematic does not load: %s\n", err );
        return 1;
    }

    kp_board_free( check );
    kp_board_free( b );
    kp_sch_doc_free( doc );
    return failures ? 3 : 0;
}


/// kpcli convert <in.brd|in.sch> <outdir>: an Eagle board or schematic as KiCad 10 files.
static int cmdConvert( const char* aIn, const char* aOutDir )
{
    namespace fs = std::filesystem;
    std::string data;

    if( !readFile( aIn, data ) )
    {
        fprintf( stderr, "cannot read %s\n", aIn );
        return 1;
    }

    char          err[512] = { 0 };
    std::string   base = fs::path( aIn ).stem().string();
    kp_fab_input* out = kp_eagle_convert( data.data(), data.size(), base.c_str(), err, sizeof( err ) );

    if( !out )
    {
        fprintf( stderr, "%s: %s\n", aIn, err );
        return 1;
    }

    std::error_code ec;
    fs::create_directories( aOutDir, ec );

    for( int32_t i = 0; i < kp_fab_input_count( out ); ++i )
    {
        size_t      len = 0;
        const char* text = kp_fab_input_data( out, i, &len );
        fs::path    p = fs::path( aOutDir ) / kp_fab_input_name( out, i );
        FILE*       f = fopen( p.string().c_str(), "wb" );

        if( !f )
        {
            fprintf( stderr, "cannot write %s\n", p.string().c_str() );
            kp_fab_input_free( out );
            return 1;
        }

        fwrite( text, 1, len, f );
        fclose( f );
        printf( "wrote %s (%zu bytes)\n", p.string().c_str(), len );
    }

    kp_fab_input_free( out );
    return 0;
}


/// Write a library generator result to aOut ("-" = stdout); warnings and errors to stderr.
static int finishLibgen( kp_libgen* aResult, const char* aOut )
{
    for( int i = 0; i < kp_libgen_warning_count( aResult ); ++i )
        fprintf( stderr, "warning: %s\n", kp_libgen_warning( aResult, i ) );

    if( !kp_libgen_ok( aResult ) )
    {
        fprintf( stderr, "error: %s\n", kp_libgen_error( aResult ) );
        kp_libgen_free( aResult );
        return 1;
    }

    size_t      len = 0;
    const char* text = kp_libgen_text( aResult, &len );
    FILE*       f = strcmp( aOut, "-" ) ? fopen( aOut, "wb" ) : stdout;

    if( !f )
    {
        fprintf( stderr, "cannot write %s\n", aOut );
        kp_libgen_free( aResult );
        return 1;
    }

    fwrite( text, 1, len, f );

    if( f != stdout )
    {
        fclose( f );
        printf( "%s%s%s (%zu bytes)\n", *kp_libgen_name( aResult ) ? kp_libgen_name( aResult ) : "", *kp_libgen_name( aResult ) ? " -> " : "",
                aOut, len );
    }

    kp_libgen_free( aResult );
    return 0;
}


/// Phase 9: fpgen <package.json> <out.kicad_mod> | symgen <pins.json> <out.kicad_sym> |
/// symlib <library.kicad_sym|-new> <symbols.kicad_sym> <out> | libtable fp|sym <table|-new> NAME URI <out>
static int cmdLibgen( int argc, char** argv )
{
    std::string cmd = argv[0];
    std::string a, b;

    auto readArg = [&]( const char* aPath, std::string& aData )
    {
        if( !strcmp( aPath, "-new" ) )
        {
            aData.clear();
            return true;
        }

        if( readFile( aPath, aData ) )
            return true;

        fprintf( stderr, "cannot read %s\n", aPath );
        return false;
    };

    if( ( cmd == "fpgen" || cmd == "symgen" ) && argc >= 3 )
    {
        if( !readArg( argv[1], a ) )
            return 1;

        return finishLibgen( cmd == "fpgen" ? kp_libgen_footprint( a.data(), a.size() ) : kp_libgen_symbol( a.data(), a.size() ),
                             argv[2] );
    }

    if( cmd == "symlib" && argc >= 4 )
    {
        if( !readArg( argv[1], a ) || !readArg( argv[2], b ) )
            return 1;

        return finishLibgen( kp_libgen_put_symbols( a.data(), a.size(), b.data(), b.size() ), argv[3] );
    }

    if( cmd == "libtable" && argc >= 6 )
    {
        if( !readArg( argv[2], a ) )
            return 1;

        return finishLibgen( kp_libgen_put_table_row( a.data(), a.size(), !strcmp( argv[1], "sym" ), argv[3], argv[4],
                                                      "Parts made by Netloom" ),
                             argv[5] );
    }

    fprintf( stderr, "bad %s arguments\n", cmd.c_str() );
    return 2;
}


/// One impedance case: "kind numbers..." as in samples/calc/impedance_cases.txt.
struct ZCase
{
    std::string         kind;
    std::vector<double> v;
};


static bool parseZCase( const std::string& aText, ZCase& aOut )
{
    std::istringstream in( aText );

    if( !( in >> aOut.kind ) )
        return false;

    aOut.v.clear();

    for( double x; in >> x; )
        aOut.v.push_back( x );

    return true;
}


/// Netloom's results for a case as key/value pairs (the keys of impedance_kicad10.txt).
static bool computeZCase( const ZCase& aCase, std::map<std::string, double>& aOut )
{
    const std::string& k = aCase.kind;
    const auto&        v = aCase.v;
    aOut.clear();

    auto putLine = [&]( const kp_line_z& aZ, double aW )
    {
        aOut["z0"] = aZ.z0;
        aOut["eeff"] = aZ.eps_eff;
        aOut["delay"] = aZ.delay_ps_per_cm;
        aOut["w"] = aW;
    };

    auto putPair = [&]( const kp_pair_z& aZ, double aW, double aS )
    {
        aOut["z0e"] = aZ.z0_even;
        aOut["z0o"] = aZ.z0_odd;
        aOut["zdiff"] = aZ.z_diff;
        aOut["eeff_e"] = aZ.eps_eff_even;
        aOut["eeff_o"] = aZ.eps_eff_odd;
        aOut["delay_e"] = aZ.delay_even_ps_per_cm;
        aOut["delay_o"] = aZ.delay_odd_ps_per_cm;
        aOut["w"] = aW;
        aOut["s"] = aS;
    };

    if( k == "ms" && v.size() == 5 )
        putLine( kp_calc_microstrip( v[0], v[1], v[2], v[3], v[4] ), v[3] );
    else if( k == "ms_w" && v.size() == 5 )
    {
        double w = kp_calc_microstrip_width( v[0], v[1], v[2], v[3], v[4] );
        putLine( kp_calc_microstrip( v[0], v[1], v[2], w, v[4] ), w );
    }
    else if( k == "sl" && v.size() == 6 )
        putLine( kp_calc_stripline( v[0], v[1], v[2], v[3], v[4], v[5] ), v[3] );
    else if( k == "sl_w" && v.size() == 6 )
    {
        double w = kp_calc_stripline_width( v[0], v[1], v[2], v[3], v[4], v[5] );
        putLine( kp_calc_stripline( v[0], v[1], v[2], w, v[4], v[5] ), w );
    }
    else if( k == "cms" && v.size() == 6 )
        putPair( kp_calc_coupled_microstrip( v[0], v[1], v[2], v[3], v[4], v[5] ), v[3], v[4] );
    else if( k == "cms_w" && v.size() == 6 )
    {
        double w = kp_calc_coupled_microstrip_width( v[0], v[1], v[2], v[3], v[4], v[5] );
        putPair( kp_calc_coupled_microstrip( v[0], v[1], v[2], w, v[4], v[5] ), w, v[4] );
    }
    else if( k == "csl" && v.size() == 6 )   // centred pair
        putPair( kp_calc_coupled_stripline( v[0], v[1], v[2], v[3], v[4], -1.0, v[5] ), v[3], v[4] );
    else if( k == "csl_w" && v.size() == 6 )
    {
        double w = kp_calc_coupled_stripline_width( v[0], v[1], v[2], v[3], v[4], -1.0, v[5] );
        putPair( kp_calc_coupled_stripline( v[0], v[1], v[2], w, v[4], -1.0, v[5] ), w, v[4] );
    }
    else if( k == "csla" && v.size() == 7 )  // off-centre pair: er h t w s a f
        putPair( kp_calc_coupled_stripline( v[0], v[1], v[2], v[3], v[4], v[5], v[6] ), v[3], v[4] );
    else if( k == "csla_w" && v.size() == 7 )
    {
        double w = kp_calc_coupled_stripline_width( v[0], v[1], v[2], v[3], v[4], v[5], v[6] );
        putPair( kp_calc_coupled_stripline( v[0], v[1], v[2], w, v[4], v[5], v[6] ), w, v[4] );
    }
    else if( k == "cvms" && v.size() == 7 )  // covered microstrip, closed form: er h t w d er_cover f
        putLine( kp_calc_covered_microstrip( v[0], v[1], v[2], v[3], v[4], v[5], v[6] ), v[3] );
    else if( k == "cvms_w" && v.size() == 7 )
    {
        double w = kp_calc_covered_microstrip_width( v[0], v[1], v[2], v[3], v[4], v[5], v[6] );
        putLine( kp_calc_covered_microstrip( v[0], v[1], v[2], w, v[4], v[5], v[6] ), w );
    }
    else if( k == "fcvms" && v.size() == 7 ) // field solver (f ignored)
        putLine( kp_field_covered_microstrip( v[0], v[1], v[2], v[3], v[4], v[5] ), v[3] );
    else if( k == "fcvms_w" && v.size() == 7 )
    {
        double w = kp_field_covered_microstrip_width( v[0], v[1], v[2], v[3], v[4], v[5] );
        putLine( kp_field_covered_microstrip( v[0], v[1], v[2], w, v[4], v[5] ), w );
    }
    else if( ( k == "cpw" || k == "cpwg" ) && v.size() == 6 )   // field solver: er h t w s f
        putLine( kp_field_coplanar( v[0], v[1], v[2], v[3], v[4], k == "cpwg" ), v[3] );
    else if( ( k == "cpw_w" || k == "cpwg_w" ) && v.size() == 6 )
    {
        const int32_t grounded = k == "cpwg_w";
        double        w = kp_field_coplanar_width( v[0], v[1], v[2], v[3], v[4], grounded );
        putLine( kp_field_coplanar( v[0], v[1], v[2], w, v[4], grounded ), w );
    }
    else
        return false;

    return true;
}


/// kpcli zcalc <cases>: Netloom's impedance results for each case.
static int cmdZcalc( const char* aPath )
{
    std::ifstream in( aPath );

    if( !in )
    {
        fprintf( stderr, "cannot read %s\n", aPath );
        return 1;
    }

    for( std::string line; std::getline( in, line ); )
    {
        if( !line.empty() && line.back() == '\r' )
            line.pop_back();

        ZCase                         c;
        std::map<std::string, double> r;

        if( line.empty() || line[0] == '#' || !parseZCase( line, c ) )
            continue;

        if( !computeZCase( c, r ) )
        {
            printf( "%s -> error=bad-line\n", line.c_str() );
            continue;
        }

        printf( "%s ->", line.c_str() );

        for( const auto& [key, value] : r )
            printf( " %s=%.6f", key.c_str(), value );

        printf( "\n" );
    }

    return 0;
}


/// kpcli zcheck <reference> [tolerance %] [--kinds a,b]: compare with reference results
/// (KiCad's calculator or the field solver), per kind and key.
static int cmdZcheck( const char* aPath, double aTolPercent, const std::string& aKinds )
{
    std::ifstream in( aPath );

    if( !in )
    {
        fprintf( stderr, "cannot read %s\n", aPath );
        return 1;
    }

    struct Stat
    {
        int                           cases = 0;
        std::map<std::string, double> maxErr;
    };

    std::map<std::string, Stat> stats;
    std::vector<std::string>    over;
    int                         bad = 0;

    for( std::string line; std::getline( in, line ); )
    {
        if( !line.empty() && line.back() == '\r' )
            line.pop_back();

        size_t arrow = line.find( " -> " );

        if( line.empty() || line[0] == '#' || arrow == std::string::npos )
            continue;

        ZCase c;

        if( !parseZCase( line.substr( 0, arrow ), c ) )
            continue;

        if( !aKinds.empty() && ( "," + aKinds + "," ).find( "," + c.kind + "," ) == std::string::npos )
            continue;

        std::map<std::string, double> ref, got;
        std::istringstream            rin( line.substr( arrow + 4 ) );

        for( std::string kv; rin >> kv; )
        {
            size_t eq = kv.find( '=' );

            if( eq != std::string::npos )
                ref[kv.substr( 0, eq )] = atof( kv.c_str() + eq + 1 );
        }

        if( !computeZCase( c, got ) )
        {
            bad++;
            over.push_back( line + "  [not computed]" );
            continue;
        }

        bool        single = c.kind.rfind( "cms", 0 ) != 0 && c.kind.rfind( "csl", 0 ) != 0;   // not a pair
        bool        synth = c.kind.size() > 2 && c.kind.compare( c.kind.size() - 2, 2, "_w" ) == 0;
        std::vector<std::string> keys = single ? std::vector<std::string>{ "z0", "eeff" }
                                               : std::vector<std::string>{ "z0e", "z0o", "zdiff",
                                                                           "eeff_e", "eeff_o" };

        if( synth )
            keys.push_back( "w" );

        Stat&       st = stats[c.kind];
        std::string worst;
        st.cases++;

        for( const std::string& key : keys )
        {
            if( !ref.count( key ) || ref[key] == 0.0 )
                continue;

            double err = 100.0 * std::fabs( got[key] - ref[key] ) / std::fabs( ref[key] );

            if( !( err == err ) )
                err = 1e9;

            st.maxErr[key] = std::max( st.maxErr[key], err );

            if( err > aTolPercent )
            {
                char buf[96];
                snprintf( buf, sizeof( buf ), " %s %.6g vs %.6g (%.2f%%)", key.c_str(), got[key],
                          ref[key], err );
                worst += buf;
            }
        }

        if( !worst.empty() )
        {
            bad++;
            over.push_back( line.substr( 0, arrow ) + " ->" + worst );
        }
    }

    for( const auto& [kind, st] : stats )
    {
        printf( "%-6s %4d cases, max error %%:", kind.c_str(), st.cases );

        for( const auto& [key, err] : st.maxErr )
            printf( " %s=%.3f", key.c_str(), err );

        printf( "\n" );
    }

    printf( "%d case(s) over %.2f%%\n", bad, aTolPercent );

    for( size_t i = 0; i < over.size() && i < 20; i++ )
        printf( "  %s\n", over[i].c_str() );

    return bad == 0 ? 0 : 1;
}


/// kpcli stackup <board>: the layer stack and the trace geometry of each copper layer.
/// kpcli zrules <board> [--pro f.kicad_pro] [--dru f.kicad_dru] [--target "class z0 zdiff gap tol"]...
/// [--limits "class min max skew inpairs vias"]... [--out f.kicad_dru] [--expect f.kicad_dru]: net class
/// impedance targets as per-layer width rules, and length limits as length rules; --expect fails unless the
/// written text is that file's.
static int cmdZrules( int aArgc, char** aArgv )
{
    kp_board* b = load( aArgv[0] );

    if( !b )
        return 1;

    std::string              pro, dru, outPath, expect;
    bool                     haveExpect = false;
    std::vector<std::string> targets, limits;
    bool                     havePro = false;

    for( int i = 1; i + 1 < aArgc; i += 2 )
    {
        if( !strcmp( aArgv[i], "--pro" ) )
            havePro = readFile( aArgv[i + 1], pro );
        else if( !strcmp( aArgv[i], "--dru" ) )
            readFile( aArgv[i + 1], dru );
        else if( !strcmp( aArgv[i], "--target" ) )
            targets.push_back( aArgv[i + 1] );
        else if( !strcmp( aArgv[i], "--limits" ) )
            limits.push_back( aArgv[i + 1] );
        else if( !strcmp( aArgv[i], "--out" ) )
            outPath = aArgv[i + 1];
        else if( !strcmp( aArgv[i], "--expect" ) )
        {
            // a missing expected file is a failure, not a skipped check
            if( !readFile( aArgv[i + 1], expect ) )
            {
                fprintf( stderr, "cannot read %s\n", aArgv[i + 1] );
                kp_board_free( b );
                return 1;
            }

            haveExpect = true;
        }
    }

    kp_zrules* z = kp_zrules_open( b, havePro ? pro.data() : nullptr, pro.size(), dru.data(), dru.size() );

    for( size_t i = 0; i < targets.size() + limits.size(); ++i )
    {
        const bool         target = i < targets.size();
        std::istringstream in( target ? targets[i] : limits[i - targets.size()] );
        std::string        name;
        kp_ztarget         v { 0.0, 0.0, 0.0, 5.0 };
        kp_length_limits   l { 0.0, 0.0, 0.0, 1, -1 };
        in >> name;

        if( target )
            in >> v.z0 >> v.z_diff >> v.gap >> v.tolerance;
        else
            in >> l.min >> l.max >> l.skew >> l.skew_in_pairs >> l.max_vias;

        int32_t cls = -1;

        for( int32_t c = 0; c < kp_zrules_class_count( z ); c++ )
        {
            if( name == kp_zrules_class_name( z, c ) )
                cls = c;
        }

        if( cls < 0 )
        {
            fprintf( stderr, "no net class '%s'\n", name.c_str() );
            kp_zrules_free( z );
            kp_board_free( b );
            return 1;
        }

        if( target )
            kp_zrules_set_target( z, cls, v );
        else
            kp_zrules_set_limits( z, cls, l );
    }

    for( int32_t c = 0; c < kp_zrules_class_count( z ); c++ )
    {
        const kp_ztarget t = kp_zrules_target( z, c );
        printf( "class %s: z0=%g zdiff=%g gap=%g tol=%g\n", kp_zrules_class_name( z, c ), t.z0, t.z_diff, t.gap,
                t.tolerance );
        const kp_length_limits m = kp_zrules_limits( z, c );
        const kp_class_lengths now = kp_zrules_lengths( z, b, c );
        printf( "  length %g to %g mm, skew %g mm%s, vias %d; %d nets, %.4f to %.4f mm\n", m.min, m.max, m.skew,
                m.skew_in_pairs ? " in pairs" : "", m.max_vias, now.nets, now.shortest, now.longest );

        if( !( t.z0 > 0.0 ) && !( t.z_diff > 0.0 ) )
            continue;

        for( int32_t l = 0; l < kp_zrules_layer_count( z ); l++ )
        {
            const kp_zwidth w = kp_zrules_width( z, c, l );
            printf( "  %-8s %-10s w=%.4f [%.4f %.4f]  pair w=%.4f [%.4f %.4f]\n", w.layer,
                    w.kind == KP_TRACE_MICROSTRIP ? "microstrip" : w.kind == KP_TRACE_STRIPLINE ? "stripline" : "-",
                    w.width, w.width_min, w.width_max, w.pair_width, w.pair_min, w.pair_max );
        }
    }

    size_t      len = 0;
    const char* skipped = nullptr;
    const char* text = kp_zrules_dru( z, &len, &skipped );

    if( skipped && *skipped )
        printf( "skipped (name not quotable): %s\n", skipped );

    if( haveExpect )
    {
        const bool same = expect == std::string( text, len );
        printf( "%s\n", same ? "same as expected" : "DIFFERENT from expected" );
        kp_zrules_free( z );
        kp_board_free( b );
        return same ? 0 : 1;
    }

    if( !outPath.empty() )
    {
        FILE* f = fopen( outPath.c_str(), "wb" );

        if( !f || fwrite( text, 1, len, f ) != len )
        {
            fprintf( stderr, "cannot write %s\n", outPath.c_str() );

            if( f )
                fclose( f );

            kp_zrules_free( z );
            kp_board_free( b );
            return 1;
        }

        fclose( f );
    }
    else
    {
        printf( "---\n%.*s", (int) len, text );
    }

    kp_zrules_free( z );
    kp_board_free( b );
    return 0;
}


static std::string rulesJsonEscape( const char* aStr )
{
    std::string out = "\"";

    if( aStr )
    {
        for( const unsigned char* p = (const unsigned char*) aStr; *p; ++p )
        {
            switch( *p )
            {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if( *p < 0x20 )
                {
                    char hex[8];
                    snprintf( hex, sizeof( hex ), "\\u%04x", (unsigned) *p );
                    out += hex;
                }
                else
                {
                    out += (char) *p;
                }

                break;
            }
        }
    }

    out += '"';
    return out;
}


static std::string rulesFormatNum( double aVal, bool aIsInt )
{
    if( aIsInt )
        return std::to_string( (long long) std::llround( aVal ) );

    if( std::fabs( aVal ) < 0.5e-6 )
        return "0.0";

    char buf[64];
    snprintf( buf, sizeof( buf ), "%.6f", aVal );
    std::string s( buf );
    size_t      dot = s.find( '.' );

    if( dot != std::string::npos )
    {
        while( s.size() > dot + 2 && s.back() == '0' )
            s.pop_back();
    }

    return s;
}


static bool parseRulesNumber( const std::string& aStr, double& aOut )
{
    if( aStr.empty() )
        return false;

    char* e = nullptr;
    aOut = std::strtod( aStr.c_str(), &e );
    return e && *e == '\0';
}


static std::vector<std::string> splitChar( const std::string& aStr, char aDelim )
{
    std::vector<std::string> parts;
    size_t                   pos = 0;

    for( ;; )
    {
        size_t next = aStr.find( aDelim, pos );

        if( next == std::string::npos )
        {
            parts.push_back( aStr.substr( pos ) );
            break;
        }

        parts.push_back( aStr.substr( pos, next - pos ) );
        pos = next + 1;
    }

    return parts;
}


/// kpcli rules <in.kicad_pro|none> <out.kicad_pro> [op ...]
static int cmdRules( int aArgc, char** aArgv )
{
    const char* inPath = aArgv[0];
    const char* outPath = aArgv[1];
    std::string input;
    kp_rules*   r = nullptr;

    if( strcmp( inPath, "none" ) == 0 )
    {
        r = kp_rules_open( nullptr, 0 );
    }
    else
    {
        if( !readFile( inPath, input ) )
        {
            fprintf( stderr, "cannot read %s\n", inPath );
            return 1;
        }

        r = kp_rules_open( input.data(), input.size() );
    }

    if( !r )
    {
        fprintf( stderr, "failed to open project rules\n" );
        return 1;
    }

    auto findClass = [&]( const char* aName ) -> int32_t
    {
        int32_t n = kp_rules_class_count( r );

        for( int32_t i = 0; i < n; ++i )
        {
            if( strcmp( kp_rules_class_name( r, i ), aName ) == 0 )
                return i;
        }

        return -1;
    };

    auto fail = [&]( const char* aMsg ) -> int
    {
        fprintf( stderr, "%s\n", aMsg && *aMsg ? aMsg : "operation failed" );
        kp_rules_free( r );
        return 1;
    };

    char err[512] = { 0 };

    for( int i = 2; i < aArgc; )
    {
        const char* op = aArgv[i++];
        err[0] = '\0';

        if( strcmp( op, "set" ) == 0 )
        {
            if( i >= aArgc )
                return fail( "set requires KEY=VALUE" );

            std::string kv = aArgv[i++];
            size_t      eq = kv.find( '=' );

            if( eq == std::string::npos )
                return fail( "set requires KEY=VALUE" );

            std::string key = kv.substr( 0, eq );
            double      val = 0.0;

            if( !parseRulesNumber( kv.substr( eq + 1 ), val ) )
                return fail( "invalid number" );

            if( !kp_rules_set( r, key.c_str(), val, err, sizeof( err ) ) )
                return fail( err );
        }
        else if( strcmp( op, "class" ) == 0 )
        {
            if( i + 1 >= aArgc )
                return fail( "class requires NAME KEY=VALUE" );

            const char* name = aArgv[i++];
            std::string kv = aArgv[i++];
            int32_t     cls = findClass( name );

            if( cls < 0 )
                return fail( "Net class does not exist" );

            size_t eq = kv.find( '=' );

            if( eq == std::string::npos )
                return fail( "class requires NAME KEY=VALUE" );

            std::string key = kv.substr( 0, eq );
            std::string raw = kv.substr( eq + 1 );
            double      val = 0.0;

            if( raw == "-" )
            {
                val = std::numeric_limits<double>::quiet_NaN();
            }
            else
            {
                if( !parseRulesNumber( raw, val ) )
                    return fail( "invalid number" );

                if( std::isnan( val ) )
                    return fail( "Value must be a finite number" );
            }

            if( !kp_rules_class_set( r, cls, key.c_str(), val, err, sizeof( err ) ) )
                return fail( err );
        }
        else if( strcmp( op, "addclass" ) == 0 )
        {
            if( i >= aArgc )
                return fail( "addclass requires NAME" );

            if( !kp_rules_class_add( r, aArgv[i++], err, sizeof( err ) ) )
                return fail( err );
        }
        else if( strcmp( op, "renameclass" ) == 0 )
        {
            if( i + 1 >= aArgc )
                return fail( "renameclass requires OLD NEW" );

            const char* oldName = aArgv[i++];
            const char* newName = aArgv[i++];
            int32_t     cls = findClass( oldName );

            if( cls < 0 )
                return fail( "Net class does not exist" );

            if( !kp_rules_class_rename( r, cls, newName, err, sizeof( err ) ) )
                return fail( err );
        }
        else if( strcmp( op, "removeclass" ) == 0 )
        {
            if( i >= aArgc )
                return fail( "removeclass requires NAME" );

            int32_t cls = findClass( aArgv[i++] );

            if( cls < 0 )
                return fail( "Net class does not exist" );

            if( !kp_rules_class_remove( r, cls, err, sizeof( err ) ) )
                return fail( err );
        }
        else if( strcmp( op, "addpattern" ) == 0 )
        {
            if( i + 1 >= aArgc )
                return fail( "addpattern requires PATTERN NAME" );

            const char* pat = aArgv[i++];
            const char* clsName = aArgv[i++];

            if( !kp_rules_pattern_add( r, pat, clsName, err, sizeof( err ) ) )
                return fail( err );
        }
        else if( strcmp( op, "removepattern" ) == 0 )
        {
            if( i + 1 >= aArgc )
                return fail( "removepattern requires PATTERN NAME" );

            const char* pat = aArgv[i++];
            const char* clsName = aArgv[i++];
            int32_t     n = kp_rules_pattern_count( r );
            int32_t     found = -1;

            for( int32_t p = 0; p < n; ++p )
            {
                const char* curPat = nullptr;
                const char* curCls = nullptr;

                if( kp_rules_pattern_get( r, p, &curPat, &curCls ) && strcmp( curPat, pat ) == 0
                    && strcmp( curCls, clsName ) == 0 )
                {
                    found = p;
                    break;
                }
            }

            if( found < 0 )
                return fail( "Pattern does not exist" );

            if( !kp_rules_pattern_remove( r, found, err, sizeof( err ) ) )
                return fail( err );
        }
        else if( strcmp( op, "tracks" ) == 0 )
        {
            if( i >= aArgc )
                return fail( "tracks requires W,W,... or -" );

            std::string         spec = aArgv[i++];
            std::vector<double> ws;

            if( spec != "-" )
            {
                for( const std::string& tok : splitChar( spec, ',' ) )
                {
                    double v = 0.0;

                    if( !parseRulesNumber( tok, v ) )
                        return fail( "invalid number" );

                    ws.push_back( v );
                }
            }

            if( !kp_rules_track_widths_set( r, ws.data(), (int32_t) ws.size(), err, sizeof( err ) ) )
                return fail( err );
        }
        else if( strcmp( op, "vias" ) == 0 )
        {
            if( i >= aArgc )
                return fail( "vias requires D/H,D/H,... or -" );

            std::string         spec = aArgv[i++];
            std::vector<double> ds, hs;

            if( spec != "-" )
            {
                for( const std::string& tok : splitChar( spec, ',' ) )
                {
                    auto   pair = splitChar( tok, '/' );
                    double d = 0.0, h = 0.0;

                    if( pair.size() != 2 || !parseRulesNumber( pair[0], d ) || !parseRulesNumber( pair[1], h ) )
                        return fail( "invalid via size" );

                    ds.push_back( d );
                    hs.push_back( h );
                }
            }

            if( !kp_rules_via_sizes_set( r, ds.data(), hs.data(), (int32_t) ds.size(), err, sizeof( err ) ) )
                return fail( err );
        }
        else if( strcmp( op, "pairs" ) == 0 )
        {
            if( i >= aArgc )
                return fail( "pairs requires W/G/VG,... or -" );

            std::string         spec = aArgv[i++];
            std::vector<double> ws, gs, vgs;

            if( spec != "-" )
            {
                for( const std::string& tok : splitChar( spec, ',' ) )
                {
                    auto   tri = splitChar( tok, '/' );
                    double w = 0.0, g = 0.0, vg = 0.0;

                    if( tri.size() != 3 || !parseRulesNumber( tri[0], w ) || !parseRulesNumber( tri[1], g )
                        || !parseRulesNumber( tri[2], vg ) )
                        return fail( "invalid differential pair size" );

                    ws.push_back( w );
                    gs.push_back( g );
                    vgs.push_back( vg );
                }
            }

            if( !kp_rules_diff_pair_sizes_set( r, ws.data(), gs.data(), vgs.data(), (int32_t) ws.size(), err,
                                               sizeof( err ) ) )
                return fail( err );
        }
        else
        {
            return fail( "unknown rules operation" );
        }
    }

    size_t      outLen = 0;
    const char* outText = kp_rules_text( r, &outLen );
    FILE*       f = fopen( outPath, "wb" );

    if( !f )
        return fail( "cannot write output file" );

    if( outLen > 0 && fwrite( outText, 1, outLen, f ) != outLen )
    {
        fclose( f );
        return fail( "write failed" );
    }

    fclose( f );

    struct KeyInfo
    {
        const char* name;
        bool        isInt;
    };

    static const KeyInfo ruleKeys[] = {
        { "min_clearance", false },
        { "min_connection", false },
        { "min_copper_edge_clearance", false },
        { "min_groove_width", false },
        { "min_hole_clearance", false },
        { "min_hole_to_hole", false },
        { "min_microvia_diameter", false },
        { "min_microvia_drill", false },
        { "min_resolved_spokes", true },
        { "min_silk_clearance", false },
        { "min_text_height", false },
        { "min_text_thickness", false },
        { "min_through_hole_diameter", false },
        { "min_track_width", false },
        { "min_via_annular_width", false },
        { "min_via_diameter", false },
        { "solder_mask_to_copper_clearance", false },
    };

    static const KeyInfo classKeys[] = {
        { "bus_width", true },
        { "clearance", false },
        { "diff_pair_gap", false },
        { "diff_pair_via_gap", false },
        { "diff_pair_width", false },
        { "microvia_diameter", false },
        { "microvia_drill", false },
        { "track_width", false },
        { "via_diameter", false },
        { "via_drill", false },
        { "wire_width", true },
    };

    std::string js = "{\"rules\": {";
    bool        first = true;

    for( const KeyInfo& k : ruleKeys )
    {
        double v = kp_rules_get( r, k.name );

        if( std::isnan( v ) )
            continue;

        if( !first )
            js += ", ";

        first = false;
        js += rulesJsonEscape( k.name ) + ": " + rulesFormatNum( v, k.isInt );
    }

    js += "}, \"classes\": [";
    int32_t clsCount = kp_rules_class_count( r );

    for( int32_t c = 0; c < clsCount; ++c )
    {
        if( c > 0 )
            js += ", ";

        js += "{\"name\": " + rulesJsonEscape( kp_rules_class_name( r, c ) );

        for( const KeyInfo& k : classKeys )
        {
            double v = kp_rules_class_get( r, c, k.name );

            if( std::isnan( v ) )
                continue;

            js += ", " + rulesJsonEscape( k.name ) + ": " + rulesFormatNum( v, k.isInt );
        }

        js += "}";
    }

    js += "], \"patterns\": [";
    int32_t patCount = kp_rules_pattern_count( r );

    for( int32_t p = 0; p < patCount; ++p )
    {
        const char* pat = nullptr;
        const char* cls = nullptr;
        kp_rules_pattern_get( r, p, &pat, &cls );

        if( p > 0 )
            js += ", ";

        js += "[" + rulesJsonEscape( pat ) + ", " + rulesJsonEscape( cls ) + "]";
    }

    js += "], \"tracks\": [";
    int32_t             twCount = kp_rules_track_widths_get( r, nullptr, 0 );
    std::vector<double> tw( (size_t) twCount );

    if( twCount > 0 )
        kp_rules_track_widths_get( r, tw.data(), twCount );

    for( int32_t j = 0; j < twCount; ++j )
    {
        if( j > 0 )
            js += ", ";

        js += rulesFormatNum( tw[(size_t) j], false );
    }

    js += "], \"vias\": [";
    int32_t             vCount = kp_rules_via_sizes_get( r, nullptr, nullptr, 0 );
    std::vector<double> vd( (size_t) vCount ), vh( (size_t) vCount );

    if( vCount > 0 )
        kp_rules_via_sizes_get( r, vd.data(), vh.data(), vCount );

    for( int32_t j = 0; j < vCount; ++j )
    {
        if( j > 0 )
            js += ", ";

        js += "[" + rulesFormatNum( vd[(size_t) j], false ) + ", " + rulesFormatNum( vh[(size_t) j], false ) + "]";
    }

    js += "], \"pairs\": [";
    int32_t             pCount = kp_rules_diff_pair_sizes_get( r, nullptr, nullptr, nullptr, 0 );
    std::vector<double> pw( (size_t) pCount ), pg( (size_t) pCount ), pvg( (size_t) pCount );

    if( pCount > 0 )
        kp_rules_diff_pair_sizes_get( r, pw.data(), pg.data(), pvg.data(), pCount );

    for( int32_t j = 0; j < pCount; ++j )
    {
        if( j > 0 )
            js += ", ";

        js += "[" + rulesFormatNum( pw[(size_t) j], false ) + ", " + rulesFormatNum( pg[(size_t) j], false ) + ", "
              + rulesFormatNum( pvg[(size_t) j], false ) + "]";
    }

    js += "]}";
    printf( "%s\n", js.c_str() );
    kp_rules_free( r );
    return 0;
}


static int cmdStackup( const char* aPath )
{
    kp_board* b = load( aPath );

    if( !b )
        return 1;

    int32_t   fromFile = 0;
    const int n = kp_board_stackup_count( b, &fromFile );
    double    total = 0.0;

    printf( "stackup: %s, %d layers\n", fromFile ? "from file" : "KiCad default", n );

    for( int i = 0; i < n; ++i )
    {
        kp_stackup_layer l = kp_board_stackup_layer( b, i );
        total += l.thickness;
        printf( "  %-14s %-20s %.4f", l.name, l.type, l.thickness );

        if( !strcmp( l.type, "copper" ) )
            printf( "\n" );
        else
            printf( "  material=\"%s\" er=%.3f tand=%.4f sub=%d\n", l.material, l.epsilon_r, l.loss_tangent,
                    l.sublayers );
    }

    printf( "total: %.4f mm\n", total );

    for( int i = 0; i < n; ++i )
    {
        kp_stackup_layer l = kp_board_stackup_layer( b, i );

        if( strcmp( l.type, "copper" ) )
            continue;

        kp_trace_geometry g = kp_board_trace_geometry( b, l.name );
        const char*       kind = g.kind == KP_TRACE_MICROSTRIP ? "microstrip"
                                 : g.kind == KP_TRACE_STRIPLINE ? "stripline"
                                                                : "none";
        printf( "trace %-8s %-10s t=%.4f h=%.4f a=%.4f er=%.3f tand=%.4f\n", l.name, kind, g.t, g.h, g.a,
                g.epsilon_r, g.loss_tangent );
    }

    kp_board_free( b );
    return 0;
}


/// Compares the zone fills of two boards that differ in nothing else, zone by zone and layer by
/// layer. True when the area only one of them has is below aLimit percent everywhere.
static bool sameFills( const std::string& aOld, const std::string& aNew, double aLimit )
{
    kp::Board was, is;
    kp::LoadBoard( was, aOld.data(), aOld.size() );
    kp::LoadBoard( is, aNew.data(), aNew.size() );
    bool ok = was.zones.size() == is.zones.size();

    for( size_t i = 0; ok && i < was.zones.size(); ++i )
    {
        std::map<int, kp::NmPaths> sets[2];

        for( int k = 0; k < 2; ++k )
        {
            for( const kp::ZoneFill& f : ( k ? is : was ).zones[i].fills )
            {
                for( const kp::Path& p : f.polys )
                    kp::AppendOutline( kp::ToNm( p ), sets[k][f.layer] );
            }
        }

        for( const auto& [layer, paths] : sets[0] )
            sets[1][layer];

        for( const auto& [layer, paths] : sets[1] )
        {
            auto area = []( const kp::NmPaths& aPaths )
            {
                double sum = 0;

                for( const kp::NmPiece& p : kp::Pieces( aPaths ) )
                    sum += p.Area() / 1e12;

                return sum;
            };

            const double before = area( sets[0][layer] );
            const double lost = area( kp::Subtract( sets[0][layer], paths ) ), added = area( kp::Subtract( paths, sets[0][layer] ) );
            const bool   good = lost + added <= std::max( before * aLimit / 100, 0.001 );
            printf( "%s zone %d layer %s: %.3f mm2, lost %.4f, added %.4f\n", good ? "same" : "DIFFERENT", (int) i,
                    is.layers[(size_t) layer].fileName.c_str(), before, lost, added );
            ok = ok && good;
        }
    }

    // layers on which pads and vias without unused copper are joined to a zone; KiCad misses some
    // whose spokes end at the very edge of the hole
    int joined = 0, missing = 0, more = 0;

    auto compare = [&]( const std::vector<int>& a, const std::vector<int>& b )
    {
        auto without = []( const std::vector<int>& x, const std::vector<int>& y )
        { return (int) std::count_if( x.begin(), x.end(), [&]( int l ) { return std::find( y.begin(), y.end(), l ) == y.end(); } ); };

        joined += (int) a.size();
        missing += without( a, b );
        more += without( b, a );
    };

    for( size_t i = 0; i < was.pads.size(); ++i )
        compare( was.pads[i].zoneLayers, is.pads[i].zoneLayers );

    for( size_t i = 0; i < was.vias.size(); ++i )
        compare( was.vias[i].zoneLayers, is.vias[i].zoneLayers );

    printf( "joined pad and via layers: %d, missing %d, more %d\n", joined, missing, more );
    return ok && missing == 0;
}


/// kpcli zonefill <in> <out> [--threads N] [--no-pro] [--check P]: fills all copper zones with the
/// rules of the .kicad_pro and .kicad_dru next to the board; checks that one undo gives the input
/// back. --check: the fills must be those the input already had, to P percent of their area.
static int cmdZoneFill( int aArgc, char** aArgv )
{
    std::string data, pro, dru;
    int         threads = 0;
    bool        project = true;
    double      check = -1;

    if( aArgc < 2 || !readFile( aArgv[0], data ) )
    {
        fprintf( stderr, "cannot read %s\n", aArgc > 0 ? aArgv[0] : "" );
        return 1;
    }

    for( int i = 2; i < aArgc; ++i )
    {
        if( !strcmp( aArgv[i], "--threads" ) && i + 1 < aArgc )
            threads = atoi( aArgv[++i] );
        else if( !strcmp( aArgv[i], "--check" ) && i + 1 < aArgc )
            check = atof( aArgv[++i] );
        else if( !strcmp( aArgv[i], "--no-pro" ) )
            project = false;
    }

    std::string base = aArgv[0];
    base = base.substr( 0, base.rfind( '.' ) );

    if( project && !readFile( ( base + ".kicad_pro" ).c_str(), pro ) )
        pro.clear();

    if( project && !readFile( ( base + ".kicad_dru" ).c_str(), dru ) )
        dru.clear();

    char          err[512] = { 0 };
    kp_doc*       doc = kp_doc_create( data.data(), data.size(), err, sizeof( err ) );
    kp_board*     b = doc ? kp_board_load_doc( doc, err, sizeof( err ) ) : nullptr;
    kp_zone_fill* fill = kp_zone_fill_create();
    int           rc = 1;

    if( !b )
    {
        fprintf( stderr, "%s\n", err );
    }
    else if( !kp_zone_fill_run( fill, b, pro.empty() ? nullptr : pro.data(), pro.size(), dru.empty() ? nullptr : dru.data(),
                                dru.size(), threads )
             || !kp_edit_zone_fills( doc, b, fill, err, sizeof( err ) ) )
    {
        printf( "FAILED: %s %s\n", err, kp_zone_fill_note( fill ) );
        rc = 2;
    }
    else
    {
        size_t      len = 0;
        const char* text = kp_doc_text( doc, &len );
        FILE*       f = fopen( aArgv[1], "wb" );
        rc = f && fwrite( text, 1, len, f ) == len ? 0 : 1;

        if( f )
            fclose( f );

        if( check >= 0 && !sameFills( data, std::string( text, len ), check ) )
            rc = 3;

        kp_doc_undo( doc );
        text = kp_doc_text( doc, &len );
        const bool undone = std::string( text, len ) == data;
        printf( "zones=%d removed_islands=%d time=%.1fms undo=%s note='%s'\n", kp_zone_fill_zones( fill ),
                kp_zone_fill_removed_islands( fill ), kp_zone_fill_ms( fill ), undone ? "ok" : "DIFFERENT",
                kp_zone_fill_note( fill ) );
        rc = rc || !undone;
    }

    kp_zone_fill_free( fill );
    kp_board_free( b );
    kp_doc_free( doc );
    return rc;
}


/// kpcli stackupedit <in> <out> [--set "LAYER|SUB|THICKNESS|MATERIAL|ER|TAN"]... [--finish F]
/// [--expect f]: YH0 stackup editor; "-" leaves a value, LAYER is the stackup layer's name.
/// Prints the new stackup, checks that one undo gives the input back byte for byte.
static int cmdStackupEdit( int aArgc, char** aArgv )
{
    std::string data, expect;
    bool        haveExpect = false;

    if( aArgc < 2 || !readFile( aArgv[0], data ) )
    {
        fprintf( stderr, "cannot read %s\n", aArgc > 0 ? aArgv[0] : "" );
        return 1;
    }

    char    err[512] = { 0 };
    kp_doc* doc = kp_doc_create( data.data(), data.size(), err, sizeof( err ) );
    kp_board* b = doc ? kp_board_load_doc( doc, err, sizeof( err ) ) : nullptr;

    if( !b )
    {
        fprintf( stderr, "%s\n", err );
        return 1;
    }

    std::vector<kp_stackup_change> changes;
    std::vector<std::string>       materials;   // kept alive for the change list
    std::string                    finish;
    bool                           haveFinish = false;
    materials.reserve( 64 );

    auto split = []( const std::string& aText )
    {
        std::vector<std::string> out( 1 );

        for( char ch : aText )
        {
            if( ch == '|' )
                out.emplace_back();
            else
                out.back() += ch;
        }

        return out;
    };

    for( int i = 2; i + 1 < aArgc; i += 2 )
    {
        if( !strcmp( aArgv[i], "--finish" ) )
        {
            finish = aArgv[i + 1];
            haveFinish = true;
        }
        else if( !strcmp( aArgv[i], "--expect" ) )
        {
            if( !readFile( aArgv[i + 1], expect ) )
            {
                fprintf( stderr, "cannot read %s\n", aArgv[i + 1] );
                return 1;
            }

            haveExpect = true;
        }
        else if( !strcmp( aArgv[i], "--set" ) )
        {
            std::vector<std::string> f = split( aArgv[i + 1] );

            if( f.size() != 6 )
            {
                fprintf( stderr, "--set wants LAYER|SUB|THICKNESS|MATERIAL|ER|TAN\n" );
                return 1;
            }

            kp_stackup_change c { -1, atoi( f[1].c_str() ), -1.0, nullptr, -1.0, -1.0 };

            for( int k = 0; k < kp_board_stackup_count( b, nullptr ); ++k )
            {
                if( f[0] == kp_board_stackup_layer( b, k ).name )
                    c.layer = k;
            }

            if( f[2] != "-" )
                c.thickness = atof( f[2].c_str() );

            if( f[3] != "-" )
            {
                materials.push_back( f[3] );
                c.material = materials.back().c_str();
            }

            if( f[4] != "-" )
                c.epsilon_r = atof( f[4].c_str() );

            if( f[5] != "-" )
                c.loss_tangent = atof( f[5].c_str() );

            changes.push_back( c );
        }
    }

    if( !kp_edit_set_stackup( doc, b, changes.data(), (int32_t) changes.size(), haveFinish ? finish.c_str() : nullptr,
                              err, sizeof( err ) ) )
    {
        printf( "FAILED: %s\n", err );
        kp_board_free( b );
        kp_doc_free( doc );
        return 2;
    }

    size_t      len = 0;
    const char* text = kp_doc_text( doc, &len );
    std::string edited( text, len );
    FILE*       f = fopen( aArgv[1], "wb" );

    if( !f || fwrite( edited.data(), 1, edited.size(), f ) != edited.size() )
    {
        fprintf( stderr, "cannot write %s\n", aArgv[1] );
        return 1;
    }

    fclose( f );
    kp_doc_undo( doc );
    text = kp_doc_text( doc, &len );
    const bool undone = std::string( text, len ) == data;
    printf( "undo: %s\n", undone ? "gives the input back" : "DIFFERENT from the input" );
    kp_board_free( b );
    kp_doc_free( doc );
    int rc = cmdStackup( aArgv[1] );

    if( haveExpect )
    {
        const bool same = expect == edited;
        printf( "%s\n", same ? "same as expected" : "DIFFERENT from expected" );
        rc = rc || !same;
    }

    return rc || !undone;
}


/// A .kicad_sym file, or a .kicad_symdir folder (one file per symbol) joined as KiCad joins it,
/// with LF line ends only.
static bool readSymbolLibrary( const std::filesystem::path& aPath, std::string& aOut )
{
    namespace fs = std::filesystem;
    std::error_code ec;

    auto readUnix = []( const fs::path& aFile, std::string& aText )
    {
        if( !readFile( aFile.string().c_str(), aText ) )
            return false;

        aText.erase( std::remove( aText.begin(), aText.end(), '\r' ), aText.end() );
        return true;
    };

    if( !fs::is_directory( aPath, ec ) )
        return readUnix( aPath, aOut );

    std::vector<fs::path> files;

    for( const auto& entry : fs::directory_iterator( aPath, ec ) )
    {
        if( entry.is_regular_file() && entry.path().extension() == ".kicad_sym" )
            files.push_back( entry.path() );
    }

    std::sort( files.begin(), files.end() );
    std::vector<std::string> texts( files.size() );

    for( size_t i = 0; i < files.size(); ++i )
    {
        if( !readUnix( files[i], texts[i] ) )
            return false;
    }

    try
    {
        aOut = kp::JoinSymbolFiles( texts );
    }
    catch( const std::exception& )
    {
        return false;
    }

    return true;
}


/// A symbol library in a folder of them: a .kicad_sym file or a .kicad_symdir folder.
static bool isSymbolLibrary( const std::filesystem::directory_entry& aEntry )
{
    const std::filesystem::path ext = aEntry.path().extension();
    return ( ext == ".kicad_sym" && aEntry.is_regular_file() ) || ( ext == ".kicad_symdir" && aEntry.is_directory() );
}


/// Symbol libraries: kpcli symbols <file.kicad_sym> [NAME]   the list, or one symbol as it is placed
///                   kpcli symbols <file> --layout           written again: the same bytes?
static int cmdSymbols( int argc, char** argv )
{
    std::string text;
    char        err[512] = { 0 };

    if( argc < 2 || !readSymbolLibrary( argv[1], text ) )
    {
        fprintf( stderr, "usage: kpcli symbols <file.kicad_sym | folder.kicad_symdir> [NAME | --layout]\n" );
        return 2;
    }

    text.erase( std::remove( text.begin(), text.end(), '\r' ), text.end() );

    if( argc > 2 && !strcmp( argv[2], "--layout" ) )
    {
        const std::string again = kp::FormatTokens( kp::Tokens::Parse( text ), 0 ) + "\n";
        const bool        same = again == text;
        size_t            at = 0;

        while( at < text.size() && at < again.size() && text[at] == again[at] )
            ++at;

        printf( "layout: %s\n", same ? "same" : ( "DIFFERENT at " + std::to_string( at ) ).c_str() );
        return same ? 0 : 1;
    }

    kp_symlib* lib = kp_symlib_open( text.data(), text.size(), err, sizeof( err ) );
    int        rc = lib ? 0 : 1;

    for( int32_t i = 0; i < kp_symlib_count( lib ); ++i )
    {
        if( argc < 3 )
        {
            printf( "%s | %s | %s\n", kp_symlib_name( lib, i ), kp_symlib_descr( lib, i ), kp_symlib_keywords( lib, i ) );
        }
        else if( !strcmp( argv[2], kp_symlib_name( lib, i ) ) )
        {
            size_t length = 0;
            char*  one = kp_symlib_symbol( lib, i, &length, err, sizeof( err ) );

            if( one )
                fwrite( one, 1, length, stdout );

            rc = one ? 0 : 1;
            kp_libpack_text_free( one );
        }
    }

    if( rc )
        fprintf( stderr, "%s\n", err );

    kp_symlib_free( lib );
    return rc;
}


/// Library packs: kpcli libpack footprints <dir of .pretty folders> <out> [--version V]
///                              symbols <dir of .kicad_sym files or .kicad_symdir folders> <out> [--version V]
///                              models <work folder of export_models.py> <out> [--version V]
///                              modelsfor <pack> <out> <board>...   the models those boards use
///                              checkmodels <pack>
///                              checkmesh <model.wrl, .stl or .obj>
///                              check <pack> <dir>    every item against its file
///                              checksymbols <pack> <dir>   every symbol as it is placed
///                              info <pack> | search <pack> <words...> | extract <pack> <Lib:Name> [--symbol]
static int cmdLibpack( int argc, char** argv )
{
    namespace fs = std::filesystem;

    if( argc < 3 )
    {
        fprintf( stderr, "usage: kpcli libpack footprints <dir> <out.nlpack> [--version V]\n"
                         "       kpcli libpack models <work dir of export_models.py> <out.nlpack> [--version V]\n"
                         "       kpcli libpack modelsfor <pack> <out.nlpack> <board>...\n"
                         "       kpcli libpack checkmodels <pack>\n"
                         "       kpcli libpack checkmesh <model.wrl, .stl or .obj>\n"
                         "       kpcli libpack symbols <dir of .kicad_sym / .kicad_symdir> <out.nlpack> [--version V]\n"
                         "       kpcli libpack check <pack> <dir>\n       kpcli libpack checksymbols <pack> <dir>\n"
                         "       kpcli libpack info <pack>\n"
                         "       kpcli libpack search <pack> <words...>\n"
                         "       kpcli libpack extract <pack> <Lib:Name>\n" );
        return 2;
    }

    std::string mode = argv[1];

    if( mode == "models" && argc >= 4 )
        return PackModels( argc, argv );

    if( mode == "modelsfor" )
        return PackModelsFor( argc, argv );

    if( mode == "checkmodels" )
        return CheckModels( argv[2] );

    if( mode == "checkmesh" )
        return CheckMesh( argv[2] );

    // KiCad's files as the repository has them: the Windows installer writes CRLF
    auto readUnix = []( const fs::path& aPath, std::string& aOut )
    {
        if( !readFile( aPath.string().c_str(), aOut ) )
            return false;

        aOut.erase( std::remove( aOut.begin(), aOut.end(), '\r' ), aOut.end() );
        return true;
    };

    // library -> footprint names, both in the order the apps list them
    auto scan = []( const fs::path& aRoot )
    {
        auto less = []( const std::string& a, const std::string& b )
        {
            auto key = []( const std::string& s )
            {
                std::string k = s;
                std::transform( k.begin(), k.end(), k.begin(), []( unsigned char c ) { return char( tolower( c ) ); } );
                return k;
            };

            std::string ka = key( a ), kb = key( b );
            return ka != kb ? ka < kb : a < b;
        };

        std::map<std::string, std::vector<std::string>, decltype( less )> libs( less );

        for( const auto& dir : fs::directory_iterator( aRoot ) )
        {
            if( !dir.is_directory() || dir.path().extension() != ".pretty" )
                continue;

            std::vector<std::string>& names = libs[dir.path().stem().string()];

            for( const auto& file : fs::directory_iterator( dir.path() ) )
            {
                if( file.path().extension() == ".kicad_mod" )
                    names.push_back( file.path().stem().string() );
            }

            std::sort( names.begin(), names.end(), less );
        }

        return std::vector<std::pair<std::string, std::vector<std::string>>>( libs.begin(), libs.end() );
    };

    if( mode == "footprints" && argc >= 4 )
    {
        std::string version;

        for( int i = 4; i + 1 < argc; ++i )
        {
            if( !strcmp( argv[i], "--version" ) )
                version = argv[++i];
        }

        kp::LibPackWriter writer( kp::LibPack::FOOTPRINTS, "KiCad footprint library", version, "CC-BY-SA 4.0" );
        size_t            files = 0, bytes = 0;

        for( const auto& [lib, names] : scan( argv[2] ) )
        {
            for( const std::string& name : names )
            {
                std::string text;

                if( !readUnix( fs::path( argv[2] ) / ( lib + ".pretty" ) / ( name + ".kicad_mod" ), text ) )
                {
                    fprintf( stderr, "cannot read %s:%s\n", lib.c_str(), name.c_str() );
                    return 1;
                }

                try
                {
                    writer.AddFootprint( lib, name, text );
                }
                catch( const std::exception& e )
                {
                    fprintf( stderr, "%s:%s: %s\n", lib.c_str(), name.c_str(), e.what() );
                    return 1;
                }

                ++files;
                bytes += text.size();
            }
        }

        if( files == 0 )
        {
            fprintf( stderr, "no .pretty folders with footprints in %s\n", argv[2] );
            return 1;
        }

        std::string out = writer.Finish();
        FILE*       f = fopen( argv[3], "wb" );
        bool        ok = f && fwrite( out.data(), 1, out.size(), f ) == out.size();

        if( f )
            ok = fclose( f ) == 0 && ok;

        printf( "footprints=%zu text=%.1fMB pack=%.2fMB %s\n", files, double( bytes ) / 1048576,
                double( out.size() ) / 1048576, ok ? "written" : "WRITE FAILED" );
        return ok ? 0 : 1;
    }

    if( mode == "symbols" && argc >= 4 )
    {
        std::string version;

        for( int i = 4; i + 1 < argc; ++i )
        {
            if( !strcmp( argv[i], "--version" ) )
                version = argv[++i];
        }

        kp::LibPackWriter     writer( kp::LibPack::SYMBOLS, "KiCad symbol library", version, "CC-BY-SA 4.0" );
        std::vector<fs::path> paths;
        size_t                symbols = 0;

        for( const auto& file : fs::directory_iterator( argv[2] ) )
        {
            if( isSymbolLibrary( file ) )
                paths.push_back( file.path() );
        }

        std::sort( paths.begin(), paths.end() );

        for( const fs::path& path : paths )
        {
            std::string text;

            try
            {
                if( !readSymbolLibrary( path, text ) )
                    throw std::runtime_error( "cannot read" );

                const kp::SymbolLibrary library( std::move( text ) );

                for( const kp::SymbolInfo& s : library.Symbols() )
                {
                    writer.AddSymbol( path.stem().string(), s.name, library.Text( s.name ), library.Version() );
                    ++symbols;
                }
            }
            catch( const std::exception& e )
            {
                fprintf( stderr, "%s: %s\n", path.string().c_str(), e.what() );
                return 1;
            }
        }

        std::string out = writer.Finish();
        FILE*       f = fopen( argv[3], "wb" );
        bool        ok = symbols > 0 && f && fwrite( out.data(), 1, out.size(), f ) == out.size();

        if( f )
            ok = fclose( f ) == 0 && ok;

        printf( "libraries=%zu symbols=%zu pack=%.2fMB %s\n", paths.size(), symbols, double( out.size() ) / 1048576,
                ok ? "written" : "WRITE FAILED" );
        return ok ? 0 : 1;
    }

    std::string data;

    if( !readFile( argv[2], data ) )
    {
        fprintf( stderr, "cannot read %s\n", argv[2] );
        return 1;
    }

    char  err[512] = { 0 };
    auto  start = std::chrono::steady_clock::now();
    auto* pack = kp_libpack_open( data.data(), data.size(), err, sizeof( err ) );
    auto  ms = [&]() { return std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - start ).count(); };

    if( !pack )
    {
        fprintf( stderr, "%s\n", err );
        return 1;
    }

    int rc = 0;

    if( mode == "info" )
    {
        printf( "%s %s (%s)\nlibraries: %d  items: %d  size: %.2f MB  opened in %.1f ms\n", kp_libpack_source( pack ),
                kp_libpack_version( pack ), kp_libpack_licence( pack ), kp_libpack_library_count( pack ),
                kp_libpack_item_count( pack ), double( data.size() ) / 1048576, ms() );
    }
    else if( mode == "search" )
    {
        std::string query;

        for( int i = 3; i < argc; ++i )
            query += std::string( i > 3 ? " " : "" ) + argv[i];

        std::vector<int32_t> hits( size_t( std::max( 1, kp_libpack_item_count( pack ) ) ) );
        start = std::chrono::steady_clock::now();

        int    n = kp_libpack_search( pack, query.c_str(), -1, hits.data(), int32_t( hits.size() ) );
        double took = ms();

        for( int i = 0; i < std::min( n, 20 ); ++i )
        {
            printf( "%s:%s\n", kp_libpack_library_name( pack, kp_libpack_item_library( pack, hits[size_t( i )] ) ),
                    kp_libpack_item_name( pack, hits[size_t( i )] ) );
        }

        printf( "matches: %d in %.1f ms\n", n, took );
    }
    else if( mode == "extract" && argc >= 4 )
    {
        size_t length = 0;
        bool   symbols = argc > 4 && !strcmp( argv[4], "--symbol" );
        int    item = kp_libpack_find( pack, argv[3] );
        char*  text = symbols ? kp_libpack_symbol( pack, item, &length ) : kp_libpack_read( pack, item, &length );

        if( text )
            fwrite( text, 1, length, stdout );
        else
            rc = 1;

        kp_libpack_text_free( text );
    }
    else if( mode == "checksymbols" && argc >= 4 )
    {
        int files = 0, symbols = 0, same = 0;

        for( const auto& file : fs::directory_iterator( argv[3] ) )
        {
            std::string text;

            if( !isSymbolLibrary( file ) || !readSymbolLibrary( file.path(), text ) )
                continue;

            const kp::SymbolLibrary library( std::move( text ) );
            ++files;

            for( const kp::SymbolInfo& s : library.Symbols() )
            {
                const std::string id = file.path().stem().string() + ":" + s.name;
                size_t            length = 0;
                char*             got = kp_libpack_symbol( pack, kp_libpack_find( pack, id.c_str() ), &length );
                const bool        ok = got && std::string( got, length ) == library.Single( s.name );

                ++symbols;
                same += ok;

                if( !ok && symbols - same <= 10 )
                    printf( "DIFFERENT %s\n", id.c_str() );

                kp_libpack_text_free( got );
            }
        }

        bool ok = same == symbols && symbols == kp_libpack_item_count( pack );
        printf( "libraries=%d symbols=%d same=%d pack items=%d: %s\n", files, symbols, same, kp_libpack_item_count( pack ),
                ok ? "OK" : "FAILED" );
        rc = ok ? 0 : 1;
    }
    else if( mode == "check" && argc >= 4 )
    {
        int same = 0, different = 0, files = 0;

        for( const auto& [lib, names] : scan( argv[3] ) )
        {
            for( const std::string& name : names )
            {
                std::string want;
                size_t      length = 0;
                std::string id = lib + ":" + name;
                char*       text = kp_libpack_read( pack, kp_libpack_find( pack, id.c_str() ), &length );
                bool        ok = text && readUnix( fs::path( argv[3] ) / ( lib + ".pretty" ) / ( name + ".kicad_mod" ), want )
                          && want.size() == length && !memcmp( want.data(), text, length );

                ++files;
                same += ok;
                different += !ok;

                if( !ok && different <= 10 )
                    printf( "DIFFERENT %s\n", id.c_str() );

                kp_libpack_text_free( text );
            }
        }

        bool ok = different == 0 && files == kp_libpack_item_count( pack );
        printf( "files=%d same=%d different=%d pack items=%d: %s\n", files, same, different, kp_libpack_item_count( pack ),
                ok ? "OK" : "FAILED" );
        rc = ok ? 0 : 1;
    }
    else
    {
        fprintf( stderr, "unknown libpack command\n" );
        rc = 2;
    }

    kp_libpack_free( pack );
    return rc;
}


// ---- footprint and symbol editor ----------------------------------------------------------

static bool isSymbolFile( const std::string& aPath )
{
    return std::filesystem::path( aPath ).extension() == ".kicad_sym";
}


static std::vector<kp_item> partEntries( kp_part* aPart, bool aPrint )
{
    std::vector<kp_item> items;
    const std::string    json = kp_part_entries_json( aPart );
    kp::JValue           list;
    std::string          error;

    if( !kp::ParseJson( json.data(), json.size(), list, error ) )
    {
        fprintf( stderr, "entries: %s\n", error.c_str() );
        return items;
    }

    for( const kp::JValue& e : list.arr )
    {
        items.push_back( { (int32_t) e.Get( "type" )->Num( 0 ), (int32_t) e.Get( "index" )->Num( 0 ), -1, 0, -1 } );

        if( aPrint )
            printf( "%3zu  %d:%d  %s | %s\n", items.size() - 1, items.back().type, items.back().index,
                    e.Get( "title" )->s.c_str(), e.Get( "detail" )->s.c_str() );
    }

    return items;
}


/// "-" nothing, "all", "pads" (also pins), "shapes", "reference" or numbers of the list: "0,3-5".
static std::vector<kp_item> partSelection( kp_part* aPart, const std::string& aText )
{
    const std::vector<kp_item> all = partEntries( aPart, false );
    std::vector<kp_item>       out;

    if( aText == "all" )
        return all;

    if( aText == "pads" || aText == "shapes" || aText == "reference" )
    {
        for( const kp_item& i : all )
        {
            const bool pad = i.type == KP_ITEM_PAD || i.type == KP_ITEM_SCH_PIN;

            if( aText == "pads" ? pad : i.type == ( aText == "shapes" ? KP_ITEM_SHAPE : KP_ITEM_TEXT ) )
                out.push_back( i );

            if( aText == "reference" && !out.empty() )
                break; // KiCad writes it first
        }

        return out;
    }

    std::stringstream parts( aText );
    std::string       part;

    while( aText != "-" && std::getline( parts, part, ',' ) )
    {
        const size_t dash = part.find( '-' );
        const size_t first = (size_t) atoi( part.c_str() );
        const size_t last = dash == std::string::npos ? first : (size_t) atoi( part.c_str() + dash + 1 );

        for( size_t i = first; i <= last && i < all.size(); ++i )
            out.push_back( all[i] );
    }

    return out;
}


/// Every item of a part: changing a field and setting it back, moving there and back, turning and
/// mirroring until it is where it was must not change the file. Returns the number of differences.
static int partSweep( kp_part* aPart, const std::string& aWhat, bool aVerbose )
{
    size_t               length = 0;
    const char*          text = kp_part_text( aPart, &length );
    const std::string    before( text, length );
    std::vector<kp_item> all = partEntries( aPart, false );
    char                 err[512] = { 0 };
    int                  bad = 0;

    auto tell = [&]( const std::string& aHow )
    {
        ++bad;

        if( bad > 3 && !aVerbose )
            return;

        const std::string after( kp_part_text( aPart, &length ), length );
        size_t            at = 0;

        while( at < before.size() && at < after.size() && before[at] == after[at] )
            ++at;

        const size_t from = at > 60 ? at - 60 : 0;
        printf( "%s: %s: %s\n  was: ...%s\n  now: ...%s\n", aWhat.c_str(), aHow.c_str(), err,
                kp::CompactTokens( kp::Tokens::Atom( before.substr( from, 120 ) ) ).c_str(), after.substr( from, 120 ).c_str() );
    };

    auto same = [&]()
    {
        const char* now = kp_part_text( aPart, &length );

        if( length == before.size() && memcmp( now, before.data(), length ) == 0 )
            return true;

        // (footprint generators have a layout of their own and write what is off, too)
        auto plain = []( const std::string& aText )
        {
            std::string out = kp::CompactTokens( kp::Tokens::Parse( aText ) );

            for( const auto& [from, to] : { std::make_pair( " -90)", " 270)" ), std::make_pair( " -0", " 0" ) } )
            {
                for( size_t at = out.find( from ); at != std::string::npos; at = out.find( from, at + 1 ) )
                {
                    if( from[2] != '0' || at + 3 >= out.size() || out[at + 3] != '.' )
                        out.replace( at, strlen( from ), to );
                }
            }

            for( const char* off : { "(hide no)", "(bold no)", "(italic no)", "(tags \"\")", "(descr \"\")" } )
            {
                for( size_t at = out.find( off ); at != std::string::npos; at = out.find( off, at ) )
                    out.erase( at > 0 && out[at - 1] == ' ' ? at - 1 : at, strlen( off ) + ( at > 0 && out[at - 1] == ' ' ? 1 : 0 ) );
            }

            return out;
        };

        return plain( std::string( now, length ) ) == plain( before );
    };

    auto back = [&]()
    {
        while( kp_part_undo( aPart ) )
        {
        }

        if( !same() )
            tell( "undo" );
    };

    // -1: the part itself
    for( int i = -1; i < (int) all.size(); ++i )
    {
        const kp_item*    item = i < 0 ? nullptr : &all[(size_t) i];
        const int         count = i < 0 ? 0 : 1;
        const std::string json = kp_part_fields_json( aPart, item, count );
        kp::JValue        fields;
        std::string       error;

        if( !kp::ParseJson( json.data(), json.size(), fields, error ) || fields.arr.empty() )
        {
            tell( "fields of item " + std::to_string( i ) + " " + error );
            continue;
        }

        bool derived = false;
        int  corners = 0;

        for( const kp::JValue& f : fields.arr )
            corners += f.Get( "key" )->s.compare( 0, 7, "corner." ) == 0 && f.Get( "value" )->s == "1";

        for( const kp::JValue& f : fields.arr )
        {
            const std::string key = f.Get( "key" )->s, type = f.Get( "type" )->s, value = f.Get( "value" )->s;
            derived = derived || key == "extends";

            // (what comes from the parent is the symbol's own once it was set)
            if( derived && key.compare( 0, 6, "field." ) == 0 )
                continue;

            // (a choice may take other settings with it: a pad's type its layers and its hole)
            // (bold sets the thickness as well, a corner has more digits in the file)
            if( type == "action" || type == "choice" || key == "field_add" || key == "extends" || key == "bold" || key == "corner" )
                continue;

            std::string other = type == "flag" ? value == "1" ? "0" : "1" : value + "x";

            if( type == "number" )
                other = value.empty() || atof( value.c_str() ) < 1.0 ? "1.5" : "0.75";

            err[0] = 0;
            const bool changed = kp_part_set( aPart, item, count, key.c_str(), other.c_str(), err, sizeof( err ) ) != 0;

            // the last cut corner of a chamfered pad has to stay
            if( key.compare( 0, 7, "corner." ) == 0 && value == "1" && corners == 1 )
            {
                if( changed || !same() )
                    tell( "the last cut corner of item " + std::to_string( i ) + " went" );

                back();
                continue;
            }

            if( !changed || same() )
                tell( "set " + key + " = " + other + " of item " + std::to_string( i ) + ": no change" );

            if( !kp_part_set( aPart, item, count, key.c_str(), value.c_str(), err, sizeof( err ) ) || !same() )
                tell( "set " + key + " = " + value + " of item " + std::to_string( i ) );

            back();
        }
    }

    const int n = (int) all.size();

    if( n )
    {
        auto both = [&]( const char* aHow, const std::function<bool()>& aStep, int aTimes )
        {
            err[0] = 0;
            bool ok = true;

            for( int k = 0; k < aTimes; ++k )
                ok = ok && aStep();

            if( !ok || !same() )
                tell( aHow );

            back();
        };

        double way = 1.27;
        both( "move", [&]() { way = -way; return kp_part_move( aPart, all.data(), n, way, 2 * way, err, sizeof( err ) ) == 1; }, 2 );
        both( "rotate", [&]() { return kp_part_rotate( aPart, all.data(), n, 0, 0, 90, err, sizeof( err ) ) == 1; }, 4 );
        both( "mirror", [&]() { return kp_part_mirror( aPart, all.data(), n, 0, 0, 1, err, sizeof( err ) ) == 1; }, 2 );
        both( "flip", [&]() { return kp_part_mirror( aPart, all.data(), n, 0, 0, 0, err, sizeof( err ) ) == 1; }, 2 );
    }

    return bad;
}


/// The library with only aName and the symbols it is derived from: a sweep of thousands of edits is
/// slow on megabytes of text.
static std::string smallLibrary( const std::string& aText, const std::string& aName )
{
    std::map<std::string, std::string> bodies;
    kp::Document                       doc;
    doc.Load( aText.data(), aText.size() );

    auto nameOf = []( const std::string& aBody, const char* aList )
    {
        const std::string head = std::string( "(" ) + aList + " \"";
        const size_t      at = aBody.find( head );
        const size_t      end = at == std::string::npos ? at : aBody.find( '"', at + head.size() );
        return end == std::string::npos ? std::string() : aBody.substr( at + head.size(), end - at - head.size() );
    };

    std::string out = "(kicad_symbol_lib", chain;

    for( size_t i = 0; i < doc.ItemCount(); ++i )
    {
        const std::string& body = doc.Item( i ).body;

        if( body.compare( 0, 7, "(symbol" ) == 0 )
            bodies[nameOf( body, "symbol" )] = body;
        else
            out += "\n\t" + body;
    }

    for( std::string name = aName; bodies.count( name ); )
    {
        const std::string body = bodies[name];
        chain = "\n\t" + body + chain;
        bodies.erase( name );
        name = nameOf( body.substr( 0, 300 ), "extends" );
    }

    return out + chain + "\n)\n";
}


/// kpcli partsweep <file or folder> [--every N] [-v]
static int cmdPartSweep( int argc, char** argv )
{
    namespace fs = std::filesystem;
    std::vector<fs::path> files;
    int                   every = 1, parts = 0, bad = 0, refused = 0;
    bool                  verbose = false;

    for( int i = 2; i < argc; ++i )
    {
        if( !strcmp( argv[i], "--every" ) && i + 1 < argc )
            every = std::max( 1, atoi( argv[++i] ) );
        else if( !strcmp( argv[i], "-v" ) )
            verbose = true;
    }

    if( fs::is_directory( argv[1] ) )
    {
        for( const auto& e : fs::recursive_directory_iterator( argv[1] ) )
        {
            if( e.path().extension() == ".kicad_mod" || e.path().extension() == ".kicad_sym" )
                files.push_back( e.path() );
        }

        std::sort( files.begin(), files.end() );
    }
    else
    {
        files.push_back( argv[1] );
    }

    int number = 0;

    for( const fs::path& path : files )
    {
        std::string              text;
        char                     err[512] = { 0 };
        std::vector<std::string> names = { "" };
        const bool               symbols = isSymbolFile( path.string() );
        readFile( path.string().c_str(), text );
        text.erase( std::remove( text.begin(), text.end(), '\r' ), text.end() );

        const std::string whole = text;

        if( symbols )
        {
            kp_symlib* lib = kp_symlib_open( text.data(), text.size(), err, sizeof( err ) );
            names.clear();

            for( int32_t i = 0; i < kp_symlib_count( lib ); ++i )
                names.push_back( kp_symlib_name( lib, i ) );

            kp_symlib_free( lib );
        }

        for( const std::string& name : names )
        {
            if( number++ % every )
                continue;

            if( symbols )
                text = smallLibrary( whole, name );

            kp_part* part = kp_part_open( symbols ? KP_PART_SYMBOL : KP_PART_FOOTPRINT, text.data(), text.size(), name.c_str(),
                                          err, sizeof( err ) );
            const std::string what = path.filename().string() + ( name.empty() ? "" : " " + name );

            if( !part )
            {
                printf( "%s: %s\n", what.c_str(), err );
                ++refused;
                continue;
            }

            size_t      length = 0;
            const char* same = kp_part_text( part, &length );

            if( length != text.size() || memcmp( same, text.data(), length ) != 0 )
            {
                printf( "%s: the text is not the file's\n", what.c_str() );
                ++bad;
            }

            const int found = partSweep( part, what, verbose );
            bad += found > 0;
            ++parts;
            kp_part_free( part );
        }
    }

    printf( "%d parts, %d with differences, %d not opened\n", parts, bad, refused );
    return bad || refused ? 1 : 0;
}


/// The part editor: kpcli part <file | --new footprint|symbol NAME> [--name SYMBOL] OPERATION...
///   list | check | text | fields SEL | set SEL KEY VALUE | move SEL DX DY | snap SEL GRID DX DY |
///   rotate SEL DEGREES | mirror SEL h|v (turn, flip: about the origin) | delete SEL |
///   dup SEL COLUMNS ROWS DX DY |
///   add WHAT "X Y X Y ..." TEXT | unit U STYLE | undo | redo | png FILE WIDTH GRID | out FILE
/// SEL: see partSelection. A refused operation ends with status 1; "!" in front expects that.
/// What every calculated antenna must be: matched at its frequency, plausible, and a footprint the editor opens.
static int checkAntenna( kp_antenna* aAntenna, int32_t aKind )
{
    const std::string result = kp_antenna_result_json( aAntenna );
    int               bad = 0;
    auto value = [&]( const char* aKey )
    {
        const size_t at = result.find( "\"" + std::string( aKey ) + "\":" );
        return at == std::string::npos ? NAN : atof( result.c_str() + at + strlen( aKey ) + 3 );
    };
    auto check = [&]( bool aGood, const char* aWhat )
    {
        printf( "%s %s\n", aGood ? "ok  " : "BAD ", aWhat );
        bad += !aGood;
    };
    const double f = value( "frequency" );
    const double least = aKind == KP_ANTENNA_PATCH ? 5.0 : 1.5;
    // a monopole has no size for the match; -11 dB was once the inverted F's first design, tuning had failed
    check( value( "atDb" ) < ( aKind == KP_ANTENNA_MONOPOLE ? -10.0 : -14.0 ), "matched at its frequency" );
    check( value( "lower" ) < f && value( "upper" ) > f, "the band holds the frequency" );
    check( result.find( "\"settled\":true" ) != std::string::npos, "the fields died away" );
    check( value( "efficiency" ) > 0.2 && value( "efficiency" ) <= 1.0, "efficiency" );
    check( value( "directivity" ) > least && value( "directivity" ) < 9.0, "directivity" );

    size_t      length = 0;
    const char* text = kp_antenna_footprint( aAntenna, nullptr, &length );
    char        err[512] = { 0 };
    kp_part*    part = kp_part_open( KP_PART_FOOTPRINT, text, length, nullptr, err, sizeof( err ) );
    check( part != nullptr, "the footprint opens" );

    if( part )
    {
        const std::string entries = kp_part_entries_json( part );
        const std::string problems = kp_part_check_json( part );
        size_t            pads = 0;

        for( size_t at = entries.find( "\"type\":1," ); at != std::string::npos; at = entries.find( "\"type\":1,", at + 1 ) )
            ++pads;

        check( pads == ( aKind == KP_ANTENNA_INVERTED_F ? 2u : 1u ), "pads" );
        check( problems == "[]", problems.c_str() );
        kp_part_free( part );
    }

    return bad ? 1 : 0;
}


/// A calculator by its id with "key=value" for its fields.
static kp::JValue runCalcTool( const std::string& aId, const std::vector<std::string>& aArgs, std::string& aError )
{
    kp::JValue        tools, result;
    const std::string list = kp_calc_tools_json();

    if( !kp::ParseJson( list.data(), list.size(), tools, aError ) )
        return result;

    for( size_t t = 0; t < tools.arr.size(); ++t )
    {
        if( tools.arr[t].Get( "id" )->s != aId )
            continue;

        const std::vector<kp::JValue>& fields = tools.arr[t].Get( "fields" )->arr;
        std::vector<std::string>       values;

        for( const kp::JValue& f : fields )
            values.push_back( f.Get( "value" )->s );

        for( const std::string& arg : aArgs )
        {
            const size_t eq = arg.find( '=' );
            size_t       k = 0;

            while( k < fields.size() && fields[k].Get( "key" )->s != arg.substr( 0, eq ) )
                ++k;

            if( eq == std::string::npos || k == fields.size() )
            {
                aError = "no field " + arg;
                return result;
            }

            values[k] = arg.substr( eq + 1 );
        }

        std::vector<const char*> pointers;

        for( const std::string& v : values )
            pointers.push_back( v.c_str() );

        const std::string text = kp_calc_tool_run_json( static_cast<int32_t>( t ), pointers.data(), static_cast<int32_t>( pointers.size() ) );
        kp::ParseJson( text.data(), text.size(), result, aError );
        return result;
    }

    aError = "no calculator " + aId;
    return result;
}


/// kpcli calc [ID [key=value ...]]: the calculators, or the rows of one ("heading/label = value [number]").
static int cmdCalc( int argc, char** argv )
{
    std::string error;

    if( argc < 2 )
    {
        kp::JValue        tools;
        const std::string list = kp_calc_tools_json();
        kp::ParseJson( list.data(), list.size(), tools, error );

        for( const kp::JValue& tool : tools.arr )
        {
            printf( "%s: %s. %s\n", tool.Get( "id" )->s.c_str(), tool.Get( "name" )->s.c_str(), tool.Get( "note" )->s.c_str() );

            for( const kp::JValue& f : tool.Get( "fields" )->arr )
            {
                printf( "    %s = %s %s  (%s)", f.Get( "key" )->s.c_str(), f.Get( "value" )->s.c_str(), f.Get( "unit" )->s.c_str(),
                        f.Get( "label" )->s.c_str() );

                for( const kp::JValue& c : f.Get( "choices" )->arr )
                    printf( " | %s", c.s.c_str() );

                printf( "\n" );
            }
        }

        return 0;
    }

    const kp::JValue result = runCalcTool( argv[1], std::vector<std::string>( argv + 2, argv + argc ), error );

    if( error.empty() && result.IsObject() )
        error = result.Get( "error" )->s;

    if( !error.empty() )
    {
        fprintf( stderr, "%s\n", error.c_str() );
        return 1;
    }

    std::string heading;

    for( const kp::JValue& row : result.Get( "rows" )->arr )
    {
        if( row.Get( "kind" )->s == "heading" )
            heading = row.Get( "label" )->s + "/";
        else if( row.Get( "kind" )->s == "note" )
            printf( "%s\n", row.Get( "value" )->s.c_str() );
        else
            printf( "%s%s = %s [%.10g]\n", heading.c_str(), row.Get( "label" )->s.c_str(), row.Get( "value" )->s.c_str(),
                    row.Get( "number" )->n );
    }

    return 0;
}


/// kpcli calccheck FILE: lines "ID|key=value|...|=>|heading/label|number", or "...|=>|error" for what must be refused.
static int cmdCalcCheck( const char* aPath )
{
    std::ifstream in( aPath );
    std::string   line;
    int           checked = 0, bad = 0;

    while( std::getline( in, line ) )
    {
        if( !line.empty() && line.back() == '\r' )
            line.pop_back();

        if( line.empty() || line[0] == '#' )
            continue;

        std::vector<std::string> parts;
        std::stringstream        words( line );

        for( std::string part; std::getline( words, part, '|' ); )
            parts.push_back( part );

        const auto arrow = std::find( parts.begin(), parts.end(), "=>" );

        if( parts.size() < 3 || arrow == parts.end() || arrow + 1 == parts.end() )
        {
            printf( "cannot read: %s\n", line.c_str() );
            ++bad;
            continue;
        }

        std::string      error, heading;
        const kp::JValue result = runCalcTool( parts[0], std::vector<std::string>( parts.begin() + 1, arrow ), error );
        const bool       refused = error.empty() && !result.Get( "error" )->s.empty();
        ++checked;

        if( *( arrow + 1 ) == "error" || refused || !error.empty() )
        {
            if( *( arrow + 1 ) != "error" || !refused )
            {
                printf( "%s: %s\n", line.c_str(), refused ? result.Get( "error" )->s.c_str() : error.empty() ? "not refused" : error.c_str() );
                ++bad;
            }

            continue;
        }

        const double want = atof( parts.back().c_str() );
        bool         found = false;

        for( const kp::JValue& row : result.Get( "rows" )->arr )
        {
            if( row.Get( "kind" )->s == "heading" )
                heading = row.Get( "label" )->s + "/";

            if( row.Get( "kind" )->s != "result" || heading + row.Get( "label" )->s != *( arrow + 1 ) )
                continue;

            found = true;
            const double got = row.Get( "number" )->n;

            if( std::fabs( got - want ) > 1e-6 * std::fabs( want ) + 1e-15 )
            {
                printf( "%s: %.10g\n", line.c_str(), got );
                ++bad;
            }

            break;
        }

        if( !found )
        {
            printf( "%s: no such row\n", line.c_str() );
            ++bad;
        }
    }

    printf( "%d checked, %d wrong\n", checked, bad );
    return bad || !checked ? 1 : 0;
}


/// The pads "U1.3,J1.1" of a board (every pad with that number), with what stands behind ":" of each.
static std::vector<std::pair<int, double>> padsNamed( const kp::Board& aBoard, const std::string& aText )
{
    std::vector<std::pair<int, double>> out;
    std::stringstream                   names( aText );

    for( std::string one; std::getline( names, one, ',' ); )
    {
        const size_t colon = one.find( ':' ), dot = one.find( '.' );
        const double value = colon == std::string::npos ? 0.0 : atof( one.c_str() + colon + 1 );
        const std::string name = one.substr( 0, colon );

        for( size_t p = 0; p < aBoard.pads.size(); ++p )
        {
            const kp::Pad& pad = aBoard.pads[p];

            if( pad.footprint >= 0 && dot != std::string::npos
                && aBoard.footprints[(size_t) pad.footprint].reference == name.substr( 0, dot ) && pad.number == name.substr( dot + 1 ) )
                out.emplace_back( (int) p, value );
        }
    }

    return out;
}


/// kpcli flow BOARD NET from=U1.3[,...] to=R1.1:AMPS[,...] [cell=MM] [celsius=T] [plating=MM] [copper=1]
///   [map=1] [png=FILE] [what=drop|density] [width=PIXELS]
static int cmdFlow( int argc, char** argv )
{
    std::map<std::string, std::string> set;

    for( int a = 3; a < argc; ++a )
    {
        if( const char* equals = strchr( argv[a], '=' ) )
            set[std::string( argv[a], (size_t) ( equals - argv[a] ) )] = equals + 1;
    }

    std::string data;

    if( argc < 3 || !readFile( argv[1], data ) )
    {
        fprintf( stderr, "flow BOARD NET from=U1.3[,...] to=R1.1:AMPS[,...] [cell=MM] [celsius=T] [plating=MM] [copper=1]\n"
                         "     [png=FILE] [what=drop|density] [width=PIXELS]\n" );
        return 2;
    }

    kp::Board board;
    kp::LoadBoard( board, data.data(), data.size() );
    kp::FlowSettings s;

    for( size_t n = 1; n < board.nets.size(); ++n )
    {
        if( board.nets[n] == argv[2] )
            s.net = (int) n;
    }

    if( set.count( "copper" ) )
    {
        for( const kp::NetCopper& c : kp::CopperOfNet( board, s.net ) )
        {
            for( const auto& path : c.outlines )
            {
                printf( "%s", board.layers[(size_t) c.layer].canonical.c_str() );

                for( const kp::Pt& p : path )
                    printf( " %.6f %.6f", p.x, p.y );

                printf( "\n" );
            }
        }

        return 0;
    }

    for( const auto& p : padsNamed( board, set["from"] ) )
        s.sources.push_back( p.first );

    for( const auto& p : padsNamed( board, set["to"] ) )
        s.loads.push_back( { p.first, p.second } );

    s.cell = atof( set["cell"].c_str() );

    if( set.count( "celsius" ) )
        s.celsius = atof( set["celsius"].c_str() );

    if( set.count( "plating" ) )
        s.plating = atof( set["plating"].c_str() );

    kp::FlowResult r;
    std::string    error;
    const auto     begin = std::chrono::steady_clock::now();

    if( !kp::SolveCopperFlow( board, s, r, error ) )
    {
        printf( "refused: %s\n", error.c_str() );
        return 1;
    }

    auto padName = [&]( int aPad )
    {
        const kp::Pad& p = board.pads[(size_t) aPad];
        return ( p.footprint >= 0 ? board.footprints[(size_t) p.footprint].reference : std::string( "?" ) ) + "." + p.number;
    };

    for( const auto& l : r.loads )
        printf( l.connected ? "%s %g A drop %.6f mV %.6f mOhm\n" : "%s %g A not connected\n", padName( l.pad ).c_str(), l.amps,
                l.drop * 1e3, l.drop / l.amps * 1e3 );

    printf( "worst %.6f mV, %.6f mW, densest %.3f A/mm2 at %.3f %.3f %s\n", r.maxDrop * 1e3, r.watts * 1e3, r.maxDensity,
            r.hottest.x, r.hottest.y, r.hottestLayer >= 0 ? board.layers[(size_t) r.hottestLayer].canonical.c_str() : "-" );

    if( !r.barrels.empty() )
        printf( "%zu holes carry current, the most %.4f A\n", r.barrels.size(), r.barrels.front().amps );

    fprintf( stderr, "cell %.4f mm, %d x %d, %d unknown, %d steps, %.0f ms\n", r.cell, r.columns, r.rows, r.unknowns, r.steps,
             std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - begin ).count() );

    // the triangles of the map: all copper in the first step, less in every other one
    for( size_t k = 0; set.count( "map" ) && k < r.sheets.size(); ++k )
    {
        double copper = 0, before = 1e300;
        size_t points = 0;
        const auto start = std::chrono::steady_clock::now();

        for( const kp::NmPath& p : r.sheets[k].copper )
            copper += Clipper2Lib::Area( p ) / 1e12;

        for( int step = 0; step < 24; ++step )
        {
            const std::vector<float> t = kp::FlowTriangles( r, k, set["what"] == "density", step, 24 );
            double                   area = 0;

            for( size_t n = 0; n + 5 < t.size(); n += 6 )
                area += std::fabs( ( (double) t[n + 2] - t[n] ) * ( (double) t[n + 5] - t[n + 1] )
                                   - ( (double) t[n + 4] - t[n] ) * ( (double) t[n + 3] - t[n + 1] ) ) / 2;

            if( step == 0 )
                printf( "map %s copper %.4f mm2, drawn %.4f mm2\n", board.layers[(size_t) r.sheets[k].layer].canonical.c_str(), copper, area );

            if( area > before * 1.0001 )
                printf( "step %d is larger than the one before\n", step );

            before = area;
            points += t.size() / 2;
        }

        fprintf( stderr, "%zu triangles, %.0f ms\n", points / 3,
                 std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - start ).count() );
    }

    if( set.count( "png" ) )
    {
        // the layers side by side, the colour from dark (nothing) to bright (the most)
        static const double ramp[][3] = { { 60, 20, 90 }, { 140, 41, 99 }, { 211, 67, 67 }, { 246, 131, 40 }, { 252, 255, 164 } };
        const bool   density = set["what"] == "density";
        const int    width = set.count( "width" ) ? atoi( set["width"].c_str() ) : 900;
        const double scale = width / ( r.columns * r.cell );
        const int    height = std::max( 1, (int) std::lround( r.rows * r.cell * scale ) ), gap = 12;
        const int    total = (int) r.sheets.size() * ( width + gap ) - gap;
        std::vector<uint8_t> img( (size_t) total * (size_t) height * 3, 18 );
        const double         top = density ? r.usualDensity : r.maxDrop;

        for( size_t k = 0; k < r.sheets.size(); ++k )
        {
            const auto& cells = density ? r.sheets[k].density : r.sheets[k].drop;

            for( int y = 0; y < height; ++y )
            {
                for( int x = 0; x < width; ++x )
                {
                    const int   i = std::min( r.columns - 1, (int) ( x / scale / r.cell ) );
                    const int   j = std::min( r.rows - 1, (int) ( y / scale / r.cell ) );
                    const float v = cells[(size_t) j * (size_t) r.columns + (size_t) i];
                    uint8_t*    px = &img[( (size_t) y * (size_t) total + k * (size_t) ( width + gap ) + (size_t) x ) * 3];

                    if( std::isnan( v ) )
                        continue;

                    const double t = std::clamp( v / top, 0.0, 1.0 ) * 4;
                    const int    a = std::min( 3, (int) t );

                    for( int c = 0; c < 3; ++c )
                        px[c] = (uint8_t) std::lround( ramp[a][c] + ( ramp[a + 1][c] - ramp[a][c] ) * ( t - a ) );
                }
            }
        }

        if( !stbi_write_png( set["png"].c_str(), total, height, 3, img.data(), total * 3 ) )
            return 1;
    }

    return 0;
}


/// kpcli picture IN.pgm OUT.kicad_mod [width=MM] [threshold=N] [invert=1] [speck=MM2] [layer=F.SilkS] [name=...]
static int cmdPicture( int argc, char** argv )
{
    if( argc < 3 )
    {
        fprintf( stderr, "picture IN.pgm OUT.kicad_mod [width=MM] [threshold=N] [invert=1] [speck=MM2] [layer=F.SilkS] [name=...]\n" );
        return 2;
    }

    std::vector<uint8_t> grey;
    int                  columns = 0, rows = 0, white = 0;
    bool                 rgba = false;

    if( FILE* f = fopen( argv[1], "rb" ) )
    {
        bool good = fscanf( f, "P5 %d %d %d", &columns, &rows, &white ) == 3 && fgetc( f ) != EOF;

        if( !good )
        {
            rewind( f );
            rgba = good = fscanf( f, "P7 WIDTH %d HEIGHT %d DEPTH 4 MAXVAL %d TUPLTYPE RGB_ALPHA ENDHDR", &columns, &rows,
                                  &white ) == 3 && fgetc( f ) != EOF;
        }

        if( good && columns > 0 && rows > 0 && columns <= 4096 && rows <= 4096 && white == 255 )
        {
            grey.resize( (size_t) columns * rows * ( rgba ? 4 : 1 ) );

            if( fread( grey.data(), 1, grey.size(), f ) != grey.size() )
                grey.clear();
        }

        fclose( f );
    }

    // (a PAM file is not premultiplied)
    for( size_t n = 0; rgba && n + 3 < grey.size(); n += 4 )
    {
        for( size_t k = 0; k < 3; ++k )
            grey[n + k] = (uint8_t) ( ( grey[n + k] * grey[n + 3] + 127 ) / 255 );
    }

    kp_picture* p = grey.empty() ? nullptr
                    : rgba       ? kp_picture_create_rgba( grey.data(), columns, rows )
                                 : kp_picture_create( grey.data(), columns, rows );

    if( !p )
    {
        fprintf( stderr, "not a binary PGM (or PAM with RGB_ALPHA) with 8 bits and up to 4096 pixels a side\n" );
        return 2;
    }

    kp_picture_settings s { kp_picture_threshold( p ), kp_picture_light_on_dark( p ), 20.0, 0.01 };
    std::string         layer = "F.SilkS";
    std::string         name = "Picture";

    for( int i = 3; i < argc; ++i )
    {
        const std::string arg = argv[i];
        const size_t      eq = std::min( arg.find( '=' ), arg.size() );
        const std::string key = arg.substr( 0, eq ), value = eq < arg.size() ? arg.substr( eq + 1 ) : "";

        if( key == "width" )
            s.width_mm = atof( value.c_str() );
        else if( key == "threshold" )
            s.threshold = atoi( value.c_str() );
        else if( key == "invert" )
            s.inverted = atoi( value.c_str() );
        else if( key == "speck" )
            s.speck_mm2 = atof( value.c_str() );
        else if( key == "layer" )
            layer = value;
        else if( key == "name" )
            name = value;
    }

    kp_picture_info info;
    char            err[256] = "";
    int             rc = 1;

    if( kp_picture_trace( p, &s, &info, err, sizeof( err ) ) )
    {
        size_t      length = 0;
        const char* text = kp_picture_footprint( p, name.c_str(), layer.c_str(), &length );
        rc = 0;

        if( strcmp( argv[2], "-" ) )
        {
            FILE* f = fopen( argv[2], "wb" );

            if( !f || fwrite( text, 1, length, f ) != length )
                rc = 1;

            if( f )
                fclose( f );
        }

        printf( "threshold %d inverted %d size %.4f %.4f pieces %d points %d thin %.4f bytes %zu box %.4f %.4f %.4f %.4f\n", s.threshold, s.inverted,
                info.width_mm, info.height_mm, info.pieces, info.points, info.thin, length, info.box[0], info.box[1], info.box[2],
                info.box[3] );
    }
    else
    {
        fprintf( stderr, "%s\n", err );
    }

    kp_picture_free( p );
    return rc;
}


/// kpcli antenna KIND MHZ [key=value ...] [--run | --tune] [--check] [--quality Q] [--threads N] [--steps N]
///               [--json] [--shape] [-o FILE]
static int cmdAntenna( int argc, char** argv )
{
    if( argc < 3 )
    {
        fprintf( stderr, "antenna patch|ifa|monopole MHZ [key=value ...] [--run | --tune] [--check] [--json] [-o FILE]\n" );
        return 2;
    }

    const int32_t kind = !strcmp( argv[1], "patch" )  ? KP_ANTENNA_PATCH
                         : !strcmp( argv[1], "ifa" ) ? KP_ANTENNA_INVERTED_F
                                                     : KP_ANTENNA_MONOPOLE;
    kp_antenna*   a = kp_antenna_create( kind, atof( argv[2] ), 4.4, 0.02, kind == KP_ANTENNA_PATCH ? 1.6 : 0.8, 0.035 );
    bool          run = false;
    bool          tune = false;
    bool          json = false;
    bool          shape = false;
    bool          check = false;
    double        quality = 1.0;
    int32_t       threads = 0;
    const char*   out = nullptr;
    char          err[512] = { 0 };

    for( int i = 3; i < argc; ++i )
    {
        const std::string arg = argv[i];
        const size_t      eq = arg.find( '=' );

        if( arg == "--run" )
            run = true;
        else if( arg == "--tune" )
            run = tune = true;
        else if( arg == "--json" )
            json = true;
        else if( arg == "--shape" )
            shape = true;
        else if( arg == "--check" )
            check = true;
        else if( arg == "--quality" && i + 1 < argc )
            quality = atof( argv[++i] );
        else if( arg == "--threads" && i + 1 < argc )
            threads = atoi( argv[++i] );
        else if( arg == "--steps" && i + 1 < argc )
            kp_antenna_limit_steps( a, atoi( argv[++i] ) );
        else if( arg == "-o" && i + 1 < argc )
            out = argv[++i];
        else if( eq == std::string::npos
                 || !kp_antenna_set( a, arg.substr( 0, eq ).c_str(), arg.substr( eq + 1 ).c_str(), err, sizeof( err ) ) )
        {
            fprintf( stderr, "%s: %s\n", arg.c_str(), err[0] ? err : "unknown" );
            kp_antenna_free( a );
            return 2;
        }
    }

    int rc = 0;

    if( run && kp_antenna_run( a, tune ? 1 : 0, quality, threads, err, sizeof( err ) ) != 1 )
    {
        fprintf( stderr, "%s\n", err );
        rc = 1;
    }

    if( !rc && json )
    {
        printf( "%s\n", kp_antenna_fields_json( a ) );
        printf( "%s\n", kp_antenna_result_json( a ) );
    }
    else if( !rc )
    {
        // key=value of every size, then the first numbers of the result
        const std::string fields = kp_antenna_fields_json( a );
        size_t            at = 0;

        while( ( at = fields.find( "\"key\":\"", at ) ) != std::string::npos )
        {
            const size_t k = at + 7;
            const size_t v = fields.find( "\"value\":\"", k ) + 9;
            printf( "%s=%s ", fields.substr( k, fields.find( '"', k ) - k ).c_str(),
                    fields.substr( v, fields.find( '"', v ) - v ).c_str() );
            at = v;
        }

        const std::string result = kp_antenna_result_json( a );
        printf( "\n%s\n", result.substr( 0, result.find( ",\"mhz\"" ) ).c_str() );
    }

    if( !rc && shape )
        printf( "%s\n", kp_antenna_shape_json( a ) );

    if( !rc && check )
        rc = checkAntenna( a, kind );

    if( !rc && out )
    {
        size_t            length = 0;
        const char*       text = kp_antenna_footprint( a, nullptr, &length );
        FILE*             file = fopen( out, "wb" );
        rc = file && fwrite( text, 1, length, file ) == length ? 0 : 1;

        if( file )
            fclose( file );
    }

    kp_antenna_free( a );
    return rc;
}


static int cmdPart( int argc, char** argv )
{
    char        err[512] = { 0 };
    std::string text, name;
    kp_part*    part = nullptr;
    int         i = 2;

    if( !strcmp( argv[1], "--new" ) && argc > 3 )
    {
        part = kp_part_new( !strcmp( argv[2], "symbol" ) ? KP_PART_SYMBOL : KP_PART_FOOTPRINT, argv[3], err, sizeof( err ) );
        i = 4;
    }
    else if( readFile( argv[1], text ) )
    {
        if( argc > 3 && !strcmp( argv[2], "--name" ) )
        {
            name = argv[3];
            i = 4;
        }

        part = kp_part_open( isSymbolFile( argv[1] ) ? KP_PART_SYMBOL : KP_PART_FOOTPRINT, text.data(), text.size(),
                             name.c_str(), err, sizeof( err ) );
    }

    if( !part )
    {
        fprintf( stderr, "%s\n", err[0] ? err : "cannot read the file" );
        return 1;
    }

    auto next = [&]() -> const char* { return i < argc ? argv[i++] : ""; };
    int  rc = 0;

    while( i < argc && !rc )
    {
        std::string op = next();
        const bool  refuse = op[0] == '!';
        int         done = 1;
        err[0] = 0;

        if( refuse )
            op.erase( 0, 1 );

        if( op == "list" )
        {
            printf( "%s, unit %d of %d, body style %d of %d\n", kp_part_name( part ), kp_part_unit( part ),
                    kp_part_unit_count( part ), kp_part_body_style( part ), kp_part_body_style_count( part ) );
            partEntries( part, true );
        }
        else if( op == "check" || op == "fields" )
        {
            std::vector<kp_item> items;

            if( op == "fields" )
                items = partSelection( part, next() );

            const std::string json = op == "check" ? kp_part_check_json( part )
                                                   : kp_part_fields_json( part, items.data(), (int32_t) items.size() );
            kp::JValue        list;
            std::string       error;
            done = kp::ParseJson( json.data(), json.size(), list, error );

            for( const kp::JValue& e : list.arr )
            {
                if( op == "check" )
                    printf( "- %s (%zu)\n", e.Get( "text" )->s.c_str(), e.Get( "items" )->arr.size() );
                else
                    printf( "%s = %s%s  [%s] %s\n", e.Get( "key" )->s.c_str(), e.Get( "value" )->s.c_str(),
                            e.Get( "mixed" )->b ? " (mixed)" : "", e.Get( "group" )->s.c_str(), e.Get( "label" )->s.c_str() );
            }
        }
        else if( op == "text" )
        {
            size_t      length = 0;
            const char* t = kp_part_text( part, &length );
            fwrite( t, 1, length, stdout );
        }
        else if( op == "undo" )
        {
            done = kp_part_undo( part );
        }
        else if( op == "redo" )
        {
            done = kp_part_redo( part );
        }
        else if( op == "unit" )
        {
            const int unit = atoi( next() );
            kp_part_set_view( part, unit, atoi( next() ) );
            done = kp_part_unit( part ) == unit;
        }
        else if( op == "out" )
        {
            size_t        length = 0;
            const char*   t = kp_part_text( part, &length );
            std::ofstream f( next(), std::ios::binary );
            f.write( t, (std::streamsize) length );
            done = f.good();
        }
        else if( op == "png" )
        {
            char*  args[] = { argv[1], (char*) next(), (char*) next() };
            g_board = kp_part_board( part, atof( next() ), err, sizeof( err ) );
            done = g_board && cmdRender( 3, args ) == 0;
            g_board = nullptr;
        }
        else if( op == "hit" )
        {
            // what a tap finds: item, may it be edited, triangles of its highlight, size
            const double x = atof( next() );
            const double y = atof( next() );
            kp_item      hits[16];
            kp_board*    b = kp_part_board( part, 0.0, err, sizeof( err ) );
            const int    count = b ? kp_board_pick( b, x, y, 0.2, nullptr, 0, 0, 0, hits, 16 ) : 0;

            for( int i = 0; i < count; ++i )
            {
                double box[4] = { 0, 0, 0, 0 };
                kp_board_item_bounds( b, &hits[i], 0, box, box + 1, box + 2, box + 3 );
                printf( "  hit %d:%d editable %d, %d ranges, %.2f x %.2f mm\n", hits[i].type, hits[i].index,
                        kp_part_has( part, hits[i].type, hits[i].index ), kp_board_item_ranges( b, &hits[i], 0, nullptr, 0 ),
                        box[2] - box[0], box[3] - box[1] );
            }

            kp_board_free( b );
            done = count > 0;
        }
        else if( op == "add" )
        {
            const std::string   what = next();
            std::stringstream   numbers( next() );
            std::vector<double> xy;
            double              v = 0;
            kp_item             made;

            while( numbers >> v )
                xy.push_back( v );

            done = kp_part_add( part, what.c_str(), xy.data(), (int32_t) xy.size() / 2, next(), &made, err, sizeof( err ) );
        }
        else
        {
            const std::string          chosen = next();
            const std::vector<kp_item> items = partSelection( part, chosen );
            const kp_item*             p = items.data();
            const int32_t              n = (int32_t) items.size();

            if( !n && chosen != "-" )
            {
                snprintf( err, sizeof( err ), "nothing is selected" );
                done = 0;
            }
            else if( op == "set" )
            {
                const char* key = next();
                done = kp_part_set( part, p, n, key, next(), err, sizeof( err ) );
            }
            else if( op == "move" || op == "snap" )
            {
                const double grid = op == "snap" ? atof( next() ) : 0.0;
                double       dx = atof( next() );
                double       dy = atof( next() );
                kp_part_snap( part, p, n, grid, &dx, &dy );
                done = kp_part_move( part, p, n, dx, dy, err, sizeof( err ) );
            }
            else if( op == "rotate" || op == "mirror" || op == "turn" || op == "flip" )
            {
                double x = 0, y = 0;

                if( op == "rotate" || op == "mirror" )
                    kp_part_centre( part, p, n, 0.0, &x, &y );

                done = op == "rotate" || op == "turn" ? kp_part_rotate( part, p, n, x, y, atoi( next() ), err, sizeof( err ) )
                                      : kp_part_mirror( part, p, n, x, y, !strcmp( next(), "h" ), err, sizeof( err ) );
            }
            else if( op == "delete" )
            {
                done = kp_part_delete( part, p, n, err, sizeof( err ) );
            }
            else if( op == "dup" )
            {
                const int    columns = atoi( next() ), rows = atoi( next() );
                const double dx = atof( next() ), dy = atof( next() );
                done = kp_part_duplicate( part, p, n, columns, rows, dx, dy, nullptr, 0, err, sizeof( err ) );
            }
            else
            {
                snprintf( err, sizeof( err ), "unknown operation" );
                done = 0;
            }
        }

        if( ( done == 0 ) != refuse )
        {
            fprintf( stderr, "%s: %s\n", op.c_str(), refuse ? "was not refused" : err[0] ? err : "failed" );
            rc = 1;
        }
    }

    kp_part_free( part );
    return rc;
}


/// The bill of materials as CSV; the counts go to stderr.
static int cmdBom( int argc, char** argv )
{
    auto has = [&]( const char* aFlag )
    { return std::any_of( argv + 1, argv + argc, [&]( const char* a ) { return !strcmp( a, aFlag ); } ); };

    kp_board* b = load( argv[0] );

    if( !b )
        return 1;

    kp_bom* bom = kp_sch_bom( b, !has( "--single" ), has( "--no-dnp" ), !has( "--no-ranges" ) );

    if( !bom )
    {
        fprintf( stderr, "%s is no schematic\n", argv[0] );
        kp_board_free( b );
        return 1;
    }

    fputs( kp_bom_csv( bom, nullptr ), stdout );
    fprintf( stderr, "%d parts, %d lines, %d DNP, %d unannotated\n", kp_bom_part_count( bom ), kp_bom_line_count( bom ),
             kp_bom_dnp_count( bom ), kp_bom_unannotated_count( bom ) );
    kp_bom_free( bom );
    kp_board_free( b );
    return 0;
}


/// pictures <file.kicad_sch|file.kicad_wks>: place, size (mm) and rectangles of every picture in one file, for
/// tools/oracle/image_check.py.
static int cmdPictures( const char* aPath )
{
    std::string data;

    if( !readFile( aPath, data ) )
        return 1;

    auto print = []( const kp::Pt& aPos, const kp::StoredImage& aImage )
    {
        kp::Pixels     p;
        bool           ok = kp::ReadPicture( *aImage.file, p );
        int            w = p.width, h = p.height;
        kp::ImageTiles t = kp::TileImage( std::move( p ) );
        printf( "%.4f %.4f %.4f %.4f pixels %d %d drawn %d %d tiles %zu colours %zu%s\n", aPos.x, aPos.y, aImage.width,
                aImage.height, w, h, t.width, t.height, t.tiles.size(), t.palette.size(), ok ? "" : " UNREADABLE" );
    };

    if( std::string( aPath ).find( ".kicad_wks" ) != std::string::npos )
    {
        kp::DrawingSheet sheet = kp::ParseDrawingSheet( data.data(), data.size() );

        for( const kp::SheetItem& item : sheet.items )
        {
            if( item.kind == kp::SheetItem::BITMAP )
                print( sheet.Place( item.start, item, 0, 297, 210 ), item.image );
        }

        return 0;
    }

    kp::Schematic sch;
    kp::LoadSchematic( sch, { { "file.kicad_sch", data } }, 0 );

    for( const kp::SchImage& im : sch.screens[0].images )
        print( im.pos, im.image );

    return 0;
}


/// pngcheck <list>: lines "file.png width height crc32-of-rgba" beside the files. Every file is then read again
/// cut short at every length and with single bytes changed: it may fail, it must not crash.
static int cmdPngCheck( const char* aList )
{
    std::ifstream in( aList );
    std::string   name;
    unsigned      width, height, crc;
    int           files = 0, wrong = 0;
    size_t        damaged = 0, accepted = 0;

    while( in >> name >> std::dec >> width >> height >> std::hex >> crc )
    {
        std::string data;
        kp::Pixels  p;
        ++files;

        if( !readFile( ( std::filesystem::path( aList ).parent_path() / name ).string().c_str(), data ) )
        {
            printf( "%s cannot be read\n", name.c_str() );
            return 1;
        }

        const uint8_t* bytes = reinterpret_cast<const uint8_t*>( data.data() );
        bool           ok = kp::ReadPng( bytes, data.size(), p );
        unsigned       got = (unsigned) crc32( 0, p.rgba.data(), (uInt) p.rgba.size() );

        if( !ok || (unsigned) p.width != width || (unsigned) p.height != height || got != crc )
        {
            printf( "%s: %s, %d x %d, crc %08x and not %08x\n", name.c_str(), ok ? "read" : "REFUSED", p.width, p.height, got, crc );
            ++wrong;
        }

        for( size_t n = 0; n < data.size(); ++n, ++damaged )
        {
            std::vector<uint8_t> cut( bytes, bytes + n );
            accepted += kp::ReadPng( cut.data(), cut.size(), p );
        }

        for( size_t n = 0; n < data.size(); ++n )
        {
            for( uint8_t change : { 0x01, 0x80, 0xFF } )
            {
                std::vector<uint8_t> bad( bytes, bytes + data.size() );
                bad[n] ^= change;
                ++damaged;
                accepted += kp::ReadPng( bad.data(), bad.size(), p, 1000000 );
            }
        }
    }

    printf( "%d files, %d wrong, %zu damaged ones read without a crash (%zu still a picture)\n", files, wrong, damaged, accepted );
    return files && !wrong ? 0 : 1;
}


/// jpegcheck <list> [nodamage]: lines "file.jpg file.png largest mean" beside the files; the pictures may differ by so
/// much in one sample and on average. Then every file is read again cut short and damaged, as pngcheck does.
static int cmdJpegCheck( const char* aList, bool aDamage )
{
    std::ifstream in( aList );
    std::string   name, other;
    double        largest, mean;
    int           files = 0, wrong = 0;
    size_t        damaged = 0, accepted = 0;

    while( in >> name >> other >> largest >> mean )
    {
        const auto  folder = std::filesystem::path( aList ).parent_path();
        std::string data, wanted;
        kp::Pixels  p, q;
        ++files;

        if( !readFile( ( folder / name ).string().c_str(), data ) || !readFile( ( folder / other ).string().c_str(), wanted )
            || !kp::ReadPicture( wanted, q ) )
        {
            printf( "%s or %s cannot be read\n", name.c_str(), other.c_str() );
            return 1;
        }

        const uint8_t* bytes = reinterpret_cast<const uint8_t*>( data.data() );
        kp::JpegSize   size;
        const bool     ok = kp::ReadJpeg( bytes, data.size(), p ) && kp::ReadJpegSize( bytes, data.size(), size );
        const bool     same = ok && p.width == q.width && p.height == q.height && size.width == p.width && size.height == p.height;
        double         worst = 0, sum = 0;

        for( size_t i = 0; same && i < p.rgba.size(); ++i )
        {
            double off = std::abs( p.rgba[i] - q.rgba[i] );
            worst = std::max( worst, off );
            sum += off;
        }

        sum /= std::max<size_t>( p.rgba.size(), 1 );

        if( !same || worst > largest || sum > mean )
        {
            printf( "%s: %s, %d x %d and not %d x %d, off by %.0f at most and %.4f on average\n", name.c_str(),
                    ok ? "read" : "REFUSED", p.width, p.height, q.width, q.height, worst, sum );
            ++wrong;
        }

        for( size_t n = 0; aDamage && n < data.size(); ++n, ++damaged )
        {
            std::vector<uint8_t> cut( bytes, bytes + n );
            accepted += kp::ReadJpeg( cut.data(), cut.size(), p );
            kp::ReadJpegSize( cut.data(), cut.size(), size );
        }

        for( size_t n = 0; aDamage && n < data.size(); ++n )
        {
            for( uint8_t change : { 0x01, 0x10, 0x80, 0xFF } )
            {
                std::vector<uint8_t> bad( bytes, bytes + data.size() );
                bad[n] ^= change;
                ++damaged;
                accepted += kp::ReadJpeg( bad.data(), bad.size(), p, 1000000 );
                kp::ReadJpegSize( bad.data(), bad.size(), size );
            }
        }
    }

    printf( "%d files, %d wrong, %zu damaged ones read without a crash (%zu still a picture)\n", files, wrong, damaged, accepted );
    return files && !wrong ? 0 : 1;
}


int main( int argc, char** argv )
{
    loadTranslations();

    if( argc >= 3 && !strcmp( argv[1], "jpegcheck" ) )
        return cmdJpegCheck( argv[2], argc < 4 || strcmp( argv[3], "nodamage" ) );

    if( argc >= 3
        && ( !strcmp( argv[1], "fpgen" ) || !strcmp( argv[1], "symgen" ) || !strcmp( argv[1], "symlib" )
             || !strcmp( argv[1], "libtable" ) ) )
    {
        return cmdLibgen( argc - 1, argv + 1 );
    }

    if( argc >= 2 && !strcmp( argv[1], "flow" ) )
        return cmdFlow( argc - 1, argv + 1 );

    if( argc >= 3 && !strcmp( argv[1], "lengths" ) )
        return cmdLengths( argv[2] );

    if( argc >= 2 && !strcmp( argv[1], "calc" ) )
        return cmdCalc( argc - 1, argv + 1 );

    if( argc >= 3 && !strcmp( argv[1], "calccheck" ) )
        return cmdCalcCheck( argv[2] );

    if( argc >= 3 && !strcmp( argv[1], "picture" ) )
        return cmdPicture( argc - 1, argv + 1 );

    if( argc >= 3 && !strcmp( argv[1], "antenna" ) )
        return cmdAntenna( argc - 1, argv + 1 );

    if( argc >= 3 && !strcmp( argv[1], "part" ) )
        return cmdPart( argc - 1, argv + 1 );

    if( argc >= 3 && !strcmp( argv[1], "partsweep" ) )
        return cmdPartSweep( argc - 1, argv + 1 );

    if( argc >= 3 && !strcmp( argv[1], "symbols" ) )
        return cmdSymbols( argc - 1, argv + 1 );

    if( argc >= 2 && !strcmp( argv[1], "libpack" ) )
        return cmdLibpack( argc - 1, argv + 1 );

    if( argc >= 4 && !strcmp( argv[1], "edit" ) )
        return cmdEdit( argc - 2, argv + 2 );

    if( argc >= 4 && !strcmp( argv[1], "schedit" ) )
        return cmdSchEdit( argc - 2, argv + 2 );

    if( argc >= 4 && !strcmp( argv[1], "sch2pcb" ) )
        return cmdSch2Pcb( argc - 2, argv + 2 );

    if( argc >= 4 && !strcmp( argv[1], "cross" ) )
        return cmdCross( argc - 2, argv + 2 );

    if( argc >= 4 && !strcmp( argv[1], "newproject" ) )
        return cmdNewProject( argv[2], argv[3] );

    if( argc >= 4 && !strcmp( argv[1], "newprojecttest" ) )
        return cmdNewProjectTest( argv[2], argv[3] );

    if( argc >= 3 && !strcmp( argv[1], "newboard" ) )
    {
        char    err[512] = { 0 };
        kp_doc* doc = kp_doc_create_new_board( argc >= 4 ? atoi( argv[3] ) : 2, err, sizeof( err ) );
        size_t  len = 0;
        const char* text = doc ? kp_doc_text( doc, &len ) : nullptr;
        FILE*   f = text ? fopen( argv[2], "wb" ) : nullptr;

        if( !f )
        {
            fprintf( stderr, "cannot write %s %s\n", argv[2], err );
            return 1;
        }

        fwrite( text, 1, len, f );
        fclose( f );
        kp_doc_free( doc );
        printf( "wrote %s (%zu bytes)\n", argv[2], len );
        return 0;
    }

    if( argc >= 3 && !strcmp( argv[1], "pdfcheck" ) )
        return cmdPdfCheck( argv[2] );

    if( argc >= 4 && !strcmp( argv[1], "pdf" ) )
        return cmdPdf( argc - 2, argv + 2 );

    if( argc >= 4 && !strcmp( argv[1], "fab" ) )
        return cmdFab( argc - 2, argv + 2 );

    if( argc >= 3 && !strcmp( argv[1], "drc" ) )
        return cmdDrc( argc - 2, argv + 2 );

    if( argc >= 3 && !strcmp( argv[1], "erc" ) )
        return cmdErc( argc - 2, argv + 2 );

    if( argc >= 3 && !strcmp( argv[1], "sheets" ) )
        return cmdSheets( argv[2] );

    if( argc >= 3 && !strcmp( argv[1], "root" ) )
        return cmdRoot( argv[2] );

    if( argc >= 3 && !strcmp( argv[1], "picksweep" ) )
        return cmdPickSweep( argv[2], argc >= 4 ? atoi( argv[3] ) : 60 );

    if( argc >= 4 && !strcmp( argv[1], "convert" ) )
        return cmdConvert( argv[2], argv[3] );

    if( argc >= 3 && !strcmp( argv[1], "sheetframe" ) )
        return cmdSheetFrame( argv[2] );

    if( argc >= 3 && !strcmp( argv[1], "bom" ) )
        return cmdBom( argc - 2, argv + 2 );

    if( argc == 3 && !strcmp( argv[1], "pictures" ) )
        return cmdPictures( argv[2] );

    if( argc == 3 && !strcmp( argv[1], "pngcheck" ) )
        return cmdPngCheck( argv[2] );

    if( argc >= 3 && !strcmp( argv[1], "netlist" ) )
    {
        kp_board* b = load( argv[2] );

        if( !b )
            return 1;

        fputs( kp_sch_netlist( b ), stdout );
        kp_board_free( b );
        return 0;
    }

    if( argc >= 3 && !strcmp( argv[1], "stats" ) )
        return cmdStats( argv[2] );

    if( argc >= 4 && !strcmp( argv[1], "render" ) )
        return cmdRender( argc - 2, argv + 2 );

    if( argc >= 4 && !strcmp( argv[1], "render3d" ) )
        return CmdRender3D( argc - 2, argv + 2, load );

    if( argc >= 3 && !strcmp( argv[1], "stepcheck" ) )
        return CmdStepCheck( argv[2] );

    if( argc >= 4 && !strcmp( argv[1], "step" ) )
        return CmdStep( argc - 2, argv + 2, load );

    if( argc >= 3 && !strcmp( argv[1], "partcheck" ) )
        return cmdPartCheck( argv[2] );

    if( argc >= 3 && !strcmp( argv[1], "check3d" ) )
        return CmdCheckCamera( argv[2], load );

    if( argc >= 7 && !strcmp( argv[1], "copy" ) )
        return cmdCopy( argc - 2, argv + 2 );

    if( argc >= 8 && !strcmp( argv[1], "schcopy" ) )
        return cmdSchCopy( argc - 2, argv + 2 );

    if( argc >= 8 && !strcmp( argv[1], "pickrect" ) )
        return cmdPickRect( argv + 2 );

    if( argc >= 3 && !strcmp( argv[1], "drawings" ) )
        return cmdDrawings( argv + 2 );

    if( argc >= 3 && !strcmp( argv[1], "pick3d" ) )
        return cmdPick3D( argc - 2, argv + 2 );

    if( argc >= 5 && !strcmp( argv[1], "pick" ) )
        return cmdPick( argv[2], atof( argv[3] ), atof( argv[4] ), argc >= 6 ? atof( argv[5] ) : 0.2 );

    if( argc >= 9 && !strcmp( argv[1], "schpickrect" )
        && ( !strcmp( argv[8], "inside" ) || !strcmp( argv[8], "touch" ) ) )
    {
        return cmdSchPickRect( argv[2], atoi( argv[3] ), atof( argv[4] ), atof( argv[5] ), atof( argv[6] ),
                               atof( argv[7] ), !strcmp( argv[8], "inside" ) );
    }

    if( argc >= 4 && !strcmp( argv[1], "project" ) )
        return cmdProject( argc - 2, argv + 2 );

    if( argc >= 3 && !strcmp( argv[1], "projecttest" ) )
        return cmdProjectTest( argv + 2 );

    if( argc >= 5 && !strcmp( argv[1], "unsaved" ) )
        return cmdUnsaved( argv + 2 );

    if( argc >= 3 && !strcmp( argv[1], "check" ) )
        return cmdCheck( argc - 2, argv + 2 );

    if( argc >= 3 && !strcmp( argv[1], "zcalc" ) )
        return cmdZcalc( argv[2] );

    if( argc >= 4 && !strcmp( argv[1], "zonefill" ) )
        return cmdZoneFill( argc - 2, argv + 2 );

    if( argc >= 4 && !strcmp( argv[1], "stackupedit" ) )
        return cmdStackupEdit( argc - 2, argv + 2 );

    if( argc >= 3 && !strcmp( argv[1], "stackup" ) )
        return cmdStackup( argv[2] );

    if( argc >= 3 && !strcmp( argv[1], "zrules" ) )
        return cmdZrules( argc - 2, argv + 2 );

    if( argc >= 4 && !strcmp( argv[1], "rules" ) )
        return cmdRules( argc - 2, argv + 2 );

    if( argc >= 3 && !strcmp( argv[1], "zcheck" ) )
    {
        double      tol = 1.0;
        std::string kinds;

        for( int i = 3; i < argc; ++i )
        {
            if( !strcmp( argv[i], "--kinds" ) && i + 1 < argc )
                kinds = argv[++i];
            else
                tol = atof( argv[i] );
        }

        return cmdZcheck( argv[2], tol, kinds );
    }

    fprintf( stderr, "usage:\n  kpcli stats <file>\n  kpcli sheets <file.kicad_sch>\n  kpcli netlist <file.kicad_sch>\n  kpcli bom <file.kicad_sch> [--single] [--no-dnp] [--no-ranges]\n  kpcli pictures <file.kicad_sch|file.kicad_wks>\n  kpcli pngcheck <list>\n  kpcli check <files...>\n  kpcli pick <file> <x> <y> [tol]\n"
                     "  kpcli schpickrect <file.kicad_sch> <sheet> <x0> <y0> <x1> <y1> inside|touch\n"
                     "  kpcli render <file> <out.png> [width] [--back] [--view x0 y0 x1 y1] [--pick x y] [--net] [--no-labels]\n"
                     "  kpcli render3d <file> <out.png> [width] [--height H] [--models <pack>] [--project <folder>] [--boxes] [--yaw D] [--pitch D]\n"
                     "                 [--zoom F] [--move X Y] [--list]\n"
                     "  kpcli partcheck <file>  (the parts of the draw groups)\n"
                     "  kpcli check3d <file>\n"
                     "  kpcli pick3d <file> [--models <pack>] [--min-rate PCT]  (3D ray pick hit rate across footprints)\n"
                     "  kpcli edit <in> <out> ops... (move REF DX DY | rotate REF DEG | delete REF | field REF NAME VALUE |\n"
                     "             width TRACK W | via VIA SIZE DRILL | del KIND INDEX | track X1 Y1 X2 Y2 W LAYER NET |\n"
                     "             addvia X Y SIZE DRILL NET | outline N X0 Y0 ... | place FILE.kicad_mod FPID REF X Y ANGLE [--back] |\n"
                     "             placeback FILE.kicad_mod FPID REF X Y ANGLE | moveitems SPEC DX DY | rotateitems SPEC DEG |\n"
                     "             flipitems SPEC lr|tb | deleteitems SPEC | paste CLIP.txt X Y |\n"
                     "             addtext X Y KEY=VALUE ... | settext INDEX KEY=VALUE ... |\n"
                     "             addshape line|rect|circle|arc|poly N X0 Y0 ... KEY=VALUE ... | setshape INDEX KEY=VALUE ... |\n"
                     "             (keys: text layer w h th angle ha va bold italic mirror knockout visible; layer width fill)\n"
                     "             route LAYER W N X0 Y0 ... | shove LAYER W CLEARANCE N X0 Y0 ... | pair LAYER W GAP CLEARANCE N X0 Y0 ... |\n"
                     "             zone NET LAYERS N X0 Y0 ... | zoneset INDEX KEY=VALUE ... | zoneoutline INDEX N X0 Y0 ... |\n"
                     "             undo | redo)\n"
                     "  kpcli newproject <folder> <name>\n"
                     "  kpcli newboard <out.kicad_pcb> [copper layers]\n"
                     "  kpcli copy <board> <spec> <x> <y> <out.txt>\n"
                     "  kpcli drawings <board>   (properties of its texts and graphic shapes, one JSON line each)\n"
                     "  kpcli schcopy <root.kicad_sch> <sheet> <spec> <x> <y> <out.txt>\n"
                     "  kpcli convert <in.brd|in.sch> <outdir>  (Eagle board / schematic as KiCad 10 files)\n"
                     "  kpcli fab <board> <outdir> [--aux] [--preset generic|jlcpcb|pcbway]\n"
                     "  kpcli schedit <root.kicad_sch> <outdir> [--all] [--sheet N] ops... (move ITEM DX DY | drag ITEM DX DY |\n"
                     "             rotate ITEM | mirror ITEM x|y | rotateitems N TYPE IDX ... | mirroritems x|y N TYPE IDX ... |\n"
                     "             delete ITEM | field REF NAME VALUE | labeltext ITEM TEXT | paste CLIP.txt X Y |\n"
                     "             label X Y TEXT [global|hier] [ANGLE] | wire X1 Y1 X2 Y2 ... | route X0 Y0 X1 Y1 ... |\n"
                     "             junction X Y | noconnect X Y | sheet N | undo | redo | save DIR)\n"
                     "  kpcli sch2pcb <root.kicad_sch> <board.kicad_pcb> [out.kicad_pcb] [--fp-dir DIR]  (plan of Update PCB from Schematic;\n"
                     "             with out.kicad_pcb the update is applied and the board saved)\n"
                     "  kpcli cross <board.kicad_pcb> <root.kicad_sch> [--symbols] [--check]  (cross-probe footprints and schematic symbols)\n"
                     "  kpcli fpgen <package.json> <out.kicad_mod|->   (footprint from package dimensions, IPC-7351B)\n"
                     "  kpcli symgen <pins.json> <out.kicad_sym|->     (symbol from a pin list)\n"
                     "  kpcli symlib <library.kicad_sym|-new> <symbols.kicad_sym> <out>   (add / replace symbols)\n"
                     "  kpcli stackup <board>   (layer stack, KiCad's default if the file has none, and trace geometry)\n"
                     "  kpcli zonefill <in> <out> [--threads N] [--no-pro] [--check PERCENT]   (fill copper zones)\n"
                     "  kpcli stackupedit <in> <out> [--set \"LAYER|SUB|THICKNESS|MATERIAL|ER|TAN\"]... [--finish F]\n"
                     "             [--expect f]   (stackup editor; \"-\" keeps a value; undo checked)\n"
                     "  kpcli zcalc <cases.txt>   (line impedance; lines like 'ms er h t w f', 'sl er h t w a f',\n"
                     "             'cms er h t w s f', 'csl er h t w s f' (centred), 'csla er h t w s a f',\n"
                     "             'cvms er h t w d er_cover f' (covered microstrip), field solver: 'fcvms ...',\n"
                     "             'cpw er h t w s f', 'cpwg er h t w s f'; any kind + '_w' takes a target Z for w)\n"
                     "  kpcli zrules <board> [--pro f.kicad_pro] [--dru f.kicad_dru] [--target \"class z0 zdiff gap tol%%\"]...\n"
                     "             [--out f.kicad_dru] [--expect f.kicad_dru]   (net class impedance targets as\n"
                     "             per-layer width rules)\n"
                     "  kpcli rules <in.kicad_pro|none> <out.kicad_pro> [op ...]   (edit design rules, net classes,\n"
                     "             patterns and size lists in place)\n"
                     "  kpcli zcheck <reference.txt> [tolerance %%] [--kinds ms,sl,...]   (zcalc against\n"
                     "             'case -> key=value' reference lines)\n"
                     "  kpcli libtable fp|sym <table|-new> NAME URI <out>                 (add / replace a library row)\n"
                     "  (stats / render also take .kicad_mod and .kicad_sym files: the app's previews)\n" );
    return 2;
}
