use crate::part21::{StepFile, Value};
use std::collections::HashMap;

const MAX_DEPTH: usize = 12;

const SKIP_NAMES: &[&str] = &[
    "CURVE_STYLE",
    "POINT_STYLE",
    "TEXT_STYLE",
    "SYMBOL_STYLE",
    "SURFACE_STYLE_BOUNDARY",
    "SURFACE_STYLE_PARAMETER_LINE",
    "SURFACE_STYLE_SILHOUETTE",
    "SURFACE_STYLE_CONTROL_GRID",
    "SURFACE_STYLE_SEGMENTATION_CURVE",
];

const COLOR_NAMES: &[(&str, [u8; 3])] = &[
    ("red", [255, 0, 0]),
    ("green", [0, 255, 0]),
    ("blue", [0, 0, 255]),
    ("yellow", [255, 255, 0]),
    ("cyan", [0, 255, 255]),
    ("magenta", [255, 0, 255]),
    ("black", [0, 0, 0]),
    ("white", [255, 255, 255]),
];

/// Result of walking a style entity: (color_rgb, transparency)
#[derive(Clone, Copy, Debug, Default)]
struct StyleResult {
    color: Option<[u8; 3]>,
    transparency: Option<f64>,
}

pub struct Styles {
    colors: HashMap<u64, [u8; 4]>,
}

impl Styles {
    /// Reads all style information from a STEP file.
    pub fn read(file: &StepFile) -> Styles {
        let mut styles = Styles { colors: HashMap::new() };
        let mut cache: HashMap<u64, StyleResult> = HashMap::new();

        // First pass: STYLED_ITEM
        for (_, entity) in file.all("STYLED_ITEM") {
            if let Some(item_id) = Self::styled_item_target(entity) {
                if let Some(style_ids) = Self::styled_item_styles(entity) {
                    for style_id in style_ids {
                        let result = Self::walk_style(file, style_id, &mut cache, 0);
                        if let Some(color) = result.color {
                            let alpha = Self::transparency_to_alpha(result.transparency);
                            let rgba = [color[0], color[1], color[2], alpha];
                            styles.colors.insert(item_id, rgba);
                            break; // first color wins
                        }
                    }
                }
            }
        }

        // Second pass: OVER_RIDING_STYLED_ITEM (overrides previous)
        for (_, entity) in file.all("OVER_RIDING_STYLED_ITEM") {
            if let Some((item_id, style_ids)) = Self::overriding_styled_item(entity) {
                for style_id in style_ids {
                    let result = Self::walk_style(file, style_id, &mut cache, 0);
                    if let Some(color) = result.color {
                        let alpha = Self::transparency_to_alpha(result.transparency);
                        let rgba = [color[0], color[1], color[2], alpha];
                        styles.colors.insert(item_id, rgba);
                        break; // first color wins
                    }
                }
            }
        }

        styles
    }

    /// Returns the color (RGBA) for an item, if any.
    pub fn of(&self, item: u64) -> Option<[u8; 4]> {
        self.colors.get(&item).copied()
    }

    /// Extracts target item ID from STYLED_ITEM entity.
    fn styled_item_target(entity: &crate::part21::Entity) -> Option<u64> {
        let record = entity.record("STYLED_ITEM")?;
        let args = &record.args;
        if args.len() >= 3 {
            if let Value::Ref(id) = args[2] {
                return Some(id);
            }
        }
        None
    }

    /// Extracts style references from STYLED_ITEM entity.
    fn styled_item_styles(entity: &crate::part21::Entity) -> Option<Vec<u64>> {
        let record = entity.record("STYLED_ITEM")?;
        let args = &record.args;
        if args.len() >= 2 {
            Self::extract_refs(&args[1])
        } else {
            None
        }
    }

    /// Extracts target item ID and style references from OVER_RIDING_STYLED_ITEM.
    fn overriding_styled_item(entity: &crate::part21::Entity) -> Option<(u64, Vec<u64>)> {
        let record = entity.record("OVER_RIDING_STYLED_ITEM")?;
        let args = &record.args;
        if args.len() >= 4 {
            let item_id = args[2].as_ref()?;
            let style_ids = Self::extract_refs(&args[1])?;
            Some((item_id, style_ids))
        } else {
            None
        }
    }

    /// Recursively extracts all Ref(u64) from a Value (including nested lists/typed).
    fn extract_refs(value: &Value) -> Option<Vec<u64>> {
        let mut refs = Vec::new();
        Self::collect_refs(value, &mut refs);
        if refs.is_empty() { None } else { Some(refs) }
    }

    fn collect_refs(value: &Value, refs: &mut Vec<u64>) {
        match value {
            Value::Ref(id) => refs.push(*id),
            Value::List(items) | Value::Typed(_, items) => {
                for item in items {
                    Self::collect_refs(item, refs);
                }
            }
            _ => {}
        }
    }

    /// Walks a style entity depth-first to find color and transparency.
    fn walk_style(
        file: &StepFile,
        id: u64,
        cache: &mut HashMap<u64, StyleResult>,
        depth: usize,
    ) -> StyleResult {
        if depth >= MAX_DEPTH {
            return StyleResult::default();
        }
        if let Some(cached) = cache.get(&id) {
            return *cached;
        }

        let entity = match file.get(id) {
            Some(e) => e,
            None => {
                cache.insert(id, StyleResult::default());
                return StyleResult::default();
            }
        };

        // Skip unwanted style types
        let name = entity.name();
        if SKIP_NAMES.contains(&name) {
            cache.insert(id, StyleResult::default());
            return StyleResult::default();
        }

        let mut result = StyleResult::default();

        // Check for color entities directly
        if name == "COLOUR_RGB" {
            if let Some(record) = entity.record("COLOUR_RGB") {
                if let Some(color) = Self::parse_colour_rgb(&record.args) {
                    result.color = Some(color);
                }
            }
        } else if name == "DRAUGHTING_PRE_DEFINED_COLOUR" {
            if let Some(record) = entity.record("DRAUGHTING_PRE_DEFINED_COLOUR") {
                if let Some(color) = Self::parse_predefined_colour(&record.args) {
                    result.color = Some(color);
                }
            }
        } else if name == "SURFACE_STYLE_TRANSPARENT" {
            if let Some(record) = entity.record("SURFACE_STYLE_TRANSPARENT") {
                if let Some(trans) = Self::parse_transparency(&record.args) {
                    result.transparency = Some(trans);
                }
            }
        }

        // If we already have both, we can stop early
        if result.color.is_some() && result.transparency.is_some() {
            cache.insert(id, result);
            return result;
        }

        // Walk all references in all records' arguments
        for record in &entity.records {
            for arg in &record.args {
                Self::walk_value(file, arg, cache, depth + 1, &mut result);
                if result.color.is_some() && result.transparency.is_some() {
                    break;
                }
            }
            if result.color.is_some() && result.transparency.is_some() {
                break;
            }
        }

        cache.insert(id, result);
        result
    }

    /// Walks a Value for references, updating result.
    fn walk_value(
        file: &StepFile,
        value: &Value,
        cache: &mut HashMap<u64, StyleResult>,
        depth: usize,
        result: &mut StyleResult,
    ) {
        match value {
            Value::Ref(id) => {
                let sub = Self::walk_style(file, *id, cache, depth);
                if result.color.is_none() {
                    result.color = sub.color;
                }
                if result.transparency.is_none() {
                    result.transparency = sub.transparency;
                }
            }
            Value::List(items) | Value::Typed(_, items) => {
                for item in items {
                    Self::walk_value(file, item, cache, depth, result);
                    if result.color.is_some() && result.transparency.is_some() {
                        break;
                    }
                }
            }
            _ => {}
        }
    }

    /// Parses COLOUR_RGB arguments: ('', r, g, b)
    fn parse_colour_rgb(args: &[Value]) -> Option<[u8; 3]> {
        if args.len() >= 4 {
            let r = args[1].as_f64()?;
            let g = args[2].as_f64()?;
            let b = args[3].as_f64()?;
            Some([
                Self::clamp_color(r),
                Self::clamp_color(g),
                Self::clamp_color(b),
            ])
        } else {
            None
        }
    }

    /// Parses DRAUGHTING_PRE_DEFINED_COLOUR arguments: ('name')
    fn parse_predefined_colour(args: &[Value]) -> Option<[u8; 3]> {
        let name = args.last()?.as_str()?;
        COLOR_NAMES.iter().find(|(n, _)| name.eq_ignore_ascii_case(n)).map(|(_, rgb)| *rgb)
    }

    /// Parses SURFACE_STYLE_TRANSPARENT arguments: (transparency)
    fn parse_transparency(args: &[Value]) -> Option<f64> {
        if args.len() >= 1 {
            args[0].as_f64()
        } else {
            None
        }
    }

    fn clamp_color(v: f64) -> u8 {
        (v.clamp(0.0, 1.0) * 255.0).round() as u8
    }

    fn transparency_to_alpha(transparency: Option<f64>) -> u8 {
        let t = transparency.unwrap_or(0.0).clamp(0.0, 1.0);
        ((1.0 - t) * 255.0).round() as u8
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn styles(body: &str) -> Styles {
        let text = format!("ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\n{body}\nENDSEC;\nEND-ISO-10303-21;\n");
        Styles::read(&StepFile::parse(text.as_bytes()).unwrap())
    }

    const CHAIN: &str = "#3=SURFACE_STYLE_USAGE(.BOTH.,#4);#4=SURFACE_SIDE_STYLE('',(#5));#5=SURFACE_STYLE_FILL_AREA(#6);\
        #6=FILL_AREA_STYLE('',(#7));#7=FILL_AREA_STYLE_COLOUR('',#8);#8=COLOUR_RGB('',0.2,0.4,1.);";

    #[test]
    fn chain() {
        let s = styles(&format!("#1=STYLED_ITEM('color',(#2),#100);#2=PRESENTATION_STYLE_ASSIGNMENT((#3,#9));{CHAIN}\
            #9=CURVE_STYLE('',#10,POSITIVE_LENGTH_MEASURE(0.1),#11);#10=DRAUGHTING_PRE_DEFINED_CURVE_FONT('continuous');#11=COLOUR_RGB('',0.,0.,0.);"));
        assert_eq!(s.of(100), Some([51, 102, 255, 255]));
        assert_eq!(s.of(101), None);
    }

    #[test]
    fn curve_styles_do_not_count() {
        let s = styles("#1=STYLED_ITEM('color',(#2),#100);#2=PRESENTATION_STYLE_ASSIGNMENT((#9));\
            #9=CURVE_STYLE('',#10,POSITIVE_LENGTH_MEASURE(0.1),#11);#10=DRAUGHTING_PRE_DEFINED_CURVE_FONT('continuous');#11=COLOUR_RGB('',0.,0.,0.);");
        assert_eq!(s.of(100), None);
    }

    #[test]
    fn overriding_and_transparent() {
        let s = styles(&format!("#20=OVER_RIDING_STYLED_ITEM('',(#21),#100,#1);#21=PRESENTATION_STYLE_ASSIGNMENT((#22));\
            #22=SURFACE_STYLE_USAGE(.BOTH.,#23);#23=SURFACE_SIDE_STYLE('',(#24));\
            #24=SURFACE_STYLE_RENDERING_WITH_PROPERTIES(.NORMAL_SHADING.,#25,(#26));#25=DRAUGHTING_PRE_DEFINED_COLOUR('yellow');\
            #26=SURFACE_STYLE_TRANSPARENT(0.6);#1=STYLED_ITEM('color',(#2),#100);#2=PRESENTATION_STYLE_ASSIGNMENT((#3));{CHAIN}"));
        assert_eq!(s.of(100), Some([255, 255, 0, 102]));
    }

    #[test]
    fn circular_references_end() {
        assert_eq!(styles("#1=STYLED_ITEM('',(#2),#100);#2=PRESENTATION_STYLE_ASSIGNMENT((#2,#3));#3=SURFACE_STYLE_USAGE(.BOTH.,#2);").of(100), None);
    }
}
