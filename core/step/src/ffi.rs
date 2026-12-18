//! The C interface (include/netloom_step.h).

use crate::brep;
use crate::mesh::Tolerance;
use crate::zstd;
use std::panic::{catch_unwind, AssertUnwindSafe};

/// The most that a packed file may have inside.
const UNPACKED_LIMIT: usize = 512 << 20;

struct FlatPart {
    color: [u8; 4],
    corners: Vec<f32>,
}

/// A converted model; the C side holds it by pointer only.
pub struct StepModel {
    parts: Vec<FlatPart>,
    faces: usize,
    failed: usize,
}

fn flat(parts: Vec<brep::Part>) -> Vec<FlatPart> {
    parts
        .into_iter()
        .map(|p| FlatPart {
            color: p.color,
            corners: p.triangles.iter().flatten().flat_map(|c| [c.x as f32, c.y as f32, c.z as f32]).collect(),
        })
        .collect()
}

fn convert(bytes: &[u8], tol: &Tolerance) -> Result<(Vec<brep::Part>, brep::Report), String> {
    if zstd::is_packed(bytes) {
        return brep::convert(&zstd::unpack(bytes, UNPACKED_LIMIT)?, tol);
    }

    brep::convert(bytes, tol)
}

/// Null when the file has nothing to show; aError then holds the reason.
///
/// # Safety
/// `data` points to `length` bytes, `error` to `error_size` bytes or is null.
#[no_mangle]
pub unsafe extern "C" fn ns_step_convert(
    data: *const u8,
    length: usize,
    chord: f64,
    angle: f64,
    error: *mut u8,
    error_size: usize,
) -> *mut StepModel {
    let bytes = if data.is_null() { &[] } else { std::slice::from_raw_parts(data, length) };

    // a damaged file must never take the app down
    let result = catch_unwind(AssertUnwindSafe(|| convert(bytes, &Tolerance { chord, angle })))
        .unwrap_or_else(|_| Err("internal error".to_string()));

    match result {
        Ok((parts, report)) => {
            Box::into_raw(Box::new(StepModel { parts: flat(parts), faces: report.faces, failed: report.failed }))
        }
        Err(text) => {
            if !error.is_null() && error_size > 0 {
                let mut n = text.len().min(error_size - 1);

                while !text.is_char_boundary(n) {
                    n -= 1;
                }

                std::ptr::copy_nonoverlapping(text.as_ptr(), error, n);
                *error.add(n) = 0;
            }

            std::ptr::null_mut()
        }
    }
}

/// What a file packed with zstd has inside; null when it is not packed or damaged. To be given back
/// with ns_unpack_free.
///
/// # Safety
/// `data` points to `length` bytes, `size` is not null.
#[no_mangle]
pub unsafe extern "C" fn ns_unpack(data: *const u8, length: usize, size: *mut usize) -> *mut u8 {
    let bytes = if data.is_null() { &[] } else { std::slice::from_raw_parts(data, length) };

    let result = catch_unwind(AssertUnwindSafe(|| {
        if zstd::is_packed(bytes) { zstd::unpack(bytes, UNPACKED_LIMIT).ok() } else { None }
    }));

    let Some(out) = result.ok().flatten() else { return std::ptr::null_mut() };
    *size = out.len();
    Box::into_raw(out.into_boxed_slice()) as *mut u8
}

/// # Safety
/// `data` and `size` come from one call of ns_unpack; null is allowed.
#[no_mangle]
pub unsafe extern "C" fn ns_unpack_free(data: *mut u8, size: usize) {
    if !data.is_null() {
        drop(Box::from_raw(std::ptr::slice_from_raw_parts_mut(data, size)));
    }
}

/// # Safety
/// `model` comes from ns_step_convert and is not used afterwards; null is allowed.
#[no_mangle]
pub unsafe extern "C" fn ns_step_free(model: *mut StepModel) {
    if !model.is_null() {
        drop(Box::from_raw(model));
    }
}

/// # Safety
/// `model` comes from ns_step_convert; the counters may be null.
#[no_mangle]
pub unsafe extern "C" fn ns_step_parts(model: *const StepModel, faces: *mut usize, failed: *mut usize) -> usize {
    let Some(m) = model.as_ref() else { return 0 };

    if let Some(f) = faces.as_mut() {
        *f = m.faces;
    }

    if let Some(f) = failed.as_mut() {
        *f = m.failed;
    }

    m.parts.len()
}

/// Nine numbers per triangle in millimetres; `count` is the number of floats. Null when out of range.
///
/// # Safety
/// `model` comes from ns_step_convert, `color` points to 4 bytes or is null, `count` may be null.
#[no_mangle]
pub unsafe extern "C" fn ns_step_part(
    model: *const StepModel,
    index: usize,
    color: *mut u8,
    count: *mut usize,
) -> *const f32 {
    let Some(p) = model.as_ref().and_then(|m| m.parts.get(index)) else { return std::ptr::null() };

    if !color.is_null() {
        std::ptr::copy_nonoverlapping(p.color.as_ptr(), color, 4);
    }

    if let Some(c) = count.as_mut() {
        *c = p.corners.len();
    }

    p.corners.as_ptr()
}
