//! Faces to triangles.
//!
//! The edges of a face are carried into the (u, v) plane of its surface and cut open where the surface
//! closes on itself. The polygon is triangulated there (cdt), scaled so that one unit is about one
//! allowed step, and points are added inside until the triangles follow the surface. No point is ever
//! added on an edge of the face, so neighbouring faces join without gaps.

use crate::cdt::{self, Net};
use crate::geom::{Curve, Surface};
use crate::math::V3;
use std::collections::HashSet;
use std::f64::consts::PI;

#[derive(Clone, Copy, Debug)]
pub struct Tolerance {
    /// Largest distance between a triangle and the true surface, in the unit of the file.
    pub chord: f64,
    /// Largest angle between neighbouring pieces, in radians.
    pub angle: f64,
}

impl Tolerance {
    /// The angle one straight piece may cover on a circle of this radius.
    fn step(&self, radius: f64) -> f64 {
        let r = radius.abs();
        let by_chord = if r > self.chord { 2.0 * (1.0 - self.chord / r).acos() } else { PI / 2.0 };
        by_chord.min(self.angle).clamp(PI / 64.0, PI / 3.0)
    }
}

const MAX_TRIANGLES: usize = 20_000;

// ---- Edges ---------------------------------------------------------------------------------------

/// Points along an edge, start and end included exactly as given. `forward`: the curve runs from start to end.
pub fn sample_edge(curve: &Curve, start: V3, end: V3, forward: bool, tol: &Tolerance) -> Vec<V3> {
    if matches!(curve, Curve::Line { .. }) {
        return vec![start, end];
    }

    let (a, b) = if forward { (start, end) } else { (end, start) };
    let closed = a.dist(b) < 1e-7;
    let (mut t0, mut t1) = (curve.param(a), curve.param(b));
    let mut wrap = curve.period();

    if let Some(p) = wrap {
        t1 = t0 + (t1 - t0).rem_euclid(p);

        if closed || t1 - t0 < 1e-9 {
            t1 = t0 + p;
        }
    } else if let Some((lo, hi)) = curve.range() {
        let size = hi - lo;

        if curve.point(lo).dist(curve.point(hi)) < 1e-6 {
            // the seam of a closed curve is at both ends of its range
            t0 = if hi - t0 < 1e-6 * size { lo } else { t0 };
            t1 = if t1 - lo < 1e-6 * size { hi } else { t1 };
            wrap = Some(size);

            if closed {
                t1 = t0 + size;
            } else if t1 <= t0 {
                t1 += size;
            }
        }
    }

    let at = |t: f64| match (wrap, curve.range()) {
        (Some(p), Some((lo, hi))) if t > hi => curve.point(lo + (t - lo) % p),
        _ => curve.point(t),
    };

    let mut out = vec![a];

    if let Curve::Circle { r, .. } = curve {
        let sweep = t1 - t0;
        let least = if sweep > 1.9 * PI { 8.0 } else { 1.0 };
        let n = (sweep / tol.step(*r) - 1e-6).ceil().max(least) as usize;
        out.extend((1..n).map(|i| at(t0 + sweep * i as f64 / n as f64)));
    } else {
        let mut breaks = vec![t0];

        match curve {
            Curve::Nurbs(c) => breaks.extend(breaks_between(&c.knots, t0, t1, wrap)),
            Curve::Polyline(p) => breaks.extend((1..p.len()).map(|i| i as f64).filter(|t| *t > t0 && *t < t1)),
            _ => breaks.extend((1..4).map(|i| t0 + (t1 - t0) * i as f64 / 4.0)),
        }

        breaks.push(t1);

        for (i, w) in breaks.windows(2).enumerate() {
            let last = i + 2 == breaks.len();
            let p = if i == 0 { a } else { at(w[0]) };
            let q = if last { b } else { at(w[1]) };
            halve(&at, (w[0], p), (w[1], q), tol, 0, &mut out);

            if !last {
                out.push(q);
            }
        }
    }

    out.push(b);

    if !forward {
        out.reverse();
    }

    out
}

fn breaks_between(knots: &[f64], t0: f64, t1: f64, wrap: Option<f64>) -> Vec<f64> {
    let eps = 1e-6 * (t1 - t0).abs();
    let mut out: Vec<f64> = knots
        .iter()
        .flat_map(|k| [*k, *k + wrap.unwrap_or(0.0)])
        .filter(|k| *k > t0 + eps && *k < t1 - eps)
        .collect();
    out.sort_by(f64::total_cmp);
    out.dedup_by(|x, y| *x - *y < eps);
    out
}

/// Adds the points strictly between the two ends (parameter and point of each).
fn halve(at: &impl Fn(f64) -> V3, a: (f64, V3), b: (f64, V3), tol: &Tolerance, depth: usize, out: &mut Vec<V3>) {
    if depth >= 9 {
        return;
    }

    let ((t0, p), (t1, q)) = (a, b);
    let [x, m, y] = [0.25, 0.5, 0.75].map(|k| at(t0 + (t1 - t0) * k));
    let chain = [p, x, m, y, q];
    let off = [x, m, y].into_iter().map(|c| line_distance(c, p, q)).fold(0.0, f64::max);
    let turn: f64 = chain.windows(3).map(|w| angle(w[1] - w[0], w[2] - w[1])).sum();

    // three of the four corners of the piece are inside it
    if off > tol.chord || (turn * 4.0 / 3.0 > tol.angle * 1.02 && off > tol.chord * 0.02) {
        let middle = ((t0 + t1) / 2.0, m);
        halve(at, a, middle, tol, depth + 1, out);
        out.push(m);
        halve(at, middle, b, tol, depth + 1, out);
    }
}

fn angle(a: V3, b: V3) -> f64 {
    if a.len() < 1e-12 || b.len() < 1e-12 {
        return 0.0;
    }

    a.cross(b).len().atan2(a.dot(b))
}

fn line_distance(p: V3, a: V3, b: V3) -> f64 {
    let d = b - a;
    let l2 = d.dot(d);
    let t = if l2 > 1e-24 { ((p - a).dot(d) / l2).clamp(0.0, 1.0) } else { 0.0 };
    p.dist(a + d * t)
}

// ---- The (u, v) plane ----------------------------------------------------------------------------

#[derive(Clone, Copy, Debug)]
struct Pt {
    uv: [f64; 2],
    p: V3,
}

/// A loop in the plane. From its last point it goes on to its first one, `wrap` periods away.
#[derive(Clone, Debug)]
struct Ring {
    pts: Vec<Pt>,
    wrap: [i32; 2],
    /// Where the second copies of pole points are.
    poles: Vec<usize>,
}

struct Plane<'a> {
    surface: &'a Surface,
    period: [Option<f64>; 2],
    domain: [Option<(f64, f64)>; 2],
    size: f64,
    /// Steps per unit of u and v.
    scale: [f64; 2],
}

fn with(mut uv: [f64; 2], k: usize, x: f64) -> [f64; 2] {
    uv[k] = x;
    uv
}

impl Plane<'_> {
    /// The same place with parameters that the surface knows: a spline ends where its knots end.
    fn inside(&self, uv: [f64; 2]) -> [f64; 2] {
        [0, 1].map(|k| match (self.period[k], self.domain[k]) {
            (Some(p), Some((lo, hi))) if uv[k] < lo || uv[k] > hi => lo + (uv[k] - lo).rem_euclid(p),
            _ => uv[k],
        })
    }

    fn eval(&self, uv: [f64; 2]) -> V3 {
        let [u, v] = self.inside(uv);
        self.surface.point(u, v)
    }

    fn normal(&self, uv: [f64; 2]) -> V3 {
        let [u, v] = self.inside(uv);
        self.surface.normal(u, v)
    }

    /// How fast the surface moves with parameter k.
    fn speed(&self, uv: [f64; 2], k: usize) -> f64 {
        let [u, v] = self.inside(uv);
        let d = self.surface.derivs(u, v);
        (if k == 0 { d.0 } else { d.1 }).len()
    }

    /// Whether the surface shrinks to a point in direction k, so that this parameter means nothing here.
    fn pole(&self, uv: [f64; 2], k: usize) -> bool {
        let span = match (self.period[k], self.domain[k]) {
            (Some(p), _) => p,
            (_, Some((lo, hi))) => hi - lo,
            _ => return false,
        };
        self.speed(uv, k) * span < 1e-5 * self.size
    }

    fn scaled(&self, uv: [f64; 2]) -> [f64; 2] {
        [uv[0] * self.scale[0], uv[1] * self.scale[1]]
    }

    fn distance(&self, a: [f64; 2], b: [f64; 2]) -> f64 {
        let (a, b) = (self.scaled(a), self.scaled(b));
        (a[0] - b[0]).hypot(a[1] - b[1])
    }

    fn ring(&self, points: &[V3]) -> Ring {
        let n = points.len();
        let mut last = None;
        let raw: Vec<[f64; 2]> = points
            .iter()
            .map(|p| {
                let uv = self.surface.param(*p, last);
                last = Some(uv);
                [uv.0, uv.1]
            })
            .collect();
        let is_pole: Vec<[bool; 2]> = raw.iter().map(|uv| [self.pole(*uv, 0), self.pole(*uv, 1)]).collect();
        let start = is_pole.iter().position(|p| !p[0] && !p[1]).unwrap_or(0);
        let mut ring = Ring { pts: Vec::new(), wrap: [0; 2], poles: Vec::new() };
        let mut prev = raw[start];
        let mut pending: Option<(usize, Pt)> = None;

        for s in 0..=n {
            let i = (start + s) % n;
            let mut uv = raw[i];

            for k in 0..2 {
                if let Some(p) = self.period[k] {
                    uv[k] += ((prev[k] - uv[k]) / p).round() * p;
                }
            }

            if let (true, Some(k)) = (s > 0 && s < n, (0..2).find(|k| is_pole[i][*k])) {
                let q = Pt { uv: with(uv, k, prev[k]), p: points[i] };
                ring.pts.push(q);
                pending = Some((k, q));
                prev = q.uv;
                continue;
            }

            if let Some((k, q)) = pending.take() {
                ring.poles.push(ring.pts.len());
                ring.pts.push(Pt { uv: with(q.uv, k, uv[k]), p: q.p });
            }

            if s < n {
                ring.pts.push(Pt { uv, p: points[i] });
                prev = uv;
            } else {
                let first = ring.pts[0].uv;
                ring.wrap = [0, 1].map(|k| self.period[k].map_or(0, |p| ((uv[k] - first[k]) / p).round() as i32));
            }
        }

        ring
    }

    /// A step over a pole can go either way round; the closing of the loop and its direction tell which.
    fn settle_poles(&self, ring: &mut Ring, same_sense: bool) {
        for k in 0..2 {
            let Some(p) = self.period[k] else { continue };

            if let (Some(at), true) = (ring.poles.last().copied(), ring.wrap[k] != 0) {
                let shift = -ring.wrap[k] as f64 * p;
                ring.pts[at..].iter_mut().for_each(|q| q.uv[k] += shift);
                ring.wrap[k] = 0;
            }

            if ring.poles.len() == 2 && ring.wrap == [0, 0] {
                let part = ring.poles[0]..ring.poles[1];
                let sign = if same_sense { 1.0 } else { -1.0 };

                for shift in [0.0, p, -2.0 * p] {
                    ring.pts[part.clone()].iter_mut().for_each(|q| q.uv[k] += shift);

                    if self.area(&ring.pts) * sign > 1e-9 {
                        break;
                    }
                }
            }
        }

        // points along the pole lines, which are lines only in the plane
        for at in std::mem::take(&mut ring.poles).into_iter().rev() {
            let between = self.line(ring.pts[at - 1], ring.pts[at], true);
            ring.pts.splice(at..at, between);
        }
    }

    /// Twice the area in the scaled plane, positive when counter-clockwise.
    fn area(&self, pts: &[Pt]) -> f64 {
        (0..pts.len())
            .map(|i| {
                let (a, b) = (self.scaled(pts[i].uv), self.scaled(pts[(i + 1) % pts.len()].uv));
                a[0] * b[1] - a[1] * b[0]
            })
            .sum()
    }

    /// Points between a and b, one step apart. At a pole all of them are the same point in space.
    fn line(&self, a: Pt, b: Pt, pole: bool) -> Vec<Pt> {
        let n = self.distance(a.uv, b.uv).ceil().clamp(1.0, 256.0) as usize;
        (1..n)
            .map(|i| {
                let t = i as f64 / n as f64;
                let uv = [0, 1].map(|k| a.uv[k] + (b.uv[k] - a.uv[k]) * t);
                Pt { uv, p: if pole { a.p } else { self.eval(uv) } }
            })
            .collect()
    }

    fn moved(&self, pts: &[Pt], k: usize, periods: f64) -> Vec<Pt> {
        let shift = self.period[k].unwrap_or(0.0) * periods;
        pts.iter().map(|q| Pt { uv: with(q.uv, k, q.uv[k] + shift), p: q.p }).collect()
    }

    /// The same wrapping loop, running the other way.
    fn reversed(&self, ring: &Ring, k: usize) -> Ring {
        let mut pts = vec![ring.pts[0]];
        pts.extend(self.moved(&ring.pts[1..], k, -ring.wrap[k] as f64).into_iter().rev());
        let wrap = [0, 1].map(|j| if j == k { -ring.wrap[j] } else { ring.wrap[j] });
        Ring { pts, wrap, poles: Vec::new() }
    }

    /// The wrapping loop from point i once around, the end point included.
    fn once_around(&self, ring: &Ring, k: usize, i: usize) -> Vec<Pt> {
        let mut out = ring.pts[i..].to_vec();
        out.extend(self.moved(&ring.pts[..=i], k, ring.wrap[k] as f64));
        out
    }

    /// Whether a cut from a to b stays clear of all loops.
    fn free(&self, rings: &[Ring], k: usize, a: [f64; 2], b: [f64; 2]) -> bool {
        let (a, b) = (self.scaled(a), self.scaled(b));
        let period = self.period[k].unwrap_or(0.0);
        let side = |p: [f64; 2], q: [f64; 2], r: [f64; 2]| (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0]);
        let near = |p: [f64; 2], q: [f64; 2]| (p[0] - q[0]).hypot(p[1] - q[1]) < 1e-9;

        rings.iter().all(|r| {
            let n = r.pts.len();
            (0..n).all(|i| {
                let (p, q) = (r.pts[i].uv, r.pts[(i + 1) % n].uv);
                let around = if i + 1 == n { r.wrap[k] as f64 } else { 0.0 };
                (-2..=2).all(|turn| {
                    let turn = turn as f64;
                    let p = self.scaled(with(p, k, p[k] + turn * period));
                    let q = self.scaled(with(q, k, q[k] + (turn + around) * period));
                    near(p, a)
                        || near(p, b)
                        || near(q, a)
                        || near(q, b)
                        || side(a, b, p) * side(a, b, q) > 0.0
                        || side(p, q, a) * side(p, q, b) > 0.0
                })
            })
        })
    }

    /// Whether a loop reaches all the way around the surface.
    fn spans_period(&self, ring: &Ring) -> bool {
        (0..2).any(|k| {
            let (lo, hi) = ring.pts.iter().fold((f64::MAX, f64::MIN), |m, q| (m.0.min(q.uv[k]), m.1.max(q.uv[k])));
            self.period[k].is_some_and(|p| hi - lo > 0.999 * p)
        })
    }

    /// Whether the face is on the side of larger values of the other parameter.
    fn face_is_up(&self, k: usize, ring: &Ring, same_sense: bool) -> bool {
        ((ring.wrap[k] > 0) == (k == 0)) == same_sense
    }

    fn middle(ring: &Ring, k: usize) -> f64 {
        ring.pts.iter().map(|p| p.uv[k]).sum::<f64>() / ring.pts.len() as f64
    }

    /// On a torus the face between two loops can be on either side of the first; moves b to the right one.
    fn beside(&self, k: usize, a: &Ring, b: &Ring, same_sense: bool) -> Ring {
        let up = self.face_is_up(k, a, same_sense);
        let Some(p) = self.period[1 - k].filter(|_| up != self.face_is_up(k, b, same_sense)) else { return b.clone() };
        let gap = Self::middle(b, 1 - k) - Self::middle(a, 1 - k);
        let wanted = if up { gap.rem_euclid(p) } else { gap.rem_euclid(p) - p };
        Ring { pts: self.moved(&b.pts, 1 - k, ((wanted - gap) / p).round()), ..b.clone() }
    }

    /// Cuts the surface open between two loops that go around it.
    fn join(&self, rings: &[Ring], k: usize, a: &Ring, b: &Ring) -> Vec<Pt> {
        let a = if a.wrap[k] < 0 { self.reversed(a, k) } else { a.clone() };
        let b = if b.wrap[k] > 0 { self.reversed(b, k) } else { b.clone() };
        let period = self.period[k].unwrap_or(1.0);
        let skip = 1 + b.pts.len() / 1500;
        let mut pairs: Vec<(f64, usize, usize, f64)> = Vec::new();

        for (i, p) in a.pts.iter().enumerate() {
            let nearest = b.pts.iter().enumerate().step_by(skip).map(|(j, q)| {
                let turns = ((p.uv[k] - q.uv[k]) / period).round();
                (self.distance(p.uv, with(q.uv, k, q.uv[k] + turns * period)), i, j, turns)
            });
            pairs.extend(nearest.min_by(|x, y| x.0.total_cmp(&y.0)));
        }

        pairs.sort_by(|x, y| x.0.total_cmp(&y.0));
        let clear = pairs.iter().take(400).find(|(_, i, j, turns)| {
            let q = b.pts[*j].uv;
            self.free(rings, k, a.pts[*i].uv, with(q, k, q[k] + turns * period))
        });
        let Some((_, i, j, turns)) = clear.or(pairs.first()).copied() else { return Vec::new() };
        let mut out = self.once_around(&a, k, i);
        let back = self.moved(&self.once_around(&b, k, j), k, turns + 1.0);
        let cut = self.line(out[0], back[back.len() - 1], false);
        out.extend(self.moved(&cut, k, 1.0));
        out.extend(back);
        out.extend(cut.into_iter().rev());
        out
    }

    /// Where the surface ends in a point: the values of the other parameter.
    fn pole_values(&self, k: usize, ring: &Ring) -> Vec<f64> {
        match (self.surface, self.domain[1 - k]) {
            (Surface::Sphere { .. }, _) => vec![-PI / 2.0, PI / 2.0],
            (Surface::Cone { r, tan, .. }, _) if tan.abs() > 1e-9 => vec![-r / tan],
            (_, Some((lo, hi))) => {
                let uv = ring.pts[0].uv;
                [lo, hi].into_iter().filter(|x| self.pole(with(uv, 1 - k, *x), k)).collect()
            }
            _ => self.search_poles(k, ring),
        }
    }

    /// The nearest place on each side where a surface of revolution meets its axis.
    fn search_poles(&self, k: usize, ring: &Ring) -> Vec<f64> {
        let start = ring.pts[0].uv;
        let speed = |x: f64| self.speed(with(start, 1 - k, x), k);
        let reach = self.period[1 - k].unwrap_or(4.0 * self.size / self.speed(start, 1 - k).max(1e-9));
        let mut out = Vec::new();

        for sign in [-1.0, 1.0] {
            let x = |i: usize| start[1 - k] + sign * reach * i as f64 / 400.0;
            let dip = (1..400).find(|i| speed(x(*i)) <= speed(x(i - 1)) && speed(x(*i)) <= speed(x(i + 1)));

            if let Some(i) = dip {
                let (mut a, mut b) = (x(i - 1), x(i + 1));

                for _ in 0..80 {
                    let (p, q) = (a + (b - a) / 3.0, b - (b - a) / 3.0);

                    if speed(p) < speed(q) {
                        b = q;
                    } else {
                        a = p;
                    }
                }

                if self.pole(with(start, 1 - k, (a + b) / 2.0), k) {
                    out.push((a + b) / 2.0);
                }
            }
        }

        out
    }

    /// The pole on the left of a loop that goes around the surface in direction k.
    fn pole_on_left(&self, k: usize, ring: &Ring, same_sense: bool) -> Option<f64> {
        let middle = Self::middle(ring, 1 - k);
        let up = self.face_is_up(k, ring, same_sense);
        let poles = self.pole_values(k, ring);
        poles.iter().copied().find(|v| (*v > middle) == up).or(poles.first().copied())
    }

    /// Closes a single loop around the surface at that pole.
    fn close_at_pole(&self, rings: &[Ring], k: usize, ring: &Ring, same_sense: bool) -> Option<Vec<Pt>> {
        let pole = self.pole_on_left(k, ring, same_sense)?;
        let a = if ring.wrap[k] < 0 { self.reversed(ring, k) } else { ring.clone() };
        let end = |p: &Pt| with(p.uv, 1 - k, pole);
        let i = (0..a.pts.len()).find(|i| self.free(rings, k, a.pts[*i].uv, end(&a.pts[*i]))).unwrap_or(0);
        let mut out = self.once_around(&a, k, i);
        let tip = Pt { uv: end(&out[0]), p: self.eval(end(&out[0])) };
        let far = self.moved(&[tip], k, 1.0)[0];
        let cut = self.line(out[0], tip, false);
        out.extend(self.moved(&cut, k, 1.0));
        out.push(far);
        out.extend(self.line(far, tip, true));
        out.push(tip);
        out.extend(cut.into_iter().rev());
        Some(out)
    }

    /// The whole surface as a rectangle that starts at `from`; None when the surface is not closed.
    fn everything(&self, from: [f64; 2]) -> Option<Vec<Pt>> {
        let mut lo = [0.0; 2];
        let mut hi = [0.0; 2];

        for k in 0..2 {
            (lo[k], hi[k]) = match (self.period[k], self.domain[k]) {
                (Some(p), _) => (from[k], from[k] + p),
                (None, Some(d)) => d,
                _ => return None,
            };
        }

        // a direction that does not close on itself must end in a pole on both sides
        let closed = (0..2).all(|k| self.period[k].is_some() || (self.pole(lo, 1 - k) && self.pole(hi, 1 - k)));

        if !closed || self.period == [None, None] {
            return None;
        }

        let corner = Pt { uv: lo, p: self.eval(lo) };
        let corner_at = |uv: [f64; 2]| {
            // corners that are the same point in space get exactly the same numbers
            let same = (0..2).all(|k| uv[k] == lo[k] || self.period[k].is_some() || self.pole(with(uv, k, lo[k]), k));
            Pt { uv, p: if same { corner.p } else { self.eval(uv) } }
        };
        let pole_top = self.period[1].is_none();
        let pole_right = self.period[0].is_none();
        let c10 = if pole_right { Pt { uv: [hi[0], lo[1]], p: self.eval([hi[0], lo[1]]) } } else { corner_at([hi[0], lo[1]]) };
        let c01 = if pole_top { Pt { uv: [lo[0], hi[1]], p: self.eval([lo[0], hi[1]]) } } else { corner_at([lo[0], hi[1]]) };
        let c11 = Pt { uv: hi, p: if pole_right { c10.p } else { c01.p } };
        let bottom = self.line(corner, c10, pole_top);
        let left = self.line(corner, c01, pole_right);
        let copy = |pts: &[Pt], k: usize| pts.iter().map(|q| Pt { uv: with(q.uv, k, hi[k]), p: q.p }).collect::<Vec<_>>();
        let top = if pole_top { self.line(c01, c11, true) } else { copy(&bottom, 1) };
        let right = if pole_right { self.line(c10, c11, true) } else { copy(&left, 0) };
        let mut out = vec![corner];
        out.extend(bottom);
        out.push(c10);
        out.extend(right);
        out.push(c11);
        out.extend(top.into_iter().rev());
        out.push(c01);
        out.extend(left.into_iter().rev());
        Some(out)
    }
}

/// Steps per unit along a row of points with a direction each, from the sharpest bend.
fn density(points: &[V3], dirs: &[V3], length: f64, tol: &Tolerance) -> f64 {
    let n = points.len().max(2) - 1;
    let most = (0..n)
        .map(|i| {
            let turn = angle(dirs[i], dirs[i + 1]);

            if turn < 1e-6 {
                0.0
            } else {
                turn / tol.step(points[i].dist(points[i + 1]) / turn)
            }
        })
        .fold(0.0, f64::max);
    (most * n as f64).max(0.25) / length.max(1e-12)
}

fn scales(plane: &Plane, lo: [f64; 2], hi: [f64; 2], tol: &Tolerance) -> [f64; 2] {
    let span = [0, 1].map(|k| (hi[k] - lo[k]).max(1e-12));
    // a long spline can wind many times: look at each of its pieces
    let pieces = plane.surface.pieces();
    let flat = |k: usize| 0.25 / span[k];
    let row = |k: usize, normals: bool| {
        let n = (4 * pieces[k]).clamp(12, 400);
        (0..=4)
            .map(|j| {
                let across = lo[1 - k] + span[1 - k] * j as f64 / 4.0;
                let uv = |i: usize| with(with(lo, 1 - k, across), k, lo[k] + span[k] * i as f64 / n as f64);
                let points: Vec<V3> = (0..=n).map(|i| plane.eval(uv(i))).collect();
                let dirs: Vec<V3> = (0..=n)
                    .map(|i| {
                        let [u, v] = plane.inside(uv(i));
                        let d = plane.surface.derivs(u, v);

                        match (normals, k) {
                            (true, _) => plane.normal(uv(i)),
                            (_, 0) => d.0,
                            _ => d.1,
                        }
                    })
                    .collect();
                density(&points, &dirs, span[k], tol)
            })
            .fold(0.0, f64::max)
    };

    match plane.surface {
        Surface::Plane { .. } => [1.0, 1.0],
        Surface::Cylinder { r, .. } => [1.0 / tol.step(*r), flat(1)],
        Surface::Cone { r, tan, .. } => {
            let most = (r + lo[1] * tan).abs().max((r + hi[1] * tan).abs());
            [1.0 / tol.step(most), flat(1)]
        }
        Surface::Sphere { r, .. } => [1.0 / tol.step(*r); 2],
        Surface::Torus { major, minor, .. } => [1.0 / tol.step(major.abs() + minor.abs()), 1.0 / tol.step(*minor)],
        Surface::Revolution { .. } => [row(0, false), row(1, false)],
        Surface::Extrusion { .. } => [row(0, false), flat(1)],
        Surface::Nurbs(_) => [row(0, true), row(1, true)],
    }
}

fn even_odd(polygons: &[Vec<[f64; 2]>], p: [f64; 2]) -> bool {
    let mut inside = false;

    for poly in polygons {
        for i in 0..poly.len() {
            let (a, b) = (poly[i], poly[(i + 1) % poly.len()]);

            if (a[1] > p[1]) != (b[1] > p[1]) && p[0] < a[0] + (p[1] - a[1]) / (b[1] - a[1]) * (b[0] - a[0]) {
                inside = !inside;
            }
        }
    }

    inside
}

// ---- Faces ---------------------------------------------------------------------------------------

/// Adds the triangles of a face, counter-clockwise seen from outside. The loops are closed (the first
/// point is not repeated) and have the face on their left.
pub fn mesh_face(
    surface: &Surface,
    loops: &[Vec<V3>],
    same_sense: bool,
    tol: &Tolerance,
    out: &mut Vec<[V3; 3]>,
) -> Result<(), String> {
    let mut loops = loops.to_vec();

    for l in &mut loops {
        l.dedup();

        while l.len() > 1 && l.first() == l.last() {
            l.pop();
        }
    }

    // what is left of a loop that is one point or goes back on itself has no area
    let some = !loops.is_empty();
    loops.retain(|l| l.len() > 2);

    if some && loops.is_empty() {
        return Ok(());
    }

    if loops.iter().flatten().any(|p| !p.dot(*p).is_finite()) {
        return Err("a point is not a number".to_string());
    }

    let size = match (surface, loops.iter().flatten().next()) {
        (_, Some(first)) => loops.iter().flatten().map(|p| p.dist(*first)).fold(0.0, f64::max),
        (Surface::Sphere { r, .. }, None) => r.abs(),
        (Surface::Torus { major, .. }, None) => major.abs(),
        (_, None) => 1.0,
    };

    if size <= 0.0 {
        return Err("no size".to_string());
    }

    let (pu, pv) = surface.periods();
    let mut plane = Plane { surface, period: [pu, pv], domain: surface.domain(), size, scale: [1.0; 2] };
    let mut rings: Vec<Ring> = loops.iter().map(|l| plane.ring(l)).collect();
    let mut lo = [f64::MAX; 2];
    let mut hi = [f64::MIN; 2];

    for q in rings.iter().flat_map(|r| &r.pts) {
        for k in 0..2 {
            lo[k] = lo[k].min(q.uv[k]);
            hi[k] = hi[k].max(q.uv[k]);
        }
    }

    if rings.is_empty() {
        for k in 0..2 {
            (lo[k], hi[k]) = plane.domain[k].or(plane.period[k].map(|p| (0.0, p))).unwrap_or((0.0, 1.0));
        }
    }

    // a single loop around the surface: the face reaches to the pole
    if let (1, Some(r)) = (rings.iter().filter(|r| r.wrap != [0, 0]).count(), rings.iter().find(|r| r.wrap != [0, 0])) {
        let k = if r.wrap[0] != 0 { 0 } else { 1 };

        if let Some(v) = plane.pole_on_left(k, r, same_sense) {
            lo[1 - k] = lo[1 - k].min(v);
            hi[1 - k] = hi[1 - k].max(v);
        }
    }

    plane.scale = scales(&plane, lo, hi, tol);

    if plane.scale.iter().chain(&lo).chain(&hi).any(|x| !x.is_finite()) {
        return Err("bad parameters".to_string());
    }

    rings.iter_mut().for_each(|r| plane.settle_poles(r, same_sense));
    let polygons = open_up(&plane, &rings, same_sense, lo)?;
    let (net, at) = fill(&plane, &polygons, tol)?;
    let before = out.len();

    for t in net.tris.iter().filter(|t| t.inside) {
        let [a, b, c] = t.v.map(|v| at[v].p);

        if a != b && b != c && c != a {
            out.push(if same_sense { [a, b, c] } else { [a, c, b] });
        }
    }

    if out.len() == before {
        Err("no triangles".to_string())
    } else {
        Ok(())
    }
}

/// The loops as ordinary polygons: one around everything and the holes in it.
fn open_up(plane: &Plane, rings: &[Ring], same_sense: bool, lo: [f64; 2]) -> Result<Vec<Vec<Pt>>, String> {
    let around: Vec<(usize, &Ring)> = rings.iter().enumerate().filter(|(_, r)| r.wrap != [0, 0]).collect();
    let mut used = Vec::new();

    let outer = if let Some((first, a)) = around.first() {
        let k = if a.wrap[0] != 0 { 0 } else { 1 };

        if around.len() > 2 || around.iter().any(|(_, r)| r.wrap[k].abs() != 1 || r.wrap[1 - k] != 0) {
            return Err("loops wind around the surface more than once".to_string());
        }

        used.push(*first);

        if let Some((second, b)) = around.get(1) {
            used.push(*second);
            plane.join(rings, k, a, &plane.beside(k, a, b, same_sense))
        } else {
            plane.close_at_pole(rings, k, a, same_sense).ok_or("the face is open")?
        }
    } else {
        let area = |i: usize| plane.area(&rings[i].pts);
        let largest = (0..rings.len()).max_by(|a, b| area(*a).abs().total_cmp(&area(*b).abs()));
        let whole = match largest {
            None => Some(plane.everything(lo).ok_or("the face has no edge")?),
            // a loop the other way round is a hole in a closed surface. But when it goes along a seam and back
            // it is the outline itself, only written the wrong way round.
            Some(i) if (area(i) > 0.0) != same_sense && !plane.spans_period(&rings[i]) => {
                let from = [0, 1].map(|k| {
                    let (a, b) = rings[i].pts.iter().fold((f64::MAX, f64::MIN), |m, q| (m.0.min(q.uv[k]), m.1.max(q.uv[k])));
                    (a + b - plane.period[k].unwrap_or(0.0)) / 2.0
                });
                plane.everything(from)
            }
            _ => None,
        };

        whole.unwrap_or_else(|| {
            let i = largest.unwrap_or(0);
            used.push(i);
            rings[i].pts.clone()
        })
    };

    let outline = vec![outer.iter().map(|q| plane.scaled(q.uv)).collect::<Vec<_>>()];
    let mut polygons = vec![outer];
    let turns = |k: usize| if plane.period[k].is_some() { vec![0.0, 1.0, -1.0, 2.0, -2.0] } else { vec![0.0] };

    for r in rings.iter().enumerate().filter(|(i, _)| !used.contains(i)).map(|(_, r)| r) {
        // the copy of the hole that lies inside the outline
        let found = turns(0)
            .into_iter()
            .flat_map(|a| turns(1).into_iter().map(move |b| (a, b)))
            .map(|(a, b)| plane.moved(&plane.moved(&r.pts, 0, a), 1, b))
            .find(|pts| even_odd(&outline, plane.scaled(pts[0].uv)));
        polygons.push(found.unwrap_or_else(|| r.pts.clone()));
    }

    Ok(polygons)
}

/// Triangulates the polygons and adds points until the triangles follow the surface.
fn fill(plane: &Plane, polygons: &[Vec<Pt>], tol: &Tolerance) -> Result<(Net, Vec<Pt>), String> {
    let flat: Vec<Vec<[f64; 2]>> = polygons.iter().map(|p| p.iter().map(|q| plane.scaled(q.uv)).collect()).collect();
    let mut lo = [f64::MAX; 2];
    let mut hi = [f64::MIN; 2];

    for p in flat.iter().flatten() {
        for k in 0..2 {
            lo[k] = lo[k].min(p[k]);
            hi[k] = hi[k].max(p[k]);
        }
    }

    let unit = (hi[0] - lo[0]).max(hi[1] - lo[1]) / cdt::SIZE as f64;

    if !(unit.is_finite() && unit > 0.0) {
        return Err("no area".to_string());
    }

    let to_grid = |p: [f64; 2]| [0, 1].map(|k| (((p[k] - lo[k]) / unit).round() as i64).clamp(0, cdt::SIZE));
    let mut net = Net::new();
    let mut at = vec![polygons[0][0]; 3];
    let mut ids = Vec::new();

    // all points first, because a point may lie on an edge of another polygon
    for (p, q) in flat.iter().flatten().zip(polygons.iter().flatten()) {
        let id = net.insert(to_grid(*p)).ok_or("a point is out of reach")?;
        ids.push(id);

        if id == at.len() {
            at.push(*q);
        }
    }

    let mut first = 0;
    let mut crossing = 0;

    for poly in &flat {
        let ring = &ids[first..first + poly.len()];
        first += poly.len();
        crossing += (0..ring.len()).filter(|i| !net.connect(ring[*i], ring[(i + 1) % ring.len()])).count();
    }

    // where edges cross there is a new point
    for p in &net.pts[at.len()..] {
        let uv = [0, 1].map(|k| (lo[k] + p[k] as f64 * unit) / plane.scale[k]);
        at.push(Pt { uv, p: plane.eval(uv) });
    }

    if crossing * 4 > ids.len() {
        return Err("the edges cross each other".to_string());
    }

    net.classify(|p| even_odd(&flat, [lo[0] + p[0] * unit, lo[1] + p[1] * unit]));

    if !matches!(plane.surface, Surface::Plane { .. }) {
        refine(plane, &mut net, &mut at, tol, &to_grid);
    }

    Ok((net, at))
}

fn refine(plane: &Plane, net: &mut Net, at: &mut Vec<Pt>, tol: &Tolerance, to_grid: &impl Fn([f64; 2]) -> cdt::Grid) {
    let mut seen: HashSet<(usize, usize)> = HashSet::new();

    for _ in 0..10 {
        let mut add: Vec<Pt> = Vec::new();

        for t in net.tris.iter().filter(|t| t.inside) {
            let mut split = false;

            for k in 0..3 {
                let (i, j) = (t.v[(k + 1) % 3], t.v[(k + 2) % 3]);

                // an edge is looked at once: it is good or gets a point in its middle
                if t.fixed[k] || !seen.insert((i.min(j), i.max(j))) {
                    continue;
                }

                let (a, b) = (at[i], at[j]);
                let uv = [0, 1].map(|k| (a.uv[k] + b.uv[k]) / 2.0);
                let p = plane.eval(uv);
                let off = line_distance(p, a.p, b.p);

                if off > 1.3 * tol.chord || (off > 0.1 * tol.chord && angle(plane.normal(a.uv), plane.normal(b.uv)) > 1.6 * tol.angle) {
                    add.push(Pt { uv, p });
                    split = true;
                }
            }

            if !split {
                let [a, b, c] = t.v.map(|v| at[v]);
                let uv = [0, 1].map(|k| (a.uv[k] + b.uv[k] + c.uv[k]) / 3.0);
                let p = plane.eval(uv);
                let off = (b.p - a.p).cross(c.p - a.p).unit().map_or(0.0, |n| (p - a.p).dot(n).abs());

                if off > 1.3 * tol.chord {
                    add.push(Pt { uv, p });
                }
            }
        }

        if add.is_empty() || net.tris.len() > MAX_TRIANGLES {
            return;
        }

        for q in add {
            if net.insert(to_grid(plane.scaled(q.uv))) == Some(at.len()) {
                at.push(q);
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::math::{v3, Frame};
    use std::collections::HashMap;

    const TOL: Tolerance = Tolerance { chord: 0.01, angle: 0.35 };
    const F: Frame = Frame::IDENTITY;

    fn circle(z: f64, r: f64, turned: bool) -> Vec<V3> {
        let c = Curve::Circle { f: Frame { o: v3(0.0, 0.0, z), ..F }, r };
        let mut p = sample_edge(&c, v3(r, 0.0, z), v3(r, 0.0, z), true, &TOL);
        p.pop();

        if turned {
            p.reverse();
        }

        p
    }

    /// Area and volume; every edge not on `loops` must be used once in each direction.
    fn measure(tris: &[[V3; 3]], loops: &[Vec<V3>]) -> (f64, f64) {
        let key = |p: V3| [p.x, p.y, p.z].map(|x| (x * 1e7).round() as i64);
        let mut edges: HashMap<_, i32> = HashMap::new();
        let mut sums = (0.0, 0.0);

        for t in tris {
            let n = (t[1] - t[0]).cross(t[2] - t[0]);
            sums.0 += n.len() / 2.0;
            sums.1 += t[0].dot(n) / 6.0;

            for k in 0..3 {
                *edges.entry((key(t[k]), key(t[(k + 1) % 3]))).or_default() += 1;
            }
        }

        for l in loops {
            for i in 0..l.len() {
                *edges.entry((key(l[(i + 1) % l.len()]), key(l[i]))).or_default() += 1;
            }
        }

        for ((a, b), n) in &edges {
            let back = edges.get(&(*b, *a)).copied().unwrap_or(0);
            assert_eq!(*n, back, "open edge {a:?} {b:?}");
        }

        sums
    }

    fn mesh(s: &Surface, loops: &[Vec<V3>], same: bool) -> (f64, f64, usize) {
        let mut out = Vec::new();
        mesh_face(s, loops, same, &TOL, &mut out).unwrap();
        let sums = measure(&out, loops);
        (sums.0, sums.1, out.len())
    }

    fn near(a: f64, b: f64, part: f64) {
        assert!((a - b).abs() <= part * b.abs(), "{a} is not {b}");
    }

    #[test]
    fn square_with_holes() {
        let sq = |x: f64, s: f64, turned: bool| {
            let mut p = vec![v3(x, x, 0.0), v3(x + s, x, 0.0), v3(x + s, x + s, 0.0), v3(x, x + s, 0.0)];
            if turned { p.reverse() }
            p
        };
        let loops = [sq(1.0, 2.0, true), sq(0.0, 10.0, false), sq(4.0, 1.0, true)];
        let (area, _, n) = mesh(&Surface::Plane { f: F }, &loops, true);
        near(area, 95.0, 1e-9);
        assert_eq!(n, 14);
    }

    #[test]
    fn cylinder_sides() {
        let s = Surface::Cylinder { f: F, r: 2.0 };
        let (bottom, top) = (circle(0.0, 2.0, false), circle(5.0, 2.0, true));
        let n = bottom.len();
        let (area, volume, count) = mesh(&s, &[bottom.clone(), top.clone()], true);
        near(area, 2.0 * PI * 2.0 * 5.0, 0.01);
        near(volume, 2.0 / 3.0 * PI * 4.0 * 5.0, 0.02);
        assert_eq!(count, 2 * n);

        // the same as one loop that uses the seam twice
        let mut one = bottom.clone();
        one.push(bottom[0]);
        let mut up = circle(5.0, 2.0, false);
        up.push(up[0]);
        up.reverse();
        one.extend(up);
        let mut out = Vec::new();
        mesh_face(&s, &[one], true, &TOL, &mut out).unwrap();
        near(measure(&out, &[bottom, top]).0, area, 1e-9);

        // a hole drilled from outside has its faces turned
        let (_, volume, _) = mesh(&s, &[circle(0.0, 2.0, true), circle(5.0, 2.0, false)], false);
        assert!(volume < 0.0);
    }

    #[test]
    fn cylinder_with_a_window() {
        let s = Surface::Cylinder { f: F, r: 2.0 };

        for start in [0.0, 1.0, 3.0, 6.2] {
            let at = |a: f64, z: f64| v3(2.0 * (start + a).cos(), 2.0 * (start + a).sin(), z);
            let mut hole: Vec<V3> = (0..=8).map(|i| at(i as f64 / 8.0, 1.0)).collect();
            hole.extend((0..=8).rev().map(|i| at(i as f64 / 8.0, 4.0)));
            hole.reverse();
            let (area, _, _) = mesh(&s, &[circle(0.0, 2.0, false), circle(5.0, 2.0, true), hole], true);
            near(area, 2.0 * PI * 10.0 - 6.0, 0.01);
        }
    }

    #[test]
    fn spheres() {
        let s = Surface::Sphere { f: F, r: 3.0 };
        let (area, volume, _) = mesh(&s, &[circle(0.0, 3.0, false)], true);
        near(area, 2.0 * PI * 9.0, 0.02);
        near(volume, 2.0 / 3.0 * PI * 27.0, 0.02);
        let (area, volume, _) = mesh(&s, &[circle(0.0, 3.0, true)], false);
        near(area, 2.0 * PI * 9.0, 0.02);
        assert!(volume < 0.0);

        // whole spheres: without a loop, and with the seam used up and down
        let (_, volume, _) = mesh(&s, &[], true);
        near(volume, 4.0 / 3.0 * PI * 27.0, 0.02);
        let arc = Curve::Circle { f: Frame { o: F.o, x: F.x, y: F.z, z: -F.y }, r: 3.0 };
        let mut seam = sample_edge(&arc, v3(0.0, 0.0, -3.0), v3(0.0, 0.0, 3.0), true, &TOL);
        let mut back = seam.clone();
        back.reverse();
        seam.pop();
        back.pop();
        seam.extend(back);
        let mut out = Vec::new();
        mesh_face(&s, &[seam], true, &TOL, &mut out).unwrap();
        near(measure(&out, &[]).1, 4.0 / 3.0 * PI * 27.0, 0.02);

        // an eighth, over the pole
        let quarter = |a: V3, b: V3, axis: V3| sample_edge(&Curve::Circle { f: Frame { o: F.o, x: a, y: b, z: axis }, r: 3.0 }, a * 3.0, b * 3.0, true, &TOL);
        let mut l = quarter(F.x, F.y, F.z);
        l.extend(quarter(F.y, F.z, F.x));
        l.extend(quarter(F.z, F.x, F.y));
        l.dedup();
        l.pop();
        near(mesh(&s, &[l], true).0, 4.0 * PI * 9.0 / 8.0, 0.02);
    }

    #[test]
    fn sphere_with_a_flat_side() {
        // a small loop that does not go around the axis: the face is everything else
        let s = Surface::Sphere { f: F, r: 3.0 };
        let r = (9.0f64 - 4.0).sqrt();
        let c = Curve::Circle { f: Frame { o: v3(2.0, 0.0, 0.0), x: F.y, y: F.z, z: F.x }, r };
        let mut l = sample_edge(&c, v3(2.0, r, 0.0), v3(2.0, r, 0.0), false, &TOL);
        l.pop();
        near(mesh(&s, &[l], true).0, 2.0 * PI * 3.0 * 5.0, 0.02);
    }

    #[test]
    fn tori_and_cones() {
        let t = Surface::Torus { f: F, major: 5.0, minor: 1.0 };
        let (area, volume, _) = mesh(&t, &[], true);
        near(area, 4.0 * PI * PI * 5.0, 0.02);
        near(volume, 2.0 * PI * PI * 5.0, 0.03);
        let (area, _, _) = mesh(&t, &[circle(0.0, 6.0, false), circle(0.0, 4.0, true)], true);
        near(area, 2.0 * PI * PI * 5.0, 0.02);
        let cone = Surface::Cone { f: F, r: 2.0, tan: -0.5 };
        let (area, volume, _) = mesh(&cone, &[circle(0.0, 2.0, false)], true);
        near(area, PI * 2.0 * 20f64.sqrt(), 0.02);
        near(volume, PI * 4.0 * 4.0 / 3.0, 0.02);

        // three quarters of it, with the tip as a corner
        let mut l: Vec<V3> = circle(0.0, 2.0, false).into_iter().filter(|p| !(p.x > 1e-9 && p.y < -1e-9)).collect();
        l.push(v3(0.0, 0.0, 4.0));
        assert!((mesh(&cone, &[l], true).0 - PI * 2.0 * 20f64.sqrt() * 0.75).abs() < 1.5);
    }

    #[test]
    fn edges() {
        let c = Curve::Circle { f: F, r: 1.0 };
        let (a, b) = (v3(1.0, 0.0, 0.0), v3(0.0, 1.0, 0.0));
        let short = sample_edge(&c, a, b, true, &TOL);
        let long = sample_edge(&c, a, b, false, &TOL);
        assert!(short.iter().all(|p| p.x > -1e-9 && p.y > -1e-9));
        assert!(long.iter().any(|p| p.x < -0.9));
        assert_eq!((long[0], long[long.len() - 1]), (a, b));
        let e = Curve::Ellipse { f: F, a: 4.0, b: 1.0 };
        let p = sample_edge(&e, v3(4.0, 0.0, 0.0), v3(4.0, 0.0, 0.0), true, &TOL);
        assert!(p.len() > 12 && p.len() < 60, "{}", p.len());
    }
}
