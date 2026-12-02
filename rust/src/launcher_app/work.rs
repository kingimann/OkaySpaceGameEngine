//! Reading from the server without holding the frame (the app's speed work, 2026-12-02). The account's reads wait for the
//! network, and on a phone's mobile data one page needed a dozen of them one after the other: the screen stood still for
//! seconds. [`App::read_ready`] is the one place that does a read: the page's placeholders are drawn, then the account and the
//! page's model go to a short-lived thread together, it reads (the same `refresh` code as ever), and the next frame after
//! the answer puts both back. While it reads, the account is away, so a tap that needs the account waits for the next
//! frame and `is_signed_in()` / `who()` come from [`Facts`] kept from the last frame the account was here.
//!
//! One read at a time (one account); a page that asks while another read runs shows its placeholders until it can start.
//! Where the account cannot move (a test's `set_http` fake lives on its own thread) or a thread cannot be made (the browser
//! version), the read runs on the frame as before, so every existing behaviour and test is unchanged.
//! Our own code; standard library only.

use super::App;
use crate::Account;
use std::any::Any;
use std::sync::mpsc::{channel, Receiver, TryRecvError};
use std::sync::{Arc, Mutex};

/// The account's answers to the questions a frame asks all the time, kept from the last frame the account was here.
#[derive(Default, Clone)]
pub struct Facts {
    pub signed_in: bool,
    pub username: String,
}

/// An account on its way to a thread and back. The engine's account service is not tied to a thread (the launcher already
/// uses it from its worker threads); the Rust type holds a raw pointer, so the move is vouched for here, where only one
/// thread has it at a time.
struct Moved(Account);
unsafe impl Send for Moved {}

type Finish = Box<dyn FnOnce(&mut App, Box<dyn Any + Send>)>;

/// The read that is running.
pub struct Reading {
    rx: Receiver<(Moved, Box<dyn Any + Send>)>,
    finish: Finish,
}

#[derive(Default)]
pub struct Work {
    pub facts: Facts,
    reading: Option<Reading>,
    /// A thread could not be made: every read runs on the frame from now on.
    off: bool,
}

impl Work {
    /// A read is running (the account is away).
    pub fn busy(&self) -> bool {
        self.reading.is_some()
    }
}

impl App {
    /// The account's own answer, or the last one while it is away reading.
    pub(super) fn is_signed_in(&self) -> bool {
        match self.account.as_ref() {
            Some(a) => a.signed_in(),
            None => self.work.busy() && self.work.facts.signed_in,
        }
    }
    /// The signed-in username ("" when signed out), also while the account is away reading.
    pub(super) fn who(&self) -> String {
        match self.account.as_ref() {
            Some(a) => a.username(),
            None => self.work.facts.username.clone(),
        }
    }

    /// Each frame, first: remember the account's answers, and take back what a finished read brought.
    pub(super) fn work_frame(&mut self) {
        if let Some(a) = self.account.as_ref() {
            self.work.facts.signed_in = a.signed_in();
            self.work.facts.username = if self.work.facts.signed_in { a.username() } else { String::new() };
        }
        let Some(r) = self.work.reading.take() else { return };
        match r.rx.try_recv() {
            Ok((account, model)) => {
                self.account = Some(account.0);
                (r.finish)(self, model);
            }
            Err(TryRecvError::Empty) => self.work.reading = Some(r),
            // the thread ended without an answer (it panicked): the account is gone with it
            Err(TryRecvError::Disconnected) => {
                self.account = None;
                self.account_error = "The connection to your account stopped. Restart the app.".to_string();
            }
        }
    }

    /// A page needs `model` read from the server (`read` is its own refresh). True when it is read and shown now (on the
    /// frame); false while the placeholders show: the read starts a frame after they were drawn (see `read_now`) and the
    /// model comes back with the account when the server has answered.
    pub(super) fn read_ready<M: Default + Send + 'static>(
        &mut self,
        pick: fn(&mut App) -> &mut M,
        read: impl FnOnce(&mut M, &mut Account) + Send + 'static,
    ) -> bool {
        if self.work.busy() || !self.read_now() {
            return false;
        }
        if self.account.is_none() {
            return true; // no account service: nothing to read (the page shows what it has)
        }
        let mut model = std::mem::take(pick(self));
        self.launch(
            move |a| {
                read(&mut model, a);
                model
            },
            move |app, m| *pick(app) = m,
        )
    }

    /// The session is renewed at start without holding the first frame. The account is away until it is done.
    pub(super) fn keep_alive_away(&mut self) {
        self.launch(|a| a.keep_alive(), |_, _| {});
    }

    /// Run `job` with the account, on a thread when the account can move (the account is away until it is back) and on the
    /// frame when not; `finish` gets the answer on the frame it is back. True when it ran on the frame.
    fn launch<T: Send + 'static>(
        &mut self,
        job: impl FnOnce(&mut Account) -> T + Send + 'static,
        finish: impl FnOnce(&mut App, T) + 'static,
    ) -> bool {
        let movable = !self.work.off && !cfg!(target_os = "emscripten") && self.account.as_ref().is_some_and(|a| a.movable());
        if !movable {
            if let Some(a) = self.account.as_mut() {
                let t = job(a);
                finish(self, t);
            }
            return true;
        }
        let slot = Arc::new(Mutex::new(self.account.take().map(Moved)));
        let (tx, rx) = channel();
        let theirs = slot.clone();
        let spawned = std::thread::Builder::new().name("okay-read".into()).spawn(move || {
            let Some(mut account) = theirs.lock().ok().and_then(|mut s| s.take()) else { return };
            let t = job(&mut account.0);
            let _ = tx.send((account, Box::new(t) as Box<dyn Any + Send>));
        });
        if spawned.is_err() {
            // no thread here: the account is taken back and this and every later read runs on the frame
            self.account = slot.lock().ok().and_then(|mut s| s.take()).map(|m| m.0);
            self.work.off = true;
            return false;
        }
        let finish: Finish = Box::new(move |app, any| {
            if let Ok(t) = any.downcast::<T>() {
                finish(app, *t);
            }
        });
        self.work.reading = Some(Reading { rx, finish });
        false
    }
}
