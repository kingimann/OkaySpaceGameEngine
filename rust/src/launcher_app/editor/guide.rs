//! What the touch editor tells a beginner, as plain data (no drawing, so it is tested on its own): the first-time tips (a few
//! cards, skippable, remembered in launcher.cfg so they show once), the short note with an Undo button after something was
//! added or deleted, and the hint over an empty scene. Our own code and words.

/// The launcher.cfg key that remembers the tips were seen ("1").
pub const TIPS_SEEN_KEY: &str = "editor_tips_seen";

/// One tip card: a title and a line.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Tip {
    pub title: &'static str,
    pub line: &'static str,
    /// Which picture goes with it.
    pub art: TipArt,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TipArt {
    Look,
    Select,
    Tools,
    AddPlay,
}

/// The tips, in order.
pub const TIPS: [Tip; 4] = [
    Tip {
        title: "Look around",
        line: "Drag one finger to turn around your scene. Pinch to zoom in and out, and slide two fingers to move the view.",
        art: TipArt::Look,
    },
    Tip {
        title: "Tap to pick",
        line: "Tap an object to select it. Its buttons appear above it: copy it, delete it, or change its settings.",
        art: TipArt::Select,
    },
    Tip {
        title: "Move, Rotate, Size",
        line: "Pick a tool at the bottom, then drag the coloured handles on the object. Undo is always at the bottom too.",
        art: TipArt::Tools,
    },
    Tip {
        title: "Add things, then Play",
        line: "Tap Add to put in shapes, lights and characters. Tap Play at the top to try your game, and Stop to come back.",
        art: TipArt::AddPlay,
    },
];

/// The tips' state: which card shows (None = none).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Tips {
    pub card: Option<usize>,
}

impl Tips {
    /// When the editor opens: the first card, unless launcher.cfg says they were seen (`seen` is that setting's value).
    pub fn on_open(&mut self, seen: Option<&str>) {
        if self.card.is_none() && seen != Some("1") {
            self.card = Some(0);
        }
    }
    /// Show them again from the start (More > Show the tips again).
    pub fn restart(&mut self) {
        self.card = Some(0);
    }
    /// Next: the next card, or done after the last. True when they are done (remember it).
    pub fn advance(&mut self) -> bool {
        match self.card {
            Some(i) if i + 1 < TIPS.len() => {
                self.card = Some(i + 1);
                false
            }
            Some(_) => {
                self.card = None;
                true
            }
            None => false,
        }
    }
    /// Skip: no more cards. True when they were showing (remember it).
    pub fn skip(&mut self) -> bool {
        self.card.take().is_some()
    }
    pub fn showing(&self) -> Option<&'static Tip> {
        self.card.and_then(|i| TIPS.get(i))
    }
    /// The button that moves on: "Next", and on the last card "Start building".
    pub fn next_label(&self) -> &'static str {
        match self.card {
            Some(i) if i + 1 >= TIPS.len() => "Start building",
            _ => "Next",
        }
    }
}

/// A short note at the bottom of the editor after an action, with an Undo button when it can be taken back.
#[derive(Clone, Debug, PartialEq)]
pub struct Snack {
    pub text: String,
    /// The Undo button shows.
    pub undo: bool,
    pub t0: f64,
}

/// How long a note stays (seconds): long enough to reach Undo.
pub const SNACK_SECONDS: f64 = 5.0;

impl Snack {
    pub fn new(text: impl Into<String>, undo: bool, now: f64) -> Snack {
        Snack { text: text.into(), undo, t0: now }
    }
    /// Still showing at `now`.
    pub fn live(&self, now: f64) -> bool {
        now >= self.t0 && now - self.t0 < SNACK_SECONDS
    }
    /// How visible it is at `now` (0..1): it fades in over a fifth of a second and out over the last half second.
    pub fn alpha(&self, now: f64) -> f32 {
        let age = now - self.t0;
        if !(0.0..SNACK_SECONDS).contains(&age) {
            return 0.0;
        }
        let inn = (age / 0.2).min(1.0);
        let out = ((SNACK_SECONDS - age) / 0.5).min(1.0);
        inn.min(out) as f32
    }
}

/// What a new object's note says: its name and how to move it.
pub fn added_note(label: &str, is_2d: bool) -> String {
    if is_2d {
        format!("Added {}. Drag its arrows to move it.", label)
    } else {
        format!("Added {}. Drag the coloured arrows to move it.", label)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_tips_show_once_and_can_be_skipped() {
        let mut t = Tips::default();
        t.on_open(None);
        assert_eq!(t.showing().map(|x| x.title), Some("Look around"));
        assert_eq!(t.next_label(), "Next");
        assert!(!t.advance());
        assert!(!t.advance());
        assert!(!t.advance());
        assert_eq!(t.card, Some(3));
        assert_eq!(t.next_label(), "Start building");
        assert!(t.advance()); // done: remember it
        assert!(t.showing().is_none());
        assert!(!t.advance());
        // seen before: nothing shows; More > Show the tips again starts over
        let mut s = Tips::default();
        s.on_open(Some("1"));
        assert!(s.showing().is_none());
        s.restart();
        assert_eq!(s.card, Some(0));
        assert!(s.skip());
        assert!(!s.skip());
        // opening again while one shows does not start over
        let mut o = Tips { card: Some(2) };
        o.on_open(None);
        assert_eq!(o.card, Some(2));
    }

    #[test]
    fn every_tip_has_words() {
        for t in TIPS {
            assert!(!t.title.is_empty() && t.line.len() > 30 && t.line.ends_with('.'));
        }
    }

    #[test]
    fn a_note_lives_five_seconds_and_fades() {
        let s = Snack::new("Deleted Cube.", true, 10.0);
        assert!(s.live(10.0) && s.live(14.9) && !s.live(15.0) && !s.live(9.0));
        assert_eq!(s.alpha(9.0), 0.0);
        assert!(s.alpha(10.05) > 0.0 && s.alpha(10.05) < 1.0);
        assert_eq!(s.alpha(12.0), 1.0);
        assert!(s.alpha(14.8) < 1.0);
        assert_eq!(s.alpha(15.0), 0.0);
        assert_eq!(added_note("Cube", false), "Added Cube. Drag the coloured arrows to move it.");
        assert!(added_note("Sprite", true).contains("Drag its arrows"));
    }
}
