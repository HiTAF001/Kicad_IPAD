/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * Licensed under the MIT licence, see LICENSE.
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
