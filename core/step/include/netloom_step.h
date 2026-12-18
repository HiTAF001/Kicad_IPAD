/*
 * Netloom - PCB design for tablets
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * C interface of the STEP converter (Rust, core/step).
 */
#ifndef NETLOOM_STEP_H
#define NETLOOM_STEP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct StepModel StepModel;

/// aData: a STEP file, as it is or packed with zstd. aChord in mm, aAngle in radians. NULL when the file has nothing to show; aError then says why.
StepModel* ns_step_convert( const uint8_t* aData, size_t aLength, double aChord, double aAngle, char* aError,
                            size_t aErrorSize );
void ns_step_free( StepModel* aModel );

/// Number of parts (one per colour); aFaces and aFailed may be NULL.
size_t ns_step_parts( const StepModel* aModel, size_t* aFaces, size_t* aFailed );

/// Nine floats per triangle (mm); aCount is the number of floats. aColor: R, G, B, A.
const float* ns_step_part( const StepModel* aModel, size_t aIndex, uint8_t* aColor, size_t* aCount );

/// What a file packed with zstd has inside, NULL when it is not packed or damaged; ns_unpack_free takes it back.
uint8_t* ns_unpack( const uint8_t* aData, size_t aLength, size_t* aSize );
void ns_unpack_free( uint8_t* aUnpacked, size_t aSize );

#ifdef __cplusplus
}
#endif

#endif
