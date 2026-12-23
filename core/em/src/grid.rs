//! The lines of the grid. The field is strongest at the edges of the copper, so the lines keep a third of a
//! cell to the edge on the copper's side and two thirds on the other; between them the cells grow slowly.
//! No two lines come so close that they alone would set the time step.

/// Growth of neighbouring cells.
const RATIO: f64 = 1.4;
/// Uniform cells of the absorbing layer, and between it and the box of the far field.
pub const PML: usize = 8;

/// What a coordinate has on its lower and on its upper side.
#[derive(Debug, Clone, Copy, PartialEq)]
struct Edge {
    at: f64,
    below: bool,
    above: bool,
}

/// Sizes of the cells (mm).
#[derive(Debug, Clone, Copy)]
pub struct Sizes {
    /// At the copper's edges, elsewhere over the board, in the air.
    pub edge: f64,
    pub inside: f64,
    pub air: f64,
    /// From the board to the absorbing layer.
    pub margin: f64,
}

/// A rectangle (min, max) in the plane of the axis `a` and the other one.
pub type Rect = ([f64; 2], [f64; 2]);

/// The coordinates along `axis` where copper begins or ends. `layers`: the rectangles of each layer.
fn edges(layers: &[Vec<Rect>], axis: usize) -> Vec<Edge> {
    const TINY: f64 = 1e-6;
    let other = 1 - axis;
    let mut out: Vec<Edge> = Vec::new();

    for rects in layers {
        let mut at: Vec<f64> = rects.iter().flat_map(|r| [r.0[axis], r.1[axis]]).collect();
        let mut cross: Vec<f64> = rects.iter().flat_map(|r| [r.0[other], r.1[other]]).collect();
        at.sort_by(f64::total_cmp);
        at.dedup_by(|a, b| (*a - *b).abs() < TINY);
        cross.sort_by(f64::total_cmp);
        cross.dedup_by(|a, b| (*a - *b).abs() < TINY);

        for &x in &at {
            let copper = |side: f64, y: f64| {
                rects.iter().any(|r| {
                    let p = x + side * 2.0 * TINY;
                    p > r.0[axis] && p < r.1[axis] && y > r.0[other] && y < r.1[other]
                })
            };
            let (mut begins, mut ends) = (false, false);

            for w in cross.windows(2) {
                let y = 0.5 * (w[0] + w[1]);

                match (copper(-1.0, y), copper(1.0, y)) {
                    (false, true) => begins = true,
                    (true, false) => ends = true,
                    _ => {}
                }
            }

            if !begins && !ends {
                continue;
            }

            match out.iter_mut().find(|e| (e.at - x).abs() < TINY) {
                Some(e) => {
                    e.below |= ends;
                    e.above |= begins;
                }
                None => out.push(Edge { at: x, below: ends, above: begins }),
            }
        }
    }

    out.sort_by(|a, b| a.at.total_cmp(&b.at));
    out
}

/// Cells from `a` to `b` (without `b`) that begin with `first`, end with `last` and are at most `most`.
fn fill(a: f64, b: f64, first: f64, last: f64, most: f64, out: &mut Vec<f64>) {
    let length = b - a;
    let (mut up, mut down): (Vec<f64>, Vec<f64>) = (vec![], vec![]);
    let (mut s, mut t) = (first.min(most), last.min(most));
    let mut sum = 0.0;

    // from both ends, the smaller one first
    while sum < length * (1.0 - 1e-9) {
        if s <= t {
            up.push(s);
            sum += s;
            s = (s * RATIO).min(most);
        } else {
            down.push(t);
            sum += t;
            t = (t * RATIO).min(most);
        }
    }

    // one cell less when that fits better, then all by the same factor
    let whole = sum / length;
    let n = up.len() + down.len();

    if n > 1 {
        let drop_up = match (up.last(), down.last()) {
            (Some(x), Some(y)) => x >= y,
            (Some(_), None) => true,
            _ => false,
        };
        let cell = if drop_up { up[up.len() - 1] } else { down[down.len() - 1] };
        let without = (sum - cell) / length;

        if 1.0 / without < whole * 1.05 {
            if drop_up {
                up.pop();
            } else {
                down.pop();
            }

            sum -= cell;
        }
    }

    let k = length / sum;
    let mut x = a;
    out.push(a);

    for c in up.iter().chain(down.iter().rev()) {
        x += c * k;
        out.push(x);
    }

    out.pop();
}

/// The lines along `axis`. `exact`: coordinates that need a line of their own (the feed's), `board`: the outline.
pub fn plane(layers: &[Vec<Rect>], exact: &[f64], board: [f64; 2], axis: usize, z: &Sizes) -> Vec<f64> {
    let edges = edges(layers, axis);
    let is_exact = |x: f64| exact.iter().any(|e| (e - x).abs() < 1e-6);
    // lines with the cell they ask for next to them
    let mut anchors: Vec<(f64, f64)> = vec![];

    for (i, e) in edges.iter().enumerate() {
        let near = [i.checked_sub(1).map(|k| e.at - edges[k].at), edges.get(i + 1).map(|n| n.at - e.at)]
            .into_iter()
            .flatten()
            .fold(f64::MAX, f64::min);
        // two cells and more over the narrowest neighbour
        let d = z.edge.min(near * 0.6);

        if is_exact(e.at) || (e.below && e.above) {
            anchors.push((e.at, d));
        } else if e.above {
            anchors.push((e.at - d * 2.0 / 3.0, d));
            anchors.push((e.at + d / 3.0, d));
        } else {
            anchors.push((e.at - d / 3.0, d));
            anchors.push((e.at + d * 2.0 / 3.0, d));
        }
    }

    for &x in exact {
        if !anchors.iter().any(|a| (a.0 - x).abs() < 1e-6) {
            anchors.push((x, z.edge));
        }
    }

    anchors.sort_by(|a, b| a.0.total_cmp(&b.0));

    // lines that come too close: the feed's stay, else the two become one in the middle
    let mut lines: Vec<(f64, f64)> = vec![];

    for a in anchors {
        if let Some(last) = lines.last_mut() {
            let least = 0.45 * last.1.min(a.1);

            if a.0 - last.0 < least {
                if is_exact(a.0) {
                    *last = (a.0, last.1.min(a.1));
                } else if !is_exact(last.0) {
                    *last = (0.5 * (last.0 + a.0), last.1.min(a.1));
                }

                continue;
            }
        }

        lines.push(a);
    }

    // the outline of the board, unless a line is there already
    for x in board {
        if !lines.iter().any(|l| (l.0 - x).abs() < 0.5 * z.edge) {
            lines.push((x, z.inside));
        }
    }

    lines.sort_by(|a, b| a.0.total_cmp(&b.0));
    let mut out = vec![];

    for w in lines.windows(2) {
        fill(w[0].0, w[1].0, w[0].1, w[1].1, z.inside, &mut out);
    }

    out.push(lines[lines.len() - 1].0);
    let n = out.len();
    let (first, last) = (out[1] - out[0], out[n - 1] - out[n - 2]);
    around(&mut out, first, last, z);
    out
}

/// The lines up through the board and the air: the substrate in `cells` equal ones.
pub fn height(h: f64, cells: usize, z: &Sizes) -> Vec<f64> {
    let mut out: Vec<f64> = (0..=cells).map(|i| h * i as f64 / cells as f64).collect();
    let d = h / cells as f64;
    around(&mut out, d, d, z);
    out
}

/// The air on both sides: growing cells, then the uniform ones of the absorbing layer.
fn around(lines: &mut Vec<f64>, first: f64, last: f64, z: &Sizes) {
    let beyond = |d: f64| {
        let (mut x, mut c, mut out) = (0.0, d, vec![]);

        while x < z.margin {
            c = (c * RATIO).min(z.air);
            x += c;
            out.push(x);
        }

        for _ in 0..PML {
            x += c;
            out.push(x);
        }

        out
    };
    let (a, b) = (lines[0], lines[lines.len() - 1]);
    let mut all: Vec<f64> = beyond(first).into_iter().rev().map(|x| a - x).collect();
    all.append(lines);
    all.extend(beyond(last).into_iter().map(|x| b + x));
    *lines = all;
}

#[cfg(test)]
mod tests {
    use super::*;

    const SIZES: Sizes = Sizes { edge: 0.8, inside: 2.4, air: 5.0, margin: 40.0 };

    fn check(lines: &[f64], least: f64) {
        let d: Vec<f64> = lines.windows(2).map(|w| w[1] - w[0]).collect();
        assert!(d.iter().all(|&c| c >= least && c <= 5.0 + 1e-9), "{d:?}");

        for w in d.windows(2) {
            let r = (w[0] / w[1]).max(w[1] / w[0]);
            assert!(r < 2.6, "{r}: {w:?} in {d:?}");
        }
    }

    #[test]
    fn a_strip_keeps_lines_inside_and_outside() {
        let strip = vec![([10.0, 0.0], [11.0, 30.0])];
        let l = plane(&[strip], &[], [0.0, 30.0], 0, &SIZES);
        let inside = l.iter().filter(|&&x| x > 10.0 && x < 11.0).count();
        assert!(inside >= 2, "{l:?}");
        assert!(!l.iter().any(|x| (x - 10.0).abs() < 1e-3));
        check(&l, 0.2);
    }

    #[test]
    fn joined_rectangles_have_no_edge_between_them() {
        let two = vec![([0.0, 0.0], [10.0, 10.0]), ([10.0, 0.0], [20.0, 10.0])];
        assert_eq!(edges(&[two], 0).len(), 2);
    }

    #[test]
    fn the_feed_keeps_its_lines() {
        let gap = vec![([0.0, 0.0], [30.0, 60.0]), ([7.0, 60.5], [8.0, 66.0])];
        let l = plane(&[gap], &[60.0, 60.5], [0.0, 67.0], 1, &SIZES);

        for y in [60.0, 60.5] {
            assert!(l.iter().any(|x| (x - y).abs() < 1e-9), "{y}: {l:?}");
        }

        check(&l, 0.15);
    }

    #[test]
    fn the_board_is_in_equal_cells() {
        let l = height(1.6, 4, &SIZES);
        assert!(l.iter().any(|x| x.abs() < 1e-9) && l.iter().any(|x| (x - 1.6).abs() < 1e-9));
        check(&l, 0.39);
    }
}
