//! The cloud through the engine's account (the engine's project sync and test sessions), against a fake Supabase server
//! (Account::set_http: no request leaves the process): a project backed up from one device and got on another, only changed
//! files moving, a conflict keeping both copies and settled, a game shared with a code, joined from its link by a friend,
//! reported, blocked and stopped. With OKAY_SHOT_DIR set, `phone_pictures` also draws Projects with cloud badges, the share
//! sheet with its code, Shared with me, the conflict dialog and Enter a code at iPhone size into that folder.
mod common;
use common::{field, turn};
use okay::{Account, CloudState, HttpRequest, Keep, Launcher};
use std::cell::RefCell;
use std::collections::{BTreeMap, BTreeSet};
use std::fs;
use std::path::{Path, PathBuf};
use std::rc::Rc;

const MAYA: &str = "11111111-1111-4111-8111-111111111111";
const SAM: &str = "22222222-2222-4222-8222-222222222222";
// header.payload.sig with the payload {"sub":<id>,"exp":4102444800} in base64url (a JWT's shape; the server never checks it)
const MAYA_TOKEN: &str = "eyJhbGciOiJub25lIn0.eyJzdWIiOiIxMTExMTExMS0xMTExLTQxMTEtODExMS0xMTExMTExMTExMTEiLCJleHAiOjQxMDI0NDQ4MDB9.sig";
const SAM_TOKEN: &str = "eyJhbGciOiJub25lIn0.eyJzdWIiOiIyMjIyMjIyMi0yMjIyLTQyMjItODIyMi0yMjIyMjIyMjIyMjIiLCJleHAiOjQxMDI0NDQ4MDB9.sig";

#[derive(Clone, Default)]
struct File {
    sha: String,
    size: i64,
    deleted: bool,
    rev: i64,
}

#[derive(Default)]
struct Project {
    owner: String,
    name: String,
    rev: i64,
    files: BTreeMap<String, File>,
}

#[derive(Default)]
struct Session {
    owner: String,
    project: String,
    title: String,
    code: String,
    access: String,
    rev: i64,
    revoked: bool,
    files: BTreeMap<String, File>,
    joined: BTreeSet<String>,
}

/// docs/sql/project_sync.sql and test_sessions.sql as the client sees them.
#[derive(Default)]
struct Server {
    projects: BTreeMap<String, Project>,
    blobs: BTreeMap<String, String>,
    sessions: BTreeMap<i64, Session>,
    uploads: usize,
    reports: Vec<String>,
    blocked: BTreeSet<String>,
    next_project: u32,
}

fn number(body: &str, key: &str) -> Option<i64> {
    let k = format!("\"{}\":", key);
    let at = body.find(&k)? + k.len();
    let digits: String = body[at..].chars().take_while(|c| c.is_ascii_digit() || *c == '-').collect();
    digits.parse().ok()
}

fn query<'a>(url: &'a str, key: &str) -> &'a str {
    let q = url.split_once('?').map(|(_, q)| q).unwrap_or("");
    q.split('&').find_map(|kv| kv.strip_prefix(&format!("{}=", key))).unwrap_or("")
}

fn answer(s: &mut Server, r: &HttpRequest) -> Option<(i32, String)> {
    let u = r.url.as_str();
    let auth = r.headers.join("\n");
    let me = if auth.contains(SAM_TOKEN) {
        SAM
    } else if auth.contains(MAYA_TOKEN) {
        MAYA
    } else {
        ""
    };
    if u.contains("/auth/v1/token?grant_type=password") {
        let sam = r.body.contains("sam@example.com");
        let (t, n) = if sam { (SAM_TOKEN, "sam") } else { (MAYA_TOKEN, "maya") };
        return Some((200, format!(r#"{{"access_token":"{}","refresh_token":"r","user":{{"user_metadata":{{"username":"{}"}}}}}}"#, t, n)));
    }
    let path = u.trim_start_matches("https://fake.supabase.test").split('?').next().unwrap_or("");
    if let Some(obj) = path.strip_prefix("/storage/v1/object/projects/") {
        if !obj.starts_with(&format!("{}/", me)) {
            return Some((403, r#"{"message":"row-level security"}"#.into()));
        }
        s.blobs.insert(obj.to_string(), r.body.clone());
        s.uploads += 1;
        return Some((200, format!(r#"{{"Key":"projects/{}"}}"#, obj)));
    }
    if let Some(obj) = path.strip_prefix("/storage/v1/object/authenticated/projects/") {
        let shared = s.sessions.values().any(|x| {
            !x.revoked && x.joined.contains(me) && x.files.values().any(|f| format!("{}/{}/{}", x.owner, x.project, f.sha) == obj)
        });
        return match s.blobs.get(obj) {
            Some(b) if obj.starts_with(&format!("{}/", me)) || shared => Some((200, b.clone())),
            _ => Some((400, r#"{"statusCode":"404"}"#.into())),
        };
    }
    match (path, r.method.as_str()) {
        ("/rest/v1/cloud_projects", "POST") => {
            s.next_project += 1;
            let id = format!("aaaaaaaa-0000-4000-8000-{:012}", s.next_project);
            let name = field(&r.body, "name").unwrap_or_default();
            s.projects.insert(id.clone(), Project { owner: me.into(), name, ..Default::default() });
            Some((201, format!(r#"[{{"id":"{}"}}]"#, id)))
        }
        ("/rest/v1/cloud_projects", _) => {
            let only = query(u, "id");
            let rows: Vec<String> = s
                .projects
                .iter()
                .filter(|(id, p)| p.owner == me && (only.is_empty() || only == format!("eq.{}", id)))
                .map(|(id, p)| format!(r#"{{"id":"{}","name":"{}","revision":{},"updated_at":"2026-12-01T10:00:00Z"}}"#, id, p.name, p.rev))
                .collect();
            Some((200, format!("[{}]", rows.join(","))))
        }
        ("/rest/v1/cloud_project_files", _) => {
            let pid = query(u, "project_id").trim_start_matches("eq.");
            let offset: usize = query(u, "offset").parse().unwrap_or(0);
            let mut rows = Vec::new();
            for (id, p) in s.projects.iter().filter(|(id, p)| p.owner == me && (pid.is_empty() || pid == id.as_str())) {
                let _ = id;
                for (fp, f) in &p.files {
                    if pid.is_empty() && f.deleted {
                        continue;
                    }
                    rows.push(format!(
                        r#"{{"path":"{}","sha256":"{}","size":{},"deleted":{},"revision":{},"device":""}}"#,
                        fp, f.sha, f.size, f.deleted, f.rev
                    ));
                }
            }
            Some((200, format!("[{}]", rows.into_iter().skip(offset).collect::<Vec<_>>().join(","))))
        }
        ("/rest/v1/rpc/project_commit", _) => {
            let pid = field(&r.body, "p_project").unwrap_or_default();
            let base = number(&r.body, "p_base_revision").unwrap_or(-1);
            let p = s.projects.get(&pid).filter(|p| p.owner == me)?;
            if p.rev != base {
                return Some((409, r#"{"message":"okay_rule:stale_revision"}"#.into()));
            }
            let next = p.rev + 1;
            let changes: Vec<String> = r.body.split("{\"path\":").skip(1).map(|c| format!("{{\"path\":{}", c)).collect();
            let mut files = p.files.clone();
            for c in changes {
                let fp = field(&c, "path").unwrap_or_default();
                if c.contains("\"deleted\":true") {
                    files.insert(fp, File { deleted: true, rev: next, ..Default::default() });
                    continue;
                }
                let sha = field(&c, "sha256").unwrap_or_default();
                if !s.blobs.contains_key(&format!("{}/{}/{}", me, pid, sha)) {
                    return Some((409, r#"{"message":"okay_rule:content_missing"}"#.into()));
                }
                files.insert(fp, File { sha, size: number(&c, "size").unwrap_or(0), deleted: false, rev: next });
            }
            let p = s.projects.get_mut(&pid)?;
            p.files = files;
            p.rev = next;
            Some((200, next.to_string()))
        }
        ("/rest/v1/rpc/test_session_publish", _) => {
            let pid = field(&r.body, "p_project").unwrap_or_default();
            let p = s.projects.get(&pid).filter(|p| p.owner == me)?;
            let id = 7 + s.sessions.len() as i64;
            let code = format!("QWER{}", 2340 + id).replace(['0', '1'], "Z");
            let files = p.files.iter().filter(|(_, f)| !f.deleted).map(|(k, f)| (k.clone(), f.clone())).collect();
            let sess = Session {
                owner: me.into(),
                project: pid,
                title: field(&r.body, "p_title").unwrap_or_default(),
                code: code.clone(),
                access: field(&r.body, "p_access").unwrap_or_default(),
                rev: p.rev,
                files,
                ..Default::default()
            };
            let rev = sess.rev;
            s.sessions.insert(id, sess);
            Some((200, format!(r#"{{"id":{},"code":"{}","revision":{},"expires_at":"2099-12-03T10:00:00Z"}}"#, id, code, rev)))
        }
        ("/rest/v1/rpc/test_session_join", _) => {
            let code = field(&r.body, "p_code").unwrap_or_default();
            for (id, x) in s.sessions.iter_mut() {
                if x.code == code && !x.revoked {
                    x.joined.insert(me.into());
                    return Some((
                        200,
                        format!(
                            r#"{{"id":{},"title":"{}","revision":{},"expires_at":"2099-12-03T10:00:00Z","owner_name":"maya"}}"#,
                            id, x.title, x.rev
                        ),
                    ));
                }
            }
            Some((200, "null".into()))
        }
        ("/rest/v1/rpc/test_session_revoke", _) => {
            let id = number(&r.body, "p_session").unwrap_or(0);
            match s.sessions.get_mut(&id) {
                Some(x) if x.owner == me && !x.revoked => {
                    x.revoked = true;
                    Some((200, "true".into()))
                }
                _ => Some((200, "false".into())),
            }
        }
        ("/rest/v1/test_sessions", _) => {
            let rows: Vec<String> = s
                .sessions
                .iter()
                .rev()
                .filter(|(_, x)| x.owner == me || x.joined.contains(me))
                .map(|(id, x)| {
                    format!(
                        r#"{{"id":{},"owner":"{}","project_id":"{}","revision":{},"title":"{}","code":"{}","access":"{}","created_at":"2026-12-01T10:00:00Z","expires_at":"2099-12-03T10:00:00Z","revoked_at":{}}}"#,
                        id,
                        x.owner,
                        x.project,
                        x.rev,
                        x.title,
                        x.code,
                        x.access,
                        if x.revoked { "\"2026-12-02T10:00:00Z\"" } else { "null" }
                    )
                })
                .collect();
            Some((200, format!("[{}]", rows.join(","))))
        }
        ("/rest/v1/test_session_files", _) => {
            let id: i64 = query(u, "session_id").trim_start_matches("eq.").parse().unwrap_or(0);
            let rows: Vec<String> = match s.sessions.get(&id) {
                Some(x) if !x.revoked && (x.owner == me || x.joined.contains(me)) => x
                    .files
                    .iter()
                    .map(|(p, f)| {
                        format!(
                            r#"{{"path":"{}","sha256":"{}","size":{},"object_path":"{}/{}/{}"}}"#,
                            p, f.sha, f.size, x.owner, x.project, f.sha
                        )
                    })
                    .collect(),
                _ => Vec::new(),
            };
            Some((200, format!("[{}]", rows.join(","))))
        }
        ("/rest/v1/reports", "POST") => {
            s.reports.push(r.body.clone());
            Some((201, String::new()))
        }
        ("/rest/v1/blocks", "POST") => {
            s.blocked.insert(field(&r.body, "blocked").unwrap_or_default());
            Some((201, String::new()))
        }
        ("/rest/v1/blocks", _) => {
            let rows: Vec<String> = s.blocked.iter().map(|b| format!(r#"{{"blocked":"{}","blocked_name":"maya"}}"#, b)).collect();
            Some((200, format!("[{}]", rows.join(","))))
        }
        ("/rest/v1/profiles", "GET") => Some((200, format!(r#"[{{"id":"{}","username":"maya","display_name":"Maya"}}]"#, me))),
        _ if r.method == "GET" => Some((200, "[]".into())),
        _ => Some((201, String::new())),
    }
}

/// One device: its data folder (with the launcher's account server files) and its signed-in account.
struct Device {
    data: PathBuf,
}

impl Device {
    fn new(tag: &str) -> Device {
        Device { data: common::data_folder("cloud", tag) }
    }
    fn account(&self, srv: &Rc<RefCell<Server>>, email: &str) -> Account {
        let s = srv.clone();
        let mut a = common::open_account(&self.data, &self.data.join("config"), move |r: &HttpRequest| answer(&mut s.borrow_mut(), r));
        a.sign_in(email, "pw-123").expect("sign in");
        a
    }
    fn project(&self, name: &str) -> PathBuf {
        let mut l = Launcher::open(Some(&self.data)).expect("launcher");
        l.create_project(name, Some("3D Scene")).expect("project")
    }
}

impl Drop for Device {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.data);
    }
}

fn write(p: &Path, s: &str) {
    fs::create_dir_all(p.parent().unwrap()).unwrap();
    fs::write(p, s).unwrap();
}

#[test]
fn back_up_get_elsewhere_and_settle_a_conflict() {
    let _t = turn();
    let srv = Rc::new(RefCell::new(Server::default()));
    let (pa, pb) = (Device::new("phone"), Device::new("pc"));
    let dir = pa.project("Moss Run");
    let mut a = pa.account(&srv, "maya@example.com");
    let mut b = pb.account(&srv, "maya@example.com");
    assert_eq!(a.cloud_status(&dir).unwrap().state, CloudState::NotBackedUp);

    let mut seen = Vec::new();
    let mut note = |d: i32, t: i32, _p: &str| seen.push((d, t));
    let (r, rep) = a.cloud_sync(&dir, "", Some(&mut note));
    r.unwrap();
    assert!(rep.ok && rep.uploaded >= 2 && rep.revision == 1);
    assert_eq!(seen.last().map(|x| x.0), Some(rep.uploaded));
    let st = a.cloud_status(&dir).unwrap();
    assert_eq!((st.state, st.revision, st.changes), (CloudState::Synced, 1, 0));
    let up = srv.borrow().uploads;
    write(&dir.join("Assets/notes.txt"), "level ideas\n");
    assert_eq!(a.cloud_status(&dir).unwrap().state, CloudState::Changes);
    let (r, rep) = a.cloud_sync(&dir, "", None);
    r.unwrap();
    assert_eq!((rep.uploaded, srv.borrow().uploads), (1, up + 1)); // only the changed file

    let usage = a.cloud_usage().unwrap();
    assert!(usage.bytes > 0 && usage.projects == 1 && usage.project_limit == 50);

    // the PC: Get from cloud
    let list = b.cloud_projects().unwrap();
    assert_eq!(list.len(), 1);
    assert_eq!(list[0].name, "Moss Run");
    let dir_b = b.cloud_download(&list[0].id, &pb.data.join("Projects"), None).unwrap();
    assert_eq!(fs::read_to_string(dir_b.join("Assets/notes.txt")).unwrap(), "level ideas\n");
    assert_eq!(b.cloud_status(&dir_b).unwrap().state, CloudState::Synced);

    // both edit the same file: both copies kept, the person picks
    write(&dir.join("Assets/notes.txt"), "phone version\n");
    write(&dir_b.join("Assets/notes.txt"), "pc version\n");
    b.cloud_sync(&dir_b, "", None).0.unwrap();
    let (r, rep) = a.cloud_sync(&dir, "", None);
    r.unwrap();
    assert_eq!(rep.conflicts, 1);
    assert_eq!(a.cloud_status(&dir).unwrap().state, CloudState::Conflict);
    let copies = a.cloud_conflicts(&dir);
    assert_eq!(copies.len(), 1);
    assert_eq!(okay::launcher_app::cloud::conflict_original(&copies[0]), "Assets/notes.txt");
    a.cloud_resolve(&dir, &copies[0], Keep::Both).unwrap();
    assert!(a.cloud_conflicts(&dir).is_empty());
    let kept: Vec<String> =
        fs::read_dir(dir.join("Assets")).unwrap().map(|e| e.unwrap().file_name().to_string_lossy().into_owned()).collect();
    assert!(kept.iter().any(|n| n.starts_with("notes-") && n.ends_with(".txt")), "{:?}", kept);
    assert_eq!(fs::read_to_string(dir.join("Assets/notes.txt")).unwrap(), "pc version\n");
    a.cloud_sync(&dir, "", None).0.unwrap();
    assert_eq!(a.cloud_status(&dir).unwrap().state, CloudState::Synced);
}

#[test]
fn share_join_report_block_and_stop() {
    let _t = turn();
    let srv = Rc::new(RefCell::new(Server::default()));
    let (pa, ps) = (Device::new("share_maya"), Device::new("share_sam"));
    let dir = pa.project("Moss Run");
    let mut a = pa.account(&srv, "maya@example.com");
    let mut sam = ps.account(&srv, "sam@example.com");
    let g = a.share_create(&dir, "Moss Run beta", "friends", 168).unwrap();
    assert_eq!(g.code.len(), 8);
    assert_eq!(g.link, format!("okay://play?code={}", g.code));
    assert!(g.mine && g.live);
    assert_eq!(okay::share_code_of(&format!(" {} ", g.code.to_lowercase())), Some(g.code.clone()));
    assert_eq!(okay::share_code_of("hello"), None);
    let (play, joined) = sam.share_join(&g.link, &ps.data.join("Shared games"), None).unwrap();
    assert!(play.join("ProjectSettings/project.okayproj").exists());
    assert_eq!((joined.id, joined.owner_name.as_str(), joined.owner_id.as_str()), (g.id, "maya", MAYA));
    let list = sam.shares().unwrap();
    assert_eq!(list.len(), 1);
    assert!(!list[0].mine);
    assert_eq!(list[0].owner_name, "maya"); // the sharer's public name
    sam.share_report(g.id, "spam", "").unwrap();
    assert!(srv.borrow().reports.last().unwrap().contains(MAYA));
    sam.share_block(g.id).unwrap();
    assert!(sam.shares().unwrap().is_empty());
    assert!(sam.share_stop(g.id).is_err());
    a.share_stop(g.id).unwrap();
    assert!(!a.shares().unwrap()[0].live);
    srv.borrow_mut().blocked.clear();
    assert!(sam.share_join(&g.code, &ps.data.join("Shared games"), None).is_err());
}

#[test]
fn phone_pictures() {
    let Ok(out) = std::env::var("OKAY_SHOT_DIR") else { return };
    let _t = turn();
    let out = PathBuf::from(out);
    fs::create_dir_all(&out).unwrap();
    // (picture, OKAY_APP_CLOUD steps)
    let shots: &[(&str, &str)] = &[
        ("cloud_projects", ""),
        ("cloud_projects_whole_page", ""),
        ("cloud_share_sheet", "share=1:0"),
        ("cloud_shared_with_me", "sheet=shared:0"),
        ("cloud_conflict", "sheet=conflicts:2"),
        ("cloud_join_code", "sheet=join"),
        ("cloud_backup_sheet", "sheet=project:0"),
        ("cloud_project_menu", "menu:2"),
    ];
    for (name, steps) in shots {
        let srv = Rc::new(RefCell::new(Server::default()));
        let (pa, pb, ps) =
            (Device::new(&format!("shot_{}", name)), Device::new(&format!("shot_{}_pc", name)), Device::new(&format!("shot_{}_sam", name)));
        // maya's phone: three projects (backed up; a conflict; only here), and a fourth only in the cloud
        let moss = pa.project("Moss Run");
        let kart = pa.project("Kart Rally");
        let _sky = pa.project("Sky Garden");
        let mut a = pa.account(&srv, "maya@example.com");
        let mut b = pb.account(&srv, "maya@example.com");
        a.cloud_sync(&moss, "", None).0.unwrap();
        a.cloud_sync(&kart, "", None).0.unwrap();
        let other = pb.project("Desert Maze");
        b.cloud_sync(&other, "", None).0.unwrap();
        let id = b.cloud_projects().unwrap().into_iter().find(|p| p.name == "Kart Rally").unwrap().id;
        let kart_b = b.cloud_download(&id, &pb.data.join("Elsewhere"), None).unwrap();
        write(&kart.join("Assets/track.txt"), "phone lap\n");
        write(&kart_b.join("Assets/track.txt"), "pc lap\n");
        b.cloud_sync(&kart_b, "", None).0.unwrap();
        a.cloud_sync(&kart, "", None).0.unwrap(); // a conflict now
                                                  // sam shares a game with maya; maya's own phone shares nothing yet
        let mut sam = ps.account(&srv, "sam@example.com");
        let sams = ps.project("Lava Jumper");
        let g = sam.share_create(&sams, "Lava Jumper test", "friends", 168).unwrap();
        a.share_join(&g.code, &pa.data.join("Shared games"), None).unwrap();
        // the joined copy is not one of maya's projects
        if name.starts_with("cloud_projects") {
            write(&moss.join("Assets/new.txt"), "x\n"); // a change waiting on Moss Run
        }
        std::env::set_var("OKAY_APP_CLOUD", steps);
        let shot = out.join(format!("{}.png", name));
        let data = pa.data.to_string_lossy().into_owned();
        let config = pa.data.join("config").to_string_lossy().into_owned();
        let args: Vec<String> = [
            "--data",
            &data,
            "--config",
            &config,
            "--page",
            "projects",
            "--size",
            if name.ends_with("whole_page") { "390x1900" } else { "390x844" },
            "--safe-area",
            "0,47,0,34",
            "--frame-time",
            "16",
            "--frames",
            "14",
            "--screenshot",
            &shot.to_string_lossy(),
        ]
        .iter()
        .map(|s| s.to_string())
        .collect();
        let mut r = okay::launcher_app::start_with_account(args, a).expect("start").expect("a window");
        while r.frame() {}
        std::env::remove_var("OKAY_APP_CLOUD");
        assert_eq!(r.code, 0);
        assert!(shot.exists(), "{}", shot.display());
    }
}
