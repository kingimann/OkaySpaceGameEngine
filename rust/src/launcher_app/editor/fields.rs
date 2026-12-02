//! Object Settings' content as plain data: the selected object read with `object.inspect` (its name, whether it is on, its
//! Position, Rotation & Size, and every Part with its values) and each Part's property list from `component.describe` (the
//! property table the desktop Inspector draws from: the type, the label, the range, the choices, read-only). Every change goes
//! back as one editor command (`object.rename`, `object.set_active`, `transform.set`, `component.set`), so this is no second
//! copy of the Inspector's rules. Numbers are shown and read here. Our own code.

use crate::Answer;

/// How a property is edited.
#[derive(Clone, Debug, PartialEq)]
pub enum Kind {
    Bool,
    Int,
    Float,
    Text,
    /// A vector of 2, 3 or 4 numbers (x, y, z, w).
    Vector(usize),
    /// r, g, b, a from 0 to 1.
    Color,
    /// One of a list of names.
    Choice(Vec<String>),
    /// A file, an object or anything else this round shows but does not edit.
    Shown,
}

/// One property of a Part, as `component.describe` lists it.
#[derive(Clone, Debug, PartialEq)]
pub struct Schema {
    pub name: String,
    /// What the Inspector calls it (the name with spaces when it has no label).
    pub label: String,
    pub kind: Kind,
    pub read_only: bool,
    pub range: Option<(f64, f64)>,
}

/// A property's value now.
#[derive(Clone, Debug, PartialEq)]
pub enum Value {
    Bool(bool),
    Numbers(Vec<f64>),
    Text(String),
    Missing,
}

#[derive(Clone, Debug, PartialEq)]
pub struct Prop {
    pub schema: Schema,
    pub value: Value,
}

/// A Part (a component) of the object.
#[derive(Clone, Debug, PartialEq)]
pub struct Part {
    /// Its type ("Light", "MeshRenderer").
    pub kind: String,
    /// Which one of that type on the object (0 = the first): component.set's "Type#n".
    pub index: usize,
    pub props: Vec<Prop>,
}

impl Part {
    /// The property path component.get / component.set take ("Light.intensity", "Camera#1.depth").
    pub fn path(&self, prop: &str) -> String {
        if self.index == 0 {
            format!("{}.{}", self.kind, prop)
        } else {
            format!("{}#{}.{}", self.kind, self.index, prop)
        }
    }
}

/// The selected object as Object Settings shows it.
#[derive(Clone, Debug, PartialEq, Default)]
pub struct Inspected {
    pub id: String,
    pub name: String,
    pub active: bool,
    pub position: [f64; 3],
    pub rotation: [f64; 3],
    pub size: [f64; 3],
    pub parts: Vec<Part>,
}

/// A type name with spaces ("MeshRenderer" -> "Mesh Renderer", "Rigidbody3D" stays whole).
pub fn spaced(name: &str) -> String {
    let mut out = String::new();
    let chars: Vec<char> = name.chars().collect();
    for (i, &c) in chars.iter().enumerate() {
        if i > 0 && c.is_uppercase() && chars[i - 1].is_lowercase() {
            out.push(' ');
        }
        out.push(c);
    }
    out
}

/// A property name as words ("spotAngle" -> "Spot angle", "castShadows" -> "Cast shadows").
pub fn words(name: &str) -> String {
    let mut out = String::new();
    for (i, c) in name.chars().enumerate() {
        if i == 0 {
            out.extend(c.to_uppercase());
        } else if c.is_uppercase() {
            out.push(' ');
            out.extend(c.to_lowercase());
        } else if c == '_' {
            out.push(' ');
        } else {
            out.push(c);
        }
    }
    out
}

/// A number as a field shows it: at most three decimals, no trailing zeros ("1.5", "0", "-2.125").
pub fn fmt_num(v: f64) -> String {
    if !v.is_finite() {
        return "0".into();
    }
    let s = format!("{:.3}", v);
    let s = s.trim_end_matches('0').trim_end_matches('.');
    if s == "-0" || s.is_empty() {
        "0".into()
    } else {
        s.to_string()
    }
}

/// What a person typed as a number ("1,5" works as "1.5"); None while it is not one yet ("", "-", "1e").
pub fn parse_num(s: &str) -> Option<f64> {
    let t = s.trim().replace(',', ".");
    if t.is_empty() {
        return None;
    }
    t.parse::<f64>().ok().filter(|v| v.is_finite())
}

/// The schema of one type from a `component.describe` answer.
pub fn read_schema(a: &Answer) -> Vec<Schema> {
    let mut out = Vec::new();
    for i in 0.. {
        let at = format!("data.properties.{}", i);
        let Some(name) = a.text(&format!("{}.name", at)) else { break };
        let ty = a.text(&format!("{}.type", at)).unwrap_or_default();
        let mut options = Vec::new();
        while let Some(o) = a.text(&format!("{}.options.{}", at, options.len())) {
            options.push(o);
        }
        let kind = match ty.as_str() {
            "Bool" => Kind::Bool,
            "Int" => Kind::Int,
            "Float" => Kind::Float,
            "String" => Kind::Text,
            "Vec2" => Kind::Vector(2),
            "Vec3" => Kind::Vector(3),
            "Vec4" | "Quat" => Kind::Vector(4),
            "Color" => Kind::Color,
            "Enum" if !options.is_empty() => Kind::Choice(options),
            _ => Kind::Shown,
        };
        let label = a.text(&format!("{}.label", at)).filter(|l| !l.is_empty()).unwrap_or_else(|| words(&name));
        let read_only = a.number(&format!("{}.readOnly", at)) == Some(1.0);
        let range = match (a.number(&format!("{}.min", at)), a.number(&format!("{}.max", at))) {
            (Some(lo), Some(hi)) => Some((lo, hi)),
            _ => None,
        };
        out.push(Schema { name, label, kind, read_only, range });
    }
    out
}

/// A value at `path` of an inspect answer, read as `kind` says.
fn read_value(a: &Answer, path: &str, kind: &Kind) -> Value {
    let nums = |keys: &[&str]| -> Value {
        let v: Option<Vec<f64>> = keys.iter().map(|k| a.number(&format!("{}.{}", path, k))).collect();
        v.map(Value::Numbers).unwrap_or(Value::Missing)
    };
    match kind {
        Kind::Bool => a.number(path).map(|n| Value::Bool(n != 0.0)).unwrap_or(Value::Missing),
        Kind::Int | Kind::Float => a.number(path).map(|n| Value::Numbers(vec![n])).unwrap_or(Value::Missing),
        Kind::Vector(2) => nums(&["x", "y"]),
        Kind::Vector(3) => nums(&["x", "y", "z"]),
        Kind::Vector(_) => nums(&["x", "y", "z", "w"]),
        Kind::Color => nums(&["r", "g", "b", "a"]),
        Kind::Text | Kind::Choice(_) | Kind::Shown => a.text(path).map(Value::Text).unwrap_or(Value::Missing),
    }
}

/// An `object.inspect` answer as Object Settings shows it; `schema(type)` gives a Part type's properties (cached by the caller).
pub fn read_inspected(a: &Answer, mut schema: impl FnMut(&str) -> Vec<Schema>) -> Option<Inspected> {
    let id = a.text("data.id")?;
    let v3 = |p: &str| -> [f64; 3] {
        [
            a.number(&format!("{}.x", p)).unwrap_or(0.0),
            a.number(&format!("{}.y", p)).unwrap_or(0.0),
            a.number(&format!("{}.z", p)).unwrap_or(0.0),
        ]
    };
    let mut parts = Vec::new();
    for i in 0.. {
        let at = format!("data.components.{}", i);
        let Some(kind) = a.text(&format!("{}.type", at)) else { break };
        if kind == "Transform" {
            continue; // Position, Rotation & Size has its own rows
        }
        let index = parts.iter().filter(|p: &&Part| p.kind == kind).count();
        let props = schema(&kind)
            .into_iter()
            .map(|s| {
                let value = read_value(a, &format!("{}.properties.{}", at, s.name), &s.kind);
                Prop { schema: s, value }
            })
            .collect();
        parts.push(Part { kind, index, props });
    }
    Some(Inspected {
        id,
        name: a.text("data.name").unwrap_or_default(),
        active: a.number("data.active") != Some(0.0),
        position: v3("data.position"),
        rotation: v3("data.rotation"),
        size: v3("data.scale"),
        parts,
    })
}

/// A list of numbers as component.set's value: one number alone, else {x,y,z,w} or {r,g,b,a}.
pub fn numbers_json(kind: &Kind, v: &[f64]) -> String {
    let keys: &[&str] = match kind {
        Kind::Color => &["r", "g", "b", "a"],
        _ => &["x", "y", "z", "w"],
    };
    if v.len() == 1 && !matches!(kind, Kind::Vector(_) | Kind::Color) {
        return fmt_num(v[0]);
    }
    let body: Vec<String> = v.iter().zip(keys).map(|(n, k)| format!("\"{}\":{}", k, fmt_num(*n))).collect();
    format!("{{{}}}", body.join(","))
}

/// A choice property's value as one of its names: the name itself, or the name at its number when the type gives numbers.
pub fn choice_now(options: &[String], raw: &str) -> String {
    match raw.parse::<usize>() {
        Ok(n) if n < options.len() && !options.iter().any(|o| o == raw) => options[n].clone(),
        _ => raw.to_string(),
    }
}

/// How a number in the simple Object Settings changes: the + and − buttons move it one `step`, a finger dragged sideways
/// across it moves it `per_point` for each point (rounded to `fine`), and it never goes under `min`.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Stepper {
    pub step: f64,
    pub per_point: f64,
    pub fine: f64,
    pub min: Option<f64>,
}

/// Position: half a unit a press, a fiftieth of a unit a point dragged.
pub const POSITION_STEP: Stepper = Stepper { step: 0.5, per_point: 0.02, fine: 0.01, min: None };
/// Size (one number for all three sides): a quarter a press, never flat.
pub const SIZE_STEP: Stepper = Stepper { step: 0.25, per_point: 0.01, fine: 0.01, min: Some(0.05) };
/// Turn: 15 degrees a press, a degree a point.
pub const TURN_STEP: Stepper = Stepper { step: 15.0, per_point: 1.0, fine: 1.0, min: None };

impl Stepper {
    /// `v` after a press of + (`up`) or −: on the next step (1.3 + 0.5 -> 1.5, not 1.8), so presses land on round numbers.
    pub fn press(&self, v: f64, up: bool) -> f64 {
        let k = v / self.step;
        let near = k.round();
        let n = if (k - near).abs() < 1e-6 {
            near + if up { 1.0 } else { -1.0 }
        } else if up {
            k.ceil()
        } else {
            k.floor()
        };
        self.clamp(n * self.step)
    }
    /// `start` after the finger moved `dx` points sideways.
    pub fn drag(&self, start: f64, dx: f32) -> f64 {
        let v = start + dx as f64 * self.per_point;
        self.clamp(if self.fine > 0.0 { (v / self.fine).round() * self.fine } else { v })
    }
    fn clamp(&self, v: f64) -> f64 {
        let v = if v.abs() < 1e-9 { 0.0 } else { v };
        match self.min {
            Some(m) => v.max(m),
            None => v,
        }
    }
}

/// The one size of an object whose three sides are scaled the same (x = y = z), else None (shown as three numbers).
pub fn uniform_size(size: &[f64; 3]) -> Option<f64> {
    ((size[0] - size[1]).abs() < 1e-6 && (size[1] - size[2]).abs() < 1e-6).then_some(size[0])
}

/// The colour a beginner means by "its colour": the first Part that draws it (a mesh, a sprite, a light, a text) and its colour
/// property: (the property's path for component.set, r, g, b, a).
pub fn main_colour(o: &Inspected) -> Option<(String, [f64; 4])> {
    for want in ["MeshRenderer", "SpriteRenderer", "Light", "Text"] {
        for part in o.parts.iter().filter(|p| p.kind.contains(want)) {
            let prop = part
                .props
                .iter()
                .find(|p| p.schema.kind == Kind::Color && p.schema.name.eq_ignore_ascii_case("color"))
                .or_else(|| part.props.iter().find(|p| p.schema.kind == Kind::Color));
            if let Some(Prop { schema, value: Value::Numbers(n) }) = prop {
                if n.len() >= 3 && !schema.read_only {
                    return Some((part.path(&schema.name), [n[0], n[1], n[2], n.get(3).copied().unwrap_or(1.0)]));
                }
            }
        }
    }
    None
}

/// The physics Part for this scene (a 2D one or a 3D one) and whether the object has one.
pub fn physics(o: &Inspected, is_2d: bool) -> (&'static str, bool) {
    let kind = if is_2d { "Rigidbody2D" } else { "Rigidbody3D" };
    (kind, o.parts.iter().any(|p| p.kind == "Rigidbody2D" || p.kind == "Rigidbody3D"))
}

/// The colours offered as swatches (named for the screen reader and the tooltip), then the object's own when it is none of them.
pub const SWATCHES: [(&str, [u8; 3]); 12] = [
    ("White", [242, 242, 242]),
    ("Grey", [150, 152, 158]),
    ("Black", [38, 38, 42]),
    ("Red", [226, 68, 68]),
    ("Orange", [240, 140, 50]),
    ("Yellow", [245, 205, 60]),
    ("Green", [80, 190, 90]),
    ("Teal", [40, 170, 160]),
    ("Blue", [60, 120, 230]),
    ("Purple", [140, 90, 220]),
    ("Pink", [235, 120, 180]),
    ("Brown", [140, 95, 60]),
];

/// A swatch's colour as component.set's {r, g, b, a} (keeping the object's alpha).
pub fn swatch_json(rgb: [u8; 3], alpha: f64) -> String {
    numbers_json(&Kind::Color, &[rgb[0] as f64 / 255.0, rgb[1] as f64 / 255.0, rgb[2] as f64 / 255.0, alpha])
}

/// Which swatch a colour is (to mark it), within a small difference.
pub fn swatch_of(c: [f64; 4]) -> Option<usize> {
    SWATCHES.iter().position(|(_, rgb)| (0..3).all(|i| (c[i] - rgb[i] as f64 / 255.0).abs() < 0.02))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_choice_by_name_or_number() {
        let o: Vec<String> = ["Directional", "Point", "Spot"].iter().map(|s| s.to_string()).collect();
        assert_eq!(choice_now(&o, "1"), "Point");
        assert_eq!(choice_now(&o, "Spot"), "Spot");
        assert_eq!(choice_now(&o, "7"), "7");
    }

    #[test]
    fn steppers_land_on_round_numbers() {
        assert_eq!(POSITION_STEP.press(1.0, true), 1.5);
        assert_eq!(POSITION_STEP.press(1.3, true), 1.5);
        assert_eq!(POSITION_STEP.press(1.3, false), 1.0);
        assert_eq!(POSITION_STEP.press(0.5, false), 0.0);
        assert_eq!(POSITION_STEP.press(0.0, false), -0.5);
        assert_eq!(SIZE_STEP.press(0.25, false), 0.05); // never flat
        assert_eq!(SIZE_STEP.press(1.0, true), 1.25);
        assert_eq!(TURN_STEP.press(10.0, true), 15.0);
        assert_eq!(POSITION_STEP.drag(1.0, 50.0), 2.0);
        assert!((POSITION_STEP.drag(1.0, -12.0) - 0.76).abs() < 1e-9);
        assert_eq!(SIZE_STEP.drag(0.2, -100.0), 0.05);
        assert_eq!(TURN_STEP.drag(90.0, 2.6), 93.0);
        assert_eq!(uniform_size(&[2.0, 2.0, 2.0]), Some(2.0));
        assert_eq!(uniform_size(&[1.0, 2.0, 1.0]), None);
    }

    #[test]
    fn the_main_colour_and_physics() {
        let colour = |name: &str| Schema { name: name.into(), label: "Colour".into(), kind: Kind::Color, read_only: false, range: None };
        let part = |kind: &str, props: Vec<Prop>| Part { kind: kind.into(), index: 0, props };
        let mut o = Inspected::default();
        assert!(main_colour(&o).is_none());
        o.parts.push(part("Light", vec![Prop { schema: colour("color"), value: Value::Numbers(vec![1.0, 1.0, 0.5, 1.0]) }]));
        o.parts.push(part(
            "MeshRenderer",
            vec![
                Prop { schema: colour("emission"), value: Value::Numbers(vec![0.0, 0.0, 0.0, 1.0]) },
                Prop { schema: colour("color"), value: Value::Numbers(vec![0.2, 0.4, 0.6]) },
            ],
        ));
        // the mesh's colour first, its "color" property over another colour
        assert_eq!(main_colour(&o), Some(("MeshRenderer.color".into(), [0.2, 0.4, 0.6, 1.0])));
        o.parts.remove(1);
        assert_eq!(main_colour(&o).unwrap().0, "Light.color");
        assert_eq!(physics(&o, false), ("Rigidbody3D", false));
        o.parts.push(part("Rigidbody3D", vec![]));
        assert_eq!(physics(&o, false), ("Rigidbody3D", true));
        assert_eq!(physics(&Inspected::default(), true), ("Rigidbody2D", false));
    }

    #[test]
    fn swatches() {
        assert_eq!(swatch_json([255, 0, 51], 1.0), r#"{"r":1,"g":0,"b":0.2,"a":1}"#);
        assert_eq!(swatch_of([226.0 / 255.0, 68.0 / 255.0, 68.0 / 255.0, 1.0]), Some(3));
        assert_eq!(swatch_of([0.5, 0.1, 0.9, 1.0]), None);
        // every swatch is told apart from the others
        for (i, (_, a)) in SWATCHES.iter().enumerate() {
            let c = [a[0] as f64 / 255.0, a[1] as f64 / 255.0, a[2] as f64 / 255.0, 1.0];
            assert_eq!(swatch_of(c), Some(i));
        }
    }

    #[test]
    fn names_as_words() {
        assert_eq!(spaced("MeshRenderer"), "Mesh Renderer");
        assert_eq!(spaced("Rigidbody3D"), "Rigidbody3D");
        assert_eq!(spaced("Light"), "Light");
        assert_eq!(words("spotAngle"), "Spot angle");
        assert_eq!(words("cast_shadows"), "Cast shadows");
    }

    #[test]
    fn numbers_shown_and_read() {
        assert_eq!(fmt_num(1.5), "1.5");
        assert_eq!(fmt_num(2.0), "2");
        assert_eq!(fmt_num(-0.0001), "0");
        assert_eq!(fmt_num(-2.12549), "-2.125");
        assert_eq!(fmt_num(f64::NAN), "0");
        assert_eq!(parse_num(" 1,5 "), Some(1.5));
        assert_eq!(parse_num("-"), None);
        assert_eq!(parse_num(""), None);
        assert_eq!(parse_num("1."), Some(1.0));
        assert_eq!(parse_num("inf"), None);
    }

    #[test]
    fn an_object_with_a_light() {
        let describe = Answer {
            json: r#"{"ok":true,"data":{"name":"Light","properties":[
                {"name":"intensity","type":"Float","min":0,"max":8,"readOnly":false},
                {"name":"type","type":"Enum","options":["Directional","Point","Spot"],"readOnly":false},
                {"name":"color","type":"Color","label":"Colour","readOnly":false},
                {"name":"castShadows","type":"Bool","readOnly":false},
                {"name":"cookie","type":"AssetPath","readOnly":true}]}}"#
                .into(),
        };
        let schema = read_schema(&describe);
        assert_eq!(schema.len(), 5);
        assert_eq!(schema[0].range, Some((0.0, 8.0)));
        assert_eq!(schema[1].kind, Kind::Choice(vec!["Directional".into(), "Point".into(), "Spot".into()]));
        assert_eq!(schema[2].label, "Colour");
        assert_eq!(schema[3].label, "Cast shadows");
        assert!(schema[4].read_only && schema[4].kind == Kind::Shown);
        let inspect = Answer {
            json: r#"{"ok":true,"data":{"id":"g1","name":"Lamp","active":true,"position":{"x":1,"y":2,"z":3},
                "rotation":{"x":0,"y":90,"z":0},"scale":{"x":1,"y":1,"z":1},
                "components":[{"type":"Transform","enabled":true,"properties":{}},
                {"type":"Light","enabled":true,"properties":{"intensity":1.5,"type":"Point","color":{"r":1,"g":0.5,"b":0,"a":1},"castShadows":false,"cookie":""}}]}}"#
                .into(),
        };
        let mut asked = Vec::new();
        let o = read_inspected(&inspect, |t| {
            asked.push(t.to_string());
            schema.clone()
        })
        .unwrap();
        assert_eq!(asked, ["Light"]); // the Transform is the Position, Rotation & Size rows
        assert_eq!((o.id.as_str(), o.name.as_str(), o.active), ("g1", "Lamp", true));
        assert_eq!((o.position, o.rotation[1]), ([1.0, 2.0, 3.0], 90.0));
        let p = &o.parts[0];
        assert_eq!(p.path("intensity"), "Light.intensity");
        assert_eq!(p.props[0].value, Value::Numbers(vec![1.5]));
        assert_eq!(p.props[1].value, Value::Text("Point".into()));
        assert_eq!(p.props[2].value, Value::Numbers(vec![1.0, 0.5, 0.0, 1.0]));
        assert_eq!(p.props[3].value, Value::Bool(false));
        assert_eq!(numbers_json(&Kind::Color, &[1.0, 0.5, 0.0, 1.0]), r#"{"r":1,"g":0.5,"b":0,"a":1}"#);
        assert_eq!(numbers_json(&Kind::Float, &[2.25]), "2.25");
        assert_eq!(numbers_json(&Kind::Vector(3), &[1.0, 2.0, 3.0]), r#"{"x":1,"y":2,"z":3}"#);
        let second = Part { kind: "Camera".into(), index: 1, props: vec![] };
        assert_eq!(second.path("depth"), "Camera#1.depth");
        assert!(read_inspected(&Answer { json: r#"{"ok":false}"#.into() }, |_| Vec::new()).is_none());
    }
}
