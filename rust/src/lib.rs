//! `okay`: Rust programs that run on the OkaySpace engine, through the Engine C interface
//! (engine/include/okay/CApi/okay.h). Safe types over it: [`Engine`] (a scene in a window or headless, its objects, input and
//! the frame loop, and Automation commands by name), [`Ui`] (a window drawn by OkayUI, the engine's UI toolkit) and
//! [`Launcher`] (the launcher's library, projects, versions, news, settings and downloads, with the launcher's own rules), and
//! [`Account`] (sign-in, the profile, friends, notifications, Messages, the forums, the game server list, and the cloud:
//! projects backed up and games shared to test).
//!
//! Rust's standard library only (CLAUDE.md rule 19a). Every handle is used from the thread that made it: the types hold raw
//! pointers, so they are neither `Send` nor `Sync`. Written from the Rust Reference (FFI, `extern "C"`, `#[repr(C)]`), the
//! standard library's `std::ffi` documentation and the C header.

pub mod ffi;

mod account;
mod cloud;
mod engine;
mod forums;
mod launcher;
pub mod launcher_app;
mod market;
mod profile;
mod servers;
mod social;
mod ui;

pub use account::{Account, SharedHttp, Friend, HttpFn, HttpRequest, Invite, Notification, Profile, ProfileChanges};
pub use cloud::{share_code_of, CloudProject, CloudState, CloudStatus, CloudUsage, Keep, SharedGame, SyncReport};
pub use engine::{json_string, Answer, Engine, TileMapInfo};
pub use forums::{ForumPost, ForumSection, ForumThread};
pub use launcher::{templates, Download, Game, Launcher, NewsCard, Project, Template, Version};
pub use market::{market_kinds, Creator, MarketItem, MarketKind, Review, MARKET_SORTS, SHOWCASE_VIEWS};
pub use profile::{
    achievements, appearance, design_names, engine_version, notification_permission, online_status_label, open_app_settings,
    profile_colors, request_notification_permission, set_appearance, unlock_achievement, Activity, Appearance, Blocked, MyAchievements,
    Permission, Person, Playtime, Privacy, Reach, UnlockedAchievement,
};
pub use servers::{GameServer, Ping, ServerPlayer};
pub use social::{
    parse_reactions, report_reasons, utc_offset_seconds, voice, Chat, ChatMark, ChatMessage, EditVersion, Member, MessageKind, Receipt, ReportKind, Starred, REACTIONS,
};
pub use ui::{write_app_icon_png, DesignColor, Frame, Gesture, Hit, Icon, InputKind, Picture, Rgba, TextBox, TouchPull, Ui};

use std::ffi::{CStr, CString};
use std::fmt;
use std::os::raw::{c_char, c_int};

/// What failed, as the engine said it.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Error {
    /// The OKAY_ERR_* code ([`ErrorKind`] reads it).
    pub code: i32,
    /// The reason in plain words.
    pub message: String,
}

/// The kind of a failure.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ErrorKind {
    Failed,
    NotFound,
    Argument,
    Refused,
}

impl Error {
    pub fn kind(&self) -> ErrorKind {
        match self.code {
            ffi::OKAY_ERR_NOT_FOUND => ErrorKind::NotFound,
            ffi::OKAY_ERR_ARGUMENT => ErrorKind::Argument,
            ffi::OKAY_ERR_REFUSED => ErrorKind::Refused,
            _ => ErrorKind::Failed,
        }
    }
    /// The error the last failing call left (okay_last_error).
    pub(crate) fn last(code: c_int) -> Error {
        Error { code, message: text(unsafe { ffi::okay_last_error() }) }
    }
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{}", self.message)
    }
}

impl std::error::Error for Error {}

pub type Result<T> = std::result::Result<T, Error>;

/// The C interface's version (must be [`ffi::OKAY_CAPI_VERSION`]).
pub fn capi_version() -> i32 {
    unsafe { ffi::okay_capi_version() }
}

/// A Rust string as a C one. A NUL inside it (which C cannot carry) ends it there.
pub(crate) fn cstr(s: &str) -> CString {
    match CString::new(s) {
        Ok(c) => c,
        Err(e) => {
            let at = e.nul_position();
            CString::new(&s[..at]).unwrap_or_default()
        }
    }
}

/// A C string the engine owns, copied ("" for null; bad UTF-8 replaced).
pub(crate) fn text(p: *const c_char) -> String {
    if p.is_null() {
        return String::new();
    }
    unsafe { CStr::from_ptr(p) }.to_string_lossy().into_owned()
}

/// A C string the caller owns: copied, then freed with okay_string_free.
pub(crate) fn take(p: *mut c_char) -> Option<String> {
    if p.is_null() {
        return None;
    }
    let s = text(p);
    unsafe { ffi::okay_string_free(p) };
    Some(s)
}

/// OKAY_OK as `Ok(())`, anything else as the last error.
pub(crate) fn check(code: c_int) -> Result<()> {
    if code == ffi::OKAY_OK {
        Ok(())
    } else {
        Err(Error::last(code))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn cstr_cuts_at_an_inner_nul() {
        assert_eq!(cstr("abc").as_bytes(), b"abc");
        assert_eq!(cstr("ab\0cd").as_bytes(), b"ab");
        assert_eq!(cstr("").as_bytes(), b"");
    }

    #[test]
    fn text_of_null_is_empty() {
        assert_eq!(text(std::ptr::null()), "");
        assert!(take(std::ptr::null_mut()).is_none());
    }

    #[test]
    fn header_version_matches() {
        assert_eq!(capi_version(), ffi::OKAY_CAPI_VERSION);
    }

    #[test]
    fn error_kinds() {
        let e = Error { code: ffi::OKAY_ERR_REFUSED, message: "no".into() };
        assert_eq!(e.kind(), ErrorKind::Refused);
        assert_eq!(e.to_string(), "no");
        assert_eq!(Error { code: 99, message: String::new() }.kind(), ErrorKind::Failed);
    }
}
