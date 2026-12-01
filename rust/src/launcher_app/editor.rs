//! The Editor section: the current project opened with the editor's own state (okay_editor_open), its objects as a list
//! (`scene.hierarchy`), tap to select (`editor.select`), add and delete objects (`object.create` / `object.delete`), undo
//! and redo (`undo.undo` / `undo.redo`, `undo.history`) and save (`scene.save`): every action one Automation command of the
//! editor, with the editor's undo history. No editing is written again here. The full touch editor (the scene view, the
//! inspector) is a later round.

use crate::{json_string, Engine, Result};
use std::path::{Path, PathBuf};

/// One object in the list.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Row {
    pub id: String,
    pub name: String,
    /// How deep below the scene's top it is (0 = a root object).
    pub depth: usize,
}

/// The kinds "Add" offers (object.create's own names).
pub const ADD_KINDS: [(&str, &str); 5] =
    [("empty", "Empty"), ("cube", "Cube"), ("sphere", "Sphere"), ("camera", "Camera"), ("sprite", "Sprite")];

#[derive(Default)]
pub struct EditorView {
    engine: Option<Engine>,
    /// The open project's name and folder (None = an empty scene, no project).
    pub project: Option<(String, PathBuf)>,
    pub rows: Vec<Row>,
    pub selected: Option<String>,
    pub can_undo: bool,
    pub can_redo: bool,
    pub unsaved: bool,
    /// The last action's outcome in words.
    pub message: String,
}

impl EditorView {
    pub fn is_open(&self) -> bool {
        self.engine.is_some()
    }

    /// Open a project (its own scene), or with None an empty scene. The one open before is closed.
    pub fn open(&mut self, project: Option<(&str, &Path)>) -> Result<()> {
        self.engine = None;
        self.rows.clear();
        self.selected = None;
        let e = Engine::editor(project.map(|(_, d)| d), None)?;
        self.engine = Some(e);
        self.project = project.map(|(n, d)| (n.to_string(), d.to_path_buf()));
        self.message.clear();
        self.reload()
    }

    pub fn close(&mut self) {
        self.engine = None;
        self.project = None;
        self.rows.clear();
        self.selected = None;
    }

    fn run(&mut self, command: &str, args: &str) -> Result<crate::Answer> {
        match self.engine.as_mut() {
            Some(e) => e.automation(command, args)?.into_result(),
            None => Err(crate::Error { code: crate::ffi::OKAY_ERR_ARGUMENT, message: "No project is open.".into() }),
        }
    }

    /// Read the object list, the selection and the undo history again.
    pub fn reload(&mut self) -> Result<()> {
        let tree = self.run("scene.hierarchy", "{}")?;
        let mut rows = Vec::new();
        flatten(&tree, "data.objects", 0, &mut rows);
        self.rows = rows;
        let sel = self.run("editor.selection", "{}")?;
        self.selected = sel.text("data.primary").filter(|s| !s.is_empty() && s != "null");
        let h = self.run("undo.history", "{}")?;
        self.can_undo = h.number("data.canUndo") == Some(1.0);
        self.can_redo = h.number("data.canRedo") == Some(1.0);
        self.unsaved = h.number("data.unsaved") == Some(1.0);
        Ok(())
    }

    fn act(&mut self, command: &str, args: &str, done: &str) -> bool {
        let r = self.run(command, args);
        let ok = r.is_ok();
        self.message = match r {
            Ok(_) => done.to_string(),
            Err(e) => e.message,
        };
        if let Err(e) = self.reload() {
            self.message = e.message;
        }
        ok
    }

    /// Select an object by id (a tap on its row).
    pub fn select(&mut self, id: &str) -> bool {
        let args = format!("{{\"objects\":[{}]}}", json_string(id));
        let ok = self.act("editor.select", &args, "");
        self.message.clear();
        ok
    }
    /// Add an object of `kind` (object.create); it is selected.
    pub fn add(&mut self, kind: &str) -> bool {
        let label = ADD_KINDS.iter().find(|(k, _)| *k == kind).map(|(_, l)| *l).unwrap_or(kind);
        self.act("object.create", &format!("{{\"kind\":{}}}", json_string(kind)), &format!("Added a {}.", label.to_lowercase()))
    }
    /// Delete the selected object (and what is below it).
    pub fn delete_selected(&mut self) -> bool {
        let Some(id) = self.selected.clone() else {
            self.message = "Tap an object first.".into();
            return false;
        };
        let name = self.rows.iter().find(|r| r.id == id).map(|r| r.name.clone()).unwrap_or_default();
        self.act("object.delete", &format!("{{\"objects\":[{}]}}", json_string(&id)), &format!("Deleted {}.", name))
    }
    pub fn undo(&mut self) -> bool {
        self.act("undo.undo", "{}", "Undone.")
    }
    pub fn redo(&mut self) -> bool {
        self.act("undo.redo", "{}", "Redone.")
    }
    /// Save the scene into the project.
    pub fn save(&mut self) -> bool {
        self.act("scene.save", "{}", "Saved.")
    }
}

/// The tree under `path` (an array of {id, name, children}) as rows, depth first.
fn flatten(a: &crate::Answer, path: &str, depth: usize, out: &mut Vec<Row>) {
    for i in 0.. {
        let at = format!("{}.{}", path, i);
        let Some(id) = a.text(&format!("{}.id", at)) else { break };
        let name = a.text(&format!("{}.name", at)).unwrap_or_default();
        out.push(Row { id, name, depth });
        flatten(a, &format!("{}.children", at), depth + 1, out);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::Answer;

    #[test]
    fn a_tree_becomes_indented_rows() {
        let a = Answer {
            json: r#"{"ok":true,"data":{"objects":[{"id":"a","name":"Root","children":[{"id":"b","name":"Child","children":[]}]},{"id":"c","name":"Other","children":[]}]}}"#.into(),
        };
        let mut rows = Vec::new();
        flatten(&a, "data.objects", 0, &mut rows);
        let got: Vec<(&str, usize)> = rows.iter().map(|r| (r.name.as_str(), r.depth)).collect();
        assert_eq!(got, [("Root", 0), ("Child", 1), ("Other", 0)]);
    }

    #[test]
    fn nothing_open_says_so() {
        let mut v = EditorView::default();
        assert!(!v.is_open());
        assert!(!v.undo());
        assert_eq!(v.message, "No project is open.");
        assert!(!v.delete_selected());
        assert_eq!(v.message, "Tap an object first.");
    }
}
