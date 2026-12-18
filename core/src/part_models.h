/*
 * Netloom - PCB design for tablets
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * 3D models that are not in the embedded library: kept inside the board file, or STEP files of its
 * project. The STEP converter is written in Rust (core/step); without it (NETLOOM_STEP not
 * defined) these parts stay boxes.
 */
#ifndef NETLOOM_PART_MODELS_H
#define NETLOOM_PART_MODELS_H

#include "board.h"
#include "libpack.h"
#include "model3d.h"

#include <map>
#include <mutex>
#include <string>
#include <string_view>

namespace kp
{

/// Converts a STEP file (also packed with zstd or gzip) to triangles. False when there is nothing to show.
bool ConvertStep( std::string_view aFile, Model3D& aOut );

/// Keeps what it converted, so that a board that changed a little is shown again quickly. The
/// methods may be called from any thread.
class PartModels
{
public:
    /// Looks up what the board asks for and KiCad's library (the pack, may be null) does not have, and
    /// converts the models inside the board. Returns the number of models that only a file of the project could give.
    int Update( const Board& aBoard, const LibPack* aPack );

    /// Whether a file with this path or name is such a model and not there yet.
    bool Wants( const std::string& aFilePath ) const;

    /// Converts a file of the project. False when nobody asks for it or it has nothing to show.
    bool Add( const std::string& aFilePath, std::string_view aData );

    /// All files were looked through: what is still missing is not there.
    void SearchDone();

    /// The model of a footprint's model path, null when there is none. It stays where it is.
    const Model3D* Find( const std::string& aModelPath ) const;

private:
    enum class State
    {
        WANTED,
        READY,
        ABSENT ///< not among the files, or a file with nothing to show
    };

    struct Entry
    {
        State   state = State::WANTED;
        Model3D model;
    };

    mutable std::mutex           m_mutex;
    std::map<std::string, Entry> m_entries; ///< by key( path )
};

} // namespace kp

#endif
