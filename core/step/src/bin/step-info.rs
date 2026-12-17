//! Measures of converted models, one line per file:
//! name, box, area, volume, triangles, areas by colour, faces, failed faces, open edges, milliseconds, problems.

use netloom_step::{brep, mesh::Tolerance};
use std::collections::HashMap;
use std::path::PathBuf;
use std::sync::atomic::{AtomicUsize, Ordering};
use std::time::Instant;

fn line(root: &str, path: &PathBuf) -> String {
    let name = path.strip_prefix(root).unwrap_or(path).with_extension("");
    let name = name.to_string_lossy().replace('\\', "/").replace(".3dshapes/", "/");
    let Ok(data) = std::fs::read(path) else { return format!("{name}\tERROR\tcannot read") };
    let start = Instant::now();
    let result = std::panic::catch_unwind(|| brep::convert(&data, &Tolerance { chord: 0.01, angle: 0.35 }));
    let ms = start.elapsed().as_millis();

    let (parts, report) = match result {
        Ok(Ok(r)) => r,
        Ok(Err(e)) => return format!("{name}\tERROR\t{e}"),
        Err(_) => return format!("{name}\tERROR\tpanic"),
    };

    let (mut lo, mut hi) = ([f64::MAX; 3], [f64::MIN; 3]);
    let (mut area, mut volume, mut count) = (0.0, 0.0, 0);
    let mut colors = String::new();
    let mut edges: HashMap<([i64; 3], [i64; 3]), i32> = HashMap::new();

    for p in &parts {
        let mut a = 0.0;

        for t in &p.triangles {
            let n = (t[1] - t[0]).cross(t[2] - t[0]);
            a += n.len() / 2.0;
            volume += t[0].dot(n) / 6.0;

            for c in t {
                for (k, x) in [c.x, c.y, c.z].into_iter().enumerate() {
                    lo[k] = lo[k].min(x);
                    hi[k] = hi[k].max(x);
                }
            }

            for k in 0..3 {
                let key = |q: netloom_step::math::V3| [q.x, q.y, q.z].map(|x| (x * 1e5).round() as i64);
                let (p, q) = (key(t[k]), key(t[(k + 1) % 3]));
                *edges.entry(if p < q { (p, q) } else { (q, p) }).or_default() += if p < q { 1 } else { -1 };
            }
        }

        count += p.triangles.len();
        area += a;
        colors += &p.color.map(|c| format!("{c:02x}")).concat();
        colors += &format!(":{a:.4} ");
    }

    let open = edges.values().filter(|v| **v != 0).count();
    let bounds = lo.iter().chain(&hi).map(|x| format!("{x:.5}")).collect::<Vec<_>>().join(" ");
    let problems = report.problems.join(" | ");
    format!(
        "{name}\t{bounds}\t{area:.5}\t{volume:.5}\t{count}\t{colors}\t{}\t{}\t{open}\t{ms}\t{problems}",
        report.faces, report.failed
    )
}

fn find(dir: PathBuf, out: &mut Vec<PathBuf>) {
    if dir.is_file() {
        out.push(dir);
        return;
    }

    for e in std::fs::read_dir(dir).into_iter().flatten().flatten() {
        let p = e.path();
        let step = p.extension().is_some_and(|x| x.eq_ignore_ascii_case("step") || x.eq_ignore_ascii_case("stp"));

        if p.is_dir() || step {
            find(p, out);
        }
    }
}

/// step-info <root> [every n-th file]
fn main() {
    let args: Vec<String> = std::env::args().collect();
    let Some(root) = args.get(1) else { return eprintln!("usage: step-info <folder or file> [every n-th file]") };
    let step = args.get(2).and_then(|x| x.parse().ok()).unwrap_or(1usize).max(1);
    let mut files = Vec::new();
    find(PathBuf::from(root), &mut files);
    files.sort();
    let files: Vec<PathBuf> = files.into_iter().step_by(step).collect();
    let next = AtomicUsize::new(0);
    std::panic::set_hook(Box::new(|_| {}));

    std::thread::scope(|s| {
        for _ in 0..std::thread::available_parallelism().map_or(4, |n| n.get().saturating_sub(4).max(1)) {
            s.spawn(|| {
                while let Some(f) = files.get(next.fetch_add(1, Ordering::Relaxed)) {
                    println!("{}", line(root, f));
                }
            });
        }
    });
}
