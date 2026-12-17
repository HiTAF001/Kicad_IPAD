use crate::curve::Curve;
use crate::math::{Frame, V3};
use crate::nurbs_surface::NurbsSurface;

const TAU: f64 = std::f64::consts::TAU;
const EPS: f64 = 1e-9;
const NORMAL_EPS: f64 = 1e-4;

/// Rotate a vector around a unit axis by angle `a` (Rodrigues formula).
fn rotate_around_axis(v: V3, axis: V3, a: f64) -> V3 {
    v * a.cos() + axis.cross(v) * a.sin() + axis * (axis.dot(v) * (1.0 - a.cos()))
}

/// Rotate a point around an axis defined by origin and unit direction.
fn rotate_point(p: V3, origin: V3, axis: V3, angle: f64) -> V3 {
    origin + rotate_around_axis(p - origin, axis, angle)
}

/// Project vector onto plane orthogonal to unit vector `d`.
fn flat(v: V3, d: V3) -> V3 {
    v - d * v.dot(d)
}

/// Meridian coordinates (distance from axis, height along axis) in frame `f`.
fn meridian(f: &Frame, p: V3) -> (f64, f64) {
    let q = f.to_local(p);
    (q.x.hypot(q.y), q.z)
}

#[derive(Clone, Debug)]
pub enum Surface {
    Plane { f: Frame },
    Cylinder { f: Frame, r: f64 },
    Cone { f: Frame, r: f64, tan: f64 },
    Sphere { f: Frame, r: f64 },
    Torus { f: Frame, major: f64, minor: f64 },
    Revolution { f: Frame, curve: Box<Curve> },
    Extrusion { curve: Box<Curve>, d: V3 },
    Nurbs(NurbsSurface),
}

impl Surface {
    /// Point on the surface at parameters (u, v).
    pub fn point(&self, u: f64, v: f64) -> V3 {
        match self {
            Surface::Plane { f } => f.o + f.x * u + f.y * v,
            Surface::Cylinder { f, r } => {
                let c = u.cos();
                let s = u.sin();
                f.o + (f.x * c + f.y * s) * *r + f.z * v
            }
            Surface::Cone { f, r, tan } => {
                let c = u.cos();
                let s = u.sin();
                let rad = r + v * tan;
                f.o + (f.x * c + f.y * s) * rad + f.z * v
            }
            Surface::Sphere { f, r } => {
                let cu = u.cos();
                let su = u.sin();
                let cv = v.cos();
                let sv = v.sin();
                f.o + (f.x * cu + f.y * su) * (r * cv) + f.z * (r * sv)
            }
            Surface::Torus { f, major, minor } => {
                let cu = u.cos();
                let su = u.sin();
                let cv = v.cos();
                let sv = v.sin();
                let rad = major + minor * cv;
                f.o + (f.x * cu + f.y * su) * rad + f.z * (minor * sv)
            }
            Surface::Revolution { f, curve } => {
                let p_curve = curve.point(v);
                rotate_point(p_curve, f.o, f.z, u)
            }
            Surface::Extrusion { curve, d } => curve.point(u) + *d * v,
            Surface::Nurbs(n) => n.eval(u, v).0,
        }
    }

    /// Exact derivatives (du, dv) at (u, v).
    pub fn derivs(&self, u: f64, v: f64) -> (V3, V3) {
        match self {
            Surface::Plane { f } => (f.x, f.y),
            Surface::Cylinder { f, r } => {
                let c = u.cos();
                let s = u.sin();
                let du = (-f.x * s + f.y * c) * *r;
                (du, f.z)
            }
            Surface::Cone { f, r, tan } => {
                let c = u.cos();
                let s = u.sin();
                let rad = r + v * tan;
                let du = (-f.x * s + f.y * c) * rad;
                let dv = (f.x * c + f.y * s) * *tan + f.z;
                (du, dv)
            }
            Surface::Sphere { f, r } => {
                let cu = u.cos();
                let su = u.sin();
                let cv = v.cos();
                let sv = v.sin();
                let du = (-f.x * su + f.y * cu) * (r * cv);
                let dv = (-f.x * cu - f.y * su) * (r * sv) + f.z * (r * cv);
                (du, dv)
            }
            Surface::Torus { f, major, minor } => {
                let cu = u.cos();
                let su = u.sin();
                let cv = v.cos();
                let sv = v.sin();
                let rad = major + minor * cv;
                let du = (-f.x * su + f.y * cu) * rad;
                let dv = (-f.x * cu - f.y * su) * (minor * sv) + f.z * (minor * cv);
                (du, dv)
            }
            Surface::Revolution { f, curve } => {
                let p = self.point(u, v);
                let du = f.z.cross(p - f.o);
                let dv = rotate_around_axis(curve.tangent(v), f.z, u);
                (du, dv)
            }
            Surface::Extrusion { curve, d } => (curve.tangent(u), *d),
            Surface::Nurbs(n) => {
                let (_, du, dv) = n.eval(u, v);
                (du, dv)
            }
        }
    }

    /// Unit normal at (u, v).
    pub fn normal(&self, u: f64, v: f64) -> V3 {
        let (du, dv) = self.derivs(u, v);
        let cross = du.cross(dv);
        if let Some(n) = cross.unit() {
            return n;
        }
        // Try nearby parameters
        let e = match self {
            Surface::Nurbs(n) => {
                let (ru, rv) = (n.range(0), n.range(1));
                NORMAL_EPS * (ru.1 - ru.0).min(rv.1 - rv.0)
            }
            _ => NORMAL_EPS,
        };
        for (uu, vv) in [(u + e, v + e), (u - e, v - e)] {
            let (du, dv) = self.derivs(uu, vv);
            if let Some(n) = du.cross(dv).unit() {
                return n;
            }
        }
        V3 { x: 0.0, y: 0.0, z: 1.0 }
    }

    /// Periods in u and v (if periodic).
    pub fn periods(&self) -> (Option<f64>, Option<f64>) {
        match self {
            Surface::Plane { .. } => (None, None),
            Surface::Cylinder { .. } => (Some(TAU), None),
            Surface::Cone { .. } => (Some(TAU), None),
            Surface::Sphere { .. } => (Some(TAU), None),
            Surface::Torus { .. } => (Some(TAU), Some(TAU)),
            Surface::Revolution { curve, .. } => (Some(TAU), curve.closing()),
            Surface::Extrusion { curve, .. } => (curve.closing(), None),
            Surface::Nurbs(n) => {
                let pu = if n.closed[0] { Some(n.range(0).1 - n.range(0).0) } else { None };
                let pv = if n.closed[1] { Some(n.range(1).1 - n.range(1).0) } else { None };
                (pu, pv)
            }
        }
    }

    /// How many polynomial pieces the surface has in u and v.
    pub fn pieces(&self) -> [usize; 2] {
        match self {
            Surface::Revolution { curve, .. } => [1, curve.pieces()],
            Surface::Extrusion { curve, .. } => [curve.pieces(), 1],
            Surface::Nurbs(n) => n.pieces(),
            _ => [1, 1],
        }
    }

    /// Parameter domain limits (if bounded).
    pub fn domain(&self) -> [Option<(f64, f64)>; 2] {
        match self {
            Surface::Plane { .. } => [None, None],
            Surface::Cylinder { .. } => [None, None],
            Surface::Cone { .. } => [None, None],
            Surface::Sphere { .. } => [None, Some((-std::f64::consts::FRAC_PI_2, std::f64::consts::FRAC_PI_2))],
            Surface::Torus { .. } => [None, None],
            Surface::Revolution { curve, .. } => [None, curve.range()],
            Surface::Extrusion { curve, .. } => [curve.range(), None],
            Surface::Nurbs(n) => [Some(n.range(0)), Some(n.range(1))],
        }
    }

    /// Parameters (u, v) of point `p`. Uses `hint` for ambiguous cases.
    pub fn param(&self, p: V3, hint: Option<(f64, f64)>) -> (f64, f64) {
        let hint_u = hint.map_or(0.0, |h| h.0);
        let hint_v = hint.map_or(0.0, |h| h.1);

        match self {
            Surface::Plane { f } => {
                let q = f.to_local(p);
                (q.x, q.y)
            }
            Surface::Cylinder { f, .. } => {
                let q = f.to_local(p);
                let h = q.x.hypot(q.y);
                let u = if h < EPS { hint_u } else { q.y.atan2(q.x) };
                (u, q.z)
            }
            Surface::Cone { f, .. } => {
                let q = f.to_local(p);
                let h = q.x.hypot(q.y);
                let u = if h < EPS { hint_u } else { q.y.atan2(q.x) };
                (u, q.z)
            }
            Surface::Sphere { f, .. } => {
                let q = f.to_local(p);
                let h = q.x.hypot(q.y);
                let u = if h < EPS { hint_u } else { q.y.atan2(q.x) };
                let v = q.z.atan2(h);
                (u, v)
            }
            Surface::Torus { f, major, .. } => {
                let q = f.to_local(p);
                let h = q.x.hypot(q.y);
                let u = if h < EPS { hint_u } else { q.y.atan2(q.x) };
                let v = q.z.atan2(h - major);
                (u, v)
            }
            Surface::Revolution { f, curve } => {
                let q = f.to_local(p);
                let (dist_p, height_p) = (q.x.hypot(q.y), q.z);
                // Find v such that curve has same meridian
                let v = if let Curve::Line { o, d } = curve.as_ref() {
                    // Line in world coordinates
                    let q_o = f.to_local(*o);
                    let q_d = f.to_local(*o + *d) - q_o; // direction in local frame
                    let dz = q_d.z;
                    if dz.abs() > EPS * q_d.len() {
                        // Solve from height
                        (height_p - q_o.z) / dz
                    } else {
                        // Solve from distance: |q_o_xy + t * q_d_xy| = dist_p
                        // quadratic in t
                        let ox = q_o.x;
                        let oy = q_o.y;
                        let dx = q_d.x;
                        let dy = q_d.y;
                        let a = dx * dx + dy * dy;
                        let b = 2.0 * (ox * dx + oy * dy);
                        let c = ox * ox + oy * oy - dist_p * dist_p;
                        let disc = b * b - 4.0 * a * c;
                        if disc < 0.0 {
                            hint_v
                        } else {
                            let sqrt_disc = disc.sqrt();
                            let t1 = (-b + sqrt_disc) / (2.0 * a);
                            let t2 = (-b - sqrt_disc) / (2.0 * a);
                            t1.max(t2) // larger root
                        }
                    }
                } else if let Some(side) = axis_side(f, curve) {
                    // The curve and the axis lie in one plane: the point turned into that plane is on
                    // one side of the axis or on the other.
                    let at = |sign: f64| {
                        let q = f.o + f.z * height_p + side * (sign * dist_p);
                        let v = curve.param(q);
                        (v, curve.point(v).dist(q))
                    };
                    let (a, b) = (at(1.0), at(-1.0));
                    let from_hint = |v: f64| {
                        let d = v - hint_v;
                        curve.closing().map_or(d, |p| d - (d / p).round() * p).abs()
                    };

                    if (a.1 - b.1).abs() > 1e-6 * (1.0 + dist_p) {
                        if a.1 < b.1 { a.0 } else { b.0 }
                    } else if from_hint(b.0) < from_hint(a.0) {
                        b.0
                    } else {
                        a.0
                    }
                } else {
                    // General curve: search for matching meridian
                    let target = (dist_p, height_p);
                    curve.search(|q| {
                        let mq = meridian(f, q);
                        let dd = mq.0 - target.0;
                        let dh = mq.1 - target.1;
                        dd * dd + dh * dh
                    })
                };

                // Compute u from angle between curve point and p around axis
                let p_curve = curve.point(v);
                let q_curve = f.to_local(p_curve);
                let h_curve = q_curve.x.hypot(q_curve.y);
                let h_p = dist_p;
                let u = if h_curve < EPS || h_p < EPS {
                    hint_u
                } else {
                    let ang_p = q.y.atan2(q.x);
                    let ang_c = q_curve.y.atan2(q_curve.x);
                    ang_p - ang_c
                };
                (u, v)
            }
            Surface::Extrusion { curve, d } => {
                let u = if let Curve::Line { o, d: d_line } = curve.as_ref() {
                    // Minimize |flat(o + d_line * u - p)|^2
                    let flat_o = flat(*o, *d);
                    let flat_d = flat(*d_line, *d);
                    let flat_p = flat(p, *d);
                    let num = (flat_p - flat_o).dot(flat_d);
                    let den = flat_d.dot(flat_d);
                    if den < EPS { 0.0 } else { num / den }
                } else {
                    curve.search(|q| flat(q - p, *d).dot(flat(q - p, *d)))
                };
                let p_curve = curve.point(u);
                let v = (p - p_curve).dot(*d);
                (u, v)
            }
            Surface::Nurbs(n) => n.param(p, hint),
        }
    }
}

/// The direction from the axis to a curve that lies in one plane with it.
fn axis_side(f: &Frame, curve: &Curve) -> Option<V3> {
    let (lo, hi) = curve.range().or(curve.period().map(|p| (0.0, p)))?;
    let away: Vec<V3> = (0..=6)
        .map(|i| {
            let q = curve.point(lo + (hi - lo) * i as f64 / 6.0) - f.o;
            q - f.z * q.dot(f.z)
        })
        .collect();
    let far = away.iter().copied().max_by(|a, b| a.len().total_cmp(&b.len()))?;
    let side = far.unit()?;
    away.iter().all(|q| (*q - side * q.dot(side)).len() < 1e-6 * far.len()).then_some(side)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::curve::{knots, NurbsCurve};
    use crate::math::v3;

    fn tilted() -> Frame {
        Frame::new(v3(1.0, -2.0, 3.0), Some(v3(0.3, 0.5, 0.8)), Some(v3(1.0, 0.2, 0.0)))
    }

    fn all() -> Vec<(Surface, [f64; 2])> {
        let f = tilted();
        let profile = Curve::Circle { f: Frame { o: f.to_world(v3(4.0, 0.0, 1.0)), x: f.x, y: f.z, z: -f.y }, r: 1.5 };
        let k = knots(&[0.0, 1.0], &[4, 4], 3, 4).unwrap();
        let p = [v3(1.0, 0.0, 0.0), v3(2.0, 0.0, 1.0), v3(1.5, 0.0, 2.0), v3(3.0, 0.0, 4.0)];
        let spline = Curve::Nurbs(NurbsCurve::new(3, k, &p, None).unwrap());
        let d = v3(0.2, 1.0, 0.1).unit().unwrap();
        vec![
            (Surface::Plane { f }, [2.0, -3.0]),
            (Surface::Cylinder { f, r: 2.0 }, [1.0, 5.0]),
            (Surface::Cone { f, r: 2.0, tan: 0.4 }, [-2.0, 3.0]),
            (Surface::Sphere { f, r: 3.0 }, [2.5, -0.7]),
            (Surface::Torus { f, major: 5.0, minor: 1.0 }, [-1.0, 2.5]),
            (Surface::Revolution { f, curve: Box::new(profile) }, [0.8, 2.2]),
            (Surface::Revolution { f: Frame::IDENTITY, curve: Box::new(spline.clone()) }, [-2.8, 0.6]),
            (Surface::Revolution { f, curve: Box::new(Curve::Line { o: f.to_world(v3(2.0, 0.0, 0.0)), d: f.z + f.x }) }, [1.5, 0.7]),
            (Surface::Revolution { f, curve: Box::new(Curve::Line { o: f.to_world(v3(2.0, 0.0, 1.0)), d: f.x }) }, [1.5, 0.7]),
            (Surface::Extrusion { curve: Box::new(spline), d }, [0.3, 4.0]),
            (Surface::Extrusion { curve: Box::new(Curve::Circle { f, r: 2.0 }), d }, [1.3, -2.0]),
            (Surface::Extrusion { curve: Box::new(Curve::Line { o: f.o, d: v3(3.0, 0.0, 1.0) }), d }, [1.3, -2.0]),
        ]
    }

    #[test]
    fn parameters_of_points() {
        for (i, (s, [u, v])) in all().into_iter().enumerate() {
            let p = s.point(u, v);
            let (a, b) = s.param(p, None);
            assert!((a - u).abs() < 1e-6 && (b - v).abs() < 1e-6, "surface {i}: {a} {b} is not {u} {v}");
        }
    }

    #[test]
    fn derivatives_and_normals() {
        let e = 1e-6;

        for (i, (s, [u, v])) in all().into_iter().enumerate() {
            let (du, dv) = s.derivs(u, v);
            let nu = (s.point(u + e, v) - s.point(u - e, v)) * (0.5 / e);
            let nv = (s.point(u, v + e) - s.point(u, v - e)) * (0.5 / e);
            assert!(du.dist(nu) < 1e-6 * (1.0 + nu.len()) && dv.dist(nv) < 1e-6 * (1.0 + nv.len()), "surface {i}");
            assert!(s.normal(u, v).dist(du.cross(dv).unit().unwrap()) < 1e-9, "surface {i}");
        }

        let s = Surface::Sphere { f: Frame::IDENTITY, r: 2.0 };
        assert!(s.normal(0.3, std::f64::consts::FRAC_PI_2).z.abs() > 0.99);
        assert_eq!(s.param(v3(0.0, 0.0, 2.0), Some((1.25, 0.0))).0, 1.25);
    }

    #[test]
    fn periods_and_domains() {
        let s = all();
        let tau = std::f64::consts::TAU;
        assert_eq!(s[0].0.periods(), (None, None));
        assert_eq!(s[1].0.periods(), (Some(tau), None));
        assert_eq!(s[4].0.periods(), (Some(tau), Some(tau)));
        assert_eq!(s[5].0.periods(), (Some(tau), Some(tau)));
        assert_eq!(s[6].0.periods(), (Some(tau), None));
        assert_eq!(s[6].0.domain(), [None, Some((0.0, 1.0))]);
        assert_eq!(s[9].0.domain(), [Some((0.0, 1.0)), None]);
        assert_eq!(s[10].0.periods(), (Some(tau), None));
        assert!(s[3].0.domain()[1].is_some() && s[3].0.domain()[0].is_none());
    }

    #[test]
    fn large_circle_around_an_axis() {
        // the circle crosses the axis between the two places that are equally far from it
        let circle = Curve::Circle { f: Frame { o: v3(-21.0, 0.0, -202.0), x: v3(1.0, 0.0, 0.0), y: v3(0.0, 0.0, 1.0), z: v3(0.0, -1.0, 0.0) }, r: 210.0 };
        let s = Surface::Revolution { f: Frame::IDENTITY, curve: Box::new(circle) };
        let mut hint = None;

        for i in 0..40 {
            let (u, v) = (i as f64 * 0.15, 1.4655 + i as f64 * 1e-4);
            let p = s.point(u, v);
            let (a, b) = s.param(p, hint);
            assert!(s.point(a, b).dist(p) < 1e-6, "{i}: {u} {v} gives {a} {b}");
            assert!((b - v).abs() < 1e-6, "{i}: {v} gives {b}");
            hint = Some((a, b));
        }
    }
}
