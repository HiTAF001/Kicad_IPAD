//! B-spline surfaces, also rational ones.

use crate::curve::{basis, divide, pieces, spread, weighted};
use crate::math::V3;

#[derive(Clone, Debug)]
pub struct NurbsSurface {
    degree: [usize; 2],
    knots: [Vec<f64>; 2],
    count: [usize; 2],
    /// x, y, z times the weight, and the weight; v runs fastest.
    points: Vec<[f64; 4]>,
    /// Whether the surface ends where it begins, in u and in v.
    pub closed: [bool; 2],
    size: f64,
    /// Places to start a search from.
    grid: Vec<([f64; 2], V3)>,
}

impl NurbsSurface {
    /// Points row by row, v running fastest. None when the numbers do not fit together.
    pub fn new(degree: [usize; 2], knots: [Vec<f64>; 2], points: &[V3], weights: Option<&[f64]>) -> Option<NurbsSurface> {
        let count = [0, 1].map(|k| knots[k].len().saturating_sub(degree[k] + 1));

        if count[0] * count[1] != points.len() || points.is_empty() {
            return None;
        }

        let size = points.iter().map(|p| p.dist(points[0])).fold(0.0, f64::max);
        let points = weighted(points, weights)?;
        let mut s = NurbsSurface { degree, knots, count, points, closed: [false; 2], size, grid: Vec::new() };
        let lines = [0, 1].map(|k| spread(&s.knots[k], s.degree[k], s.count[k], 24));
        let corner = [0, 1].map(|k| s.range(k));

        s.closed = [0, 1].map(|k| {
            lines[1 - k].iter().all(|x| {
                let [a, b] = [corner[k].0, corner[k].1].map(|y| if k == 0 { s.eval(y, *x).0 } else { s.eval(*x, y).0 });
                a.dist(b) < 1e-6 * s.size
            })
        });
        s.grid = lines[0].iter().flat_map(|u| lines[1].iter().map(|v| ([*u, *v], s.eval(*u, *v).0))).collect();
        Some(s)
    }

    pub fn pieces(&self) -> [usize; 2] {
        [0, 1].map(|k| pieces(&self.knots[k]))
    }

    pub fn range(&self, k: usize) -> (f64, f64) {
        (self.knots[k][self.degree[k]], self.knots[k][self.count[k]])
    }

    /// The point and the derivatives in u and v.
    pub fn eval(&self, u: f64, v: f64) -> (V3, V3, V3) {
        let a = basis(&self.knots[0], self.degree[0], self.count[0], u);
        let b = basis(&self.knots[1], self.degree[1], self.count[1], v);
        let (mut s, mut du, mut dv) = ([0.0; 4], [0.0; 4], [0.0; 4]);

        for i in 0..=self.degree[0] {
            let row = (a.first + i) * self.count[1] + b.first;

            for (j, p) in self.points[row..=row + self.degree[1]].iter().enumerate() {
                for k in 0..4 {
                    s[k] += a.n[i] * b.n[j] * p[k];
                    du[k] += a.d[i] * b.n[j] * p[k];
                    dv[k] += a.n[i] * b.d[j] * p[k];
                }
            }
        }

        let (p, pu) = divide(s, du);
        (p, pu, divide(s, dv).1)
    }

    /// The parameters of the nearest point, near `hint` when that is just as good.
    pub fn param(&self, p: V3, hint: Option<(f64, f64)>) -> (f64, f64) {
        let near = hint.map(|h| self.descend(p, [h.0, h.1]));

        if let Some((uv, _)) = near.filter(|n| n.1 < 1e-5 * self.size) {
            return (uv[0], uv[1]);
        }

        let mut starts: Vec<(f64, [f64; 2])> = self.grid.iter().map(|(uv, q)| (q.dist(p), *uv)).collect();
        starts.sort_by(|a, b| a.0.total_cmp(&b.0));
        let far = starts.iter().take(5).map(|s| self.descend(p, s.1)).min_by(|a, b| a.1.total_cmp(&b.1));
        let best = match (near, far) {
            (Some(n), Some(f)) if n.1 <= 1.5 * f.1 => n,
            (_, Some(f)) => f,
            _ => ([self.range(0).0, self.range(1).0], 0.0),
        };
        (best.0[0], best.0[1])
    }

    /// Damped Gauss-Newton steps towards p; the parameters and the distance that is left.
    fn descend(&self, p: V3, start: [f64; 2]) -> ([f64; 2], f64) {
        let range = [0, 1].map(|k| self.range(k));
        let span = range.map(|r| r.1 - r.0);
        let mut uv = [0, 1].map(|k| start[k].clamp(range[k].0, range[k].1));
        let (mut q, mut du, mut dv) = self.eval(uv[0], uv[1]);
        let mut left = q.dist(p);
        let mut damp = 1e-9;

        for _ in 0..40 {
            let d = [du, dv];
            let g = d.map(|d| (p - q).dot(d));
            let own = d.map(|d| d.dot(d) * (1.0 + damp) + 1e-300);
            let b = du.dot(dv);
            let det = own[0] * own[1] - b * b;
            let mut step = if det > 1e-14 * own[0] * own[1] {
                [(g[0] * own[1] - g[1] * b) / det, (g[1] * own[0] - g[0] * b) / det]
            } else {
                [g[0] / own[0], g[1] / own[1]]
            };

            // at an edge of the surface only the other parameter can go on
            for k in 0..2 {
                let stuck = (uv[k] <= range[k].0 && step[k] < 0.0) || (uv[k] >= range[k].1 && step[k] > 0.0);

                if stuck && !self.closed[k] {
                    step[k] = 0.0;
                    step[1 - k] = g[1 - k] / own[1 - k];
                }
            }

            let next = [0, 1].map(|k| {
                let x = uv[k] + step[k].clamp(-span[k] / 4.0, span[k] / 4.0);

                if self.closed[k] && (x < range[k].0 || x > range[k].1) {
                    range[k].0 + (x - range[k].0).rem_euclid(span[k])
                } else {
                    x.clamp(range[k].0, range[k].1)
                }
            });
            let e = self.eval(next[0], next[1]);
            let distance = e.0.dist(p);

            if distance < left {
                let small = (0..2).all(|k| step[k].abs() < 1e-12 * span[k]) || left - distance < 1e-13 * self.size;
                uv = next;
                left = distance;
                (q, du, dv) = e;
                damp *= 0.1;

                if small {
                    break;
                }
            } else {
                damp = (damp * 10.0).max(1e-4);

                if damp > 1e8 || left < 1e-12 * self.size {
                    break;
                }
            }
        }

        (uv, left)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::curve::knots;
    use crate::math::v3;

    /// A whole cylinder around z, radius 2, height 3, as a rational surface.
    pub fn cylinder() -> NurbsSurface {
        let w = 0.5f64.sqrt();
        let ring = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1), (1, 0)];
        let points: Vec<V3> = ring.iter().flat_map(|(x, y)| [0.0, 3.0].map(|z| v3(2.0 * *x as f64, 2.0 * *y as f64, z))).collect();
        let weights: Vec<f64> = (0..9).flat_map(|i| [if i % 2 == 1 { w } else { 1.0 }; 2]).collect();
        let u = knots(&[0.0, 1.0, 2.0, 3.0, 4.0], &[3, 2, 2, 2, 3], 2, 9).unwrap();
        NurbsSurface::new([2, 1], [u, knots(&[0.0, 1.0], &[2, 2], 1, 2).unwrap()], &points, Some(&weights)).unwrap()
    }

    #[test]
    fn rational_cylinder() {
        let s = cylinder();
        assert_eq!(s.closed, [true, false]);

        for i in 0..40 {
            let (u, v) = (i as f64 / 10.0, i as f64 / 40.0);
            let (p, du, dv) = s.eval(u, v);
            assert!((p.x.hypot(p.y) - 2.0).abs() < 1e-12 && (p.z - 3.0 * v).abs() < 1e-12);
            assert!(du.cross(dv).dot(v3(p.x, p.y, 0.0)) > 0.0);

            for hint in [None, Some((u + 0.3, 0.5)), Some((3.9, 0.0))] {
                let (a, b) = s.param(p, hint);
                assert!(s.eval(a, b).0.dist(p) < 1e-9, "{u} {v} {hint:?} -> {a} {b}");
            }
        }
    }

    #[test]
    fn numbers_must_fit() {
        let k = || knots(&[0.0, 1.0], &[2, 2], 1, 2).unwrap();
        assert!(NurbsSurface::new([1, 1], [k(), k()], &[v3(0.0, 0.0, 0.0); 3], None).is_none());
    }
}
