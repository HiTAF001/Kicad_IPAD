//! Geometry from the entities of a file. Lengths stay in the unit of the file.

use crate::curve::{knots, Curve, NurbsCurve};
use crate::math::{Frame, V3};
use crate::nurbs_surface::NurbsSurface;
use crate::part21::{Entity, StepFile, Value};
use crate::surface::Surface;

const MAX_DEPTH: usize = 8;

/// The arguments after the name of a simple entity.
fn args<'a>(file: &'a StepFile, id: Option<&Value>, name: &str) -> Option<&'a [Value]> {
    file.get(id?.as_ref()?)?.record(name)?.args.get(1..)
}

fn triple(list: &[Value]) -> Option<V3> {
    let at = |i: usize| list.get(i).map_or(Some(0.0), Value::as_f64);
    let p = V3 { x: list.first()?.as_f64()?, y: at(1)?, z: at(2)? };
    p.dot(p).is_finite().then_some(p)
}

/// CARTESIAN_POINT
pub fn point(file: &StepFile, id: u64) -> Option<V3> {
    triple(args(file, Some(&Value::Ref(id)), "CARTESIAN_POINT")?.first()?.as_list()?)
}

fn direction(file: &StepFile, id: Option<&Value>) -> Option<V3> {
    triple(args(file, id, "DIRECTION")?.first()?.as_list()?)
}

/// VECTOR: direction times length.
fn vector(file: &StepFile, id: Option<&Value>) -> Option<V3> {
    let a = args(file, id, "VECTOR")?;
    let length = a.get(1)?.as_f64().filter(|l| *l != 0.0).unwrap_or(1.0);
    Some(direction(file, a.first())?.unit()? * length)
}

/// AXIS2_PLACEMENT_3D
pub fn placement(file: &StepFile, id: u64) -> Option<Frame> {
    let a = args(file, Some(&Value::Ref(id)), "AXIS2_PLACEMENT_3D")?;
    Some(Frame::new(point(file, a.first()?.as_ref()?)?, direction(file, a.get(1)), direction(file, a.get(2))))
}

/// The curve of an edge or a profile.
pub fn curve(file: &StepFile, id: u64) -> Result<Curve, String> {
    let mut entity = file.get(id).ok_or("a curve is missing")?;

    for _ in 0..MAX_DEPTH {
        let name = entity.name();

        // these only say more about another curve
        if !matches!(name, "TRIMMED_CURVE" | "SURFACE_CURVE" | "SEAM_CURVE" | "INTERSECTION_CURVE") {
            let found = if entity.records.iter().any(|r| r.name.contains("B_SPLINE") || is_even(&r.name)) {
                spline_curve(file, entity)
            } else {
                simple_curve(file, name, entity.records.first().and_then(|r| r.args.get(1..)).unwrap_or(&[]))?
            };
            return found.ok_or(format!("bad {name}"));
        }

        let basis = entity.records[0].args.get(1).and_then(Value::as_ref);
        entity = basis.and_then(|b| file.get(b)).ok_or(format!("bad {name}"))?;
    }

    Err("curves are nested too deeply".to_string())
}

fn simple_curve(file: &StepFile, name: &str, a: &[Value]) -> Result<Option<Curve>, String> {
    let place = || placement(file, a.first()?.as_ref()?);
    let size = |i: usize| a.get(i).and_then(Value::as_f64).filter(|x| *x > 0.0);
    let points = || a.first()?.as_list()?.iter().map(|p| point(file, p.as_ref()?)).collect::<Option<Vec<V3>>>();

    Ok(match name {
        "LINE" => (|| Some(Curve::Line { o: point(file, a.first()?.as_ref()?)?, d: vector(file, a.get(1))? }))(),
        "CIRCLE" => (|| Some(Curve::Circle { f: place()?, r: size(1)? }))(),
        "ELLIPSE" => (|| Some(Curve::Ellipse { f: place()?, a: size(1)?, b: size(2)? }))(),
        "HYPERBOLA" => (|| Some(Curve::Hyperbola { f: place()?, a: size(1)?, b: size(2)? }))(),
        "PARABOLA" => (|| Some(Curve::Parabola { f: place()?, a: size(1)? }))(),
        "POLYLINE" => points().filter(|p| p.len() > 1).map(Curve::Polyline),
        _ => return Err(format!("unsupported {name}")),
    })
}

/// A surface; `angle` is the number of radians in the angle unit of the file.
pub fn surface(file: &StepFile, id: u64, angle: f64) -> Result<Surface, String> {
    let mut entity = file.get(id).ok_or("a surface is missing")?;

    for _ in 0..MAX_DEPTH {
        let name = entity.name();

        if name != "RECTANGULAR_TRIMMED_SURFACE" {
            let found = if entity.records.iter().any(|r| r.name.contains("B_SPLINE") || is_even(&r.name)) {
                spline_surface(file, entity)
            } else {
                simple_surface(file, name, entity.records.first().and_then(|r| r.args.get(1..)).unwrap_or(&[]), angle)?
            };
            return found.ok_or(format!("bad {name}"));
        }

        let basis = entity.records[0].args.get(1).and_then(Value::as_ref);
        entity = basis.and_then(|b| file.get(b)).ok_or(format!("bad {name}"))?;
    }

    Err("surfaces are nested too deeply".to_string())
}

fn simple_surface(file: &StepFile, name: &str, a: &[Value], angle: f64) -> Result<Option<Surface>, String> {
    let place = || placement(file, a.first()?.as_ref()?);
    let number = |i: usize| a.get(i).and_then(Value::as_f64).filter(|x| x.is_finite());
    let size = |i: usize| number(i).filter(|x| *x > 0.0);
    let profile = || curve(file, a.first()?.as_ref()?).ok().map(Box::new);

    Ok(match name {
        "PLANE" => place().map(|f| Surface::Plane { f }),
        "CYLINDRICAL_SURFACE" => (|| Some(Surface::Cylinder { f: place()?, r: size(1)? }))(),
        "CONICAL_SURFACE" => (|| {
            Some(Surface::Cone { f: place()?, r: number(1).filter(|r| *r >= 0.0)?, tan: (number(2)? * angle).tan() })
        })(),
        "SPHERICAL_SURFACE" => (|| Some(Surface::Sphere { f: place()?, r: size(1)? }))(),
        "TOROIDAL_SURFACE" | "DEGENERATE_TOROIDAL_SURFACE" => {
            (|| Some(Surface::Torus { f: place()?, major: size(1)?, minor: size(2)? }))()
        }
        "SURFACE_OF_REVOLUTION" => (|| {
            let axis = args(file, a.get(1), "AXIS1_PLACEMENT")?;
            let f = Frame::new(point(file, axis.first()?.as_ref()?)?, direction(file, axis.get(1)), None);
            Some(Surface::Revolution { f, curve: profile()? })
        })(),
        "SURFACE_OF_LINEAR_EXTRUSION" => {
            (|| Some(Surface::Extrusion { curve: profile()?, d: vector(file, a.get(1))?.unit()? }))()
        }
        _ => return Err(format!("unsupported {name}")),
    })
}

// ---- B-splines -----------------------------------------------------------------------------------

/// Splines whose knots are not written, only their rule.
fn is_even(name: &str) -> bool {
    ["BEZIER_CURVE", "QUASI_UNIFORM_CURVE", "BEZIER_SURFACE", "QUASI_UNIFORM_SURFACE"].contains(&name)
}

/// The arguments that start with the degree: in a record of their own, or after the name.
fn spline_args<'a>(entity: &'a Entity, own: &str) -> Option<&'a [Value]> {
    match entity.record(own) {
        Some(r) => Some(&r.args),
        None => entity.records.first()?.args.get(1..),
    }
}

/// The k-th list before the last argument of the record with the knots.
fn knot_list<'a>(entity: &'a Entity, record: &str, k: usize) -> Option<&'a [Value]> {
    let a = &entity.record(record)?.args;
    a.get(a.len().checked_sub(1 + k)?)?.as_list()
}

fn numbers(list: &[Value]) -> Option<Vec<f64>> {
    list.iter().map(Value::as_f64).collect()
}

/// Knots in direction i of n; evenly spaced when the file has none.
fn spline_knots(entity: &Entity, record: &str, i: usize, n: usize, degree: usize, count: usize) -> Option<Vec<f64>> {
    if !entity.is(record) {
        let inner = count.checked_sub(degree + 1)?;
        let values: Vec<f64> = (0..inner + 2).map(|k| k as f64).collect();
        let times: Vec<i64> = (0..inner + 2).map(|k| if k == 0 || k == inner + 1 { degree as i64 + 1 } else { 1 }).collect();
        return knots(&values, &times, degree, count);
    }

    let times: Option<Vec<i64>> = knot_list(entity, record, 2 * n - i)?.iter().map(Value::as_i64).collect();
    knots(&numbers(knot_list(entity, record, n - i)?)?, &times?, degree, count)
}

fn degree(value: Option<&Value>) -> Option<usize> {
    usize::try_from(value?.as_i64()?).ok()
}

fn spline_curve(file: &StepFile, entity: &Entity) -> Option<Curve> {
    let a = spline_args(entity, "B_SPLINE_CURVE")?;
    let points: Option<Vec<V3>> = a.get(1)?.as_list()?.iter().map(|p| point(file, p.as_ref()?)).collect();
    let (d, points) = (degree(a.first())?, points?);
    let k = spline_knots(entity, "B_SPLINE_CURVE_WITH_KNOTS", 0, 1, d, points.len())?;
    let weights = match entity.record("RATIONAL_B_SPLINE_CURVE") {
        Some(r) => Some(numbers(r.args.first()?.as_list()?)?),
        None => None,
    };
    NurbsCurve::new(d, k, &points, weights.as_deref()).map(Curve::Nurbs)
}

fn spline_surface(file: &StepFile, entity: &Entity) -> Option<Surface> {
    let a = spline_args(entity, "B_SPLINE_SURFACE")?;
    let rows = a.get(2)?.as_list()?;
    let columns = rows.first()?.as_list()?.len();
    let mut points = Vec::with_capacity(rows.len() * columns);

    for row in rows {
        let row = row.as_list().filter(|r| r.len() == columns)?;

        for p in row {
            points.push(point(file, p.as_ref()?)?);
        }
    }

    let weights = match entity.record("RATIONAL_B_SPLINE_SURFACE") {
        Some(r) => {
            let rows: Option<Vec<Vec<f64>>> = r.args.first()?.as_list()?.iter().map(|w| numbers(w.as_list()?)).collect();
            Some(rows?.concat())
        }
        None => None,
    };
    let (du, dv) = (degree(a.first())?, degree(a.get(1))?);
    let k = |i: usize, d: usize, count: usize| spline_knots(entity, "B_SPLINE_SURFACE_WITH_KNOTS", i, 2, d, count);
    NurbsSurface::new([du, dv], [k(0, du, rows.len())?, k(1, dv, columns)?], &points, weights.as_deref()).map(Surface::Nurbs)
}

// ---- Units ---------------------------------------------------------------------------------------

/// Millimetres and radians in one unit of the file.
#[derive(Clone, Copy, Debug)]
pub struct Units {
    pub length: f64,
    pub angle: f64,
}

/// The units of a representation context; millimetres and radians when nothing is said.
pub fn units(file: &StepFile, context: u64) -> Units {
    let assigned = file.get(context).and_then(|e| e.record("GLOBAL_UNIT_ASSIGNED_CONTEXT"));
    let list = assigned.and_then(|r| r.args.last()?.as_list()).unwrap_or(&[]);
    let mut out = Units { length: 1.0, angle: 1.0 };

    for id in list.iter().filter_map(Value::as_ref) {
        let Some(entity) = file.get(id) else { continue };

        if let (true, Some(x)) = (entity.is("LENGTH_UNIT"), unit(file, id, 0)) {
            out.length = x;
        } else if let (true, Some(x)) = (entity.is("PLANE_ANGLE_UNIT"), unit(file, id, 0)) {
            out.angle = x;
        }
    }

    out
}

/// Millimetres or radians in one unit.
fn unit(file: &StepFile, id: u64, depth: usize) -> Option<f64> {
    let entity = file.get(id).filter(|_| depth < 8)?;

    if let Some(r) = entity.record("SI_UNIT") {
        let base = if r.args.get(1)?.as_enum()? == "METRE" { 1000.0 } else { 1.0 };
        return Some(base * r.args[0].as_enum().map_or(1.0, prefix));
    }

    let measure = file.get(entity.record("CONVERSION_BASED_UNIT")?.args.get(1)?.as_ref()?)?;
    let args = &measure.records.iter().find(|r| r.args.len() == 2)?.args;
    let factor = args[0].as_f64()? * unit(file, args[1].as_ref()?, depth + 1)?;
    (factor > 0.0 && factor.is_finite()).then_some(factor)
}

fn prefix(name: &str) -> f64 {
    const ALL: [(&str, i32); 13] = [
        ("EXA", 18), ("PETA", 15), ("TERA", 12), ("GIGA", 9), ("MEGA", 6), ("KILO", 3), ("HECTO", 2),
        ("DECA", 1), ("DECI", -1), ("CENTI", -2), ("MILLI", -3), ("MICRO", -6), ("NANO", -9),
    ];
    ALL.iter().find(|p| p.0 == name).map_or(if name == "PICO" { 1e-12 } else { 1.0 }, |p| 10f64.powi(p.1))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::math::v3;

    fn file(body: &str) -> StepFile {
        StepFile::parse(format!("ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\n{body}\nENDSEC;\nEND-ISO-10303-21;\n").as_bytes()).unwrap()
    }

    const BASE: &str = "#1=CARTESIAN_POINT('',(1.,2.,3.));#2=DIRECTION('',(0.,0.,2.));#3=DIRECTION('',(1.,0.,0.));\
        #4=AXIS2_PLACEMENT_3D('',#1,#2,#3);#5=AXIS2_PLACEMENT_3D('',#1,$,$);#6=VECTOR('',#2,5.);#7=LINE('',#1,#6);\
        #11=CARTESIAN_POINT('',(0.,0.));#12=CARTESIAN_POINT('',(1.,0.,0.));#13=CARTESIAN_POINT('',(1.,1.,0.));#14=CARTESIAN_POINT('',(0.,1.,0.));";

    #[test]
    fn simple_curves() {
        let f = file(&format!("{BASE}#20=CIRCLE('',#4,2.5);#21=ELLIPSE('',#5,3.,1.);#22=POLYLINE('',(#11,#12,#13));\
            #23=SURFACE_CURVE('',#20,(#99),.PCURVE_S1.);#24=TRIMMED_CURVE('',#23,(#1),(#2),.T.,.CARTESIAN.);#25=CLOTHOID('',#4,1.);\
            #26=TRIMMED_CURVE('',#26,(#1),(#2),.T.,.CARTESIAN.);"));
        assert!(matches!(curve(&f, 7), Ok(Curve::Line { o, d }) if o == v3(1.0, 2.0, 3.0) && d == v3(0.0, 0.0, 5.0)));
        assert!(matches!(curve(&f, 20), Ok(Curve::Circle { f, r }) if r == 2.5 && f.z == v3(0.0, 0.0, 1.0)));
        assert!(matches!(curve(&f, 21), Ok(Curve::Ellipse { a, b, .. }) if a == 3.0 && b == 1.0));
        assert!(matches!(curve(&f, 22), Ok(Curve::Polyline(p)) if p.len() == 3));
        assert!(matches!(curve(&f, 24), Ok(Curve::Circle { .. })));
        assert_eq!(curve(&f, 25).unwrap_err(), "unsupported CLOTHOID");
        assert!(curve(&f, 26).is_err() && curve(&f, 999).is_err());
    }

    #[test]
    fn splines() {
        let f = file(&format!("{BASE}#30=B_SPLINE_CURVE_WITH_KNOTS('',3,(#11,#12,#13,#14),.UNSPECIFIED.,.F.,.F.,(4,4),(0.,2.),.UNSPECIFIED.);\
            #31=(BOUNDED_CURVE() B_SPLINE_CURVE(2,(#12,#13,#14),.UNSPECIFIED.,.F.,.F.) B_SPLINE_CURVE_WITH_KNOTS((3,3),(0.,1.),.UNSPECIFIED.) \
            CURVE() GEOMETRIC_REPRESENTATION_ITEM() RATIONAL_B_SPLINE_CURVE((1.,0.70710678118654757,1.)) REPRESENTATION_ITEM(''));\
            #32=B_SPLINE_CURVE_WITH_KNOTS('',3,(#11,#12,#13,#14),.UNSPECIFIED.,.F.,.F.,(4,3),(0.,2.),.UNSPECIFIED.);\
            #33=QUASI_UNIFORM_CURVE('',2,(#11,#12,#13,#14),.UNSPECIFIED.,.F.,.F.);\
            #40=B_SPLINE_SURFACE_WITH_KNOTS('',1,1,((#11,#12),(#14,#13)),.UNSPECIFIED.,.F.,.F.,.F.,(2,2),(2,2),(0.,1.),(0.,3.),.UNSPECIFIED.);\
            #41=(BOUNDED_SURFACE() B_SPLINE_SURFACE(1,1,((#11,#12),(#14,#13)),.UNSPECIFIED.,.F.,.F.,.F.) \
            B_SPLINE_SURFACE_WITH_KNOTS((2,2),(2,2),(0.,1.),(0.,1.),.UNSPECIFIED.) RATIONAL_B_SPLINE_SURFACE(((1.,1.),(1.,1.))) SURFACE());"));
        let c = curve(&f, 30).unwrap();
        assert!(c.point(0.0).dist(v3(0.0, 0.0, 0.0)) < 1e-12 && c.point(2.0).dist(v3(0.0, 1.0, 0.0)) < 1e-12);
        assert!((curve(&f, 31).unwrap().point(0.3).len() - 1.0).abs() < 1e-9);
        assert!(curve(&f, 32).is_err());
        assert!(curve(&f, 33).unwrap().range() == Some((0.0, 2.0)));
        assert!(surface(&f, 40, 1.0).unwrap().point(0.0, 3.0).dist(v3(1.0, 0.0, 0.0)) < 1e-12);
        assert!(surface(&f, 41, 1.0).unwrap().point(0.5, 0.5).dist(v3(0.5, 0.5, 0.0)) < 1e-12);
    }

    #[test]
    fn surfaces() {
        let f = file(&format!("{BASE}#50=PLANE('',#4);#51=CYLINDRICAL_SURFACE('',#4,2.);#52=CONICAL_SURFACE('',#4,2.,45.);\
            #53=SPHERICAL_SURFACE('',#4,2.);#54=TOROIDAL_SURFACE('',#4,5.,1.);#55=AXIS1_PLACEMENT('',#1,#2);#56=SURFACE_OF_REVOLUTION('',#7,#55);\
            #57=SURFACE_OF_LINEAR_EXTRUSION('',#7,#6);#58=OFFSET_SURFACE('',#50,1.,.F.);#59=CYLINDRICAL_SURFACE('',#4,$);"));
        assert!(matches!(surface(&f, 50, 1.0), Ok(Surface::Plane { .. })));
        assert!(matches!(surface(&f, 51, 1.0), Ok(Surface::Cylinder { r, .. }) if r == 2.0));
        assert!(matches!(surface(&f, 52, 1f64.to_radians()), Ok(Surface::Cone { tan, .. }) if (tan - 1.0).abs() < 1e-12));
        assert!(matches!(surface(&f, 53, 1.0), Ok(Surface::Sphere { .. })));
        assert!(matches!(surface(&f, 54, 1.0), Ok(Surface::Torus { major, minor, .. }) if major == 5.0 && minor == 1.0));
        assert!(matches!(surface(&f, 56, 1.0), Ok(Surface::Revolution { f, .. }) if f.z == v3(0.0, 0.0, 1.0)));
        assert!(matches!(surface(&f, 57, 1.0), Ok(Surface::Extrusion { d, .. }) if d == v3(0.0, 0.0, 1.0)));
        assert_eq!(surface(&f, 58, 1.0).unwrap_err(), "unsupported OFFSET_SURFACE");
        assert_eq!(surface(&f, 59, 1.0).unwrap_err(), "bad CYLINDRICAL_SURFACE");
    }

    #[test]
    fn unit_contexts() {
        let f = file("#1=(GEOMETRIC_REPRESENTATION_CONTEXT(3) GLOBAL_UNCERTAINTY_ASSIGNED_CONTEXT((#9)) GLOBAL_UNIT_ASSIGNED_CONTEXT((#2,#3,#4)) REPRESENTATION_CONTEXT('',''));\
            #2=(LENGTH_UNIT() NAMED_UNIT(*) SI_UNIT(.MILLI.,.METRE.));#3=(NAMED_UNIT(*) PLANE_ANGLE_UNIT() SI_UNIT($,.RADIAN.));\
            #4=(NAMED_UNIT(*) SI_UNIT($,.STERADIAN.) SOLID_ANGLE_UNIT());\
            #11=(GLOBAL_UNIT_ASSIGNED_CONTEXT((#12,#13)) REPRESENTATION_CONTEXT('',''));#12=(CONVERSION_BASED_UNIT('INCH',#14) LENGTH_UNIT() NAMED_UNIT(#16));\
            #14=LENGTH_MEASURE_WITH_UNIT(LENGTH_MEASURE(25.4),#2);#13=(CONVERSION_BASED_UNIT('DEGREE',#15) NAMED_UNIT(#16) PLANE_ANGLE_UNIT());\
            #15=(MEASURE_WITH_UNIT(PLANE_ANGLE_MEASURE(0.5),#3) PLANE_ANGLE_MEASURE_WITH_UNIT());#16=DIMENSIONAL_EXPONENTS(1.,0.,0.,0.,0.,0.,0.);\
            #21=(GLOBAL_UNIT_ASSIGNED_CONTEXT((#22)) REPRESENTATION_CONTEXT('',''));#22=(LENGTH_UNIT() NAMED_UNIT(*) SI_UNIT($,.METRE.));");
        let near = |u: Units, l: f64, a: f64| assert!((u.length - l).abs() < 1e-9 && (u.angle - a).abs() < 1e-12, "{} {}", u.length, u.angle);
        near(units(&f, 1), 1.0, 1.0);
        near(units(&f, 11), 25.4, 0.5);
        near(units(&f, 21), 1000.0, 1.0);
        near(units(&f, 99), 1.0, 1.0);
    }
}
