//! [`Launcher`]: the launcher's data and actions (okay_launcher_* in okay.h), with the OkaySpace launcher's own rules and files.

use crate::{check, cstr, ffi, take, text, Error, Result};
use std::os::raw::c_int;
use std::path::{Path, PathBuf};

/// A game in the library.
#[derive(Debug, Clone, PartialEq)]
pub struct Game {
    pub title: String,
    pub path: String,
    pub web: bool,
    pub installed: bool,
    pub favorite: bool,
    pub plays: i32,
    /// Unix seconds; 0 = never.
    pub last_played: i64,
    /// Play time in seconds.
    pub seconds: i64,
}

/// A project in the projects folder.
#[derive(Debug, Clone, PartialEq)]
pub struct Project {
    pub name: String,
    pub scene: String,
    /// The editor version it was saved with ("" = not recorded).
    pub version: String,
    /// The project's folder (what [`crate::Engine::editor`] opens).
    pub dir: String,
}

/// An installed editor version.
#[derive(Debug, Clone, PartialEq)]
pub struct Version {
    pub version: String,
    /// "kept", "installed" or "".
    pub source: String,
    pub last_used: i64,
}

/// A news card (one release note).
#[derive(Debug, Clone, PartialEq)]
pub struct NewsCard {
    pub title: String,
    pub line: String,
}

/// A download in the shared queue.
#[derive(Debug, Clone, PartialEq)]
pub struct Download {
    pub id: i32,
    pub title: String,
    pub status: String,
    pub fraction: f32,
    /// Bytes so far and in all (0 = not known yet).
    pub received: i64,
    pub total: i64,
}

/// The launcher's data folder. Dropping it closes it (a download in flight is stopped).
pub struct Launcher {
    ptr: *mut ffi::okay_launcher,
}

pub(crate) fn list<T, I: Default>(n: c_int, mut get: impl FnMut(c_int, &mut I) -> c_int, mut map: impl FnMut(&I) -> T) -> Vec<T> {
    let mut out = Vec::with_capacity(n.max(0) as usize);
    for i in 0..n.max(0) {
        let mut info = I::default();
        if get(i, &mut info) == ffi::OKAY_OK {
            out.push(map(&info));
        }
    }
    out
}

macro_rules! zeroed_default {
    ($($t:ty),*) => {$(
        impl Default for $t {
            fn default() -> Self {
                // Plain C structs of numbers and pointers: all zero is a valid "empty" value.
                unsafe { std::mem::zeroed() }
            }
        }
    )*};
}
pub(crate) use zeroed_default;
zeroed_default!(ffi::okay_game_info, ffi::okay_project_info, ffi::okay_version_info, ffi::okay_news_info, ffi::okay_download_info);

impl Launcher {
    /// Open the data folder `dir`, or (None) the one the launcher and OkayConsole share, found from this program's folder.
    pub fn open(dir: Option<&Path>) -> Result<Launcher> {
        let c = dir.map(|d| cstr(&d.to_string_lossy()));
        let ptr = unsafe { ffi::okay_launcher_open(c.as_ref().map_or(std::ptr::null(), |c| c.as_ptr())) };
        if ptr.is_null() {
            Err(Error::last(ffi::OKAY_ERR))
        } else {
            Ok(Launcher { ptr })
        }
    }

    pub fn data_dir(&self) -> PathBuf {
        PathBuf::from(text(unsafe { ffi::okay_launcher_data_dir(self.ptr) }))
    }
    /// Read everything again.
    pub fn refresh(&mut self) -> Result<()> {
        check(unsafe { ffi::okay_launcher_refresh(self.ptr) })
    }
    /// What the last action said ("" = nothing).
    pub fn message(&self) -> String {
        text(unsafe { ffi::okay_launcher_message(self.ptr) })
    }

    pub fn games(&self) -> Vec<Game> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_launcher_game_count(p) },
            |i, o| unsafe { ffi::okay_launcher_game(p, i, o) },
            |g: &ffi::okay_game_info| Game {
                title: text(g.title),
                path: text(g.path),
                web: g.web != 0,
                installed: g.installed != 0,
                favorite: g.favorite != 0,
                plays: g.plays,
                last_played: g.last_played,
                seconds: g.seconds,
            },
        )
    }
    /// Play game `index` as the launcher does (only exported games; anti-cheat as set). Refused: `ErrorKind::Refused`.
    pub fn play(&mut self, index: usize) -> Result<()> {
        check(unsafe { ffi::okay_launcher_play(self.ptr, index as c_int) })
    }
    /// Join a game server from its join link (okay://join): the library's game with that title starts and joins it (a
    /// computer only). The error says why not in words (the game is not in the library, the rules say no).
    pub fn join(&mut self, link: &str) -> Result<()> {
        let l = crate::cstr(link);
        check(unsafe { ffi::okay_launcher_join(self.ptr, l.as_ptr()) })
    }

    pub fn projects(&self) -> Vec<Project> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_launcher_project_count(p) },
            |i, o| unsafe { ffi::okay_launcher_project(p, i, o) },
            |x: &ffi::okay_project_info| Project { name: text(x.name), scene: text(x.scene), version: text(x.version), dir: text(x.dir) },
        )
    }
    /// Make a new project called `name` in the projects folder from the template titled `template` (None = "3D Scene"), in this
    /// program (okay_launcher_create_project): its folder, and the projects are read again. `Err` says why in words.
    pub fn create_project(&mut self, name: &str, template: Option<&str>) -> Result<PathBuf> {
        let n = cstr(name);
        let t = template.map(cstr);
        let r = unsafe { ffi::okay_launcher_create_project(self.ptr, n.as_ptr(), t.as_ref().map_or(std::ptr::null(), |c| c.as_ptr())) };
        match take(r) {
            Some(dir) => Ok(PathBuf::from(dir)),
            None => Err(Error::last(ffi::OKAY_ERR_REFUSED)),
        }
    }

    /// Rename project `index`'s folder to `name` (okay_launcher_rename_project): the new folder. `Err` says why in words.
    pub fn rename_project(&mut self, index: usize, name: &str) -> Result<PathBuf> {
        let n = cstr(name);
        match take(unsafe { ffi::okay_launcher_rename_project(self.ptr, index as c_int, n.as_ptr()) }) {
            Some(dir) => Ok(PathBuf::from(dir)),
            None => Err(Error::last(ffi::OKAY_ERR_REFUSED)),
        }
    }
    /// Copy project `index` beside it ("<name> copy"): the new folder.
    pub fn duplicate_project(&mut self, index: usize) -> Result<PathBuf> {
        match take(unsafe { ffi::okay_launcher_duplicate_project(self.ptr, index as c_int) }) {
            Some(dir) => Ok(PathBuf::from(dir)),
            None => Err(Error::last(ffi::OKAY_ERR_REFUSED)),
        }
    }
    /// Delete project `index`'s folder for good (after the launcher's checks).
    pub fn delete_project(&mut self, index: usize) -> Result<()> {
        check(unsafe { ffi::okay_launcher_delete_project(self.ptr, index as c_int) })
    }

    /// Open project `index` in the editor beside the launcher.
    pub fn open_project(&mut self, index: usize) -> Result<()> {
        check(unsafe { ffi::okay_launcher_open_project(self.ptr, index as c_int) })
    }

    pub fn versions(&self) -> Vec<Version> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_launcher_version_count(p) },
            |i, o| unsafe { ffi::okay_launcher_version(p, i, o) },
            |x: &ffi::okay_version_info| Version { version: text(x.version), source: text(x.source), last_used: x.last_used },
        )
    }
    /// Verify files of version `index`: `Ok(summary)` when every file is fine, `Err` with the summary when not.
    pub fn verify(&mut self, index: usize) -> Result<String> {
        check(unsafe { ffi::okay_launcher_verify_version(self.ptr, index as c_int) })?;
        Ok(self.message())
    }

    pub fn news(&self) -> Vec<NewsCard> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_launcher_news_count(p) },
            |i, o| unsafe { ffi::okay_launcher_news(p, i, o) },
            |x: &ffi::okay_news_info| NewsCard { title: text(x.title), line: text(x.line) },
        )
    }

    /// The shared sign-in: the username, or None when signed out.
    pub fn signed_in_as(&self) -> Option<String> {
        if unsafe { ffi::okay_launcher_signed_in(self.ptr) } == 1 {
            Some(text(unsafe { ffi::okay_launcher_username(self.ptr) }))
        } else {
            None
        }
    }

    /// A launcher.cfg setting (None = not set).
    pub fn setting(&self, key: &str) -> Option<String> {
        let k = cstr(key);
        take(unsafe { ffi::okay_launcher_setting_get(self.ptr, k.as_ptr()) })
    }
    /// Write a launcher.cfg setting under the lock the launcher and OkayConsole share; other lines stay as they were.
    pub fn set_setting(&mut self, key: &str, value: &str) -> Result<()> {
        let k = cstr(key);
        let v = cstr(value);
        check(unsafe { ffi::okay_launcher_setting_set(self.ptr, k.as_ptr(), v.as_ptr()) })
    }

    pub fn downloads(&self) -> Vec<Download> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_launcher_download_count(p) },
            |i, o| unsafe { ffi::okay_launcher_download(p, i, o) },
            |x: &ffi::okay_download_info| Download {
                id: x.id,
                title: text(x.title),
                status: text(x.status),
                fraction: x.fraction,
                received: 0,
                total: 0,
            },
        )
        .into_iter()
        .enumerate()
        .map(|(i, mut d)| {
            let (mut got, mut all) = (0i64, 0i64);
            if unsafe { ffi::okay_launcher_download_size(p, i as std::os::raw::c_int, &mut got, &mut all) } == 0 {
                d.received = got;
                d.total = all;
            }
            d
        })
        .collect()
    }
    pub fn add_download(&mut self, url: &str, title: &str) -> Result<i32> {
        let u = cstr(url);
        let t = cstr(title);
        match unsafe { ffi::okay_launcher_download_add(self.ptr, u.as_ptr(), t.as_ptr()) } {
            id if id >= 0 => Ok(id),
            _ => Err(Error::last(ffi::OKAY_ERR)),
        }
    }
    pub fn cancel_download(&mut self, id: i32) -> Result<()> {
        check(unsafe { ffi::okay_launcher_download_cancel(self.ptr, id) })
    }
    /// Once a frame: the queue starts what may start.
    pub fn pump_downloads(&mut self) {
        unsafe { ffi::okay_launcher_download_pump(self.ptr) }
    }

    /// Take the launcher's single-instance lock: false when another launcher is running.
    pub fn hold_instance(&mut self) -> Result<bool> {
        match unsafe { ffi::okay_launcher_hold_instance(self.ptr) } {
            1 => Ok(true),
            0 => Ok(false),
            code => Err(Error::last(code)),
        }
    }
    /// Ask the running launcher to come to the front.
    pub fn ask_show(&mut self) -> Result<()> {
        check(unsafe { ffi::okay_launcher_ask_show(self.ptr) })
    }
}

impl Drop for Launcher {
    fn drop(&mut self) {
        unsafe { ffi::okay_launcher_close(self.ptr) }
    }
}

/// A template a new project starts from (okayproj::Templates, the launcher's and the editor's list).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Template {
    pub title: String,
    pub blurb: String,
    /// One of the few shown first (3D Scene, 2D Scene, Empty).
    pub starter: bool,
}

/// Every template, in the launcher's order.
pub fn templates() -> Vec<Template> {
    let n = unsafe { ffi::okay_project_template_count() };
    (0..n)
        .filter_map(|i| {
            let mut t = ffi::okay_template_info { title: std::ptr::null(), blurb: std::ptr::null(), starter: 0 };
            if unsafe { ffi::okay_project_template(i, &mut t) } == ffi::OKAY_OK {
                Some(Template { title: text(t.title), blurb: text(t.blurb), starter: t.starter != 0 })
            } else {
                None
            }
        })
        .collect()
}
