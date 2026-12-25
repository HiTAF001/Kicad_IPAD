// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün
//
// This program is free software: you can redistribute it and/or modify it under the terms of
// the GNU General Public License as published by the Free Software Foundation, either
// version 3 of the License, or (at your option) any later version.
//
// Damaged files through everything the apps do with a file: open, draw, pick, check, edit, undo,
// save, export. A crash of the core ends the app and takes unsaved work with it.
//
//   kpfuzz <kind> <first seed> <count> <file>...       one changed file per seed
//   kpfuzz <kind> <seed> dump <out file> <file>...     the changed file of that seed
//
// The same seed gives the same bytes on every computer. The last "seed" line names the culprit when the
// process dies. tools/fuzz.py runs many of these and collects what they find.

#include "kpcore.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <limits>
#include <new>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>
#else
#include <csignal>
#include <pthread.h>
#endif

// ---- memory: a small file must not ask for more than a tablet has -----------------------------------

static std::atomic<size_t> g_live{ 0 };
static std::atomic<size_t> g_peak{ 0 };
static size_t              g_limit = (size_t) 1200 << 20;
static bool                g_greedy = false; ///< the limit was reported for this seed

static void OnGreed( size_t aSize );

static void* take( size_t aSize, size_t aAlign )
{
    const size_t live = g_live.fetch_add( aSize ) + aSize;

    if( aSize > g_limit || live > g_limit )
    {
        g_live.fetch_sub( aSize );
        OnGreed( aSize );
        throw std::bad_alloc();
    }

    size_t peak = g_peak.load();

    while( live > peak && !g_peak.compare_exchange_weak( peak, live ) )
    {
    }

    // the size and the block are kept right before what the caller gets
    const size_t head = 2 * sizeof( size_t );
    const size_t extra = aAlign > 16 ? aAlign : 0;
    char*        block = (char*) malloc( head + extra + aSize );

    if( !block )
    {
        g_live.fetch_sub( aSize );
        throw std::bad_alloc();
    }

    char* p = block + head;

    if( extra )
        p += ( aAlign - (size_t) p % aAlign ) % aAlign;

    ( (size_t*) p )[-1] = aSize;
    ( (void**) p )[-2] = block;
    return p;
}

static void give( void* aPointer )
{
    if( !aPointer )
        return;

    g_live.fetch_sub( ( (size_t*) aPointer )[-1] );
    free( ( (void**) aPointer )[-2] );
}

void* operator new( size_t n ) { return take( n, 16 ); }
void* operator new[]( size_t n ) { return take( n, 16 ); }
void* operator new( size_t n, std::align_val_t a ) { return take( n, (size_t) a ); }
void* operator new[]( size_t n, std::align_val_t a ) { return take( n, (size_t) a ); }

void* operator new( size_t n, const std::nothrow_t& ) noexcept
{
    try
    {
        return take( n, 16 );
    }
    catch( ... )
    {
        return nullptr;
    }
}

void* operator new[]( size_t n, const std::nothrow_t& aTag ) noexcept { return operator new( n, aTag ); }
void  operator delete( void* p ) noexcept { give( p ); }
void  operator delete[]( void* p ) noexcept { give( p ); }
void  operator delete( void* p, size_t ) noexcept { give( p ); }
void  operator delete[]( void* p, size_t ) noexcept { give( p ); }
void  operator delete( void* p, std::align_val_t ) noexcept { give( p ); }
void  operator delete[]( void* p, std::align_val_t ) noexcept { give( p ); }
void  operator delete( void* p, size_t, std::align_val_t ) noexcept { give( p ); }
void  operator delete[]( void* p, size_t, std::align_val_t ) noexcept { give( p ); }
void  operator delete( void* p, const std::nothrow_t& ) noexcept { give( p ); }
void  operator delete[]( void* p, const std::nothrow_t& ) noexcept { give( p ); }

// ---- where it happened ------------------------------------------------------------------------------

#ifdef _WIN32

// what the MinGW header leaves out
extern "C" BOOL IMAGEAPI StackWalkEx( DWORD, HANDLE, HANDLE, STACKFRAME_EX*, PVOID, PREAD_PROCESS_MEMORY_ROUTINE64,
                                      PFUNCTION_TABLE_ACCESS_ROUTINE64, PGET_MODULE_BASE_ROUTINE64,
                                      PTRANSLATE_ADDRESS_ROUTINE64, DWORD );
extern "C" BOOL IMAGEAPI SymFromInlineContext( HANDLE, DWORD64, ULONG, PDWORD64, PSYMBOL_INFO );
extern "C" BOOL IMAGEAPI SymGetLineFromInlineContext( HANDLE, DWORD64, ULONG, DWORD64, PDWORD, PIMAGEHLP_LINE64 );

static HANDLE g_main = nullptr;

/// The functions of a thread, innermost first (needs a build with -g)
static void PrintStack( HANDLE aThread, CONTEXT aContext )
{
    const HANDLE process = GetCurrentProcess();

    SymSetOptions( SYMOPT_LOAD_LINES | SYMOPT_UNDNAME );

    // the .pdb lies next to the program
    char folder[MAX_PATH] = {};
    GetModuleFileNameA( nullptr, folder, MAX_PATH - 1 );

    if( char* name = strrchr( folder, '\\' ) )
        *name = 0;

    SymInitialize( process, folder, TRUE );

    // inlined functions too
    STACKFRAME_EX frame = {};
    frame.StackFrameSize = sizeof( frame );
    frame.AddrPC.Offset = aContext.Rip;
    frame.AddrFrame.Offset = aContext.Rbp;
    frame.AddrStack.Offset = aContext.Rsp;
    frame.AddrPC.Mode = frame.AddrFrame.Mode = frame.AddrStack.Mode = AddrModeFlat;

    for( int n = 0; n < 40; ++n )
    {
        if( !StackWalkEx( IMAGE_FILE_MACHINE_AMD64, process, aThread, &frame, &aContext, nullptr, SymFunctionTableAccess64,
                          SymGetModuleBase64, nullptr, 0 )
            || !frame.AddrPC.Offset )
        {
            break;
        }

        // the call, not the line it comes back to
        const DWORD64   address = frame.AddrPC.Offset - ( n ? 1 : 0 );
        char            space[sizeof( SYMBOL_INFO ) + 400] = {};
        SYMBOL_INFO*    symbol = (SYMBOL_INFO*) space;
        IMAGEHLP_LINE64 line = {};
        DWORD64         offset = 0;
        DWORD           column = 0;

        symbol->SizeOfStruct = sizeof( SYMBOL_INFO );
        symbol->MaxNameLen = 399;
        line.SizeOfStruct = sizeof( line );

        const bool  known = SymFromInlineContext( process, address, frame.InlineFrameContext, &offset, symbol );
        const bool  placed = SymGetLineFromInlineContext( process, address, frame.InlineFrameContext, 0, &column, &line );
        const char* file = placed ? line.FileName : "";

        for( const char* p = file; *p; ++p )
        {
            if( *p == '/' || *p == '\\' )
                file = p + 1;
        }

        printf( "  at %.120s  %s:%lu\n", known ? symbol->Name : "?", file, placed ? line.LineNumber : 0 );
    }

    fflush( stdout );
}

static LONG WINAPI OnCrash( EXCEPTION_POINTERS* aInfo )
{
    const DWORD code = aInfo->ExceptionRecord->ExceptionCode;

    if( code != EXCEPTION_ILLEGAL_INSTRUCTION && code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_STACK_OVERFLOW
        && code != EXCEPTION_INT_DIVIDE_BY_ZERO && code != EXCEPTION_BREAKPOINT )
    {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    printf( "CRASH %s\n", code == EXCEPTION_STACK_OVERFLOW ? "stack overflow"
                          : code == EXCEPTION_ACCESS_VIOLATION ? "bad address"
                                                              : "failed check" );
    PrintStack( GetCurrentThread(), *aInfo->ContextRecord );
    _Exit( 4 );
}

static void PrintOwnStack()
{
    CONTEXT context = {};
    RtlCaptureContext( &context );
    PrintStack( GetCurrentThread(), context );
}

static void OnTerminate()
{
    printf( "CRASH uncaught exception\n" );
    PrintOwnStack();
    _Exit( 4 );
}

static void WatchForCrashes()
{
    DuplicateHandle( GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_main, 0, FALSE, DUPLICATE_SAME_ACCESS );

    // room for the report when the stack is full
    ULONG room = 256 * 1024;
    SetThreadStackGuarantee( &room );
    AddVectoredExceptionHandler( 1, OnCrash );
    std::set_terminate( OnTerminate );
}

static void PrintMainStack()
{
    CONTEXT context = {};
    context.ContextFlags = CONTEXT_FULL;
    SuspendThread( g_main );

    if( GetThreadContext( g_main, &context ) )
        PrintStack( g_main, context );
}

#else

static pthread_t g_main;

static void PrintOwnStack()
{
}

static void WatchForCrashes()
{
    g_main = pthread_self();
}

/// The address sanitizer prints the stack of a thread that gets this signal (handle_abort=1)
static void PrintMainStack()
{
    pthread_kill( g_main, SIGABRT );
    std::this_thread::sleep_for( std::chrono::seconds( 20 ) );
}

#endif

// ---- chance -----------------------------------------------------------------------------------------

static uint64_t g_state = 0;

static uint64_t Random()
{
    uint64_t z = ( g_state += 0x9e3779b97f4a7c15ULL );
    z = ( z ^ ( z >> 30 ) ) * 0xbf58476d1ce4e5b9ULL;
    z = ( z ^ ( z >> 27 ) ) * 0x94d049bb133111ebULL;
    return z ^ ( z >> 31 );
}

static size_t Pick( size_t aCount )
{
    return aCount ? (size_t) ( Random() % aCount ) : 0;
}

static bool Chance( int aOneIn )
{
    return Random() % (uint64_t) aOneIn == 0;
}

static double Between( double a, double b )
{
    return a + ( b - a ) * ( (double) ( Random() % 100001 ) / 100000.0 );
}

// ---- what is reported -------------------------------------------------------------------------------

static uint64_t    g_seed = 0;
static std::string g_file;

static void Report( const char* aWhat, const std::string& aText = "" )
{
    std::string text = aText.substr( 0, 160 );

    for( char& c : text )
    {
        if( (unsigned char) c < 32 )
            c = ' ';
    }

    printf( "%s %llu %s %s\n", aWhat, (unsigned long long) g_seed, g_file.c_str(), text.c_str() );
    fflush( stdout );
}

static void OnGreed( size_t aSize )
{
    if( g_greedy )
        return;

    g_greedy = true;
    Report( "MEMORY", "asked for " + std::to_string( aSize >> 20 ) + " MB with " + std::to_string( g_live >> 20 ) + " MB in use" );
    PrintOwnStack();
}

// ---- damage -----------------------------------------------------------------------------------------

struct SPAN
{
    size_t from, to; ///< the opening bracket, one past the closing one
};

/// The balanced lists of an s-expression or JSON text; brackets inside quotes do not count.
static std::vector<SPAN> Lists( const std::string& aText, bool aJson )
{
    std::vector<SPAN>   lists;
    std::vector<size_t> open;

    for( size_t i = 0; i < aText.size(); ++i )
    {
        const char c = aText[i];

        if( c == '"' )
        {
            for( ++i; i < aText.size() && aText[i] != '"'; ++i )
            {
                if( aText[i] == '\\' )
                    ++i;
            }
        }
        else if( aJson ? ( c == '{' || c == '[' ) : c == '(' )
        {
            open.push_back( i );
        }
        else if( ( aJson ? ( c == '}' || c == ']' ) : c == ')' ) && !open.empty() )
        {
            lists.push_back( { open.back(), i + 1 } );
            open.pop_back();
        }
    }

    return lists;
}

static const char* const s_numbers[] = { "0", "-1", "1", "1e308", "-1e308", "1e-300", "nan", "inf", "-inf", "2147483647",
                                         "-2147483648", "4294967296", "9223372036854775807", "1e9", "-0.0", "99999999",
                                         "0.0000001", "1000", "" };

static const char* const s_strings[] = { "", "/", "\\\\", "\\\"", "${REFERENCE}", "${REF}${REF}", "\xff\xfe\x80", "{slash}", "*",
                                         "A B", "D[0..7]", "D[7..0]", "D[0..999999999]", "{A B C}", "~{", "F.Cu", "*.Cu", "GND",
                                         "a\nb", "%s%n%d", "\xc4\xb0\xc4\x9f" };

static void ReplaceNumber( std::string& aText )
{
    size_t at = Pick( aText.size() );

    for( size_t tries = 0; tries < 4000 && at < aText.size(); ++tries, ++at )
    {
        const char c = aText[at];
        const char before = at ? aText[at - 1] : ' ';

        if( ( ( c >= '0' && c <= '9' ) || c == '-' ) && ( before == ' ' || before == '"' || before == ':' || before == '(' ) )
        {
            size_t to = at;

            while( to < aText.size() && strchr( "0123456789+-.eE", aText[to] ) )
                ++to;

            aText.replace( at, to - at, s_numbers[Pick( std::size( s_numbers ) )] );
            return;
        }
    }
}

static void ReplaceString( std::string& aText )
{
    size_t from = aText.find( '"', Pick( aText.size() ) );

    if( from == std::string::npos )
        return;

    size_t to = from + 1;

    while( to < aText.size() && aText[to] != '"' )
        to += aText[to] == '\\' ? 2 : 1;

    if( to >= aText.size() )
        return;

    std::string with;

    if( Chance( 12 ) )
        with.assign( 10000, 'W' );
    else
        with = s_strings[Pick( std::size( s_strings ) )];

    aText.replace( from + 1, to - from - 1, with );
}

static void DamageBytes( std::string& aText )
{
    const size_t at = Pick( aText.size() );
    const size_t length = std::min( aText.size() - at, 1 + Pick( Chance( 4 ) ? aText.size() : 64 ) );

    switch( Pick( 6 ) )
    {
    case 0:
        // the end of a file that was not written to its end
        if( Chance( 3 ) )
            aText.resize( at );

        break;

    case 1:
        for( size_t n = 0; n < 1 + Pick( 6 ); ++n )
            aText[Pick( aText.size() )] = (char) Random();

        break;

    case 2: aText.erase( at, std::min<size_t>( length, 4000 ) ); break;
    case 3: aText.insert( Pick( aText.size() ), aText.substr( at, std::min<size_t>( length, 4000 ) ) ); break;
    case 4: aText[at] ^= (char) ( 1u << Pick( 8 ) ); break;

    default:
    {
        // whole lines change places
        const size_t a = aText.find( '\n', at );
        const size_t b = a == std::string::npos ? a : aText.find( '\n', a + 1 );

        if( b != std::string::npos )
        {
            const std::string line = aText.substr( a, b - a );
            aText.erase( a, b - a );
            aText.insert( Pick( aText.size() ), line );
        }

        break;
    }
    }
}

static void DamageLists( std::string& aText, bool aJson )
{
    const std::vector<SPAN> lists = Lists( aText, aJson );

    if( lists.size() < 3 )
        return;

    // most lists are small ones; the outermost is left alone most of the time
    const SPAN        a = lists[Pick( lists.size() )];
    const SPAN        b = lists[Pick( lists.size() )];
    const std::string text = aText.substr( a.from, a.to - a.from );

    if( text.size() > aText.size() / 2 && !Chance( 20 ) )
        return;

    switch( Pick( 6 ) )
    {
    case 0: aText.erase( a.from, a.to - a.from ); break;

    case 1:
    {
        const size_t times = Chance( 4 ) ? 1 + Pick( 50 ) : 1;
        std::string  all;

        for( size_t n = 0; n < times && all.size() < 2000000; ++n )
            all += text + ( aJson ? "," : " " );

        aText.insert( a.from, all );
        break;
    }

    case 2: aText.insert( b.from, text + ( aJson ? "," : " " ) ); break;

    case 3:
        if( b.to <= a.from || b.from >= a.to )
            aText.replace( b.from, b.to - b.from, text );

        break;

    case 4: // the head of another list
        if( !aJson )
        {
            const size_t endA = aText.find_first_of( " \n\t()", a.from + 1 );
            const size_t endB = aText.find_first_of( " \n\t()", b.from + 1 );

            if( endA != std::string::npos && endB != std::string::npos )
            {
                const std::string head = aText.substr( b.from + 1, endB - b.from - 1 );
                aText.replace( a.from + 1, endA - a.from - 1, head );
            }
        }

        break;

    default: aText.replace( a.from, a.to - a.from, aJson ? ( Chance( 2 ) ? "null" : "[]" ) : "()" ); break;
    }
}

static bool EndsWith( const std::string& aText, const char* aEnd )
{
    const size_t n = strlen( aEnd );
    return aText.size() >= n && aText.compare( aText.size() - n, n, aEnd ) == 0;
}

static std::string Damage( std::string aText, const std::string& aName )
{
    const bool json = EndsWith( aName, ".json" ) || EndsWith( aName, ".kicad_pro" );
    const bool lists = json || aName.find( ".kicad_" ) != std::string::npos || aName.find( "lib-table" ) != std::string::npos;
    const int  changes = 1 + (int) Pick( 8 );

    for( int n = 0; n < changes && aText.size() > 8; ++n )
    {
        const size_t kind = Pick( 10 );

        if( lists && kind < 4 )
            DamageLists( aText, json );
        else if( lists && kind < 6 )
            ReplaceString( aText );
        else if( kind < 9 || ( lists && !Chance( 3 ) ) )
            ReplaceNumber( aText );
        else
            DamageBytes( aText );
    }

    if( Chance( 40 ) && aText.size() > 8 )
    {
        // deeper than any stack
        const size_t      deep = 200000;
        const std::string open = json ? "[" : lists ? "(a " : "<a>";
        std::string       nest;

        for( size_t n = 0; n < deep; ++n )
            nest += open;

        if( Chance( 2 ) )
        {
            for( size_t n = 0; n < deep; ++n )
                nest += json ? "]" : lists ? ")" : "</a>";
        }

        aText.insert( Pick( aText.size() ), nest );
    }

    return aText;
}

// ---- reading ----------------------------------------------------------------------------------------

struct ERROR_TEXT
{
    char text[512] = { 0 };
};

static size_t Length( const char* aText )
{
    return aText ? strlen( aText ) : 0;
}

/// Every index, and one below and above
template <typename F>
static void EachIndex( int32_t aCount, F aFunction )
{
    const int32_t step = std::max( 1, aCount / 200 );

    aFunction( -1 );
    aFunction( aCount );

    for( int32_t i = 0; i < aCount; i += step )
        aFunction( i );
}

struct BOX
{
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;

    double X() const { return Between( x0, x1 ); }
    double Y() const { return Between( y0, y1 ); }
};

static BOX Bounds( const kp_board* aBoard )
{
    BOX box;
    kp_board_bounds( aBoard, &box.x0, &box.y0, &box.x1, &box.y1 );

    // far away items must not keep the picks from hitting anything
    if( !( box.x1 - box.x0 < 2000 ) || !( box.y1 - box.y0 < 2000 ) || Chance( 4 ) )
        box = { 40, 40, 200, 150 };

    return box;
}

static std::vector<kp_item> Items( const kp_board* aBoard, const BOX& aBox, int aTries )
{
    std::vector<kp_item> items;
    kp_item              found[32];

    for( int n = 0; n < aTries; ++n )
    {
        const int32_t count = kp_board_pick( aBoard, aBox.X(), aBox.Y(), 1.0, nullptr, 0, 0, Chance( 4 ), found, 32 );
        items.insert( items.end(), found, found + std::min( count, 32 ) );
    }

    if( Chance( 3 ) )
    {
        kp_item       many[256];
        const int32_t count = kp_board_pick_rect( aBoard, aBox.X(), aBox.Y(), aBox.X(), aBox.Y(), Chance( 2 ), nullptr, 0, 0, 0,
                                                  many, 256 );
        items.insert( items.end(), many, many + std::min( count, 256 ) );
    }

    return items;
}

static void ReadScene( const kp_board* aBoard )
{
    kp_part_models* own = kp_part_models_create();
    kp_part_models_update( own, aBoard, nullptr );
    kp_part_models_search_done( own );

    kp_scene3d* scene = kp_scene3d_build( aBoard, nullptr, own );

    if( scene )
    {
        size_t count = 0;
        kp_scene3d_flat_vertices( scene, &count );
        kp_scene3d_flat_indices( scene, &count );

        for( int back = 0; back < 2; ++back )
        {
            for( int32_t i = 0; i < kp_scene3d_pass_count( scene, back ); ++i )
                kp_scene3d_pass( scene, back, i );
        }

        for( int32_t i = 0; i < kp_scene3d_mesh_count( scene ); ++i )
            kp_scene3d_mesh_vertices( scene, i, &count );

        for( int32_t i = 0; i < kp_scene3d_instance_count( scene ); ++i )
            kp_scene3d_instance( scene, i );

        EachIndex( kp_scene3d_missing_count( scene ), [&]( int32_t i ) { Length( kp_scene3d_missing_reference( scene, i ) ); } );

        kp_camera3d camera = {};
        kp_camera3d_fit( &camera, scene, 1.3 );
        kp_camera3d_orbit( &camera, 0.3, 0.2 );
        kp_camera3d_zoom( &camera, scene, 1.5, 0.1, 0.1 );
        kp_camera3d_frame( &camera, scene, 1.3, 1 );
        kp_scene3d_pick( scene, 0, 0, 500, 0, 0, -1 );

        if( Chance( 3 ) )
        {
            ERROR_TEXT      error;
            kp_step_options options = {};
            options.parts = (int32_t) Pick( 3 );
            options.origin = (int32_t) Pick( 3 );
            options.via_holes = (int32_t) Pick( 2 );

            if( kp_step* step = kp_board_step( aBoard, scene, "fuzz", &options, error.text, sizeof( error.text ) ) )
            {
                kp_step_data( step, &count );
                kp_step_free( step );
            }
        }

        kp_scene3d_free( scene );
    }

    kp_part_models_free( own );
}

/// What both apps read of a board or a sheet before the first touch, then a few touches
static void ReadBoard( kp_board* aBoard, const std::string& aProject = "", const std::string& aRules = "" )
{
    const bool schematic = kp_board_kind( aBoard ) == KP_KIND_SCHEMATIC;
    ERROR_TEXT error;
    kp_stats   stats;
    size_t     count = 0;
    float      color[4];

    kp_board_stats( aBoard, &stats );
    kp_board_background( aBoard, color );

    for( int32_t key = -1; key < 8; ++key )
        Length( kp_board_string( aBoard, key ) );

    EachIndex( stats.warning_count, [&]( int32_t i ) { Length( kp_board_warning( aBoard, i ) ); } );

    EachIndex( kp_board_slot_count( aBoard ),
               [&]( int32_t i )
               {
                   kp_slot_info info;
                   kp_board_slot_info( aBoard, i, &info );
                   Length( kp_board_slot_name( aBoard, i ) );
                   Length( kp_board_slot_display( aBoard, i ) );
                   kp_board_slot_layer( aBoard, i );
                   kp_board_layer_slot( aBoard, i );
                   kp_board_trace_geometry( aBoard, kp_board_slot_name( aBoard, i ) );
               } );

    const BOX box = Bounds( aBoard );

    kp_board_vertices( aBoard, &count );

    const uint32_t* indices = kp_board_indices( aBoard, &count );

    if( (int64_t) count != stats.triangle_count * 3 )
        Report( "MESH", "the triangles are not as many as said" );

    for( size_t i = 0; i < count; ++i )
    {
        if( indices[i] >= (uint64_t) stats.vertex_count )
        {
            Report( "MESH", "a triangle without its corner" );
            break;
        }
    }

    EachIndex( kp_board_group_count( aBoard ),
               [&]( int32_t i )
               {
                   kp_group     group;
                   kp_mesh_part parts[16];
                   uint32_t     runs[64];

                   kp_board_group( aBoard, i, &group );
                   kp_board_group_parts( aBoard, i, parts, 16 );
                   kp_board_group_runs( aBoard, i, box.x0, box.y0, box.x1, box.y1, 5, runs, 32 );
               } );

    for( int32_t i = -1; i <= KP_PAGE_TEXT_COUNT; ++i )
        Length( kp_board_page_text( aBoard, i ) );

    double w, h, x, y, a;
    kp_board_page_size( aBoard, &w, &h );
    Length( kp_board_drawing_sheet( aBoard ) );
    Length( kp_board_drawing_sheet_note( aBoard ) );

    EachIndex( kp_board_footprint_count( aBoard ),
               [&]( int32_t i )
               {
                   Length( kp_board_footprint_ref( aBoard, i ) );
                   Length( kp_board_footprint_value( aBoard, i ) );
                   kp_board_footprint_back( aBoard, i );
                   kp_board_footprint_pose( aBoard, i, &x, &y, &a );
                   kp_board_footprint_pad_count( aBoard, i );

                   if( schematic )
                       Length( kp_board_symbol_field( aBoard, i, "Footprint" ) );
               } );

    EachIndex( kp_board_net_count( aBoard ),
               [&]( int32_t i )
               {
                   Length( kp_board_net_name( aBoard, i ) );
                   Length( kp_board_net_info( aBoard, i ) );
                   kp_board_net_pad_count( aBoard, i );
                   kp_board_net_length( aBoard, i, nullptr );
               } );

    for( int32_t type = 0; type < 20; ++type )
    {
        EachIndex( std::min( kp_board_drawing_count( aBoard, type ), 40 ),
                   [&]( int32_t i )
                   {
                       const kp_item item = { type, i, -1, -1, -1 };
                       kp_range      ranges[8];
                       double        b[4];

                       Length( kp_board_item_info( aBoard, &item ) );
                       kp_board_item_bounds( aBoard, &item, 0, b, b + 1, b + 2, b + 3 );
                       kp_board_item_ranges( aBoard, &item, 0, ranges, 8 );
                       kp_board_track_width( aBoard, &item );
                   } );
    }

    std::vector<kp_item> items = Items( aBoard, box, 12 );

    for( size_t i = 0; i < items.size() && i < 60; ++i )
    {
        std::vector<kp_range> ranges( 64 );
        double                b[4];

        Length( kp_board_item_info( aBoard, &items[i] ) );

        for( int32_t whole = 0; whole < 2; ++whole )
        {
            kp_board_item_bounds( aBoard, &items[i], whole, b, b + 1, b + 2, b + 3 );
            kp_board_item_ranges( aBoard, &items[i], whole, ranges.data(), 64 );
        }

        if( items[i].type == KP_ITEM_VIA )
            kp_board_via_geometry( aBoard, items[i].index, &x, &y );
    }

    const double nan = std::numeric_limits<double>::quiet_NaN();
    kp_item      none[4];

    kp_board_pick( aBoard, 1e12, -1e12, 1, nullptr, 0, 0, 0, none, 4 );
    kp_board_pick( aBoard, nan, nan, nan, nullptr, 0, 0, 0, none, 4 );
    kp_board_snap( aBoard, box.X(), box.Y(), 2, nullptr, 0, &x, &y );
    kp_board_selection_centre( aBoard, items.data(), (int32_t) std::min<size_t>( items.size(), 64 ), &x, &y );
    kp_board_airwires( aBoard, &count );

    if( Chance( 3 ) )
    {
        kp_pdf_options options = {};
        options.color = (int32_t) Pick( 2 );
        options.frame = (int32_t) Pick( 2 );
        options.holes = (int32_t) Pick( 3 );
        options.mirror = (int32_t) Pick( 2 );
        options.scale = Chance( 2 ) ? 1 : 0;

        kp_pdf* pdf = schematic ? kp_sch_pdf( aBoard, -1, &options, error.text, sizeof( error.text ) )
                                : kp_board_pdf( aBoard, "fuzz", "F.Cu,F.Mask,Edge.Cuts;~B.Cu,B.SilkS,Edge.Cuts", &options,
                                                error.text, sizeof( error.text ) );

        if( pdf )
        {
            kp_pdf_data( pdf, &count );
            EachIndex( kp_pdf_note_count( pdf ), [&]( int32_t i ) { Length( kp_pdf_note( pdf, i ) ); } );
            kp_pdf_free( pdf );
        }
    }

    if( schematic )
    {
        Length( kp_sch_netlist( aBoard ) );

        EachIndex( kp_sch_sheet_count( aBoard ),
                   [&]( int32_t i )
                   {
                       kp_sheet_info info;
                       kp_sch_sheet_info( aBoard, i, &info );
                       Length( kp_sch_sheet_name( aBoard, i ) );
                       Length( kp_sch_sheet_page( aBoard, i ) );
                       Length( kp_sch_sheet_file( aBoard, i ) );
                       kp_sch_sheet_for_item( aBoard, i );
                       kp_sch_sheet_missing_pins( aBoard, i );
                   } );

        EachIndex( kp_sch_missing_count( aBoard ), [&]( int32_t i ) { Length( kp_sch_missing_file( aBoard, i ) ); } );

        EachIndex( kp_sch_symbol_count( aBoard ),
                   [&]( int32_t i )
                   {
                       int32_t     sheet, index;
                       const char *reference, *value;
                       kp_sch_symbol_entry( aBoard, i, &sheet, &index, &reference, &value );
                   } );

        for( int32_t i = -1; i < 30; ++i )
        {
            int32_t sheets[8];
            kp_sch_net_sheets( aBoard, i, sheets, 8 );
            Length( kp_sch_label_text( aBoard, i ) );
            kp_sch_label_shape( aBoard, i );

            const int32_t nets = kp_sch_bus_net_count( aBoard, i );

            for( int32_t n = -1; n <= std::min( nets, 40 ); ++n )
                Length( kp_sch_bus_net( aBoard, i, n ) );
        }

        if( kp_erc* erc = kp_sch_erc( aBoard, aProject.data(), aProject.size() ) )
        {
            EachIndex( kp_erc_count( erc ),
                       [&]( int32_t i )
                       {
                           kp_erc_violation v = {};
                           kp_erc_item_info info;
                           kp_erc_get( erc, i, &v );
                           Length( kp_erc_message( erc, i ) );

                           for( int32_t n = -1; n <= v.item_count; ++n )
                               kp_erc_item( erc, i, n, &info );
                       } );
            kp_erc_free( erc );
        }

        if( kp_bom* bom = kp_sch_bom( aBoard, (int32_t) Pick( 2 ), (int32_t) Pick( 2 ), (int32_t) Pick( 2 ) ) )
        {
            EachIndex( kp_bom_line_count( bom ),
                       [&]( int32_t i )
                       {
                           int32_t sheet, symbol;
                           Length( kp_bom_line_references( bom, i ) );
                           Length( kp_bom_line_value( bom, i ) );
                           Length( kp_bom_line_footprint( bom, i ) );

                           for( int32_t n = -1; n <= std::min( kp_bom_line_quantity( bom, i ), 60 ); ++n )
                               kp_bom_line_part( bom, i, n, &sheet, &symbol );

                           for( int32_t f = -1; f <= kp_bom_field_count( bom ); ++f )
                               Length( kp_bom_line_field( bom, i, f ) );
                       } );
            kp_bom_csv( bom, &count );
            kp_bom_free( bom );
        }

        return;
    }

    int32_t from_file = 0;

    EachIndex( kp_board_stackup_count( aBoard, &from_file ),
               [&]( int32_t i )
               {
                   const kp_stackup_layer layer = kp_board_stackup_layer( aBoard, i );

                   for( int32_t s = -1; s <= std::min( layer.sublayers, 40 ); ++s )
                       kp_board_stackup_sub( aBoard, i, s );
               } );
    Length( kp_board_copper_finish( aBoard ) );

    if( kp_drc* drc = kp_board_drc_rules( aBoard, aProject.data(), aProject.size(), aRules.data(), aRules.size(), 1 ) )
    {
        EachIndex( kp_drc_count( drc ),
                   [&]( int32_t i )
                   {
                       kp_drc_item item;
                       kp_drc_get( drc, i, &item );
                       Length( kp_drc_message( drc, i ) );
                   } );
        Length( kp_drc_note( drc ) );
        kp_drc_free( drc );
    }

    if( Chance( 3 ) )
    {
        if( kp_fab* fab = kp_board_fab_preset( aBoard, "fuzz", "2026-12-24", (int32_t) Pick( 2 ), (int32_t) Pick( 3 ) ) )
        {
            EachIndex( kp_fab_file_count( fab ), [&]( int32_t i ) { kp_fab_file_data( fab, i, &count ); } );
            kp_fab_zip( fab, &count );
            kp_fab_zip_board( fab, &count );
            kp_fab_free( fab );
        }
    }

    if( Chance( 3 ) )
        ReadScene( aBoard );

    if( Chance( 4 ) )
    {
        Length( kp_flow_nets_json( aBoard ) );

        for( const kp_item& item : items )
        {
            // the pads of a net are named by their numbers: the first two of the list will do
            const std::string pads = item.net >= 0 ? kp_flow_pads_json( aBoard, item.net ) : "";
            const size_t      first = pads.find( "\"pad\":" );
            const size_t      second = first == std::string::npos ? first : pads.find( "\"pad\":", first + 6 );

            if( second == std::string::npos )
                continue;

            const int32_t from = atoi( pads.c_str() + first + 6 ), to = atoi( pads.c_str() + second + 6 );
            const double  amps = 2;
            kp_flow*      flow = kp_flow_create();

            kp_flow_solve( flow, aBoard, item.net, &from, 1, &to, &amps, 1, 25, error.text, sizeof( error.text ) );
            Length( kp_flow_result_json( flow ) );
            kp_flow_free( flow );
            break;
        }
    }
}

// ---- editing a board ----------------------------------------------------------------------------------

static const char* Word()
{
    return s_strings[Pick( std::size( s_strings ) )];
}

static double Size()
{
    static const double sizes[] = { 0.2, 0.25, 1, 5, 0, -1, 1e-9, 1e6, 1e300 };
    return sizes[Pick( Chance( 4 ) ? std::size( sizes ) : 4 )];
}

static int32_t EditBoard( kp_doc* aDoc, kp_board* aBoard, char* aError, size_t aSize )
{
    const BOX                  box = Bounds( aBoard );
    const std::vector<kp_item> items = Items( aBoard, box, 3 );
    const int32_t              footprints = kp_board_footprint_count( aBoard );
    const int32_t              footprint = (int32_t) Pick( (size_t) footprints + 1 );
    const int32_t              net = (int32_t) Pick( (size_t) kp_board_net_count( aBoard ) + 1 );
    const int32_t              slot = (int32_t) Pick( (size_t) kp_board_slot_count( aBoard ) + 1 );
    const kp_item              item = items.empty() ? kp_item{ KP_ITEM_TRACK, 0, -1, 0, 0 } : items[Pick( items.size() )];
    const kp_item*             some = items.empty() ? &item : items.data();
    const int32_t              some_count = items.empty() ? 1 : (int32_t) std::min<size_t>( items.size(), 1 + Pick( 20 ) );
    const double               x = box.X(), y = box.Y(), x2 = box.X(), y2 = box.Y();
    const double               polygon[] = { x, y, x2, y, x2, y2, x, y2 };

    switch( Pick( 27 ) )
    {
    case 0: return kp_edit_move_footprint( aDoc, aBoard, footprint, Between( -9, 9 ), Between( -9, 9 ), aError, aSize );
    case 1: return kp_edit_rotate_footprint( aDoc, aBoard, footprint, Chance( 2 ) ? 90 : 33.3, aError, aSize );
    case 2: return kp_edit_delete( aDoc, aBoard, &item, aError, aSize );
    case 3: return kp_edit_set_field( aDoc, aBoard, footprint, Chance( 2 ) ? "Value" : Word(), Word(), aError, aSize );
    case 4: return kp_edit_set_ref_value( aDoc, aBoard, footprint, Word(), Word(), aError, aSize );
    case 5: return kp_edit_set_track_width( aDoc, aBoard, &item, Size(), aError, aSize );
    case 6: return kp_edit_set_via( aDoc, aBoard, item.index, Size(), Size(), aError, aSize );
    case 7: return kp_edit_add_track( aDoc, aBoard, x, y, x2, y2, Size(), slot, net, aError, aSize );
    case 8: return kp_edit_add_via( aDoc, aBoard, x, y, 0.8, 0.4, net, aError, aSize );

    case 9:
    case 10:
    {
        const float path[] = { (float) x, (float) y, (float) x2, (float) y, (float) x2, (float) y2 };
        const int32_t push = (int32_t) Pick( 2 );
        kp_route*     route = nullptr;

        const bool    own = Chance( 2 ); // sizes and clearances of the rules
        kp_board_set_rules( aBoard, nullptr, 0, nullptr, 0 );

        if( Chance( 2 ) )
        {
            route = kp_route_build( aBoard, path, 3, slot, own ? 0 : 0.25, 0.2, 1, own ? 0 : 0.8, 0.4, own ? -1 : 0.2,
                                    push );
        }
        else // both tracks of a pair
        {
            route = kp_route_build_pair( aBoard, path, 3, slot, own ? 0 : 0.2, own ? 0 : Size(), 0.2, 4, 0.8, 0.4,
                                         own ? -1 : 0.2, push );
        }

        if( !route )
            return 0;

        size_t count = 0;
        Length( kp_route_message( route ) );
        kp_route_tracks( route, &count );
        kp_route_shoved_old( route, &count );

        const int32_t done = kp_edit_add_route( aDoc, aBoard, route, aError, aSize );
        kp_route_free( route );
        return done;
    }

    case 11:
    {
        kp_tuner* tuner = kp_tuner_create( aBoard, item.type, item.index, (int32_t) Pick( 3 ), nullptr, 0, nullptr, 0, aError,
                                           aSize );

        if( !tuner )
            return 0;

        kp_tune_options options = {};
        kp_tune_info    info = {};
        kp_tuner_defaults( tuner, &options );
        options.target *= Between( 0.9, 2 );
        kp_tuner_plan( tuner, &options, &info );

        for( int32_t second : { 0, 1 } )
        {
            size_t count = 0;
            kp_tuner_path( tuner, second, &count );
            kp_tuner_line( tuner, second, &count );
        }

        const int32_t done = kp_edit_apply_tune( aDoc, aBoard, tuner, aError, aSize );
        kp_tuner_free( tuner );
        return done;
    }

    case 12:
    {
        const char* texts[KP_PAGE_TEXT_COUNT] = { nullptr };
        texts[KP_PAGE_PAPER] = Chance( 2 ) ? "A3" : Word();
        texts[KP_PAGE_TITLE] = Word();
        return kp_edit_set_page( aDoc, aBoard, texts, Size() * 100, 100, aError, aSize );
    }

    case 13:
    {
        kp_zone_fill* fill = kp_zone_fill_create();
        int32_t       done = 0;

        if( kp_zone_fill_run( fill, aBoard, nullptr, 0, nullptr, 0, 2 ) )
            done = kp_edit_zone_fills( aDoc, aBoard, fill, aError, aSize );

        kp_zone_fill_free( fill );
        return done;
    }

    case 14:
    case 15:
    {
        kp_zone_settings settings = {};

        if( !kp_board_zone_settings( aBoard, (int32_t) Pick( 4 ), &settings ) )
        {
            settings.net = net;
            settings.layers[0] = slot;
            settings.layer_count = 1;
            settings.clearance = 0.3;
            settings.min_thickness = 0.25;
            settings.thermal_gap = 0.5;
            settings.thermal_width = 0.5;
        }

        if( Chance( 3 ) )
            settings.hatch = 1, settings.hatch_thickness = Size(), settings.hatch_gap = Size();

        if( Chance( 3 ) )
            settings.min_thickness = Size();

        return Chance( 2 ) ? kp_edit_add_zone( aDoc, aBoard, polygon, 4, &settings, aError, aSize )
                           : kp_edit_set_zone( aDoc, aBoard, (int32_t) Pick( 4 ), &settings, aError, aSize );
    }

    case 16: return kp_edit_set_zone_outline( aDoc, aBoard, (int32_t) Pick( 4 ), polygon, 4, aError, aSize );
    case 17: return kp_edit_move_items( aDoc, aBoard, some, some_count, Between( -9, 9 ), Between( -9, 9 ), aError, aSize );
    case 18: return kp_edit_rotate_items( aDoc, aBoard, some, some_count, x, y, Chance( 2 ) ? 90 : 17, aError, aSize );
    case 19: return kp_edit_flip_items( aDoc, aBoard, some, some_count, x, y, (int32_t) Pick( 2 ), aError, aSize );
    case 20: return kp_edit_delete_items( aDoc, aBoard, some, some_count, aError, aSize );

    case 21:
    {
        size_t            length = 0;
        const char*       text = kp_doc_copy( aDoc, aBoard, some, some_count, x, y, &length );
        const std::string copy( text ? text : "", text ? length : 0 );
        int32_t           first = 0;

        if( copy.empty() || !kp_edit_paste( aDoc, aBoard, copy.data(), copy.size(), x2, y2, &first, aError, aSize ) )
            return 0;

        return 1;
    }

    case 22:
    case 23:
    {
        kp_text_props     props = {};
        std::string       text;
        const bool        known = kp_doc_text_props( aDoc, aBoard, &item, &props ) != 0;

        if( known )
            text = props.text ? props.text : "";
        else
            props.width = props.height = 1, props.thickness = 0.15, props.visible = 1, props.layer = slot;

        if( Chance( 2 ) )
            text = Word();

        if( Chance( 4 ) )
            props.width = Size();

        props.knockout = (int32_t) Pick( 2 );
        props.text = text.c_str();
        return known ? kp_edit_set_text( aDoc, aBoard, &item, &props, aError, aSize )
                     : kp_edit_add_text( aDoc, aBoard, x, y, &props, aError, aSize );
    }

    case 24:
    {
        kp_shape_props props = {};

        if( kp_doc_shape_props( aDoc, aBoard, &item, &props ) )
        {
            props.width = Size();
            props.filled = !props.filled;
            return kp_edit_set_shape( aDoc, aBoard, &item, &props, aError, aSize );
        }

        static const int32_t points[] = { 2, 2, 2, 3, 4, 4 };
        props.kind = (int32_t) Pick( 6 );
        props.layer = slot;
        props.width = Size();
        props.filled = (int32_t) Pick( 2 );
        return kp_edit_add_shape( aDoc, aBoard, polygon, points[props.kind], &props, aError, aSize );
    }

    case 25: return kp_edit_add_outline( aDoc, aBoard, polygon, 4, aError, aSize );

    default:
    {
        kp_stackup_change change = {};
        change.layer = (int32_t) Pick( 12 );
        change.thickness = Size();
        change.material = Word();
        change.epsilon_r = Size();
        change.loss_tangent = 0.02;
        return kp_edit_set_stackup( aDoc, aBoard, &change, 1, Chance( 2 ) ? "ENIG" : nullptr, aError, aSize );
    }
    }
}

static std::string Text( kp_doc* aDoc )
{
    size_t      length = 0;
    const char* text = kp_doc_text( aDoc, &length );
    return std::string( text ? text : "", text ? length : 0 );
}

static bool RunBoard( const std::string& aText, const std::string& aProject = "", const std::string& aRules = "" )
{
    ERROR_TEXT error;
    kp_doc*    doc = kp_doc_create( aText.data(), aText.size(), error.text, sizeof( error.text ) );

    if( !doc )
        return false;

    kp_board* board = kp_board_load_doc( doc, error.text, sizeof( error.text ) );

    if( !board )
    {
        kp_doc_free( doc );
        return false;
    }

    if( Text( doc ) != aText )
        Report( "CHANGED", "an untouched board is not saved as it was read" );

    ReadBoard( board, aProject, aRules );

    for( int n = (int) Pick( 13 ); n > 0 && board; --n )
    {
        if( !EditBoard( doc, board, error.text, sizeof( error.text ) ) )
            continue;

        kp_board* next = kp_board_load_doc( doc, error.text, sizeof( error.text ) );

        if( !next )
        {
            Report( "BROKEN", std::string( kp_doc_undo_label( doc ) ) + ": " + error.text );
            break;
        }

        kp_board_free( board );
        board = next;
    }

    const std::string edited = Text( doc );

    if( kp_board* again = kp_board_load( edited.data(), edited.size(), error.text, sizeof( error.text ) ) )
        kp_board_free( again );
    else
        Report( "NOTREAD", error.text );

    if( Chance( 3 ) )
        ReadBoard( board, aProject, aRules );

    int steps = 0;

    while( kp_doc_undo( doc ) )
        ++steps;

    if( Text( doc ) != aText )
        Report( "UNDO", "the board is not what it was" );

    for( int n = 0; n < steps; ++n )
        kp_doc_redo( doc );

    if( Text( doc ) != edited )
        Report( "REDO", "the board is not what it was" );

    kp_board_free( board );
    kp_doc_free( doc );
    return true;
}

// ---- editing a schematic --------------------------------------------------------------------------------

static int32_t EditSheet( kp_sch_doc* aDoc, const kp_board* aBoard, const std::string& aSymbol, char* aError, size_t aSize )
{
    const BOX                  box = Bounds( aBoard );
    const std::vector<kp_item> items = Items( aBoard, box, 6 );
    const kp_item              item = items.empty() ? kp_item{ KP_ITEM_SCH_WIRE, 0, -1, 0, 0 } : items[Pick( items.size() )];
    const kp_item*             some = items.empty() ? &item : items.data();
    const int32_t              some_count = items.empty() ? 1 : (int32_t) std::min<size_t>( items.size(), 1 + Pick( 20 ) );
    const int32_t              symbol = (int32_t) Pick( (size_t) kp_board_footprint_count( aBoard ) + 1 );
    const int32_t              index = Chance( 2 ) ? item.index : (int32_t) Pick( 12 );
    const auto                 grid = []( double v ) { return std::round( v / 1.27 ) * 1.27; };
    const double               x = grid( box.X() ), y = grid( box.Y() ), x2 = grid( box.X() ), y2 = grid( box.Y() );
    const double               path[] = { x, y, x2, y, x2, y2 };

    switch( Pick( 23 ) )
    {
    case 0: return kp_sch_edit_move( aDoc, aBoard, some, some_count, 2.54, -5.08, (int32_t) Pick( 2 ), aError, aSize );
    case 1: return kp_sch_edit_rotate( aDoc, aBoard, &item, aError, aSize );
    case 2: return kp_sch_edit_mirror( aDoc, aBoard, &item, (int32_t) Pick( 2 ), aError, aSize );
    case 3: return kp_sch_edit_delete( aDoc, aBoard, some, some_count, aError, aSize );
    case 4: return kp_sch_edit_set_field( aDoc, aBoard, symbol, Chance( 2 ) ? "Reference" : Word(), Word(), aError, aSize );
    case 5: return kp_sch_edit_set_label_text( aDoc, aBoard, index, Word(), aError, aSize );

    case 6:
    {
        const char* texts[KP_PAGE_TEXT_COUNT] = { nullptr };
        texts[KP_PAGE_PAPER] = Chance( 2 ) ? "A3" : Word();
        texts[KP_PAGE_TITLE] = Word();
        return kp_sch_edit_set_page( aDoc, aBoard, texts, 300, 200, (int32_t) Pick( 2 ), aError, aSize );
    }

    case 7: return kp_sch_edit_add_wire( aDoc, aBoard, path, 3, aError, aSize );
    case 8: return kp_sch_edit_add_bus( aDoc, aBoard, path, 3, aError, aSize );
    case 9: return kp_sch_edit_add_bus_entry( aDoc, aBoard, x, y, 2.54, 2.54, aError, aSize );

    case 10:
        if( kp_sch_bus_net_count( aBoard, index ) > 0 )
        {
            const std::string net = kp_sch_bus_net( aBoard, index, 0 );
            return kp_sch_edit_unfold_bus( aDoc, aBoard, index, x, y, net.c_str(), 1, 1, aError, aSize );
        }

        return 0;

    case 11:
        return kp_sch_edit_add_sheet( aDoc, aBoard, x, y, 30, 20, Word(), Chance( 2 ) ? "new.kicad_sch" : Word(), aError, aSize );

    case 12: return kp_sch_edit_set_sheet_name( aDoc, aBoard, index, Word(), aError, aSize );

    case 13:
    {
        int32_t added = 0;
        return kp_sch_edit_import_sheet_pins( aDoc, aBoard, index, &added, aError, aSize );
    }

    case 14: return kp_sch_edit_set_label_shape( aDoc, aBoard, index, (int32_t) Pick( 5 ), aError, aSize );

    case 15:
        return kp_sch_edit_add_label( aDoc, aBoard, x, y, Word(), (int32_t) Pick( 3 ), 90 * (int32_t) Pick( 4 ), aError, aSize );

    case 16: return kp_sch_edit_add_no_connect( aDoc, aBoard, x, y, aError, aSize );
    case 17: return kp_sch_edit_add_junction( aDoc, aBoard, x, y, aError, aSize );

    case 18:
    {
        int32_t changed = 0;
        return kp_sch_edit_annotate( aDoc, aBoard, (int32_t) Pick( 2 ), (int32_t) Pick( 2 ), &changed, aError, aSize );
    }

    case 19: return kp_sch_edit_rotate_items( aDoc, aBoard, some, some_count, aError, aSize );
    case 20: return kp_sch_edit_mirror_items( aDoc, aBoard, some, some_count, (int32_t) Pick( 2 ), aError, aSize );

    case 21:
    {
        size_t            length = 0;
        const char*       text = kp_sch_doc_copy( aDoc, aBoard, some, some_count, x, y, &length );
        const std::string copy( text ? text : "", text ? length : 0 );
        int32_t           first = 0;

        if( copy.empty() )
            return 0;

        return kp_sch_edit_paste( aDoc, aBoard, copy.data(), copy.size(), x2, y2, &first, aError, aSize );
    }

    default:
    {
        char placed[64];

        if( aSymbol.empty() )
            return 0;

        return kp_sch_edit_add_symbol( aDoc, aBoard, "Test", aSymbol.data(), aSymbol.size(), 1, x, y, (int32_t) Pick( 2 ), 90,
                                       nullptr, placed, sizeof( placed ), aError, aSize );
    }
    }
}

static std::vector<std::string> Texts( kp_sch_doc* aDoc )
{
    std::vector<std::string> texts;

    for( int32_t i = 0; i < kp_sch_doc_file_count( aDoc ); ++i )
    {
        size_t      length = 0;
        const char* text = kp_sch_doc_file_text( aDoc, i, &length );
        texts.emplace_back( text ? text : "", text ? length : 0 );
    }

    return texts;
}

static bool RunSchematic( kp_fab_input* aFiles, const std::string& aSymbol = "", const std::string& aProject = "" )
{
    ERROR_TEXT    error;
    const int32_t root = kp_sch_guess_root( aFiles );

    if( root < 0 )
        return false;

    kp_sch_doc* doc = kp_sch_doc_create( aFiles, root, error.text, sizeof( error.text ) );

    if( !doc )
        return false;

    kp_board* board = kp_sch_doc_board( doc, 0, error.text, sizeof( error.text ) );

    if( !board )
    {
        kp_sch_doc_free( doc );
        return false;
    }

    const std::vector<std::string> before = Texts( doc );

    ReadBoard( board, aProject );

    int32_t sheet = 0;

    for( int n = (int) Pick( 13 ); n > 0; --n )
    {
        if( Chance( 3 ) )
            sheet = (int32_t) Pick( (size_t) std::min( kp_sch_sheet_count( board ), 20 ) );

        if( !EditSheet( doc, board, aSymbol, error.text, sizeof( error.text ) ) && kp_sch_doc_board_current( doc, board )
            && kp_sch_current_sheet( board ) == sheet )
        {
            continue;
        }

        kp_board* next = kp_sch_doc_board( doc, sheet, error.text, sizeof( error.text ) );

        if( !next )
        {
            // an undone sheet: back to the root like the apps
            sheet = 0;
            next = kp_sch_doc_board( doc, 0, error.text, sizeof( error.text ) );
        }

        if( !next )
        {
            Report( "BROKEN", std::string( kp_sch_doc_undo_label( doc ) ) + ": " + error.text );
            break;
        }

        kp_board_free( board );
        board = next;

        if( Chance( 5 ) )
            ReadBoard( board, aProject );
    }

    const std::vector<std::string> edited = Texts( doc );
    kp_fab_input*                  saved = kp_fab_input_new();

    for( size_t i = 0; i < edited.size(); ++i )
        kp_fab_input_add( saved, kp_sch_doc_file_name( doc, (int32_t) i ), edited[i].data(), edited[i].size() );

    if( kp_board* again = kp_board_load_sch( saved, kp_sch_guess_root( saved ), 0, error.text, sizeof( error.text ) ) )
        kp_board_free( again );
    else
        Report( "NOTREAD", error.text );

    kp_fab_input_free( saved );

    // the board that belongs to it
    if( Chance( 3 ) )
    {
        kp_doc*   pcb = kp_doc_create_new_board( 2, error.text, sizeof( error.text ) );
        kp_board* blank = pcb ? kp_board_load_doc( pcb, error.text, sizeof( error.text ) ) : nullptr;

        if( blank )
        {
            if( kp_pcb_update* update = kp_sch_pcb_plan( board, blank ) )
            {
                EachIndex( kp_pcb_update_count( update ), [&]( int32_t i ) { Length( kp_pcb_update_text( update, i ) ); } );
                EachIndex( kp_pcb_update_library_count( update ),
                           [&]( int32_t i ) { Length( kp_pcb_update_library_id( update, i ) ); } );
                kp_edit_apply_pcb_update( pcb, blank, update, error.text, sizeof( error.text ) );
                kp_pcb_update_free( update );
            }

            kp_cross_footprint( blank, board, 0, 0 );
            kp_board_free( blank );
        }

        kp_doc_free( pcb );
    }

    int steps = 0;

    while( kp_sch_doc_undo( doc ) )
        ++steps;

    const std::vector<std::string> undone = Texts( doc );

    for( size_t i = 0; i < before.size(); ++i )
    {
        if( i >= undone.size() || undone[i] != before[i] )
        {
            Report( "UNDO", "the schematic is not what it was" );
            break;
        }
    }

    for( int n = 0; n < steps; ++n )
        kp_sch_doc_redo( doc );

    if( Texts( doc ) != edited )
        Report( "REDO", "the schematic is not what it was" );

    kp_board_free( board );
    kp_sch_doc_free( doc );
    return true;
}

// ---- the other files ------------------------------------------------------------------------------------

static bool RunRules( const std::string& aBoardText, const std::string& aText, bool aProject )
{
    ERROR_TEXT        error;
    size_t            length = 0;
    const std::string project = aProject ? aText : "", rules = aProject ? "" : aText;
    kp_board*         board = kp_board_load( aBoardText.data(), aBoardText.size(), error.text, sizeof( error.text ) );

    if( !board )
        return false;

    if( kp_drc* drc = kp_board_drc_rules( board, project.data(), project.size(), rules.data(), rules.size(), 1 ) )
    {
        EachIndex( kp_drc_count( drc ), [&]( int32_t i ) { Length( kp_drc_message( drc, i ) ); } );
        Length( kp_drc_note( drc ) );
        kp_drc_free( drc );
    }

    // new tracks with the sizes and clearances the rules give, from the ends of tracks and pairs of pairs.kicad_pcb
    kp_board_set_rules( board, project.data(), project.size(), rules.data(), rules.size() );

    for( int n = 0; n < 4; ++n )
    {
        static const float strokes[][6] = { { 10, 10, 6, 14, 10, 20 }, { 10, 10.175f, 4, 14, 10, 20.175f },
                                            { 60, 10, 55, 14, 30, 30 }, { 60, 9.825f, 55, 14, 50, 11 } };
        const float*       xy = strokes[Pick( 4 )];
        const int32_t      push = (int32_t) Pick( 2 );
        kp_route*          route = n % 2 ? kp_route_build_pair( board, xy, 3, 0, 0, 0, 0.3, 1, 0, 0, -1, push )
                                         : kp_route_build( board, xy, 3, 0, 0, 0.3, 1, 0, 0, -1, push );
        kp_route_info      info;

        if( !route )
            continue;

        kp_route_get_info( route, &info );
        Length( kp_route_message( route ) );

        if( info.ok && !( info.width > 0 && info.width < 1000 ) )
            Report( "WIDTH", "a track of a width no board has" );

        kp_route_free( route );
    }

    if( kp_zrules* z = kp_zrules_open( board, project.data(), project.size(), rules.data(), rules.size() ) )
    {
        const char* skipped = nullptr;

        EachIndex( kp_zrules_class_count( z ),
                   [&]( int32_t i )
                   {
                       Length( kp_zrules_class_name( z, i ) );

                       kp_ztarget target = kp_zrules_target( z, i );
                       target.z0 = Chance( 2 ) ? 50 : Size() * 100;
                       target.tolerance = 0.1;
                       kp_zrules_set_target( z, i, target );

                       for( int32_t layer = -1; layer <= kp_zrules_layer_count( z ); ++layer )
                           kp_zrules_width( z, i, layer );
                   } );
        kp_zrules_dru( z, &length, &skipped );
        kp_zrules_free( z );
    }

    kp_zone_fill* fill = kp_zone_fill_create();
    kp_zone_fill_run( fill, board, project.data(), project.size(), rules.data(), rules.size(), 2 );
    kp_zone_fill_free( fill );
    kp_board_free( board );

    bool ok = !aProject;

    if( kp_rules* r = aProject ? kp_rules_open( aText.data(), aText.size() ) : nullptr )
    {
        static const char* const keys[] = { "min_clearance", "min_track_width", "min_via_diameter", "min_hole_clearance",
                                            "min_resolved_spokes", "nonsense" };
        static const char* const class_keys[] = { "clearance", "track_width", "via_diameter", "wire_width", "nonsense" };

        for( int n = (int) Pick( 10 ); n > 0; --n )
        {
            const int32_t cls = (int32_t) Pick( (size_t) kp_rules_class_count( r ) + 1 );
            const char *  pattern = nullptr, *net_class = nullptr;
            const double  sizes[] = { Size(), Size(), Size() };
            const double  drills[] = { 0.1, 0.2, 0.3 };

            switch( Pick( 11 ) )
            {
            case 0: kp_rules_set( r, keys[Pick( 6 )], Size(), error.text, sizeof( error.text ) ); break;
            case 1: kp_rules_class_set( r, cls, class_keys[Pick( 5 )], Size(), error.text, sizeof( error.text ) ); break;
            case 2: kp_rules_class_add( r, Word(), error.text, sizeof( error.text ) ); break;
            case 3: kp_rules_class_rename( r, cls, Word(), error.text, sizeof( error.text ) ); break;
            case 4: kp_rules_class_remove( r, cls, error.text, sizeof( error.text ) ); break;
            case 5: kp_rules_pattern_add( r, Word(), "Default", error.text, sizeof( error.text ) ); break;
            case 6: kp_rules_pattern_remove( r, (int32_t) Pick( 3 ), error.text, sizeof( error.text ) ); break;
            case 7: kp_rules_track_widths_set( r, sizes, 3, error.text, sizeof( error.text ) ); break;
            case 8: kp_rules_via_sizes_set( r, sizes, drills, 3, error.text, sizeof( error.text ) ); break;
            case 9: kp_rules_diff_pair_sizes_set( r, sizes, drills, drills, 3, error.text, sizeof( error.text ) ); break;
            default: kp_rules_pattern_get( r, (int32_t) Pick( 4 ), &pattern, &net_class ); break;
            }

            const char* text = kp_rules_text( r, &length );
            kp_rules*   again = kp_rules_open( text, length );

            if( !again )
            {
                Report( "NOTREAD", "the project settings after an edit" );
                break;
            }

            kp_rules_free( again );
        }

        double values[3][20];
        kp_rules_track_widths_get( r, values[0], 20 );
        kp_rules_via_sizes_get( r, values[0], values[1], 20 );
        kp_rules_diff_pair_sizes_get( r, values[0], values[1], values[2], 20 );
        kp_rules_free( r );
        ok = true;
    }

    return ok;
}

/// One of the values of "key" in a JSON text, "" when there is none
static std::string JsonValue( const std::string& aJson, const char* aKey )
{
    const std::string        name = std::string( "\"" ) + aKey + "\":\"";
    std::vector<std::string> values;

    for( size_t at = aJson.find( name ); at != std::string::npos; at = aJson.find( name, at + 1 ) )
        values.push_back( aJson.substr( at + name.size(), aJson.find( '"', at + name.size() ) - at - name.size() ) );

    return values.empty() ? "" : values[Pick( values.size() )];
}

static bool RunPart( int32_t aKind, const std::string& aText, const char* aName )
{
    ERROR_TEXT error;
    size_t     length = 0;
    kp_part*   part = kp_part_open( aKind, aText.data(), aText.size(), aName, error.text, sizeof( error.text ) );

    if( !part )
        return false;

    const char*       opened = kp_part_text( part, &length );
    const std::string before( opened ? opened : "", opened ? length : 0 );
    kp_board*         board = kp_part_board( part, 1.27, error.text, sizeof( error.text ) );

    if( board )
        ReadBoard( board );

    for( int n = (int) Pick( 13 ); n > 0 && board; --n )
    {
        static const char* const whats[] = { "pad", "pin", "text", "line", "rect", "circle", "arc", "poly", "nonsense" };
        static const int32_t     points[] = { 1, 1, 1, 2, 2, 2, 3, 4, 1 };

        const BOX                  box = Bounds( board );
        const std::vector<kp_item> items = Items( board, box, 6 );
        const kp_item              item = items.empty() ? kp_item{ KP_ITEM_PAD, 0, 0, 0, 0 } : items[Pick( items.size() )];
        const int32_t              count = items.empty() || Chance( 2 ) ? 1 : (int32_t) std::min<size_t>( items.size(), 8 );
        const kp_item*             some = count == 1 ? &item : items.data();
        const double               xy[] = { box.X(), box.Y(), box.X(), box.Y(), box.X(), box.Y(), box.X(), box.Y() };
        kp_item                    added[64];

        Length( kp_part_entries_json( part ) );
        Length( kp_part_check_json( part ) );

        switch( Pick( 10 ) )
        {
        case 0:
        case 1:
        {
            const int32_t     number = Chance( 4 ) ? 0 : count;
            const char*       fields = kp_part_fields_json( part, some, number );
            const std::string key = JsonValue( fields ? fields : "", "key" );
            kp_part_set( part, some, number, key.c_str(), Chance( 2 ) ? Word() : s_numbers[Pick( std::size( s_numbers ) )],
                         error.text, sizeof( error.text ) );
            break;
        }

        case 2: kp_part_move( part, some, count, 1.27, 2.54, error.text, sizeof( error.text ) ); break;
        case 3: kp_part_rotate( part, some, count, 0, 0, 90, error.text, sizeof( error.text ) ); break;
        case 4: kp_part_mirror( part, some, count, 0, 0, (int32_t) Pick( 2 ), error.text, sizeof( error.text ) ); break;
        case 5: kp_part_delete( part, some, count, error.text, sizeof( error.text ) ); break;

        case 6:
            kp_part_duplicate( part, some, count, 1 + (int32_t) Pick( 4 ), 1 + (int32_t) Pick( 4 ), 2.54, 2.54, added, 64, error.text,
                               sizeof( error.text ) );
            break;

        case 7:
        {
            const size_t what = Pick( 9 );
            kp_part_add( part, whats[what], xy, points[what], Chance( 2 ) ? Word() : nullptr, added, error.text,
                         sizeof( error.text ) );
            break;
        }

        case 8: kp_part_set_view( part, (int32_t) Pick( 4 ), (int32_t) Pick( 3 ) ); break;
        default: Chance( 2 ) ? kp_part_undo( part ) : kp_part_redo( part ); break;
        }

        kp_board* next = kp_part_board( part, 1.27, error.text, sizeof( error.text ) );

        if( !next )
        {
            Report( "BROKEN", std::string( kp_part_undo_label( part ) ) + ": " + error.text );
            break;
        }

        kp_board_free( board );
        board = next;
    }

    const char*       text = kp_part_text( part, &length );
    const std::string edited( text ? text : "", text ? length : 0 );
    kp_part*          again = kp_part_open( aKind, edited.data(), edited.size(), aKind == KP_PART_SYMBOL ? kp_part_name( part ) : aName,
                                            error.text, sizeof( error.text ) );

    if( again )
        kp_part_free( again );
    else
        Report( "NOTREAD", error.text );

    while( kp_part_undo( part ) )
    {
    }

    text = kp_part_text( part, &length );

    if( !text || std::string( text, length ) != before )
        Report( "UNDO", "the part is not what it was" );

    if( board )
        kp_board_free( board );

    kp_part_free( part );
    return true;
}

static bool RunFootprint( const std::string& aText )
{
    ERROR_TEXT error;
    kp_board*  preview = kp_footprint_preview( aText.data(), aText.size(), error.text, sizeof( error.text ) );

    RunPart( KP_PART_FOOTPRINT, aText, nullptr );

    if( !preview )
        return false;

    ReadBoard( preview );
    kp_board_free( preview );

    kp_doc*   doc = kp_doc_create_new_board( 4, error.text, sizeof( error.text ) );
    kp_board* board = doc ? kp_board_load_doc( doc, error.text, sizeof( error.text ) ) : nullptr;

    if( board && kp_edit_place_footprint( doc, board, aText.data(), aText.size(), "Test:Part", 100, 80, Chance( 2 ) ? 0 : 45,
                                          (int32_t) Pick( 2 ), "U1", Word(), error.text, sizeof( error.text ) ) )
    {
        const std::string text = Text( doc );

        if( kp_board* placed = kp_board_load( text.data(), text.size(), error.text, sizeof( error.text ) ) )
        {
            ReadBoard( placed );
            kp_board_free( placed );
        }
        else
        {
            Report( "NOTREAD", std::string( "a placed footprint: " ) + error.text );
        }
    }

    kp_board_free( board );
    kp_doc_free( doc );
    return true;
}

static kp_fab_input* OneSheet()
{
    static const char text[] = "(kicad_sch (version 20250114) (generator \"eeschema\") (generator_version \"9.0\")"
                               " (uuid \"5e0a0b5c-0000-4000-8000-000000000001\") (paper \"A4\") (lib_symbols)"
                               " (sheet_instances (path \"/\" (page \"1\"))))";
    kp_fab_input*     files = kp_fab_input_new();
    kp_fab_input_add( files, "sheet.kicad_sch", text, sizeof( text ) - 1 );
    return files;
}

static bool RunSymbols( const std::string& aText )
{
    ERROR_TEXT error;
    kp_symlib* library = kp_symlib_open( aText.data(), aText.size(), error.text, sizeof( error.text ) );

    if( !library )
        return false;

    const int32_t count = kp_symlib_count( library );

    EachIndex( count,
               [&]( int32_t i )
               {
                   Length( kp_symlib_name( library, i ) );
                   Length( kp_symlib_descr( library, i ) );
                   Length( kp_symlib_keywords( library, i ) );
               } );

    for( int n = 0; n < 3 && count > 0; ++n )
    {
        const int32_t     index = (int32_t) Pick( (size_t) count );
        const std::string name = kp_symlib_name( library, index );
        size_t            length = 0;
        char*             text = kp_symlib_symbol( library, index, &length, error.text, sizeof( error.text ) );

        if( !text )
            continue;

        const std::string symbol( text, length );
        kp_libpack_text_free( text );
        kp_symbol_unit_count( symbol.data(), symbol.size() );

        if( kp_board* preview = kp_symbol_preview( symbol.data(), symbol.size(), error.text, sizeof( error.text ) ) )
        {
            ReadBoard( preview );
            kp_board_free( preview );
        }

        kp_fab_input* files = OneSheet();
        RunSchematic( files, symbol );
        kp_fab_input_free( files );
        RunPart( KP_PART_SYMBOL, aText, name.c_str() );
    }

    kp_symlib_free( library );
    return true;
}

static bool RunTable( const std::string& aText )
{
    kp_fp_lib_table* table = kp_fp_lib_table_parse( aText.data(), aText.size() );
    const int32_t    count = table ? kp_fp_lib_table_count( table ) : 0;

    if( table )
    {
        EachIndex( count,
                   [&]( int32_t i )
                   {
                       Length( kp_fp_lib_table_name( table, i ) );
                       Length( kp_fp_lib_table_uri( table, i ) );
                       Length( kp_fp_lib_table_descr( table, i ) );
                   } );
        kp_fp_lib_table_free( table );
    }

    kp_libgen_free( kp_libgen_put_table_row( aText.data(), aText.size(), (int32_t) Pick( 2 ), Word(), Word(), Word() ) );
    return count > 0;
}

static bool RunGenerator( const std::string& aText )
{
    ERROR_TEXT error;
    bool       ok = false;

    for( int kind = 0; kind < 2; ++kind )
    {
        kp_libgen* made = kind ? kp_libgen_symbol( aText.data(), aText.size() ) : kp_libgen_footprint( aText.data(), aText.size() );

        if( made && kp_libgen_ok( made ) )
        {
            size_t            length = 0;
            const char*       text = kp_libgen_text( made, &length );
            const std::string part( text, length );
            kp_board*         preview = kind ? kp_symbol_preview( part.data(), part.size(), error.text, sizeof( error.text ) )
                                             : kp_footprint_preview( part.data(), part.size(), error.text, sizeof( error.text ) );

            if( preview )
                ReadBoard( preview );
            else
                Report( "NOTREAD", std::string( "a generated part: " ) + error.text );

            kp_board_free( preview );
            ok = true;
        }

        kp_libgen_free( made );
    }

    return ok;
}

static bool RunFiles( const kp_fab_input* aFiles )
{
    kp_fab_input* sheets = kp_fab_input_new();
    bool          ok = false;

    for( int32_t i = 0; i < kp_fab_input_count( aFiles ); ++i )
    {
        size_t            length = 0;
        const std::string name = kp_fab_input_name( aFiles, i );
        const char*       data = kp_fab_input_data( aFiles, i, &length );

        if( EndsWith( name, ".kicad_pcb" ) )
            ok |= RunBoard( std::string( data, length ) );
        else if( EndsWith( name, ".kicad_sch" ) )
            kp_fab_input_add( sheets, name.c_str(), data, length );
    }

    if( kp_fab_input_count( sheets ) )
        ok |= RunSchematic( sheets );

    kp_fab_input_free( sheets );
    return ok;
}

static bool RunEagle( const std::string& aText )
{
    ERROR_TEXT error;

    kp_data_eagle_kind( aText.data(), aText.size() );

    kp_fab_input* files = kp_eagle_convert( aText.data(), aText.size(), "fuzz", error.text, sizeof( error.text ) );

    if( !files )
        return false;

    if( !RunFiles( files ) )
        Report( "NOTREAD", "a converted Eagle file" );

    kp_fab_input_free( files );
    return true;
}

static bool RunFabrication( const std::string& aName, const std::string& aText )
{
    ERROR_TEXT    error;
    kp_fab_input* files = kp_fab_input_new();

    kp_data_is_fab( aText.data(), aText.size() );
    kp_fab_input_add( files, aName.c_str(), aText.data(), aText.size() );

    kp_board* board = kp_board_load_fab( files, error.text, sizeof( error.text ) );

    if( board )
        ReadBoard( board );

    kp_board_free( board );
    kp_fab_input_free( files );
    return board != nullptr;
}

static bool RunProject( const std::string& aText )
{
    ERROR_TEXT error;

    kp_data_is_zip( aText.data(), aText.size() );

    kp_fab_input* files = kp_project_unpack( aText.data(), aText.size(), error.text, sizeof( error.text ) );

    if( !files )
        return false;

    size_t length = 0;
    Length( kp_project_check( files ) );
    RunFiles( files );
    kp_project_pack( files, "2026-12-24T00:00:00Z", &length, error.text, sizeof( error.text ) );
    kp_fab_input_free( files );
    return true;
}

static bool RunDrawingSheet( const std::string& aText )
{
    ERROR_TEXT        error;
    const std::string project = "{\"pcbnew\":{\"page_layout_descr_file\":\"frame.kicad_wks\"},"
                                "\"schematic\":{\"page_layout_descr_file\":\"frame.kicad_wks\"}}";
    kp_fab_input*     sheet = OneSheet();
    kp_board*         board = kp_board_load_sch( sheet, 0, 0, error.text, sizeof( error.text ) );
    kp_fab_input*     files = kp_fab_input_new();

    kp_fab_input_add( files, "sheet.kicad_pro", project.data(), project.size() );
    kp_fab_input_add( files, "frame.kicad_wks", aText.data(), aText.size() );
    kp_board_set_project( board, files, "sheet" );

    const bool ok = Length( kp_board_drawing_sheet( board ) ) > 0;

    ReadBoard( board );
    kp_board_free( board );
    kp_fab_input_free( files );
    kp_fab_input_free( sheet );
    return ok;
}

// ---- main -----------------------------------------------------------------------------------------------

static std::string ReadFile( const std::string& aPath )
{
    std::string text;
    FILE*       file = fopen( aPath.c_str(), "rb" );

    if( !file )
    {
        fprintf( stderr, "cannot read %s\n", aPath.c_str() );
        exit( 2 );
    }

    char   part[65536];
    size_t n = 0;

    while( ( n = fread( part, 1, sizeof( part ), file ) ) > 0 )
        text.append( part, n );

    fclose( file );
    return text;
}

static std::string BaseName( const std::string& aPath )
{
    return aPath.substr( aPath.find_last_of( "/\\" ) + 1 );
}

static bool Run( const std::string& aKind, const std::vector<std::string>& aPaths, const std::vector<std::string>& aTexts, size_t aFile,
                 const std::string& aText )
{
    const std::string name = BaseName( aPaths[aFile] );

    if( aKind == "board" )
        return RunBoard( aText );

    if( aKind == "sch" )
    {
        // the other sheets of the project stay whole
        kp_fab_input* files = kp_fab_input_new();

        for( size_t i = 0; i < aPaths.size(); ++i )
        {
            const std::string& text = i == aFile ? aText : aTexts[i];
            kp_fab_input_add( files, BaseName( aPaths[i] ).c_str(), text.data(), text.size() );
        }

        const bool ok = RunSchematic( files );
        kp_fab_input_free( files );
        return ok;
    }

    if( aKind == "rules" )
        return RunRules( aTexts[0], aText, EndsWith( name, ".kicad_pro" ) );

    if( aKind == "fab" )
        return RunFabrication( name, aText );

    if( aKind == "eagle" )
        return RunEagle( aText );

    if( aKind == "project" )
        return RunProject( aText );

    if( aKind == "sheet" )
        return RunDrawingSheet( aText );

    if( aKind == "lib" && EndsWith( name, ".kicad_sym" ) )
        return RunSymbols( aText );

    if( aKind == "lib" && EndsWith( name, ".kicad_mod" ) )
        return RunFootprint( aText );

    if( aKind == "lib" && EndsWith( name, ".json" ) )
        return RunGenerator( aText );

    if( aKind == "lib" )
        return RunTable( aText );

    fprintf( stderr, "unknown kind %s\n", aKind.c_str() );
    exit( 2 );
}

static std::string WithWindowsLineEnds( const std::string& aText )
{
    if( aText.compare( 0, 2, "PK" ) == 0 )
        return aText;

    std::string out;

    for( char c : aText )
    {
        if( c == '\n' )
            out += '\r';

        out += c;
    }

    return out;
}

int main( int argc, char** argv )
{
    std::vector<std::string> args;
    double                   seconds = 10;

    WatchForCrashes();

    for( int i = 1; i < argc; ++i )
    {
        const std::string arg = argv[i];

        if( arg == "--limit" && i + 1 < argc )
            seconds = atof( argv[++i] );
        else if( arg == "--memory" && i + 1 < argc )
            g_limit = (size_t) atoi( argv[++i] ) << 20;
        else
            args.push_back( arg );
    }

    const bool dump = args.size() > 2 && args[2] == "dump";

    if( args.size() < ( dump ? 5u : 4u ) )
    {
        fprintf( stderr, "usage: kpfuzz [--limit seconds] [--memory MB] <kind> <first seed> <count | dump <out>> <file>...\n"
                         "kinds: board sch rules fab eagle project lib sheet\n" );
        return 2;
    }

    const std::string              kind = args[0];
    const uint64_t                 first = strtoull( args[1].c_str(), nullptr, 10 );
    const uint64_t                 count = dump ? 1 : strtoull( args[2].c_str(), nullptr, 10 );
    const std::vector<std::string> paths( args.begin() + ( dump ? 4 : 3 ), args.end() );
    const size_t                   skip = kind == "rules" ? 1 : 0; // the board of the rules stays whole
    std::vector<std::string>       texts;

    for( const std::string& path : paths )
    {
        texts.push_back( ReadFile( path ) );

        // git gives the samples other line ends on Windows: a seed has to mean the same file everywhere
        if( texts.back().compare( 0, 2, "PK" ) != 0 )
            texts.back().erase( std::remove( texts.back().begin(), texts.back().end(), '\r' ), texts.back().end() );
    }

    if( paths.size() <= skip )
        return 2;

    std::atomic<int64_t> started{ 0 };
    std::atomic<bool>    end{ false };
    const auto           now = []
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::steady_clock::now().time_since_epoch() ).count();
    };

    started = now();

    std::thread watch(
            [&]
            {
                while( !end )
                {
                    if( now() - started > (int64_t) ( seconds * 1000 ) )
                    {
                        printf( "SLOW\n" );
                        fflush( stdout );
                        PrintMainStack();
                        _Exit( 3 );
                    }

                    std::this_thread::sleep_for( std::chrono::milliseconds( 20 ) );
                }
            } );

    uint64_t loaded = 0;
    size_t   base = 0;
    bool     leaked = false;

    for( uint64_t n = 0; n < count; ++n )
    {
        g_seed = first + n;
        g_state = g_seed * 0x9e3779b97f4a7c15ULL + 12345;

        const size_t file = skip + Pick( paths.size() - skip );
        g_file = BaseName( paths[file] );

        const std::string text = Damage( g_seed % 4 == 0 ? WithWindowsLineEnds( texts[file] ) : texts[file], g_file );

        if( dump )
        {
            FILE* out = fopen( args[3].c_str(), "wb" );

            if( out )
            {
                fwrite( text.data(), 1, text.size(), out );
                fclose( out );
            }

            break;
        }

        printf( "seed %llu %s\n", (unsigned long long) g_seed, g_file.c_str() );
        fflush( stdout );
        started = now();
        g_peak = g_live.load();
        g_greedy = false;

        if( Run( kind, paths, texts, file, text ) )
            ++loaded;

        if( !g_greedy && g_peak > g_limit / 2 )
            Report( "MEMORY", std::to_string( g_peak >> 20 ) + " MB" );

        // tables that are made once and kept come with the first seeds
        if( n == 9 )
            base = g_live;
        else if( n > 9 && !leaked && g_live > base + ( 8 << 20 ) )
        {
            Report( "LEAK", std::to_string( ( g_live - base ) >> 10 ) + " KB" );
            leaked = true;
        }
    }

    end = true;
    watch.join();
    printf( "done %llu loaded %llu kept %llu KB\n", (unsigned long long) count, (unsigned long long) loaded,
            (unsigned long long) ( g_live >> 10 ) );
    return 0;
}
