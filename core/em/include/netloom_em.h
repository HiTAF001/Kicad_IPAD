/*
 * Netloom - PCB design for tablets
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * C interface of the antenna calculation (Rust, core/em). Lengths in mm, frequencies in Hz; x to the
 * right, y up, the copper is on both sides of one board.
 */
#ifndef NETLOOM_EM_H
#define NETLOOM_EM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NemRect
{
    double  x0, y0, x1, y1;
    int32_t top; ///< 1: the front, 0: the back
} NemRect;

typedef struct NemVia
{
    double x, y, diameter;
} NemVia;

typedef struct NemModel
{
    double         board[4]; ///< x0, y0, x1, y1
    double         height, er, tan_d;
    double         copper;   ///< thickness; 0: without loss
    const NemRect* rects;
    size_t         rect_count;
    const NemVia*  vias;
    size_t         via_count;
    int32_t        feed;     ///< 0: from the back up to the front, 1: over a gap along x, 2: along y
    double         feed_box[4];
    double         impedance;
    double         f_min, f_max;
    double         f_far;    ///< frequency of the far field, 0: without one
    double         quality;  ///< 1: normal, 2: cells half the size
    double         end_db;   ///< the calculation ends when the energy has fallen by so much (30)
    int32_t        threads;  ///< 0: as many as the device has
    uint32_t       steps;    ///< at most, 0: the usual limit
} NemModel;

/// Told 0..1 now and then; 0 stops the calculation.
typedef int32_t ( *NemTell )( void* aContext, double aPart );

typedef struct NemResult NemResult;

/// NULL when it was stopped (aError is empty then) or cannot be calculated; aError is "unstable" where the
/// fields grew instead of dying away.
NemResult* nem_solve( const NemModel* aModel, size_t aPoints, NemTell aTell, void* aContext, char* aError,
                      size_t aErrorSize );
void nem_free( NemResult* aResult );

enum
{
    NEM_IMPEDANCE = 0, ///< real and imaginary part for each point of the band
    NEM_REFLECTION,    ///< S11, likewise
    NEM_PATTERN,       ///< directivity (linear) for theta 0..180 by phi 0..360 degrees, every 5 degrees
    NEM_NUMBERS        ///< directivity (dBi), radiated over accepted power, cells, steps, seconds, 1 = the
                       ///< fields had died away, 0 = the limit of steps came first
};

const double* nem_values( const NemResult* aResult, int32_t aWhat, size_t* aCount );

#ifdef __cplusplus
}
#endif

#endif
