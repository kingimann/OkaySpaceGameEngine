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
        let accent = c(DesignColor::Accent);
        Look {
            page,
            card: page.mix(ink, 0.07),
            card_pressed: page.mix(ink, 0.12),
            elevated: page.mix(ink, 0.095),
            line: ink.alpha(0.1),
            text: c(DesignColor::Text),
            dim: c(DesignColor::TextDim),
            faint: c(DesignColor::TextFaint),
            accent,
            accent_pressed: accent.mix(Rgba::rgb(0, 0, 0), 0.18),
            tonal: accent.alpha(0.18),
            on_accent: c(DesignColor::OnAccent),
            success: c(DesignColor::Success),
            warning: c(DesignColor::Warning),
            danger: c(DesignColor::Danger),
            info: Rgba::rgb(64, 150, 255),
            fill: ink.alpha(0.08),
            fill_pressed: ink.alpha(0.14),
            scrim: Rgba::rgba(0, 0, 0, 140),
        }
    }
    pub fn of(f: &Frame) -> Look {
        Look::from_design(|c| f.color(c))
    }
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
    const HUES: [Rgba; 8] = [
        Rgba::rgb(110, 96, 240),
        Rgba::rgb(64, 150, 255),
        Rgba::rgb(46, 178, 140),
        Rgba::rgb(232, 120, 72),
        Rgba::rgb(214, 86, 140),
        Rgba::rgb(150, 110, 230),
        Rgba::rgb(70, 160, 190),
        Rgba::rgb(200, 150, 50),
    ];
    // a small sum over the letters (the same name always lands on the same hue; nothing else depends on it)
    let h = name.to_lowercase().bytes().fold(7u32, |h, b| h.wrapping_mul(31).wrapping_add(b as u32));
    HUES[(h % 8) as usize]
}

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
}
