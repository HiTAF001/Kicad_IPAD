//! Curves of edges and profiles, and the B-spline basis.

use crate::math::{Frame, V3};
use std::f64::consts::TAU;

#[derive(Clone, Debug)]
pub enum Curve {
    Line { o: V3, d: V3 },
    Circle { f: Frame, r: f64 },
    Ellipse { f: Frame, a: f64, b: f64 },
    /// o + x a cosh t + y b sinh t
    Hyperbola { f: Frame, a: f64, b: f64 },
    /// o + x a t^2 + y 2 a t
    Parabola { f: Frame, a: f64 },
    Nurbs(NurbsCurve),
    /// The parameter is the number of the point.
    Polyline(Vec<V3>),
}

impl Curve {
    pub fn point(&self, t: f64) -> V3 {
        match self {
            Curve::Line { o, d } => *o + *d * t,
            Curve::Circle { f, r } => f.o + f.x * (r * t.cos()) + f.y * (r * t.sin()),
            Curve::Ellipse { f, a, b } => f.o + f.x * (a * t.cos()) + f.y * (b * t.sin()),
            Curve::Hyperbola { f, a, b } => f.o + f.x * (a * t.cosh()) + f.y * (b * t.sinh()),
            Curve::Parabola { f, a } => f.o + f.x * (a * t * t) + f.y * (2.0 * a * t),
            Curve::Nurbs(c) => c.eval(t).0,
            Curve::Polyline(p) => {
                let i = (t.max(0.0) as usize).min(p.len().saturating_sub(2));
                p[i] + (p[i + 1] - p[i]) * (t - i as f64)
            }
        }
    }

    pub fn tangent(&self, t: f64) -> V3 {
        match self {
            Curve::Line { d, .. } => *d,
            Curve::Circle { f, r } => f.y * (r * t.cos()) - f.x * (r * t.sin()),
            Curve::Ellipse { f, a, b } => f.y * (b * t.cos()) - f.x * (a * t.sin()),
            Curve::Hyperbola { f, a, b } => f.x * (a * t.sinh()) + f.y * (b * t.cosh()),
            Curve::Parabola { f, a } => f.x * (2.0 * a * t) + f.y * (2.0 * a),
            Curve::Nurbs(c) => c.eval(t).1,
            Curve::Polyline(p) => {
                let i = (t.max(0.0) as usize).min(p.len().saturating_sub(2));
                p[i + 1] - p[i]
            }
        }
    }

    pub fn period(&self) -> Option<f64> {
        matches!(self, Curve::Circle { .. } | Curve::Ellipse { .. }).then_some(TAU)
    }

    /// How many pieces with a formula of their own the curve has.
    pub fn pieces(&self) -> usize {
        match self {
            Curve::Nurbs(c) => pieces(&c.knots),
            Curve::Polyline(p) => p.len(),
            _ => 1,
        }
    }

    /// Where the curve begins and ends; None when it has no ends.
    pub fn range(&self) -> Option<(f64, f64)> {
        match self {
            Curve::Nurbs(c) => Some(c.range()),
            Curve::Polyline(p) => Some((0.0, p.len() as f64 - 1.0)),
            _ => None,
        }
    }

    /// The period, also of a spline that ends where it begins.
    pub fn closing(&self) -> Option<f64> {
        let closed = |(lo, hi): (f64, f64)| (self.point(lo).dist(self.point(hi)) < 1e-6).then_some(hi - lo);
        self.period().or(self.range().and_then(closed))
    }

    /// The parameter of the nearest point.
    pub fn param(&self, p: V3) -> f64 {
        match self {
            Curve::Line { o, d } => (p - *o).dot(*d) / d.dot(*d),
            Curve::Circle { f, .. } => {
                let q = f.to_local(p);
                q.y.atan2(q.x)
            }
            Curve::Hyperbola { f, b, .. } => (f.to_local(p).y / b).asinh(),
            Curve::Parabola { f, a } => f.to_local(p).y / (2.0 * a),
            _ => self.search(|q| (q - p).dot(q - p)),
        }
    }

    /// The parameter at which a measure of the point is smallest. Not for lines.
    pub fn search(&self, measure: impl Fn(V3) -> f64) -> f64 {
        let samples = match self {
            Curve::Nurbs(c) => spread(&c.knots, c.degree, c.points.len(), 400),
            Curve::Polyline(p) => (0..p.len()).map(|i| i as f64).collect(),
            Curve::Hyperbola { .. } | Curve::Parabola { .. } => (-24..=24).map(|i| i as f64 / 4.0).collect(),
            _ => (0..=24).map(|i| i as f64 * TAU / 24.0).collect(),
        };
        smallest(&samples, |t| measure(self.point(t)))
    }
}

/// How many parts there are between the knots.
pub(crate) fn pieces(knots: &[f64]) -> usize {
    knots.windows(2).filter(|w| w[1] > w[0]).count().max(1)
}

/// Parameters in every part between knots, as many as its degree needs and not many more than `most`.
pub(crate) fn spread(knots: &[f64], degree: usize, count: usize, most: usize) -> Vec<f64> {
    let spans: Vec<[f64; 2]> = knots[degree..=count].windows(2).filter(|w| w[1] > w[0]).map(|w| [w[0], w[1]]).collect();
    let each = (degree + 2).min(most / spans.len().max(1)).max(1);
    let mut out: Vec<f64> =
        spans.iter().flat_map(|w| (0..each).map(move |i| w[0] + (w[1] - w[0]) * i as f64 / each as f64)).collect();
    out.push(knots[count]);
    out
}

/// The place of the smallest value: golden section around the three best samples.
fn smallest(samples: &[f64], f: impl Fn(f64) -> f64) -> f64 {
    const G: f64 = 0.618_033_988_749_895;
    let values: Vec<f64> = samples.iter().map(|t| f(*t)).collect();
    let n = samples.len();
    let dip = |i: &usize| (*i == 0 || values[*i] <= values[i - 1]) && (i + 1 == n || values[*i] <= values[i + 1]);
    let mut dips: Vec<usize> = (0..n).filter(dip).collect();
    dips.sort_by(|a, b| values[*a].total_cmp(&values[*b]));
    let mut best = (f64::MAX, samples[0]);

    for i in dips.into_iter().take(3) {
        if values[i] < best.0 {
            best = (values[i], samples[i]);
        }

        let (mut a, mut b) = (samples[i.saturating_sub(1)], samples[(i + 1).min(n - 1)]);
        let (mut c, mut d) = (b - G * (b - a), a + G * (b - a));
        let (mut fc, mut fd) = (f(c), f(d));

        for _ in 0..44 {
            if fc < fd {
                (b, d, fd) = (d, c, fc);
                c = b - G * (b - a);
                fc = f(c);
            } else {
                (a, c, fc) = (c, d, fd);
                d = a + G * (b - a);
                fd = f(d);
            }
        }

        let t = (a + b) / 2.0;
        let value = f(t);

        if value < best.0 {
            best = (value, t);
        }
    }

    best.1
}

// ---- B-splines -----------------------------------------------------------------------------------

pub(crate) const MAX_DEGREE: usize = 25;

/// The basis functions that are not zero at one parameter, and their derivatives.
pub(crate) struct Basis {
    /// Index of the first one.
    pub first: usize,
    pub n: [f64; MAX_DEGREE + 1],
    pub d: [f64; MAX_DEGREE + 1],
}

pub(crate) fn basis(k: &[f64], degree: usize, count: usize, t: f64) -> Basis {
    let t = t.clamp(k[degree], k[count]);
    let mut span = k[..count].partition_point(|x| *x <= t).max(degree + 1) - 1;

    while span > degree && k[span] >= k[span + 1] {
        span -= 1;
    }

    let mut out = Basis { first: span - degree, n: [0.0; MAX_DEGREE + 1], d: [0.0; MAX_DEGREE + 1] };
    let mut lower = out.n;
    out.n[0] = 1.0;

    for j in 1..=degree {
        lower = out.n;
        let mut saved = 0.0;

        for r in 0..j {
            let (left, right) = (t - k[span + 1 + r - j], k[span + r + 1] - t);
            let part = if left + right > 0.0 { out.n[r] / (left + right) } else { 0.0 };
            out.n[r] = saved + right * part;
            saved = left * part;
        }

        out.n[j] = saved;
    }

    let slope = |value: f64, from: usize| {
        let width = k[from + degree] - k[from];
        if width > 0.0 { value * degree as f64 / width } else { 0.0 }
    };

    for r in 0..=degree {
        let before = if r > 0 { slope(lower[r - 1], out.first + r) } else { 0.0 };
        let after = if r < degree { slope(lower[r], out.first + r + 1) } else { 0.0 };
        out.d[r] = before - after;
    }

    out
}

/// Knots with their multiplicities written out; None when they do not fit the number of points.
pub(crate) fn knots(values: &[f64], times: &[i64], degree: usize, count: usize) -> Option<Vec<f64>> {
    let total: i64 = times.iter().map(|m| (*m).clamp(0, 1 << 24)).sum();
    let rising = values.windows(2).all(|w| w[1] >= w[0]) && values.iter().all(|x| x.is_finite());

    if values.len() != times.len() || !rising || total as usize != degree + count + 1 {
        return None;
    }

    let out: Vec<f64> = values.iter().zip(times).flat_map(|(x, m)| vec![*x; (*m).max(0) as usize]).collect();
    ((1..=MAX_DEGREE).contains(&degree) && count > degree && out[count] > out[degree]).then_some(out)
}

#[derive(Clone, Debug)]
pub struct NurbsCurve {
    pub degree: usize,
    pub knots: Vec<f64>,
    /// x, y, z times the weight, and the weight.
    points: Vec<[f64; 4]>,
}

pub(crate) fn weighted(points: &[V3], weights: Option<&[f64]>) -> Option<Vec<[f64; 4]>> {
    let w = |i: usize| weights.map_or(Some(1.0), |w| w.get(i).copied()).filter(|w| *w > 0.0 && w.is_finite());
    points.iter().enumerate().map(|(i, p)| w(i).map(|w| [p.x * w, p.y * w, p.z * w, w])).collect()
}

/// Point and derivative from their weighted sums.
pub(crate) fn divide(s: [f64; 4], d: [f64; 4]) -> (V3, V3) {
    let p = V3 { x: s[0], y: s[1], z: s[2] } * (1.0 / s[3]);
    (p, (V3 { x: d[0], y: d[1], z: d[2] } - p * d[3]) * (1.0 / s[3]))
}

impl NurbsCurve {
    /// None when the numbers do not fit together. `knots` with multiplicities written out (see knots()).
    pub fn new(degree: usize, knots: Vec<f64>, points: &[V3], weights: Option<&[f64]>) -> Option<NurbsCurve> {
        let points = weighted(points, weights)?;
        (knots.len() == degree + points.len() + 1).then_some(NurbsCurve { degree, knots, points })
    }

    pub fn range(&self) -> (f64, f64) {
        (self.knots[self.degree], self.knots[self.points.len()])
    }

    fn eval(&self, t: f64) -> (V3, V3) {
        let b = basis(&self.knots, self.degree, self.points.len(), t);
        let (mut s, mut d) = ([0.0; 4], [0.0; 4]);

        for (i, p) in self.points[b.first..=b.first + self.degree].iter().enumerate() {
            for k in 0..4 {
                s[k] += b.n[i] * p[k];
                d[k] += b.d[i] * p[k];
            }
        }

        divide(s, d)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::math::v3;

    fn half_circle() -> NurbsCurve {
        let p = [v3(1.0, 0.0, 0.0), v3(1.0, 1.0, 0.0), v3(0.0, 1.0, 0.0), v3(-1.0, 1.0, 0.0), v3(-1.0, 0.0, 0.0)];
        let w = [1.0, 0.5f64.sqrt(), 1.0, 0.5f64.sqrt(), 1.0];
        NurbsCurve::new(2, knots(&[0.0, 1.0, 2.0], &[3, 2, 3], 2, 5).unwrap(), &p, Some(&w)).unwrap()
    }

    #[test]
    fn rational_half_circle() {
        let c = Curve::Nurbs(half_circle());

        for i in 0..=40 {
            let t = i as f64 / 20.0;
            let p = c.point(t);
            assert!((p.len() - 1.0).abs() < 1e-12);
            assert!(p.dot(c.tangent(t)).abs() < 1e-12);
            assert!((c.param(p) - t).abs() < 1e-7);
            let (a, b) = ((t - 1e-6).max(0.0), (t + 1e-6).min(2.0));
            assert!(((c.point(b) - c.point(a)) * (1.0 / (b - a))).dist(c.tangent(t)) < 1e-4);
        }

        assert!(c.closing().is_none());
    }

    #[test]
    fn knots_must_fit() {
        assert!(knots(&[0.0, 1.0], &[4, 4], 3, 4).is_some());
        assert!(knots(&[0.0, 1.0], &[4, 3], 3, 4).is_none());
        assert!(knots(&[1.0, 0.0], &[4, 4], 3, 4).is_none());
        assert!(NurbsCurve::new(3, vec![0.0; 8], &[v3(0.0, 0.0, 0.0); 4], Some(&[1.0, 0.0, 1.0, 1.0])).is_none());
    }

    #[test]
    fn other_curves() {
        let e = Curve::Ellipse { f: Frame::IDENTITY, a: 3.0, b: 1.0 };
        assert!(e.point(e.param(e.point(5.0))).dist(e.point(5.0)) < 1e-6);
        let p = Curve::Polyline(vec![v3(0.0, 0.0, 0.0), v3(2.0, 0.0, 0.0), v3(2.0, 2.0, 0.0)]);
        assert!((p.param(v3(2.1, 1.0, 0.0)) - 1.5).abs() < 1e-6);
        let l = Curve::Line { o: v3(1.0, 0.0, 0.0), d: v3(0.0, 2.0, 0.0) };
        assert_eq!(l.param(v3(5.0, 3.0, 0.0)), 1.5);
    }
}
