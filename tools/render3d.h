/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Software renderer of the 3D view for tests: follows the same recipe as the apps.
 */
#ifndef NETLOOM_RENDER3D_H
#define NETLOOM_RENDER3D_H

#include "kpcore.h"

/// kpcli render3d <board> <out.png> [width] [options]; aLoad opens a board file.
int CmdRender3D( int argc, char** argv, kp_board* ( *aLoad )( const char* aPath ) );

/// kpcli step <board> <out.step> [--models pack] [--project folder] [--parts none|boxes|models]
/// [--origin centre|drill|page] [--vias] [--date ISO]
int CmdStep( int argc, char** argv, kp_board* ( *aLoad )( const char* aPath ) );

/// kpcli stepcheck <file.step>: reads a file of the above back: references, closed solids, box and volume.
int CmdStepCheck( const char* aPath );

/// kpcli check3d <board>: the camera keeps its promises (fit, pan, zoom, depth range) from many directions.
int CmdCheckCamera( const char* aPath, kp_board* ( *aLoad )( const char* aPath ) );

#endif
