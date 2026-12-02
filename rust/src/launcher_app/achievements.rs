//! Achievements: the launcher's Achievements page for a phone. Your level and points (the launcher's rule: every level costs a
//! little more than the last), how far it is to the next, and every achievement games unlocked on this device, newest first,
//! with its points and when; signed in, tap one to pin it to your profile's showcase (at most 6) and copy them all to your public
//! profile. And a toast when a game you play in the app unlocks one. Every value is okay::Achievements' (achievements.txt, the
//! file games write and the launcher reads) through [`crate::achievements`]; pins and the public copy are the account's.
//! Achievements are only known once unlocked (a game does not list the ones still to get), so there is no locked list, progress
//! per achievement or rarity: the launcher has none of those either.

use super::kit::{Row, Variant};
use super::nav::Page;
use super::style::{self, radius, space, text};
use super::App;
use crate::{Frame, Icon, UnlockedAchievement};
use std::collections::HashSet;
use std::time::{SystemTime, UNIX_EPOCH};

/// How many achievements fit on a profile's showcase.
pub const MAX_PINS: usize = 6;

/// Points still needed for the next level (okay::Achievements::Level: 50 for the first, then 25 more for each).
pub fn points_to_next(points: i32) -> i32 {
    let (mut left, mut need) = (points.max(0), 50);
    while left >= need {
        left -= need;
        need += 25;
    }
    need - left
}

/// The pins after tapping `id`: pinned ones come off, others go on while there is room. None when the showcase is full.
pub fn toggle_pin(pins: &[String], id: &str) -> Option<Vec<String>> {
    if pins.iter().any(|p| p == id) {
        return Some(pins.iter().filter(|p| *p != id).cloned().collect());
    }
    if pins.len() >= MAX_PINS {
        return None;
    }
    let mut v = pins.to_vec();
    v.push(id.to_string());
    Some(v)
}

/// The achievements in `now` that are not in `known` (unlocked since the last look), oldest first.
pub fn unlocked_since(known: &HashSet<String>, now: &[UnlockedAchievement]) -> Vec<UnlockedAchievement> {
    let mut v: Vec<_> = now.iter().filter(|a| !known.contains(&a.id)).cloned().collect();
    v.sort_by_key(|a| a.when);
    v
}

/// The toast's words for a new unlock.
pub fn unlock_toast(a: &UnlockedAchievement) -> String {
    format!("Achievement unlocked: {} (+{} points)", a.label, a.points)
}

/// Watches achievements.txt (a short read every few seconds) so a game played in the app gets its toast.
#[derive(Default)]
pub struct Watch {
    known: Option<HashSet<String>>,
    next: f64,
    /// The last read (the pages draw from it rather than reading the file every frame).
    pub mine: crate::MyAchievements,
}

impl Watch {
    /// Read again on the next frame (after a pin changed).
    pub fn soon(&mut self) {
        self.next = 0.0;
    }
}

fn unix_now() -> i64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_secs() as i64).unwrap_or(0)
}

impl App {
    /// Called once a frame: every 2 seconds, a new unlock since the last look becomes a toast (the first look only learns
    /// what is there).
    pub(super) fn watch_achievements(&mut self) {
        if self.now < self.ach_watch.next {
            return;
        }
        self.ach_watch.next = self.now + 2.0;
        self.ach_watch.mine = crate::achievements();
        let list = self.ach_watch.mine.list.clone();
        if let Some(known) = &self.ach_watch.known {
            if let Some(last) = unlocked_since(known, &list).last() {
                self.status = unlock_toast(last);
                self.haptic(1);
            }
        }
        self.ach_watch.known = Some(list.iter().map(|a| a.id.clone()).collect());
    }

    pub(super) fn achievements_page(&mut self, f: &mut Frame) {
        let k = self.k;
        let mine = self.ach_watch.mine.clone();
        let signed_in = self.signed_in();
        // the summary: level, points, the bar to the next level
        let (x, y) = f.cursor();
        let h = 132.0;
        k.card(f, x, y, k.col, h, false);
        let color = super::profile::profile_color(self.profile.loaded.as_ref().map(|p| p.accent).unwrap_or(0));
        f.fill_circle(x + 52.0, y + 52.0, 32.0, color);
        let lvl = mine.level.to_string();
        let (tw, th) = f.measure(&lvl, text::TITLE);
        k.strong(f, x + 52.0 - tw * 0.5, y + 52.0 - th * 0.5, &lvl, crate::Rgba::rgb(255, 255, 255), text::TITLE);
        k.strong(f, x + 100.0, y + 26.0, &format!("Level {}", mine.level), k.l.text, text::TITLE);
        let n = mine.list.len();
        let line = format!("{} points \u{b7} {} achievement{}", mine.points, n, if n == 1 { "" } else { "s" });
        f.draw_text(x + 100.0, y + 56.0, &line, k.l.dim, text::BODY);
        let bw = k.col - 40.0;
        f.fill_rect(x + 20.0, y + 96.0, bw, 6.0, k.l.fill, radius::PILL);
        f.fill_rect(x + 20.0, y + 96.0, bw * mine.progress.clamp(0.0, 1.0), 6.0, color, radius::PILL);
        let next = format!("{} points to level {}", points_to_next(mine.points), mine.level + 1);
        f.draw_text(x + 20.0, y + 108.0, &next, k.l.dim, text::CAPTION);
        f.reserve(k.col, h + space::L);
        if mine.list.is_empty() {
            k.empty(
                f,
                "##noach",
                Icon::Sparkle,
                "No achievements yet",
                "Games add them here when you unlock one, in the app or in the launcher on this device.",
                None,
                None,
            );
            return;
        }
        let pins: Vec<String> = mine.list.iter().filter(|a| a.pinned).map(|a| a.id.clone()).collect();
        if signed_in {
            k.para(
                f,
                &format!("Tap one to pin it to your profile ({} of {} pinned).", pins.len(), MAX_PINS),
                text::BODY - 1.0,
                k.l.dim,
                0.0,
            );
            f.reserve(k.col, space::S);
        }
        let t = unix_now();
        let month = mine.list.iter().filter(|a| a.when > t - 30 * 86400).count();
        k.section(f, &format!("Unlocked \u{b7} {} this month", month), None);
        let rows: Vec<Row> = mine
            .list
            .iter()
            .map(|a| {
                let r = Row::new(a.label.clone()).icon(Icon::Sparkle, if a.pinned { k.l.accent } else { k.l.warning }).sub(format!(
                    "{} \u{b7} {} points",
                    style::ago((t - a.when).max(0)),
                    a.points
                ));
                if a.pinned {
                    r.badge("Pinned", k.l.accent)
                } else {
                    r
                }
            })
            .collect();
        if let Some(i) = k.group(f, "##achlist", &rows) {
            if signed_in {
                match toggle_pin(&pins, &mine.list[i].id) {
                    Some(v) => {
                        if let Some(a) = self.account.as_mut() {
                            self.status = match a.set_showcase(&v) {
                                Ok(()) => a.message(),
                                Err(e) => e.message,
                            };
                        }
                        self.ach_watch.soon();
                        self.haptic(0);
                    }
                    None => self.status = format!("Your showcase holds {} achievements. Unpin one first.", MAX_PINS),
                }
            }
        }
        if signed_in && k.button(f, "##syncach", "Show them on my public profile", Some(Icon::Person), Variant::Secondary) {
            if let Some(a) = self.account.as_mut() {
                self.status = match a.sync_achievements() {
                    Ok(()) => a.message(),
                    Err(e) => e.message,
                };
            }
        }
        if !signed_in && k.button(f, "##achsignin", "Sign in to show them on your profile", Some(Icon::Person), Variant::Tonal) {
            self.open(Page::SignIn);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn a(id: &str, when: i64) -> UnlockedAchievement {
        UnlockedAchievement { id: id.into(), label: id.to_uppercase(), when, points: 10, pinned: false }
    }

    #[test]
    fn levels() {
        assert_eq!(points_to_next(0), 50);
        assert_eq!(points_to_next(49), 1);
        assert_eq!(points_to_next(50), 75); // level 2 starts; 75 more for level 3
        assert_eq!(points_to_next(65), 60);
        assert_eq!(points_to_next(125), 100);
        assert_eq!(points_to_next(-5), 50);
    }

    #[test]
    fn pins() {
        let none: Vec<String> = Vec::new();
        assert_eq!(toggle_pin(&none, "x"), Some(vec!["x".to_string()]));
        assert_eq!(toggle_pin(&["x".to_string(), "y".to_string()], "x"), Some(vec!["y".to_string()]));
        let full: Vec<String> = (0..MAX_PINS).map(|i| i.to_string()).collect();
        assert_eq!(toggle_pin(&full, "new"), None);
        assert_eq!(toggle_pin(&full, "3").map(|v| v.len()), Some(MAX_PINS - 1));
    }

    #[test]
    fn unlocked_since_become_toasts() {
        let known: HashSet<String> = ["old".to_string()].into();
        let now = [a("late", 30), a("old", 1), a("early", 20)];
        let fresh = unlocked_since(&known, &now);
        assert_eq!(fresh.iter().map(|x| x.id.as_str()).collect::<Vec<_>>(), ["early", "late"]);
        assert_eq!(unlock_toast(&fresh[1]), "Achievement unlocked: LATE (+10 points)");
        assert!(unlocked_since(&now.iter().map(|x| x.id.clone()).collect(), &now).is_empty());
    }
}
