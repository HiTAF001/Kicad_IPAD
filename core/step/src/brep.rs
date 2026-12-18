//! Solids and their places: from the entities of a file to coloured triangles in millimetres.

use crate::math::{Frame, V3};
use crate::mesh::{mesh_face, sample_edge, Tolerance};
use crate::part21::{Entity, StepFile, Value};
use crate::shape::{self, Units};
use crate::style::Styles;
use std::collections::{HashMap, HashSet};
use std::rc::Rc;

type Color = [u8; 4];
type Triangles = Rc<Vec<(Color, [V3; 3])>>;

/// The colour of things that have none; KiCad uses the same one.
const WHITE: Color = [255; 4];
const MAX_DEPTH: usize = 32;
const MAX_PLACES: usize = 20_000;
const MAX_PROBLEMS: usize = 50;

/// Everything of one colour (red, green, blue, opacity).
#[derive(Debug, Clone)]
pub struct Part {
    pub color: Color,
    pub triangles: Vec<[V3; 3]>,
}

#[derive(Debug, Clone, Default)]
pub struct Report {
    pub faces: usize,
    pub failed: usize,
    pub problems: Vec<String>,
}

/// The things of one SHAPE_REPRESENTATION and the units of their numbers.
struct Representation {
    items: Vec<u64>,
    units: Units,
}

struct Builder<'a> {
    file: &'a StepFile,
    styles: Styles,
    tolerance: Tolerance,
    representations: HashMap<u64, Representation>,
    /// Meshed once, however often an assembly uses them.
    solids: HashMap<u64, Triangles>,
    edges: HashMap<u64, Option<Rc<Vec<V3>>>>,
    parts: Vec<Part>,
    places: usize,
    report: Report,
}

/// Reads a STEP file. `tolerance.chord` is in millimetres.
pub fn convert(data: &[u8], tolerance: &Tolerance) -> Result<(Vec<Part>, Report), String> {
    let file = StepFile::parse(data)?;
    let mut b = Builder {
        file: &file,
        styles: Styles::read(&file),
        tolerance: *tolerance,
        representations: representations(&file),
        solids: HashMap::new(),
        edges: HashMap::new(),
        parts: Vec::new(),
        places: 0,
        report: Report::default(),
    };
    b.place_all();

    if b.parts.iter().all(|p| p.triangles.is_empty()) {
        return Err(b.report.problems.first().map_or("nothing to show".to_string(), |p| format!("nothing to show: {p}")));
    }

    Ok((b.parts, b.report))
}

fn refs(value: Option<&Value>) -> Vec<u64> {
    value.and_then(Value::as_list).unwrap_or(&[]).iter().filter_map(Value::as_ref).collect()
}

fn representations(file: &StepFile) -> HashMap<u64, Representation> {
    let mut units: HashMap<u64, Units> = HashMap::new();
    let mut out = HashMap::new();

    for id in file.ids() {
        let Some(entity) = file.get(*id) else { continue };
        let Some(own) = entity.records.iter().find(|r| r.name.ends_with("SHAPE_REPRESENTATION")) else { continue };
        let args = &entity.record("REPRESENTATION").unwrap_or(own).args;
        let context = args.get(2).and_then(Value::as_ref).unwrap_or(0);
        let units = *units.entry(context).or_insert_with(|| shape::units(file, context));
        out.insert(*id, Representation { items: refs(args.get(1)), units });
    }

    out
}

/// The one that stands for the group of x.
fn find(groups: &HashMap<u64, u64>, mut x: u64) -> u64 {
    while let Some(up) = groups.get(&x) {
        x = *up;
    }

    x
}

impl Builder<'_> {
    // ---- Places ----------------------------------------------------------------------------------

    /// A placement of a representation, in millimetres.
    fn frame(&self, representation: u64, item: u64) -> Option<Frame> {
        let f = shape::placement(self.file, item)?;
        Some(Frame { o: f.o * self.representations.get(&representation)?.units.length, ..f })
    }

    /// Walks down the assembly from everything that is not a part of something else.
    fn place_all(&mut self) {
        let file = self.file;
        let mut groups: HashMap<u64, u64> = HashMap::new();
        let mut placed = Vec::new();

        for id in file.ids() {
            let Some(entity) = file.get(*id) else { continue };
            let own = entity.records.iter().find(|r| r.name.ends_with("REPRESENTATION_RELATIONSHIP") && r.args.len() >= 4);
            let Some(args) = own.map(|r| &r.args) else { continue };
            let (Some(a), Some(b)) = (args[2].as_ref(), args[3].as_ref()) else { continue };

            if !self.representations.contains_key(&a) || !self.representations.contains_key(&b) {
                continue;
            }

            if let Some(r) = entity.record("REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION") {
                placed.extend(r.args.last().and_then(Value::as_ref).map(|t| (*id, a, b, t)));
            } else {
                // the same thing described twice
                let (x, y) = (find(&groups, a), find(&groups, b));

                if x != y {
                    groups.insert(x, y);
                }
            }
        }

        let mut children: HashMap<u64, Vec<(u64, Frame)>> = HashMap::new();
        let mut inner: HashSet<u64> = HashSet::new();
        let components = self.components();

        for (relation, first, second, transformation) in placed {
            // most programs write the child first, SolidWorks also the other way round
            let is_child = |r: u64| components.get(&relation).is_some_and(|c| c.iter().any(|c| find(&groups, *c) == find(&groups, r)));
            let turned = is_child(second) && !is_child(first);
            let (child, parent) = if turned { (second, first) } else { (first, second) };
            let Some(local) = self.transformation(child, parent, transformation, turned) else { continue };
            let (c, p) = (find(&groups, child), find(&groups, parent));

            if c != p {
                inner.insert(c);
                children.entry(p).or_default().push((c, local));
            }
        }

        for (_, map) in file.all("REPRESENTATION_MAP") {
            inner.extend(map.records[0].args.last().and_then(Value::as_ref).map(|r| find(&groups, r)));
        }

        let mut members: HashMap<u64, Vec<u64>> = HashMap::new();
        let mut order = Vec::new();

        for id in file.ids().iter().filter(|id| self.representations.contains_key(id)) {
            let list = members.entry(find(&groups, *id)).or_default();

            if list.is_empty() {
                order.push(find(&groups, *id));
            }

            list.push(*id);
        }

        let mut roots: Vec<u64> = order.iter().copied().filter(|g| !inner.contains(g)).collect();

        if roots.is_empty() {
            roots = order;
        }

        let mut stack: Vec<(u64, Frame, usize)> = roots.into_iter().rev().map(|g| (g, Frame::IDENTITY, 0)).collect();

        while let Some((group, place, depth)) = stack.pop() {
            self.places += 1;

            if self.places > MAX_PLACES || depth > MAX_DEPTH {
                continue;
            }

            for id in members.get(&group).into_iter().flatten() {
                self.place_items(*id, &place, depth);
            }

            for (child, local) in children.get(&group).into_iter().flatten().rev() {
                stack.push((*child, local.moved(&Frame::IDENTITY, &place), depth + 1));
            }
        }
    }

    /// The representations of the child that each placed relation is about, as the product structure
    /// has it: CONTEXT_DEPENDENT_SHAPE_REPRESENTATION -> NEXT_ASSEMBLY_USAGE_OCCURRENCE -> product.
    fn components(&self) -> HashMap<u64, Vec<u64>> {
        let file = self.file;
        let at = |id: u64, k: usize| file.get(id)?.records[0].args.get(k)?.as_ref();
        let mut shapes: HashMap<u64, Vec<u64>> = HashMap::new();

        for (id, _) in file.all("SHAPE_DEFINITION_REPRESENTATION") {
            if let (Some(product), Some(r)) = (at(id, 0).and_then(|d| at(d, 2)), at(id, 1)) {
                shapes.entry(product).or_default().push(r);
            }
        }

        let mut out = HashMap::new();

        for (id, _) in file.all("CONTEXT_DEPENDENT_SHAPE_REPRESENTATION") {
            let Some(usage) = at(id, 1).and_then(|d| at(d, 2)) else { continue };

            if !file.get(usage).is_some_and(|u| u.is("NEXT_ASSEMBLY_USAGE_OCCURRENCE")) {
                continue;
            }

            if let (Some(relation), Some(list)) = (at(id, 0), at(usage, 4).and_then(|p| shapes.get(&p))) {
                out.insert(relation, list.clone());
            }
        }

        out
    }

    /// The place of a child in its parent (ITEM_DEFINED_TRANSFORMATION); its second item is the
    /// child's when the relation names the parent first (turned).
    fn transformation(&self, child: u64, parent: u64, id: u64, turned: bool) -> Option<Frame> {
        let args = &self.file.get(id)?.record("ITEM_DEFINED_TRANSFORMATION")?.args;
        let (first, second) = (args.get(2)?.as_ref()?, args.get(3)?.as_ref()?);
        let (a, b) = if turned { (second, first) } else { (first, second) };
        let has = |r: u64, item: u64| self.representations.get(&r).is_some_and(|r| r.items.contains(&item));
        let (from, to) = if has(child, b) && has(parent, a) && !has(child, a) { (b, a) } else { (a, b) };
        Some(Frame::IDENTITY.moved(&self.frame(child, from)?, &self.frame(parent, to)?))
    }

    fn place_items(&mut self, representation: u64, place: &Frame, depth: usize) {
        let Some(r) = self.representations.get(&representation) else { return };
        let units = r.units;

        for item in r.items.clone() {
            let Some(entity) = self.file.get(item) else { continue };

            if let Some(mapped) = entity.record("MAPPED_ITEM") {
                if let Some((inner, local)) = self.mapped(representation, &mapped.args).filter(|_| depth < MAX_DEPTH) {
                    self.places += 1;

                    if self.places <= MAX_PLACES {
                        self.place_items(inner, &local.moved(&Frame::IDENTITY, place), depth + 1);
                    }
                }

                continue;
            }

            let shells = shells(entity, item);

            if shells.is_empty() {
                continue;
            }

            let solid = match self.solids.get(&item) {
                Some(s) => s.clone(),
                None => {
                    let s = Rc::new(self.mesh(item, &shells, &units));
                    self.solids.insert(item, s.clone());
                    s
                }
            };

            for (color, t) in solid.iter() {
                let at = self.parts.iter().position(|p| p.color == *color).unwrap_or_else(|| {
                    self.parts.push(Part { color: *color, triangles: Vec::new() });
                    self.parts.len() - 1
                });
                self.parts[at].triangles.push(t.map(|p| place.to_world(p)));
            }
        }
    }

    /// The representation that a MAPPED_ITEM repeats, and its place.
    fn mapped(&self, representation: u64, args: &[Value]) -> Option<(u64, Frame)> {
        let map = &self.file.get(args.get(1)?.as_ref()?)?.record("REPRESENTATION_MAP")?.args;
        let inner = map.get(1)?.as_ref()?;
        let from = self.frame(inner, map.first()?.as_ref()?)?;
        Some((inner, Frame::IDENTITY.moved(&from, &self.frame(representation, args.get(2)?.as_ref()?)?)))
    }

    // ---- Faces -----------------------------------------------------------------------------------

    fn mesh(&mut self, item: u64, shells: &[u64], units: &Units) -> Vec<(Color, [V3; 3])> {
        let tolerance = Tolerance { chord: self.tolerance.chord / units.length, angle: self.tolerance.angle };
        let mut out = Vec::new();

        for shell in shells {
            let Some((shell, outward)) = self.oriented(*shell) else { continue };
            let Some(entity) = self.file.get(shell) else { continue };
            let color = self.styles.of(shell).or(self.styles.of(item)).unwrap_or(WHITE);

            for face in refs(entity.records[0].args.get(1)) {
                let color = self.styles.of(face).unwrap_or(color);
                let mut triangles = Vec::new();
                self.report.faces += 1;

                if let Err(reason) = self.face(face, units, &tolerance, &mut triangles) {
                    self.report.failed += 1;
                    self.problem(face, &reason);
                }

                out.extend(triangles.into_iter().map(|t| {
                    let [a, b, c] = t.map(|p| p * units.length);
                    (color, if outward { [a, b, c] } else { [a, c, b] })
                }));
            }
        }

        out
    }

    /// The shell behind an ORIENTED_CLOSED_SHELL, and false when its faces are to be turned.
    fn oriented(&self, id: u64) -> Option<(u64, bool)> {
        match self.file.get(id)?.record("ORIENTED_CLOSED_SHELL") {
            Some(r) => Some((r.args.get(2)?.as_ref()?, r.args.get(3)?.as_enum()? == "T")),
            None => Some((id, true)),
        }
    }

    fn problem(&mut self, face: u64, reason: &str) {
        if self.report.problems.len() < MAX_PROBLEMS {
            let surface = self.file.get(face).and_then(|e| e.records[0].args.get(2)?.as_ref());
            let name = surface.and_then(|s| self.file.get(s)).map_or("?", Entity::name);
            self.report.problems.push(format!("{name} #{face}: {reason}"));
        }
    }

    fn face(&mut self, id: u64, units: &Units, tolerance: &Tolerance, out: &mut Vec<[V3; 3]>) -> Result<(), String> {
        let entity = self.file.get(id).ok_or("the face is missing")?;
        let args = entity.record("ADVANCED_FACE").or(entity.record("FACE_SURFACE")).map(|r| &r.args).ok_or("not a face")?;
        let surface = args.get(2).and_then(Value::as_ref).ok_or("no surface")?;
        let surface = shape::surface(self.file, surface, units.angle)?;
        let same_sense = args.get(3).and_then(Value::as_enum) != Some("F");
        let mut loops = Vec::new();

        for bound in refs(args.get(1)) {
            let bound = self.file.get(bound).map(|e| &e.records[0].args).ok_or("an edge of the face is missing")?;
            let path = bound.get(1).and_then(Value::as_ref).and_then(|l| self.path(l, tolerance)).ok_or("a bad edge loop")?;

            if !path.is_empty() {
                loops.push(path);
            }

            if bound.get(2).and_then(Value::as_enum) == Some("F") {
                loops.iter_mut().last().into_iter().for_each(|l| l.reverse());
            }
        }

        mesh_face(&surface, &loops, same_sense, tolerance, out)
    }

    /// The points of a loop; none for a loop that is only one point.
    fn path(&mut self, id: u64, tolerance: &Tolerance) -> Option<Vec<V3>> {
        let entity = self.file.get(id)?;
        let args = &entity.records[0].args;

        match entity.name() {
            "VERTEX_LOOP" => Some(Vec::new()),
            "POLY_LOOP" => refs(args.get(1)).into_iter().map(|p| shape::point(self.file, p)).collect(),
            "EDGE_LOOP" => {
                let mut out: Vec<V3> = Vec::new();

                for oriented in refs(args.get(1)) {
                    let args = &self.file.get(oriented)?.record("ORIENTED_EDGE")?.args;
                    let points = self.edge(args.get(3)?.as_ref()?, tolerance)?;
                    let most = points.len() - 1;

                    if args.get(4)?.as_enum()? == "T" {
                        out.extend(&points[..most]);
                    } else {
                        out.extend(points[1..].iter().rev());
                    }
                }

                Some(out)
            }
            _ => None,
        }
    }

    /// The points of an edge, the same ones for both of its faces.
    fn edge(&mut self, id: u64, tolerance: &Tolerance) -> Option<Rc<Vec<V3>>> {
        if let Some(known) = self.edges.get(&id) {
            return known.clone();
        }

        let made = self.new_edge(id, tolerance).map(Rc::new);
        self.edges.insert(id, made.clone());
        made
    }

    fn new_edge(&mut self, id: u64, tolerance: &Tolerance) -> Option<Vec<V3>> {
        let args = &self.file.get(id)?.record("EDGE_CURVE")?.args;
        let vertex = |v: &Value| shape::point(self.file, self.file.get(v.as_ref()?)?.record("VERTEX_POINT")?.args.get(1)?.as_ref()?);
        let (a, b) = (vertex(args.get(1)?)?, vertex(args.get(2)?)?);

        match shape::curve(self.file, args.get(3)?.as_ref()?) {
            Ok(c) => Some(sample_edge(&c, a, b, args.get(4)?.as_enum()? == "T", tolerance)),
            Err(reason) => {
                if self.report.problems.len() < MAX_PROBLEMS {
                    self.report.problems.push(format!("EDGE_CURVE #{id}: {reason}"));
                }

                Some(vec![a, b])
            }
        }
    }
}

/// The shells of a solid.
fn shells(entity: &Entity, id: u64) -> Vec<u64> {
    let args = entity.records.first().map_or(&[][..], |r| &r.args);
    let first = args.get(1).and_then(Value::as_ref);

    match entity.name() {
        "MANIFOLD_SOLID_BREP" | "FACETED_BREP" => first.into_iter().collect(),
        "BREP_WITH_VOIDS" => first.into_iter().chain(refs(args.get(2))).collect(),
        "SHELL_BASED_SURFACE_MODEL" => refs(args.get(1)),
        "CLOSED_SHELL" | "OPEN_SHELL" | "ORIENTED_CLOSED_SHELL" => vec![id],
        _ => Vec::new(),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A box with the corner at the origin, 2 x 3 x 4, as a STEP body; ids from `n` on.
    fn cube(n: u64, color: &str) -> String {
        let p = |i: u64| [(i & 1) * 2, (i >> 1 & 1) * 3, (i >> 2 & 1) * 4];
        let mut s = String::new();
        let mut next = n + 100;

        for i in 0..8 {
            let [x, y, z] = p(i);
            s += &format!("#{}=CARTESIAN_POINT('',({x}.,{y}.,{z}.));#{}=VERTEX_POINT('',#{});", n + 10 + i, n + 20 + i, n + 10 + i);
        }

        let mut edges: Vec<(u64, u64, u64)> = Vec::new();

        for a in 0..8u64 {
            for k in 0..3 {
                let b = a | 1 << k;

                if b != a {
                    let d = [(k == 0) as u8, (k == 1) as u8, (k == 2) as u8];
                    s += &format!("#{}=DIRECTION('',({}.,{}.,{}.));#{}=VECTOR('',#{},1.);#{}=LINE('',#{},#{});#{}=EDGE_CURVE('',#{},#{},#{},.T.);",
                        next, d[0], d[1], d[2], next + 1, next, next + 2, n + 10 + a, next + 1, next + 3, n + 20 + a, n + 20 + b, next + 2);
                    edges.push((a, b, next + 3));
                    next += 4;
                }
            }
        }

        let sides = [([0, 2, 3, 1], "0.,0.,-1."), ([4, 5, 7, 6], "0.,0.,1."), ([0, 1, 5, 4], "0.,-1.,0."), ([2, 6, 7, 3], "0.,1.,0."),
            ([0, 4, 6, 2], "-1.,0.,0."), ([1, 3, 7, 5], "1.,0.,0.")];
        let mut faces = Vec::new();

        for (c, normal) in sides {
            let mut oriented = Vec::new();

            for i in 0..4 {
                let (a, b) = (c[i], c[(i + 1) % 4]);
                let (id, turn) = edges.iter().find_map(|e| {
                    if (e.0, e.1) == (a, b) { Some((e.2, "T")) } else if (e.0, e.1) == (b, a) { Some((e.2, "F")) } else { None }
                }).unwrap();
                s += &format!("#{next}=ORIENTED_EDGE('',*,*,#{id},.{turn}.);");
                oriented.push(format!("#{next}"));
                next += 1;
            }

            s += &format!("#{}=EDGE_LOOP('',({}));#{}=FACE_OUTER_BOUND('',#{},.T.);#{}=DIRECTION('',({normal}));#{}=AXIS2_PLACEMENT_3D('',#{},#{},$);\
                #{}=PLANE('',#{});#{}=ADVANCED_FACE('',(#{}),#{},.T.);", next, oriented.join(","), next + 1, next, next + 2, next + 3, n + 10 + c[0], next + 2,
                next + 4, next + 3, next + 5, next + 1, next + 4);
            faces.push(format!("#{}", next + 5));
            next += 6;
        }

        s += &format!("#{}=CLOSED_SHELL('',({}));#{n}=MANIFOLD_SOLID_BREP('',#{});", n + 1, faces.join(","), n + 1);

        if !color.is_empty() {
            s += &format!("#{}=STYLED_ITEM('',(#{}),#{n});#{}=COLOUR_RGB('',{color});", n + 2, n + 3, n + 3);
        }

        s
    }

    const CONTEXT: &str = "#1=(GLOBAL_UNIT_ASSIGNED_CONTEXT((#2)) REPRESENTATION_CONTEXT('',''));#2=(LENGTH_UNIT() NAMED_UNIT(*) SI_UNIT(.MILLI.,.METRE.));\
        #3=(GLOBAL_UNIT_ASSIGNED_CONTEXT((#4)) REPRESENTATION_CONTEXT('',''));#4=(LENGTH_UNIT() NAMED_UNIT(*) SI_UNIT(.CENTI.,.METRE.));";

    fn run(body: &str) -> (Vec<Part>, Report) {
        let text = format!("ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\n{CONTEXT}{body}\nENDSEC;\nEND-ISO-10303-21;\n");
        convert(text.as_bytes(), &Tolerance { chord: 0.01, angle: 0.35 }).unwrap()
    }

    /// Volume, lowest and highest corner.
    fn measure(parts: &[Part]) -> (f64, [f64; 3], [f64; 3]) {
        let (mut volume, mut lo, mut hi) = (0.0, [f64::MAX; 3], [f64::MIN; 3]);

        for t in parts.iter().flat_map(|p| &p.triangles) {
            volume += t[0].dot((t[1] - t[0]).cross(t[2] - t[0])) / 6.0;

            for c in t {
                for (k, x) in [c.x, c.y, c.z].into_iter().enumerate() {
                    lo[k] = lo[k].min(x);
                    hi[k] = hi[k].max(x);
                }
            }
        }

        (volume, lo.map(|x| (x * 1e6).round() / 1e6), hi.map(|x| (x * 1e6).round() / 1e6))
    }

    #[test]
    fn one_box() {
        let (parts, report) = run(&format!("{}#5=ADVANCED_BREP_SHAPE_REPRESENTATION('',(#1000),#1);", cube(1000, "1.,0.,0.")));
        assert_eq!((parts.len(), report.faces, report.failed), (1, 6, 0), "{:?}", report.problems);
        assert_eq!(parts[0].color, [255, 0, 0, 255]);
        let (volume, lo, hi) = measure(&parts);
        assert!((volume - 24.0).abs() < 1e-9);
        assert_eq!((lo, hi), ([0.0; 3], [2.0, 3.0, 4.0]));
    }

    #[test]
    fn centimetres_and_no_colour() {
        let (parts, _) = run(&format!("{}#5=ADVANCED_BREP_SHAPE_REPRESENTATION('',(#1000),#3);", cube(1000, "")));
        assert_eq!(parts[0].color, WHITE);
        assert!((measure(&parts).0 - 24000.0).abs() < 1e-6);
    }

    const PLACES: &str = "#50=CARTESIAN_POINT('',(0.,0.,0.));#51=AXIS2_PLACEMENT_3D('',#50,$,$);#52=CARTESIAN_POINT('',(10.,0.,0.));\
        #53=DIRECTION('',(0.,0.,1.));#54=DIRECTION('',(0.,1.,0.));#55=AXIS2_PLACEMENT_3D('',#52,#53,#54);#56=CARTESIAN_POINT('',(0.,0.,100.));\
        #57=AXIS2_PLACEMENT_3D('',#56,$,$);";

    #[test]
    fn assembly_in_two_levels() {
        // the box, in its own representation, turned by 90 degrees at x = 10 and once more at the origin of a group that stands at z = 100
        let body = format!("{}{PLACES}#5=ADVANCED_BREP_SHAPE_REPRESENTATION('',(#51,#1000),#1);#6=SHAPE_REPRESENTATION('',(#51),#1);\
            #7=SHAPE_REPRESENTATION_RELATIONSHIP('','',#6,#5);#8=SHAPE_REPRESENTATION('',(#51,#55),#1);#9=SHAPE_REPRESENTATION('',(#51,#57),#1);\
            #60=(REPRESENTATION_RELATIONSHIP('','',#6,#8) REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION(#61) SHAPE_REPRESENTATION_RELATIONSHIP());\
            #61=ITEM_DEFINED_TRANSFORMATION('','',#51,#55);\
            #62=(REPRESENTATION_RELATIONSHIP('','',#6,#8) REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION(#63) SHAPE_REPRESENTATION_RELATIONSHIP());\
            #63=ITEM_DEFINED_TRANSFORMATION('','',#51,#51);\
            #64=(REPRESENTATION_RELATIONSHIP('','',#8,#9) REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION(#65) SHAPE_REPRESENTATION_RELATIONSHIP());\
            #65=ITEM_DEFINED_TRANSFORMATION('','',#51,#57);", cube(1000, "0.,1.,0."));
        let (parts, report) = run(&body);
        assert_eq!(report.faces, 6);
        let (volume, lo, hi) = measure(&parts);
        assert!((volume - 48.0).abs() < 1e-9, "{volume}");
        assert_eq!((lo, hi), ([0.0, 0.0, 100.0], [10.0, 3.0, 104.0]));
    }

    #[test]
    fn assembly_with_the_parent_first() {
        // the box stands at x = 10 in the group; only the product structure tells which one is the child
        let assembly = |relation: &str, items: &str| format!("{}{PLACES}#5=ADVANCED_BREP_SHAPE_REPRESENTATION('',(#51,#1000),#1);\
            #8=SHAPE_REPRESENTATION('',(#51,#55),#1);#60=(REPRESENTATION_RELATIONSHIP('','',{relation}) \
            REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION(#61) SHAPE_REPRESENTATION_RELATIONSHIP());\
            #61=ITEM_DEFINED_TRANSFORMATION('','',{items});#80=PRODUCT_DEFINITION('','',$,$);#81=PRODUCT_DEFINITION('','',$,$);\
            #82=PRODUCT_DEFINITION_SHAPE('','',#80);#83=PRODUCT_DEFINITION_SHAPE('','',#81);\
            #84=SHAPE_DEFINITION_REPRESENTATION(#82,#8);#85=SHAPE_DEFINITION_REPRESENTATION(#83,#5);\
            #86=NEXT_ASSEMBLY_USAGE_OCCURRENCE('','','',#80,#81,$);#87=PRODUCT_DEFINITION_SHAPE('','',#86);\
            #88=CONTEXT_DEPENDENT_SHAPE_REPRESENTATION(#60,#87);", cube(1000, ""));

        for (relation, items) in [("#5,#8", "#51,#55"), ("#8,#5", "#55,#51"), ("#8,#5", "#51,#55")] {
            let (volume, lo, hi) = measure(&run(&assembly(relation, items)).0);
            assert!((volume - 24.0).abs() < 1e-9, "{volume}");
            assert_eq!((lo, hi), ([7.0, 0.0, 0.0], [10.0, 2.0, 4.0]), "{relation} {items}");
        }
    }

    #[test]
    fn mapped_items() {
        let body = format!("{}{PLACES}#5=ADVANCED_BREP_SHAPE_REPRESENTATION('',(#1000),#1);#70=REPRESENTATION_MAP(#51,#5);\
            #71=MAPPED_ITEM('',#70,#57);#72=SHAPE_REPRESENTATION('',(#71),#1);", cube(1000, ""));
        let (volume, lo, hi) = measure(&run(&body).0);
        assert!((volume - 24.0).abs() < 1e-9);
        assert_eq!((lo, hi), ([0.0, 0.0, 100.0], [2.0, 3.0, 104.0]));
    }

    #[test]
    fn damage() {
        assert!(convert(b"hello", &Tolerance { chord: 0.01, angle: 0.35 }).is_err());
        let text = "ISO-10303-21;\nDATA;\n#5=SHAPE_REPRESENTATION('',(#5,#6),#1);\nENDSEC;\n";
        assert_eq!(convert(text.as_bytes(), &Tolerance { chord: 0.01, angle: 0.35 }).unwrap_err(), "nothing to show");
        let cut = format!("{}#5=ADVANCED_BREP_SHAPE_REPRESENTATION('',(#1000),#1);", cube(1000, "")).replace("PLANE(", "CRANE(");
        let text = format!("ISO-10303-21;\nDATA;\n{CONTEXT}{cut}\nENDSEC;\n");
        assert!(convert(text.as_bytes(), &Tolerance { chord: 0.01, angle: 0.35 }).is_err());
    }
}
