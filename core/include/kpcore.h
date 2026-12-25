/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Plain C interface to the C++ core, imported into Swift through the bridging header.
 */
#ifndef KPCORE_H
#define KPCORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct kp_board kp_board;

/** Item kinds of draw groups. */
enum
{
    KP_KIND_PAD = 0,
    KP_KIND_VIA = 1,
    KP_KIND_TRACK = 2,
    KP_KIND_GRAPHIC = 3,
    KP_KIND_TEXT = 4,
    KP_KIND_ZONE = 5,
    KP_KIND_WALL_PTH = 6,
    KP_KIND_WALL_NPTH = 7,
    KP_KIND_WALL_VIA = 8,
    KP_KIND_HOLE = 9,
    KP_KIND_LABEL0 = 10, /**< pad number / net name labels, 5 size buckets (10..14) */
    KP_KIND_LABEL4 = 14,
    KP_KIND_COUNT = 15
};

/** Selectable item types. */
enum
{
    KP_ITEM_NONE = 0,
    KP_ITEM_PAD = 1,
    KP_ITEM_VIA = 2,
    KP_ITEM_TRACK = 3,
    KP_ITEM_ARC = 4,
    KP_ITEM_FOOTPRINT = 5,
    KP_ITEM_ZONE = 6,
    KP_ITEM_SHAPE = 7,
    KP_ITEM_TEXT = 8,
    KP_ITEM_SCH_SYMBOL = 9,
    KP_ITEM_SCH_PIN = 10,
    KP_ITEM_SCH_WIRE = 11,
    KP_ITEM_SCH_JUNCTION = 12,
    KP_ITEM_SCH_LABEL = 13,
    KP_ITEM_SCH_SHEET = 14,
    KP_ITEM_SCH_NOTE = 15,       /**< text, graphic, image, no-connect flag, bus entry */
    KP_ITEM_SCH_SHEET_PIN = 16
};

/** Layer slot kinds. */
enum
{
    KP_LAYER_COPPER = 0,
    KP_LAYER_SILK = 1,
    KP_LAYER_MASK = 2,
    KP_LAYER_PASTE = 3,
    KP_LAYER_ADHES = 4,
    KP_LAYER_FAB = 5,
    KP_LAYER_COURTYARD = 6,
    KP_LAYER_EDGE = 7,
    KP_LAYER_MARGIN = 8,
    KP_LAYER_USER = 9,
    KP_LAYER_VIRTUAL = 10
};

/** String keys for kp_board_string(). */
enum
{
    KP_STR_GENERATOR = 0,
    KP_STR_GENERATOR_VERSION = 1,
    KP_STR_TITLE = 2,
    KP_STR_REVISION = 3,
    KP_STR_COMPANY = 4,
    KP_STR_DATE = 5
};

typedef struct
{
    int32_t footprints;
    int32_t pads;
    int32_t tracks;
    int32_t arcs;
    int32_t vias;
    int32_t zones;
    int32_t keepouts;
    int32_t nets;
    int32_t copper_layers;
    int32_t graphics;
    int32_t texts;
    int32_t holes;
    double  width_mm;   /**< board outline size (0 if no Edge.Cuts) */
    double  height_mm;
    double  thickness_mm;
    int32_t file_version;
    int32_t warning_count;
    int64_t vertex_count;
    int64_t triangle_count;
    double  parse_ms;
    double  mesh_ms;
    int32_t unconnected; /**< airwires (missing connections) */
    double  conn_ms;
} kp_stats;

typedef struct
{
    int32_t  slot;        /**< layer slot index */
    int32_t  kind;        /**< KP_KIND_* */
    float    r, g, b, a;  /**< colour, straight alpha */
    uint32_t index_start; /**< first index in the index buffer */
    uint32_t index_count; /**< number of indices (multiple of 3) */
    float    min_zoom;    /**< draw only when the zoom (pixels per mm) is at least this */
} kp_group;

/** Neighbouring triangles of a draw group, see kp_board_group_parts. */
typedef struct
{
    uint32_t index_start;
    uint32_t index_count;
    float    x0, y0, x1, y1; /**< their box, mm */
    float    detail;         /**< > 0: only round ends and rims, no further than this (mm) from the rest */
} kp_mesh_part;

typedef struct
{
    int32_t  kind;        /**< KP_LAYER_* */
    int32_t  side;        /**< -1 back, 0 none/inner, +1 front */
    int32_t  sort_front;  /**< draw order when looking at the top side */
    int32_t  sort_back;   /**< draw order when looking at the bottom side */
    float    r, g, b, a;
    int32_t  default_visible;
    uint32_t index_count; /**< 0 = nothing drawn on this slot */
    int32_t  parent_slot; /**< label slots: visible only together with this slot (-1 = none) */
    int32_t  view_side;   /**< +1 only in top view, -1 only in bottom view, 0 always */
} kp_slot_info;

typedef struct
{
    int32_t type;      /**< KP_ITEM_* */
    int32_t index;     /**< index within its type */
    int32_t footprint; /**< owning footprint or -1 */
    int32_t net;       /**< net index, 0 = none */
    int32_t layer;     /**< layer slot the item was hit on, or -1 */
} kp_item;

typedef struct
{
    uint32_t index_start;
    uint32_t index_count;
    int32_t  slot;
    int32_t  kind;
} kp_range;

/**
 * Parse a .kicad_pcb file from memory and build its render mesh.
 * Returns NULL on failure and writes a message into error (UTF-8, may be NULL).
 */
kp_board* kp_board_load( const char* data, size_t length, char* error, size_t error_size );

/**
 * Fabrication files: Gerber (RS-274X / X2), Excellon drill files and zip archives of them.
 * Collect the files of one board with kp_fab_input_add, then build a view-only board whose
 * layers follow the files (X2 file function, KiCad / Protel / Eagle file names).
 */
typedef struct kp_fab_input kp_fab_input;

int32_t       kp_data_is_fab( const char* data, size_t length ); /**< 1 = Gerber, drill or zip */
kp_fab_input* kp_fab_input_new( void );
void          kp_fab_input_add( kp_fab_input* input, const char* name, const char* data, size_t length );
void          kp_fab_input_free( kp_fab_input* input );
kp_board*     kp_board_load_fab( const kp_fab_input* input, char* error, size_t error_size );
int32_t       kp_board_is_fab( const kp_board* board ); /**< 1 = built from fabrication files */
int32_t       kp_fab_input_count( const kp_fab_input* input );
const char*   kp_fab_input_name( const kp_fab_input* input, int32_t index );
const char*   kp_fab_input_data( const kp_fab_input* input, int32_t index, size_t* length );

/**
 * One-file projects (.netloom): a zip with the files of a KiCad project as they are. The zip of
 * KiCad's "Archive Project", or of a project folder, is read as well.
 */
int32_t       kp_data_is_zip( const char* data, size_t length );
/** Every file with its path in the project folder, or NULL with a reason: a damaged archive is
 * never read in part. Free with kp_fab_input_free. */
kp_fab_input* kp_project_unpack( const char* data, size_t length, char* error, size_t error_size );
/** The files as one .netloom file; date is "YYYY-MM-DDThh:mm:ss". Lives as long as files. */
const char*   kp_project_pack( kp_fab_input* files, const char* date, size_t* length, char* error, size_t error_size );
/** A project from scratch: <name>.kicad_pro, an empty <name>.kicad_sch and an empty <name>.kicad_pcb with
 * two copper layers. What a file name cannot hold is taken out of the name; fallback stands in for an empty
 * one. Free with kp_fab_input_free. */
kp_fab_input* kp_project_new( const char* name, const char* fallback );
/** The empty board that a project with only its schematic still needs, as one file: it goes beside the
 * .kicad_pro, or the root sheet, with its name. Free with kp_fab_input_free. */
kp_fab_input* kp_project_new_board( const kp_fab_input* files );
/** What KiCad would miss in these files (sheets, libraries, models, names), one line each; "" when
 * nothing. Lives as long as files. */
const char*   kp_project_check( kp_fab_input* files );

/**
 * Autodesk Eagle files (6.0 and later, XML), view only. A board (.brd) opens with
 * kp_board_load; a schematic (.sch) with kp_board_load_sch (kp_data_is_schematic is 1 for it,
 * its sheets become sub-sheets). Both are converted with the rules of KiCad's own importer.
 */
enum
{
    KP_EAGLE_NONE = 0,
    KP_EAGLE_BOARD = 1,
    KP_EAGLE_SCHEMATIC = 2,
    KP_EAGLE_LIBRARY = 3
};

int32_t kp_data_eagle_kind( const char* data, size_t length ); /**< KP_EAGLE_* */
/** The KiCad 10 files of an Eagle board or schematic (base_name.kicad_pcb, or the root
 * base_name.kicad_sch first and then its sheets). Free with kp_fab_input_free. */
kp_fab_input* kp_eagle_convert( const char* data, size_t length, const char* base_name, char* error,
                                size_t error_size );

enum
{
    KP_KIND_PCB = 0,
    KP_KIND_GERBER = 1,
    KP_KIND_SCHEMATIC = 2
};

int32_t kp_board_kind( const kp_board* board ); /**< KP_KIND_* */
void    kp_board_background( const kp_board* board, float* rgba ); /**< canvas colour, 4 floats */

/**
 * Schematics (.kicad_sch, KiCad 6 .. 10). Collect the root file and its sub-sheet files with
 * kp_fab_input_add (names relative to the project folder), then load one sheet of the
 * hierarchy. Other sheets of the same schematic are opened without parsing again.
 */
typedef struct
{
    int32_t parent;      /**< sheet index, -1 for the root */
    int32_t sheet_item;  /**< index of the sheet box in the parent sheet */
    int32_t child_count;
    int32_t depth;
} kp_sheet_info;

int32_t     kp_data_is_schematic( const char* data, size_t length );
/** The root sheet among the files: a schematic no other file uses as a sub-sheet (the one
 * named like the .kicad_pro first). -1 if there is no schematic. */
int32_t     kp_sch_guess_root( const kp_fab_input* files );
kp_board*   kp_board_load_sch( const kp_fab_input* files, int32_t root, int32_t sheet, char* error,
                               size_t error_size );
kp_board*   kp_board_sch_open_sheet( const kp_board* board, int32_t sheet, char* error, size_t error_size );
int32_t     kp_sch_sheet_count( const kp_board* board );
int32_t     kp_sch_current_sheet( const kp_board* board );
void        kp_sch_sheet_info( const kp_board* board, int32_t sheet, kp_sheet_info* out );
const char* kp_sch_sheet_name( const kp_board* board, int32_t sheet ); /**< "" for the root */
const char* kp_sch_sheet_page( const kp_board* board, int32_t sheet );
const char* kp_sch_sheet_file( const kp_board* board, int32_t sheet );
int32_t     kp_sch_sheet_for_item( const kp_board* board, int32_t sheet_item ); /**< child sheet, -1 */
int32_t     kp_sch_missing_count( const kp_board* board );
const char* kp_sch_missing_file( const kp_board* board, int32_t index );
/** Netlist of the whole schematic as text: "net name<TAB>ref:pin ref:pin\n" per net. */
const char* kp_sch_netlist( kp_board* board );

/*
 * On a schematic board the board functions describe the open sheet: kp_board_pick /
 * item_info / item_ranges / item_bounds work on its items (KP_ITEM_SCH_*), "footprints" are
 * its symbols and nets (1..count-1) are the nets of the whole hierarchy.
 */

/** Sheets on which a net has items; returns their number, writes at most max_out. */
int32_t kp_sch_net_sheets( const kp_board* board, int32_t net, int32_t* out, int32_t max_out );

/** Symbols of the whole hierarchy (for search): sheet and index within it, shown reference
 * ("U1A") and value. The strings stay valid while the board lives. */
int32_t kp_sch_symbol_count( const kp_board* board );
int32_t kp_sch_symbol_entry( const kp_board* board, int32_t i, int32_t* sheet, int32_t* index,
                             const char** reference, const char** value );

void kp_board_free( kp_board* board );

void        kp_board_stats( const kp_board* board, kp_stats* out );
const char* kp_board_string( const kp_board* board, int32_t key );
const char* kp_board_warning( const kp_board* board, int32_t index );

int32_t     kp_board_slot_count( const kp_board* board );
void        kp_board_slot_info( const kp_board* board, int32_t slot, kp_slot_info* out );
const char* kp_board_slot_name( const kp_board* board, int32_t slot );    /**< canonical */
const char* kp_board_slot_display( const kp_board* board, int32_t slot ); /**< user name */

int32_t kp_board_group_count( const kp_board* board );
void    kp_board_group( const kp_board* board, int32_t index, kp_group* out );

/**
 * The parts of a draw group. Together they are all its triangles in the order of the index buffer.
 * Returns how many there are (0: the group is not cut into parts); at most max_out are written.
 */
int32_t kp_board_group_parts( const kp_board* board, int32_t index, kp_mesh_part* out, int32_t max_out );

/**
 * What to draw of a group when the screen shows x0 .. x1, y0 .. y1 (mm) at zoom pixels per mm: runs of
 * the index buffer as pairs (first index, number of indices). Left out are parts that are off the
 * screen, and round ends that are smaller than half a pixel. Returns the number of runs; at most
 * max_runs pairs are written. Does not look at min_zoom. Works after kp_board_release_mesh too.
 */
int32_t kp_board_group_runs( const kp_board* board, int32_t index, double x0, double y0, double x1, double y1,
                             double zoom, uint32_t* out, int32_t max_runs );

/** Interleaved x,y floats in millimetres; count receives the number of floats. */
const float*    kp_board_vertices( const kp_board* board, size_t* count );
const uint32_t* kp_board_indices( const kp_board* board, size_t* count );

/** Free the vertex/index arrays once they have been uploaded to the GPU. */
void kp_board_release_mesh( kp_board* board );

void kp_board_bounds( const kp_board* board, double* min_x, double* min_y, double* max_x,
                      double* max_y );

/**
 * Items under (x, y) in millimetres, best first. slot_visible holds one byte per slot
 * (non-zero = visible); hidden_kinds has bit (1 << KP_KIND_x) set for hidden item kinds.
 * Returns the number of items written (at most max_out).
 */
int32_t kp_board_pick( const kp_board* board, double x, double y, double tolerance,
                       const uint8_t* slot_visible, int32_t slot_count, uint32_t hidden_kinds,
                       int32_t flipped, kp_item* out, int32_t max_out );

/** Centre of the nearest visible pad/via within tolerance. Returns 1 if found. */
int32_t kp_board_snap( const kp_board* board, double x, double y, double tolerance,
                       const uint8_t* slot_visible, int32_t slot_count, double* out_x, double* out_y );

/**
 * Description as "Title\nKey\tValue\n...". The pointer stays valid until the next call of
 * kp_board_item_info / kp_board_net_info on this board.
 */
const char* kp_board_item_info( kp_board* board, const kp_item* item );
const char* kp_board_net_info( kp_board* board, int32_t net );

/** Bounds of an item (or of a whole net when whole_net != 0). Returns 0 if empty. */
int32_t kp_board_item_bounds( const kp_board* board, const kp_item* item, int32_t whole_net,
                              double* min_x, double* min_y, double* max_x, double* max_y );

/**
 * Triangle ranges (in the index buffer) to highlight an item (a footprint: all its parts) or,
 * when whole_net != 0, every copper item of item->net. Returns the total number of ranges;
 * at most max_out are written (pass out = NULL to query the count).
 */
int32_t kp_board_item_ranges( kp_board* board, const kp_item* item, int32_t whole_net,
                              kp_range* out, int32_t max_out );

int32_t     kp_board_footprint_count( const kp_board* board );
const char* kp_board_footprint_ref( const kp_board* board, int32_t index );
const char* kp_board_footprint_value( const kp_board* board, int32_t index );
/** Schematic: a field of a symbol on the board's sheet as KiCad shows it ("" if it has none).
 *  The pointer stays valid until the next call on this board. */
const char* kp_board_symbol_field( kp_board* board, int32_t symbol, const char* name );
int32_t     kp_board_footprint_back( const kp_board* board, int32_t index );
int32_t     kp_board_net_count( const kp_board* board );
const char* kp_board_net_name( const kp_board* board, int32_t net );

int32_t kp_board_footprint_pose( const kp_board* board, int32_t index, double* x, double* y, double* angle );

/**
 * Translations for the core's messages and descriptions: pairs English -> current language.
 * Call once before loading boards (not concurrently with loading).
 */
void kp_set_translations( const char* const* keys, const char* const* values, int32_t count );

int32_t kp_board_footprint_pad_count( const kp_board* board, int32_t index );
int32_t kp_board_net_pad_count( const kp_board* board, int32_t net );

/** Width of a track or arc item (mm), 0 for other items. */
double  kp_board_track_width( const kp_board* board, const kp_item* item );
/** Via diameter and drill (mm). Returns 0 for a bad index. */
int32_t kp_board_via_geometry( const kp_board* board, int32_t index, double* size, double* drill );

/** Ratsnest: airwires as x1,y1,x2,y2 floats (count receives the number of floats). */
int32_t      kp_board_airwire_count( const kp_board* board );
const float* kp_board_airwires( const kp_board* board, size_t* count );

/* ------------------------------------------------------------------------------------------
 * Editing. A kp_doc holds the file text (lossless: unedited items are written back byte for
 * byte) with undo/redo. Boards are built from it with kp_board_load_doc; edits take the doc
 * and the board built from its current state, change only the doc, and the caller then
 * builds a fresh board. All functions return 1 on success, 0 on failure (message in error).
 * ------------------------------------------------------------------------------------------ */
typedef struct kp_doc kp_doc;

kp_doc*     kp_doc_create( const char* data, size_t length, char* error, size_t error_size );
void        kp_doc_free( kp_doc* doc );
kp_board*   kp_board_load_doc( kp_doc* doc, char* error, size_t error_size );
const char* kp_doc_text( kp_doc* doc, size_t* length ); /**< valid until the next call */
int32_t     kp_doc_modified( const kp_doc* doc );
void        kp_doc_mark_saved( kp_doc* doc );
/** Work recovered from an earlier session: modified until it is saved, also with nothing to undo. */
void        kp_doc_mark_unsaved( kp_doc* doc );
int32_t     kp_doc_can_undo( const kp_doc* doc );
int32_t     kp_doc_can_redo( const kp_doc* doc );
const char* kp_doc_undo_label( kp_doc* doc );
const char* kp_doc_redo_label( kp_doc* doc );
int32_t     kp_doc_undo( kp_doc* doc );
int32_t     kp_doc_redo( kp_doc* doc );
int32_t     kp_doc_board_current( const kp_doc* doc, const kp_board* board );

int32_t kp_edit_move_footprint( kp_doc* doc, const kp_board* board, int32_t footprint, double dx, double dy,
                                char* error, size_t error_size );
int32_t kp_edit_rotate_footprint( kp_doc* doc, const kp_board* board, int32_t footprint, double degrees,
                                  char* error, size_t error_size );
int32_t kp_edit_delete( kp_doc* doc, const kp_board* board, const kp_item* item, char* error, size_t error_size );
int32_t kp_edit_set_field( kp_doc* doc, const kp_board* board, int32_t footprint, const char* field,
                           const char* value, char* error, size_t error_size );
/** Reference and/or value (NULL = leave unchanged) in one undo step. */
int32_t kp_edit_set_ref_value( kp_doc* doc, const kp_board* board, int32_t footprint, const char* reference,
                               const char* value, char* error, size_t error_size );
int32_t kp_edit_set_track_width( kp_doc* doc, const kp_board* board, const kp_item* item, double width,
                                 char* error, size_t error_size );
int32_t kp_edit_set_via( kp_doc* doc, const kp_board* board, int32_t via, double size, double drill,
                         char* error, size_t error_size );

/** Add one track on a copper layer slot (net = net index, 0 = none). */
int32_t kp_edit_add_track( kp_doc* doc, const kp_board* board, double x1, double y1, double x2, double y2,
                           double width, int32_t slot, int32_t net, char* error, size_t error_size );
/** Add a through via. */
int32_t kp_edit_add_via( kp_doc* doc, const kp_board* board, double x, double y, double size, double drill,
                         int32_t net, char* error, size_t error_size );

/** Net index by name, or -1. */
int32_t kp_board_net_find( const kp_board* board, const char* name );
/** Board layer of a slot (-1 for virtual slots) and the slot of a board layer (-1 if none). */
int32_t kp_board_slot_layer( const kp_board* board, int32_t slot );
int32_t kp_board_layer_slot( const kp_board* board, int32_t layer );

/* ------------------------------------------------------------------------------------------
 * Pencil routing. A route is built from a stroke on a board, shown as a preview, and committed
 * to the document that board was built from.
 * ------------------------------------------------------------------------------------------ */
typedef struct kp_route kp_route;

enum
{
    KP_ANCHOR_NONE = 0,
    KP_ANCHOR_PAD = 1,
    KP_ANCHOR_VIA = 2,
    KP_ANCHOR_TRACK_END = 3,
    KP_ANCHOR_TRACK_MID = 4
};

typedef struct
{
    int32_t ok;             /**< geometry was produced */
    int32_t blocked;        /**< must not be committed (see kp_route_message) */
    int32_t net;
    int32_t start_kind;     /**< KP_ANCHOR_* */
    int32_t end_kind;
    int32_t start_via;      /**< a via is added at the start / end (layer change) */
    int32_t end_via;
    int32_t shorts;         /**< touches copper of another net */
    int32_t too_close;      /**< closer than the clearance to another net */
    int32_t track_count;
    int32_t via_count;
    int32_t conflict_count;
    double  length;         /**< total track length, mm (a pair: of net) */
    int32_t shoved_lines;   /**< other nets' track runs pushed aside */
    int32_t shoved_tracks;  /**< board tracks they replace */
    int32_t partner;        /**< a pair: the other net, else 0 */
    double  partner_length; /**< and the length of its new tracks, mm */
    double  width;          /**< of its tracks, and between them (a pair), mm */
    double  gap;
} kp_route_info;

/** xy = x0,y0,x1,y1,... in mm. Distances in mm. shove: push other nets' tracks in the way aside.
 *  A width or via_size of 0 is that of the track's net class, with a clearance below 0 every net, pad
 *  and footprint keeps its own (kp_board_set_rules). */
kp_route* kp_route_build( kp_board* board, const float* xy, int32_t point_count, int32_t slot, double width,
                          double tolerance, double snap_radius, double via_size, double via_drill,
                          double clearance, int32_t shove );
/** The same for both tracks of the differential pair the stroke begins or ends on, gap apart: the stroke
 *  is the middle of the pair. A width or gap of 0 or a clearance below 0 is that of the pair's net class
 *  (kp_board_set_rules). */
kp_route* kp_route_build_pair( kp_board* board, const float* xy, int32_t point_count, int32_t slot, double width,
                               double gap, double tolerance, double snap_radius, double via_size, double via_drill,
                               double clearance, int32_t shove );
/** The project's design rules for the two above (.kicad_pro and .kicad_dru texts, NULL = none); the board
 *  keeps them. A size the custom rules ask for (opt) comes before that of the net class. */
void         kp_board_set_rules( kp_board* board, const char* project_json, size_t project_length, const char* dru,
                                 size_t dru_length );
void         kp_route_free( kp_route* route );
void         kp_route_get_info( const kp_route* route, kp_route_info* out );
const char*  kp_route_message( const kp_route* route ); /**< empty if none */
const float* kp_route_tracks( const kp_route* route, size_t* count );    /**< x1,y1,x2,y2 per track */
const float* kp_route_vias( const kp_route* route, size_t* count );      /**< x,y,diameter per via */
const float* kp_route_conflicts( const kp_route* route, size_t* count ); /**< x,y,shorts(0/1) each */
const float* kp_route_anchors( const kp_route* route, size_t* count );   /**< x,y of start and end (a pair: of each track) */
/** Pushed tracks at their new place: x1,y1,x2,y2,width per segment (the old ones go on commit). */
const float* kp_route_shoved( const kp_route* route, size_t* count );
/** Board track indices the pushed tracks replace. */
const int32_t* kp_route_shoved_old( const kp_route* route, size_t* count );
int32_t      kp_edit_add_route( kp_doc* doc, const kp_board* board, const kp_route* route, char* error,
                                size_t error_size );

/* ------------------------------------------------------------------------------------------
 * Length tuning: meanders on a line until its net has the wanted length (KiCad's tuning pattern).
 * ------------------------------------------------------------------------------------------ */
typedef struct kp_tuner kp_tuner;

enum
{
    KP_TUNE_SINGLE = 0, /**< one track to a length */
    KP_TUNE_SKEW = 1,   /**< the shorter track of a differential pair to the length of the other */
    KP_TUNE_PAIR = 2    /**< both tracks of a pair together to a length */
};

typedef struct
{
    double  target;         /**< length of the net afterwards (a pair: of the longer one), mm */
    double  min_amplitude;  /**< height of a bump over the line, mm */
    double  max_amplitude;
    double  spacing;        /**< between neighbouring legs, middle to middle, mm */
    int32_t corner_percent; /**< corner radius, 100 = half the spacing */
    int32_t side;           /**< 0 = both sides in turn, 1 = right of the line, -1 = left */
} kp_tune_options;

typedef struct
{
    int32_t ok;          /**< there is something to write */
    int32_t reached;     /**< the net gets exactly the wanted length */
    int32_t net;
    int32_t has_pattern; /**< the item belongs to a pattern, which is made anew */
    int32_t bumps;
    double  length_now;
    double  length_straight; /**< without the pattern */
    double  length_new;
    int32_t mode;        /**< KP_TUNE_*; that of the pattern if the item belongs to one */
    int32_t partner;     /**< the other net of the pair the net is one of, 0 = none */
    double  partner_now;
    double  partner_new;
} kp_tune_info;

/** Tuner for a track (or a track or arc of a tuning pattern); rules as in kp_board_drc_rules, for the
 *  clearances. NULL with the reason in error if the item cannot be tuned. The board must outlive it. */
kp_tuner*    kp_tuner_create( const kp_board* board, int32_t item_type, int32_t item_index, int32_t mode,
                              const char* project_json, size_t project_length, const char* dru, size_t dru_length,
                              char* error, size_t error_size );
void         kp_tuner_free( kp_tuner* tuner );
/** Sizes that suit the line; target = the length now, for KP_TUNE_SKEW that of the other track. */
void         kp_tuner_defaults( const kp_tuner* tuner, kp_tune_options* out );
/** Plan meanders; the result stays in the tuner until the next plan. */
void         kp_tuner_plan( kp_tuner* tuner, const kp_tune_options* options, kp_tune_info* out );
/** Plan the plain line in place of the pattern. */
void         kp_tuner_straighten( kp_tuner* tuner, kp_tune_info* out );
const char*  kp_tuner_message( const kp_tuner* tuner );               /**< what is wrong with the plan, "" = nothing */
/** x,y per point of the planned line; second: that of the other track of a pair (count 0 without one). */
const float* kp_tuner_path( const kp_tuner* tuner, int32_t second, size_t* count );
/** x,y per point of the plain line there. */
const float* kp_tuner_line( const kp_tuner* tuner, int32_t second, size_t* count );
double       kp_tuner_width( const kp_tuner* tuner );
int32_t      kp_edit_apply_tune( kp_doc* doc, const kp_board* board, const kp_tuner* tuner, char* error,
                                 size_t error_size );

typedef struct
{
    double  tracks;     /**< mm; a track's end in a pad counts straight to the pad's middle */
    double  vias;       /**< height of the vias between the layers they join */
    double  pad_to_die; /**< inside the packages */
    int32_t via_count;
} kp_net_length;

/** Length of a net as KiCad's length and skew rules count it; the sum of the three parts. */
double       kp_board_net_length( const kp_board* board, int32_t net, kp_net_length* out );

/* ------------------------------------------------------------------------------------------
 * Design rule check.
 * ------------------------------------------------------------------------------------------ */
typedef struct kp_drc kp_drc;

enum
{
    KP_SEVERITY_ERROR = 0,
    KP_SEVERITY_WARNING = 1
};

enum
{
    KP_RULES_DEFAULTS = 0, /**< KiCad's defaults */
    KP_RULES_BOARD = 1,    /**< from the board file (KiCad 4/5) */
    KP_RULES_PROJECT = 2   /**< from the .kicad_pro */
};

typedef struct
{
    int32_t code;     /**< check, see kp_drc_key() */
    int32_t severity; /**< KP_SEVERITY_* */
    double  x, y;     /**< marker position, mm */
    int32_t layer_slot; /**< slot of the layer, -1 if not layer specific */
    kp_item a, b;     /**< items involved (type KP_ITEM_NONE when absent) */
    double  actual;   /**< measured value in mm, -1 = n/a */
    double  required; /**< rule value in mm, -1 = n/a */
} kp_drc_item;

/** Run the checks. project_json: the .kicad_pro text next to the board, or NULL. */
kp_drc*     kp_board_drc( const kp_board* board, const char* project_json, size_t project_length );
/** Same, listing every problem of each track instead of the first one per track and layer. */
kp_drc*     kp_board_drc_all( const kp_board* board, const char* project_json, size_t project_length );
/** YH0: with the project's custom rules (the .kicad_dru text, NULL = none): track width, via
 *  diameter and hole size rules replace the board minimums where they match; rules Netloom
 *  does not apply are named in kp_drc_note. all = like kp_board_drc_all. */
kp_drc*     kp_board_drc_rules( const kp_board* board, const char* project_json, size_t project_length,
                                const char* dru, size_t dru_length, int32_t all );
void        kp_drc_free( kp_drc* drc );
int32_t     kp_drc_count( const kp_drc* drc );
void        kp_drc_get( const kp_drc* drc, int32_t index, kp_drc_item* out );
const char* kp_drc_message( const kp_drc* drc, int32_t index ); /**< translated one-line description */
int32_t     kp_drc_error_count( const kp_drc* drc );
int32_t     kp_drc_warning_count( const kp_drc* drc );
int32_t     kp_drc_rules_source( const kp_drc* drc ); /**< KP_RULES_* */
const char* kp_drc_note( const kp_drc* drc );         /**< e.g. why the project file was not used */
double      kp_drc_ms( const kp_drc* drc );           /**< run time */
int32_t     kp_drc_code_count( void );
const char* kp_drc_key( int32_t code );               /**< KiCad name, e.g. "clearance" */
const char* kp_drc_title( int32_t code );             /**< translated title */

/* ------------------------------------------------------------------------------------------
 * Fabrication outputs: Gerbers, drill files, BOM and placement, and a zip of them.
 * ------------------------------------------------------------------------------------------ */
typedef struct kp_fab kp_fab;

/** date: ISO 8601 (written into the files), may be NULL. */
kp_fab*     kp_board_fab( const kp_board* board, const char* base_name, const char* date, int32_t use_aux_origin );

/** For a board house: KP_FAB_GENERIC is kp_board_fab; JLCPCB / PCBWay write Protel Gerber
 *  extensions and the house's own BOM and placement (CPL) files instead of the generic ones. */
enum { KP_FAB_GENERIC = 0, KP_FAB_JLCPCB = 1, KP_FAB_PCBWAY = 2 };
kp_fab*     kp_board_fab_preset( const kp_board* board, const char* base_name, const char* date, int32_t use_aux_origin,
                                 int32_t preset );
void        kp_fab_free( kp_fab* fab );
int32_t     kp_fab_ok( const kp_fab* fab );
int32_t     kp_fab_file_count( const kp_fab* fab );
const char* kp_fab_file_name( const kp_fab* fab, int32_t index );
const char* kp_fab_file_kind( const kp_fab* fab, int32_t index ); /**< gerber, drill, bom, positions */
const char* kp_fab_file_data( const kp_fab* fab, int32_t index, size_t* length );
const char* kp_fab_zip( kp_fab* fab, size_t* length );           /**< all files, built on first call */
const char* kp_fab_zip_board( kp_fab* fab, size_t* length );     /**< Gerber + drill files only (PCB upload) */
int32_t     kp_fab_warning_count( const kp_fab* fab );
const char* kp_fab_warning( const kp_fab* fab, int32_t index );

/* ------------------------------------------------------------------------------------------
 * Bill of materials of a schematic, over all its sheets, with KiCad's rules: the units of a part count
 * once; power symbols and what the symbol or its sheet excludes from the BOM are left out.
 * ------------------------------------------------------------------------------------------ */
typedef struct kp_bom kp_bom;

/** group: equal parts on one line; exclude_dnp: without the parts marked "do not populate"; ranges:
 *  "R1-R7" for three or more in a row. NULL when the board is no schematic. */
kp_bom*     kp_sch_bom( const kp_board* schematic, int32_t group, int32_t exclude_dnp, int32_t ranges );
void        kp_bom_free( kp_bom* bom );
int32_t     kp_bom_part_count( const kp_bom* bom );        /**< the quantities of all lines */
int32_t     kp_bom_dnp_count( const kp_bom* bom );         /**< marked "do not populate", also when left out */
int32_t     kp_bom_unannotated_count( const kp_bom* bom ); /**< references that still end in "?" */
int32_t     kp_bom_line_count( const kp_bom* bom );
const char* kp_bom_line_references( const kp_bom* bom, int32_t line );
/** One part of a line (0 ... quantity - 1): its reference, its sheet and its symbol there. */
const char* kp_bom_line_part( const kp_bom* bom, int32_t line, int32_t index, int32_t* sheet, int32_t* symbol );
const char* kp_bom_line_value( const kp_bom* bom, int32_t line );
const char* kp_bom_line_footprint( const kp_bom* bom, int32_t line ); /**< with the library's name */
int32_t     kp_bom_line_quantity( const kp_bom* bom, int32_t line );
int32_t     kp_bom_line_dnp( const kp_bom* bom, int32_t line );
/** The user's own fields that hold something in some part, e.g. "MPN". */
int32_t     kp_bom_field_count( const kp_bom* bom );
const char* kp_bom_field_name( const kp_bom* bom, int32_t field );
const char* kp_bom_line_field( const kp_bom* bom, int32_t line, int32_t field );
/** KiCad's columns (Refs, Value, Footprint, Qty, DNP), then those fields. */
const char* kp_bom_csv( const kp_bom* bom, size_t* length );

/* ------------------------------------------------------------------------------------------
 * Page settings: paper and title block, of a board or of the open sheet of a schematic.
 * ------------------------------------------------------------------------------------------ */
enum
{
    KP_PAGE_PAPER = 0, /**< "A4", ..., "User" = its own width and height */
    KP_PAGE_TITLE = 1,
    KP_PAGE_DATE = 2,
    KP_PAGE_REVISION = 3,
    KP_PAGE_COMPANY = 4,
    KP_PAGE_COMMENT1 = 5, /**< up to 9 comments */
    KP_PAGE_TEXT_COUNT = 14
};

const char* kp_board_page_text( const kp_board* board, int32_t text );
/** Page size in mm as it lies. */
void        kp_board_page_size( const kp_board* board, double* width, double* height );

/** The paper names to choose from; NULL after the last. */
const char* kp_paper_name( int32_t index );
/** Size of a paper lying on its long side; 0 for "User" and unknown names. */
int32_t     kp_paper_size( const char* name, double* width, double* height );

/** Change them in the file, one undo step. texts: KP_PAGE_TEXT_COUNT strings, NULL = as it is;
 *  width, height (mm, as the page lies): for "User", else height > width means portrait. */
int32_t     kp_edit_set_page( kp_doc* doc, const kp_board* board, const char* const* texts, double width, double height,
                              char* error, size_t error_size );

/** The .kicad_pro and .kicad_wks files of a board's project, for the border and title block of its
 *  PDF pages. name: the board file's name in the project. Schematics take these files from their
 *  own list (kp_board_load_sch, kp_sch_doc_create: after the schematic files). */
void        kp_board_set_project( kp_board* board, const kp_fab_input* files, const char* name );
/** The drawing sheet file the project sets, "" = KiCad's default. */
const char* kp_board_drawing_sheet( const kp_board* board );
/** Why that file is not used, "" when it is. */
const char* kp_board_drawing_sheet_note( const kp_board* board );

/* ------------------------------------------------------------------------------------------
 * PDF output: schematic sheets, or board layers true to scale. Lines, not pictures; the texts can
 * be searched.
 * ------------------------------------------------------------------------------------------ */
typedef struct kp_pdf kp_pdf;

enum { KP_PDF_HOLES_NONE = 0, KP_PDF_HOLES_MARKS = 1, KP_PDF_HOLES_ACTUAL = 2 };

typedef struct
{
    int32_t     color;    /**< 0 = black on white */
    int32_t     frame;    /**< border and title block; 2 = boards: KiCad's place on the page, no border */
    int32_t     holes;    /**< boards: KP_PDF_HOLES_* (marks = small dots for drilling by hand) */
    int32_t     mirror;   /**< boards: left-right */
    int32_t     negative; /**< boards: light copper on black */
    double      scale;    /**< boards: 1 = true size, 0 = as large as the page allows */
    const char* paper;    /**< boards without a frame: "A4", "A3", "USLetter", ...; NULL = A4 */
    const char* title;    /**< document title, NULL = from the title block or the file name */
    const char* date;     /**< ISO 8601 creation date, may be NULL */
} kp_pdf_options;

/** Schematic boards: the whole hierarchy, a page per sheet (sheet -1), or one sheet. */
kp_pdf*     kp_sch_pdf( const kp_board* board, int32_t sheet, const kp_pdf_options* options, char* error,
                        size_t error_size );
/** Boards: pages of layer names, e.g. "B.Cu,Edge.Cuts;~F.Cu,Edge.Cuts", painted in that order; a
 *  page that starts with ~ is mirrored (against the mirror option). */
kp_pdf*     kp_board_pdf( const kp_board* board, const char* base_name, const char* pages, const kp_pdf_options* options,
                          char* error, size_t error_size );
void        kp_pdf_free( kp_pdf* pdf );
const char* kp_pdf_data( const kp_pdf* pdf, size_t* length );
int32_t     kp_pdf_note_count( const kp_pdf* pdf );
const char* kp_pdf_note( const kp_pdf* pdf, int32_t index ); /**< e.g. a larger page was needed */

/* ------------------------------------------------------------------------------------------
 * STEP output for mechanical CAD: the bare board with exact holes and its parts, as an assembly in
 * millimetres; Z = 0 is the back of the board.
 * ------------------------------------------------------------------------------------------ */
typedef struct kp_step kp_step;
struct kp_scene3d;

enum { KP_STEP_PARTS_NONE = 0, KP_STEP_PARTS_BOXES = 1, KP_STEP_PARTS_MODELS = 2 };
enum { KP_STEP_ORIGIN_CENTRE = 0, KP_STEP_ORIGIN_DRILL = 1, KP_STEP_ORIGIN_PAGE = 2 };

typedef struct
{
    int32_t     parts;     /**< KP_STEP_PARTS_* */
    int32_t     origin;    /**< KP_STEP_ORIGIN_*: the middle of the board, the drill origin, the sheet's corner */
    int32_t     via_holes; /**< also the holes of vias that go through the board */
    const char* date;      /**< ISO 8601, may be NULL */
} kp_step_options;

/** scene: made by kp_scene3d_build for this board, its meshes not released; NULL = no parts. May take
 *  a few seconds: not on the main thread. */
kp_step*    kp_board_step( const kp_board* board, const struct kp_scene3d* scene, const char* base_name,
                           const kp_step_options* options, char* error, size_t error_size );
void        kp_step_free( kp_step* step );
const char* kp_step_data( const kp_step* step, size_t* length );
int32_t     kp_step_note_count( const kp_step* step );
const char* kp_step_note( const kp_step* step, int32_t index ); /**< e.g. parts without a model */

const char* kp_core_version( void );

/* ------------------------------------------------------------------------------------------
 * Schematic editing. A kp_sch_doc holds the files of a schematic project (lossless: unedited
 * items are written back byte for byte) with one undo history across them. Boards for its
 * sheets come from kp_sch_doc_board; edits take the doc and a board built from its current
 * state (refused when the board is stale), change only the doc, and the caller then builds a
 * fresh board. Items are those kp_board_pick reports on that board (KP_ITEM_SCH_*); a pin
 * stands for its symbol and a sheet pin for its sheet, except when deleting. Coordinates are
 * mm on the sheet. All edit functions return 1 on success, 0 on failure (message in error).
 * ------------------------------------------------------------------------------------------ */
typedef struct kp_sch_doc kp_sch_doc;

/** Label kinds for kp_sch_edit_add_label. */
enum
{
    KP_SCH_LABEL_LOCAL = 0,
    KP_SCH_LABEL_GLOBAL = 1,
    KP_SCH_LABEL_HIERARCHICAL = 2
};

/** What an end of a routed wire attaches to (kp_sch_edit_route). */
enum
{
    KP_SCH_ANCHOR_NONE = 0, /**< a grid point */
    KP_SCH_ANCHOR_PIN = 1,
    KP_SCH_ANCHOR_WIRE_END = 2,
    KP_SCH_ANCHOR_WIRE = 3, /**< a point inside a wire */
    KP_SCH_ANCHOR_LABEL = 4,
    KP_SCH_ANCHOR_JUNCTION = 5,
    KP_SCH_ANCHOR_SHEET_PIN = 6,
    KP_SCH_ANCHOR_BUS_ENTRY = 7
};

/** files: the root sheet and its sub-sheet files (as for kp_board_load_sch). */
kp_sch_doc* kp_sch_doc_create( const kp_fab_input* files, int32_t root, char* error, size_t error_size );
void        kp_sch_doc_free( kp_sch_doc* doc );
/** A board for one sheet of the current state (sheets of one state share the parsed schematic). */
kp_board*   kp_sch_doc_board( kp_sch_doc* doc, int32_t sheet, char* error, size_t error_size );
int32_t     kp_sch_doc_board_current( const kp_sch_doc* doc, const kp_board* board );
int32_t     kp_sch_doc_file_count( const kp_sch_doc* doc );
const char* kp_sch_doc_file_name( const kp_sch_doc* doc, int32_t file );
const char* kp_sch_doc_file_text( kp_sch_doc* doc, int32_t file, size_t* length ); /**< valid until the next call */
int32_t     kp_sch_doc_file_modified( const kp_sch_doc* doc, int32_t file );
int32_t     kp_sch_doc_modified( const kp_sch_doc* doc );                /**< any file */
void        kp_sch_doc_mark_saved( kp_sch_doc* doc, int32_t file );     /**< file -1 = all files */
void        kp_sch_doc_mark_unsaved( kp_sch_doc* doc, int32_t file );   /**< see kp_doc_mark_unsaved */
int32_t     kp_sch_doc_can_undo( const kp_sch_doc* doc );
int32_t     kp_sch_doc_can_redo( const kp_sch_doc* doc );
const char* kp_sch_doc_undo_label( kp_sch_doc* doc );
const char* kp_sch_doc_redo_label( kp_sch_doc* doc );
int32_t     kp_sch_doc_undo( kp_sch_doc* doc );
int32_t     kp_sch_doc_redo( kp_sch_doc* doc );

/** Move items; with drag, wires on their connection points follow (bent where needed). */
int32_t kp_sch_edit_move( kp_sch_doc* doc, const kp_board* board, const kp_item* items, int32_t count, double dx,
                          double dy, int32_t drag, char* error, size_t error_size );
/** Rotate a symbol or label 90 degrees counter-clockwise (KiCad's R). */
int32_t kp_sch_edit_rotate( kp_sch_doc* doc, const kp_board* board, const kp_item* item, char* error,
                            size_t error_size );
/** Mirror a symbol or label: mirror_x = 1 flips top and bottom (KiCad's X), 0 left and right (Y). */
int32_t kp_sch_edit_mirror( kp_sch_doc* doc, const kp_board* board, const kp_item* item, int32_t mirror_x,
                            char* error, size_t error_size );
int32_t kp_sch_edit_delete( kp_sch_doc* doc, const kp_board* board, const kp_item* items, int32_t count,
                            char* error, size_t error_size );
/** Set an existing field of symbol (index on the board's sheet); "Reference" is per sheet. */
int32_t kp_sch_edit_set_field( kp_sch_doc* doc, const kp_board* board, int32_t symbol, const char* name,
                               const char* value, char* error, size_t error_size );
int32_t kp_sch_edit_set_label_text( kp_sch_doc* doc, const kp_board* board, int32_t label, const char* text,
                                    char* error, size_t error_size );
/** Paper and title block of the open sheet, as kp_edit_set_page. all_sheets: what is changed here is
 *  changed on every sheet. */
int32_t kp_sch_edit_set_page( kp_sch_doc* doc, const kp_board* board, const char* const* texts, double width,
                              double height, int32_t all_sheets, char* error, size_t error_size );
/** A wire polyline, xy = x0,y0,x1,y1,...; splits wires its ends land on, adds junctions. */
int32_t kp_sch_edit_add_wire( kp_sch_doc* doc, const kp_board* board, const double* xy, int32_t point_count,
                              char* error, size_t error_size );
/** kind: KP_SCH_LABEL_*; angle: 0 = text right of the anchor, 90 up, 180 left, 270 down. */
/** The same for a bus. */
int32_t kp_sch_edit_add_bus( kp_sch_doc* doc, const kp_board* board, const double* xy, int32_t point_count,
                             char* error, size_t error_size );
/** The slanted piece between a bus and a wire; (dx, dy) leads from (x, y) to its other end. */
int32_t kp_sch_edit_add_bus_entry( kp_sch_doc* doc, const kp_board* board, double x, double y, double dx, double dy,
                                   char* error, size_t error_size );
/** Nets carried by a bus (a KP_ITEM_SCH_WIRE): the number of names, 0 when it has no name on this sheet,
 *  -1 when the line is no bus. */
int32_t     kp_sch_bus_net_count( const kp_board* board, int32_t wire );
/** Valid until the next call. */
const char* kp_sch_bus_net( const kp_board* board, int32_t wire, int32_t index );
/** Take nets out of a bus, side by side: entry, short wire and label at free places of the bus near (x, y).
 *  nets: one per line; side_x, side_y: < 0 = the entries go left / up. One undo step. */
int32_t kp_sch_edit_unfold_bus( kp_sch_doc* doc, const kp_board* board, int32_t wire, double x, double y,
                                const char* nets, int32_t side_x, int32_t side_y, char* error, size_t error_size );

/** Add a sub-sheet (files of KiCad 8 and later). file: a file of the project to use again; NULL or empty = a
 *  new, empty one named after the sheet: it joins the document's files, and undo takes it out again. */
int32_t kp_sch_edit_add_sheet( kp_sch_doc* doc, const kp_board* board, double x, double y, double width,
                               double height, const char* name, const char* file, char* error, size_t error_size );
int32_t kp_sch_edit_set_sheet_name( kp_sch_doc* doc, const kp_board* board, int32_t sheet, const char* name,
                                    char* error, size_t error_size );
/** Hierarchical labels inside a sub-sheet that have no pin on its box yet. */
int32_t kp_sch_sheet_missing_pins( const kp_board* board, int32_t sheet );
/** Give each of them a pin; added (may be NULL) receives how many. */
int32_t kp_sch_edit_import_sheet_pins( kp_sch_doc* doc, const kp_board* board, int32_t sheet, int32_t* added,
                                       char* error, size_t error_size );
/** Text of a label; valid until the next call. */
const char* kp_sch_label_text( const kp_board* board, int32_t label );
/** Direction of a global or hierarchical label: 0 input, 1 output, 2 bidirectional, 3 tri-state, 4 passive. */
int32_t kp_sch_label_shape( const kp_board* board, int32_t label ); /**< -1 = it has none */
int32_t kp_sch_edit_set_label_shape( kp_sch_doc* doc, const kp_board* board, int32_t label, int32_t shape,
                                     char* error, size_t error_size );

int32_t kp_sch_edit_add_label( kp_sch_doc* doc, const kp_board* board, double x, double y, const char* text,
                               int32_t kind, int32_t angle, char* error, size_t error_size );
int32_t kp_sch_edit_add_no_connect( kp_sch_doc* doc, const kp_board* board, double x, double y, char* error,
                                    size_t error_size );
/**
 * Place a library symbol (KiCad 8 and later files). symbol: the text kp_symlib_symbol or
 * kp_libpack_symbol gave; library: the library's name in KiCad ("Device"), may be ""; angle: 0,
 * 90, 180 or 270; find_place: 1 = the free place nearest to x, y is taken, so that parts do not come to lie on
 * each other; reference: NULL or "" for the next free number. placed (may be NULL) receives
 * the reference.
 */
int32_t kp_sch_edit_add_symbol( kp_sch_doc* doc, const kp_board* board, const char* library, const char* symbol,
                                size_t length, int32_t unit, double x, double y, int32_t find_place,
                                int32_t angle, const char* reference, char* placed, size_t placed_size, char* error,
                                size_t error_size );
int32_t kp_sch_edit_add_junction( kp_sch_doc* doc, const kp_board* board, double x, double y, char* error,
                                  size_t error_size );
/** Number the symbols of the whole schematic like KiCad's Annotate Schematic. order: 0 = by X
 *  position (KiCad's default), 1 = by Y; reset: 0 keeps existing references and numbers only
 *  unannotated ones ("R?", "U?A"), 1 renumbers all. changed (may be NULL) receives how many
 *  references changed. One undo step; if every symbol already has its number, returns 1 with
 *  changed = 0 and no undo step. */
int32_t kp_sch_edit_annotate( kp_sch_doc* doc, const kp_board* board, int32_t order, int32_t reset,
                              int32_t* changed, char* error, size_t error_size );
/**
 * Pencil preview (no change): a stroke (xy pairs) as an orthogonal wire with at most two bends.
 * The ends snap to connection points within snap_radius, else to the grid (mm, 0 = 1.27).
 * Returns the number of points (0 = no wire; at most 4), writes at most max_points of them to
 * out_xy and what the ends attach to (KP_SCH_ANCHOR_*). Pass the points to kp_sch_edit_add_wire.
 */
int32_t kp_sch_edit_route( const kp_board* board, const double* xy, int32_t point_count, double grid,
                           double snap_radius, double* out_xy, int32_t max_points, int32_t* start_kind,
                           int32_t* end_kind );
/**
 * Where a tap lands for a label, no-connect flag or junction: the nearest connection point (pin,
 * wire end, junction ...) within snap_radius, else a grid point on a nearby wire, else the grid
 * (mm, 0 = 1.27). Writes the point; returns its KP_SCH_ANCHOR_* kind, -1 if the board is not a
 * schematic sheet.
 */
int32_t kp_sch_snap( const kp_board* board, double x, double y, double grid, double snap_radius, double* out_x,
                     double* out_y );

/* ------------------------------------------------------------------------------------------
 * Phase 7: update PCB from schematic (KiCad's "Update PCB from Schematic" with its default
 * options). The plan compares the schematic's symbols and nets with a board; applying it
 * changes references, values, symbol associations, footprint fields, fabrication attributes
 * (do not place, exclude from BOM / position files), pad nets, pin functions and pin types,
 * the nets of tracks, vias and zones that follow their pads, and net declarations of the
 * board's document in ONE undo step. Missing footprints are added once the app hands over
 * their library files (kp_pcb_update_set_footprint); footprints are neither replaced nor
 * deleted. What only needs a look (footprints without symbol, other footprint library ids,
 * tracks that stay on a net while touching pads now on another net) is reported.
 * ------------------------------------------------------------------------------------------ */
typedef struct kp_pcb_update kp_pcb_update;

enum
{
    KP_UPDATE_MATCH_REFERENCE = 1,   /**< footprint matched through its reference, not its symbol path */
    KP_UPDATE_REFERENCE = 2,         /**< reference designator changes */
    KP_UPDATE_VALUE = 3,             /**< value changes */
    KP_UPDATE_ASSOCIATION = 4,       /**< the footprint's symbol path changes */
    KP_UPDATE_FOOTPRINT_DIFFERS = 5, /**< footprint library id differs from the symbol's (report only) */
    KP_UPDATE_CONNECT = 6,           /**< a pad gets a net */
    KP_UPDATE_RECONNECT = 7,         /**< a pad moves to another net */
    KP_UPDATE_DISCONNECT = 8,        /**< a pad loses its net */
    KP_UPDATE_NO_PIN = 9,            /**< a pad has no pin in the symbol (warning) */
    KP_UPDATE_NET_ADD = 10,          /**< a net is added */
    KP_UPDATE_NET_RENAME = 11,       /**< a net is renamed in place, its tracks, vias and zones follow */
    KP_UPDATE_NET_REMOVE = 12,       /**< an unused net declaration is removed */
    KP_UPDATE_NET_ITEMS_STAY = 13,   /**< tracks, vias and zones stay on a net whose pads moved (report only) */
    KP_UPDATE_NET_KEPT = 14,         /**< a net without pads is kept because items still use it (warning) */
    KP_UPDATE_MISSING_FOOTPRINT = 15,/**< a symbol has no footprint on the board (report only) */
    KP_UPDATE_EXTRA_FOOTPRINT = 16,  /**< a footprint has no symbol, it is kept (report only) */
    KP_UPDATE_INCOMPLETE = 17,       /**< the schematic is incomplete (sub-sheets missing), nothing is applied */
    KP_UPDATE_ITEMS_RECONNECT = 18,  /**< tracks and vias move to another net with their pads */
    KP_UPDATE_ZONE_RECONNECT = 19,   /**< a zone on a net the schematic no longer has moves to another net */
    KP_UPDATE_FIELDS = 20,           /**< footprint fields (datasheet, description, user fields) change */
    KP_UPDATE_ATTRIBUTE = 21,        /**< 'do not place', 'exclude from BOM' or 'exclude from position files' changes */
    KP_UPDATE_PIN_FUNCTIONS = 22,    /**< pad pin functions / pin types change */
    KP_UPDATE_ADD_FOOTPRINT = 23     /**< a missing footprint is added from its library */
};

enum
{
    KP_UPDATE_ACTION = 0,  /**< applied by the update */
    KP_UPDATE_INFO = 1,    /**< report only */
    KP_UPDATE_WARNING = 2  /**< report only, needs a look */
};

typedef struct
{
    int32_t symbols;              /**< symbols that go to the board */
    int32_t footprints;           /**< footprints on the board */
    int32_t matched_by_path;
    int32_t matched_by_reference;
    int32_t reference_changes;
    int32_t value_changes;
    int32_t association_changes;
    int32_t footprint_differs;
    int32_t pads_connected;       /**< pads that get a net */
    int32_t pads_reconnected;
    int32_t pads_disconnected;
    int32_t nets_added;
    int32_t nets_renamed;
    int32_t nets_removed;
    int32_t missing_footprints;
    int32_t extra_footprints;
    int32_t nets_with_items_left; /**< nets whose tracks, vias or zones stay although pads moved */
    int32_t warnings;
    int32_t changes;              /**< edits an update makes; 0 = the board is up to date */
    int32_t incomplete;           /**< 1 = sub-sheet files are missing, the update is refused */
    int32_t items_reconnected;    /**< tracks, arcs and vias that move to another net */
    int32_t zones_reconnected;
    int32_t field_updates;        /**< footprints whose fields change */
    int32_t attribute_changes;    /**< fabrication attributes added or removed */
    int32_t pin_updates;          /**< pads whose pin function or pin type changes */
    int32_t footprints_added;     /**< missing footprints added from their libraries */
} kp_pcb_update_counts;

typedef struct
{
    int32_t kind;      /**< KP_UPDATE_* */
    int32_t severity;  /**< KP_UPDATE_ACTION, _INFO or _WARNING */
    int32_t footprint; /**< board footprint index the line is about, -1 = none */
} kp_pcb_update_line;

/** Compare a schematic (kp_board_load_sch) with a board. NULL if either is the wrong kind. */
kp_pcb_update* kp_sch_pcb_plan( const kp_board* schematic, const kp_board* board );
void        kp_pcb_update_free( kp_pcb_update* update );
void        kp_pcb_update_get_counts( const kp_pcb_update* update, kp_pcb_update_counts* out );
int32_t     kp_pcb_update_count( const kp_pcb_update* update );
void        kp_pcb_update_get( const kp_pcb_update* update, int32_t index, kp_pcb_update_line* out );
const char* kp_pcb_update_text( const kp_pcb_update* update, int32_t index ); /**< translated, one line */

/** Plan and apply in one undo step ("Update PCB from schematic"). board: the document's current
 *  board view. Returns 0 with an error if there is nothing to change or the update is refused. */
int32_t kp_edit_update_from_schematic( kp_doc* doc, const kp_board* board, const kp_board* schematic, char* error,
                                       size_t error_size );

/* ------------------------------------------------------------------------------------------
 * Phase 8: boards from scratch. A new board document (KiCad 10 format), a board outline on
 * Edge.Cuts, footprint library tables and footprints placed from library files (.kicad_mod
 * text; the app reads the files). Placing works on KiCad 8, 9 and 10 boards.
 */
kp_doc* kp_doc_create_new_board( int32_t copper_layers, char* error, size_t error_size );

/** 1 while nothing is on the board, or on any sheet of the schematic. */
int32_t kp_board_is_blank( const kp_board* board );
/** The copper layers (2..32) and a width x height mm outline in the middle of the page, for a board that is
 *  still blank; one undo step. */
int32_t kp_edit_start_board( kp_doc* doc, const kp_board* board, int32_t copper_layers, double width, double height,
                             char* error, size_t error_size );

/** Board outline: 2 points (x0 y0 x1 y1) = rectangle, 3 or more = closed polygon. */
int32_t kp_edit_add_outline( kp_doc* doc, const kp_board* board, const double* xy, int32_t point_count,
                             char* error, size_t error_size );

/** Place a library footprint (front side). fpid "Lib:Name" (NULL = the name in the file);
 *  reference / value NULL or "" = keep the library's. */
int32_t kp_edit_add_footprint( kp_doc* doc, const kp_board* board, const char* lib_text, size_t lib_length,
                               const char* fpid, double x, double y, double angle, const char* reference,
                               const char* value, char* error, size_t error_size );

/** Library footprints the plan still needs ("Lib:Name", once each): the app reads each
 *  .kicad_mod through the fp-lib-table and hands it over with kp_pcb_update_set_footprint,
 *  which turns those symbols' lines into "Add ..." actions. Apply with kp_edit_apply_pcb_update. */
int32_t     kp_pcb_update_library_count( const kp_pcb_update* update );
const char* kp_pcb_update_library_id( const kp_pcb_update* update, int32_t index );
void        kp_pcb_update_set_footprint( kp_pcb_update* update, const kp_board* board, const char* fpid,
                                         const char* lib_text, size_t lib_length );
/** Apply a plan made for this board view (kp_sch_pcb_plan) in one undo step. */
int32_t     kp_edit_apply_pcb_update( kp_doc* doc, const kp_board* board, const kp_pcb_update* update, char* error,
                                      size_t error_size );

/** A board holding just the footprint at (0, 0), for library previews. */
kp_board* kp_footprint_preview( const char* lib_text, size_t lib_length, char* error, size_t error_size );

typedef struct kp_fp_lib_table kp_fp_lib_table;

kp_fp_lib_table* kp_fp_lib_table_parse( const char* data, size_t length );
void             kp_fp_lib_table_free( kp_fp_lib_table* table );
int32_t          kp_fp_lib_table_count( const kp_fp_lib_table* table );
/** Row fields, valid while the table lives: name, type, uri (unexpanded), description. */
const char*      kp_fp_lib_table_name( const kp_fp_lib_table* table, int32_t index );
const char*      kp_fp_lib_table_uri( const kp_fp_lib_table* table, int32_t index );
const char*      kp_fp_lib_table_descr( const kp_fp_lib_table* table, int32_t index );

/*
 * Library packs: a whole KiCad library (all footprint libraries) in one read-only file that
 * ships with the app; made with `kpcli libpack`. Opening reads only the index. All calls on an
 * open pack may come from several threads at once.
 */
typedef struct kp_libpack kp_libpack;

/** data is not copied: keep it (a mapped file) alive and unchanged until kp_libpack_free. */
kp_libpack* kp_libpack_open( const void* data, size_t length, char* error, size_t error_size );
void        kp_libpack_free( kp_libpack* pack );
/** Where the library comes from, e.g. "KiCad footprint library", "10.0.4", "CC-BY-SA 4.0". */
const char* kp_libpack_source( const kp_libpack* pack );
const char* kp_libpack_version( const kp_libpack* pack );
const char* kp_libpack_licence( const kp_libpack* pack );
int32_t     kp_libpack_library_count( const kp_libpack* pack );
const char* kp_libpack_library_name( const kp_libpack* pack, int32_t library );
/** The items of a library are library_first .. library_first + library_size - 1. */
int32_t     kp_libpack_library_first( const kp_libpack* pack, int32_t library );
int32_t     kp_libpack_library_size( const kp_libpack* pack, int32_t library );
int32_t     kp_libpack_item_count( const kp_libpack* pack );
int32_t     kp_libpack_item_library( const kp_libpack* pack, int32_t item );
const char* kp_libpack_item_name( const kp_libpack* pack, int32_t item );
const char* kp_libpack_item_descr( const kp_libpack* pack, int32_t item );
/** "Library:Name" -> item, -1 when the pack does not have it. */
int32_t     kp_libpack_find( const kp_libpack* pack, const char* id );
/** Items that contain every word of query in their name, library, description or keywords, best
 *  match first; library = -1 searches all. Writes up to max items and returns how many. */
int32_t     kp_libpack_search( const kp_libpack* pack, const char* query, int32_t library, int32_t* items,
                               int32_t max );
/** The item's file text (free with kp_libpack_text_free), NULL when it cannot be read. */
char*       kp_libpack_read( const kp_libpack* pack, int32_t item, size_t* length );
void        kp_libpack_text_free( char* text );
/** A symbol of a symbol pack as a library of its own, with everything it inherits: what
 *  kp_symbol_preview and kp_sch_edit_add_symbol take. Free with kp_libpack_text_free. */
char*       kp_libpack_symbol( const kp_libpack* pack, int32_t item, size_t* length );

/** The symbols of a .kicad_sym file. */
typedef struct kp_symlib kp_symlib;

kp_symlib*  kp_symlib_open( const char* text, size_t length, char* error, size_t error_size );
void        kp_symlib_free( kp_symlib* library );
int32_t     kp_symlib_count( const kp_symlib* library );
const char* kp_symlib_name( const kp_symlib* library, int32_t index );
const char* kp_symlib_descr( const kp_symlib* library, int32_t index );
const char* kp_symlib_keywords( const kp_symlib* library, int32_t index );
/** Like kp_libpack_symbol. Free with kp_libpack_text_free. */
char*       kp_symlib_symbol( const kp_symlib* library, int32_t index, size_t* length, char* error, size_t error_size );
/** Units of a symbol ("A", "B" ...) given as such a text; 1 for ordinary parts, 0 if it cannot be read. */
int32_t     kp_symbol_unit_count( const char* symbol, size_t length );

/*
 * Phase 9: library parts from datasheet data (docs/faz9-datasheet-kutuphane.md). A footprint
 * from package dimensions (IPC-7351B land patterns) and a symbol from a pin list, both
 * described as JSON, and the helpers that add them to a project's libraries. Every call
 * returns a result to read and free; a failed one has ok = 0 and a translated error.
 */
typedef struct kp_libgen kp_libgen;

/** Footprint (.kicad_mod text) from a package description. */
kp_libgen*  kp_libgen_footprint( const char* json, size_t length );
/** Symbol library (.kicad_sym text) holding one symbol made from a pin list. */
kp_libgen*  kp_libgen_symbol( const char* json, size_t length );
/** A symbol library (NULL or "" = new) with the symbols of symbol_lib added or replaced. */
kp_libgen*  kp_libgen_put_symbols( const char* library, size_t library_length, const char* symbol_lib,
                                   size_t symbol_length );
/** fp-lib-table (symbols = 0) or sym-lib-table (symbols = 1) text (NULL or "" = new) with a
 *  KiCad row for name -> uri (e.g. "${KIPRJMOD}/Netloom.pretty"); a row of that name is replaced. */
kp_libgen*  kp_libgen_put_table_row( const char* table, size_t length, int32_t symbols, const char* name,
                                     const char* uri, const char* descr );
int32_t     kp_libgen_ok( const kp_libgen* result );
const char* kp_libgen_name( const kp_libgen* result );                 /**< part name, "" for tables */
const char* kp_libgen_text( const kp_libgen* result, size_t* length ); /**< file text, "" on failure */
const char* kp_libgen_error( const kp_libgen* result );
int32_t     kp_libgen_warning_count( const kp_libgen* result );
const char* kp_libgen_warning( const kp_libgen* result, int32_t index );
void        kp_libgen_free( kp_libgen* result );

/** A schematic view (as kp_board_load_sch gives) of the first symbol in a symbol library, for previews. */
kp_board*   kp_symbol_preview( const char* symbol_lib, size_t length, char* error, size_t error_size );

/* ---- YH0: transmission line impedance ----------------------------------------------------
 * Lengths in mm, frequency in Hz, delays in ps/cm. er = relative permittivity, h = dielectric
 * height (stripline: plane to plane), t = copper thickness, w = width, s = gap of a pair,
 * a = stripline track to top plane distance ((h - t) / 2 when centred; a negative a centres a
 * coupled stripline pair). Checked against KiCad 10's calculator
 * (samples/calc/impedance_kicad10.txt) and, for coupled stripline, a field solver
 * (samples/calc/stripline_field.txt). */
typedef struct
{
    double z0;
    double eps_eff;
    double delay_ps_per_cm;
} kp_line_z;

typedef struct
{
    double z0_even;
    double z0_odd;
    double z_diff;
    double eps_eff_even;
    double eps_eff_odd;
    double delay_even_ps_per_cm;
    double delay_odd_ps_per_cm;
} kp_pair_z;

kp_line_z kp_calc_microstrip( double er, double h, double t, double w, double freq );
kp_line_z kp_calc_stripline( double er, double h, double t, double w, double a, double freq );
kp_pair_z kp_calc_coupled_microstrip( double er, double h, double t, double w, double s, double freq );
kp_pair_z kp_calc_coupled_stripline( double er, double h, double t, double w, double s, double a, double freq );
/** Widths for a target Z0 (single) or Zdiff at a fixed gap s (pairs). */
double    kp_calc_microstrip_width( double er, double h, double t, double z0, double freq );
double    kp_calc_stripline_width( double er, double h, double t, double z0, double a, double freq );
double    kp_calc_coupled_microstrip_width( double er, double h, double t, double zdiff, double s, double freq );
double    kp_calc_coupled_stripline_width( double er, double h, double t, double zdiff, double s, double a,
                                           double freq );

/** Closed-form microstrip under a planar cover d thick over the strip top, permittivity
 *  er_cover (embedded microstrip: er_cover = er; solder mask ~3.3). Bahl's buried-microstrip
 *  formula; within ~3 % of the field solver below (docs/allegro-denklik.md). */
kp_line_z kp_calc_covered_microstrip( double er, double h, double t, double w, double d, double er_cover,
                                      double freq );
double    kp_calc_covered_microstrip_width( double er, double h, double t, double z0, double d, double er_cover,
                                            double freq );

/** Quasi-static 2-D field solver (core/src/field_solver.h): static values, no dispersion, about
 *  a quarter second per line on a desktop and a few solves per width, so call it off the main
 *  thread. z0 = 0 on bad input. t = 0 is allowed (an infinitely thin strip).
 *  Coplanar waveguide: strip w, side grounds at gap s, substrate h; grounded = plane under the
 *  substrate (CPWG). Checked against the exact thin-strip limits (samples/calc/line_field.txt). */
kp_line_z kp_field_covered_microstrip( double er, double h, double t, double w, double d, double er_cover );
kp_line_z kp_field_coplanar( double er, double h, double t, double w, double s, int32_t grounded );
double    kp_field_covered_microstrip_width( double er, double h, double t, double z0, double d, double er_cover );
double    kp_field_coplanar_width( double er, double h, double t, double z0, double s, int32_t grounded );

/* ---- YH0: board stackup ----------------------------------------------------------------- */

/** One layer of the stack, top to bottom. Strings stay valid while the board lives. */
typedef struct
{
    const char* name;         /**< "F.Cu", "dielectric 1", "F.Mask", ... */
    const char* type;         /**< "copper", "core", "prepreg", "Top Solder Mask", ... */
    const char* material;     /**< of the first sublayer, "" if none */
    double      thickness;    /**< mm, all sublayers */
    double      epsilon_r;    /**< thickness-weighted over the sublayers */
    double      loss_tangent;
    int32_t     sublayers;
} kp_stackup_layer;

/** Layers in the stack; *from_file (may be NULL) = 1 if the file has a stackup, 0 if this is
 *  KiCad's default for the board's copper count and thickness. */
int32_t          kp_board_stackup_count( const kp_board* board, int32_t* from_file );
kp_stackup_layer kp_board_stackup_layer( const kp_board* board, int32_t index );

/** One sublayer of a stack layer (dielectrics can have several, KiCad's "addsublayer"). */
typedef struct
{
    double      thickness;    /**< mm */
    const char* material;     /**< "" if none */
    double      epsilon_r;
    double      loss_tangent;
} kp_stackup_sub;

kp_stackup_sub kp_board_stackup_sub( const kp_board* board, int32_t layer, int32_t sub );
/** "None", "ENIG", ... ("" if the file says nothing). */
const char*    kp_board_copper_finish( const kp_board* board );

/** A change to one (sub)layer; negative numbers and material = NULL leave that value. */
typedef struct
{
    int32_t     layer;        /**< index as in kp_board_stackup_layer */
    int32_t     sub;
    double      thickness;    /**< mm; copper, dielectrics and solder masks */
    const char* material;     /**< dielectrics and masks */
    double      epsilon_r;
    double      loss_tangent;
} kp_stackup_change;

/** Stackup editor: all changes (and the copper finish, NULL = unchanged) in one undo step.
 *  A stackup in the file is patched in place; a board without one gets KiCad's default with
 *  the changes. The board thickness follows the new total, as in KiCad's stackup dialog. */
int32_t kp_edit_set_stackup( kp_doc* doc, const kp_board* board, const kp_stackup_change* changes,
                             int32_t count, const char* copper_finish, char* error, size_t error_size );

/** Dielectric materials as their makers publish them (core/src/materials.cpp). */
typedef struct
{
    const char* name;
    int32_t     mask;          /**< 1 = solder mask, 0 = core / prepreg */
    double      epsilon_r;
    double      loss_tangent;  /**< < 0 = not published */
    double      frequency_ghz; /**< 0 = not stated */
    const char* source;
} kp_material;

int32_t     kp_material_count( void );
kp_material kp_material_at( int32_t index );

enum
{
    KP_TRACE_NONE = 0,       /**< no reference plane */
    KP_TRACE_MICROSTRIP = 1, /**< h = dielectric height */
    KP_TRACE_STRIPLINE = 2   /**< h = plane-to-plane spacing, a = gap above the trace */
};

typedef struct
{
    int32_t kind;
    double  t, h, a;
    double  epsilon_r, loss_tangent;
} kp_trace_geometry;

/** Geometry of a trace on a copper layer ("F.Cu", "In1.Cu", ...), planes = next copper layers. */
kp_trace_geometry kp_board_trace_geometry( const kp_board* board, const char* copper_layer );

/* ---- YH0: net class target impedance ------------------------------------------------------
 * Targets per net class become per-layer width rules in the project's .kicad_dru
 * (core/src/impedance_rules.h); Netloom rewrites only its own block of that file. */
typedef struct kp_zrules kp_zrules;

typedef struct
{
    double z0;          /**< single-ended target, ohm; 0 = none */
    double z_diff;      /**< differential target, ohm; 0 = none */
    double gap;         /**< pair gap, mm */
    double tolerance;   /**< percent of the impedance: the rule's min / max widths */
} kp_ztarget;

typedef struct
{
    const char* layer;  /**< valid while the kp_zrules lives */
    int32_t     kind;   /**< KP_TRACE_* */
    double      width, width_min, width_max;        /**< 0 = no target / not reachable */
    double      pair_width, pair_min, pair_max;
} kp_zwidth;

/** Net classes of the project (project_json = the .kicad_pro text, NULL = only "Default"), plus
 *  classes that only the .kicad_dru's Netloom block names, with the targets kept there
 *  (dru = the .kicad_dru text, NULL = none). */
kp_zrules*  kp_zrules_open( const kp_board* board, const char* project_json, size_t project_length,
                            const char* dru, size_t dru_length );
int32_t     kp_zrules_class_count( const kp_zrules* rules );
const char* kp_zrules_class_name( const kp_zrules* rules, int32_t cls );
kp_ztarget  kp_zrules_target( const kp_zrules* rules, int32_t cls );
void        kp_zrules_set_target( kp_zrules* rules, int32_t cls, kp_ztarget target );
/** Copper layers of the stackup, top to bottom; widths for a class on one of them. */
int32_t     kp_zrules_layer_count( const kp_zrules* rules );
kp_zwidth   kp_zrules_width( kp_zrules* rules, int32_t cls, int32_t layer );
/** Length limits of the class, kept as a rule of its own (core/src/length_rules.h). */
typedef struct
{
    double  min, max;       /**< of each net, mm, 0 = none */
    double  skew;           /**< greatest difference in length, mm, 0 = none */
    int32_t skew_in_pairs;  /**< between the two nets of a pair only, else to the longest net of the class */
    int32_t max_vias;       /**< of each net, -1 = none */
} kp_length_limits;

kp_length_limits kp_zrules_limits( const kp_zrules* rules, int32_t cls );
void             kp_zrules_set_limits( kp_zrules* rules, int32_t cls, kp_length_limits limits );

/** What the class's nets are like now. */
typedef struct
{
    int32_t nets;           /**< with tracks */
    double  shortest, longest;
} kp_class_lengths;

/** board: the one the rules were opened for. */
kp_class_lengths kp_zrules_lengths( kp_zrules* rules, const kp_board* board, int32_t cls );
/** One of those nets, the shortest first: its length, and its index in net. */
double           kp_zrules_net_length( kp_zrules* rules, const kp_board* board, int32_t cls, int32_t index, int32_t* net );
/** The .kicad_dru text with the Netloom blocks rewritten for the current targets; skipped (if not
 *  NULL) receives the classes whose names cannot be written in a rule, "" if none. Valid until
 *  the next call. */
const char* kp_zrules_dru( kp_zrules* rules, size_t* length, const char** skipped );
void        kp_zrules_free( kp_zrules* rules );

/*
 * The board in 3D. World frame: millimetres, X right, Y up (minus the board's Y), Z out of the
 * front side; the back side of the board is at z = 0, the front side at its thickness.
 *
 * A frame: clear colour, depth and stencil (0). When kp_frame3d.face is 1 paint the passes of the
 * front side in order, when it is -1 those of the back side, without a depth test, from the flat
 * vertices (x, y in the board's frame: the world position is x, -y, pass.z). Then draw the
 * instances with a depth test, the translucent ones last and blended.
 */
typedef struct kp_scene3d kp_scene3d;

typedef struct
{
    uint32_t index_start, index_count; /**< into the flat indices */
    float    z;
    float    r, g, b;                  /**< sRGB, 0..1 */
    /** Paint where (stencil & test) == (ref & test), then set the stencil bits in write to ref. */
    int32_t  ref, test, write;
    int32_t  color_write, depth_write;
} kp_face_pass;

/** 20 bytes; position in the mesh's frame, normal scaled to 127, sRGB colour. */
typedef struct
{
    float   x, y, z;
    int8_t  nx, ny, nz, nw;
    uint8_t r, g, b, a;
} kp_vertex3;

typedef struct
{
    int32_t mesh;
    int32_t footprint;   /**< board footprint, -1 = the board's edge and hole walls */
    int32_t translucent; /**< a box in place of a missing model, or the clear faces of a model */
    float   matrix[12];  /**< 3 rows of 4, mesh -> world */
} kp_instance3d;

/*
 * Models that are not in the pack: STEP, VRML, OBJ or STL files inside the board, or of its project. The caller
 * looks through the files of the project and adds those that are asked for; folders do not count,
 * because the board's paths are often those of another computer. Keep one of these while the board
 * is open: what it converted stays, also when the board changes. Any thread.
 */
typedef struct kp_part_models kp_part_models;

kp_part_models*      kp_part_models_create( void );
void                 kp_part_models_free( kp_part_models* models );
/** Converts the models inside the board (may take a while; pack may be NULL). Returns the number of
 *  models that only a file of the project can give; 0 = no need to look. */
int32_t              kp_part_models_update( kp_part_models* models, const kp_board* board, const kp_libpack* pack );
/** 1 when a file with this name or path (UTF-8) is wanted. */
int                  kp_part_models_wants( const kp_part_models* models, const char* path );
/** Converts a wanted file. 0 when it is not wanted, has nothing to show or is only a spare: the STEP
 *  file of a part whose footprint names the VRML file, for example. */
int                  kp_part_models_add( kp_part_models* models, const char* path, const void* data, size_t size );
/** All files were looked through: converts the spares that are needed (may take a while); what is
 *  missing is not asked for again. */
void                 kp_part_models_search_done( kp_part_models* models );

/** May take a while (it unpacks the models): not on the main thread. models = a pack made with
 *  `kpcli libpack models`, NULL = parts are boxes; own = models from elsewhere or NULL. NULL for a
 *  schematic. */
kp_scene3d*          kp_scene3d_build( const kp_board* board, const kp_libpack* models, const kp_part_models* own );
void                 kp_scene3d_free( kp_scene3d* scene );
/** x, y pairs; count = number of floats. */
const float*         kp_scene3d_flat_vertices( const kp_scene3d* scene, size_t* count );
const uint32_t*      kp_scene3d_flat_indices( const kp_scene3d* scene, size_t* count );
int32_t              kp_scene3d_pass_count( const kp_scene3d* scene, int back );
kp_face_pass         kp_scene3d_pass( const kp_scene3d* scene, int back, int32_t index );
int32_t              kp_scene3d_mesh_count( const kp_scene3d* scene );
const kp_vertex3*    kp_scene3d_mesh_vertices( const kp_scene3d* scene, int32_t mesh, size_t* count );
const uint32_t*      kp_scene3d_mesh_indices( const kp_scene3d* scene, int32_t mesh, size_t* count );
int32_t              kp_scene3d_instance_count( const kp_scene3d* scene );
kp_instance3d        kp_scene3d_instance( const kp_scene3d* scene, int32_t index );
/** Free the vertex and index arrays once they are on the GPU; the rest stays. */
void                 kp_scene3d_release_meshes( kp_scene3d* scene );
/** Footprints that ask for a 3D model, and those shown as a box because the model is not there. */
int32_t              kp_scene3d_part_count( const kp_scene3d* scene );
int32_t              kp_scene3d_missing_count( const kp_scene3d* scene );
const char*          kp_scene3d_missing_reference( const kp_scene3d* scene, int32_t index );
/** 0 when the board edge is not closed: its bounding box is shown then. */
int                  kp_scene3d_outline_closed( const kp_scene3d* scene );

/** The camera circles target; finger movements are given in screen heights (Y down). */
typedef struct
{
    double target[3];
    double yaw, pitch; /**< degrees; pitch 90 = the front side from above, -90 = the back side */
    double distance;
} kp_camera3d;

typedef struct
{
    float   view_projection[16]; /**< column-major, world -> clip */
    float   eye[3];
    float   key_light[3];        /**< unit vector to the light */
    float   ambient, key, head, gloss, shininess; /**< see Light3D in core/src/camera3d.h */
    int32_t face;                /**< which board face to paint: 1 = front, -1 = back, 0 = none */
} kp_frame3d;

/** aspect = width / height of the view. Looks at the whole board from the camera's direction. */
void       kp_camera3d_fit( kp_camera3d* camera, const kp_scene3d* scene, double aspect );
void       kp_camera3d_orbit( kp_camera3d* camera, double dx, double dy );
void       kp_camera3d_pan( kp_camera3d* camera, double dx, double dy );
/** factor > 1 comes closer; the screen point x, y (from the centre) stays where it is. */
void       kp_camera3d_zoom( kp_camera3d* camera, const kp_scene3d* scene, double factor, double x, double y );
/** metal_depth: clip-space depth 0..1 (Metal), else -1..1 (OpenGL). */
kp_frame3d kp_camera3d_frame( const kp_camera3d* camera, const kp_scene3d* scene, double aspect, int metal_depth );

/* ---- copper zone filling: the copper of every zone from its outline, the items around it and
 * the design rules, as KiCad's "Fill All Zones" does */

typedef struct kp_zone_fill kp_zone_fill;

kp_zone_fill* kp_zone_fill_create( void );
void          kp_zone_fill_free( kp_zone_fill* fill );
/** Computes the fills; takes a while on large boards, so call it on a background thread.
 *  project_json / dru: the texts of the .kicad_pro and .kicad_dru files, or NULL.
 *  threads: 0 = one per processor core. 1 = done, 0 = cancelled or failed (kp_zone_fill_note). */
int32_t       kp_zone_fill_run( kp_zone_fill* fill, const kp_board* board, const char* project_json,
                                size_t project_length, const char* dru, size_t dru_length, int32_t threads );
/** These two may be called from any thread while kp_zone_fill_run works. */
void          kp_zone_fill_cancel( kp_zone_fill* fill );
double        kp_zone_fill_progress( const kp_zone_fill* fill );       /**< 0 .. 1 */
int32_t       kp_zone_fill_zones( const kp_zone_fill* fill );          /**< copper zones */
int32_t       kp_zone_fill_removed_islands( const kp_zone_fill* fill );
double        kp_zone_fill_ms( const kp_zone_fill* fill );
const char*   kp_zone_fill_note( const kp_zone_fill* fill );           /**< "" = nothing to say */
/** Writes the result into the document, in one undo step. board: the one that was filled. */
int32_t       kp_edit_zone_fills( kp_doc* doc, const kp_board* board, const kp_zone_fill* fill, char* error,
                                  size_t error_size );

/* ---- Zones: adding and editing ------------------------------------------------------------ */

typedef struct
{
    int32_t net;              /**< board net index, 0 = no net */
    int32_t layers[32];       /**< board copper layer indices (kp_board_slot_layer) */
    int32_t layer_count;      /**< at least 1, at most 32 */
    char    name[128];        /**< UTF-8, NUL-terminated */
    int32_t priority;
    double  clearance;        /**< mm */
    double  min_thickness;    /**< mm */
    int32_t pad_connection;   /**< 0 none, 1 thermal, 2 solid (full), 3 THT thermal */
    double  thermal_gap;      /**< mm */
    double  thermal_width;    /**< mm */
    int32_t islands;          /**< 0 always remove, 1 never, 2 below island_area_min */
    double  island_area_min;  /**< mm2 */
    int32_t hatch;            /**< 0 solid, 1 hatched */
    double  hatch_thickness;  /**< mm */
    double  hatch_gap;        /**< mm */
    double  hatch_angle;      /**< degrees */
    int32_t smoothing;        /**< 0 none, 1 chamfer, 2 fillet */
    double  smoothing_radius; /**< mm */
} kp_zone_settings;

/** Read a copper zone's editable settings. Returns 1 on success, 0 on a bad index and for zones that
    cannot be edited (inside a footprint, rule areas, teardrops). */
int32_t kp_board_zone_settings( const kp_board* board, int32_t zone, kp_zone_settings* out );
/** Append a new copper zone with outline xy (x0,y0,... in mm) in one undo step. */
int32_t kp_edit_add_zone( kp_doc* doc, const kp_board* board, const double* xy, int32_t point_count,
                          const kp_zone_settings* settings, char* error, size_t error_size );
/** Patch an existing copper zone's settings in place in one undo step. */
int32_t kp_edit_set_zone( kp_doc* doc, const kp_board* board, int32_t zone, const kp_zone_settings* settings,
                          char* error, size_t error_size );
/** Replace the outer outline of an existing copper zone in one undo step (keeps cutouts). */
int32_t kp_edit_set_zone_outline( kp_doc* doc, const kp_board* board, int32_t zone, const double* xy,
                                  int32_t point_count, char* error, size_t error_size );

/* ------------------------------------------------------------------------------------------
 * Schematic electrical rule check (ERC).
 * ------------------------------------------------------------------------------------------ */
typedef struct kp_erc kp_erc;

enum
{
    KP_ERC_SEVERITY_ERROR = 0,
    KP_ERC_SEVERITY_WARNING = 1,
    KP_ERC_SEVERITY_EXCLUSION = 2
};

typedef struct
{
    int32_t code;       /**< check code, see kp_erc_key() */
    int32_t severity;   /**< KP_ERC_SEVERITY_* */
    int32_t sheet;      /**< index into the schematic's sheets (0 = root) */
    int32_t item_count; /**< number of items involved, see kp_erc_item() */
    double  x, y;       /**< position of the first item, mm (0 if none) */
} kp_erc_violation;

typedef struct
{
    double      x, y;        /**< item position on the sheet, mm */
    const char* description; /**< translated description of the item */
    const char* uuid;        /**< item UUID, "" if none */
} kp_erc_item_info;

/** Run schematic ERC on a schematic board (kp_board_load_sch). project_json: the .kicad_pro
 *  text next to the schematic, or NULL for KiCad 10 defaults. Returns NULL if not a schematic. */
kp_erc*     kp_sch_erc( const kp_board* board, const char* project_json, size_t project_length );
/** Free an ERC result returned by kp_sch_erc(). */
void        kp_erc_free( kp_erc* erc );
/** Total number of reported violations (including exclusions). */
int32_t     kp_erc_count( const kp_erc* erc );
/** Details of violation at index: code, severity, sheet index, item count, first position. */
void        kp_erc_get( const kp_erc* erc, int32_t index, kp_erc_violation* out );
/** Details of item_index within violation index: position, description and UUID. */
void        kp_erc_item( const kp_erc* erc, int32_t index, int32_t item_index, kp_erc_item_info* out );
/** Translated one-line description of the violation at index. */
const char* kp_erc_message( const kp_erc* erc, int32_t index );
/** Number of ERC check codes implemented. */
int32_t     kp_erc_code_count( void );
/** KiCad violation type key for code (e.g. "pin_not_connected"). */
const char* kp_erc_key( int32_t code );
/** Translated title of the check for code (e.g. "Pin not connected"). */
const char* kp_erc_title( int32_t code );
/** Number of violations with error severity (excluding exclusions). */
int32_t     kp_erc_error_count( const kp_erc* erc );
/** Number of violations with warning severity (excluding exclusions). */
int32_t     kp_erc_warning_count( const kp_erc* erc );
/** Number of excluded violations. */
int32_t     kp_erc_exclusion_count( const kp_erc* erc );
/** Run time of the ERC check in milliseconds. */
double      kp_erc_ms( const kp_erc* erc );

/* ------------------------------------------------------------------------------------------
 * Several items at once, the back side, the clipboard and cross-probing (week plan step 3).
 *
 * Board item lists (kp_item, as kp_board_pick / kp_board_pick_rect report them): footprints,
 * tracks, arcs, vias, board graphics (shapes, texts) and zones. A pad, or a text or shape of a
 * footprint, stands for its footprint; an item named twice counts once. Every edit is one undo
 * step and returns 1 on success, 0 on failure (message in error).
 * ------------------------------------------------------------------------------------------ */

/** Flip direction (KiCad's "Flip board items" setting; KiCad 10's default is left / right). */
enum
{
    KP_FLIP_LEFT_RIGHT = 0, /**< mirror X about the centre */
    KP_FLIP_TOP_BOTTOM = 1  /**< mirror Y about the centre */
};

/** Where KiCad rotates and flips a selection: a lone footprint's own position, else the centre
 *  of the items' bounds. Returns 0 if the list has nothing that can be edited. */
int32_t kp_board_selection_centre( const kp_board* board, const kp_item* items, int32_t count, double* x,
                                   double* y );

/** Items inside a rectangle (KiCad's drag selection). inside = 1: only items entirely inside
 *  (dragging left to right), 0: also those the rectangle touches (right to left). Filters as
 *  kp_board_pick; on a schematic board the items of the open sheet (KP_ITEM_SCH_*, symbols
 *  whole, no pins). Footprints are judged by their pads and graphics, not their texts; pads
 *  are not reported on their own. Returns the number found, writes at most max_out. */
int32_t kp_board_pick_rect( const kp_board* board, double x0, double y0, double x1, double y1, int32_t inside,
                            const uint8_t* slot_visible, int32_t slot_count, uint32_t hidden_kinds,
                            int32_t flipped, kp_item* out, int32_t max_out );

/** Move items by (dx, dy) mm. Locked items are refused, as in KiCad. */
int32_t kp_edit_move_items( kp_doc* doc, const kp_board* board, const kp_item* items, int32_t count, double dx,
                            double dy, char* error, size_t error_size );
/** Rotate items counter-clockwise (as seen on screen) by degrees about (cx, cy). */
int32_t kp_edit_rotate_items( kp_doc* doc, const kp_board* board, const kp_item* items, int32_t count, double cx,
                              double cy, double degrees, char* error, size_t error_size );
/** Flip items to the other side about (cx, cy) (KiCad's F): footprints change side with their
 *  pads, graphics, texts and zones; tracks, graphics and zones move to the opposite layer
 *  (F.Cu <-> B.Cu, In1 <-> In(n-2), F.SilkS <-> B.SilkS ...); blind and buried vias swap their
 *  layers, through vias keep them. direction: KP_FLIP_*. */
int32_t kp_edit_flip_items( kp_doc* doc, const kp_board* board, const kp_item* items, int32_t count, double cx,
                            double cy, int32_t direction, char* error, size_t error_size );
int32_t kp_edit_delete_items( kp_doc* doc, const kp_board* board, const kp_item* items, int32_t count,
                              char* error, size_t error_size );
/** kp_edit_add_footprint on either side: back = 1 places it flipped (left / right) about its
 *  position, as KiCad's footprint placement with the side set to back. */
int32_t kp_edit_place_footprint( kp_doc* doc, const kp_board* board, const char* lib_text, size_t lib_length,
                                 const char* fpid, double x, double y, double angle, int32_t back,
                                 const char* reference, const char* value, char* error, size_t error_size );

/** Rotate schematic items 90 degrees counter-clockwise together (KiCad's R on a selection): one
 *  item as kp_sch_edit_rotate, several about the half-grid point nearest their centre. */
int32_t kp_sch_edit_rotate_items( kp_sch_doc* doc, const kp_board* board, const kp_item* items, int32_t count,
                                  char* error, size_t error_size );
/** Mirror schematic items together (mirror_x as kp_sch_edit_mirror) about the half-grid point
 *  nearest their centre; one item as kp_sch_edit_mirror. */
int32_t kp_sch_edit_mirror_items( kp_sch_doc* doc, const kp_board* board, const kp_item* items, int32_t count,
                                  int32_t mirror_x, char* error, size_t error_size );

/** What clipboard text holds. */
enum
{
    KP_CLIP_NONE = 0,
    KP_CLIP_BOARD = 1,     /**< board items in a "(kicad_pcb ...)" wrapper */
    KP_CLIP_FOOTPRINT = 2, /**< one "(footprint ...)" */
    KP_CLIP_SCHEMATIC = 3  /**< schematic items */
};

int32_t kp_clipboard_kind( const char* text, size_t length );

/** Copy items as KiCad's clipboard text, so that KiCad can paste it too, with positions relative
 *  to (x, y). board: the doc's current board. The text stays valid until the next call on this
 *  doc; NULL if nothing can be copied. */
const char* kp_doc_copy( kp_doc* doc, const kp_board* board, const kp_item* items, int32_t count, double x,
                         double y, size_t* length );
/** Schematic items of the open sheet; symbols bring their library symbols. */
const char* kp_sch_doc_copy( kp_sch_doc* doc, const kp_board* board, const kp_item* items, int32_t count,
                             double x, double y, size_t* length );

/**
 * Paste clipboard text (from Netloom or KiCad) with its reference point at (x, y), as KiCad's
 * plain Paste: new UUIDs; footprints keep their references; nets are matched by name and
 * created when the board lacks them. Returns the number of top-level items added (0 = failure,
 * message in error); first (may be NULL) receives the document position of the first one, for
 * kp_board_items_since on the rebuilt board.
 */
int32_t kp_edit_paste( kp_doc* doc, const kp_board* board, const char* text, size_t length, double x, double y,
                       int32_t* first, char* error, size_t error_size );
/** Paste schematic items into the open sheet, as KiCad's plain Paste with automatic annotation
 *  (its default): symbols keep references that are free in the schematic and get the next free
 *  number at or above theirs (or from 1 when unannotated) when taken; library symbols the sheet
 *  lacks are added (renamed when a same-named symbol differs). */
int32_t kp_sch_edit_paste( kp_sch_doc* doc, const kp_board* board, const char* text, size_t length, double x,
                           double y, int32_t* first, char* error, size_t error_size );
/** The board items made from document items at or after position first (the pasted ones, to
 *  select them). Returns the number found, writes at most max_out. */
int32_t kp_board_items_since( const kp_board* board, int32_t first, kp_item* out, int32_t max_out );

/** Cross-probing (KiCad's "select in the other editor", and the 3D view). The footprint of a
 *  schematic symbol: by symbol path, then by reference, as Update PCB from Schematic matches
 *  them. sch: any sheet of the schematic; sheet, symbol: as kp_sch_symbol_entry gives them.
 *  -1 if there is none. */
int32_t kp_cross_footprint( const kp_board* pcb, const kp_board* sch, int32_t sheet, int32_t symbol );
/** The symbols (all units, on any sheet) of a footprint. Returns their number, writes at most
 *  max_out sheet / symbol pairs. */
int32_t kp_cross_symbols( const kp_board* pcb, const kp_board* sch, int32_t footprint, int32_t* sheets,
                          int32_t* symbols, int32_t max_out );
/** The board footprint whose 3D part (model or box) a ray in the world frame hits first, -1 if
 *  none. Works after kp_scene3d_release_meshes. */
int32_t kp_scene3d_pick( const kp_scene3d* scene, double ox, double oy, double oz, double dx, double dy,
                         double dz );

/* ---- Texts and graphic shapes: adding and editing ----------------------------------------- */

/** How many KP_ITEM_TEXT or KP_ITEM_SHAPE items a board has (their indices are 0 .. count - 1). */
int32_t kp_board_drawing_count( const kp_board* board, int32_t type );

/** What a text is. */
enum
{
    KP_TEXT_BOARD = 0,     /**< free text of the board */
    KP_TEXT_REFERENCE = 1, /**< a footprint's fields ... */
    KP_TEXT_VALUE = 2,
    KP_TEXT_FIELD = 3,
    KP_TEXT_FOOTPRINT = 4  /**< ... and free texts */
};

typedef struct
{
    int32_t     role;      /**< KP_TEXT_*, set by kp_doc_text_props only */
    const char* text;      /**< UTF-8, lines separated by \n */
    int32_t     layer;     /**< board layer index (kp_board_slot_layer) */
    double      width;     /**< of the letters, mm */
    double      height;    /**< mm */
    double      thickness; /**< of the stroke, mm; 0 = KiCad's for the size (1/8 of it, bold 1/5) */
    double      angle;     /**< degrees */
    int32_t     h_align;   /**< -1 left, 0 centre, 1 right */
    int32_t     v_align;   /**< -1 top, 0 centre, 1 bottom */
    int32_t     bold;
    int32_t     italic;
    int32_t     mirrored;  /**< -1 = as the layer needs it: on for the back side */
    int32_t     knockout;
    int32_t     visible;   /**< footprint texts; board texts are always visible */
} kp_text_props;

/** Properties of a KP_ITEM_TEXT item as the file has them; text stays valid until the next call on
 *  this doc. 0 for text boxes, tables and dimension texts, which cannot be edited this way. */
int32_t kp_doc_text_props( kp_doc* doc, const kp_board* board, const kp_item* item, kp_text_props* out );
/** Add a board text at (x, y) in one undo step. Any layer but the board outline and the margin. */
int32_t kp_edit_add_text( kp_doc* doc, const kp_board* board, double x, double y, const kp_text_props* props,
                          char* error, size_t error_size );
/** Give a text new properties in one undo step; only what differs is written. */
int32_t kp_edit_set_text( kp_doc* doc, const kp_board* board, const kp_item* item, const kp_text_props* props,
                          char* error, size_t error_size );

enum
{
    KP_SHAPE_LINE = 0,    /**< points: start, end */
    KP_SHAPE_RECT = 1,    /**< two opposite corners */
    KP_SHAPE_CIRCLE = 2,  /**< centre, a point on the circle */
    KP_SHAPE_ARC = 3,     /**< start, a point in between, end */
    KP_SHAPE_POLYGON = 4, /**< three corners or more */
    KP_SHAPE_CURVE = 5    /**< only read, not added */
};

typedef struct
{
    int32_t kind;   /**< KP_SHAPE_*; ignored by kp_edit_set_shape */
    int32_t layer;  /**< board layer index (kp_board_slot_layer) */
    double  width;  /**< of the stroke, mm; 0 only for filled shapes (a new outline gets 0.05) */
    int32_t filled; /**< rectangles, circles and polygons */
} kp_shape_props;

/** Properties of a KP_ITEM_SHAPE item. 0 for the lines of dimensions and text boxes. */
int32_t kp_doc_shape_props( kp_doc* doc, const kp_board* board, const kp_item* item, kp_shape_props* out );
/** Add a graphic shape in one undo step. xy: x0,y0,x1,y1,... in mm, see KP_SHAPE_*. */
int32_t kp_edit_add_shape( kp_doc* doc, const kp_board* board, const double* xy, int32_t point_count,
                           const kp_shape_props* props, char* error, size_t error_size );
/** Give a shape another layer, stroke or fill in one undo step. */
int32_t kp_edit_set_shape( kp_doc* doc, const kp_board* board, const kp_item* item, const kp_shape_props* props,
                           char* error, size_t error_size );

/*
 * Design rules and net classes: editing (.kicad_pro).
 *
 * Edits the project JSON in place so untouched keys, numbers and arrays stay byte for byte as in
 * the input. Pass json = NULL or length = 0 to start from an empty project (smallest valid KiCad 10
 * file with only what was set).
 */
typedef struct kp_rules kp_rules;

/** Open a .kicad_pro JSON text for editing (NULL / length 0 = empty project). Returns NULL on
 *  malformed JSON or out of memory. */
kp_rules*   kp_rules_open( const char* json, size_t length );
void        kp_rules_free( kp_rules* rules );
/** Current .kicad_pro text (valid until the next edit on this handle). */
const char* kp_rules_text( const kp_rules* rules, size_t* length );

/** Value of a board.design_settings.rules key (mm; integer count for min_resolved_spokes), or NaN
 *  if not in the file or unknown. */
double      kp_rules_get( const kp_rules* rules, const char* key );
/** What KiCad takes for such a key when it is not in the file, or NaN if unknown. */
double      kp_rules_default( const char* key );
/** Set a board.design_settings.rules key in place. Returns 1 on success, 0 on refusal. */
int32_t     kp_rules_set( kp_rules* rules, const char* key, double value, char* error, size_t error_size );

/** Net classes in file order ("Default" always exists). */
int32_t     kp_rules_class_count( const kp_rules* rules );
const char* kp_rules_class_name( const kp_rules* rules, int32_t cls );
/** Value of a numeric key on a net class (mm; integer mils for wire_width / bus_width), or NaN if
 *  not set or unknown. */
double      kp_rules_class_get( const kp_rules* rules, int32_t cls, const char* key );
/** Set a numeric key on a net class; pass NaN to remove the override (refused for "Default").
 *  Returns 1 on success, 0 on refusal. */
int32_t     kp_rules_class_set( kp_rules* rules, int32_t cls, const char* key, double value,
                                char* error, size_t error_size );
/** Add a new net class with the next priority. Returns 1 on success, 0 on refusal. */
int32_t     kp_rules_class_add( kp_rules* rules, const char* name, char* error, size_t error_size );
/** Rename a net class (also updates netclass_patterns and netclass_assignments). Refused for
 *  "Default". Returns 1 on success, 0 on refusal. */
int32_t     kp_rules_class_rename( kp_rules* rules, int32_t cls, const char* new_name,
                                   char* error, size_t error_size );
/** Remove a net class and its netclass_patterns. Refused for "Default". Returns 1 on success, 0 on
 *  refusal. */
int32_t     kp_rules_class_remove( kp_rules* rules, int32_t cls, char* error, size_t error_size );

/** Net class assignment patterns (net_settings.netclass_patterns). */
int32_t     kp_rules_pattern_count( const kp_rules* rules );
/** Pattern and target net class at index; strings stay valid until the next edit. Returns 1 if
 *  index is in range, 0 otherwise. */
int32_t     kp_rules_pattern_get( const kp_rules* rules, int32_t index,
                                  const char** pattern, const char** net_class );
/** Add a (pattern, net_class) entry; net_class must exist. Returns 1 on success, 0 on refusal. */
int32_t     kp_rules_pattern_add( kp_rules* rules, const char* pattern, const char* net_class,
                                  char* error, size_t error_size );
/** Remove the pattern at index. Returns 1 on success, 0 on refusal. */
int32_t     kp_rules_pattern_remove( kp_rules* rules, int32_t index, char* error, size_t error_size );

/** Pre-defined track widths (board.design_settings.track_widths), without the leading 0 entry.
 *  Returns the total count; when out is not NULL writes up to max_count values. */
int32_t     kp_rules_track_widths_get( const kp_rules* rules, double* out, int32_t max_count );
/** Replace pre-defined track widths (the leading 0.0 entry is kept automatically). Returns 1 on
 *  success, 0 on refusal. */
int32_t     kp_rules_track_widths_set( kp_rules* rules, const double* widths, int32_t count,
                                       char* error, size_t error_size );

/** Pre-defined via sizes (board.design_settings.via_dimensions), without the leading 0/0 entry.
 *  Returns the total count; writes up to max_count values into non-NULL arrays. */
int32_t     kp_rules_via_sizes_get( const kp_rules* rules, double* diameters, double* drills, int32_t max_count );
/** Replace pre-defined via sizes (leading 0.0/0.0 kept automatically). Each drill must be smaller
 *  than its diameter. Returns 1 on success, 0 on refusal. */
int32_t     kp_rules_via_sizes_set( kp_rules* rules, const double* diameters, const double* drills,
                                    int32_t count, char* error, size_t error_size );

/** Pre-defined differential pair sizes (board.design_settings.diff_pair_dimensions), without the
 *  leading 0/0/0 entry. Returns the total count; writes up to max_count values into non-NULL arrays. */
int32_t     kp_rules_diff_pair_sizes_get( const kp_rules* rules, double* widths, double* gaps,
                                          double* via_gaps, int32_t max_count );
/** Replace pre-defined differential pair sizes (leading 0.0/0.0/0.0 kept automatically). Returns 1
 *  on success, 0 on refusal. */
int32_t     kp_rules_diff_pair_sizes_set( kp_rules* rules, const double* widths, const double* gaps,
                                          const double* via_gaps, int32_t count,
                                          char* error, size_t error_size );

/* ------------------------------------------------------------------------------------------
 * Footprint and symbol editor (week plan step 6): one part of a library, open for changes. The
 * apps draw kp_part_board, pick on it with kp_board_pick / kp_board_pick_rect, and hand the items
 * back: pads, texts and shapes of a footprint; KP_ITEM_SCH_PIN and KP_ITEM_SCH_SYMBOL (a graphic,
 * text or field) of a symbol. Everything that is not edited stays byte for byte. Every edit is
 * one undo step and returns 0 with a message on failure. After an edit the board is built anew;
 * items keep their numbers unless something was added, deleted or moved to another unit.
 * ------------------------------------------------------------------------------------------ */

typedef struct kp_part kp_part;

enum
{
    KP_PART_FOOTPRINT = 0,
    KP_PART_SYMBOL = 1
};

/** Open a .kicad_mod file, or the symbol name of a .kicad_sym file (NULL or "": the first one). */
kp_part*    kp_part_open( int32_t kind, const char* text, size_t length, const char* name, char* error,
                          size_t error_size );
/** A new, empty footprint, or a library with one new symbol. */
kp_part*    kp_part_new( int32_t kind, const char* name, char* error, size_t error_size );
void        kp_part_free( kp_part* part );
int32_t     kp_part_kind( const kp_part* part );
const char* kp_part_name( kp_part* part );
/** The whole file (for a symbol its library), valid until the next call or kp_part_free. */
const char* kp_part_text( kp_part* part, size_t* length );
int32_t     kp_part_modified( const kp_part* part );
void        kp_part_mark_saved( kp_part* part );
void        kp_part_mark_unsaved( kp_part* part );  /**< see kp_doc_mark_unsaved */
int32_t     kp_part_undo( kp_part* part );
int32_t     kp_part_redo( kp_part* part );
/** What undo / redo would undo, NULL if there is nothing. */
const char* kp_part_undo_label( kp_part* part );
const char* kp_part_redo_label( kp_part* part );

/** Units (gates) and body styles of a symbol; 1 for footprints. Both count from 1. */
int32_t     kp_part_unit_count( kp_part* part );
int32_t     kp_part_body_style_count( kp_part* part );
int32_t     kp_part_unit( const kp_part* part );
int32_t     kp_part_body_style( const kp_part* part );
void        kp_part_set_view( kp_part* part, int32_t unit, int32_t body_style );

/** The part as it is now, to draw and pick on, with grid dots every grid mm (0 = none) and the axes
 *  through its origin. The caller frees it with kp_board_free. */
kp_board*   kp_part_board( kp_part* part, double grid, char* error, size_t error_size );
/** 1 if the item can be edited (what a derived symbol takes from its parent cannot). */
int32_t     kp_part_has( kp_part* part, int32_t type, int32_t index );

/** Lists as JSON, valid until the next call of any of the three:
 *  entries: [{"type","index","title","detail"}], every item, hidden ones too;
 *  check: [{"text","items":[{"type","index"}]}], what KiCad or a manufacturer would stumble over;
 *  fields: [{"key","label","group","type","value","unit","mixed","choices":[{"value","label"}]}], what
 *  all of the items have in common; no items: the part's own. type: text, long_text, number, choice,
 *  flag ("1" / "0"), action (a button: set it to "1"). */
const char* kp_part_entries_json( kp_part* part );
const char* kp_part_check_json( kp_part* part );
const char* kp_part_fields_json( kp_part* part, const kp_item* items, int32_t count );

/** Change one field of all the items (none: of the part). 1 = done, 2 = done and the items have new
 *  numbers (drop the selection), 0 = refused. */
int32_t     kp_part_set( kp_part* part, const kp_item* items, int32_t count, const char* key, const char* value,
                         char* error, size_t error_size );
int32_t     kp_part_move( kp_part* part, const kp_item* items, int32_t count, double dx, double dy, char* error,
                          size_t error_size );
/** Counter-clockwise about (x, y), a multiple of 90 degrees. */
int32_t     kp_part_rotate( kp_part* part, const kp_item* items, int32_t count, double x, double y, int32_t degrees,
                            char* error, size_t error_size );
int32_t     kp_part_mirror( kp_part* part, const kp_item* items, int32_t count, double x, double y,
                            int32_t left_right, char* error, size_t error_size );
int32_t     kp_part_delete( kp_part* part, const kp_item* items, int32_t count, char* error, size_t error_size );
/** Copies in columns x rows places dx, dy apart, the items at the first one; pad and pin numbers count
 *  on. Returns the number of new items, writes at most max_out of them. */
int32_t     kp_part_duplicate( kp_part* part, const kp_item* items, int32_t count, int32_t columns, int32_t rows,
                               double dx, double dy, kp_item* out, int32_t max_out, char* error, size_t error_size );
/** what: "pad", "pin", "text" (1 point), "line", "rect", "circle" (2: centre and a point on it), "arc" (3:
 *  start, middle, end), "poly" (3 or more). text: the text; a pad's or pin's number, NULL = the
 *  next one; the layer of a footprint's shape, NULL = F.SilkS. out: the new item. */
int32_t     kp_part_add( kp_part* part, const char* what, const double* xy, int32_t points, const char* text,
                         kp_item* out, char* error, size_t error_size );
/** Change a movement so that the first item ends on the grid. */
void        kp_part_snap( kp_part* part, const kp_item* items, int32_t count, double grid, double* dx, double* dy );
/** The point a selection turns about: an item's own anchor, else the middle, on the grid. */
void        kp_part_centre( kp_part* part, const kp_item* items, int32_t count, double grid, double* x, double* y );

/* ---- Antennas made of the board's own copper ------------------------------------------------- */

typedef struct kp_antenna kp_antenna;

enum
{
    KP_ANTENNA_PATCH = 0,  /**< microstrip patch over a ground plane, inset feed */
    KP_ANTENNA_INVERTED_F, /**< at the edge of the ground */
    KP_ANTENNA_MONOPOLE    /**< a quarter-wave strip at the edge of the ground */
};

/** Sizes from the formulas for the frequency (MHz) and the board: dielectric constant, loss tangent,
 *  dielectric and copper thickness (mm). NULL when out of memory. */
kp_antenna* kp_antenna_create( int32_t kind, double mhz, double er, double tan_d, double height, double copper );
void        kp_antenna_free( kp_antenna* antenna );
/** The settings and sizes as in kp_part_fields_json. The texts of an antenna are valid until the next
 *  call that returns one, or kp_antenna_free. */
const char* kp_antenna_fields_json( kp_antenna* antenna );
/** Change one (key from the list). The frequency and the board bring new sizes from the formulas.
 *  1 = changed; the result is gone then. */
int32_t     kp_antenna_set( kp_antenna* antenna, const char* key, const char* value, char* error, size_t error_size );
/** The sizes from the formulas again. */
void        kp_antenna_design( kp_antenna* antenna );
/** {"board":[width,length],"front":[[x0,y0,x1,y1],...],"back":[...],"vias":[...],"feed":[...]} in mm, y up. */
const char* kp_antenna_shape_json( kp_antenna* antenna );
/** Calculate the fields around the antenna, seconds to minutes: call it on a thread of its own. tune: change
 *  the sizes until it works at its frequency. quality: 1 = normal, 2 = cells half the size. threads: 0 = all.
 *  1 = done, 0 = cancelled, -1 = failed; the antenna is as before then. */
int32_t     kp_antenna_run( kp_antenna* antenna, int32_t tune, double quality, int32_t threads, char* error,
                            size_t error_size );
/** End a calculation after so many steps at the latest, 0 = the usual limit. */
void        kp_antenna_limit_steps( kp_antenna* antenna, int32_t steps );
/** These two may be called from any thread while kp_antenna_run works. */
double      kp_antenna_progress( const kp_antenna* antenna ); /**< 0 .. 1 */
void        kp_antenna_cancel( kp_antenna* antenna );
/** {"valid":false}, or the reflection (mhz, s11 in dB), the impedance, the band under -10 dB, gain,
 *  efficiency and two cuts of the pattern (dB under the maximum, every 5 degrees from straight up).
 *  "settled":false: the fields had not died away when the calculation ended, the numbers are rough. */
const char* kp_antenna_result_json( kp_antenna* antenna );
/** The antenna as a .kicad_mod file: pad 1 is the feed, pad 2 the ground. name NULL or "": the default. */
const char* kp_antenna_footprint( kp_antenna* antenna, const char* name, size_t* length );
const char* kp_antenna_default_name( kp_antenna* antenna );

/* ---- A picture as a footprint (KiCad's Image Converter) ------------------------------------------ */
typedef struct kp_picture kp_picture;

typedef struct
{
    int32_t threshold;  /**< 1 .. 255: darker pixels are drawn */
    int32_t inverted;   /**< the light ones instead */
    double  width_mm;   /**< of what is drawn */
    double  speck_mm2;  /**< smaller pieces and holes are left out */
} kp_picture_settings;

typedef struct
{
    double  width_mm;
    double  height_mm;
    int32_t pieces;
    int32_t points;
    double  thin;       /**< share of the area (0 .. 1) in lines under 0.15 mm, which a board house may leave out */
    double  box[4];     /**< what is drawn, in pixels: left, top, right, bottom; 0, 0 = the middle of the first */
} kp_picture_info;

/** grey: width x height bytes, rows from the top, 0 = black; 4096 pixels a side at most.
 *  NULL when it cannot be used. */
kp_picture* kp_picture_create( const uint8_t* grey, int32_t width, int32_t height );
/** The same of coloured pixels, 4 bytes each: red, green, blue multiplied by the alpha that follows. Clear
 *  parts become white, or black behind a light drawing. */
kp_picture* kp_picture_create_rgba( const uint8_t* rgba, int32_t width, int32_t height );
void        kp_picture_free( kp_picture* picture );
/** The threshold that parts dark and light best. */
int32_t     kp_picture_threshold( const kp_picture* picture );
/** 1 = a light drawing on a dark background: a good first value for inverted. */
int32_t     kp_picture_light_on_dark( const kp_picture* picture );
/** Follows the edges. 1 = done; 0 with a text when nothing or far too much would be drawn. */
int32_t     kp_picture_trace( kp_picture* picture, const kp_picture_settings* settings, kp_picture_info* info, char* error,
                              size_t error_size );
/** The outlines and holes that were found, to be filled even-odd: x, y pairs in mm, y down, 0, 0 in the middle.
 *  Valid until the next kp_picture_trace. */
int32_t       kp_picture_line_count( const kp_picture* picture );
const double* kp_picture_line( const kp_picture* picture, int32_t index, int32_t* point_count );
/** A .kicad_mod file. layers: board layers with commas ("F.SilkS", "F.Cu,F.Mask"). Valid until the next call. */
const char*   kp_picture_footprint( kp_picture* picture, const char* name, const char* layers, size_t* length );

/* ---- Voltage drop: direct current in the copper of one net ---------------------------------------- */
typedef struct kp_flow kp_flow;

/** [{"net","name","pads"}]: the nets with copper between two pads or more, those with the most pads first.
 *  Valid until the next call on the same thread, as the next one. */
const char*  kp_flow_nets_json( const kp_board* board );
/** [{"pad","name","x","y"}]: the pads of a net, "J1.2", in the order people count. */
const char*  kp_flow_pads_json( const kp_board* board, int32_t net );
kp_flow*     kp_flow_create( void );
void         kp_flow_free( kp_flow* flow );
/** Ends a calculation that runs on another thread. */
void         kp_flow_stop( kp_flow* flow );
/** The pads in sources are held at one voltage, each of loads takes its amps. 1 = done; 0 with a text,
 *  which is empty after kp_flow_stop. The board must not change meanwhile. */
int32_t      kp_flow_solve( kp_flow* flow, const kp_board* board, int32_t net, const int32_t* sources, int32_t source_count,
                            const int32_t* loads, const double* amps, int32_t load_count, double celsius, char* error,
                            size_t error_size );
/** {"loads":[{"pad","name","amps","drop","connected"}],"amps","watts","maxDrop","maxDensity","usualDensity",
 *  "hotX","hotY","hotLayer","holes","holeAmps","layers":[{"layer","name","area"}]}; volts, A/mm2, mm, mm2. holeAmps: the
 *  most through one plated hole. Valid until the next solve. */
const char*  kp_flow_result_json( kp_flow* flow );
/** A coloured map of one of the layers in the result (index in "layers"): steps to be drawn over each other,
 *  0 .. KP_FLOW_STEPS - 1, each x, y pairs of triangles in mm. what: 0 = voltage lost, 1 = current density.
 *  Valid until the next call. */
#define KP_FLOW_STEPS 24
const float* kp_flow_map( kp_flow* flow, int32_t layer, int32_t what, int32_t step, int32_t* point_count );
/** The colour of a step: red, green, blue, 0 .. 1. */
void         kp_flow_color( int32_t step, float* rgb );

/* ---- Calculators (KiCad's pcb_calculator and a few more) --------------------------------------
 * The apps draw the forms from the list; a tool exists in the core alone. */
/** [{"id","name","note","fields":[{"key","label","unit","value","kind","choices":[...]}]}] in the current
 *  language. value: what the form starts with. kind: "number" (in the unit), "value" (may have an SI letter,
 *  4k7), "text", or "choice" (the value is the index). Valid until the next call on the same thread. */
const char* kp_calc_tools_json( void );
/** Texts for the fields in their order, count of them; the others keep their start value.
 *  {"error":"...","used":[true,...],"rows":[{"kind","label","value","number","color"}]}. used: the fields that
 *  count with these choices. kind: "result", "heading" (label alone) or "note" (value alone); number: the
 *  result in SI units (mm for lengths on a board), color: 0xRRGGBB of a colour band or -1. Valid until the next
 *  call on the same thread. */
const char* kp_calc_tool_run_json( int32_t tool, const char* const* values, int32_t count );

#ifdef __cplusplus
}
#endif

#endif
