/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * The order of the triangles inside a draw group: neighbours on the board become neighbours in the
 * index buffer, cut into parts with a box each, so that a renderer can leave out what is off the
 * screen. The round ends of strokes and the outer rims of circles come after everything else of
 * their group; far away they are smaller than a pixel and can be left out too.
 */
#ifndef NETLOOM_MESH_PARTS_H
#define NETLOOM_MESH_PARTS_H

#include "mesh.h"
#include "mesh_acc.h"

#include <cstdint>
#include <vector>

namespace kp
{

/// The triangles of one item in an accumulator.
struct PartItem
{
    uint32_t start = 0; ///< in Acc::i
    uint32_t count = 0;
    uint32_t id = 0;    ///< index in the lists of ranges that AppendParts fills
};

struct IndexRun
{
    uint32_t start = 0;
    uint32_t count = 0;
};

/**
 * Appends an accumulator to the mesh as the triangles of aGroup (start, count and parts of the group
 * are set here). aItems are in the order of their triangles; what lies between them belongs to no item.
 * The places of the triangles of item id in Mesh::indices go to aBody[id] and aFine[id].
 */
void AppendParts( Mesh& aMesh, DrawGroup& aGroup, const Acc& aAcc, const std::vector<PartItem>& aItems,
                  std::vector<IndexRun>& aBody, std::vector<IndexRun>& aFine );

} // namespace kp

#endif
