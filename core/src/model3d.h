/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * 3D models of parts as coloured triangles. A library pack (libpack.h) keeps thousands of them in
 * a small form: whole-number positions, triangles coded from their neighbours and no normals.
 * Decoding makes the normals again: faces that meet at a small angle are shaded as one round
 * surface, others get a sharp edge.
 *
 * Models are in KiCad's model frame: millimetres, X right, Y up (away from the viewer on the
 * board, opposite to the board's own Y axis), Z out of the board.
 *
 * Encoded model (little endian, varint as in libpack):
 *   'M', version (1), predictor (0..2), part count (varint)
 *   float32 step, x0, y0, z0; position = x0 + step * whole number
 *   per part: R, G, B, A, vertex count (varint), triangle count (varint)
 *   varint size + bytes of the triangle codes, of the explicit indices, then per axis the low and
 *   the high bytes of the position differences (zigzag)
 */
#ifndef NETLOOM_MODEL3D_H
#define NETLOOM_MODEL3D_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kp
{

/// A vertex as the renderers upload it (20 bytes).
struct Vertex3
{
    float   pos[3] = { 0, 0, 0 };
    int8_t  normal[4] = { 0, 0, 127, 0 }; ///< x, y, z as -127..127, unused
    uint8_t color[4] = { 255, 255, 255, 255 }; ///< sRGB
};

struct Model3D
{
    std::vector<Vertex3>  vertices;
    std::vector<uint32_t> indices; ///< triangles
    float                 min[3] = { 0, 0, 0 }, max[3] = { 0, 0, 0 };
};

/// The triangles of one colour, as a converter delivers them.
struct ModelPart
{
    uint8_t            color[4] = { 255, 255, 255, 255 };
    std::vector<float> corners; ///< 9 numbers per triangle
};

/// Positions closer than this (mm) become one: far finer than the tessellation of the models.
constexpr float MODEL_STEP = 0.004f;

/// Packs the parts; parts of the same colour are joined and flat triangles left out.
std::string EncodeModel( const std::vector<ModelPart>& aParts );

/// False when the data is damaged.
bool DecodeModel( std::string_view aData, Model3D& aOut );

/// Adds a triangle soup of one colour to aOut with normals as described above.
void AddSmoothTriangles( Model3D& aOut, const std::vector<float>& aPositions, const std::vector<uint32_t>& aIndices,
                         const uint8_t aColor[4] );

/// Bounding box of the vertices.
void UpdateBounds( Model3D& aModel );

} // namespace kp

#endif
