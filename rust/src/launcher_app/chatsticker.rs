//! The stickers of Messages, drawn by us: each is a short list of flat shapes (discs, rings, thick lines, rounded boxes and filled
//! outlines) on a square from 0 to 1, drawn at any size by the same OkayUI calls as the app's other icons. No pictures, no emoji
//! art from anywhere (rule 19a); the shapes and colours are our own, worked out from the plain geometry of each thing (a heart's
//! curve is the usual closed form x = 16 sin^3 t; a star is five points on two circles).

use super::chatkinds::Sticker;
use super::editor::glyph::fill_poly;
use crate::{Frame, Rgba};
use std::f32::consts::PI;

/// One flat shape on the unit square.
#[derive(Clone, Debug, PartialEq)]
pub enum Shape {
    Disc { x: f32, y: f32, r: f32, c: Rgba },
    Ring { x: f32, y: f32, r: f32, w: f32, c: Rgba },
    Seg { x0: f32, y0: f32, x1: f32, y1: f32, w: f32, c: Rgba },
    Block { x: f32, y: f32, w: f32, h: f32, r: f32, c: Rgba },
    Poly { pts: Vec<(f32, f32)>, c: Rgba },
}

const YELLOW: Rgba = Rgba::rgb(255, 205, 60);
const YELLOW_D: Rgba = Rgba::rgb(222, 150, 20);
const DARK: Rgba = Rgba::rgb(70, 45, 30);
const RED: Rgba = Rgba::rgb(235, 62, 75);
const PINK: Rgba = Rgba::rgb(255, 150, 175);
const ORANGE: Rgba = Rgba::rgb(255, 135, 30);
const BLUE: Rgba = Rgba::rgb(70, 140, 255);
const GREEN: Rgba = Rgba::rgb(52, 190, 100);
const WHITE: Rgba = Rgba::rgb(255, 255, 255);
const GOLD: Rgba = Rgba::rgb(255, 190, 30);

/// A heart centred on (cx, cy), `size` wide.
fn heart(cx: f32, cy: f32, size: f32, c: Rgba) -> Shape {
    let pts = (0..72)
        .map(|i| {
            let t = i as f32 / 72.0 * 2.0 * PI;
            let x = 16.0 * t.sin().powi(3);
            let y = 13.0 * t.cos() - 5.0 * (2.0 * t).cos() - 2.0 * (3.0 * t).cos() - (4.0 * t).cos();
            (cx + x / 17.0 * size * 0.5, cy - (y + 2.5) / 14.5 * size * 0.5)
        })
        .collect();
    Shape::Poly { pts, c }
}

/// A star with five points (outer radius `r`, inner `ri`), one point up.
fn star(cx: f32, cy: f32, r: f32, ri: f32, c: Rgba) -> Shape {
    let pts = (0..10)
        .map(|i| {
            let a = -PI / 2.0 + i as f32 * PI / 5.0;
            let rr = if i % 2 == 0 { r } else { ri };
            (cx + rr * a.cos(), cy + rr * a.sin())
        })
        .collect();
    Shape::Poly { pts, c }
}

/// An arc of a circle drawn as short thick lines (angles in radians, 0 to the right, positive going down the page).
fn arc(cx: f32, cy: f32, r: f32, a0: f32, a1: f32, w: f32, c: Rgba) -> Vec<Shape> {
    let steps = 10;
    (0..steps)
        .map(|i| {
            let (s, e) = (a0 + (a1 - a0) * i as f32 / steps as f32, a0 + (a1 - a0) * (i + 1) as f32 / steps as f32);
            Shape::Seg { x0: cx + r * s.cos(), y0: cy + r * s.sin(), x1: cx + r * e.cos(), y1: cy + r * e.sin(), w, c }
        })
        .collect()
}

fn seg(x0: f32, y0: f32, x1: f32, y1: f32, w: f32, c: Rgba) -> Shape {
    Shape::Seg { x0, y0, x1, y1, w, c }
}
fn disc(x: f32, y: f32, r: f32, c: Rgba) -> Shape {
    Shape::Disc { x, y, r, c }
}
fn block(x: f32, y: f32, w: f32, h: f32, r: f32, c: Rgba) -> Shape {
    Shape::Block { x, y, w, h, r, c }
}

/// A yellow round face to draw eyes and a mouth on.
fn face() -> Vec<Shape> {
    vec![disc(0.5, 0.5, 0.45, YELLOW), Shape::Ring { x: 0.5, y: 0.5, r: 0.44, w: 0.025, c: YELLOW_D }]
}

/// The shapes of a sticker, back to front.
pub fn shapes(s: Sticker) -> Vec<Shape> {
    match s {
        Sticker::Heart => vec![heart(0.5, 0.52, 0.86, RED), disc(0.31, 0.33, 0.05, PINK), seg(0.26, 0.42, 0.28, 0.46, 0.04, PINK)],
        Sticker::Star => vec![star(0.5, 0.54, 0.46, 0.2, GOLD), disc(0.5, 0.55, 0.05, YELLOW)],
        Sticker::Check => {
            vec![disc(0.5, 0.5, 0.45, GREEN), seg(0.28, 0.52, 0.44, 0.68, 0.09, WHITE), seg(0.44, 0.68, 0.73, 0.34, 0.09, WHITE)]
        }
        Sticker::Question => {
            let mut v = vec![disc(0.5, 0.5, 0.45, BLUE)];
            v.extend(arc(0.5, 0.38, 0.13, PI, 2.5 * PI, 0.07, WHITE));
            v.push(seg(0.5, 0.51, 0.5, 0.6, 0.07, WHITE));
            v.push(disc(0.5, 0.73, 0.05, WHITE));
            v
        }
        Sticker::Laugh => {
            let mut v = face();
            // closed eyes, ">" and "<"
            for (x, d) in [(0.28, 1.0f32), (0.72, -1.0)] {
                v.push(seg(x, 0.36, x + d * 0.12, 0.44, 0.04, DARK));
                v.push(seg(x + d * 0.12, 0.44, x, 0.52, 0.04, DARK));
            }
            // a wide open mouth with a tongue, and tears of joy
            let mouth: Vec<(f32, f32)> = (0..=16).map(|i| (0.5 + 0.24 * (PI * i as f32 / 16.0).cos(), 0.6 + 0.2 * (PI * i as f32 / 16.0).sin())).collect();
            v.push(Shape::Poly { pts: mouth, c: DARK });
            v.push(disc(0.5, 0.76, 0.07, RED));
            v.push(disc(0.17, 0.5, 0.04, BLUE));
            v.push(disc(0.83, 0.5, 0.04, BLUE));
            v
        }
        Sticker::Sad => {
            let mut v = face();
            v.push(disc(0.36, 0.42, 0.045, DARK));
            v.push(disc(0.64, 0.42, 0.045, DARK));
            v.push(seg(0.26, 0.31, 0.42, 0.34, 0.03, DARK));
            v.push(seg(0.74, 0.31, 0.58, 0.34, 0.03, DARK));
            v.extend(arc(0.5, 0.84, 0.17, PI + 0.45, 2.0 * PI - 0.45, 0.04, DARK));
            v.push(disc(0.3, 0.56, 0.04, BLUE));
            v
        }
        Sticker::Cool => {
            let mut v = face();
            v.push(block(0.17, 0.35, 0.29, 0.17, 0.06, DARK));
            v.push(block(0.54, 0.35, 0.29, 0.17, 0.06, DARK));
            v.push(seg(0.46, 0.41, 0.54, 0.41, 0.035, DARK));
            v.push(seg(0.2, 0.39, 0.28, 0.39, 0.025, Rgba::rgb(150, 150, 170)));
            v.push(seg(0.57, 0.39, 0.65, 0.39, 0.025, Rgba::rgb(150, 150, 170)));
            v.extend(arc(0.5, 0.52, 0.22, 0.5, PI - 0.5, 0.04, DARK));
            v
        }
        Sticker::Wow => {
            let mut v = face();
            for x in [0.35, 0.65] {
                v.push(disc(x, 0.42, 0.075, WHITE));
                v.push(disc(x, 0.43, 0.04, DARK));
            }
            v.push(seg(0.24, 0.27, 0.42, 0.3, 0.03, DARK));
            v.push(seg(0.76, 0.27, 0.58, 0.3, 0.03, DARK));
            v.push(disc(0.5, 0.7, 0.08, DARK));
            v
        }
        Sticker::Sleepy => {
            let mut v = face();
            v.extend(arc(0.35, 0.46, 0.07, 0.15, PI - 0.15, 0.035, DARK));
            v.extend(arc(0.65, 0.46, 0.07, 0.15, PI - 0.15, 0.035, DARK));
            v.push(seg(0.44, 0.7, 0.56, 0.7, 0.035, DARK));
            // the Zs
            for (x, y, s) in [(0.72, 0.1, 0.12f32), (0.84, 0.02, 0.08)] {
                v.push(seg(x, y, x + s, y, 0.025, BLUE));
                v.push(seg(x + s, y, x, y + s, 0.025, BLUE));
                v.push(seg(x, y + s, x + s, y + s, 0.025, BLUE));
            }
            v
        }
        Sticker::Love => {
            let mut v = face();
            v.push(heart(0.34, 0.42, 0.2, RED));
            v.push(heart(0.66, 0.42, 0.2, RED));
            v.extend(arc(0.5, 0.52, 0.22, 0.5, PI - 0.5, 0.04, DARK));
            v
        }
        Sticker::ThumbsUp => vec![
            block(0.08, 0.46, 0.15, 0.4, 0.03, BLUE),
            block(0.27, 0.19, 0.17, 0.4, 0.08, YELLOW),
            block(0.25, 0.44, 0.58, 0.42, 0.08, YELLOW),
            seg(0.42, 0.57, 0.76, 0.57, 0.025, YELLOW_D),
            seg(0.42, 0.67, 0.74, 0.67, 0.025, YELLOW_D),
            seg(0.42, 0.77, 0.7, 0.77, 0.025, YELLOW_D),
        ],
        Sticker::Wave => {
            let mut v = vec![block(0.3, 0.44, 0.4, 0.4, 0.09, YELLOW), block(0.17, 0.5, 0.19, 0.11, 0.055, YELLOW)];
            for (x, top) in [(0.31, 0.2), (0.42, 0.12), (0.53, 0.14), (0.64, 0.22)] {
                v.push(block(x, top, 0.095, 0.5 - top, 0.047, YELLOW));
            }
            v.push(block(0.3, 0.82, 0.4, 0.06, 0.03, BLUE));
            v.extend(arc(0.5, 0.5, 0.46, -0.6, -0.15, 0.03, BLUE));
            v.extend(arc(0.5, 0.5, 0.46, PI + 0.15, PI + 0.6, 0.03, BLUE));
            v
        }
        Sticker::Fire => {
            let outer = vec![
                (0.5, 0.04),
                (0.6, 0.22),
                (0.76, 0.4),
                (0.83, 0.6),
                (0.75, 0.82),
                (0.5, 0.95),
                (0.25, 0.82),
                (0.17, 0.6),
                (0.24, 0.42),
                (0.36, 0.3),
                (0.4, 0.42),
            ];
            let inner: Vec<(f32, f32)> = outer.iter().map(|&(x, y)| (0.5 + (x - 0.5) * 0.55, 0.9 + (y - 0.9) * 0.55)).collect();
            vec![Shape::Poly { pts: outer, c: ORANGE }, Shape::Poly { pts: inner, c: YELLOW }]
        }
        Sticker::Party => vec![
            Shape::Poly { pts: vec![(0.1, 0.9), (0.3, 0.38), (0.62, 0.7)], c: ORANGE },
            seg(0.19, 0.64, 0.4, 0.78, 0.03, YELLOW),
            seg(0.25, 0.5, 0.5, 0.68, 0.03, YELLOW),
            Shape::Ring { x: 0.46, y: 0.54, r: 0.19, w: 0.025, c: ORANGE },
            disc(0.64, 0.2, 0.045, PINK),
            disc(0.84, 0.4, 0.04, BLUE),
            disc(0.9, 0.66, 0.04, YELLOW),
            seg(0.46, 0.1, 0.52, 0.2, 0.035, RED),
            seg(0.74, 0.12, 0.84, 0.16, 0.035, GREEN),
            seg(0.78, 0.58, 0.82, 0.68, 0.035, PINK),
            star(0.7, 0.4, 0.07, 0.03, GOLD),
        ],
    }
}

/// The smallest and biggest x and y a shape touches (to check the drawing stays on its square).
pub fn extent(shapes: &[Shape]) -> (f32, f32, f32, f32) {
    let mut e = (f32::MAX, f32::MAX, f32::MIN, f32::MIN);
    let mut add = |x0: f32, y0: f32, x1: f32, y1: f32| {
        e = (e.0.min(x0), e.1.min(y0), e.2.max(x1), e.3.max(y1));
    };
    for s in shapes {
        match s {
            Shape::Disc { x, y, r, .. } => add(x - r, y - r, x + r, y + r),
            Shape::Ring { x, y, r, w, .. } => add(x - r - w, y - r - w, x + r + w, y + r + w),
            Shape::Seg { x0, y0, x1, y1, w, .. } => add(x0.min(*x1) - w / 2.0, y0.min(*y1) - w / 2.0, x0.max(*x1) + w / 2.0, y0.max(*y1) + w / 2.0),
            Shape::Block { x, y, w, h, .. } => add(*x, *y, x + w, y + h),
            Shape::Poly { pts, .. } => {
                for p in pts {
                    add(p.0, p.1, p.0, p.1);
                }
            }
        }
    }
    e
}

/// Draw sticker `s` over the square whose top left is (x, y), `size` wide.
pub fn draw(f: &mut Frame, s: Sticker, x: f32, y: f32, size: f32) {
    for sh in shapes(s) {
        match sh {
            Shape::Disc { x: cx, y: cy, r, c } => f.fill_circle(x + cx * size, y + cy * size, r * size, c),
            Shape::Ring { x: cx, y: cy, r, w, c } => f.stroke_circle(x + cx * size, y + cy * size, r * size, c, (w * size).max(1.0)),
            Shape::Seg { x0, y0, x1, y1, w, c } => {
                let t = (w * size).max(1.0);
                f.line(x + x0 * size, y + y0 * size, x + x1 * size, y + y1 * size, c, t);
                if t > 3.0 {
                    f.fill_circle(x + x0 * size, y + y0 * size, t * 0.5, c);
                    f.fill_circle(x + x1 * size, y + y1 * size, t * 0.5, c);
                }
            }
            Shape::Block { x: bx, y: by, w, h, r, c } => f.fill_rect(x + bx * size, y + by * size, w * size, h * size, c, r * size),
            Shape::Poly { pts, c } => {
                // the filled outline is the editor's own (editor/glyph.rs fill_poly: thin rows), one copy for the app
                let screen: Vec<(f32, f32)> = pts.iter().map(|p| (x + p.0 * size, y + p.1 * size)).collect();
                fill_poly(f, &screen, c);
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_heart_is_even_and_a_star_has_ten_corners() {
        let Shape::Poly { pts, .. } = heart(0.5, 0.5, 0.8, RED) else { panic!() };
        // symmetric about x = 0.5: every point has its mirror at the same height
        for p in &pts {
            assert!(pts.iter().any(|q| (q.1 - p.1).abs() < 1e-4 && (q.0 - (1.0 - p.0)).abs() < 1e-4), "{:?}", p);
        }
        let top = pts.iter().map(|p| p.1).fold(f32::MAX, f32::min);
        let bottom = pts.iter().map(|p| p.1).fold(f32::MIN, f32::max);
        let width_at = |y: f32| pts.iter().filter(|p| (p.1 - y).abs() < 0.04).map(|p| p.0).fold((f32::MAX, f32::MIN), |(l, h), x| (l.min(x), h.max(x)));
        let (l1, h1) = width_at(top + (bottom - top) * 0.25);
        let (l2, h2) = width_at(bottom - 0.02);
        assert!(h1 - l1 > h2 - l2); // broad over the lobes, narrow at the point
        let Shape::Poly { pts, .. } = star(0.5, 0.5, 0.4, 0.17, GOLD) else { panic!() };
        assert_eq!(pts.len(), 10);
        assert!(pts[0].1 < pts[1].1 && (pts[0].0 - 0.5).abs() < 1e-4); // one point up
    }

    #[test]
    fn every_sticker_has_shapes_stays_on_its_square_and_looks_different() {
        let mut seen: Vec<Vec<Shape>> = Vec::new();
        for s in Sticker::ALL {
            let sh = shapes(s);
            assert!(sh.len() >= 2, "{} is too plain", s.key());
            let (x0, y0, x1, y1) = extent(&sh);
            assert!(x0 >= -0.02 && y0 >= -0.02 && x1 <= 1.02 && y1 <= 1.02, "{} leaves its square: {:?}", s.key(), (x0, y0, x1, y1));
            assert!(x1 - x0 > 0.5 && y1 - y0 > 0.5, "{} is too small", s.key());
            assert!(!seen.contains(&sh), "{} repeats another sticker", s.key());
            seen.push(sh);
        }
    }

    #[test]
    fn an_arc_runs_from_its_start_to_its_end() {
        let a = arc(0.5, 0.5, 0.2, 0.0, PI, 0.03, DARK);
        let Shape::Seg { x0, y0, .. } = a[0] else { panic!() };
        let Shape::Seg { x1, y1, .. } = a[a.len() - 1] else { panic!() };
        assert!((x0 - 0.7).abs() < 1e-4 && (y0 - 0.5).abs() < 1e-4);
        assert!((x1 - 0.3).abs() < 1e-3 && (y1 - 0.5).abs() < 1e-3);
    }
}
