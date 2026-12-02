//! Where a game is started: the Projects page and the New project sheet, made for a first-time phone user. The page shows,
//! from the top: the last project as a big card with a picture of its scene and one Continue button; "Start something new" as
//! big picture cards of game types (a platformer, a top-down game, a 3D world, a 2D scene, driving, walking around in 3D) and
//! "More game types"; then the other projects as cards with their pictures. A game type's card opens the New project sheet
//! with it chosen: its picture, a name already filled in, one button. The pictures of the projects are the editor's own view
//! of each scene, kept by the app when a project is closed or saved ([`thumb_key`], [`newest_thumb`]); the game types' are
//! drawn ([`super::glyph::preview`]). Projects are made by the launcher's own code (`create_project`, the editor's templates).

use super::glyph;
use crate::launcher_app::chrome::{split, Sheet};
use crate::launcher_app::kit::Variant;
use crate::launcher_app::pages::edited_line;
use crate::launcher_app::style::{self, radius, space, text};
use crate::launcher_app::App;
use crate::{Frame, Icon, TextBox};
use std::path::{Path, PathBuf};

/// The game types shown first on the Projects page (template titles), in order.
pub const FEATURED: [&str; 6] = ["Platformer", "Top-Down", "3D Scene", "2D Scene", "First and Third Person", "Vehicle (3D)"];

/// What a game type is called on its card (the template's title says what it is to a game maker; these say it to anyone).
pub fn friendly_title(title: &str) -> &str {
    match title {
        "3D Scene" => "3D world",
        "2D Scene" => "2D scene",
        "Top-Down" => "Top-down game",
        "First and Third Person" => "Walk around in 3D",
        "Vehicle (3D)" => "Driving game",
        "Empty" => "Empty",
        t => t,
    }
}

/// The name a new project of this type starts with.
pub fn suggested_name(title: &str) -> String {
    match title {
        "Empty" | "3D Scene" | "2D Scene" => "My Game".into(),
        t => format!("My {}", friendly_title(t).trim_start_matches("My ")),
    }
}

/// The thumbnails' folder in the launcher's data folder.
pub fn thumbs_dir(data: &Path) -> PathBuf {
    data.join("Thumbnails")
}

/// A project's thumbnail name: a hash of its folder (FNV-1a, 64 bits), so each project has its own.
pub fn thumb_key(project_dir: &str) -> String {
    let mut h: u64 = 0xcbf2_9ce4_8422_2325;
    for b in project_dir.as_bytes() {
        h ^= *b as u64;
        h = h.wrapping_mul(0x0000_0100_0000_01b3);
    }
    format!("{:016x}", h)
}

/// The newest of a project's thumbnails among file names "<key>-<stamp>.png" (a new picture gets a new name, so the app
/// shows it at once): its stem.
pub fn newest_thumb<'a>(names: impl IntoIterator<Item = &'a str>, key: &str) -> Option<String> {
    let prefix = format!("{}-", key);
    names
        .into_iter()
        .filter_map(|n| {
            let stem = n.strip_suffix(".png")?;
            let stamp: u64 = stem.strip_prefix(&prefix)?.parse().ok()?;
            Some((stamp, stem.to_string()))
        })
        .max()
        .map(|(_, s)| s)
}

/// The picture to show for a project: its newest thumbnail (as the path the cover call takes: a scene path whose .png sits
/// beside it), else its own scene (its cover.png, else the drawn placeholder).
fn project_art(data: &Path, dir: &str, scene: &str) -> String {
    let folder = thumbs_dir(data);
    let names: Vec<String> = std::fs::read_dir(&folder)
        .map(|it| it.filter_map(|e| e.ok()).map(|e| e.file_name().to_string_lossy().into_owned()).collect())
        .unwrap_or_default();
    match newest_thumb(names.iter().map(String::as_str), &thumb_key(dir)) {
        Some(stem) => folder.join(format!("{}.okayscene", stem)).to_string_lossy().into_owned(),
        None => scene.to_string(),
    }
}

impl App {
    /// A picture of the open project's scene for the Projects page (older ones of it are deleted).
    pub(super) fn editor_save_thumbnail(&mut self) {
        let Some((_, dir)) = self.editor.project.clone() else { return };
        let folder = thumbs_dir(&self.launcher.data_dir());
        let key = thumb_key(&dir.to_string_lossy());
        let stamp = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_millis() as u64).unwrap_or(0);
        let path = folder.join(format!("{}-{}.png", key, stamp));
        if self.editor.save_thumbnail(&path, 480, 300).is_ok() {
            if let Ok(it) = std::fs::read_dir(&folder) {
                let mine = format!("{}-", key);
                let keep = path.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default();
                for e in it.filter_map(|e| e.ok()) {
                    let n = e.file_name().to_string_lossy().into_owned();
                    if n.starts_with(&mine) && n != keep {
                        let _ = std::fs::remove_file(e.path());
                    }
                }
            }
        }
    }

    /// Open the New project sheet with a game type chosen (its template's index) and a name for it.
    fn start_new(&mut self, template: usize) {
        if self.editor.templates.is_empty() {
            self.editor.templates = crate::templates();
        }
        let title = self.editor.templates.get(template).map(|t| t.title.clone()).unwrap_or_default();
        self.editor.new_template = template;
        self.editor.new_name = Some(TextBox::with(64, &suggested_name(&title)));
        self.editor.all_templates = false;
        self.open_sheet(Sheet::NewScene);
    }

    /// The Projects page.
    pub(in crate::launcher_app) fn projects(&mut self, f: &mut Frame) {
        self.timed("projects", |a| a.projects_body(f))
    }

    fn projects_body(&mut self, f: &mut Frame) {
        let k = self.k;
        let l = k.l;
        self.editor_said(); // what the editor said last (a project that could not open)
        if self.active_sheet().is_none() {
            self.editor.project_menu = None;
        }
        let mut menu: Option<usize> = None;
        let data = self.launcher.data_dir();
        // the list, each picture's file and "Edited ..." read once every few seconds or after a project was left or made, not
        // every frame (they are files on the disk)
        let bucket = (self.now / 5.0).floor() as i64;
        let launcher = &self.launcher;
        let listed: Vec<(crate::Project, String, String)> = self
            .editor
            .projects_memo
            .get((self.editor.projects_version, bucket), || {
                launcher
                    .projects()
                    .into_iter()
                    .map(|p| {
                        let art = project_art(&data, &p.dir, &p.scene);
                        let line = edited_line(&p.scene, &p.dir);
                        (p, art, line)
                    })
                    .collect()
            })
            .clone();
        let projects: Vec<crate::Project> = listed.iter().map(|(p, _, _)| p.clone()).collect();
        if self.editor.templates.is_empty() {
            self.editor.templates = crate::templates();
        }
        // the last project: one tap to go on with it
        if let Some(p) = projects.first() {
            let (x, y) = f.cursor();
            let art_h = (k.col * 0.5).min(260.0);
            let h = art_h + 112.0;
            let hit = k.hit(f, "##continue_card", x, y, k.col, art_h);
            k.card(f, x, y, k.col, h, hit.held);
            f.cover(&listed[0].1, &p.name, x, y, k.col, art_h, radius::LARGE);
            let name = style::fit(&p.name, k.col - 32.0, |s| f.measure(s, text::TITLE).0);
            k.strong(f, x + 16.0, y + art_h + 12.0, &name, l.text, text::TITLE);
            let line = listed[0].2.clone();
            f.draw_text(x + 16.0, y + art_h + 42.0, if line.is_empty() { "Your last project" } else { &line }, l.dim, text::BODY - 1.0);
            if menu_button(f, k, "##pm0", x + k.col - 30.0, y + 30.0) {
                menu = Some(0);
            }
            self.cloud_card_badge(f, &p.dir, x + 12.0, y + 12.0); // cloud.rs
            let go = k.button_at(
                f,
                "##continue",
                x + 16.0,
                y + h - 54.0,
                k.col - 32.0,
                44.0,
                "Continue",
                Some(Icon::Play),
                Variant::Primary,
                true,
            );
            f.reserve(k.col, h + space::L);
            if (go || hit.pressed) && menu.is_none() {
                self.open_in_editor(Some((p.name.clone(), PathBuf::from(&p.dir))));
                return;
            }
        } else {
            k.para(f, "Make your first game: pick a game type to start from. You can change everything later.", text::BODY, l.dim, k.col);
            f.reserve(k.col, space::M);
        }
        // game types
        k.section(f, "Start something new", None);
        let featured: Vec<usize> = FEATURED.iter().filter_map(|t| self.editor.templates.iter().position(|x| x.title == *t)).collect();
        let cols = if k.col >= 560.0 { 3 } else { 2 };
        let cw = split(k.col, cols);
        let art_h = (cw * 0.62).round();
        let ch = art_h + 52.0;
        let (x, y) = f.cursor();
        let mut chosen = None;
        for (n, &i) in featured.iter().enumerate() {
            let t = &self.editor.templates[i];
            let (cx, cy) = (x + (n % cols) as f32 * (cw + space::S), y + (n / cols) as f32 * (ch + space::S));
            let hit = k.hit(f, &format!("##gt{}", i), cx, cy, cw, ch);
            k.card(f, cx, cy, cw, ch, hit.held);
            f.clipped(cx, cy, cw, art_h, |f| glyph::preview(f, glyph::preview_of(&t.title), cx, cy, cw, art_h + 20.0));
            let title = style::fit(friendly_title(&t.title), cw - 20.0, |s| f.measure(s, text::HEADLINE - 1.0).0);
            k.strong(f, cx + 12.0, cy + art_h + 15.0, &title, l.text, text::HEADLINE - 1.0);
            if hit.pressed {
                chosen = Some(i);
            }
        }
        f.reserve(k.col, featured.len().div_ceil(cols) as f32 * (ch + space::S) + space::XS);
        if k.button(f, "##moretypes", "More game types", Some(Icon::Plus), Variant::Secondary) {
            self.editor.new_name = Some(TextBox::with(64, "My Game"));
            self.editor.new_template = 0;
            self.editor.all_templates = true;
            self.open_sheet(Sheet::NewScene);
        }
        if let Some(i) = chosen {
            self.haptic(0);
            self.start_new(i);
            return;
        }
        // the other projects
        if projects.len() > 1 {
            k.section(f, "Your projects", None);
            let (x, y) = f.cursor();
            let pw = split(k.col, cols);
            let ph_art = (pw * 0.62).round();
            let ph = ph_art + 62.0;
            let mut open = None;
            for (n, p) in projects.iter().enumerate().skip(1) {
                let m = n - 1;
                let (cx, cy) = (x + (m % cols) as f32 * (pw + space::S), y + (m / cols) as f32 * (ph + space::S));
                let hit = k.hit(f, &format!("##proj{}", n), cx, cy, pw, ph);
                k.card(f, cx, cy, pw, ph, hit.held);
                f.cover(&listed[n].1, &p.name, cx, cy, pw, ph_art, radius::LARGE);
                let name = style::fit(&p.name, pw - 20.0, |s| f.measure(s, text::HEADLINE - 1.0).0);
                k.strong(f, cx + 12.0, cy + ph_art + 10.0, &name, l.text, text::HEADLINE - 1.0);
                let line = style::fit(&listed[n].2, pw - 20.0, |s| f.measure(s, text::CAPTION + 0.5).0);
                f.draw_text(cx + 12.0, cy + ph_art + 34.0, &line, l.dim, text::CAPTION + 0.5);
                if menu_button(f, k, &format!("##pm{}", n), cx + pw - 26.0, cy + 26.0) {
                    menu = Some(n);
                } else if hit.pressed {
                    open = Some(n);
                }
                self.cloud_card_badge(f, &p.dir, cx + 10.0, cy + 10.0); // cloud.rs
            }
            f.reserve(k.col, (projects.len() - 1).div_ceil(cols) as f32 * (ph + space::S));
            if let Some(n) = open {
                let p = &projects[n];
                self.open_in_editor(Some((p.name.clone(), PathBuf::from(&p.dir))));
                return;
            }
        }
        self.cloud_sections(f); // the storage used, In the cloud, Shared by me / with me (cloud.rs, share.rs)
        if let Some(n) = menu {
            let p = &projects[n];
            self.editor.project_menu =
                Some(super::ProjectMenu { index: n, name: p.name.clone(), dir: p.dir.clone(), ..Default::default() });
            self.haptic(0);
            self.open_sheet(Sheet::EditorMore);
        }
    }

    /// A project's menu (the More sheet on the Create page): Open, Rename, Duplicate, Delete (a second tap deletes for good).
    pub(super) fn project_menu_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        let l = k.l;
        let Some(m) = self.editor.project_menu.clone() else { return true };
        k.section(f, &m.name, None);
        let mut close = false;
        let done = |a: &mut App, r: crate::Result<String>| {
            a.editor.projects_version = a.editor.projects_version.wrapping_add(1); // the page reads the list again
            a.status = match r {
                Ok(s) => s,
                Err(e) => e.message,
            };
        };
        if k.button(f, "##pmopen", "Open", Some(Icon::Play), Variant::Primary) {
            self.editor.project_menu = None;
            self.open_in_editor(Some((m.name.clone(), PathBuf::from(&m.dir))));
            return true;
        }
        if self.cloud_menu_buttons(f, &m.name, &m.dir) {
            // Back up now, Share to test, Choose a version (cloud.rs): the cloud sheet takes this sheet's place
            self.editor.project_menu = None;
            return false;
        }
        if m.renaming.is_none() {
            if k.button(f, "##pmrename", "Rename", Some(Icon::Pencil), Variant::Secondary) {
                if let Some(pm) = self.editor.project_menu.as_mut() {
                    pm.renaming = Some(TextBox::with(64, &m.name));
                }
            }
        } else {
            k.label(f, "New name");
            let mut wanted = String::new();
            if let Some(tb) = self.editor.project_menu.as_mut().and_then(|pm| pm.renaming.as_mut()) {
                f.next_width(k.col);
                f.input("##pmname", "Name", tb, false);
                wanted = tb.text();
            }
            f.reserve(k.col, space::S);
            if k.button_ex(f, "##pmrenamego", "Save the new name", Some(Icon::Check), Variant::Primary, !wanted.trim().is_empty()) {
                let r = self
                    .launcher
                    .rename_project(m.index, wanted.trim())
                    .map(|d| format!("Renamed to {}.", d.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default()));
                close = r.is_ok();
                done(self, r);
            }
        }
        if k.button(f, "##pmdup", "Duplicate", Some(Icon::Plus), Variant::Secondary) {
            let r = self
                .launcher
                .duplicate_project(m.index)
                .map(|d| format!("Made a copy: {}.", d.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default()));
            done(self, r);
            close = true;
        }
        let del = if m.confirm_delete { "Tap again to delete it for good" } else { "Delete" };
        if k.button(f, "##pmdel", del, Some(Icon::Trash), Variant::Destructive) {
            if m.confirm_delete {
                let r = self.launcher.delete_project(m.index).map(|()| format!("Deleted {}.", m.name));
                done(self, r);
                close = true;
            } else if let Some(pm) = self.editor.project_menu.as_mut() {
                pm.confirm_delete = true;
                self.haptic(1);
            }
        }
        if m.confirm_delete {
            k.note(f, Icon::Info, l.danger, "Its whole folder is deleted from this device. This can't be undone.");
        }
        if close {
            self.editor.project_menu = None;
        }
        close
    }

    /// Sheet::NewScene's body: the chosen game type's picture and words, a name, one button; the other game types under it.
    pub(in crate::launcher_app) fn new_project_sheet(&mut self, f: &mut Frame) -> bool {
        self.timed("new-project", |a| a.new_project_sheet_body(f))
    }

    fn new_project_sheet_body(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        let l = k.l;
        if self.editor.templates.is_empty() {
            self.editor.templates = crate::templates();
        }
        let chosen = self.editor.new_template.min(self.editor.templates.len().saturating_sub(1));
        if let Some(t) = self.editor.templates.get(chosen).cloned() {
            let (x, y) = f.cursor();
            let art_h = (k.col * 0.42).min(180.0);
            f.clipped(x, y, k.col, art_h, |f| {
                f.fill_rect(x, y, k.col, art_h, l.card, radius::LARGE);
                glyph::preview(f, glyph::preview_of(&t.title), x, y, k.col, art_h);
            });
            f.reserve(k.col, art_h + space::M);
            let (x, y) = f.cursor();
            k.strong(f, x + 4.0, y, friendly_title(&t.title), l.text, text::TITLE);
            f.reserve(k.col, 30.0);
            k.para(f, &t.blurb, text::BODY, l.dim, k.col);
            f.reserve(k.col, space::M);
        }
        k.label(f, "Name");
        let name = self.editor.new_name.get_or_insert_with(|| TextBox::with(64, "My Game"));
        f.next_width(k.col);
        f.input("##newname", "My Game", name, false);
        f.reserve(k.col, space::M);
        let title = self.editor.templates.get(chosen).map(|t| t.title.clone());
        let wanted = self.editor.new_name.as_ref().map(|t| t.text()).unwrap_or_default();
        let ready = !wanted.trim().is_empty();
        if k.button_ex(f, "##create", "Make the project", Some(Icon::Plus), Variant::Primary, ready) {
            match self.launcher.create_project(wanted.trim(), title.as_deref()) {
                Ok(dir) => {
                    self.editor.projects_version = self.editor.projects_version.wrapping_add(1);
                    let name = dir.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_else(|| wanted.trim().to_string());
                    self.open_in_editor(Some((name.clone(), dir)));
                    self.status = format!("Made {}.", name);
                    return true;
                }
                Err(e) => self.status = format!("Could not make it: {}", e.message),
            }
        }
        // the other game types: small pictures, a tap picks one
        k.section(f, "Or pick another game type", None);
        let all = self.editor.all_templates;
        let list: Vec<usize> = (0..self.editor.templates.len())
            .filter(|i| all || self.editor.templates[*i].starter || FEATURED.contains(&self.editor.templates[*i].title.as_str()))
            .collect();
        let cols = if k.col >= 420.0 { 4 } else { 3 };
        let tw = split(k.col, cols);
        let art = (tw * 0.66).round();
        let th = art + 40.0;
        let (x, y) = f.cursor();
        let mut pick = None;
        for (n, &i) in list.iter().enumerate() {
            let t = &self.editor.templates[i];
            let (cx, cy) = (x + (n % cols) as f32 * (tw + space::S), y + (n / cols) as f32 * (th + space::S));
            let hit = k.hit(f, &format!("##tp{}", i), cx, cy, tw, th);
            k.card(f, cx, cy, tw, th, hit.held);
            f.clipped(cx, cy, tw, art, |f| glyph::preview(f, glyph::preview_of(&t.title), cx, cy, tw, art + 20.0));
            if i == chosen {
                f.stroke_rect(cx, cy, tw, th, l.accent, radius::LARGE, 3.0);
            }
            let label = style::fit(friendly_title(&t.title), tw - 12.0, |s| f.measure(s, text::CAPTION + 0.5).0);
            let lw = k.width(f, &label, text::CAPTION + 0.5);
            f.draw_text(cx + (tw - lw) * 0.5, cy + art + 12.0, &label, l.text, text::CAPTION + 0.5);
            if hit.pressed {
                pick = Some(i);
            }
        }
        f.reserve(k.col, list.len().div_ceil(cols) as f32 * (th + space::S));
        if let Some(i) = pick {
            // a new type: its name too, unless one was typed
            let old = self.editor.templates.get(chosen).map(|t| suggested_name(&t.title)).unwrap_or_default();
            let typed = self.editor.new_name.as_ref().map(|t| t.text()).unwrap_or_default();
            self.editor.new_template = i;
            if typed == old || typed.trim().is_empty() {
                let title = self.editor.templates[i].title.clone();
                self.editor.new_name = Some(TextBox::with(64, &suggested_name(&title)));
            }
            self.haptic(0);
        }
        if !all && k.button(f, "##alltpl", "More game types", None, Variant::Plain) {
            self.editor.all_templates = true;
        }
        k.button(f, "##cancelnew", "Cancel", None, Variant::Plain)
    }
}

/// A project card's menu button (three dots on a dark disc) centred on (cx, cy): true when tapped.
fn menu_button(f: &mut Frame, k: crate::launcher_app::kit::Kit, id: &str, cx: f32, cy: f32) -> bool {
    k.icon_button(f, id, cx, cy, 40.0, Icon::More, crate::Rgba::rgb(245, 246, 250), Some(crate::Rgba::rgba(20, 22, 28, 170)), true)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn thumbnails_are_named_per_project_and_the_newest_wins() {
        let a = thumb_key("/home/me/Projects/Marble Run");
        let b = thumb_key("/home/me/Projects/Other");
        assert_eq!(a.len(), 16);
        assert_ne!(a, b);
        assert_eq!(a, thumb_key("/home/me/Projects/Marble Run"));
        let names =
            [format!("{}-100.png", a), format!("{}-250.png", a), format!("{}-999.png", b), format!("{}-x.png", a), "cover.png".into()];
        assert_eq!(newest_thumb(names.iter().map(String::as_str), &a), Some(format!("{}-250", a)));
        assert_eq!(newest_thumb(names.iter().map(String::as_str), &b), Some(format!("{}-999", b)));
        assert_eq!(newest_thumb(std::iter::empty(), &a), None);
    }

    #[test]
    fn game_types_in_everyday_words() {
        assert_eq!(friendly_title("First and Third Person"), "Walk around in 3D");
        assert_eq!(friendly_title("Platformer"), "Platformer");
        assert_eq!(suggested_name("Platformer"), "My Platformer");
        assert_eq!(suggested_name("Vehicle (3D)"), "My Driving game");
        assert_eq!(suggested_name("3D Scene"), "My Game");
        // every featured type is a real template
        let titles: Vec<String> = crate::templates().into_iter().map(|t| t.title).collect();
        if !titles.is_empty() {
            for t in FEATURED {
                assert!(titles.iter().any(|x| x == t), "{} is not a template", t);
            }
        }
    }
}
