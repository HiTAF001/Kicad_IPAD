//! The C interface (include/netloom_em.h).

use crate::{Copper, Feed, Model, Results, solve};
use std::ffi::c_void;
use std::panic::{AssertUnwindSafe, catch_unwind};

#[repr(C)]
#[derive(Clone, Copy)]
pub struct NemRect {
    x0: f64,
    y0: f64,
    x1: f64,
    y1: f64,
    top: i32,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct NemVia {
    x: f64,
    y: f64,
    diameter: f64,
}

#[repr(C)]
pub struct NemModel {
    board: [f64; 4],
    height: f64,
    er: f64,
    tan_d: f64,
    copper: f64,
    rects: *const NemRect,
    rect_count: usize,
    vias: *const NemVia,
    via_count: usize,
    feed: i32,
    feed_box: [f64; 4],
    impedance: f64,
    f_min: f64,
    f_max: f64,
    f_far: f64,
    quality: f64,
    end_db: f64,
    threads: i32,
    steps: u32,
}

pub struct NemResult {
    impedance: Vec<f64>,
    reflection: Vec<f64>,
    pattern: Vec<f64>,
    numbers: [f64; 6],
}

impl From<Results> for NemResult {
    fn from(r: Results) -> Self {
        NemResult {
            impedance: r.z_in.concat(),
            reflection: r.s11.concat(),
            pattern: r.pattern,
            numbers: [
                r.directivity,
                r.efficiency,
                r.cells as f64,
                r.steps as f64,
                r.seconds,
                if r.settled { 1.0 } else { 0.0 },
            ],
        }
    }
}

type Tell = extern "C" fn(*mut c_void, f64) -> i32;

/// # Safety
/// `m` holds `count` items at `at` or none.
unsafe fn items<'a, T>(at: *const T, count: usize) -> &'a [T] {
    if at.is_null() || count == 0 { &[] } else { unsafe { std::slice::from_raw_parts(at, count) } }
}

/// # Safety
/// `model` and what it points to are valid during the call, `error` has `error_size` bytes or is null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn nem_solve(
    model: *const NemModel,
    points: usize,
    tell: Option<Tell>,
    context: *mut c_void,
    error: *mut u8,
    error_size: usize,
) -> *mut NemResult {
    let say = |text: &str| {
        if !error.is_null() && error_size > 0 {
            let n = text.len().min(error_size - 1);
            unsafe {
                std::ptr::copy_nonoverlapping(text.as_ptr(), error, n);
                *error.add(n) = 0;
            }
        }
    };
    say("");

    if model.is_null() {
        say("no model");
        return std::ptr::null_mut();
    }

    let m = unsafe { &*model };
    let b = m.feed_box;
    let (min, max) = ([b[0], b[1]], [b[2], b[3]]);
    let own = Model {
        board_min: [m.board[0], m.board[1]],
        board_max: [m.board[2], m.board[3]],
        height: m.height,
        er: m.er,
        tan_d: m.tan_d,
        copper: m.copper,
        rects: unsafe { items(m.rects, m.rect_count) }
            .iter()
            .map(|r| Copper { min: [r.x0, r.y0], max: [r.x1, r.y1], top: r.top != 0 })
            .collect(),
        vias: unsafe { items(m.vias, m.via_count) }.iter().map(|v| ([v.x, v.y], v.diameter)).collect(),
        feed: match m.feed {
            1 => Feed::GapX { min, max },
            2 => Feed::GapY { min, max },
            _ => Feed::Vertical { min, max },
        },
        impedance: m.impedance,
        f_min: m.f_min,
        f_max: m.f_max,
        f_far: m.f_far,
        quality: m.quality,
        end_db: m.end_db,
        threads: m.threads.max(0) as usize,
        steps: m.steps as u64,
    };

    // whatever the model is, the app must not go down with it
    let result = catch_unwind(AssertUnwindSafe(|| {
        solve(&own, points, &mut |part| tell.is_none_or(|t| t(context, part) != 0))
    }));

    match result {
        Ok(Ok(Some(r))) => Box::into_raw(Box::new(r.into())),
        Ok(Ok(None)) => std::ptr::null_mut(),
        Ok(Err(text)) => {
            say(&text);
            std::ptr::null_mut()
        }
        Err(_) => {
            say("internal error");
            std::ptr::null_mut()
        }
    }
}

/// # Safety
/// `result` comes from [`nem_solve`] and is not used again.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn nem_free(result: *mut NemResult) {
    if !result.is_null() {
        drop(unsafe { Box::from_raw(result) });
    }
}

/// # Safety
/// `result` comes from [`nem_solve`]; `count` may be null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn nem_values(result: *const NemResult, what: i32, count: *mut usize) -> *const f64 {
    let values: &[f64] = match (unsafe { result.as_ref() }, what) {
        (Some(r), 0) => &r.impedance,
        (Some(r), 1) => &r.reflection,
        (Some(r), 2) => &r.pattern,
        (Some(r), 3) => &r.numbers,
        _ => &[],
    };

    if let Some(n) = unsafe { count.as_mut() } {
        *n = values.len();
    }

    values.as_ptr()
}
