/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * C interface of week plan step 3: several items at once, the back side, the clipboard and
 * cross-probing. Placeholders until the core parts land; each one fails cleanly.
 */
#include "kpcore.h"

#include <cstdio>

namespace
{

/// Fill the caller's error buffer with the "not yet" message.
int32_t notYet( char* aError, size_t aErrorSize )
{
    if( aError && aErrorSize )
        snprintf( aError, aErrorSize, "%s", "Not available yet" );

    return 0;
}

} // namespace

extern "C" {

int32_t kp_board_selection_centre( const kp_board*, const kp_item*, int32_t, double*, double* )
{
    return 0;
}

int32_t kp_board_pick_rect( const kp_board*, double, double, double, double, int32_t, const uint8_t*, int32_t,
                            uint32_t, int32_t, kp_item*, int32_t )
{
    return 0;
}

int32_t kp_edit_move_items( kp_doc*, const kp_board*, const kp_item*, int32_t, double, double, char* error,
                            size_t error_size )
{
    return notYet( error, error_size );
}

int32_t kp_edit_rotate_items( kp_doc*, const kp_board*, const kp_item*, int32_t, double, double, double,
                              char* error, size_t error_size )
{
    return notYet( error, error_size );
}

int32_t kp_edit_flip_items( kp_doc*, const kp_board*, const kp_item*, int32_t, double, double, int32_t,
                            char* error, size_t error_size )
{
    return notYet( error, error_size );
}

int32_t kp_edit_delete_items( kp_doc*, const kp_board*, const kp_item*, int32_t, char* error, size_t error_size )
{
    return notYet( error, error_size );
}

int32_t kp_edit_place_footprint( kp_doc*, const kp_board*, const char*, size_t, const char*, double, double,
                                 double, int32_t, const char*, const char*, char* error, size_t error_size )
{
    return notYet( error, error_size );
}

int32_t kp_sch_edit_rotate_items( kp_sch_doc*, const kp_board*, const kp_item*, int32_t, char* error,
                                  size_t error_size )
{
    return notYet( error, error_size );
}

int32_t kp_sch_edit_mirror_items( kp_sch_doc*, const kp_board*, const kp_item*, int32_t, int32_t, char* error,
                                  size_t error_size )
{
    return notYet( error, error_size );
}

int32_t kp_clipboard_kind( const char*, size_t )
{
    return KP_CLIP_NONE;
}

const char* kp_doc_copy( kp_doc*, const kp_board*, const kp_item*, int32_t, double, double, size_t* length )
{
    if( length )
        *length = 0;

    return nullptr;
}

const char* kp_sch_doc_copy( kp_sch_doc*, const kp_board*, const kp_item*, int32_t, double, double,
                             size_t* length )
{
    if( length )
        *length = 0;

    return nullptr;
}

int32_t kp_edit_paste( kp_doc*, const kp_board*, const char*, size_t, double, double, int32_t*, char* error,
                       size_t error_size )
{
    return notYet( error, error_size );
}

int32_t kp_sch_edit_paste( kp_sch_doc*, const kp_board*, const char*, size_t, double, double, int32_t*,
                           char* error, size_t error_size )
{
    return notYet( error, error_size );
}

int32_t kp_board_items_since( const kp_board*, int32_t, kp_item*, int32_t )
{
    return 0;
}

int32_t kp_cross_footprint( const kp_board*, const kp_board*, int32_t, int32_t )
{
    return -1;
}

int32_t kp_cross_symbols( const kp_board*, const kp_board*, int32_t, int32_t*, int32_t*, int32_t )
{
    return 0;
}

int32_t kp_scene3d_pick( const kp_scene3d*, double, double, double, double, double, double )
{
    return -1;
}

} // extern "C"
