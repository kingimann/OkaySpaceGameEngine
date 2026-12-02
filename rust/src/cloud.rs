//! The cloud through the engine (okay.h's okay_cloud_* and okay_share_*): projects backed up to the account and kept the same
//! on every device (okay::projectsync::ProjectSync: only changed files move, a file changed on two devices keeps both copies,
//! nothing is ever deleted), and games shared to test with a private code (okay::TestSessions). Every call is the engine's
//! C++ code (engine/src/CApi/Cloud.cpp); this file only carries values across, as social.rs does. [`Account::set_http`]
//! answers these requests too (tests answer as a fake server). The C declarations are here, beside their only user, so the
//! shared ffi.rs stays as it is; they follow the header word for word.

use crate::launcher::{list, zeroed_default};
use crate::{check, cstr, ffi, take, text, Account, Error, Result};
use std::os::raw::{c_char, c_int, c_void};
use std::path::{Path, PathBuf};

#[allow(non_camel_case_types)]
mod c {
    use crate::ffi::okay_account;
    use std::os::raw::{c_char, c_int, c_void};

    pub type okay_cloud_progress_fn = Option<unsafe extern "C" fn(user: *mut c_void, done: c_int, total: c_int, path: *const c_char)>;

    #[repr(C)]
    pub struct okay_cloud_status_info {
        pub state: c_int,
        pub project_id: *const c_char,
        pub revision: i64,
        pub changes: c_int,
        pub conflicts: c_int,
        pub queued: c_int,
    }
    #[repr(C)]
    pub struct okay_cloud_sync_info {
        pub ok: c_int,
        pub offline: c_int,
        pub revision: i64,
        pub uploaded: c_int,
        pub downloaded: c_int,
        pub deleted: c_int,
        pub trashed: c_int,
        pub merged: c_int,
        pub conflicts: c_int,
        pub skipped: c_int,
    }
    #[repr(C)]
    pub struct okay_cloud_project_info {
        pub id: *const c_char,
        pub name: *const c_char,
        pub revision: i64,
        pub updated: i64,
    }
    #[repr(C)]
    pub struct okay_cloud_usage_info {
        pub bytes: i64,
        pub project_bytes: i64,
        pub file_bytes: i64,
        pub projects: c_int,
        pub project_limit: c_int,
    }
    #[repr(C)]
    pub struct okay_share_info {
        pub id: i64,
        pub code: *const c_char,
        pub link: *const c_char,
        pub title: *const c_char,
        pub access: *const c_char,
        pub owner_id: *const c_char,
        pub owner_name: *const c_char,
        pub revision: i64,
        pub expires: i64,
        pub live: c_int,
        pub mine: c_int,
    }

    extern "C" {
        pub fn okay_cloud_status(a: *mut okay_account, dir: *const c_char, out: *mut okay_cloud_status_info) -> c_int;
        pub fn okay_cloud_sync(
            a: *mut okay_account,
            dir: *const c_char,
            name: *const c_char,
            progress: okay_cloud_progress_fn,
            user: *mut c_void,
            out: *mut okay_cloud_sync_info,
        ) -> c_int;
        pub fn okay_cloud_projects_refresh(a: *mut okay_account) -> c_int;
        pub fn okay_cloud_project_count(a: *mut okay_account) -> c_int;
        pub fn okay_cloud_project(a: *mut okay_account, index: c_int, out: *mut okay_cloud_project_info) -> c_int;
        pub fn okay_cloud_download(
            a: *mut okay_account,
            id: *const c_char,
            parent: *const c_char,
            progress: okay_cloud_progress_fn,
            user: *mut c_void,
        ) -> *mut c_char;
        pub fn okay_cloud_usage(a: *mut okay_account, out: *mut okay_cloud_usage_info) -> c_int;
        pub fn okay_cloud_conflicts(a: *mut okay_account, dir: *const c_char) -> *mut c_char;
        pub fn okay_cloud_resolve(a: *mut okay_account, dir: *const c_char, copy: *const c_char, keep: c_int) -> c_int;
        pub fn okay_share_create(
            a: *mut okay_account,
            dir: *const c_char,
            title: *const c_char,
            access: *const c_char,
            hours: c_int,
            out: *mut okay_share_info,
        ) -> c_int;
        pub fn okay_share_refresh(a: *mut okay_account) -> c_int;
        pub fn okay_share_count(a: *mut okay_account) -> c_int;
        pub fn okay_share(a: *mut okay_account, index: c_int, out: *mut okay_share_info) -> c_int;
        pub fn okay_share_stop(a: *mut okay_account, id: i64) -> c_int;
        pub fn okay_share_code_of(text: *const c_char) -> *mut c_char;
        pub fn okay_share_join(
            a: *mut okay_account,
            code: *const c_char,
            parent: *const c_char,
            progress: okay_cloud_progress_fn,
            user: *mut c_void,
            out: *mut okay_share_info,
        ) -> *mut c_char;
        pub fn okay_share_report(a: *mut okay_account, id: i64, reason: *const c_char, note: *const c_char) -> c_int;
        pub fn okay_share_block(a: *mut okay_account, id: i64) -> c_int;
    }
}

zeroed_default!(
    c::okay_cloud_status_info,
    c::okay_cloud_sync_info,
    c::okay_cloud_project_info,
    c::okay_cloud_usage_info,
    c::okay_share_info
);

/// Where a project folder stands with the cloud (read on this device only).
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum CloudState {
    /// Not linked to a cloud project.
    #[default]
    NotBackedUp,
    /// Nothing changed here since the last sync.
    Synced,
    /// Changes here wait to go up (or an offline queue waits).
    Changes,
    /// Conflict copies are in the folder: the person chooses which version to keep.
    Conflict,
}

/// What a project folder says about its sync.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct CloudStatus {
    pub state: CloudState,
    pub project_id: String,
    /// The revision the last sync agreed on (0 = never synced).
    pub revision: i64,
    /// Files changed here since then.
    pub changes: i32,
    pub conflicts: i32,
    /// A sync was cut off or the device was offline: the changes wait.
    pub queued: bool,
}

/// What one sync did.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct SyncReport {
    pub ok: bool,
    /// No answer from the server: nothing was lost, the changes wait.
    pub offline: bool,
    pub revision: i64,
    pub uploaded: i32,
    pub downloaded: i32,
    pub deleted: i32,
    pub trashed: i32,
    pub merged: i32,
    pub conflicts: i32,
    pub skipped: i32,
}

/// One of my cloud projects.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct CloudProject {
    pub id: String,
    pub name: String,
    pub revision: i64,
    /// Unix seconds.
    pub updated: i64,
}

/// The storage used and the server's limits.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct CloudUsage {
    pub bytes: i64,
    pub project_bytes: i64,
    pub file_bytes: i64,
    pub projects: i32,
    pub project_limit: i32,
}

/// Which version of a conflicted file to keep.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Keep {
    /// The version under the real name (it came from the other device).
    Other,
    /// This device's copy takes the real name.
    Mine,
    /// Both stay: the copy becomes "name-<device>.ext".
    Both,
}

/// A game shared to test: mine, or shared with me.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct SharedGame {
    pub id: i64,
    pub code: String,
    /// "okay://play?code=ABCD2345".
    pub link: String,
    pub title: String,
    /// "friends" or "code".
    pub access: String,
    pub owner_id: String,
    pub owner_name: String,
    pub revision: i64,
    /// Unix seconds.
    pub expires: i64,
    /// Neither stopped nor expired.
    pub live: bool,
    pub mine: bool,
}

fn share_of(i: &c::okay_share_info) -> SharedGame {
    SharedGame {
        id: i.id,
        code: text(i.code),
        link: text(i.link),
        title: text(i.title),
        access: text(i.access),
        owner_id: text(i.owner_id),
        owner_name: text(i.owner_name),
        revision: i.revision,
        expires: i.expires,
        live: i.live != 0,
        mine: i.mine != 0,
    }
}

/// A progress function: (done, total, path).
pub type Progress<'a> = &'a mut dyn FnMut(i32, i32, &str);

unsafe extern "C" fn progress_tramp(user: *mut c_void, done: c_int, total: c_int, path: *const c_char) {
    let f = &mut *(user as *mut Progress);
    let p = text(path);
    let _ = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| f(done, total, &p)));
}

fn with_progress<R>(progress: Option<Progress>, call: impl FnOnce(c::okay_cloud_progress_fn, *mut c_void) -> R) -> R {
    match progress {
        Some(mut p) => call(Some(progress_tramp), &mut p as *mut Progress as *mut c_void),
        None => call(None, std::ptr::null_mut()),
    }
}

fn path_c(p: &Path) -> std::ffi::CString {
    cstr(&p.to_string_lossy())
}

/// The code in what a person typed or tapped (a code, "abcd-2345", or an okay://play link); None when there is none.
pub fn share_code_of(s: &str) -> Option<String> {
    let t = cstr(s);
    take(unsafe { c::okay_share_code_of(t.as_ptr()) })
}

impl Account {
    /// Where a project folder stands with the cloud, without asking the server.
    pub fn cloud_status(&mut self, dir: &Path) -> Result<CloudStatus> {
        let d = path_c(dir);
        let mut i = c::okay_cloud_status_info::default();
        check(unsafe { c::okay_cloud_status(self.ptr, d.as_ptr(), &mut i) })?;
        let state = match i.state {
            1 => CloudState::Synced,
            2 => CloudState::Changes,
            3 => CloudState::Conflict,
            _ => CloudState::NotBackedUp,
        };
        Ok(CloudStatus {
            state,
            project_id: text(i.project_id),
            revision: i.revision,
            changes: i.changes,
            conflicts: i.conflicts,
            queued: i.queued != 0,
        })
    }

    /// Back up now (a new cloud project called `name` when the folder is not one yet; "" = the folder's name), then sync.
    /// The report comes back even when it failed (offline: `offline` is set and nothing was lost).
    pub fn cloud_sync(&mut self, dir: &Path, name: &str, progress: Option<Progress>) -> (Result<()>, SyncReport) {
        let (d, n) = (path_c(dir), cstr(name));
        let mut i = c::okay_cloud_sync_info::default();
        let code = with_progress(progress, |f, u| unsafe { c::okay_cloud_sync(self.ptr, d.as_ptr(), n.as_ptr(), f, u, &mut i) });
        let r = SyncReport {
            ok: i.ok != 0,
            offline: i.offline != 0,
            revision: i.revision,
            uploaded: i.uploaded,
            downloaded: i.downloaded,
            deleted: i.deleted,
            trashed: i.trashed,
            merged: i.merged,
            conflicts: i.conflicts,
            skipped: i.skipped,
        };
        (check(code), r)
    }

    /// My cloud projects, most recently changed first.
    pub fn cloud_projects(&mut self) -> Result<Vec<CloudProject>> {
        check(unsafe { c::okay_cloud_projects_refresh(self.ptr) })?;
        let n = unsafe { c::okay_cloud_project_count(self.ptr) };
        Ok(list(
            n,
            |i, info: &mut c::okay_cloud_project_info| unsafe { c::okay_cloud_project(self.ptr, i, info) },
            |i| CloudProject { id: text(i.id), name: text(i.name), revision: i.revision, updated: i.updated },
        ))
    }

    /// Get from cloud: a new folder in `parent` filled with the project's files. Its path.
    pub fn cloud_download(&mut self, project_id: &str, parent: &Path, progress: Option<Progress>) -> Result<PathBuf> {
        let (id, p) = (cstr(project_id), path_c(parent));
        let out = with_progress(progress, |f, u| unsafe { c::okay_cloud_download(self.ptr, id.as_ptr(), p.as_ptr(), f, u) });
        take(out).map(PathBuf::from).ok_or_else(|| Error::last(ffi::OKAY_ERR))
    }

    /// The storage used and the server's limits.
    pub fn cloud_usage(&mut self) -> Result<CloudUsage> {
        let mut i = c::okay_cloud_usage_info::default();
        check(unsafe { c::okay_cloud_usage(self.ptr, &mut i) })?;
        Ok(CloudUsage {
            bytes: i.bytes,
            project_bytes: i.project_bytes,
            file_bytes: i.file_bytes,
            projects: i.projects,
            project_limit: i.project_limit,
        })
    }

    /// The conflict copies in a folder ("Assets/notes.conflict-phone-3fa2.txt"...).
    pub fn cloud_conflicts(&mut self, dir: &Path) -> Vec<String> {
        let d = path_c(dir);
        take(unsafe { c::okay_cloud_conflicts(self.ptr, d.as_ptr()) })
            .map(|s| s.lines().filter(|l| !l.is_empty()).map(str::to_string).collect())
            .unwrap_or_default()
    }

    /// Settle one conflict copy (what goes is moved to the project's trash, never deleted).
    pub fn cloud_resolve(&mut self, dir: &Path, copy: &str, keep: Keep) -> Result<()> {
        let (d, cp) = (path_c(dir), cstr(copy));
        let k = match keep {
            Keep::Other => 0,
            Keep::Mine => 1,
            Keep::Both => 2,
        };
        check(unsafe { c::okay_cloud_resolve(self.ptr, d.as_ptr(), cp.as_ptr(), k) })
    }

    /// Share a project to test: backed up first, then that revision gets a private code. `access` "friends" or "code";
    /// `hours` 1..720.
    pub fn share_create(&mut self, dir: &Path, title: &str, access: &str, hours: i32) -> Result<SharedGame> {
        let (d, t, a) = (path_c(dir), cstr(title), cstr(access));
        let mut i = c::okay_share_info::default();
        check(unsafe { c::okay_share_create(self.ptr, d.as_ptr(), t.as_ptr(), a.as_ptr(), hours, &mut i) })?;
        Ok(share_of(&i))
    }

    /// Mine and those shared with me, newest first (people I blocked left out).
    pub fn shares(&mut self) -> Result<Vec<SharedGame>> {
        check(unsafe { c::okay_share_refresh(self.ptr) })?;
        let n = unsafe { c::okay_share_count(self.ptr) };
        Ok(list(n, |i, info: &mut c::okay_share_info| unsafe { c::okay_share(self.ptr, i, info) }, share_of))
    }

    /// Stop sharing now.
    pub fn share_stop(&mut self, id: i64) -> Result<()> {
        check(unsafe { c::okay_share_stop(self.ptr, id) })
    }

    /// Join with a code or link and download the game into a new folder in `parent`: the folder and the shared game.
    pub fn share_join(&mut self, code_or_link: &str, parent: &Path, progress: Option<Progress>) -> Result<(PathBuf, SharedGame)> {
        let (cd, p) = (cstr(code_or_link), path_c(parent));
        let mut i = c::okay_share_info::default();
        let out = with_progress(progress, |f, u| unsafe { c::okay_share_join(self.ptr, cd.as_ptr(), p.as_ptr(), f, u, &mut i) });
        match take(out) {
            Some(dir) => Ok((PathBuf::from(dir), share_of(&i))),
            None => Err(Error::last(ffi::OKAY_ERR)),
        }
    }

    /// Report a shared game to the moderators (the person who shared it, with the code and title in the note).
    pub fn share_report(&mut self, id: i64, reason: &str, note: &str) -> Result<()> {
        let (r, n) = (cstr(reason), cstr(note));
        check(unsafe { c::okay_share_report(self.ptr, id, r.as_ptr(), n.as_ptr()) })
    }

    /// Block the person who shared a game: their shares leave the list.
    pub fn share_block(&mut self, id: i64) -> Result<()> {
        check(unsafe { c::okay_share_block(self.ptr, id) })
    }
}
