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

#[cfg(test)]
mod tests {
    use super::*;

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
