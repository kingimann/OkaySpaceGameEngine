//! The sign-in page: a whole page (not a sheet), opened over whatever needed an account (Home's Sign in, Profile signed out, a
//! forum's New post, Messages...), and Back returns there. The app's planet, a title, the boxes (an email box with the phone's
//! email keyboard, a password box with Show / Hide), the main button with its loading state and the reason in words when it
//! fails, then "Forgot password?" and "Create account" (both are the account service's own: AccountService::RequestPasswordReset
//! / ResetPasswordWithCode and Register, through okay_account_request_password_reset, _reset_password and _sign_up). Return
//! moves from one box to the next and sends the form from the last. With the keyboard up the planet gets small and the page
//! scrolls so the box being typed in and the button sit above the keyboard. What the boxes hold and what sending does is
//! [`super::forms::SignInForm`] (tested); this file only draws it.

use super::forms::{AuthField, AuthMode, ReturnKey, SignInState};
use super::kit::Variant;
use super::style::{space, text, BUTTON_H};
use super::App;
use crate::{Frame, Icon, InputKind};

impl App {
    pub(super) fn sign_in_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if self.signed_in() {
            self.after_sign_in();
            return;
        }
        let online = self.account.as_ref().is_some_and(|a| a.online());
        let compact = self.keyboard > 0.0;
        // the planet and the title, centred
        // with the keyboard up only the title stays above the boxes, so the box being typed in and the button fit above it
        if !compact {
            let (x, y) = f.cursor();
            let logo = 76.0;
            f.mark(x + k.col * 0.5, y + space::XL + logo * 0.5, logo);
            f.reserve(k.col, space::XL + logo + space::L);
        }
        let title = self.signin.title();
        let tw = k.width(f, title, text::TITLE + 4.0);
        let (x, y) = f.cursor();
        k.strong(f, x + (k.col - tw) * 0.5, y, title, k.l.text, text::TITLE + 4.0);
        f.reserve(k.col, (text::TITLE + 4.0) * 1.3);
        let line = match (self.signin.mode, online) {
            (_, false) => "No account server is set up, so accounts are kept on this device only.",
            (AuthMode::SignIn, true) => "Welcome back. Sign in to see your friends, messages and games.",
            (AuthMode::SignUp, true) => "One account for the app, the launcher and the editor.",
            (AuthMode::Forgot, true) => "We\u{2019}ll email you a code to choose a new password.",
            (AuthMode::Reset, true) => "Type the code from the email and your new password.",
        };
        if compact {
            f.reserve(k.col, space::S);
        } else {
            let (x, y) = f.cursor();
            let lh = k.para_at(f, x + 12.0, y, line, text::BODY, k.l.dim, k.col - 24.0, true);
            f.reserve(k.col, lh + space::XL);
        }

        // the boxes, in order; Return in one gives the keyboard to the next, and in the last sends the form
        let mut submit = false;
        for field in self.signin.fields() {
            let (label, hint, kind) = match field {
                AuthField::Email => ("Email", "you@example.com", InputKind::Email),
                AuthField::Username => ("Username", "What others see", InputKind::Text),
                AuthField::Password => (
                    if self.signin.mode == AuthMode::Reset { "New password" } else { "Password" },
                    if matches!(self.signin.mode, AuthMode::SignUp | AuthMode::Reset) { "6 characters or more" } else { "Password" },
                    if self.signin.show_password { InputKind::Text } else { InputKind::Password },
                ),
                AuthField::Code => ("Code from the email", "123456", InputKind::Text),
            };
            k.label(f, label);
            if self.login_focus == Some(*field) {
                f.focus_next_input();
                self.login_focus = None;
            }
            let (bx, by) = f.cursor();
            let eye = *field == AuthField::Password;
            f.next_width(if eye { k.col - 52.0 } else { k.col });
            let id = match field {
                AuthField::Email => "##email",
                AuthField::Username => "##username",
                AuthField::Password => "##password",
                AuthField::Code => "##code",
            };
            let b = match field {
                AuthField::Email => &mut self.signin.email,
                AuthField::Username => &mut self.signin.username,
                AuthField::Password => &mut self.signin.password,
                AuthField::Code => &mut self.signin.code,
            };
            let returned = f.input_submit(id, hint, b, kind);
            if eye {
                // Show / Hide: the password as typed or as dots (its own 44-point button beside the box)
                let (icon, _) = if self.signin.show_password { (Icon::EyeOff, "Hide") } else { (Icon::Eye, "Show") };
                if k.icon_button(f, "##showpw", bx + k.col - 22.0, by + 23.0, 44.0, icon, k.l.dim, Some(k.l.fill), true) {
                    self.signin.show_password = !self.signin.show_password;
                }
            }
            if returned {
                match self.signin.after_return(*field) {
                    ReturnKey::Next(next) => self.login_focus = Some(next),
                    ReturnKey::Submit => submit = true,
                }
            }
            f.reserve(k.col, space::M);
        }
        if self.signin.mode == AuthMode::SignIn && online {
            // "Forgot password?" under the password box, at the right
            let w = k.width(f, "Forgot password?", text::BODY) + 16.0;
            let (x, y) = f.cursor();
            let hit = k.hit(f, "##forgot", x + k.col - w, y - 8.0, w, 44.0);
            f.draw_text(
                x + k.col - w + 8.0,
                y + 4.0,
                "Forgot password?",
                if hit.held { k.l.accent_text_held } else { k.l.accent_text },
                text::BODY,
            );
            f.reserve(k.col, 36.0);
            if hit.pressed {
                self.signin.set_mode(AuthMode::Forgot);
            }
        }
        // what the last try said
        match self.signin.state.clone() {
            SignInState::Failed(why) => k.note(f, Icon::Info, k.l.danger, &why),
            SignInState::Said(what) => k.note(f, Icon::Check, k.l.success, &what),
            _ => {}
        }
        // the main button: its words say it is working on the frame it waits for the server
        // login_busy: 0 idle; 2 pressed (this frame shows "Signing in..."); 1 that frame is on screen, so wait for the server now
        let busy = self.login_busy > 0;
        let label = if busy {
            match self.signin.mode {
                AuthMode::SignIn => "Signing in\u{2026}",
                AuthMode::SignUp => "Creating your account\u{2026}",
                AuthMode::Forgot => "Sending\u{2026}",
                AuthMode::Reset => "Changing it\u{2026}",
            }
        } else {
            self.signin.button()
        };
        let ready = self.signin.can_submit() && !busy;
        if k.button_ex(f, "##dosignin", label, if busy { None } else { Some(Icon::Person) }, Variant::Primary, ready) {
            submit = true;
        }
        if self.login_busy == 2 {
            self.login_busy = 1;
        } else if self.login_busy == 1 {
            // the frame that showed "Signing in..." is on screen: now wait for the server
            self.login_busy = 0;
            if let Some(a) = self.account.as_mut() {
                if self.signin.submit(a) == &SignInState::Done {
                    self.status = a.message();
                    self.haptic(1);
                }
            }
            if self.signed_in() {
                self.after_sign_in();
                return;
            }
        } else if submit && self.signin.can_submit() {
            self.login_busy = 2;
        } else if submit {
            if let Some(a) = self.account.as_mut() {
                self.signin.submit(a); // says what is missing
            }
        }
        // the other ways: make an account, or back to signing in
        f.reserve(k.col, space::S);
        let (q, act, mode) = match self.signin.mode {
            AuthMode::SignIn => ("New to OkaySpace?", "Create account", AuthMode::SignUp),
            AuthMode::SignUp => ("Already have an account?", "Sign in", AuthMode::SignIn),
            AuthMode::Forgot | AuthMode::Reset => ("Remembered it?", "Back to sign in", AuthMode::SignIn),
        };
        let qw = k.width(f, q, text::BODY);
        let aw = k.width(f, act, text::BODY);
        let (x, y) = f.cursor();
        let start = x + (k.col - qw - 6.0 - aw) * 0.5;
        f.draw_text(start, y + 12.0, q, k.l.dim, text::BODY);
        let hit = k.hit(f, "##othermode", start + qw, y, aw + 12.0, BUTTON_H - 4.0);
        k.strong(f, start + qw + 6.0, y + 12.0, act, if hit.held { k.l.accent_text_held } else { k.l.accent_text }, text::BODY);
        f.reserve(k.col, BUTTON_H);
        if hit.pressed {
            self.signin.set_mode(mode);
        }
        if self.signin.mode == AuthMode::Reset {
            let (x, y) = f.cursor();
            let w = k.width(f, "Send a new code", text::BODY) + 16.0;
            let hit = k.hit(f, "##resend", x + (k.col - w) * 0.5, y - 4.0, w, 44.0);
            f.draw_text(x + (k.col - w) * 0.5 + 8.0, y + 6.0, "Send a new code", k.l.accent_text, text::BODY);
            f.reserve(k.col, 40.0);
            if hit.pressed {
                self.signin.set_mode(AuthMode::Forgot);
            }
        }
        // room under the button so it can scroll above the keyboard
        if compact {
            f.reserve(k.col, space::XL);
        }
    }

    /// Signed in on the sign-in page: it closes (the page that needed the account shows), and what the account has is read.
    fn after_sign_in(&mut self) {
        self.signin.reset();
        self.social.fresh = false;
        self.chats.fresh = false;
        self.profile.loaded = None;
        self.nav.signed_in();
        self.motion = Some((super::chrome::Motion::Pop, self.now));
    }
}
