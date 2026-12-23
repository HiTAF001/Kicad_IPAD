/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * The board in 3D, ready for a renderer.
 *
 * World frame: millimetres, X right, Y up (minus the board's Y), Z out of the front side. The
 * back side of the board is at Z = 0, the front side at its thickness.
 *
 * The two faces of the board are flat, so they are painted in order from the triangles of the 2D
 * view (solder mask, copper under it, bare copper in the mask openings, silkscreen) with a stencil
 * buffer: no cutting of shapes is needed and the edges stay sharp at every zoom. Holes are left
 * out of the face, so the hole walls and whatever is behind them show through. Everything else
 * (board edge, hole walls, parts) is ordinary triangles with a depth buffer.
 *
 * To draw a frame: clear colour, depth and stencil; when the eye is above the front side paint
 * the passes of `front`, when it is below the back side those of `back`, in order and without a
 * depth test; then draw the instances with the depth test, the translucent ones last.
 */
#ifndef NETLOOM_SCENE3D_H
#define NETLOOM_SCENE3D_H

#include "board.h"
#include "libpack.h"
#include "mesh.h"
#include "model3d.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace kp
{

/// One step of painting a board face: a run of flat triangles at height z.
struct FacePass
{
    uint32_t             indexStart = 0, indexCount = 0;
    float                z = 0;
    std::array<float, 3> color { 0, 0, 0 }; ///< sRGB
    /// Paint where ( stencil & test ) == ( ref & test ), then set the stencil bits of `write` to ref.
    uint8_t              ref = 0, test = 0, write = 0;
    bool                 colorWrite = true, depthWrite = false;
};

struct Instance3D
{
    int                   mesh = 0;       ///< index into Scene3D::meshes
    int                   footprint = -1; ///< board footprint, -1 = the board itself
    bool                  translucent = false;
    bool                  box = false;       ///< in place of a missing model: a body made from the footprint
    bool                  clearPart = false; ///< the clear faces of the instance before it, see Scene3D::clear
    std::array<float, 12> matrix { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 }; ///< 3 rows of 4, mesh -> world
};

struct Scene3D
{
    std::vector<float>       flatVertices; ///< x, y in the board's own frame (Y down)
    std::vector<uint32_t>    flatIndices;
    std::vector<FacePass>    front, back;
    std::vector<Model3D>     meshes;
    std::vector<int>         clear; ///< per mesh: the mesh of the clear faces taken out of it, -1 = none
    std::vector<Instance3D>  instances;
    float                    min[3] = { 0, 0, 0 }, max[3] = { 0, 0, 0 };
    double                   thickness = 1.6;
    std::array<float, 3>     maskColor { 0, 0, 0 }; ///< of the front side, sRGB
    bool                     outlineClosed = true; ///< false: the edge is not closed, its box is used
    uint32_t                 faceStart = 0, faceCount = 0; ///< the board's outline in flatIndices
    int                      parts = 0;            ///< footprints that ask for a 3D model
    std::vector<std::string> missing;              ///< references of parts without a model at hand
};

class PartModels;

/// aModels may be null: every part is a likely body then, but for those aOwn (may be null) has a model for.
/// aMesh is the 2D mesh of aBoard.
void BuildScene3D( const Board& aBoard, const Mesh& aMesh, const LibPack* aModels, const PartModels* aOwn,
                   Scene3D& aOut );

/// The item of aModels for a path that leads into KiCad's own library ("${KICAD10_3DMODEL_DIR}/...",
/// "Package_SO.3dshapes/..."), -1 = none or the path leads elsewhere.
int32_t FindLibraryModel( const LibPack& aModels, const std::string& aPath );

/// The item of aModels that may stand in for a path whose file is not at hand, -1 = none: the same
/// name is enough. A model of the project goes first, its part may be another one of that name.
int32_t FindModel( const LibPack& aModels, const std::string& aPath );

/// A mesh with its clear faces in it again.
Model3D WholeMesh( const Scene3D& aScene, int aMesh );

} // namespace kp

#endif
