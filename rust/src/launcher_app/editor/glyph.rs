//! The touch editor's own drawn pictures, made of the app's rectangles, circles and lines (no image files): the tool symbols
//! the app's icon set has none of (Move, Rotate, Size, Duplicate, Focus, Drop to ground, Snap, the view), a small coloured
//! picture of each thing Add makes (a shaded cube, a sphere, a light...), and a preview of each project template (a
//! platformer's ledges, a top-down room, a road with a car). Which picture a name gets is worked out by [`pic_of`] and
//! [`preview_of`], tested on their own. Our own drawings and code.

use crate::{Frame, Rgba};

/// A one-colour tool symbol.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Glyph {
    Move,
    Rotate,
    Size,
    Duplicate,
    Focus,
    Drop,
    Grid,
    View,
    List,
}

/// A small coloured picture of something Add makes.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Pic {
    Cube,
    Sphere,
    Cylinder,
    Capsule,
    Cone,
    Plane,
    Pyramid,
    Torus,
    Sun,
    Bulb,
    Spot,
    Camera,
    Empty,
    Sprite,
    Person,
    Text,
    Tree,
}

/// A template's preview picture.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Preview {
    Scene3D,
    Scene2D,
    Empty,
    Platformer,
    TopDown,
    Person3D,
    Vehicle,
    Sandbox,
    Multiplayer,
    Menu,
    PointClick,
}

/// The picture for an Add item from its id ("cube", "mesh:Torus", "light:spot") and label.
pub fn pic_of(id: &str, label: &str, template: bool) -> Pic {
    if template || id.starts_with("player") || id.starts_with("character") {
        return Pic::Person;
    }
    let s = format!("{} {}", id, label).to_ascii_lowercase();
    let has = |w: &str| s.contains(w);
    if has("light:directional") || has("directional") || has("sun") {
        Pic::Sun
    } else if has("spot") {
        Pic::Spot
    } else if has("light") {
        Pic::Bulb
    } else if has("camera") {
        Pic::Camera
    } else if has("sprite") {
        Pic::Sprite
    } else if has("text") {
        Pic::Text
    } else if has("sphere") || has("ball") {
        Pic::Sphere
    } else if has("capsule") {
        Pic::Capsule
    } else if has("cylinder") {
        Pic::Cylinder
    } else if has("cone") {
        Pic::Cone
    } else if has("pyramid") {
        Pic::Pyramid
    } else if has("torus") || has("ring") {
        Pic::Torus
    } else if has("plane") || has("quad") || has("ground") {
        Pic::Plane
    } else if has("tree") || has("bush") || has("rock") {
        Pic::Tree
    } else if has("empty") {
        Pic::Empty
    } else {
        Pic::Cube
    }
}

/// The preview for a template by its title.
pub fn preview_of(title: &str) -> Preview {
    let t = title.to_ascii_lowercase();
    let has = |w: &str| t.contains(w);
    if has("2d scene") {
        Preview::Scene2D
    } else if has("3d scene") {
        Preview::Scene3D
    } else if t == "empty" {
        Preview::Empty
    } else if has("platformer") {
        Preview::Platformer
    } else if has("top-down") || has("top down") {
        Preview::TopDown
    } else if has("vehicle") || has("driving") || has("car") {
        Preview::Vehicle
    } else if has("sandbox") || has("voxel") {
        Preview::Sandbox
    } else if has("multiplayer") {
        Preview::Multiplayer
    } else if has("menu") {
        Preview::Menu
    } else if has("point") {
        Preview::PointClick
    } else if has("person") || has("shooter") {
        Preview::Person3D
    } else {
        Preview::Scene3D
    }
}

// ---- shapes the frame has no call for -------------------------------------------------------------------------------------

/// A filled polygon (convex or not), drawn as thin rows.
pub fn fill_poly(f: &mut Frame, pts: &[(f32, f32)], c: Rgba) {
    if pts.len() < 3 {
        return;
    }
    let (mut lo, mut hi) = (f32::MAX, f32::MIN);
    for p in pts {
        lo = lo.min(p.1);
        hi = hi.max(p.1);
    }
    let mut y = lo.floor();
    let mut xs: Vec<f32> = Vec::with_capacity(8);
    while y < hi {
        let yc = y + 0.5;
        xs.clear();
        for i in 0..pts.len() {
            let (a, b) = (pts[i], pts[(i + 1) % pts.len()]);
            if (a.1 <= yc && b.1 > yc) || (b.1 <= yc && a.1 > yc) {
                xs.push(a.0 + (yc - a.1) / (b.1 - a.1) * (b.0 - a.0));
            }
        }
        xs.sort_by(|a, b| a.total_cmp(b));
        for pair in xs.chunks(2) {
            if let [x0, x1] = pair {
                f.fill_rect(*x0, y, (x1 - x0).max(0.0), 1.0, c, 0.0);
            }
        }
        y += 1.0;
    }
}

/// The points of an ellipse around (cx, cy).
fn ellipse(cx: f32, cy: f32, rx: f32, ry: f32, n: usize) -> Vec<(f32, f32)> {
    (0..n)
        .map(|i| {
            let a = i as f32 / n as f32 * std::f32::consts::TAU;
            (cx + rx * a.cos(), cy + ry * a.sin())
        })
        .collect()
}

/// A line through the points (closed: back to the first).
fn polyline(f: &mut Frame, pts: &[(f32, f32)], c: Rgba, t: f32, closed: bool) {
    let n = pts.len();
    if n < 2 {
        return;
    }
    let last = if closed { n } else { n - 1 };
    for i in 0..last {
        let (a, b) = (pts[i], pts[(i + 1) % n]);
        f.line(a.0, a.1, b.0, b.1, c, t);
    }
}

/// An arrow head at (x, y) pointing along (dx, dy).
#[allow(clippy::too_many_arguments)]
fn head(f: &mut Frame, x: f32, y: f32, dx: f32, dy: f32, len: f32, c: Rgba, t: f32) {
    let l = (dx * dx + dy * dy).sqrt().max(1e-6);
    let (ux, uy) = (dx / l, dy / l);
    let (px, py) = (-uy, ux);
    f.line(x, y, x - ux * len + px * len * 0.7, y - uy * len + py * len * 0.7, c, t);
    f.line(x, y, x - ux * len - px * len * 0.7, y - uy * len - py * len * 0.7, c, t);
}

fn white() -> Rgba {
    Rgba::rgb(255, 255, 255)
}
fn black() -> Rgba {
    Rgba::rgb(0, 0, 0)
}

// ---- the tool symbols ----------------------------------------------------------------------------------------------------

/// A tool symbol `s` points across, centred on (cx, cy).
pub fn glyph(f: &mut Frame, g: Glyph, cx: f32, cy: f32, s: f32, c: Rgba) {
    let t = (s * 0.09).max(1.6);
    let h = s * 0.5;
    match g {
        Glyph::Move => {
            // a cross with four arrow heads
            f.line(cx - h, cy, cx + h, cy, c, t);
            f.line(cx, cy - h, cx, cy + h, c, t);
            let a = s * 0.2;
            head(f, cx + h, cy, 1.0, 0.0, a, c, t);
            head(f, cx - h, cy, -1.0, 0.0, a, c, t);
            head(f, cx, cy - h, 0.0, -1.0, a, c, t);
            head(f, cx, cy + h, 0.0, 1.0, a, c, t);
        }
        Glyph::Rotate => {
            // most of a circle and an arrow head at its open end
            let r = h * 0.8;
            let n = 20;
            let pts: Vec<(f32, f32)> = (0..=n)
                .map(|i| {
                    let a = -0.9 + i as f32 / n as f32 * (std::f32::consts::TAU - 1.2);
                    (cx + r * a.cos(), cy + r * a.sin())
                })
                .collect();
            polyline(f, &pts, c, t, false);
            let (ex, ey) = pts[n];
            let a = -0.9 + std::f32::consts::TAU - 1.2;
            head(f, ex, ey, -a.sin(), a.cos(), s * 0.2, c, t);
        }
        Glyph::Size => {
            // a small square in a big one's corner and an arrow out to the far corner
            let b = h * 0.85;
            f.stroke_rect(cx - b, cy - b, 2.0 * b, 2.0 * b, c.alpha(0.55), 2.0, t * 0.8);
            f.fill_rect(cx - b, cy + b * 0.1, b * 0.9, b * 0.9, c, 2.0);
            f.line(cx - b * 0.05, cy + b * 0.05, cx + b * 0.75, cy - b * 0.75, c, t);
            head(f, cx + b * 0.75, cy - b * 0.75, 1.0, -1.0, s * 0.18, c, t);
        }
        Glyph::Duplicate => {
            let b = h * 0.62;
            f.stroke_rect(cx - b - b * 0.35, cy - b - b * 0.35, 2.0 * b, 2.0 * b, c.alpha(0.6), 3.0, t);
            f.stroke_rect(cx - b + b * 0.35, cy - b + b * 0.35, 2.0 * b, 2.0 * b, c, 3.0, t);
            f.line(cx + b * 0.35, cy - b * 0.25, cx + b * 0.35, cy + b * 0.95, c, t);
            f.line(cx - b * 0.25, cy + b * 0.35, cx + b * 0.95, cy + b * 0.35, c, t);
        }
        Glyph::Focus => {
            // four corners and a dot: "look at it"
            let b = h * 0.85;
            let k = b * 0.45;
            for (sx, sy) in [(-1.0f32, -1.0f32), (1.0, -1.0), (1.0, 1.0), (-1.0, 1.0)] {
                let (x, y) = (cx + sx * b, cy + sy * b);
                f.line(x, y, x - sx * k, y, c, t);
                f.line(x, y, x, y - sy * k, c, t);
            }
            f.fill_circle(cx, cy, s * 0.11, c);
        }
        Glyph::Drop => {
            // an arrow down onto the ground line
            f.line(cx, cy - h, cx, cy + h * 0.45, c, t);
            head(f, cx, cy + h * 0.45, 0.0, 1.0, s * 0.22, c, t);
            f.line(cx - h, cy + h * 0.85, cx + h, cy + h * 0.85, c, t);
        }
        Glyph::Grid => {
            let b = h * 0.85;
            f.stroke_rect(cx - b, cy - b, 2.0 * b, 2.0 * b, c, 2.0, t * 0.85);
            for k in [-1.0f32 / 3.0, 1.0 / 3.0] {
                f.line(cx + k * 2.0 * b, cy - b, cx + k * 2.0 * b, cy + b, c, t * 0.7);
                f.line(cx - b, cy + k * 2.0 * b, cx + b, cy + k * 2.0 * b, c, t * 0.7);
            }
        }
        Glyph::View => {
            // a cube's outline
            let (w, q) = (h * 0.85, h * 0.45);
            let top = [(cx, cy - h), (cx + w, cy - h + q), (cx, cy - h + 2.0 * q), (cx - w, cy - h + q)];
            polyline(f, &top, c, t, true);
            f.line(cx - w, cy - h + q, cx - w, cy + h - q, c, t);
            f.line(cx + w, cy - h + q, cx + w, cy + h - q, c, t);
            f.line(cx, cy - h + 2.0 * q, cx, cy + h, c, t);
            f.line(cx - w, cy + h - q, cx, cy + h, c, t);
            f.line(cx + w, cy + h - q, cx, cy + h, c, t);
        }
        Glyph::List => {
            for k in [-1.0f32, 0.0, 1.0] {
                let y = cy + k * h * 0.6;
                f.fill_circle(cx - h * 0.8, y, t * 0.9, c);
                f.line(cx - h * 0.45, y, cx + h * 0.9, y, c, t);
            }
        }
    }
}

// ---- the Add pictures --------------------------------------------------------------------------------------------------

/// An isometric cube `s` across centred on (cx, cy): the top light, the left as `c`, the right in shade.
pub fn iso_cube(f: &mut Frame, cx: f32, cy: f32, s: f32, c: Rgba) {
    let (w, q) = (s * 0.43, s * 0.25);
    let top = [(cx, cy - 2.0 * q), (cx + w, cy - q), (cx, cy), (cx - w, cy - q)];
    let left = [(cx - w, cy - q), (cx, cy), (cx, cy + 2.0 * q), (cx - w, cy + q)];
    let right = [(cx, cy), (cx + w, cy - q), (cx + w, cy + q), (cx, cy + 2.0 * q)];
    fill_poly(f, &top, c.mix(white(), 0.35));
    fill_poly(f, &left, c);
    fill_poly(f, &right, c.mix(black(), 0.28));
}

/// A shaded ball: discs from the edge's colour to the light's, nearer the top-left each step.
fn ball(f: &mut Frame, cx: f32, cy: f32, r: f32, c: Rgba) {
    f.fill_circle(cx, cy, r, c.mix(black(), 0.3));
    let steps = 8;
    for k in 0..steps {
        let t = k as f32 / (steps - 1) as f32;
        let rr = r * (1.0 - 0.8 * t);
        f.fill_circle(cx - r * 0.3 * t, cy - r * 0.3 * t, rr, c.mix(black(), 0.3).mix(c.mix(white(), 0.45), t));
    }
}

/// The picture of something Add makes, in a square `s` across centred on (cx, cy), in its colour `c`.
pub fn pic(f: &mut Frame, p: Pic, cx: f32, cy: f32, s: f32, c: Rgba) {
    let h = s * 0.5;
    let shadow = Rgba::rgba(0, 0, 0, 60);
    match p {
        Pic::Cube => {
            fill_poly(f, &ellipse(cx, cy + h * 0.72, h * 0.75, h * 0.18, 20), shadow);
            iso_cube(f, cx, cy + h * 0.05, s * 0.9, c);
        }
        Pic::Sphere => {
            fill_poly(f, &ellipse(cx, cy + h * 0.78, h * 0.6, h * 0.14, 20), shadow);
            ball(f, cx, cy, h * 0.72, c);
        }
        Pic::Cylinder | Pic::Capsule => {
            let (w, top, bottom) = (h * 0.55, cy - h * 0.6, cy + h * 0.6);
            fill_poly(f, &ellipse(cx, bottom + h * 0.12, w * 1.1, h * 0.14, 20), shadow);
            if p == Pic::Capsule {
                f.fill_rect(cx - w, top - w * 0.3, 2.0 * w, bottom - top + w * 0.6, c.mix(black(), 0.15), w);
                f.fill_rect(cx - w * 0.6, top - w * 0.1, w * 0.5, bottom - top, c.mix(white(), 0.3), w * 0.25);
            } else {
                f.fill_rect(cx - w, top, 2.0 * w, bottom - top, c, 0.0);
                f.fill_rect(cx, top, w, bottom - top, c.mix(black(), 0.25), 0.0);
                fill_poly(f, &ellipse(cx, bottom, w, w * 0.35, 20), c.mix(black(), 0.12));
                fill_poly(f, &ellipse(cx, top, w, w * 0.35, 20), c.mix(white(), 0.35));
            }
        }
        Pic::Cone | Pic::Pyramid => {
            let (top, base) = (cy - h * 0.75, cy + h * 0.55);
            fill_poly(f, &ellipse(cx, base + h * 0.12, h * 0.75, h * 0.16, 20), shadow);
            if p == Pic::Cone {
                fill_poly(f, &ellipse(cx, base, h * 0.62, h * 0.2, 24), c.mix(black(), 0.2));
                fill_poly(f, &[(cx, top), (cx + h * 0.62, base), (cx - h * 0.62, base)], c);
                fill_poly(f, &[(cx, top), (cx + h * 0.62, base), (cx + h * 0.1, base + h * 0.2)], c.mix(black(), 0.25));
            } else {
                fill_poly(f, &[(cx, top), (cx, base + h * 0.18), (cx - h * 0.7, base - h * 0.05)], c);
                fill_poly(f, &[(cx, top), (cx + h * 0.7, base - h * 0.05), (cx, base + h * 0.18)], c.mix(black(), 0.28));
            }
        }
        Pic::Plane => {
            let q = [
                (cx - h * 0.95, cy + h * 0.15),
                (cx - h * 0.15, cy - h * 0.35),
                (cx + h * 0.95, cy - h * 0.05),
                (cx + h * 0.15, cy + h * 0.45),
            ];
            fill_poly(f, &q, c.mix(white(), 0.1));
            polyline(f, &q, c.mix(black(), 0.3), 1.5, true);
        }
        Pic::Torus => {
            let pts = ellipse(cx, cy, h * 0.62, h * 0.36, 28);
            polyline(f, &pts, c.mix(black(), 0.25), h * 0.34, true);
            let top: Vec<(f32, f32)> = pts.iter().copied().filter(|p| p.1 < cy).collect();
            polyline(f, &top, c.mix(white(), 0.25), h * 0.18, false);
        }
        Pic::Sun => {
            for i in 0..8 {
                let a = i as f32 / 8.0 * std::f32::consts::TAU;
                let (dx, dy) = (a.cos(), a.sin());
                f.line(cx + dx * h * 0.55, cy + dy * h * 0.55, cx + dx * h * 0.9, cy + dy * h * 0.9, c, (s * 0.07).max(1.5));
            }
            ball(f, cx, cy, h * 0.42, c);
        }
        Pic::Bulb => {
            f.fill_circle(cx, cy - h * 0.15, h * 0.85, c.alpha(0.18));
            ball(f, cx, cy - h * 0.15, h * 0.48, c);
            f.fill_rect(cx - h * 0.22, cy + h * 0.32, h * 0.44, h * 0.34, Rgba::rgb(150, 150, 160), 2.0);
            f.line(cx - h * 0.22, cy + h * 0.45, cx + h * 0.22, cy + h * 0.45, Rgba::rgb(110, 110, 120), 1.5);
        }
        Pic::Spot => {
            fill_poly(
                f,
                &[
                    (cx - h * 0.18, cy - h * 0.5),
                    (cx + h * 0.18, cy - h * 0.5),
                    (cx + h * 0.75, cy + h * 0.8),
                    (cx - h * 0.75, cy + h * 0.8),
                ],
                c.alpha(0.3),
            );
            fill_poly(f, &ellipse(cx, cy + h * 0.8, h * 0.75, h * 0.16, 20), c.alpha(0.55));
            f.fill_rect(cx - h * 0.3, cy - h * 0.9, h * 0.6, h * 0.45, Rgba::rgb(90, 92, 104), 3.0);
            f.fill_rect(cx - h * 0.22, cy - h * 0.5, h * 0.44, h * 0.1, c, 1.0);
        }
        Pic::Camera => {
            f.fill_rect(cx - h * 0.85, cy - h * 0.45, h * 1.2, h * 0.9, c, 4.0);
            fill_poly(
                f,
                &[
                    (cx + h * 0.35, cy - h * 0.1),
                    (cx + h * 0.9, cy - h * 0.42),
                    (cx + h * 0.9, cy + h * 0.42),
                    (cx + h * 0.35, cy + h * 0.1),
                ],
                c.mix(black(), 0.2),
            );
            f.fill_circle(cx - h * 0.25, cy, h * 0.26, c.mix(black(), 0.45));
            f.fill_circle(cx - h * 0.32, cy - h * 0.07, h * 0.08, c.mix(white(), 0.6));
        }
        Pic::Empty => {
            let (x, y) = (cx - h * 0.2, cy + h * 0.25);
            f.line(x, y, x + h * 0.75, y + h * 0.3, Rgba::rgb(235, 82, 82), 2.5);
            f.line(x, y, x, y - h * 0.85, Rgba::rgb(110, 205, 90), 2.5);
            f.line(x, y, x - h * 0.6, y + h * 0.35, Rgba::rgb(78, 140, 245), 2.5);
            f.fill_circle(x, y, 3.5, white());
        }
        Pic::Sprite => {
            f.fill_rect(cx - h * 0.8, cy - h * 0.65, h * 1.6, h * 1.3, Rgba::rgb(120, 180, 235), 4.0);
            f.fill_circle(cx + h * 0.35, cy - h * 0.28, h * 0.17, Rgba::rgb(250, 220, 90));
            fill_poly(f, &[(cx - h * 0.8, cy + h * 0.65), (cx - h * 0.2, cy - h * 0.05), (cx + h * 0.3, cy + h * 0.65)], c);
            fill_poly(f, &[(cx, cy + h * 0.65), (cx + h * 0.4, cy + h * 0.2), (cx + h * 0.8, cy + h * 0.65)], c.mix(black(), 0.2));
            f.stroke_rect(cx - h * 0.8, cy - h * 0.65, h * 1.6, h * 1.3, white().alpha(0.8), 4.0, 1.5);
        }
        Pic::Person => {
            fill_poly(f, &ellipse(cx, cy + h * 0.85, h * 0.45, h * 0.12, 18), shadow);
            f.fill_rect(cx - h * 0.36, cy - h * 0.15, h * 0.72, h * 0.95, c, h * 0.3);
            ball(f, cx, cy - h * 0.48, h * 0.3, Rgba::rgb(240, 200, 160));
        }
        Pic::Text => {
            f.fill_rect(cx - h * 0.85, cy - h * 0.6, h * 1.7, h * 1.2, c.alpha(0.2), 5.0);
            let size = s * 0.42;
            let (tw, th) = f.measure("Aa", size);
            f.draw_text(cx - tw * 0.5, cy - th * 0.5, "Aa", c, size);
        }
        Pic::Tree => {
            f.fill_rect(cx - h * 0.1, cy + h * 0.1, h * 0.2, h * 0.7, Rgba::rgb(130, 90, 60), 2.0);
            ball(f, cx, cy - h * 0.2, h * 0.55, Rgba::rgb(80, 170, 90));
        }
    }
}

// ---- the template previews ----------------------------------------------------------------------------------------------

/// A template's preview over (x, y, w, h); its corners are left square (the card rounds what is around it).
pub fn preview(f: &mut Frame, p: Preview, x: f32, y: f32, w: f32, h: f32) {
    let sky_top = Rgba::rgb(126, 176, 232);
    let sky_low = Rgba::rgb(196, 222, 246);
    let grass = Rgba::rgb(96, 178, 96);
    let dirt = Rgba::rgb(150, 104, 70);
    let u = h / 10.0; // a unit of the picture
    f.clipped(x, y, w, h, |f| match p {
        Preview::Scene3D => {
            f.gradient(x, y, w, h, sky_top, sky_low);
            fill_poly(
                f,
                &[(x - w * 0.1, y + h), (x + w * 0.25, y + h * 0.55), (x + w * 0.95, y + h * 0.55), (x + w * 1.1, y + h)],
                Rgba::rgb(150, 160, 150),
            );
            for k in 1..6 {
                let t = k as f32 / 6.0;
                f.line(
                    x + w * (0.25 - 0.35 * t),
                    y + h * (0.55 + 0.45 * t),
                    x + w * (0.95 + 0.15 * t),
                    y + h * (0.55 + 0.45 * t),
                    Rgba::rgba(255, 255, 255, 60),
                    1.0,
                );
            }
            iso_cube(f, x + w * 0.5, y + h * 0.58, u * 3.6, Rgba::rgb(200, 120, 70));
            f.fill_circle(x + w * 0.82, y + h * 0.2, u * 0.9, Rgba::rgb(255, 236, 150));
        }
        Preview::Scene2D => {
            f.gradient(x, y, w, h, sky_top, sky_low);
            f.fill_rect(x, y + h * 0.75, w, h * 0.25, grass, 0.0);
            f.fill_rect(x, y + h * 0.82, w, h * 0.18, dirt, 0.0);
            for (cx, cy) in [(0.25f32, 0.22f32), (0.68, 0.3)] {
                f.fill_circle(x + w * cx, y + h * cy, u * 0.8, white().alpha(0.9));
                f.fill_circle(x + w * cx + u, y + h * cy - u * 0.3, u, white().alpha(0.9));
                f.fill_circle(x + w * cx + u * 2.0, y + h * cy, u * 0.75, white().alpha(0.9));
            }
            f.fill_rect(x + w * 0.45, y + h * 0.75 - u * 2.0, u * 2.0, u * 2.0, Rgba::rgb(230, 110, 90), 3.0);
        }
        Preview::Empty => {
            f.fill_rect(x, y, w, h, Rgba::rgb(46, 48, 58), 0.0);
            let step = u * 1.6;
            let mut gx = x + (w % step) * 0.5;
            while gx < x + w {
                f.line(gx, y, gx, y + h, Rgba::rgba(255, 255, 255, 22), 1.0);
                gx += step;
            }
            let mut gy = y + (h % step) * 0.5;
            while gy < y + h {
                f.line(x, gy, x + w, gy, Rgba::rgba(255, 255, 255, 22), 1.0);
                gy += step;
            }
            f.line(x + w * 0.5 - u, y + h * 0.5, x + w * 0.5 + u, y + h * 0.5, Rgba::rgba(255, 255, 255, 150), 2.0);
            f.line(x + w * 0.5, y + h * 0.5 - u, x + w * 0.5, y + h * 0.5 + u, Rgba::rgba(255, 255, 255, 150), 2.0);
        }
        Preview::Platformer => {
            f.gradient(x, y, w, h, sky_top, sky_low);
            let block = u * 1.6;
            let mut bx = x;
            while bx < x + w {
                f.fill_rect(bx, y + h - block, block - 1.0, block, dirt, 0.0);
                f.fill_rect(bx, y + h - block, block - 1.0, block * 0.3, grass, 0.0);
                bx += block;
            }
            for (px, py, n) in [(0.18f32, 0.55f32, 3), (0.58, 0.38, 4)] {
                for i in 0..n {
                    let bx = x + w * px + i as f32 * block;
                    f.fill_rect(bx, y + h * py, block - 1.0, block * 0.7, Rgba::rgb(190, 130, 80), 2.0);
                }
            }
            for i in 0..3 {
                f.fill_circle(x + w * 0.63 + i as f32 * block, y + h * 0.38 - u * 1.2, u * 0.45, Rgba::rgb(250, 205, 60));
            }
            let (px, py) = (x + w * 0.24, y + h * 0.55 - u * 2.2);
            f.fill_rect(px, py, u * 1.8, u * 2.2, Rgba::rgb(235, 90, 80), u * 0.5);
            f.fill_circle(px + u * 0.6, py + u * 0.8, u * 0.2, white());
            f.fill_circle(px + u * 1.2, py + u * 0.8, u * 0.2, white());
        }
        Preview::TopDown => {
            f.fill_rect(x, y, w, h, Rgba::rgb(110, 170, 100), 0.0);
            let tile = u * 2.0;
            let mut ty = y;
            let mut row = 0;
            while ty < y + h {
                let mut tx = x + if row % 2 == 0 { 0.0 } else { tile * 0.5 };
                while tx < x + w {
                    f.fill_rect(tx + 1.0, ty + 1.0, tile * 0.5 - 2.0, tile * 0.5 - 2.0, Rgba::rgba(255, 255, 255, 14), 1.0);
                    tx += tile;
                }
                ty += tile * 0.5;
                row += 1;
            }
            let wall = Rgba::rgb(120, 110, 100);
            f.fill_rect(x + w * 0.1, y + h * 0.15, w * 0.35, u * 0.8, wall, 1.0);
            f.fill_rect(x + w * 0.1, y + h * 0.15, u * 0.8, h * 0.55, wall, 1.0);
            f.fill_rect(x + w * 0.62, y + h * 0.55, w * 0.3, u * 0.8, wall, 1.0);
            f.fill_circle(x + w * 0.5, y + h * 0.55, u * 1.0, Rgba::rgb(60, 110, 220));
            f.fill_circle(x + w * 0.5 + u * 0.7, y + h * 0.55 - u * 0.4, u * 0.3, Rgba::rgb(240, 200, 160));
            f.fill_circle(x + w * 0.8, y + h * 0.3, u * 0.8, Rgba::rgb(210, 70, 70));
        }
        Preview::Person3D | Preview::Multiplayer => {
            f.gradient(x, y, w, h * 0.5, sky_top, sky_low);
            f.fill_rect(x, y + h * 0.5, w, h * 0.5, Rgba::rgb(118, 160, 110), 0.0);
            for k in -4i32..=4 {
                let t = k as f32 / 4.0;
                f.line(x + w * 0.5 + t * w * 0.06, y + h * 0.5, x + w * 0.5 + t * w * 0.9, y + h, Rgba::rgba(255, 255, 255, 40), 1.0);
            }
            let people: &[(f32, Rgba)] = if p == Preview::Multiplayer {
                &[(0.35, Rgba::rgb(60, 110, 220)), (0.65, Rgba::rgb(220, 90, 80))]
            } else {
                &[(0.5, Rgba::rgb(60, 110, 220))]
            };
            for (px, c) in people {
                let cx = x + w * px;
                f.fill_rect(cx - u * 0.9, y + h * 0.45, u * 1.8, u * 3.2, *c, u * 0.7);
                f.fill_circle(cx, y + h * 0.45 - u * 0.6, u * 0.8, Rgba::rgb(240, 200, 160));
            }
        }
        Preview::Vehicle => {
            f.gradient(x, y, w, h, sky_top, sky_low);
            f.fill_rect(x, y + h * 0.62, w, h * 0.38, Rgba::rgb(110, 160, 100), 0.0);
            fill_poly(
                f,
                &[(x + w * 0.42, y + h * 0.62), (x + w * 0.58, y + h * 0.62), (x + w * 0.9, y + h), (x + w * 0.1, y + h)],
                Rgba::rgb(70, 72, 80),
            );
            f.line(x + w * 0.5, y + h * 0.66, x + w * 0.5, y + h * 0.74, Rgba::rgb(240, 220, 120), 2.0);
            f.line(x + w * 0.5, y + h * 0.8, x + w * 0.5, y + h * 0.92, Rgba::rgb(240, 220, 120), 2.5);
            let (cx, cy) = (x + w * 0.5, y + h * 0.66);
            f.fill_rect(cx - u * 2.6, cy - u * 1.2, u * 5.2, u * 1.6, Rgba::rgb(220, 70, 60), u * 0.4);
            f.fill_rect(cx - u * 1.6, cy - u * 2.2, u * 3.2, u * 1.2, Rgba::rgb(200, 60, 55), u * 0.4);
            f.fill_rect(cx - u * 1.3, cy - u * 2.0, u * 2.6, u * 0.8, Rgba::rgb(170, 210, 240), u * 0.2);
            f.fill_circle(cx - u * 1.6, cy + u * 0.4, u * 0.7, Rgba::rgb(30, 30, 34));
            f.fill_circle(cx + u * 1.6, cy + u * 0.4, u * 0.7, Rgba::rgb(30, 30, 34));
        }
        Preview::Sandbox => {
            f.gradient(x, y, w, h, sky_top, sky_low);
            let col = u * 1.4;
            let mut i = 0;
            let mut cx = x;
            while cx < x + w {
                let hh = h * (0.3 + 0.18 * ((i as f32 * 0.9).sin() + 1.0) * 0.5 + 0.12 * ((i as f32 * 0.37).cos()));
                f.fill_rect(cx, y + h - hh, col - 1.0, hh, dirt, 0.0);
                f.fill_rect(cx, y + h - hh, col - 1.0, col * 0.5, grass, 0.0);
                cx += col;
                i += 1;
            }
        }
        Preview::Menu => {
            f.gradient(x, y, w, h, Rgba::rgb(40, 40, 70), Rgba::rgb(90, 60, 130));
            let bw = w * 0.5;
            f.fill_rect(x + (w - w * 0.6) * 0.5, y + h * 0.16, w * 0.6, u * 1.4, white().alpha(0.85), 3.0);
            for k in 0..3 {
                f.fill_rect(x + (w - bw) * 0.5, y + h * 0.42 + k as f32 * u * 1.8, bw, u * 1.3, Rgba::rgb(120, 110, 230), u * 0.65);
            }
        }
        Preview::PointClick => {
            f.fill_rect(x, y, w, h, Rgba::rgb(170, 140, 110), 0.0);
            f.fill_rect(x, y + h * 0.7, w, h * 0.3, Rgba::rgb(120, 90, 70), 0.0);
            f.fill_rect(x + w * 0.62, y + h * 0.25, w * 0.18, h * 0.45, Rgba::rgb(90, 60, 45), 2.0);
            f.fill_circle(x + w * 0.76, y + h * 0.5, u * 0.25, Rgba::rgb(240, 210, 90));
            f.fill_rect(x + w * 0.15, y + h * 0.2, w * 0.25, h * 0.25, Rgba::rgb(170, 210, 240), 2.0);
            let (px, py) = (x + w * 0.45, y + h * 0.55);
            fill_poly(f, &[(px, py), (px + u * 1.6, py + u * 1.2), (px + u * 0.8, py + u * 1.3), (px + u * 0.3, py + u * 2.0)], white());
        }
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn add_items_get_their_pictures() {
        assert_eq!(pic_of("cube", "Cube", false), Pic::Cube);
        assert_eq!(pic_of("sphere", "Sphere", false), Pic::Sphere);
        assert_eq!(pic_of("mesh:Torus", "Torus", false), Pic::Torus);
        assert_eq!(pic_of("light:directional", "Directional Light", false), Pic::Sun);
        assert_eq!(pic_of("light:point", "Point Light", false), Pic::Bulb);
        assert_eq!(pic_of("light:spot", "Spot Light", false), Pic::Spot);
        assert_eq!(pic_of("camera", "Camera", false), Pic::Camera);
        assert_eq!(pic_of("2d:sprite", "Sprite", false), Pic::Sprite);
        assert_eq!(pic_of("empty", "Empty", false), Pic::Empty);
        assert_eq!(pic_of("plane", "Plane", false), Pic::Plane);
        assert_eq!(pic_of("Assets/Hero.okayprefab", "Hero", true), Pic::Person);
        assert_eq!(pic_of("player:controller", "Player Controller", false), Pic::Person);
        assert_eq!(pic_of("mesh:Whatever", "Whatever", false), Pic::Cube);
    }

    #[test]
    fn templates_get_their_previews() {
        assert_eq!(preview_of("3D Scene"), Preview::Scene3D);
        assert_eq!(preview_of("2D Scene"), Preview::Scene2D);
        assert_eq!(preview_of("Empty"), Preview::Empty);
        assert_eq!(preview_of("Platformer"), Preview::Platformer);
        assert_eq!(preview_of("2.5D Platformer"), Preview::Platformer);
        assert_eq!(preview_of("Top-Down Shooter"), Preview::TopDown);
        assert_eq!(preview_of("Vehicle (3D)"), Preview::Vehicle);
        assert_eq!(preview_of("Driving World (open-world cars)"), Preview::Vehicle);
        assert_eq!(preview_of("First and Third Person"), Preview::Person3D);
        assert_eq!(preview_of("Third Person Shooter"), Preview::Person3D);
        assert_eq!(preview_of("Sandbox"), Preview::Sandbox);
        assert_eq!(preview_of("Multiplayer"), Preview::Multiplayer);
        assert_eq!(preview_of("Main Menu"), Preview::Menu);
        assert_eq!(preview_of("Point & Click"), Preview::PointClick);
    }
}
