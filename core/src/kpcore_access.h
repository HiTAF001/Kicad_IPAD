/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Read access to what the C API handles hold, for other core modules (the AI door) that take
 * the app's kp_doc / kp_board and need the parsed board. Defined in kpcore.cpp.
 */
#ifndef NETLOOM_KPCORE_ACCESS_H
#define NETLOOM_KPCORE_ACCESS_H

#include <cstdint>
#include <vector>

struct kp_doc;
struct kp_board;

namespace kp
{

class Board;
class Document;

/// The parsed board (nullptr for a null handle).
const Board* BoardOf( const kp_board* aBoard );

/// Board parse index -> document item index (empty unless built from a kp_doc).
const std::vector<int>* DocMapOf( const kp_board* aBoard );

/// The document of a kp_doc (nullptr for a null handle).
Document* DocumentOf( kp_doc* aDoc );

} // namespace kp

#endif
