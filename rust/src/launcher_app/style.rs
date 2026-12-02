//! The app's design system in one place: the colour tokens (taken every frame from the person's design, the same colours the
//! launcher and the editor draw with, plus a few worked out from them), the spacing scale, the corner radii, the type scale and
//! the motion curves. Every widget in [`super::kit`] draws from these; no page picks its own sizes or colours. Pure apart from
//! [`Look::of`], so the rules are tested as is. Our own values, written from general published design practice (a 4-point
//! spacing grid, a type scale with clear steps, 44-point touch targets).

use crate::{DesignColor, Frame, Rgba};

/// The spacing scale (points). Everything is laid out in these steps.
pub mod space {
    pub const XS: f32 = 4.0;
    pub const S: f32 = 8.0;
    pub const M: f32 = 12.0;
    pub const L: f32 = 16.0;
    pub const XL: f32 = 24.0;
    pub const XXL: f32 = 32.0;
}

/// Corner radii (points).
pub mod radius {
    pub const SMALL: f32 = 8.0;
    pub const MEDIUM: f32 = 12.0;
    pub const LARGE: f32 = 18.0;
    pub const PILL: f32 = 999.0;
}

/// The type scale (points): five steps far enough apart that a title, a section and body text never look alike.
pub mod text {
    pub const LARGE_TITLE: f32 = 32.0;
    pub const TITLE: f32 = 22.0;
    pub const HEADLINE: f32 = 17.0;
    pub const BODY: f32 = 15.0;
    pub const CAPTION: f32 = 12.5;
}

/// The smallest touch target (points), and the height of a button and a list row.
pub const TOUCH: f32 = 44.0;
pub const BUTTON_H: f32 = 48.0;
pub const ROW_H: f32 = 56.0;

/// The colours of one frame.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Look {
    /// Behind everything.
    pub page: Rgba,
    /// Cards and grouped rows (a step up from the page, so they read as surfaces).
    pub card: Rgba,
    /// A card while it is pressed.
    pub card_pressed: Rgba,
    /// Sheets and the tab bar (one more step up).
    pub elevated: Rgba,
    /// Hairlines between rows and around cards.
    pub line: Rgba,
    pub text: Rgba,
    /// Secondary text.
    pub dim: Rgba,
    /// Hints, captions on covers, the least important text.
    pub faint: Rgba,
    pub accent: Rgba,
    pub accent_pressed: Rgba,
    /// The accent as words (links, "See all", the chosen tab, a tonal button's label): the accent drawn toward the ink just far
    /// enough to read at 4.5:1 on every surface and on its own tint. `accent` itself is for fills (with `on_accent` on top).
    pub accent_text: Rgba,
    /// [`Look::accent_text`] while it is pressed (a step toward the ink: it keeps reading).
    pub accent_text_held: Rgba,
    /// The accent, see-through: tonal buttons, selected rows, badges.
    pub tonal: Rgba,
    pub on_accent: Rgba,
    pub success: Rgba,
    pub warning: Rgba,
    pub danger: Rgba,
    /// A blue for information (settings icons).
    pub info: Rgba,
    /// The soft fill of a secondary button and a skeleton placeholder.
    pub fill: Rgba,
    pub fill_pressed: Rgba,
    /// The dim over the page behind a sheet.
    pub scrim: Rgba,
}

impl Look {
    /// The tokens from the design's colours (the ink is light on a dark design and dark on a light one, so every step works
    /// both ways).
    pub fn from_design(c: impl Fn(DesignColor) -> Rgba) -> Look {
        let page = c(DesignColor::Page);
        let ink = c(DesignColor::Ink);
        let on_accent = c(DesignColor::OnAccent);
        // on a dark design a surface is the page stepped toward the ink; on a light one cards and sheets are the design's raised
        // (white) surface over a slightly grey page, as phone apps draw them, instead of a muddy grey step
        let raised = c(DesignColor::Surface);
        let (card, card_pressed, elevated) = if luminance(page) > 0.5 && luminance(raised) > luminance(page) {
            (raised, page.mix(ink, 0.07), raised)
        } else {
            (page.mix(ink, 0.07), page.mix(ink, 0.12), page.mix(ink, 0.095))
        };
        let surfaces = [page, card, card_pressed, elevated];
        // words and marks are drawn toward the ink until they read on every surface (WCAG AA, 4.5:1); a design whose colours
        // already do keeps them as they are
        let text = legible(c(DesignColor::Text), ink, &surfaces, false);
        let dim = legible(c(DesignColor::TextDim), ink, &surfaces, false);
        let faint = legible(c(DesignColor::TextFaint), ink, &surfaces, false);
        let warm = |d: DesignColor| legible(c(d), ink, &surfaces, false);
        // the fill accent keeps the design's hue, moved just far enough away from the label's colour that the label reads on it
        // (4.5:1, held down too)
        let design_accent = c(DesignColor::Accent);
        let away = if luminance(on_accent) > 0.5 { Rgba::rgb(0, 0, 0) } else { Rgba::rgb(255, 255, 255) };
        let black = Rgba::rgb(0, 0, 0);
        let accent = (0..=40)
            .map(|i| design_accent.mix(away, i as f32 / 40.0))
            .find(|a| contrast(on_accent, *a) >= 4.5 && contrast(on_accent, a.mix(black, 0.18)) >= 4.5)
            .unwrap_or(away);
        let accent_text = legible_tinted(design_accent, ink, &surfaces, 0.18);
        Look {
            page,
            card,
            card_pressed,
            elevated,
            line: ink.alpha(0.1),
            text,
            dim,
            faint,
            accent,
            accent_pressed: accent.mix(black, 0.18),
            accent_text,
            accent_text_held: accent_text.mix(ink, 0.3),
            tonal: accent.alpha(0.18),
            on_accent,
            success: warm(DesignColor::Success),
            warning: warm(DesignColor::Warning),
            danger: warm(DesignColor::Danger),
            info: legible(Rgba::rgb(64, 150, 255), ink, &surfaces, false),
            fill: ink.alpha(0.08),
            fill_pressed: ink.alpha(0.14),
            scrim: Rgba::rgba(0, 0, 0, 140),
        }
    }
    /// The colour `c` as words on its own see-through wash (a badge, a pill): `c` drawn toward the text colour until it reads at
    /// 4.5:1 on the wash over the page, a card and a sheet.
    pub fn tint_text(&self, c: Rgba) -> Rgba {
        legible_tinted(c, self.text, &[self.page, self.card, self.elevated], 0.2)
    }
    pub fn of(f: &Frame) -> Look {
        Look::from_design(|c| f.color(c))
    }
}

// ---- the design rules ------------------------------------------------------------------------------------------------------

/// `c` laid over the opaque colour `bg` (alpha blending).
pub fn over(c: Rgba, bg: Rgba) -> Rgba {
    let (r, g, b, a) = c.parts();
    let (br, bgn, bb, _) = bg.parts();
    let t = a as f32 / 255.0;
    let m = |x: u8, y: u8| (y as f32 + (x as f32 - y as f32) * t).round() as u8;
    Rgba::rgb(m(r, br), m(g, bgn), m(b, bb))
}

/// The relative luminance of a colour (WCAG 2.x, sRGB).
pub fn luminance(c: Rgba) -> f32 {
    let (r, g, b, _) = c.parts();
    let lin = |v: u8| {
        let v = v as f32 / 255.0;
        if v <= 0.04045 {
            v / 12.92
        } else {
            ((v + 0.055) / 1.055).powf(2.4)
        }
    };
    0.2126 * lin(r) + 0.7152 * lin(g) + 0.0722 * lin(b)
}

/// The contrast ratio of `fg` on `bg` (1 to 21; WCAG: 4.5 for body text, 3 for large text and marks). A see-through `fg` is
/// judged over `bg`.
pub fn contrast(fg: Rgba, bg: Rgba) -> f32 {
    let (a, b) = (luminance(over(fg, bg)), luminance(bg));
    (a.max(b) + 0.05) / (a.min(b) + 0.05)
}

/// `fg`, drawn toward `ink` just far enough to reach `min` contrast on `bg` (unchanged when it already does).
pub fn readable(fg: Rgba, ink: Rgba, bg: Rgba, min: f32) -> Rgba {
    if contrast(fg, bg) >= min {
        return fg;
    }
    for i in 1..=40 {
        let c = fg.mix(ink, i as f32 / 40.0);
        if contrast(c, bg) >= min {
            return c;
        }
    }
    ink
}

/// `fg` drawn toward `ink` until it reads (4.5:1) on every one of `surfaces`; `tinted`: and on each surface washed 20% with `fg`
/// itself (a badge, a note).
pub fn legible(fg: Rgba, ink: Rgba, surfaces: &[Rgba], tinted: bool) -> Rgba {
    legible_tinted(fg, ink, surfaces, if tinted { 0.2 } else { 0.0 })
}

/// [`legible`] with the wash's strength given (0: none).
pub fn legible_tinted(fg: Rgba, ink: Rgba, surfaces: &[Rgba], wash: f32) -> Rgba {
    let ok = |c: Rgba| surfaces.iter().all(|s| contrast(c, *s) >= 4.5 && (wash <= 0.0 || contrast(c, s.mix(c, wash)) >= 4.5));
    (0..=40).map(|i| fg.mix(ink, i as f32 / 40.0)).find(|c| ok(*c)).unwrap_or(ink)
}

/// White (the usual look) while it reads on the colour `bg` at 3:1, else near-black (an avatar's initials, an icon on a coloured tile).
pub fn on_color(bg: Rgba) -> Rgba {
    let (white, dark) = (Rgba::rgb(255, 255, 255), Rgba::rgb(24, 24, 28));
    if contrast(white, bg) >= 3.0 || contrast(white, bg) >= contrast(dark, bg) {
        white
    } else {
        dark
    }
}

/// The size of a hit area for a mark `size` points big: at least [`TOUCH`].
pub fn min_hit(size: f32) -> f32 {
    size.max(TOUCH)
}

/// (start, length) of a hit area centred on `c` for a mark `size` big: at least [`TOUCH`] long, the mark staying in its middle.
pub fn centred_hit(c: f32, size: f32) -> (f32, f32) {
    let len = min_hit(size);
    (c - len * 0.5, len)
}

/// The first `max` lines of `s` wrapped to `width`; when there is more, the last line ends in an ellipsis and still fits.
pub fn fit_lines(s: &str, width: f32, max: usize, measure: impl Fn(&str) -> f32 + Copy) -> Vec<String> {
    let mut lines = wrap(s, width, measure);
    if max > 0 && lines.len() > max {
        lines.truncate(max);
        let last = lines[max - 1].clone();
        lines[max - 1] = fit(&format!("{}\u{2026}", last), width, measure);
    }
    lines
}

// ---- motion ----------------------------------------------------------------------------------------------------------------

/// How things move, in one place (seconds unless said). Motions the app starts ease out (fast, then settling); anything a
/// finger lets go of springs ([`super::motion::Spring`], critically damped: it never bounces back and forth); nothing moves at
/// an even speed. With Reduce motion on (the person's appearance) slides become short fades and the rest happens at once.
pub mod motion {
    /// A page pushed in from the right, or popped back out.
    pub const PUSH: f64 = 0.32;
    /// Another section: a quick fade, no slide.
    pub const TAB: f64 = 0.15;
    pub const SHEET: f64 = 0.30;
    pub const TOAST: f64 = 2.6;
    /// What a slide becomes with Reduce motion on.
    pub const FADE: f64 = 0.15;
    /// How quick the springs are (per second): about 0.4 s to come to rest.
    pub const SPRING: f32 = 22.0;
    /// How far ahead a let-go drag is projected (seconds of its speed) to decide whether it finishes or springs back.
    pub const PROJECT: f32 = 0.15;
    /// How long a scroll to the top takes (a tab tapped again, the top of the screen tapped).
    pub const TO_TOP: f64 = 0.35;
    /// Content fading in over its placeholders when it arrives.
    pub const ARRIVE: f64 = 0.22;
}

/// Fast at first, settling gently (cubic).
pub fn ease_out(t: f32) -> f32 {
    let t = t.clamp(0.0, 1.0);
    1.0 - (1.0 - t).powi(3)
}

/// 0..1 of the way through a motion of `length` seconds that started at `start`.
pub fn progress(now: f64, start: f64, length: f64) -> f32 {
    if length <= 0.0 {
        return 1.0;
    }
    (((now - start) / length) as f32).clamp(0.0, 1.0)
}

// ---- small rules the pages share -------------------------------------------------------------------------------------------

/// What a release note is, for its coloured badge.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum NewsKind {
    New,
    Improved,
    Fixed,
}

impl NewsKind {
    /// From the note's own words: "Fixed ..." / "Fix ..." is a fix, "Improved", "Better", "Faster", "Updated" an improvement,
    /// anything else something new.
    pub fn of(title: &str) -> NewsKind {
        let t = title.trim_start().to_ascii_lowercase();
        let starts = |w: &[&str]| w.iter().any(|p| t.starts_with(p));
        if starts(&["fixed", "fix ", "fixes", "bug fix"]) {
            NewsKind::Fixed
        } else if starts(&["improved", "improve", "better", "faster", "updated", "smoother", "quicker"]) {
            NewsKind::Improved
        } else {
            NewsKind::New
        }
    }
    /// The note without a leading "New:", "Improved:" or "Fixed:" (its badge says it).
    pub fn strip(title: &str) -> &str {
        let t = title.trim_start();
        for p in ["New:", "Improved:", "Fixed:", "Fix:"] {
            if t.len() >= p.len() && t[..p.len()].eq_ignore_ascii_case(p) {
                return t[p.len()..].trim_start();
            }
        }
        t
    }
    pub fn label(self) -> &'static str {
        match self {
            NewsKind::New => "New",
            NewsKind::Improved => "Improved",
            NewsKind::Fixed => "Fixed",
        }
    }
    pub fn color(self, l: &Look) -> Rgba {
        match self {
            NewsKind::New => l.accent,
            NewsKind::Improved => l.info,
            NewsKind::Fixed => l.success,
        }
    }
}

/// Up to two capital letters for an avatar: "Maya Okafor" -> "MO", "maya" -> "M", "" -> "?".
pub fn initials(name: &str) -> String {
    let mut out = String::new();
    for w in name.split_whitespace().take(2) {
        if let Some(c) = w.chars().find(|c| c.is_alphanumeric()) {
            out.extend(c.to_uppercase());
        }
    }
    if out.is_empty() {
        "?".into()
    } else {
        out
    }
}

/// A steady colour for a name (the same person always gets the same avatar colour): one of eight hues.
pub fn avatar_color(name: &str) -> Rgba {
    AVATAR_HUES[(avatar_hash(name) % 8) as usize]
}

fn avatar_hash(name: &str) -> u32 {
    // a small sum over the letters (the same name always lands on the same hue; nothing else depends on it)
    name.to_lowercase().bytes().fold(7u32, |h, b| h.wrapping_mul(31).wrapping_add(b as u32))
}

/// The eight avatar colours.
pub const AVATAR_HUES: [Rgba; 8] = [
        Rgba::rgb(110, 96, 240),
        Rgba::rgb(64, 150, 255),
        Rgba::rgb(46, 178, 140),
        Rgba::rgb(232, 120, 72),
        Rgba::rgb(214, 86, 140),
        Rgba::rgb(150, 110, 230),
        Rgba::rgb(70, 160, 190),
        Rgba::rgb(200, 150, 50),
];

/// "just now", "5 min ago", "3 h ago", "yesterday", "4 days ago", "3 weeks ago", "5 months ago", "2 years ago".
pub fn ago(seconds: i64) -> String {
    let s = seconds.max(0);
    let plural = |n: i64, one: &str, many: &str| format!("{} {} ago", n, if n == 1 { one } else { many });
    match s {
        0..=59 => "just now".into(),
        60..=3599 => format!("{} min ago", s / 60),
        3600..=86399 => format!("{} h ago", s / 3600),
        86400..=172799 => "yesterday".into(),
        172800..=1209599 => plural(s / 86400, "day", "days"),
        1209600..=5183999 => plural(s / 604800, "week", "weeks"),
        5184000..=31535999 => plural(s / 2592000, "month", "months"),
        _ => plural(s / 31536000, "year", "years"),
    }
}

/// `text` broken into lines no wider than `width`, at spaces; a word wider than the line (a long path) is broken between its
/// characters. `measure` gives a string's width. Kept line breaks start new lines.
pub fn wrap(text: &str, width: f32, measure: impl Fn(&str) -> f32) -> Vec<String> {
    let mut lines = Vec::new();
    for para in text.split('\n') {
        let mut line = String::new();
        for word in para.split(' ').filter(|w| !w.is_empty()) {
            let tried = if line.is_empty() { word.to_string() } else { format!("{} {}", line, word) };
            if measure(&tried) <= width {
                line = tried;
                continue;
            }
            if !line.is_empty() {
                lines.push(std::mem::take(&mut line));
            }
            // the word alone: broken between characters while it is too wide
            for ch in word.chars() {
                line.push(ch);
                if line.chars().count() > 1 && measure(&line) > width {
                    line.pop();
                    lines.push(std::mem::take(&mut line));
                    line.push(ch);
                }
            }
        }
        lines.push(line);
    }
    lines
}

/// `s` cut to fit `width` with an ellipsis at the end (whole characters).
pub fn fit(s: &str, width: f32, measure: impl Fn(&str) -> f32) -> String {
    if measure(s) <= width {
        return s.to_string();
    }
    let chars: Vec<char> = s.chars().collect();
    let mut n = chars.len();
    while n > 0 {
        n -= 1;
        let t: String = chars[..n].iter().collect::<String>().trim_end().to_string() + "\u{2026}";
        if measure(&t) <= width {
            return t;
        }
    }
    "\u{2026}".into()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn tokens_step_up_from_the_page() {
        let l = Look::from_design(|c| match c {
            DesignColor::Page => Rgba::rgb(23, 23, 26),
            DesignColor::Ink => Rgba::rgb(255, 255, 255),
            DesignColor::Accent => Rgba::rgb(110, 96, 240),
            _ => Rgba::rgb(1, 2, 3),
        });
        let lum = |c: Rgba| {
            let (r, g, b, _) = c.parts();
            r as u32 + g as u32 + b as u32
        };
        assert!(lum(l.card) > lum(l.page));
        assert!(lum(l.elevated) > lum(l.card));
        assert!(lum(l.card_pressed) > lum(l.card));
        assert!(lum(l.accent_pressed) < lum(l.accent));
        assert_eq!(l.tonal.parts().3, 46);
    }

    #[test]
    fn motion_curves() {
        assert_eq!(ease_out(0.0), 0.0);
        assert_eq!(ease_out(1.0), 1.0);
        assert_eq!(ease_out(2.0), 1.0);
        assert!(ease_out(0.5) > 0.5); // fast at first
        assert_eq!(progress(10.0, 10.0, 0.3), 0.0);
        assert_eq!(progress(10.3, 10.0, 0.3), 1.0);
        assert!((progress(10.15, 10.0, 0.3) - 0.5).abs() < 1e-4);
        assert_eq!(progress(5.0, 10.0, 0.0), 1.0);
    }

    #[test]
    fn news_badges() {
        assert_eq!(NewsKind::of("Fixed the crash when saving"), NewsKind::Fixed);
        assert_eq!(NewsKind::of("Improved start-up time"), NewsKind::Improved);
        assert_eq!(NewsKind::of("Faster scene loading"), NewsKind::Improved);
        assert_eq!(NewsKind::of("The app on phones"), NewsKind::New);
        assert_eq!(NewsKind::of("Fixer tool"), NewsKind::New); // a word that only starts like "fix"
        assert_eq!(NewsKind::Fixed.label(), "Fixed");
        assert_eq!(NewsKind::of("Fixed: the red run"), NewsKind::Fixed);
        assert_eq!(NewsKind::strip("Improved: one card per version"), "one card per version");
        assert_eq!(NewsKind::strip("New: OkayConsole"), "OkayConsole");
        assert_eq!(NewsKind::strip("A plain note"), "A plain note");
    }

    #[test]
    fn avatars() {
        assert_eq!(initials("Maya Okafor"), "MO");
        assert_eq!(initials("maya"), "M");
        assert_eq!(initials("  "), "?");
        assert_eq!(initials("élan vital extra"), "ÉV");
        assert_eq!(avatar_color("Maya"), avatar_color("maya"));
    }

    #[test]
    fn times_ago() {
        assert_eq!(ago(-5), "just now");
        assert_eq!(ago(120), "2 min ago");
        assert_eq!(ago(7200), "2 h ago");
        assert_eq!(ago(90000), "yesterday");
        assert_eq!(ago(3 * 86400), "3 days ago");
        assert_eq!(ago(15 * 86400), "2 weeks ago");
        assert_eq!(ago(100 * 86400), "3 months ago");
        assert_eq!(ago(400 * 86400), "1 year ago");
    }

    #[test]
    fn wrapping_and_fitting() {
        let m = |s: &str| s.chars().count() as f32;
        assert_eq!(wrap("one two three four", 9.0, m), ["one two", "three", "four"]);
        assert_eq!(wrap("a\nb c", 10.0, m), ["a", "b c"]);
        assert_eq!(wrap("enormousword x", 4.0, m), ["enor", "mous", "word", "x"]);
        assert_eq!(wrap("ab /long/path", 6.0, m), ["ab", "/long/", "path"]);
        assert_eq!(wrap("", 4.0, m), [""]);
        assert_eq!(fit("short", 10.0, m), "short");
        assert_eq!(fit("a long title", 6.0, m), "a lon\u{2026}");
    }

    // ---- the design rules (WCAG contrast, touch targets, text that fits) ----------------------------------------------------

    /// The engine's designs (okayui/src/OkayUI_Design.cpp), one entry per palette the person can pick:
    /// page, ink, text, dim, faint, accent, on_accent, success, warning, danger.
    type Pal = (&'static str, [(u8, u8, u8); 10]);
    const PALETTES: [Pal; 7] = [
        ("graphite dark", [(23, 23, 26), (255, 255, 255), (237, 237, 241), (163, 164, 173), (118, 119, 128), (110, 96, 240), (255, 255, 255), (74, 201, 132), (240, 184, 72), (244, 104, 104)]),
        ("graphite light", [(248, 248, 250), (0, 0, 0), (22, 22, 26), (86, 88, 98), (130, 132, 142), (92, 76, 228), (255, 255, 255), (14, 106, 56), (128, 80, 0), (178, 30, 40)]),
        ("slate dark", [(30, 33, 41), (255, 255, 255), (230, 235, 245), (153, 163, 184), (118, 127, 148), (66, 150, 250), (255, 255, 255), (107, 209, 143), (245, 199, 87), (250, 133, 133)]),
        ("slate light", [(244, 245, 248), (13, 20, 36), (22, 27, 37), (84, 93, 110), (120, 128, 144), (40, 110, 220), (255, 255, 255), (18, 107, 54), (133, 87, 0), (184, 33, 41)]),
        ("midnight", [(9, 8, 15), (219, 214, 255), (245, 244, 255), (168, 166, 201), (118, 116, 150), (140, 100, 255), (255, 255, 255), (102, 224, 153), (255, 204, 92), (255, 133, 148)]),
        ("high contrast dark", [(0, 0, 0), (255, 255, 255), (255, 255, 255), (224, 224, 224), (196, 196, 196), (255, 214, 0), (0, 0, 0), (96, 255, 150), (255, 200, 0), (255, 120, 120)]),
        ("high contrast light", [(255, 255, 255), (0, 0, 0), (0, 0, 0), (36, 36, 36), (66, 66, 66), (0, 64, 192), (255, 255, 255), (0, 100, 30), (110, 70, 0), (170, 0, 0)]),
    ];

    fn looks() -> Vec<(&'static str, Look)> {
        PALETTES
            .iter()
            .map(|(name, p)| {
                let c = |i: usize| Rgba::rgb(p[i].0, p[i].1, p[i].2);
                let look = Look::from_design(|d| match d {
                    DesignColor::Page => c(0),
                    DesignColor::Ink => c(1),
                    DesignColor::Text => c(2),
                    DesignColor::TextDim => c(3),
                    DesignColor::TextFaint => c(4),
                    DesignColor::Accent => c(5),
                    DesignColor::OnAccent => c(6),
                    DesignColor::Success => c(7),
                    DesignColor::Warning => c(8),
                    DesignColor::Danger => c(9),
                    DesignColor::Surface if luminance(c(0)) > 0.5 => Rgba::rgb(255, 255, 255),
                    _ => c(0),
                });
                (*name, look)
            })
            .collect()
    }

    #[test]
    fn light_designs_draw_white_cards_on_a_grey_page() {
        for (name, l) in looks().into_iter().filter(|(n, _)| n.contains("light") && !n.contains("high")) {
            assert_eq!(l.card, Rgba::rgb(255, 255, 255), "{}", name);
            assert!(luminance(l.card) > luminance(l.page), "{}", name);
            assert!(luminance(l.card_pressed) < luminance(l.page), "{}", name); // pressed goes darker, not invisible
        }
    }

    #[test]
    fn contrast_maths() {
        let (w, b) = (Rgba::rgb(255, 255, 255), Rgba::rgb(0, 0, 0));
        assert!((contrast(w, b) - 21.0).abs() < 0.01);
        assert!((contrast(w, w) - 1.0).abs() < 1e-4);
        let c = contrast(Rgba::rgb(119, 119, 119), w); // #777 on white is the classic 4.48
        assert!(c > 4.4 && c < 4.6, "{}", c);
        // a see-through colour is judged over what is behind it
        assert!(contrast(w.alpha(0.5), b) < 21.0 && contrast(w.alpha(0.5), b) > 4.0);
    }

    #[test]
    fn legible_stops_as_soon_as_every_surface_reads() {
        let ink = Rgba::rgb(255, 255, 255);
        let surfaces = [Rgba::rgb(23, 23, 26), Rgba::rgb(40, 40, 44)];
        let faint = Rgba::rgb(118, 119, 128);
        let fixed = legible(faint, ink, &surfaces, false);
        assert!(surfaces.iter().all(|s| contrast(fixed, *s) >= 4.5));
        assert_ne!(fixed, ink); // not pulled all the way
        assert_eq!(legible(ink, ink, &surfaces, true), ink);
    }

    #[test]
    fn readable_pulls_text_to_the_ink_until_it_passes() {
        let page = Rgba::rgb(23, 23, 26);
        let ink = Rgba::rgb(255, 255, 255);
        let faint = Rgba::rgb(118, 119, 128);
        assert!(contrast(faint, page) < 4.5);
        assert!(contrast(readable(faint, ink, page, 4.5), page) >= 4.5);
        assert_eq!(readable(ink, ink, page, 4.5), ink); // already fine: untouched
    }

    #[test]
    fn every_text_token_reads_on_every_surface_it_sits_on() {
        let mut bad = Vec::new();
        for (name, l) in looks() {
            // body, secondary and hint text on the page, a card, a pressed card and a sheet: WCAG AA 4.5:1
            for (what, fg) in [("text", l.text), ("dim", l.dim), ("faint", l.faint)] {
                for (on, bg) in [("page", l.page), ("card", l.card), ("card pressed", l.card_pressed), ("elevated", l.elevated)] {
                    if contrast(fg, bg) < 4.5 {
                        bad.push(format!("{}: {} on {} is {:.2}", name, what, on, contrast(fg, bg)));
                    }
                }
            }
            // coloured words (links, badges, notes) on the page, a card, a sheet and their own tint
            for (what, fg) in [("accent text", l.accent_text), ("success", l.success), ("warning", l.warning), ("danger", l.danger)] {
                for (on, bg) in [("page", l.page), ("card", l.card), ("elevated", l.elevated)] {
                    if contrast(fg, bg) < 4.5 {
                        bad.push(format!("{}: {} on {} is {:.2}", name, what, on, contrast(fg, bg)));
                    }
                }
            }
            // the label of the main button, at rest and held
            for (on, bg) in [("accent", l.accent), ("accent pressed", l.accent_pressed)] {
                if contrast(l.on_accent, bg) < 4.5 {
                    bad.push(format!("{}: on_accent on {} is {:.2}", name, on, contrast(l.on_accent, bg)));
                }
            }
            // a badge: the word on its own 20% wash over each surface
            for (what, fg) in [("accent", l.accent), ("success", l.success), ("warning", l.warning), ("danger", l.danger)] {
                let word = l.tint_text(fg);
                for (on, bg) in [("page", l.page), ("card", l.card), ("elevated", l.elevated)] {
                    let wash = over(fg.alpha(0.2), bg);
                    if contrast(word, wash) < 4.5 {
                        bad.push(format!("{}: badge {} on {} is {:.2}", name, what, on, contrast(word, wash)));
                    }
                }
            }
            // the accent as a fill (a button, a tile) stands off the page and a card (2:1; its label has the 4.5:1 above)
            for (on, bg) in [("page", l.page), ("card", l.card)] {
                if contrast(l.accent, bg) < 2.0 {
                    bad.push(format!("{}: accent fill on {} is {:.2}", name, on, contrast(l.accent, bg)));
                }
            }
        }
        assert!(bad.is_empty(), "{}", bad.join("\n"));
    }

    #[test]
    fn initials_and_icons_on_colour_read() {
        // the avatar colours and the tile colours the pages use: the better of white and near-black reaches 3:1 (large, bold marks)
        let tiles = [Rgba::rgb(240, 184, 72), Rgba::rgb(74, 201, 132), Rgba::rgb(64, 150, 255), Rgba::rgb(244, 104, 104), Rgba::rgb(110, 96, 240)];
        for c in AVATAR_HUES.iter().chain(tiles.iter()) {
            assert!(contrast(on_color(*c), *c) >= 3.0, "{:?}", c.parts());
        }
        assert_eq!(on_color(Rgba::rgb(240, 200, 60)), Rgba::rgb(24, 24, 28));
        assert_eq!(on_color(Rgba::rgb(20, 20, 80)), Rgba::rgb(255, 255, 255));
    }

    #[test]
    fn touch_targets_are_at_least_44_points() {
        assert!(TOUCH >= 44.0 && BUTTON_H >= 44.0 && ROW_H >= 44.0);
        assert_eq!(min_hit(10.0), 44.0);
        assert_eq!(min_hit(60.0), 60.0);
        // a 20-point mark centred at 100 gets a 44-point area starting at 78
        assert_eq!(centred_hit(100.0, 20.0), (78.0, 44.0));
        assert_eq!(centred_hit(100.0, 60.0), (70.0, 60.0));
    }

    #[test]
    fn text_that_does_not_fit_ends_in_an_ellipsis_and_never_overflows() {
        let m = |s: &str| s.chars().count() as f32 * 7.0;
        for width in [0.0, 5.0, 14.0, 40.0, 100.0, 400.0] {
            for s in ["", "a", "Maya", "A very long name that nobody could ever fit in a row", "Ünïcödé 日本語のとても長い名前です"] {
                let out = fit(s, width, m);
                // never wider than the room, except the single ellipsis when even that does not fit
                assert!(m(&out) <= width || out == "\u{2026}", "{:?} in {} gave {:?}", s, width, out);
                if m(s) <= width {
                    assert_eq!(out, s);
                } else {
                    assert!(out.ends_with('\u{2026}'));
                }
            }
        }
        // the first lines of a long text, the last one ending in an ellipsis
        let lines = fit_lines("one two three four five six seven", 9.0, 2, |s: &str| s.chars().count() as f32);
        assert_eq!(lines.len(), 2);
        assert_eq!(lines[0], "one two");
        assert!(lines[1].ends_with('\u{2026}') && lines[1].chars().count() <= 9);
        assert_eq!(fit_lines("short", 9.0, 2, |s: &str| s.chars().count() as f32), ["short"]);
    }
}
