//! Messages, the parts that live apart from the drawing: the rules for the pinned bar, the search over every conversation, a
//! message's edit history and merging what a look at the server found into what is shown (all pure, so they are tested as
//! is), and the worker that looks at the server for the open conversation so the frame never waits for the network.
//!
//! The worker is one thread with its own account handle on the same saved sign-in (the engine's account service already
//! shares a sign-in between programs: whoever renews it first writes it where the others read it). It takes a job from a
//! channel (look at this conversation, or search every conversation), asks the engine, and sends back plain copies of what
//! it read; the UI thread applies them on a later frame. The handle the UI uses is never touched from the thread. Where a
//! thread cannot be made (the browser version) or the worker cannot sign in, every job simply runs on the UI thread as before.
//! Our own code; no library beyond the standard one.

use crate::{Account, ChatMessage, EditVersion, Receipt, Starred};
use std::path::PathBuf;
use std::sync::mpsc::{channel, Receiver, Sender, TryRecvError};

// ---- the pinned bar --------------------------------------------------------------------------------------------------

/// The pinned messages of what is shown, newest first (the bar starts with the newest and a tap goes on to the next).
pub fn pinned_ids(msgs: &[ChatMessage]) -> Vec<i64> {
    msgs.iter().rev().filter(|m| m.pinned).map(|m| m.id).collect()
}

/// What the pinned bar over a conversation shows: nothing when no message is pinned.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PinBar {
    /// The message a tap on the bar jumps to.
    pub id: i64,
    /// Which of the pinned ones it is (1 = the newest) and how many there are.
    pub place: usize,
    pub count: usize,
}

/// The bar for `msgs` with the `cursor`-th pinned message (newest first) up; a cursor past the end wraps round, so a message
/// unpinned meanwhile never leaves the bar pointing at nothing.
pub fn pin_bar(msgs: &[ChatMessage], cursor: usize) -> Option<PinBar> {
    let ids = pinned_ids(msgs);
    if ids.is_empty() {
        return None;
    }
    let at = cursor % ids.len();
    Some(PinBar { id: ids[at], place: at + 1, count: ids.len() })
}

impl PinBar {
    /// The bar's heading: "Pinned message", or "Pinned message 2 of 3" with more than one.
    pub fn title(&self) -> String {
        if self.count > 1 {
            format!("Pinned message {} of {}", self.place, self.count)
        } else {
            "Pinned message".to_string()
        }
    }
    /// The cursor after a tap (it goes on to the next pinned message, and round to the newest after the last).
    pub fn next_cursor(&self) -> usize {
        self.place % self.count
    }
}

// ---- search over every conversation ----------------------------------------------------------------------------------

/// The hits of one conversation.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct HitGroup {
    pub key: String,
    pub chat: String,
    /// Newest first.
    pub hits: Vec<Starred>,
}

/// The hits (newest first, as the engine gives them) gathered by conversation: the conversations in the order of their
/// newest hit, each with its own hits still newest first.
pub fn group_hits(hits: Vec<Starred>) -> Vec<HitGroup> {
    let mut out: Vec<HitGroup> = Vec::new();
    for h in hits {
        match out.iter_mut().find(|g| g.key == h.key) {
            Some(g) => g.hits.push(h),
            None => out.push(HitGroup { key: h.key.clone(), chat: h.chat.clone(), hits: vec![h] }),
        }
    }
    out
}

/// A search is worth sending to the server: at least two letters once the spaces are off.
pub fn worth_searching(query: &str) -> bool {
    query.trim().chars().count() >= 2
}

// ---- edit history ----------------------------------------------------------------------------------------------------

/// One line of a message's history.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct HistoryRow {
    /// "Now" for what the message says now, "Before" for an earlier version.
    pub label: &'static str,
    pub body: String,
    /// When that version was replaced (0 for the current one).
    pub when: i64,
}

/// The versions the engine gives (oldest first) as lines to show, newest first: what it says now, then the version before
/// that edit, and so on back to the first words.
pub fn history_rows(versions: &[EditVersion], current: &str) -> Vec<HistoryRow> {
    let mut rows = vec![HistoryRow { label: "Now", body: current.to_string(), when: 0 }];
    rows.extend(versions.iter().rev().map(|v| HistoryRow { label: "Before", body: v.body.clone(), when: v.when }));
    rows
}

// ---- merging what a look at the server found -------------------------------------------------------------------------

/// Put the newest page `fresh` (oldest first, as the engine reads it) into the messages `held`: the ones at or after the
/// page's first that the server no longer has go, the others are replaced or added, and older pages read before stay. True
/// when anything differs afterwards.
pub fn merge_page(held: &mut Vec<ChatMessage>, fresh: Vec<ChatMessage>) -> bool {
    let Some(low) = fresh.first().map(|m| m.id) else { return false };
    let before = held.clone();
    held.retain(|m| m.id < low || fresh.iter().any(|f| f.id == m.id));
    for m in fresh {
        match held.iter().position(|h| h.id == m.id) {
            Some(i) => held[i] = m,
            None => {
                let at = held.iter().position(|h| h.id > m.id).unwrap_or(held.len());
                held.insert(at, m);
            }
        }
    }
    *held != before
}

// ---- the worker ------------------------------------------------------------------------------------------------------

enum Job {
    /// Look at this conversation for news (the first look at a conversation always sends back what it read); `typing` tells
    /// the other person I am typing first.
    Look { key: String, typing: bool },
    Search { query: String },
    /// For the conversation list: is each of these people typing, and how far did my newest message to them get.
    Status { asks: Vec<StatusAsk> },
    /// Fetch a voice message's sound.
    Voice { url: String },
}

/// One direct chat the list asks about: its key, the other person's account id, and my newest message (id, time) when it is mine.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct StatusAsk {
    pub key: String,
    pub peer: String,
    pub last: Option<(i64, i64)>,
}

/// What a look found, as plain copies for the UI thread.
#[derive(Debug)]
pub enum Done {
    Looked { key: String, changed: bool, messages: Vec<ChatMessage>, has_older: bool, peer_typing: bool },
    Searched { query: String, hits: Vec<Starred> },
    /// (key, typing now, my newest message's receipt) for each chat asked about that answered.
    Statuses { rows: Vec<(String, bool, Receipt)> },
    /// A voice message's sound is on this device (its path), or why not.
    Voiced { url: String, path: Result<String, String> },
    /// The worker could not do it (not signed in): the UI thread does it itself from now on.
    Failed,
}

/// What [`ChatWorker::take`] found.
#[derive(Debug)]
pub enum Answer {
    Came(Done),
    Waiting,
    /// The thread has ended.
    Gone,
}

/// The thread and its two channels.
pub struct ChatWorker {
    jobs: Sender<Job>,
    done: Receiver<Done>,
    /// A job was sent and its answer has not been taken yet.
    busy: bool,
}

impl ChatWorker {
    /// Start the thread (None when a thread cannot be made here). It opens its own account handle on the same folders.
    pub fn start(data: Option<PathBuf>, config: Option<PathBuf>) -> Option<ChatWorker> {
        let (jobs, job_rx) = channel::<Job>();
        let (done_tx, done) = channel::<Done>();
        let spawned = std::thread::Builder::new().name("okay-messages".into()).spawn(move || {
            let Ok(mut account) = Account::open(data.as_deref(), config.as_deref()) else {
                let _ = done_tx.send(Done::Failed);
                return;
            };
            let mut open = String::new();
            while let Ok(job) = job_rx.recv() {
                let answer = match job {
                    Job::Look { key, typing } => {
                        if !account.signed_in() {
                            Done::Failed
                        } else {
                            let first = open != key;
                            if first {
                                if account.open_chat(&key).is_err() {
                                    open.clear();
                                } else {
                                    open = key.clone();
                                }
                            }
                            if typing && key.starts_with("d:") {
                                let _ = account.typing();
                            }
                            let changed = if first { true } else { account.poll_chat().unwrap_or(false) };
                            let messages = if changed { account.chat_messages() } else { Vec::new() };
                            Done::Looked { key, changed, messages, has_older: account.has_older_messages(), peer_typing: account.peer_typing() }
                        }
                    }
                    Job::Status { asks } => {
                        if !account.signed_in() {
                            Done::Failed
                        } else {
                            let rows = asks
                                .into_iter()
                                .filter_map(|a| account.chat_status(&a.peer, a.last).map(|(t, r)| (a.key, t, r)))
                                .collect();
                            Done::Statuses { rows }
                        }
                    }
                    Job::Voice { url } => {
                        if !account.signed_in() {
                            Done::Failed
                        } else {
                            let path = account.voice_fetch(&url).map_err(|e| e.message);
                            Done::Voiced { url, path }
                        }
                    }
                    Job::Search { query } => {
                        if !account.signed_in() {
                            Done::Failed
                        } else {
                            Done::Searched { hits: account.search_chats(&query), query }
                        }
                    }
                };
                if done_tx.send(answer).is_err() {
                    return;
                }
            }
        });
        spawned.ok().map(|_| ChatWorker { jobs, done, busy: false })
    }
    pub fn busy(&self) -> bool {
        self.busy
    }
    /// Ask for a look at conversation `key` (false when the thread is gone).
    pub fn look(&mut self, key: &str, typing: bool) -> bool {
        self.send(Job::Look { key: key.to_string(), typing })
    }
    /// Ask for a search over every conversation.
    pub fn search(&mut self, query: &str) -> bool {
        self.send(Job::Search { query: query.to_string() })
    }
    /// Ask for the typing and receipt of some direct chats.
    pub fn status(&mut self, asks: Vec<StatusAsk>) -> bool {
        self.send(Job::Status { asks })
    }
    /// Ask for a voice message's sound to be fetched.
    pub fn voice(&mut self, url: &str) -> bool {
        self.send(Job::Voice { url: url.to_string() })
    }
    fn send(&mut self, job: Job) -> bool {
        if self.jobs.send(job).is_ok() {
            self.busy = true;
            true
        } else {
            false
        }
    }
    /// The answer, when it has come (never waits).
    pub fn take(&mut self) -> Answer {
        match self.done.try_recv() {
            Ok(d) => {
                self.busy = false;
                Answer::Came(d)
            }
            Err(TryRecvError::Empty) => Answer::Waiting,
            Err(TryRecvError::Disconnected) => Answer::Gone,
        }
    }
}

/// The state Messages keeps beside the shown conversation.
#[derive(Default)]
pub struct ChatLive {
    /// The folders the worker opens its own handle on (None: no worker, as for an account a test gave).
    pub paths: Option<(Option<PathBuf>, Option<PathBuf>)>,
    pub worker: Option<ChatWorker>,
    /// The worker cannot be used (no thread, or it cannot sign in): everything runs on the UI thread.
    pub off: bool,
    /// Whose sign-in the worker opened its handle on.
    pub user: String,
    /// What the shown messages hold is newer than what the UI's own handle read: it reads again before an action on a message.
    pub stale: bool,
    /// Which pinned message the bar shows (0 = the newest).
    pub pin_cursor: usize,
    /// A message to scroll to once it is drawn (a pin's, a search hit's), how many older pages were read looking for it, and
    /// the one lit up for a moment (its id, when).
    pub jump: Option<i64>,
    pub jump_pages: u8,
    pub flash: Option<(i64, f64)>,
    /// Each drawn message's id and place (down from the top of the conversation), for the jump.
    pub places: Vec<(i64, f32)>,
    /// The search over every conversation: the words last sent, the groups found, and whether the answer is awaited.
    pub sent_query: String,
    /// The words in the search box and since when they have stood unchanged (the search waits for a moment of quiet).
    pub typing_at: (String, f64),
    pub groups: Vec<HitGroup>,
    pub waiting: bool,
    /// The message whose earlier versions the Details sheet shows, as read when it opened.
    pub history: Vec<EditVersion>,
    pub history_of: i64,
    /// The list's "typing..." and receipts: for each direct chat asked about (its key), typing now and my newest message's
    /// receipt; when they were last asked for, and whether an answer is awaited.
    pub status: Vec<(String, bool, Receipt)>,
    pub status_at: f64,
    pub status_wait: bool,
    /// Voice messages: the sound's place on this device by address, the one being fetched, the one chosen to play (its path), and
    /// the reason in words when one could not be fetched.
    pub voice_files: Vec<(String, String)>,
    pub voice_wait: Option<String>,
    pub voice_play: Option<String>,
    pub voice_error: Option<String>,
}

/// How many older pages a jump reads at most before it gives up (50 messages each).
pub const JUMP_PAGES: u8 = 6;
/// How long the search box's words stand still before they are searched (seconds).
pub const SEARCH_WAIT: f64 = 0.6;
/// How long the message jumped to stays lit (seconds).
pub const FLASH_SECS: f64 = 1.6;

#[cfg(test)]
mod tests {
    use super::*;

    fn msg(id: i64, pinned: bool) -> ChatMessage {
        ChatMessage {
            id,
            sender: "sam".into(),
            sender_id: String::new(),
            body: format!("m{}", id),
            when: id,
            mine: false,
            edited: false,
            party_invite: false,
            invite_from: String::new(),
            kind: crate::MessageKind::Text,
            reply_to: 0,
            reply_sender: String::new(),
            reply_body: String::new(),
            reactions: Vec::new(),
            my_reactions: Vec::new(),
            media_url: String::new(),
            media_path: String::new(),
            file_name: String::new(),
            file_size: String::new(),
            receipt: crate::Receipt::None,
            pinned,
            starred: false,
        }
    }
    fn hit(key: &str, chat: &str, id: i64, when: i64) -> Starred {
        Starred { key: key.into(), id, when, chat: chat.into(), sender: "x".into(), body: format!("b{}", id) }
    }

    #[test]
    fn pin_bar_shows_the_newest_pin_and_walks_through_the_rest() {
        let msgs = vec![msg(1, true), msg(2, false), msg(3, true), msg(4, false), msg(5, true)];
        assert_eq!(pinned_ids(&msgs), vec![5, 3, 1]);
        let bar = pin_bar(&msgs, 0).unwrap();
        assert_eq!((bar.id, bar.place, bar.count), (5, 1, 3));
        assert_eq!(bar.title(), "Pinned message 1 of 3");
        let bar = pin_bar(&msgs, bar.next_cursor()).unwrap();
        assert_eq!(bar.id, 3);
        let bar = pin_bar(&msgs, bar.next_cursor()).unwrap();
        assert_eq!((bar.id, bar.title()), (1, "Pinned message 3 of 3".to_string()));
        assert_eq!(pin_bar(&msgs, bar.next_cursor()).unwrap().id, 5); // round to the newest again
    }

    #[test]
    fn pin_bar_is_one_plain_line_for_one_pin_and_absent_for_none() {
        assert_eq!(pin_bar(&[msg(1, false), msg(2, false)], 0), None);
        let one = pin_bar(&[msg(1, false), msg(2, true)], 7).unwrap(); // a stale cursor wraps
        assert_eq!((one.id, one.title(), one.next_cursor()), (2, "Pinned message".to_string(), 0));
    }

    #[test]
    fn hits_are_gathered_by_conversation_newest_first() {
        let groups = group_hits(vec![
            hit("g:9", "Builders", 40, 900),
            hit("d:sam", "Sam", 259, 800),
            hit("g:9", "Builders", 39, 700),
            hit("d:lee", "Lee", 5, 100),
        ]);
        let keys: Vec<&str> = groups.iter().map(|g| g.key.as_str()).collect();
        assert_eq!(keys, vec!["g:9", "d:sam", "d:lee"]); // by each one's newest hit
        assert_eq!(groups[0].hits.iter().map(|h| h.id).collect::<Vec<_>>(), vec![40, 39]);
        assert_eq!(groups[0].chat, "Builders");
        assert!(group_hits(Vec::new()).is_empty());
    }

    #[test]
    fn a_search_needs_two_letters() {
        assert!(!worth_searching("") && !worth_searching("  a ") && worth_searching("ab") && worth_searching(" hi "));
    }

    #[test]
    fn history_lists_the_current_words_then_the_earlier_ones_newest_first() {
        let v = vec![
            EditVersion { body: "first".into(), when: 10 },
            EditVersion { body: "second".into(), when: 20 },
        ];
        let rows = history_rows(&v, "third");
        let bodies: Vec<&str> = rows.iter().map(|r| r.body.as_str()).collect();
        assert_eq!(bodies, vec!["third", "second", "first"]);
        assert_eq!((rows[0].label, rows[1].label, rows[2].label), ("Now", "Before", "Before"));
        assert_eq!(rows[1].when, 20);
        assert_eq!(history_rows(&[], "only").len(), 1);
    }

    #[test]
    fn merging_a_page_replaces_adds_and_drops_but_keeps_older_pages() {
        let mut held = vec![msg(1, false), msg(2, false), msg(10, false), msg(11, false), msg(12, false)];
        // the newest page starts at 10: 11 is gone, 12 changed, 13 is new; 1 and 2 (an older page) stay
        let mut changed = msg(12, true);
        changed.body = "edited".into();
        assert!(merge_page(&mut held, vec![msg(10, false), changed, msg(13, false)]));
        let ids: Vec<i64> = held.iter().map(|m| m.id).collect();
        assert_eq!(ids, vec![1, 2, 10, 12, 13]);
        assert_eq!(held[3].body, "edited");
        // the same page again: nothing differs
        let again = held.clone();
        assert!(!merge_page(&mut held, again[2..].to_vec()));
        // nothing read: what is held stays
        assert!(!merge_page(&mut held, Vec::new()) && held.len() == 5);
    }

    #[test]
    fn merging_keeps_the_order_when_a_message_lands_in_the_middle() {
        let mut held = vec![msg(10, false), msg(14, false)];
        assert!(merge_page(&mut held, vec![msg(10, false), msg(12, false), msg(14, false)]));
        assert_eq!(held.iter().map(|m| m.id).collect::<Vec<_>>(), vec![10, 12, 14]);
    }

    #[test]
    fn a_job_for_a_worker_that_is_gone_is_refused() {
        let (jobs, rx) = channel::<Job>();
        let (tx, done) = channel::<Done>();
        drop(rx);
        drop(tx);
        let mut w = ChatWorker { jobs, done, busy: false };
        assert!(!w.look("d:x", false) && !w.busy());
        assert!(matches!(w.take(), Answer::Gone)); // its answers' end is gone too
    }
}
