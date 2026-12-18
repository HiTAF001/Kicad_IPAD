/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Makes the pack of 3D models from the GLB files of tools/library/export_models.py.
 */
#ifndef NETLOOM_MODEL_PACK_H
#define NETLOOM_MODEL_PACK_H

/// kpcli libpack models <work folder of export_models.py> <out.nlpack> [--version V]
int PackModels( int argc, char** argv );

/// kpcli libpack modelsfor <pack> <out.nlpack> <board.kicad_pcb>...: only the models those boards use.
int PackModelsFor( int argc, char** argv );

/// kpcli libpack checkmodels <pack>: every model decodes to valid triangles, survives a second
/// encoding, and damaged copies are refused or harmless.
int CheckModels( const char* aPack );

/// Reads a VRML, STL or OBJ file, prints what is in it, then reads thousands of damaged copies.
int CheckMesh( const char* aFile );

#endif
