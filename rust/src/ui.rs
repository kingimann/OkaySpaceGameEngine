//! [`Ui`]: a window drawn by OkayUI, the engine's own UI toolkit (okay_ui_* in okay.h).

use crate::{check, cstr, ffi, text, Error, Result};
use std::any::Any;
use std::os::raw::{c_float, c_int, c_void};
use std::panic::{catch_unwind, resume_unwind, AssertUnwindSafe};
use std::path::Path;

/// A colour packed as OkayUI takes it: 0xAABBGGRR (bytes R, G, B, A in memory).
#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub struct Rgba(pub u32);

impl Rgba {
    pub const fn rgb(r: u8, g: u8, b: u8) -> Rgba {
        Rgba::rgba(r, g, b, 255)
    }
    #[allow(clippy::self_named_constructors)]
    pub const fn rgba(r: u8, g: u8, b: u8, a: u8) -> Rgba {
        Rgba((r as u32) | ((g as u32) << 8) | ((b as u32) << 16) | ((a as u32) << 24))
    }
    pub fn parts(self) -> (u8, u8, u8, u8) {
        (self.0 as u8, (self.0 >> 8) as u8, (self.0 >> 16) as u8, (self.0 >> 24) as u8)
    }
    /// The same colour with alpha `a` (0..1 of its own).
    pub fn alpha(self, a: f32) -> Rgba {
        let (r, g, b, al) = self.parts();
        Rgba::rgba(r, g, b, (al as f32 * a.clamp(0.0, 1.0)).round() as u8)
    }
    /// `t` of the way from this colour to `o` (alpha too).
    pub fn mix(self, o: Rgba, t: f32) -> Rgba {
        let t = t.clamp(0.0, 1.0);
        let (a, b) = (self.parts(), o.parts());
        let m = |x: u8, y: u8| (x as f32 + (y as f32 - x as f32) * t).round() as u8;
        Rgba::rgba(m(a.0, b.0), m(a.1, b.1), m(a.2, b.2), m(a.3, b.3))
    }
}

/// The design's colours by name (okay_ui_color): the person's design, as the launcher and the editor draw.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(i32)]
pub enum DesignColor {
    Page = 0,
    Surface,
    Elevated,
    Sunken,
    Control,
    ControlHover,
    ControlPressed,
    Field,
    Line,
    Text,
    TextDim,
    TextFaint,
    Accent,
    AccentHover,
    OnAccent,
    Success,
    Warning,
    Danger,
    Selection,
    Ink,
}

/// The shared drawn icons (okay_ui_icon; shared/HierarchyPanelModel.hpp draws them for the editor and the app).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(i32)]
pub enum Icon {
    Home = 0,
    Gamepad,
    Folder,
    Pencil,
    Person,
    Friends,
    Plus,
    Play,
    Gear,
    Bell,
    Search,
    ChevronLeft,
    ChevronRight,
    Undo,
    Redo,
    Trash,
    Save,
    Info,
    SignOut,
    Device,
    Check,
    Close,
    Sparkle,
    ArrowUp,
    Cube,
    Sphere,
    Camera,
    Empty,
    Sprite,
    Light,
    Audio,
    Text,
    Refresh,
    More,
    External,
    Chat,
    Server,
    Forum,
    Flag,
    Block,
    Menu,
    Eye,
    EyeOff,
    ArrowDown,
    Star,
    Pin,
    Lock,
    Link,
    Share,
}

/// What a hit area saw this frame (okay_ui_hit).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Hit {
    /// Tapped or clicked (released over it; a drag that scrolled is not a tap).
    pub pressed: bool,
    pub hovered: bool,
    /// Held down now.
    pub held: bool,
}

/// A window with OkayUI over it. Dropping it closes the window.
pub struct Ui {
    ptr: *mut ffi::okay_ui,
}

/// What a text box holds, for the keyboard a phone shows and how it is drawn.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum InputKind {
    Text,
    Email,
    Password,
}

/// A finger pulling a scrolling area down past its top: how far (points), still down, or let go this frame.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct TouchPull {
    pub distance: f32,
    pub held: bool,
    pub released: bool,
}

/// A text box's text, kept between frames: a fixed-size buffer OkayUI edits in place (okay_ui_input).
#[derive(Clone, Debug)]
pub struct TextBox {
    buf: Vec<u8>,
}

impl TextBox {
    /// An empty box that holds up to `cap - 1` bytes of UTF-8.
    pub fn new(cap: usize) -> TextBox {
        TextBox { buf: vec![0u8; cap.max(2)] }
    }
    /// A box holding `s` (cut to fit, at a whole character).
    pub fn with(cap: usize, s: &str) -> TextBox {
        let mut b = TextBox::new(cap);
        b.set(s);
        b
    }
    /// The text now.
    pub fn text(&self) -> String {
        let end = self.buf.iter().position(|&c| c == 0).unwrap_or(self.buf.len());
        String::from_utf8_lossy(&self.buf[..end]).into_owned()
    }
    pub fn set(&mut self, s: &str) {
        let mut n = s.len().min(self.buf.len() - 1);
        while n > 0 && !s.is_char_boundary(n) {
            n -= 1;
        }
        self.buf.iter_mut().for_each(|c| *c = 0);
        self.buf[..n].copy_from_slice(&s.as_bytes()[..n]);
    }
    pub fn clear(&mut self) {
        self.set("");
    }
    pub fn is_empty(&self) -> bool {
        self.buf[0] == 0
    }
}

/// What [`Frame::image`] draws.
#[derive(Clone, Copy, Debug)]
pub enum Picture<'a> {
    /// The caller's RGBA pixels (`width` x `height`), kept as a texture under `key` and uploaded again only when `version`
    /// changes; `rgba` empty = the picture already uploaded at `version`.
    Pixels { key: &'a str, rgba: &'a [u32], width: i32, height: i32, version: u32 },
    /// A picture file (PNG, JPEG, ...): its path.
    File(&'a str),
}

/// One frame's drawing: the OkayUI calls a page makes. Only valid inside [`Ui::frame`].
pub struct Frame {
    /// The window's size in pixels this frame.
    pub width: f32,
    pub height: f32,
}

impl Ui {
    /// Open a window (None of a display: an error that says so).
    pub fn open(title: &str, width: i32, height: i32) -> Result<Ui> {
        let t = cstr(title);
        let ptr = unsafe { ffi::okay_ui_open(t.as_ptr(), width, height) };
        if ptr.is_null() {
            Err(Error::last(ffi::OKAY_ERR))
        } else {
            Ok(Ui { ptr })
        }
    }

    /// Draw one frame with `draw`. `Ok(false)` once the window was closed (nothing drawn). A panic in `draw` ends the frame
    /// and carries on after it (it never crosses into the engine).
    pub fn frame<F: FnMut(&mut Frame)>(&mut self, draw: F) -> Result<bool> {
        struct Ctx<F> {
            draw: F,
            panic: Option<Box<dyn Any + Send>>,
        }
        unsafe extern "C" fn tramp<F: FnMut(&mut Frame)>(_: *mut ffi::okay_ui, w: c_float, h: c_float, user: *mut c_void) {
            let ctx = &mut *(user as *mut Ctx<F>);
            if ctx.panic.is_some() {
                return;
            }
            let d = &mut ctx.draw;
            let mut f = Frame { width: w, height: h };
            if let Err(p) = catch_unwind(AssertUnwindSafe(|| d(&mut f))) {
                ctx.panic = Some(p);
            }
        }
        let mut ctx = Ctx { draw, panic: None };
        let r = unsafe { ffi::okay_ui_frame(self.ptr, Some(tramp::<F>), &mut ctx as *mut Ctx<F> as *mut c_void) };
        if let Some(p) = ctx.panic.take() {
            resume_unwind(p);
        }
        match r {
            1 => Ok(true),
            0 => Ok(false),
            code => Err(Error::last(code)),
        }
    }

    /// The last frame as a PNG file.
    pub fn save_png(&mut self, path: &Path) -> Result<()> {
        let p = cstr(&path.to_string_lossy());
        check(unsafe { ffi::okay_ui_save_png(self.ptr, p.as_ptr()) })
    }

    /// Lay the window out as a phone with these insets (points: left, top, right, bottom), over what the platform says.
    pub fn set_safe_area(&mut self, insets: [f32; 4]) {
        unsafe { ffi::okay_ui_set_safe_area(insets[0], insets[1], insets[2], insets[3]) }
    }

    /// Lay the window out as if the on-screen keyboard covered `bottom` points (a phone's keyboard tried on a desktop).
    pub fn set_keyboard_inset(&mut self, bottom: f32) {
        unsafe { ffi::okay_ui_set_keyboard_inset(bottom) }
    }
    pub fn set_title(&mut self, title: &str) {
        let t = cstr(title);
        unsafe { ffi::okay_ui_set_title(self.ptr, t.as_ptr()) }
    }
}

/// The OkaySpace app icon (`icon` true: the ringed planet, square and opaque) or the launch screen (false: the app's page colour
/// with the icon centred) as a `width` x `height` PNG file (okay_ui_write_app_icon_png), for the iOS and Android packers.
pub fn write_app_icon_png(path: &Path, width: i32, height: i32, icon: bool) -> Result<()> {
    let p = cstr(&path.to_string_lossy());
    check(unsafe { ffi::okay_ui_write_app_icon_png(p.as_ptr(), width, height, icon as c_int) })
}

impl Drop for Ui {
    fn drop(&mut self) {
        unsafe { ffi::okay_ui_close(self.ptr) }
    }
}

/// The fingers and gestures of one frame ([`Frame::gesture`]).
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Gesture {
    pub fingers: u32,
    /// Two fingers are down.
    pub pinch: bool,
    /// Their spread now over the last frame's (1 = no change).
    pub pinch_delta: f32,
    /// The point between them.
    pub center: (f32, f32),
    pub double_tap: bool,
    /// The mouse wheel (a desktop's zoom).
    pub wheel: f32,
    /// The right or middle mouse button is held (a desktop's pan).
    pub alt_held: bool,
}

impl Frame {
    #[allow(clippy::too_many_arguments)]
    /// A panel filled with the design's colour over (x, y, w, h); `raised` uses the raised surface. `body` draws inside it.
    pub fn panel<F: FnOnce(&mut Frame)>(&mut self, id: &str, x: f32, y: f32, w: f32, h: f32, raised: bool, body: F) {
        let i = cstr(id);
        if unsafe { ffi::okay_ui_panel_begin(i.as_ptr(), x, y, w, h, raised as c_int) } == 1 {
            body(self);
        }
        unsafe { ffi::okay_ui_panel_end() };
    }
    /// A panel over the ones drawn before it, filled with `fill` (any alpha: the dim behind a sheet). `body` draws inside it.
    #[allow(clippy::too_many_arguments)]
    pub fn layer<F: FnOnce(&mut Frame)>(&mut self, id: &str, x: f32, y: f32, w: f32, h: f32, fill: Rgba, body: F) {
        let i = cstr(id);
        if unsafe { ffi::okay_ui_layer_begin(i.as_ptr(), x, y, w, h, fill.0) } == 1 {
            body(self);
        }
        unsafe { ffi::okay_ui_panel_end() };
    }
    /// A scrolling area `w` x `h` (0 = the rest of the panel).
    pub fn scroll<F: FnOnce(&mut Frame)>(&mut self, id: &str, w: f32, h: f32, body: F) {
        let i = cstr(id);
        if unsafe { ffi::okay_ui_child_begin(i.as_ptr(), w, h) } == 1 {
            body(self);
        }
        unsafe { ffi::okay_ui_child_end() };
    }
    /// Draw `body` with `id` pushed, so repeated labels ("Play" on every row) stay apart.
    pub fn with_id<F: FnOnce(&mut Frame)>(&mut self, id: i32, body: F) {
        unsafe { ffi::okay_ui_push_id(id) };
        body(self);
        unsafe { ffi::okay_ui_pop_id() };
    }
    pub fn text(&mut self, s: &str) {
        let c = cstr(s);
        unsafe { ffi::okay_ui_text(c.as_ptr()) }
    }
    pub fn text_dim(&mut self, s: &str) {
        let c = cstr(s);
        unsafe { ffi::okay_ui_text_dim(c.as_ptr()) }
    }
    pub fn text_wrapped(&mut self, s: &str) {
        let c = cstr(s);
        unsafe { ffi::okay_ui_text_wrapped(c.as_ptr()) }
    }
    pub fn heading(&mut self, s: &str) {
        let c = cstr(s);
        unsafe { ffi::okay_ui_heading(c.as_ptr()) }
    }
    /// True when clicked.
    pub fn button(&mut self, label: &str) -> bool {
        let c = cstr(label);
        unsafe { ffi::okay_ui_button(c.as_ptr()) == 1 }
    }
    /// A row that can be selected; true when clicked.
    pub fn selectable(&mut self, label: &str, selected: bool) -> bool {
        let c = cstr(label);
        unsafe { ffi::okay_ui_selectable(c.as_ptr(), selected as c_int) == 1 }
    }
    pub fn same_line(&mut self) {
        unsafe { ffi::okay_ui_same_line() }
    }
    pub fn separator(&mut self) {
        unsafe { ffi::okay_ui_separator() }
    }
    pub fn spacing(&mut self, h: f32) {
        unsafe { ffi::okay_ui_spacing(h) }
    }

    /// Move the left edge right by `w` (a side margin) until [`Frame::unindent`].
    pub fn indent(&mut self, w: f32) {
        unsafe { ffi::okay_ui_indent(w) }
    }
    pub fn unindent(&mut self, w: f32) {
        unsafe { ffi::okay_ui_unindent(w) }
    }
    /// A button `w` x `h` (w < 0 = the whole width, 0 = fit the label); for touch, h >= 44. True when pressed.
    pub fn button_sized(&mut self, label: &str, w: f32, h: f32) -> bool {
        let c = cstr(label);
        unsafe { ffi::okay_ui_button_sized(c.as_ptr(), w, h) == 1 }
    }
    /// A card the width of the column: a picture `art_h` high (`art` = a game's scene path: its cover, else the launcher's
    /// no-cover art), the title, a small dimmed line and a full-width button. True when the button was pressed.
    pub fn card(&mut self, id: &str, title: &str, line: Option<&str>, art: Option<&str>, art_h: f32, button: Option<&str>) -> bool {
        let (i, t) = (cstr(id), cstr(title));
        let l = line.map(cstr);
        let a = art.map(cstr);
        let b = button.map(cstr);
        let p = |c: &Option<std::ffi::CString>| c.as_ref().map_or(std::ptr::null(), |c| c.as_ptr());
        unsafe { ffi::okay_ui_card(i.as_ptr(), t.as_ptr(), p(&l), p(&a), art_h, p(&b)) == 1 }
    }
    /// The next [`Frame::input`]'s width (once).
    pub fn next_width(&mut self, w: f32) {
        unsafe { ffi::okay_ui_next_width(w) }
    }
    /// A text box the width of the column; `id` ("##email") keeps boxes apart, `hint` shows while it is empty and `password`
    /// shows dots. True on a frame the text changed.
    pub fn input(&mut self, id: &str, hint: &str, b: &mut TextBox, password: bool) -> bool {
        let (i, h) = (cstr(id), cstr(hint));
        let flags = if password { ffi::OKAY_UI_INPUT_PASSWORD } else { 0 };
        unsafe {
            ffi::okay_ui_input(i.as_ptr(), h.as_ptr(), b.buf.as_mut_ptr() as *mut std::os::raw::c_char, b.buf.len() as c_int, flags) == 1
        }
    }
    /// Like [`Frame::input`], for an email address: phones show their email keyboard (with @), no capitals or autocorrect.
    pub fn input_email(&mut self, id: &str, hint: &str, b: &mut TextBox) -> bool {
        let (i, h) = (cstr(id), cstr(hint));
        unsafe {
            ffi::okay_ui_input(
                i.as_ptr(),
                h.as_ptr(),
                b.buf.as_mut_ptr() as *mut std::os::raw::c_char,
                b.buf.len() as c_int,
                ffi::OKAY_UI_INPUT_EMAIL,
            ) == 1
        }
    }
    /// A text box of a form (`kind`: plain, an email address or a password) whose Return key (a phone keyboard's Next or Go)
    /// is reported: true on the frame it was pressed in this box.
    pub fn input_submit(&mut self, id: &str, hint: &str, b: &mut TextBox, kind: InputKind) -> bool {
        let (i, h) = (cstr(id), cstr(hint));
        let flags = ffi::OKAY_UI_INPUT_SUBMIT
            | match kind {
                InputKind::Text => 0,
                InputKind::Email => ffi::OKAY_UI_INPUT_EMAIL,
                InputKind::Password => ffi::OKAY_UI_INPUT_PASSWORD,
            };
        unsafe {
            ffi::okay_ui_input(i.as_ptr(), h.as_ptr(), b.buf.as_mut_ptr() as *mut std::os::raw::c_char, b.buf.len() as c_int, flags) == 2
        }
    }
    /// The next text box drawn takes the keyboard (Return in one box moves on to the next).
    pub fn focus_next_input(&mut self) {
        unsafe { ffi::okay_ui_focus_next_input() }
    }
    /// A row that can be selected, the column's width and `h` high, its text moved `indent` right. True when pressed.
    pub fn row(&mut self, label: &str, selected: bool, indent: f32, h: f32) -> bool {
        let l = cstr(label);
        unsafe { ffi::okay_ui_row(l.as_ptr(), selected as c_int, indent, h) == 1 }
    }
    /// A tick box; true on the frame it was pressed.
    pub fn checkbox(&mut self, label: &str, value: &mut bool) -> bool {
        let l = cstr(label);
        let mut v = *value as c_int;
        let changed = unsafe { ffi::okay_ui_checkbox(l.as_ptr(), &mut v) == 1 };
        *value = v != 0;
        changed
    }
    /// A row of tabs across the column, the `selected` one marked. The tab pressed, if any.
    pub fn tab_bar(&mut self, labels: &[&str], selected: usize) -> Option<usize> {
        let owned: Vec<std::ffi::CString> = labels.iter().map(|l| cstr(l)).collect();
        let ptrs: Vec<*const std::os::raw::c_char> = owned.iter().map(|c| c.as_ptr()).collect();
        let r = unsafe { ffi::okay_ui_tab_bar(ptrs.as_ptr(), ptrs.len() as c_int, selected as c_int) };
        if r >= 0 {
            Some(r as usize)
        } else {
            None
        }
    }

    // ---- drawing your own widgets (screen points) ----------------------------------------------------------------------------

    /// A colour of the design in force.
    pub fn color(&self, c: DesignColor) -> Rgba {
        Rgba(unsafe { ffi::okay_ui_color(c as c_int) })
    }
    /// Where the next item goes.
    pub fn cursor(&self) -> (f32, f32) {
        let (mut x, mut y) = (0.0, 0.0);
        unsafe { ffi::okay_ui_cursor(&mut x, &mut y) };
        (x, y)
    }
    pub fn set_cursor(&mut self, x: f32, y: f32) {
        unsafe { ffi::okay_ui_set_cursor(x, y) }
    }
    /// The room left in the panel or scrolling area.
    pub fn avail(&self) -> (f32, f32) {
        let (mut w, mut h) = (0.0, 0.0);
        unsafe { ffi::okay_ui_avail(&mut w, &mut h) };
        (w, h)
    }
    /// An empty `w` x `h` item at the cursor: the layout (and the scroll height) moves past it.
    pub fn reserve(&mut self, w: f32, h: f32) {
        unsafe { ffi::okay_ui_reserve(w, h) }
    }
    /// A touch target over (x, y, w, h) that does not move the layout.
    pub fn hit(&mut self, id: &str, x: f32, y: f32, w: f32, h: f32) -> Hit {
        let i = cstr(id);
        let r = unsafe { ffi::okay_ui_hit(i.as_ptr(), x, y, w, h) };
        Hit { pressed: r & ffi::OKAY_UI_HIT_PRESSED != 0, hovered: r & ffi::OKAY_UI_HIT_HOVERED != 0, held: r & ffi::OKAY_UI_HIT_HELD != 0 }
    }
    pub fn fill_rect(&mut self, x: f32, y: f32, w: f32, h: f32, c: Rgba, radius: f32) {
        unsafe { ffi::okay_ui_rect(x, y, w, h, c.0, radius, 0.0) }
    }
    #[allow(clippy::too_many_arguments)]
    pub fn stroke_rect(&mut self, x: f32, y: f32, w: f32, h: f32, c: Rgba, radius: f32, thickness: f32) {
        unsafe { ffi::okay_ui_rect(x, y, w, h, c.0, radius, thickness.max(0.5)) }
    }
    /// A top-to-bottom gradient (square corners).
    pub fn gradient(&mut self, x: f32, y: f32, w: f32, h: f32, top: Rgba, bottom: Rgba) {
        unsafe { ffi::okay_ui_gradient(x, y, w, h, top.0, bottom.0) }
    }
    pub fn fill_circle(&mut self, cx: f32, cy: f32, r: f32, c: Rgba) {
        unsafe { ffi::okay_ui_circle(cx, cy, r, c.0, 0.0) }
    }
    pub fn stroke_circle(&mut self, cx: f32, cy: f32, r: f32, c: Rgba, thickness: f32) {
        unsafe { ffi::okay_ui_circle(cx, cy, r, c.0, thickness.max(0.5)) }
    }
    pub fn line(&mut self, x0: f32, y0: f32, x1: f32, y1: f32, c: Rgba, thickness: f32) {
        unsafe { ffi::okay_ui_line(x0, y0, x1, y1, c.0, thickness) }
    }
    /// One line of text with its top-left at (x, y), `size` points tall (0 = the body size).
    pub fn draw_text(&mut self, x: f32, y: f32, s: &str, c: Rgba, size: f32) {
        let t = cstr(s);
        unsafe { ffi::okay_ui_draw_text(x, y, t.as_ptr(), c.0, size) }
    }
    /// The width and height of one line of `s` at `size`.
    pub fn measure(&self, s: &str, size: f32) -> (f32, f32) {
        let t = cstr(s);
        let (mut w, mut h) = (0.0, 0.0);
        unsafe { ffi::okay_ui_measure(t.as_ptr(), size, &mut w, &mut h) };
        (w, h)
    }
    pub fn font_size(&self) -> f32 {
        unsafe { ffi::okay_ui_font_size() }
    }
    pub fn icon(&mut self, icon: Icon, cx: f32, cy: f32, size: f32, c: Rgba) {
        unsafe { ffi::okay_ui_icon(icon as c_int, cx, cy, size, c.0) }
    }
    /// The OkaySpace mark (the splash's cube) in the accent's shades.
    pub fn mark(&mut self, cx: f32, cy: f32, size: f32) {
        unsafe { ffi::okay_ui_mark(cx, cy, size) }
    }
    /// A game's cover (`art` = its scene path), or the launcher's no-cover art in the game's colour.
    #[allow(clippy::too_many_arguments)]
    pub fn cover(&mut self, art: &str, title: &str, x: f32, y: f32, w: f32, h: f32, radius: f32) {
        let (a, t) = (cstr(art), cstr(title));
        unsafe { ffi::okay_ui_cover(a.as_ptr(), t.as_ptr(), x, y, w, h, radius) }
    }
    /// A picture over (x, y, w, h) with corners `radius` (okay_ui_image): the caller's pixels (kept under a key, uploaded
    /// again only when their version changes) or a picture file (decoded once, cropped to fill). False when nothing was drawn.
    #[allow(clippy::too_many_arguments)]
    pub fn image(&mut self, picture: Picture, x: f32, y: f32, w: f32, h: f32, radius: f32) -> bool {
        let drawn = match picture {
            Picture::Pixels { key, rgba, width, height, version } => {
                if width < 1 || height < 1 {
                    return false;
                }
                let px = if rgba.is_empty() {
                    std::ptr::null() // unchanged since `version` was uploaded
                } else if rgba.len() < (width.max(0) as usize) * (height.max(0) as usize) {
                    return false;
                } else {
                    rgba.as_ptr() as *const std::os::raw::c_void
                };
                let k = cstr(key);
                unsafe { ffi::okay_ui_image(k.as_ptr(), px, width, height, version, x, y, w, h, radius) }
            }
            Picture::File(path) => {
                let k = cstr(path);
                unsafe { ffi::okay_ui_image(k.as_ptr(), std::ptr::null(), 0, 0, 0, x, y, w, h, radius) }
            }
        };
        drawn == 1
    }
    /// This frame's fingers and gestures (okay_ui_gesture_read).
    pub fn gesture(&self) -> Gesture {
        let mut g = ffi::okay_ui_gesture::default();
        unsafe { ffi::okay_ui_gesture_read(&mut g) };
        Gesture {
            fingers: g.fingers.max(0) as u32,
            pinch: g.pinch != 0,
            pinch_delta: g.pinch_delta,
            center: (g.center_x, g.center_y),
            double_tap: g.double_tap != 0,
            wheel: g.wheel,
            alt_held: g.alt_held != 0,
        }
    }
    /// Draw `body` cut to (x, y, w, h).
    pub fn clipped<F: FnOnce(&mut Frame)>(&mut self, x: f32, y: f32, w: f32, h: f32, body: F) {
        unsafe { ffi::okay_ui_clip_push(x, y, w, h) };
        body(self);
        unsafe { ffi::okay_ui_clip_pop() };
    }
    /// The screen's pixels per point this frame (3 on most iPhones, 1 on a desktop).
    pub fn pixel_scale(&self) -> f32 {
        unsafe { ffi::okay_ui_pixel_scale() }
    }
    /// Seconds on OkayUI's clock.
    pub fn time(&self) -> f64 {
        unsafe { ffi::okay_ui_time() }
    }
    /// The mouse or the first finger, and whether it is down.
    pub fn pointer(&self) -> (f32, f32, bool) {
        let (mut x, mut y) = (0.0, 0.0);
        let down = unsafe { ffi::okay_ui_pointer(&mut x, &mut y) } == 1;
        (x, y, down)
    }
    /// How far the scrolling area being drawn is scrolled.
    pub fn scroll_y(&self) -> f32 {
        unsafe { ffi::okay_ui_scroll_y() }
    }
    pub fn set_scroll_y(&mut self, y: f32) {
        unsafe { ffi::okay_ui_set_scroll_y(y) }
    }
    /// The person asked to go back this frame: Escape, or a phone's back button (not while typing in a field).
    pub fn back_pressed(&self) -> bool {
        unsafe { ffi::okay_ui_back_pressed() == 1 }
    }
    /// How many points the on-screen keyboard covers at the bottom (0 while it is down).
    pub fn keyboard_inset(&self) -> f32 {
        unsafe { ffi::okay_ui_keyboard_inset() }
    }
    /// A finger pulling a scrolling area down past its top (pull to refresh).
    pub fn touch_pull(&self) -> TouchPull {
        let (mut d, mut held, mut rel) = (0.0f32, 0, 0);
        unsafe { ffi::okay_ui_touch_pull(&mut d, &mut held, &mut rel) };
        TouchPull { distance: d, held: held == 1, released: rel == 1 }
    }
    /// Phones' scroll bars (none at rest, a thin one while a finger scrolls) for the scrolling areas from now on, or the slim bar.
    pub fn set_phone_scroll_bars(&mut self, on: bool) {
        unsafe { ffi::okay_ui_set_scroll_bars(if on { ffi::OKAY_UI_SCROLL_BARS_PHONE } else { ffi::OKAY_UI_SCROLL_BARS_SLIM }) }
    }
    /// The safe area's insets (left, top, right, bottom) in points.
    pub fn safe_area(&self) -> [f32; 4] {
        let mut v = [0.0f32; 4];
        let [a, b, c, d] = &mut v;
        unsafe { ffi::okay_ui_safe_area(a, b, c, d) };
        v
    }
    /// A short buzz on a phone (0 light, 1 success, 2 warning); false where there is none.
    pub fn haptic(&mut self, kind: i32) -> bool {
        unsafe { ffi::okay_ui_haptic(kind) == 1 }
    }
    /// A picture file's size in pixels (None when it does not decode).
    pub fn image_size(&mut self, path: &str) -> Option<(i32, i32)> {
        let p = cstr(path);
        let (mut w, mut h) = (0, 0);
        (unsafe { ffi::okay_ui_image_size(p.as_ptr(), &mut w, &mut h) } == 1).then_some((w, h))
    }
    /// One of the chat's own emoji drawings ("heart", "laugh", ... the reaction keys; "smile", "star", ...) centred at cx, cy.
    pub fn emoji(&mut self, key: &str, cx: f32, cy: f32, size: f32) {
        let k = cstr(key);
        unsafe { ffi::okay_ui_emoji(k.as_ptr(), cx, cy, size) }
    }
    /// Copy text to the clipboard.
    pub fn copy_text(&mut self, text: &str) {
        let t = cstr(text);
        unsafe { ffi::okay_ui_copy_text(t.as_ptr()) }
    }
    /// The system's share sheet with `text`; false where there is none (a desktop).
    pub fn share_text(&mut self, text: &str, subject: &str) -> bool {
        let (t, s) = (cstr(text), cstr(subject));
        unsafe { ffi::okay_ui_share_text(t.as_ptr(), s.as_ptr()) == 1 }
    }
    /// Open a web or mail link in the system's browser (http, https, mailto); false when refused or not possible here.
    pub fn open_url(&mut self, url: &str) -> bool {
        let u = cstr(url);
        unsafe { ffi::okay_ui_open_url(u.as_ptr()) == 1 }
    }
    /// Ask for a photo from the phone's library: false when this device has no picker the app can reach.
    pub fn pick_photo(&mut self) -> bool {
        unsafe { ffi::okay_ui_pick_photo() == 1 }
    }
    /// The picker's answer, once: Some(file) ("" when the person cancelled); None while none came.
    pub fn picked_photo(&mut self) -> Option<String> {
        let mut ready = 0;
        let p = unsafe { ffi::okay_ui_picked_photo(&mut ready) };
        (ready == 1).then(|| text(p))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn colours_pack_as_okayui_takes_them() {
        let c = Rgba::rgb(110, 96, 240);
        assert_eq!(c.0, 0xFFF0_606E);
        assert_eq!(c.parts(), (110, 96, 240, 255));
        assert_eq!(c.alpha(0.5).parts().3, 128);
        assert_eq!(Rgba::rgb(0, 0, 0).mix(Rgba::rgb(200, 100, 50), 0.5).parts(), (100, 50, 25, 255));
        assert_eq!(c.mix(Rgba::rgb(0, 0, 0), 2.0), Rgba::rgb(0, 0, 0)); // clamped
    }

    #[test]
    fn icon_numbers_match_the_header() {
        // OKAY_UI_ICON_EXTERNAL is 34, OKAY_UI_ICON_BLOCK 39 and OKAY_UI_ICON_COUNT 40 in okay.h
        assert_eq!(Icon::External as i32, 34);
        assert_eq!(Icon::Block as i32, 39);
        assert_eq!((Icon::Menu as i32, Icon::Eye as i32, Icon::EyeOff as i32), (40, 41, 42));
        assert_eq!((Icon::ArrowDown as i32, Icon::Share as i32), (43, 48));
        assert_eq!(Icon::Cube as i32, 24);
        assert_eq!(DesignColor::Ink as i32, 19);
    }

    #[test]
    fn the_app_icon_as_a_png() {
        let dir = std::env::temp_dir().join(format!("okay_ui_icon_{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let p = dir.join("icon.png");
        write_app_icon_png(&p, 120, 120, true).unwrap();
        assert_eq!(&std::fs::read(&p).unwrap()[..4], b"\x89PNG");
        assert!(write_app_icon_png(&p, 120, 60, true).is_err()); // an icon is square
        write_app_icon_png(&dir.join("launch.png"), 390, 844, false).unwrap();
        let _ = std::fs::remove_dir_all(&dir);
    }
}
