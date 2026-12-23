//! A planar antenna on a two-layer board, solved with the `ems` FDTD solver: copper rectangles on the
//! top and the bottom of one substrate, vias, and one lumped 50 ohm feed. Lengths are millimetres,
//! x to the right, y up, z = 0 the bottom copper and z = height the top copper.

use csx::primitives::BoxShape;
use csx::properties::{ConductingSheet, Material, PropertyKind};
use csx::{ContinuousStructure, Primitive, Property};
use ems::CompileOptions;
use ems::compile::{PoleWeighting, SheetModel};
use ems::engine::StopReason;
use ems::nf2ff::Nf2ffBox;
use ems::port::LumpedPort;
use ems::prelude::*;
use std::ops::ControlFlow;

pub mod ffi;
mod grid;

const EPS0: f64 = 8.854_187_812_8e-12;
const C0: f64 = 299_792_458.0;

/// A copper rectangle: corners and the side of the board it is on.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Copper {
    pub min: [f64; 2],
    pub max: [f64; 2],
    pub top: bool,
}

/// Where the feed drives the antenna.
#[derive(Debug, Clone, Copy, PartialEq)]
pub enum Feed {
    /// From the bottom copper up to the top copper, over the width of a line (x0, y0) - (x1, y1).
    Vertical { min: [f64; 2], max: [f64; 2] },
    /// Across a gap in the top copper, along y.
    GapY { min: [f64; 2], max: [f64; 2] },
    /// Across a gap in the top copper, along x.
    GapX { min: [f64; 2], max: [f64; 2] },
}

#[derive(Debug, Clone, PartialEq)]
pub struct Model {
    /// The board: its outline, thickness, dielectric constant and loss tangent.
    pub board_min: [f64; 2],
    pub board_max: [f64; 2],
    pub height: f64,
    pub er: f64,
    pub tan_d: f64,
    /// Copper thickness (mm); 0 = without loss.
    pub copper: f64,
    pub rects: Vec<Copper>,
    /// Centres and diameters of the vias.
    pub vias: Vec<([f64; 2], f64)>,
    pub feed: Feed,
    pub impedance: f64,
    /// The band of interest and the frequency of the far field (Hz; 0 = without one).
    pub f_min: f64,
    pub f_max: f64,
    pub f_far: f64,
    /// Cells: 1 = quick, 2 = finer (about 8 to 16 times the work).
    pub quality: f64,
    /// The calculation ends when the energy has fallen by so much (dB).
    pub end_db: f64,
    pub threads: usize,
    /// It ends after so many steps at the latest (0 = `MOST_STEPS`).
    pub steps: u64,
}

/// A field that has not died away by then does not do so any more in a reasonable time.
const MOST_STEPS: u64 = 400_000;

#[derive(Debug, Clone, Default, PartialEq)]
pub struct Results {
    pub freqs: Vec<f64>,
    /// Input impedance and reflection at the feed, real and imaginary part.
    pub z_in: Vec<[f64; 2]>,
    pub s11: Vec<[f64; 2]>,
    /// Far field: directivity (dBi), radiated over accepted power, and the directivity (linear) on a
    /// grid of theta = 0..180 and phi = 0..360 degrees every `STEP` degrees.
    pub directivity: f64,
    pub efficiency: f64,
    pub pattern: Vec<f64>,
    pub cells: usize,
    pub steps: u64,
    pub seconds: f64,
    /// The fields had died away at the end. Without it the numbers are rough.
    pub settled: bool,
    pub warnings: Vec<String>,
}

pub const STEP: usize = 5;

/// What a running calculation tells: 0..1 and whether it goes on.
pub type Tell<'a> = dyn FnMut(f64) -> bool + 'a;

/// None: stopped by `tell`.
pub fn solve(model: &Model, points: usize, tell: &mut Tell) -> std::result::Result<Option<Results>, String> {
    run(model, points, tell).map_err(|e| e.to_string())
}

fn run(m: &Model, points: usize, tell: &mut Tell) -> std::result::Result<Option<Results>, Box<dyn std::error::Error>> {
    let f0 = 0.5 * (m.f_min + m.f_max);
    let h = m.height;
    let mut s = ContinuousStructure::new();
    s.grid.delta_unit = 1e-3;

    let kappa = 2.0 * std::f64::consts::PI * f0 * EPS0 * m.er * m.tan_d;
    let substrate = s.add_property(Property::material("substrate", Material::new(m.er, kappa)));
    s.add_primitive(
        substrate,
        Primitive::new(BoxShape::new([m.board_min[0], m.board_min[1], 0.0], [m.board_max[0], m.board_max[1], h])),
    )?;

    let copper = if m.copper > 0.0 {
        s.add_property(Property::new(
            "copper",
            PropertyKind::ConductingSheet(ConductingSheet::new(5.8e7, m.copper * 1e-3)),
        ))
    } else {
        s.add_property(Property::metal("copper"))
    };
    let metal = s.add_property(Property::metal("via"));

    for r in &m.rects {
        let z = if r.top { h } else { 0.0 };
        s.add_primitive(
            copper,
            Primitive::new(BoxShape::new([r.min[0], r.min[1], z], [r.max[0], r.max[1], z])).with_priority(10),
        )?;
    }

    // the grid: parts of a wavelength in the air and over the board, finer at the copper's edges
    let q = m.quality.max(0.25);
    let wave = 1e3 * C0 / m.f_max;
    let air = wave / (16.0 * q);
    let inside = (wave / m.er.sqrt() / (20.0 * q)).min(air);
    let sizes = grid::Sizes { edge: inside / 3.0, inside, air, margin: 1e3 * C0 / m.f_min * 0.15 };
    let (lo, hi) = match m.feed {
        Feed::Vertical { min, max } | Feed::GapY { min, max } | Feed::GapX { min, max } => (min, max),
    };
    let sides: Vec<Vec<grid::Rect>> =
        [true, false].iter().map(|&top| m.rects.iter().filter(|r| r.top == top).map(|r| (r.min, r.max)).collect()).collect();

    for axis in 0..2 {
        s.grid.set_lines(axis, grid::plane(&sides, &[lo[axis], hi[axis]], [m.board_min[axis], m.board_max[axis]], axis, &sizes))?;
    }

    s.grid.set_lines(2, grid::height(h, (3.0 * q).round().max(2.0) as usize, &sizes))?;

    // a via is thinner than a cell: a wire up the nearest crossing of two lines
    let nearest = |axis: usize, x: f64| {
        s.grid.lines(axis).iter().copied().min_by(|a, b| (a - x).abs().total_cmp(&(b - x).abs())).unwrap_or(x)
    };
    let posts: Vec<[f64; 2]> = m.vias.iter().map(|(at, _)| [nearest(0, at[0]), nearest(1, at[1])]).collect();

    for p in posts {
        s.add_primitive(
            metal,
            Primitive::new(BoxShape::new([p[0], p[1], 0.0], [p[0], p[1], h])).with_priority(20),
        )?;
    }

    let (start, stop, axis) = match m.feed {
        Feed::Vertical { min, max } => ([min[0], min[1], 0.0], [max[0], max[1], h], Axis::Z),
        Feed::GapY { min, max } => ([min[0], min[1], h], [max[0], max[1], h], Axis::Y),
        Feed::GapX { min, max } => ([min[0], min[1], h], [max[0], max[1], h], Axis::X),
    };
    let port = LumpedPort::new(1, m.impedance, start, stop, axis).excite(1.0).add_to(&mut s)?;

    let width = 0.5 * (m.f_max - m.f_min) * 1.4;
    let mut fdtd = Fdtd::new()
        .waveform(Waveform::gaussian(f0, width.max(0.2 * f0)))
        .boundaries(Boundaries::all(Boundary::pml(grid::PML)))
        .end_criteria(EndCriteria::energy_decay_db(-m.end_db))
        .max_timesteps(if m.steps > 0 { m.steps } else { MOST_STEPS });

    if m.threads > 0 {
        fdtd = fdtd.threads(m.threads);
    }

    // the skin effect as a fitted surface impedance, much lighter than the solver's layered sheet
    let options = CompileOptions::default()
        .with_sheet_model(SheetModel::SurfaceImpedance)
        .with_pole_weighting(PoleWeighting::Averaged)
        .with_surface_band(0.5 * m.f_min, 1.5 * m.f_max);
    let mut sim = Simulation::with_options(&s, &fdtd, &options)?;
    let mut out = Results { warnings: sim.warnings().iter().map(|w| w.to_string()).collect(), ..Default::default() };
    let lines: Vec<Vec<f64>> = (0..3).map(|a| s.grid.lines(a).to_vec()).collect();
    out.cells = lines.iter().map(|l| l.len().max(1) - 1).product();

    let cut = |a: usize, low: bool| {
        let l = &lines[a];
        // two cells inside the absorbing layer's border
        if low { l[grid::PML + 2] } else { l[l.len() - 3 - grid::PML] }
    };
    let nf = if m.f_far > 0.0 {
        Some(sim.add_nf2ff(&Nf2ffBox::new(
            [cut(0, true), cut(1, true), cut(2, true)],
            [cut(0, false), cut(1, false), cut(2, false)],
            vec![m.f_far],
        ))?)
    } else {
        None
    };

    let mut stopped = false;
    let mut done: f64 = 0.0;
    // the energy falls only after the pulse, which takes this long
    let pulse = 3.6 / width.max(0.2 * f0);
    let result = sim.run_with(|p| {
        let part = 0.25 * (p.time / pulse).min(1.0) + 0.75 * (-p.energy_db / m.end_db).clamp(0.0, 1.0);
        done = done.max(part);

        if tell(done) {
            ControlFlow::Continue(())
        } else {
            stopped = true;
            ControlFlow::Break(())
        }
    })?;

    if stopped {
        return Ok(None);
    }

    if let Some(o) = result.outcome() {
        // energy out of nothing: such numbers must not be shown as a result
        if o.reason == StopReason::Diverged {
            return Err("unstable".into());
        }

        out.settled = matches!(o.reason, StopReason::EnergyDecay { .. });
        out.steps = o.steps;
        out.seconds = o.elapsed.as_secs_f64();
    }

    out.freqs = (0..points).map(|i| m.f_min + (m.f_max - m.f_min) * i as f64 / (points - 1).max(1) as f64).collect();
    let at = port.analyze(&result, &out.freqs)?;
    out.z_in = at.z_in().iter().map(|z| [z.re, z.im]).collect();
    out.s11 = at.s11().iter().map(|z| [z.re, z.im]).collect();

    if let Some(nf) = nf {
        let near = port.analyze(&result, &[m.f_far])?;
        let ff = sim.nf2ff(&nf);
        out.directivity = ff.max_directivity(0).dbi();
        out.efficiency = ff.radiated_power(0) / near.accepted_power()[0];

        for t in (0..=180).step_by(STEP) {
            for p in (0..=360).step_by(STEP) {
                let (th, ph) =
                    ((t as f64).to_radians().clamp(1e-6, std::f64::consts::PI - 1e-6), (p as f64).to_radians());
                out.pattern.push(ff.directivity(0, th, ph));
            }
        }
    }

    Ok(Some(out))
}
