/*
 * Netloom - PCB design for tablets
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * What the readers of triangle files (VRML, STL, OBJ) share: numbers, polygons, parts by colour.
 */
#ifndef NETLOOM_TRIANGLE_SINK_H
#define NETLOOM_TRIANGLE_SINK_H

#include "model3d.h"

#include <array>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace kp
{

struct Point3
{
    double x = 0, y = 0, z = 0;
};

/// The number that a text begins with, whatever the computer's language is; 0 when there is none.
float ReadNumber( std::string_view aText );

/// Collects triangles in mm, one part per colour. Throws std::runtime_error when there are too many
/// or one lies absurdly far away, as in a damaged file.
class TriangleSink
{
public:
    using Color = std::array<double, 4>; ///< red, green, blue, opacity: 0 ... 1

    /// Light grey, for what has no colour of its own.
    static constexpr Color PLAIN { 0.8, 0.8, 0.8, 1 };

    explicit TriangleSink( std::vector<ModelPart>& aOut ) : m_out( aOut ) {}

    /// The triangles of a colour, good until the next call.
    std::vector<float>& Corners( const Color& aColor );

    void Triangle( const Point3& a, const Point3& b, const Point3& c, std::vector<float>& aCorners );

    /// Cuts a flat polygon, which may have dents, into triangles that turn the same way.
    void Polygon( const std::vector<Point3>& aPolygon, std::vector<float>& aCorners );

private:
    std::vector<ModelPart>&              m_out;
    std::unordered_map<uint32_t, size_t> m_parts; ///< by colour
    size_t                               m_count = 0;
};

} // namespace kp

#endif
