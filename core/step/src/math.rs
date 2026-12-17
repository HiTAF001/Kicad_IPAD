//! Vectors, frames and rigid transforms.

use std::ops::{Add, Mul, Neg, Sub};

#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct V3 {
    pub x: f64,
    pub y: f64,
    pub z: f64,
}

pub const fn v3(x: f64, y: f64, z: f64) -> V3 {
    V3 { x, y, z }
}

impl V3 {
    pub fn dot(self, b: V3) -> f64 {
        self.x * b.x + self.y * b.y + self.z * b.z
    }

    pub fn cross(self, b: V3) -> V3 {
        v3(self.y * b.z - self.z * b.y, self.z * b.x - self.x * b.z, self.x * b.y - self.y * b.x)
    }

    pub fn len(self) -> f64 {
        self.dot(self).sqrt()
    }

    pub fn dist(self, b: V3) -> f64 {
        (self - b).len()
    }

    /// Unit vector; None when the length is (nearly) zero.
    pub fn unit(self) -> Option<V3> {
        let l = self.len();

        if l > 1e-12 && l.is_finite() {
            Some(self * (1.0 / l))
        } else {
            None
        }
    }

    /// Any unit vector at a right angle to this one.
    pub fn any_normal(self) -> V3 {
        let a = if self.x.abs() < 0.8 * self.len() { v3(1.0, 0.0, 0.0) } else { v3(0.0, 1.0, 0.0) };
        self.cross(a).unit().unwrap_or(v3(0.0, 0.0, 1.0))
    }
}

impl Add for V3 {
    type Output = V3;
    fn add(self, b: V3) -> V3 {
        v3(self.x + b.x, self.y + b.y, self.z + b.z)
    }
}

impl Sub for V3 {
    type Output = V3;
    fn sub(self, b: V3) -> V3 {
        v3(self.x - b.x, self.y - b.y, self.z - b.z)
    }
}

impl Mul<f64> for V3 {
    type Output = V3;
    fn mul(self, k: f64) -> V3 {
        v3(self.x * k, self.y * k, self.z * k)
    }
}

impl Neg for V3 {
    type Output = V3;
    fn neg(self) -> V3 {
        v3(-self.x, -self.y, -self.z)
    }
}

/// Right-handed frame: origin and three unit axes (AXIS2_PLACEMENT_3D).
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Frame {
    pub o: V3,
    pub x: V3,
    pub y: V3,
    pub z: V3,
}

impl Frame {
    pub const IDENTITY: Frame =
        Frame { o: v3(0.0, 0.0, 0.0), x: v3(1.0, 0.0, 0.0), y: v3(0.0, 1.0, 0.0), z: v3(0.0, 0.0, 1.0) };

    /// From an axis and a reference direction that need not be at a right angle, as STEP gives them.
    pub fn new(o: V3, axis: Option<V3>, ref_dir: Option<V3>) -> Frame {
        let z = axis.and_then(V3::unit).unwrap_or(v3(0.0, 0.0, 1.0));
        let r = ref_dir.unwrap_or(v3(1.0, 0.0, 0.0));
        let x = (r - z * r.dot(z)).unit().unwrap_or_else(|| z.any_normal());
        Frame { o, x, y: z.cross(x), z }
    }

    pub fn to_world(&self, p: V3) -> V3 {
        self.o + self.x * p.x + self.y * p.y + self.z * p.z
    }

    pub fn to_local(&self, p: V3) -> V3 {
        let d = p - self.o;
        v3(d.dot(self.x), d.dot(self.y), d.dot(self.z))
    }

    /// The motion that carries frame `from` onto frame `to`, applied to this frame.
    pub fn moved(&self, from: &Frame, to: &Frame) -> Frame {
        let dir = |d: V3| to.x * d.dot(from.x) + to.y * d.dot(from.y) + to.z * d.dot(from.z);
        Frame { o: to.to_world(from.to_local(self.o)), x: dir(self.x), y: dir(self.y), z: dir(self.z) }
    }
}
