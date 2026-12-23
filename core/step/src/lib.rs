/*
 * Netloom - PCB design for tablets
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

//! STEP (ISO 10303-21) models of parts as coloured triangles.
//!
//! part21 reads the file, shape makes curves and surfaces from its entities, style finds the colours,
//! brep the solids and their places, mesh turns faces into triangles; zstd unpacks the files that KiCad
//! keeps inside a board. No other libraries are used.

pub use netloom_em::ffi as em_ffi;

pub mod brep;
pub mod cdt;
pub mod curve;
pub mod geom;
pub mod math;
pub mod mesh;
pub mod nurbs_surface;
pub mod part21;
pub mod shape;
pub mod style;
pub mod surface;
pub mod zstd;

mod ffi;
