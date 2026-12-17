//! Constrained Delaunay triangulation on a whole-number grid, so that every decision is exact.

pub type Grid = [i64; 2];

const NONE: usize = usize::MAX;

/// Points given to insert() lie in 0..=SIZE in both directions.
pub const SIZE: i64 = 1 << 25;

#[derive(Clone, Copy)]
pub struct Tri {
    /// Counter-clockwise.
    pub v: [usize; 3],
    /// Neighbour across the edge opposite to the corner of the same index.
    n: [usize; 3],
    pub fixed: [bool; 3],
    pub inside: bool,
}

pub struct Net {
    pub pts: Vec<Grid>,
    pub tris: Vec<Tri>,
    /// A triangle at each point.
    at: Vec<usize>,
    last: usize,
}

enum Place {
    Inside(usize),
    Edge(usize, usize),
    Point(usize),
}

pub fn orient(a: Grid, b: Grid, c: Grid) -> i64 {
    ((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])).signum()
}

/// Whether d is inside the circle through a, b, c (counter-clockwise).
fn in_circle(a: Grid, b: Grid, c: Grid, d: Grid) -> bool {
    let r = |p: Grid| {
        let (x, y) = ((p[0] - d[0]) as i128, (p[1] - d[1]) as i128);
        (x, y, x * x + y * y)
    };
    let (a, b, c) = (r(a), r(b), r(c));
    a.2 * (b.0 * c.1 - b.1 * c.0) - b.2 * (a.0 * c.1 - a.1 * c.0) + c.2 * (a.0 * b.1 - a.1 * b.0) > 0
}

impl Net {
    pub fn new() -> Net {
        let pts = vec![[-4 * SIZE, -4 * SIZE], [10 * SIZE, -4 * SIZE], [-4 * SIZE, 10 * SIZE]];
        let all = Tri { v: [0, 1, 2], n: [NONE; 3], fixed: [false; 3], inside: false };
        Net { pts, tris: vec![all], at: vec![0; 3], last: 0 }
    }

    /// The three points of the triangle around everything.
    pub fn is_outer(&self, t: &Tri) -> bool {
        t.v.iter().any(|v| *v < 3)
    }

    fn side(&self, a: usize, b: usize, c: usize) -> i64 {
        orient(self.pts[a], self.pts[b], self.pts[c])
    }

    fn put(&mut self, t: usize, v: [usize; 3], n: [usize; 3], fixed: [bool; 3], inside: bool) {
        self.tris[t] = Tri { v, n, fixed, inside };

        for c in v {
            self.at[c] = t;
        }
    }

    fn relink(&mut self, t: usize, old: usize, new: usize) {
        if let Some(t) = self.tris.get_mut(t) {
            for n in &mut t.n {
                if *n == old {
                    *n = new;
                    return;
                }
            }
        }
    }

    fn locate(&self, p: Grid) -> Option<Place> {
        let mut t = self.last;

        for turn in 0..4 * self.tris.len() + 64 {
            let tri = &self.tris[t];
            let mut on = [false; 3];
            let mut next = None;

            // another first edge every time, so that the walk cannot go in circles for ever
            for j in 0..3 {
                let k = (turn + j) % 3;

                match orient(self.pts[tri.v[(k + 1) % 3]], self.pts[tri.v[(k + 2) % 3]], p) {
                    -1 => {
                        next = Some(tri.n[k]);
                        break;
                    }
                    0 => on[k] = true,
                    _ => {}
                }
            }

            match next {
                Some(NONE) => return None,
                Some(x) => t = x,
                None => {
                    return Some(match on {
                        [false, false, false] => Place::Inside(t),
                        [true, false, false] => Place::Edge(t, 0),
                        [false, true, false] => Place::Edge(t, 1),
                        [false, false, true] => Place::Edge(t, 2),
                        _ => Place::Point(tri.v[on.iter().position(|x| !x).unwrap_or(0)]),
                    })
                }
            }
        }

        None
    }

    /// The new point, or the one that is there already. None when it would split a fixed edge.
    pub fn insert(&mut self, p: Grid) -> Option<usize> {
        self.insert_any(p, false)
    }

    fn insert_any(&mut self, p: Grid, split_fixed: bool) -> Option<usize> {
        let place = self.locate(p)?;
        let new = self.pts.len();
        let count = self.tris.len();
        let blank = Tri { v: [0; 3], n: [NONE; 3], fixed: [false; 3], inside: false };

        let around: Vec<usize> = match place {
            Place::Point(v) => return Some(v),
            Place::Inside(t) => {
                let o = self.tris[t];
                let [a, b, c] = o.v;
                let (t1, t2) = (count, count + 1);
                self.pts.push(p);
                self.at.push(t);
                self.tris.extend([blank; 2]);
                self.put(t, [new, a, b], [o.n[2], t1, t2], [o.fixed[2], false, false], o.inside);
                self.put(t1, [new, b, c], [o.n[0], t2, t], [o.fixed[0], false, false], o.inside);
                self.put(t2, [new, c, a], [o.n[1], t, t1], [o.fixed[1], false, false], o.inside);
                self.relink(o.n[0], t, t1);
                self.relink(o.n[1], t, t2);
                vec![t, t1, t2]
            }
            Place::Edge(t, k) => {
                let o = self.tris[t];
                let u = o.n[k];

                let f = o.fixed[k];

                if (f && !split_fixed) || u == NONE {
                    return None;
                }

                let q = self.tris[u];
                let m = q.n.iter().position(|x| *x == t)?;
                let (c, a, b) = (o.v[k], o.v[(k + 1) % 3], o.v[(k + 2) % 3]);
                let d = q.v[m];
                let (na, nb) = (o.n[(k + 1) % 3], o.n[(k + 2) % 3]);
                let (fa, fb) = (o.fixed[(k + 1) % 3], o.fixed[(k + 2) % 3]);
                // u is (d, b, a)
                let (mb, ma) = (q.n[(m + 1) % 3], q.n[(m + 2) % 3]);
                let (gb, ga) = (q.fixed[(m + 1) % 3], q.fixed[(m + 2) % 3]);
                let (t1, u1) = (count, count + 1);
                self.pts.push(p);
                self.at.push(t);
                self.tris.extend([blank; 2]);
                self.put(t, [new, c, a], [nb, u, t1], [fb, f, false], o.inside);
                self.put(t1, [new, b, c], [na, t, u1], [fa, false, f], o.inside);
                self.put(u, [new, a, d], [mb, u1, t], [gb, false, f], q.inside);
                self.put(u1, [new, d, b], [ma, t1, u], [ga, f, false], q.inside);
                self.relink(na, t, t1);
                self.relink(ma, u, u1);
                vec![t, t1, u, u1]
            }
        };

        self.last = count;
        let mut stack = around;

        while let Some(t) = stack.pop() {
            let o = self.tris[t];

            if o.v[0] != new || o.fixed[0] || o.n[0] == NONE {
                continue;
            }

            let u = o.n[0];
            let d = self.opposite(u, t);

            if in_circle(self.pts[o.v[0]], self.pts[o.v[1]], self.pts[o.v[2]], self.pts[d]) {
                self.flip(t, 0);
                stack.extend([t, u]);
            }
        }

        Some(new)
    }

    /// The corner of u that does not touch its neighbour t.
    fn opposite(&self, u: usize, t: usize) -> usize {
        let q = &self.tris[u];
        q.v[q.n.iter().position(|x| *x == t).unwrap_or(0)]
    }

    /// Turns the edge opposite to corner k; the corner is the first of both triangles afterwards.
    fn flip(&mut self, t: usize, k: usize) {
        let o = self.tris[t];
        let u = o.n[k];
        let q = self.tris[u];
        let m = q.n.iter().position(|x| *x == t).unwrap_or(0);
        let (p, a, b, d) = (o.v[k], o.v[(k + 1) % 3], o.v[(k + 2) % 3], q.v[m]);
        let (ka, kb, mb, ma) = ((k + 1) % 3, (k + 2) % 3, (m + 1) % 3, (m + 2) % 3);
        self.put(t, [p, a, d], [q.n[mb], u, o.n[kb]], [q.fixed[mb], false, o.fixed[kb]], o.inside);
        self.put(u, [p, d, b], [q.n[ma], o.n[ka], t], [q.fixed[ma], o.fixed[ka], false], o.inside);
        self.relink(q.n[mb], u, t);
        self.relink(o.n[ka], t, u);
    }

    /// The triangles around a point, each with the index of the point in it.
    fn fan(&self, p: usize) -> Vec<(usize, usize)> {
        let first = self.at[p];
        let mut out = Vec::new();

        // both ways, because the outermost points have an open fan
        for step in [1, 2] {
            let mut t = first;

            while t != NONE && out.len() <= self.tris.len() {
                let Some(k) = self.tris[t].v.iter().position(|v| *v == p) else { break };

                if !(t == first && step == 2) {
                    out.push((t, k));
                }

                t = self.tris[t].n[(k + step) % 3];

                if t == first {
                    return out;
                }
            }
        }

        out
    }

    /// The triangle in which b follows a, and the corner opposite to that edge.
    fn find(&self, a: usize, b: usize) -> Option<(usize, usize)> {
        self.fan(a).into_iter().find(|(t, k)| self.tris[*t].v[(k + 1) % 3] == b).map(|(t, k)| (t, (k + 2) % 3))
    }

    fn set_fixed(&mut self, t: usize, k: usize, fixed: bool) {
        self.tris[t].fixed[k] = fixed;
        let u = self.tris[t].n[k];

        if u != NONE {
            if let Some(m) = self.tris[u].n.iter().position(|x| *x == t) {
                self.tris[u].fixed[m] = fixed;
            }
        }
    }

    /// Makes a-b an edge, or several when points lie on it or fixed edges cross it: those are split.
    pub fn connect(&mut self, a: usize, b: usize) -> bool {
        self.connect_split(a, b, &mut 64)
    }

    fn connect_split(&mut self, a: usize, b: usize, left: &mut usize) -> bool {
        let mut from = a;

        for _ in 0..self.pts.len() + 64 {
            if from == b {
                return true;
            }

            match self.connect_next(from, b) {
                Ok(x) => from = x,
                Err(Some(crossed)) if *left > 0 => {
                    *left -= 1;
                    let Some(p) = self.split(from, b, crossed, left) else { return false };

                    if !self.connect_split(from, p, left) {
                        return false;
                    }

                    from = p;
                }
                Err(_) => return false,
            }
        }

        false
    }

    /// Splits the fixed edge x-y where a-b crosses it.
    fn split(&mut self, a: usize, b: usize, (x, y): (usize, usize), left: &mut usize) -> Option<usize> {
        let [pa, pb, px, py] = [a, b, x, y].map(|i| self.pts[i]);
        let far = |p: Grid| ((pb[0] - pa[0]) * (p[1] - pa[1]) - (pb[1] - pa[1]) * (p[0] - pa[0])) as f64;
        let t = far(px) / (far(px) - far(py));
        let p = [0, 1].map(|k| px[k] + ((py[k] - px[k]) as f64 * t).round() as i64);

        if p == px || p == py {
            return Some(if p == px { x } else { y });
        }

        let (t, k) = self.find(x, y)?;
        self.set_fixed(t, k, false);
        let new = self.insert_any(p, true)?;
        (self.connect_split(x, new, left) && self.connect_split(new, y, left)).then_some(new)
    }

    /// Fixes the first piece of a-b and returns its end; or the fixed edge that is in the way.
    fn connect_next(&mut self, a: usize, b: usize) -> Result<usize, Option<(usize, usize)>> {
        let (pa, pb) = (self.pts[a], self.pts[b]);
        let mut start = None;

        for (t, k) in self.fan(a) {
            let v = self.tris[t].v;
            let (x, y) = (v[(k + 1) % 3], v[(k + 2) % 3]);

            for (c, edge) in [(x, (k + 2) % 3), (y, (k + 1) % 3)] {
                let p = self.pts[c];
                let ahead = (p[0] - pa[0]) * (pb[0] - pa[0]) + (p[1] - pa[1]) * (pb[1] - pa[1]) > 0;

                if c == b || (ahead && orient(pa, pb, p) == 0) {
                    self.set_fixed(t, edge, true);
                    return Ok(c);
                }
            }

            if self.side(a, b, x) < 0 && self.side(a, b, y) > 0 {
                start = Some((t, k));
            }
        }

        // the edges in the way
        let (mut t, mut k) = start.ok_or(None)?;
        let mut crossed = std::collections::VecDeque::new();
        let end = loop {
            let o = self.tris[t];

            let (x, y) = (o.v[(k + 1) % 3], o.v[(k + 2) % 3]);

            if o.fixed[k] || o.n[k] == NONE {
                return Err(o.fixed[k].then_some((x, y)));
            }

            crossed.push_back((x, y));
            let u = o.n[k];
            let d = self.opposite(u, t);
            let s = self.side(a, b, d);

            if d == b || s == 0 {
                break d;
            }

            // go on across the edge between d and the corner on the other side of a-b
            let out = if s > 0 { y } else { x };
            k = self.tris[u].v.iter().position(|v| *v == out).ok_or(None)?;
            t = u;
        };

        let mut made = Vec::new();
        let mut left = 64 + 8 * crossed.len() * crossed.len();

        while let Some((x, y)) = crossed.pop_front() {
            left = left.checked_sub(1).ok_or(None)?;
            let (t, k) = self.find(x, y).ok_or(None)?;
            let p = self.tris[t].v[k];
            let d = self.opposite(self.tris[t].n[k], t);

            if self.side(p, x, d) <= 0 || self.side(p, d, y) <= 0 {
                crossed.push_back((x, y)); // the two triangles do not make a convex shape yet
                continue;
            }

            self.flip(t, k);
            let cuts = |c: usize| c != a && c != end;

            if cuts(p) && cuts(d) && self.side(a, end, p) * self.side(a, end, d) < 0 {
                let right_first = self.side(a, end, p) < 0;
                crossed.push_back(if right_first { (p, d) } else { (d, p) });
            } else {
                made.push((p, d));
            }
        }

        let (t, k) = self.find(a, end).ok_or(None)?;
        self.set_fixed(t, k, true);
        self.improve(made);
        Ok(end)
    }

    /// Flips until every edge that may be moved is Delaunay again.
    fn improve(&mut self, mut edges: Vec<(usize, usize)>) {
        let mut left = 1000 + 100 * edges.len();

        while let Some((x, y)) = edges.pop() {
            left -= 1;

            if left == 0 {
                return;
            }

            let Some((t, k)) = self.find(x, y) else { continue };
            let o = self.tris[t];

            if o.fixed[k] || o.n[k] == NONE {
                continue;
            }

            let (p, d) = (o.v[k], self.opposite(o.n[k], t));
            let circle = in_circle(self.pts[o.v[0]], self.pts[o.v[1]], self.pts[o.v[2]], self.pts[d]);

            if circle && self.side(p, x, d) > 0 && self.side(p, d, y) > 0 {
                self.flip(t, k);
                edges.extend([(p, x), (x, d), (d, y), (y, p)]);
            }
        }
    }

    /// Sets `inside` for every region between fixed edges; `test` gets a point of the region.
    pub fn classify(&mut self, test: impl Fn([f64; 2]) -> bool) {
        let mut seen = vec![false; self.tris.len()];

        for first in 0..self.tris.len() {
            if seen[first] {
                continue;
            }

            let mut region = vec![first];
            seen[first] = true;
            let mut next = 0;
            let mut best = (0i128, first);
            let mut outer = false;

            while let Some(t) = region.get(next).copied() {
                next += 1;
                let o = self.tris[t];
                outer |= self.is_outer(&o);
                let [a, b, c] = o.v.map(|v| self.pts[v].map(i128::from));
                let area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);

                if area > best.0 {
                    best = (area, t);
                }

                for k in 0..3 {
                    if !o.fixed[k] && o.n[k] != NONE && !seen[o.n[k]] {
                        seen[o.n[k]] = true;
                        region.push(o.n[k]);
                    }
                }
            }

            let v = self.tris[best.1].v.map(|v| self.pts[v]);
            let middle = [0, 1].map(|k| v.iter().map(|p| p[k] as f64).sum::<f64>() / 3.0);
            let inside = !outer && test(middle);

            for t in region {
                self.tris[t].inside = inside;
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn check(net: &Net) {
        for (i, t) in net.tris.iter().enumerate() {
            assert!(net.side(t.v[0], t.v[1], t.v[2]) > 0, "flat or turned triangle");

            for k in 0..3 {
                if t.n[k] != NONE {
                    let u = &net.tris[t.n[k]];
                    let m = u.n.iter().position(|x| *x == i).expect("neighbours know each other");
                    assert_eq!((t.v[(k + 1) % 3], t.v[(k + 2) % 3]), (u.v[(m + 2) % 3], u.v[(m + 1) % 3]));
                    assert_eq!(t.fixed[k], u.fixed[m]);
                }
            }
        }
    }

    fn next(seed: &mut u64) -> i64 {
        *seed = seed.wrapping_mul(6364136223846793005).wrapping_add(1442695040888963407);
        (*seed >> 33) as i64
    }

    #[test]
    fn random_points_and_edges() {
        for (round, range) in [(1u64, SIZE), (2, 40), (3, 12), (4, SIZE), (5, 100)] {
            let mut seed = round;
            let mut net = Net::new();
            let ids: Vec<usize> = (0..300).map(|_| net.insert([next(&mut seed) % range, next(&mut seed) % range]).unwrap()).collect();
            check(&net);
            let mut done = 0;

            for _ in 0..200 {
                let (a, b) = (ids[next(&mut seed) as usize % 300], ids[next(&mut seed) as usize % 300]);
                done += net.connect(a, b) as usize;
                check(&net);
            }

            assert!(done > 5);
            let area: i128 = net.tris.iter().map(|t| {
                let [a, b, c] = t.v.map(|v| net.pts[v].map(i128::from));
                (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
            }).sum();
            assert_eq!(area, (14 * SIZE as i128).pow(2));
        }
    }

    #[test]
    fn crossing_edges_get_a_point() {
        let mut net = Net::new();
        let v = [[0, 0], [100, 100], [0, 100], [100, 0], [30, 60], [90, 61]].map(|p| net.insert(p).unwrap());
        assert!(net.connect(v[0], v[1]) && net.connect(v[2], v[3]) && net.connect(v[4], v[5]));
        check(&net);
        assert_eq!(net.insert([50, 50]), Some(9));
        assert!(net.tris.iter().flat_map(|t| t.fixed).filter(|f| *f).count() > 10);
    }
}
