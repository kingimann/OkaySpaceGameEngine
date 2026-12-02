//! Where the app is: one of the five sections (the bottom tab bar on a phone, the sidebar on a PC), and in each section its
//! own stack of pages with a Back button, kept while another section is shown (as a phone's tab bar does). Back (the button,
//! the swipe from the left edge, Escape or a phone's back button) goes down the stack, and at a section's first page goes to
//! Home. Where the person was is kept as a short text (launcher.cfg) so the app opens there again. Pure: no engine, no
//! window, so it is tested as is.

/// The five sections, in the tab bar's order. Create is the projects and the editor in one place (owner, 2026-12-02: "combine
/// the editor and project menus"): its first page is where games are started and opened, and an open project's editor fills
/// it. Messages' first page is the conversation list itself ([`Section::root`]).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Section {
    Home,
    Games,
    Create,
    Messages,
    Profile,
}

pub const SECTIONS: [(Section, &str); 5] = [
    (Section::Home, "Home"),
    (Section::Games, "Games"),
    (Section::Create, "Create"),
    (Section::Messages, "Messages"),
    (Section::Profile, "Profile"),
];

/// Places kept by older versions (launcher.cfg's app_place, `--page`) and the section they mean now.
const OLD_SECTIONS: [(&str, Section); 2] = [("projects", Section::Create), ("editor", Section::Create)];

/// The pages a section can open over its first page. Most belong to Profile, but Home opens Notifications, Friends, Messages
/// and Forums in its own stack too (Back then returns to Home), and Games opens Servers.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Page {
    /// The section's own first page. In Profile: signed out, the sign-in; signed in, the profile card and the links below.
    Main,
    Edit,
    Friends,
    Notifications,
    Settings,
    /// Settings > This device: installed editor versions and Verify files (a PC only).
    Device,
    /// Settings > Delete account.
    Delete,
    About,
    /// The conversation list (direct chats and group chats).
    Messages,
    /// One conversation (which one: the app's open chat).
    Chat,
    /// Messages > New group: pick friends.
    NewGroup,
    /// Games > Servers: the game server list.
    Servers,
    /// The forums' sections.
    Forums,
    /// A section's threads (which one: the app's open section).
    ForumSection,
    /// A thread and its replies.
    ForumThread,
    /// A section > New post (and editing my own post or reply: the same page, filled in).
    NewThread,
    /// Servers > a server: its details, ping, players, Join, favourite, copy and share the link.
    ServerInfo,
    /// The sign-in page (and making an account, and a forgotten password), opened over whatever needed an account.
    SignIn,
    /// Messages > Saved messages: the messages saved on this device.
    Saved,
    /// Somebody's public profile (which one: the app's open person; profile.rs).
    Person,
    /// Your achievements, points and level (achievements.rs).
    Achievements,
    /// Settings > Account and security: username, email, password, Download my data, Delete account (settings.rs).
    Security,
    /// Settings > Privacy and safety: your status, who can reach you, what others see, blocked people.
    Privacy,
    /// Settings > Notifications: which kinds, Do not disturb, and the phone's permission.
    Alerts,
    /// Settings > Appearance: the design, light or dark, text size, reduce motion.
    Appearance,
    /// Settings > Storage: the data folder and what is in it.
    Storage,
    /// About > Licences: the fonts and other assets the app ships, with their licences.
    Notices,
    /// The Marketplace: games, 3D models, textures, art, audio, scripts and templates people share (marketplace.rs).
    Marketplace,
    /// One listing (which one: the app's open listing).
    MarketItem,
    /// The Community showcase: games and levels people made, and the top creators (community_hub.rs).
    Community,
    /// Marketplace > List something: a game or anything else you made (marketplace.rs).
    NewListing,
    /// Marketplace > Downloads: what is downloading and what was downloaded (marketplace.rs).
    Downloads,
}

/// Every page but Main, for reading a saved place back.
const PAGES: [(Page, &str); 31] = [
    (Page::Edit, "edit"),
    (Page::Friends, "friends"),
    (Page::Notifications, "notifications"),
    (Page::Settings, "settings"),
    (Page::Device, "device"),
    (Page::Delete, "delete"),
    (Page::About, "about"),
    (Page::Messages, "messages"),
    (Page::Chat, "chat"),
    (Page::NewGroup, "newgroup"),
    (Page::Servers, "servers"),
    (Page::Forums, "forums"),
    (Page::ForumSection, "section"),
    (Page::ForumThread, "thread"),
    (Page::NewThread, "newpost"),
    (Page::ServerInfo, "server"),
    (Page::SignIn, "signin"),
    (Page::Saved, "saved"),
    (Page::Person, "person"),
    (Page::Achievements, "achievements"),
    (Page::Security, "security"),
    (Page::Privacy, "privacy"),
    (Page::Alerts, "alerts"),
    (Page::Appearance, "appearance"),
    (Page::Storage, "storage"),
    (Page::Notices, "licences"),
    (Page::Marketplace, "marketplace"),
    (Page::MarketItem, "item"),
    (Page::Community, "community"),
    (Page::NewListing, "listing-new"),
    (Page::Downloads, "downloads"),
];

impl Section {
    pub fn name(self) -> &'static str {
        SECTIONS.iter().find(|(x, _)| *x == self).map(|(_, n)| *n).unwrap_or("")
    }
    fn index(self) -> usize {
        SECTIONS.iter().position(|(x, _)| *x == self).unwrap_or(0)
    }
    /// The section's first page: Main, but Messages', which is the conversation list.
    pub fn root(self) -> Page {
        if self == Section::Messages {
            Page::Messages
        } else {
            Page::Main
        }
    }
    /// A section by its name or an older name ("projects" and "editor" are Create now), any case.
    pub fn named(name: &str) -> Option<Section> {
        SECTIONS
            .iter()
            .find(|(_, n)| n.eq_ignore_ascii_case(name))
            .map(|(s, _)| *s)
            .or_else(|| OLD_SECTIONS.iter().find(|(n, _)| n.eq_ignore_ascii_case(name)).map(|(_, s)| *s))
    }
}

impl Page {
    fn key(self) -> &'static str {
        PAGES.iter().find(|(x, _)| *x == self).map(|(_, n)| *n).unwrap_or("")
    }
    /// The page's heading (Main: "Profile"; in another section its first page is titled by the section).
    pub fn title(self) -> &'static str {
        match self {
            Page::Main => "Profile",
            Page::Edit => "Edit profile",
            Page::Friends => "Friends",
            Page::Notifications => "Notifications",
            Page::Settings => "Settings",
            Page::Device => "This device",
            Page::Delete => "Delete account",
            Page::About => "About",
            Page::Messages => "Messages",
            Page::Chat => "Chat",
            Page::NewGroup => "New group",
            Page::Servers => "Servers",
            Page::Forums => "Forums",
            Page::ForumSection => "Section",
            Page::ForumThread => "Post",
            Page::NewThread => "New post",
            Page::ServerInfo => "Server",
            Page::SignIn => "Sign in",
            Page::Saved => "Saved messages",
            Page::Person => "Profile",
            Page::Achievements => "Achievements",
            Page::Security => "Account and security",
            Page::Privacy => "Privacy and safety",
            Page::Alerts => "Notification settings",
            Page::Appearance => "Appearance",
            Page::Storage => "Storage",
            Page::Notices => "Licences",
            Page::Marketplace => "Marketplace",
            Page::MarketItem => "Listing",
            Page::Community => "Community",
            Page::NewListing => "List something",
            Page::Downloads => "Downloads",
        }
    }
    /// The page needs a signed-in account.
    pub fn needs_account(self) -> bool {
        matches!(
            self,
            Page::Edit
                | Page::Friends
                | Page::Notifications
                | Page::Delete
                | Page::Messages
                | Page::Chat
                | Page::NewGroup
                | Page::NewThread
                | Page::Marketplace
                | Page::MarketItem
                | Page::Community
                | Page::NewListing
                | Page::Saved
                | Page::Person
                | Page::Security
        )
    }
    /// The page opens with a large title at the top of its content, which folds into the header's small title as the page
    /// scrolls (lists and a section's first page); a page about one thing (a conversation, a post) or a form has only the small
    /// title, so its content starts higher.
    pub fn large_title(self) -> bool {
        !matches!(
            self,
            Page::Chat | Page::ForumThread | Page::NewThread | Page::NewGroup | Page::Edit | Page::Delete | Page::SignIn | Page::Person
        )
    }
    /// The page is kept as where the app was left. A page about one thing (a conversation, a section, a post) and a page
    /// that asks something (Delete account, a new group or post) is not: the app opens on the page under it.
    fn kept(self) -> bool {
        !matches!(
            self,
            Page::Delete
                | Page::Chat
                | Page::NewGroup
                | Page::ForumSection
                | Page::ForumThread
                | Page::NewThread
                | Page::ServerInfo
                | Page::SignIn
                | Page::MarketItem
                | Page::NewListing
                | Page::Person
        )
    }
}

/// A place the side menu and the PC's sidebar list.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Dest {
    /// A section's first page.
    Section(Section),
    /// A page, opened over its home section's first page.
    Page(Page),
}

/// The side menu's places in order (the PC's sidebar lists the same): the five sections, then the pages people go to often.
/// One list for both, so the phone and the PC never disagree.
pub const DESTINATIONS: [Dest; 14] = [
    Dest::Section(Section::Home),
    Dest::Section(Section::Games),
    Dest::Section(Section::Create),
    Dest::Section(Section::Messages),
    Dest::Section(Section::Profile),
    Dest::Page(Page::Community),
    Dest::Page(Page::Marketplace),
    Dest::Page(Page::Friends),
    Dest::Page(Page::Forums),
    Dest::Page(Page::Servers),
    Dest::Page(Page::Notifications),
    Dest::Page(Page::Achievements),
    Dest::Page(Page::Settings),
    Dest::Page(Page::About),
];

impl Dest {
    pub fn name(self) -> &'static str {
        match self {
            Dest::Section(s) => s.name(),
            Dest::Page(p) => p.title(),
        }
    }
    /// Other words people may type for it in the side menu's search (a few everyday ones; the name itself always matches).
    fn also(self) -> &'static [&'static str] {
        match self {
            Dest::Section(Section::Home) => &["start", "news", "feed"],
            Dest::Section(Section::Games) => &["library", "play", "store"],
            Dest::Section(Section::Create) => &["projects", "editor", "scenes", "make", "new project", "objects"],
            Dest::Section(Section::Messages) => &["chat", "inbox", "dm", "conversations", "groups"],
            Dest::Section(Section::Profile) => &["account", "me", "sign in", "sign out"],
            Dest::Page(Page::Community) => &["showcase", "creators", "featured", "levels"],
            Dest::Page(Page::Marketplace) => &["shop", "assets", "models", "textures", "sounds", "workshop", "get"],
            Dest::Page(Page::Friends) => &["people", "requests", "add friend"],
            Dest::Page(Page::Forums) => &["posts", "community", "discuss"],
            Dest::Page(Page::Servers) => &["multiplayer", "join", "online"],
            Dest::Page(Page::Notifications) => &["alerts", "bell"],
            Dest::Page(Page::Achievements) => &["level", "trophies", "badges"],
            Dest::Page(Page::Settings) => {
                &["options", "preferences", "appearance", "reduce motion", "privacy", "security", "delete account"]
            }
            Dest::Page(Page::About) => &["version", "help", "data folder"],
            Dest::Page(_) => &[],
        }
    }
    /// The list's first part (the sections) ends after this one: a line goes under it.
    pub fn last_section(self) -> bool {
        self == Dest::Section(Section::Profile)
    }
}

impl Page {
    /// The section whose stack a listed page opens in (Messages, the forums and notifications on Home, the servers on Games,
    /// the account's pages on Profile).
    pub fn home(self) -> Section {
        match self {
            Page::Messages | Page::Chat | Page::NewGroup | Page::Saved => Section::Messages,
            Page::Forums | Page::ForumSection | Page::ForumThread | Page::NewThread => Section::Home,
            Page::Notifications | Page::Community => Section::Home,
            Page::Servers | Page::ServerInfo | Page::Marketplace | Page::MarketItem | Page::NewListing | Page::Downloads => Section::Games,
            _ => Section::Profile,
        }
    }
}

/// The side menu's search: the places whose name (first) or other words start with what was typed, word by word, ignoring
/// case; all of them for an empty search. Names that match come before other words that match.
pub fn search(query: &str) -> Vec<Dest> {
    let q = query.trim().to_lowercase();
    if q.is_empty() {
        return DESTINATIONS.to_vec();
    }
    // a word of the text starts with the query (or the whole text does, for a query of several words)
    let hit = |text: &str| {
        let t = text.to_lowercase();
        t.starts_with(&q) || t.split(|c: char| !c.is_alphanumeric()).any(|w| !w.is_empty() && w.starts_with(&q))
    };
    let mut by_name: Vec<Dest> = DESTINATIONS.iter().copied().filter(|d| hit(d.name())).collect();
    for d in DESTINATIONS {
        if !by_name.contains(&d) && d.also().iter().any(|w| hit(w)) {
            by_name.push(d);
        }
    }
    by_name
}

/// What the app runs on: what it can do there decides what it shows.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Device {
    /// Windows, Linux, macOS: other editor versions are installed beside the launcher and their files can be checked.
    Desktop,
    /// iOS and Android.
    Phone,
    /// The browser test version (WebAssembly).
    Web,
}

impl Device {
    /// The device this program was built for.
    pub fn current() -> Device {
        if cfg!(target_os = "emscripten") {
            Device::Web
        } else if cfg!(any(target_os = "android", target_os = "ios")) {
            Device::Phone
        } else {
            Device::Desktop
        }
    }
    /// Installed editor versions and Verify files exist here (they do nothing on a phone or in a browser).
    pub fn has_installs(self) -> bool {
        self == Device::Desktop
    }
    /// Programs start beside this one (the full editor, the player).
    pub fn starts_programs(self) -> bool {
        self == Device::Desktop
    }
}

/// The Settings page's rows on `device`, in the launcher's groups: your account, then this app. Settings that only mean something
/// on a PC (the tray, start-up and updates, other editor versions, anti-cheat, game library folders, the loading screen, voice,
/// crash reports, controllers) are left out on a phone and in a browser; This device (editor versions, Verify files) is a PC's.
pub fn settings_rows(device: Device) -> Vec<Page> {
    let mut rows = vec![Page::Security, Page::Privacy, Page::Alerts, Page::Appearance, Page::Storage];
    if device.has_installs() {
        rows.push(Page::Device);
    }
    rows.push(Page::About);
    rows
}

/// What tapping a tab did.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Tap {
    /// Another section is shown (with the page it was left on).
    Switched,
    /// The section shown was tapped again on a page it had opened: back to its first page.
    ToFirstPage,
    /// The section shown was tapped again on its first page: scroll to the top.
    ToTop,
}

/// What Escape or a phone's back button did (a sheet over the page is closed by the app before this).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum BackKey {
    /// Back one page in the section.
    Popped,
    /// On a section's first page: Home is shown.
    WentHome,
    /// Already on Home's first page: nothing to go back to.
    Nothing,
}

/// The section shown, and each section's pages (the first is always Main).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Nav {
    pub section: Section,
    stacks: [Vec<Page>; 5],
}

impl Default for Nav {
    fn default() -> Self {
        Nav { section: Section::Home, stacks: std::array::from_fn(|i| vec![SECTIONS[i].0.root()]) }
    }
}

impl Nav {
    fn stack(&self) -> &Vec<Page> {
        &self.stacks[self.section.index()]
    }
    fn stack_mut(&mut self) -> &mut Vec<Page> {
        let i = self.section.index();
        &mut self.stacks[i]
    }
    /// Show a section, on the page it was left on.
    pub fn go(&mut self, s: Section) {
        self.section = s;
    }
    /// A tab (or the sidebar's row) was tapped: another section is shown; the one shown goes back to its first page, or,
    /// on its first page, scrolls to the top (as a phone's tab bar does).
    pub fn tap(&mut self, s: Section) -> Tap {
        if s != self.section {
            self.section = s;
            Tap::Switched
        } else if self.stack().len() > 1 {
            self.stack_mut().truncate(1);
            Tap::ToFirstPage
        } else {
            Tap::ToTop
        }
    }
    /// Open a page in the section shown. Opening the page already on top does nothing; a page that is lower in the stack is
    /// brought back to the top by going back to it; Main goes back to the first page.
    pub fn open(&mut self, p: Page) {
        let stack = self.stack_mut();
        if p == Page::Main || p == stack[0] {
            stack.truncate(1);
        } else if let Some(i) = stack.iter().position(|&x| x == p) {
            stack.truncate(i + 1);
        } else {
            stack.push(p);
        }
    }
    /// Back one page in the section shown; false when already on its first page.
    pub fn back(&mut self) -> bool {
        let stack = self.stack_mut();
        if stack.len() > 1 {
            stack.pop();
            true
        } else {
            false
        }
    }
    /// Escape or a phone's back button: back one page, or from a section's first page to Home.
    pub fn back_key(&mut self) -> BackKey {
        if self.back() {
            BackKey::Popped
        } else if self.section != Section::Home {
            self.section = Section::Home;
            BackKey::WentHome
        } else {
            BackKey::Nothing
        }
    }
    /// The page on top in the section shown.
    pub fn page(&self) -> Page {
        *self.stack().last().unwrap_or(&Page::Main)
    }
    /// How many pages the section shown has open (1: its first page).
    pub fn depth(&self) -> usize {
        self.stack().len()
    }
    /// The page shown has a Back button (it is not the section's first).
    pub fn can_go_back(&self) -> bool {
        self.stack().len() > 1
    }
    /// Signed out: in every section, pages that need an account are closed (Profile then shows the sign-in).
    pub fn signed_out(&mut self) {
        for stack in self.stacks.iter_mut() {
            if let Some(i) = stack.iter().position(|p| p.needs_account()) {
                stack.truncate(i.max(1));
            }
        }
    }
    /// Signed in: the sign-in page closes wherever it was open (the page under it shows, the one that needed the account).
    pub fn signed_in(&mut self) {
        for stack in self.stacks.iter_mut() {
            if let Some(i) = stack.iter().position(|p| *p == Page::SignIn) {
                stack.truncate(i.max(1));
            }
        }
    }
    /// Go to a place the side menu (or the PC's sidebar) lists: its section, on its first page, with the page opened over it.
    /// True when what is shown changed.
    pub fn go_to(&mut self, d: Dest) -> bool {
        let before = (self.section, self.stack().clone());
        match d {
            Dest::Section(s) => {
                self.section = s;
                self.stack_mut().truncate(1);
            }
            Dest::Page(p) => {
                self.section = p.home();
                self.stack_mut().truncate(1);
                self.open(p);
            }
        }
        (self.section, self.stack().clone()) != before
    }
    /// The side menu's row for what is shown: a section's first page, or the listed page nearest the top of the stack (a
    /// conversation is inside Messages, a post inside Forums, This device inside Settings), else the section.
    pub fn current_dest(&self) -> Option<Dest> {
        let listed = self
            .stack()
            .iter()
            .rev()
            .copied()
            .find(|p| *p != Page::Main && p.home() == self.section && DESTINATIONS.contains(&Dest::Page(*p)));
        Some(listed.map(Dest::Page).unwrap_or(Dest::Section(self.section)))
    }
    /// A page's heading in the section shown (its first page is titled by the section, but for Profile's).
    pub fn title_of(&self, p: Page) -> &'static str {
        if (p == Page::Main || p == self.section.root()) && self.section != Section::Profile {
            self.section.name()
        } else {
            p.title()
        }
    }
    /// The heading of what is shown.
    pub fn title(&self) -> &'static str {
        self.title_of(self.page())
    }
    /// The page Back goes to (the one under the top), if any.
    pub fn parent(&self) -> Option<Page> {
        let s = self.stack();
        if s.len() > 1 {
            Some(s[s.len() - 2])
        } else {
            None
        }
    }
    /// The title of the page Back goes to (the one under the top), for the Back button's words.
    pub fn parent_title(&self) -> &'static str {
        let s = self.stack();
        if s.len() > 1 {
            self.title_of(s[s.len() - 2])
        } else {
            ""
        }
    }
    pub fn section_index(&self) -> usize {
        self.section.index()
    }
    /// Where the person is, as text to keep between runs: the section and its open pages ("profile/settings/about").
    /// Delete account, a conversation, a section, a post and the pages that make something new are never kept.
    pub fn place(&self) -> String {
        let mut s = self.section.name().to_ascii_lowercase();
        for p in self.stack().iter().skip(1).take_while(|p| p.kept()) {
            s.push('/');
            s.push_str(p.key());
        }
        s
    }
    /// Which page is shown, with every page under it (a conversation and a post too): the key its scroll position is kept by.
    pub fn key(&self) -> String {
        let mut s = self.section.name().to_ascii_lowercase();
        for p in self.stack().iter().skip(1) {
            s.push('/');
            s.push_str(p.key());
        }
        s
    }
    /// The same place one page back (the page a back swipe uncovers); None on a section's first page.
    pub fn popped(&self) -> Option<Nav> {
        let mut n = self.clone();
        if n.back() {
            Some(n)
        } else {
            None
        }
    }
    /// A place [`Nav::place`] wrote, read back; None for text it does not know (the app then starts on Home).
    pub fn from_place(text: &str) -> Option<Nav> {
        let mut parts = text.trim().split('/');
        let first = parts.next()?;
        let section = Section::named(first)?;
        let mut n = Nav { section, ..Nav::default() };
        for part in parts {
            let p = PAGES.iter().find(|(_, k)| *k == part)?.0;
            if !p.kept() {
                return None;
            }
            n.open(p);
        }
        Some(n)
    }
}

/// The words on a badge for `n` new things: none for 0, the number up to 9, then "9+".
pub fn badge_text(n: usize) -> Option<String> {
    match n {
        0 => None,
        1..=9 => Some(n.to_string()),
        _ => Some("9+".into()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn five_sections_in_order() {
        let names: Vec<&str> = SECTIONS.iter().map(|(_, n)| *n).collect();
        assert_eq!(names, ["Home", "Games", "Create", "Messages", "Profile"]);
        let mut n = Nav::default();
        assert_eq!((n.section, n.title(), n.section_index()), (Section::Home, "Home", 0));
        n.go(Section::Create);
        assert_eq!((n.title(), n.section_index(), n.page()), ("Create", 2, Page::Main));
        assert!(!n.can_go_back());
    }

    #[test]
    fn create_is_projects_and_editor_and_messages_is_a_tab() {
        // places kept by older versions still open (Projects and Editor are Create now)
        assert_eq!(Nav::from_place("projects").unwrap().section, Section::Create);
        assert_eq!(Nav::from_place("Editor").unwrap().section, Section::Create);
        assert_eq!(Section::named("create"), Some(Section::Create));
        assert_eq!(Section::named("nope"), None);
        // Messages' first page is the conversation list: a conversation opens over it, and Back comes back to it
        let mut n = Nav::default();
        n.go(Section::Messages);
        assert_eq!((n.page(), n.title(), n.can_go_back()), (Page::Messages, "Messages", false));
        n.open(Page::Chat);
        assert_eq!((n.parent(), n.parent_title()), (Some(Page::Messages), "Messages"));
        assert_eq!(n.place(), "messages");
        assert!(n.back());
        assert!(!n.back());
        assert_eq!(n.page(), Page::Messages);
        assert_eq!(n.tap(Section::Messages), Tap::ToTop);
        n.open(Page::Main); // the first page, whatever it is
        assert_eq!(n.page(), Page::Messages);
        let m = Nav::from_place("messages").unwrap();
        assert_eq!((m.section, m.page(), m.depth()), (Section::Messages, Page::Messages, 1));
        // signing out keeps the list as the first page (it shows a sign-in note)
        n.open(Page::NewGroup);
        n.signed_out();
        assert_eq!(n.page(), Page::Messages);
        assert_eq!(Page::Chat.home(), Section::Messages);
    }

    #[test]
    fn profile_pages_stack_and_back() {
        let mut n = Nav::default();
        n.go(Section::Profile);
        n.open(Page::Settings);
        assert_eq!((n.section, n.page(), n.title()), (Section::Profile, Page::Settings, "Settings"));
        assert_eq!(n.parent_title(), "Profile");
        n.open(Page::Delete);
        assert!(n.can_go_back());
        assert_eq!(n.parent_title(), "Settings");
        n.open(Page::Delete); // the page on top again: nothing changes
        assert!(n.back());
        assert_eq!(n.page(), Page::Settings);
        n.open(Page::About);
        n.open(Page::Settings); // lower in the stack: back to it
        assert_eq!(n.page(), Page::Settings);
        assert!(n.back());
        assert!(!n.back());
        assert_eq!(n.page(), Page::Main);
    }

    #[test]
    fn each_section_keeps_its_own_pages() {
        let mut n = Nav::default();
        // Home opens Notifications in its own stack: Back returns to Home, not to Profile.
        n.open(Page::Notifications);
        assert_eq!((n.section, n.title(), n.parent_title()), (Section::Home, "Notifications", "Home"));
        n.go(Section::Profile);
        n.open(Page::Friends);
        n.go(Section::Games);
        assert!(!n.can_go_back());
        n.go(Section::Home);
        assert_eq!(n.page(), Page::Notifications);
        n.go(Section::Profile);
        assert_eq!(n.page(), Page::Friends);
        assert!(n.back());
        assert_eq!(n.page(), Page::Main);
        n.go(Section::Home);
        assert_eq!(n.page(), Page::Notifications);
    }

    #[test]
    fn tapping_tabs() {
        let mut n = Nav::default();
        assert_eq!(n.tap(Section::Profile), Tap::Switched);
        n.open(Page::Settings);
        n.open(Page::About);
        assert_eq!(n.tap(Section::Games), Tap::Switched);
        assert_eq!(n.tap(Section::Profile), Tap::Switched);
        assert_eq!(n.page(), Page::About); // left where it was
        assert_eq!(n.tap(Section::Profile), Tap::ToFirstPage);
        assert_eq!(n.page(), Page::Main);
        assert_eq!(n.tap(Section::Profile), Tap::ToTop);
        assert_eq!(n.page(), Page::Main);
    }

    #[test]
    fn back_key() {
        let mut n = Nav::default();
        n.go(Section::Profile);
        n.open(Page::Settings);
        assert_eq!(n.back_key(), BackKey::Popped);
        assert_eq!(n.back_key(), BackKey::WentHome);
        assert_eq!(n.section, Section::Home);
        assert_eq!(n.back_key(), BackKey::Nothing);
        n.open(Page::Friends);
        assert_eq!(n.back_key(), BackKey::Popped);
        assert_eq!((n.section, n.page()), (Section::Home, Page::Main));
    }

    #[test]
    fn signing_out_leaves_account_pages() {
        let mut n = Nav::default();
        n.open(Page::Notifications);
        n.go(Section::Profile);
        n.open(Page::Settings);
        n.open(Page::Delete);
        n.signed_out();
        assert_eq!(n.page(), Page::Settings);
        n.open(Page::Friends);
        n.signed_out();
        assert_eq!(n.page(), Page::Settings);
        n.go(Section::Home);
        assert_eq!(n.page(), Page::Main); // Home's Notifications closed too
        let mut m = Nav::default();
        m.go(Section::Profile);
        m.open(Page::Notifications);
        m.signed_out();
        assert_eq!(m.page(), Page::Main);
    }

    #[test]
    fn places_are_kept_and_read_back() {
        let mut n = Nav::default();
        assert_eq!(n.place(), "home");
        n.go(Section::Profile);
        n.open(Page::Settings);
        n.open(Page::About);
        assert_eq!(n.place(), "profile/settings/about");
        let back = Nav::from_place("profile/settings/about").unwrap();
        assert_eq!((back.section, back.page(), back.parent_title()), (Section::Profile, Page::About, "Settings"));
        n.back();
        n.open(Page::Delete);
        assert_eq!(n.place(), "profile/settings"); // Delete account is never kept
        assert_eq!(Nav::from_place("Games").unwrap().section, Section::Games);
        assert_eq!(Nav::from_place("home/notifications").unwrap().page(), Page::Notifications);
        assert!(Nav::from_place("store").is_none());
        assert!(Nav::from_place("profile/delete").is_none());
        assert!(Nav::from_place("profile/what").is_none());
        assert!(Nav::from_place("").is_none());
    }

    #[test]
    fn messages_servers_and_forums_pages() {
        // Home > Messages > a chat: Back goes to the list, then Home
        let mut n = Nav::default();
        n.open(Page::Messages);
        n.open(Page::Chat);
        assert_eq!((n.section, n.page(), n.parent()), (Section::Home, Page::Chat, Some(Page::Messages)));
        assert_eq!(n.parent_title(), "Messages");
        assert_eq!(n.place(), "home/messages"); // a conversation is not kept
        assert_eq!(n.back_key(), BackKey::Popped);
        assert_eq!(n.back_key(), BackKey::Popped);
        assert_eq!((n.page(), n.parent()), (Page::Main, None));
        // Games > Servers, kept and read back
        n.go(Section::Games);
        n.open(Page::Servers);
        assert_eq!((n.title(), n.parent_title(), n.place()), ("Servers", "Games", "games/servers".to_string()));
        assert_eq!(Nav::from_place("games/servers").unwrap().page(), Page::Servers);
        // Home > Forums > a section > a post: only Forums is kept
        n.go(Section::Home);
        n.open(Page::Forums);
        n.open(Page::ForumSection);
        n.open(Page::ForumThread);
        assert_eq!(n.place(), "home/forums");
        assert!(Nav::from_place("home/forums/section").is_none());
        assert!(Nav::from_place("home/messages/chat").is_none());
        // signing out closes Messages (it needs an account) but not the forums (they can be read signed out)
        n.go(Section::Profile);
        n.open(Page::Messages);
        n.open(Page::Chat);
        n.signed_out();
        assert_eq!(n.page(), Page::Main);
        n.go(Section::Home);
        assert_eq!(n.page(), Page::ForumThread);
        assert!(Page::NewThread.needs_account() && !Page::Servers.needs_account() && !Page::Forums.needs_account());
    }

    #[test]
    fn badges() {
        assert_eq!(badge_text(0), None);
        assert_eq!(badge_text(3).as_deref(), Some("3"));
        assert_eq!(badge_text(12).as_deref(), Some("9+"));
    }

    #[test]
    fn keys_titles_and_the_page_a_swipe_uncovers() {
        let mut n = Nav::default();
        assert_eq!(n.key(), "home");
        assert!(n.popped().is_none());
        n.open(Page::Messages);
        n.open(Page::Chat);
        assert_eq!(n.key(), "home/messages/chat"); // a conversation has its own key (place() leaves it out)
        let under = n.popped().unwrap();
        assert_eq!((under.page(), under.key()), (Page::Messages, "home/messages".to_string()));
        assert_eq!(n.page(), Page::Chat); // unchanged
        assert!(Page::Main.large_title() && Page::Settings.large_title() && Page::Messages.large_title());
        assert!(!Page::Chat.large_title() && !Page::SignIn.large_title() && !Page::ForumThread.large_title());
    }

    #[test]
    fn the_side_menus_search() {
        let names = |q: &str| search(q).iter().map(|d| d.name()).collect::<Vec<_>>();
        assert_eq!(search("").len(), DESTINATIONS.len());
        assert_eq!(names("set"), ["Settings"]);
        assert_eq!(names("  FRI "), ["Friends"]);
        assert_eq!(names("chat"), ["Messages"]); // another word for it
        assert_eq!(names("library"), ["Games"]);
        assert_eq!(names("pro"), ["Profile", "Create"]); // names first, then other words ("projects" is Create's)
        assert_eq!(names("editor"), ["Create"]);
        assert_eq!(names("delete account"), ["Settings"]);
        assert_eq!(names("shop"), ["Marketplace"]);
        assert_eq!(names("showcase"), ["Community"]);
        assert_eq!(names("community"), ["Community", "Forums"]); // the name first, then Forums' other word
        assert!(names("zzz").is_empty());
        assert_eq!(names("s")[..2], ["Servers", "Settings"]); // names before other words ("sign in" is Profile's)
        assert!(names("s").contains(&"Profile"));
    }

    #[test]
    fn the_sign_in_page_opens_over_anything_and_closes_on_signing_in() {
        let mut n = Nav::default();
        n.open(Page::Forums);
        n.open(Page::SignIn);
        assert_eq!((n.page(), n.title(), n.parent_title()), (Page::SignIn, "Sign in", "Forums"));
        assert!(!Page::SignIn.needs_account());
        assert_eq!(n.place(), "home/forums"); // never kept: the app opens on the page under it
        assert!(Nav::from_place("home/signin").is_none());
        n.go(Section::Profile);
        n.open(Page::SignIn);
        n.signed_in();
        assert_eq!(n.page(), Page::Main); // Profile's own page, now the signed-in profile
        n.go(Section::Home);
        assert_eq!(n.page(), Page::Forums); // back where the sign-in was asked for
        assert!(n.back_key() == BackKey::Popped && n.page() == Page::Main);
        n.open(Page::SignIn);
        assert_eq!(n.back_key(), BackKey::Popped); // Back leaves the sign-in page
        assert_eq!(n.page(), Page::Main);
    }

    #[test]
    fn side_menu_places() {
        let names: Vec<&str> = DESTINATIONS.iter().map(|d| d.name()).collect();
        assert_eq!(
            names,
            [
                "Home",
                "Games",
                "Create",
                "Messages",
                "Profile",
                "Community",
                "Marketplace",
                "Friends",
                "Forums",
                "Servers",
                "Notifications",
                "Achievements",
                "Settings",
                "About"
            ]
        );
        assert_eq!(DESTINATIONS.iter().filter(|d| d.last_section()).count(), 1);
        let mut n = Nav::default();
        assert_eq!(n.current_dest(), Some(Dest::Section(Section::Home)));
        // a page opens over its home section's first page, wherever the person was
        n.go(Section::Create);
        assert!(n.go_to(Dest::Page(Page::Servers)));
        assert_eq!((n.section, n.page(), n.parent()), (Section::Games, Page::Servers, Some(Page::Main)));
        assert_eq!(n.current_dest(), Some(Dest::Page(Page::Servers)));
        assert!(n.go_to(Dest::Section(Section::Messages)));
        assert_eq!((n.section, n.depth(), n.page()), (Section::Messages, 1, Page::Messages));
        assert!(!n.go_to(Dest::Section(Section::Messages))); // already there
        n.open(Page::Chat);
        assert_eq!(n.current_dest(), Some(Dest::Section(Section::Messages))); // a conversation is inside Messages
        assert!(n.go_to(Dest::Page(Page::Settings)));
        assert_eq!((n.section, n.page(), n.parent_title()), (Section::Profile, Page::Settings, "Profile"));
        assert!(n.go_to(Dest::Section(Section::Profile))); // a section goes to its first page
        assert_eq!(n.page(), Page::Main);
        n.go(Section::Messages);
        assert_eq!(n.page(), Page::Chat); // the other sections keep their pages
    }

    #[test]
    fn profile_and_settings_pages() {
        // Profile > a friend's profile: never kept (it is about one person), needs an account; Achievements does not
        let mut n = Nav::default();
        n.go(Section::Profile);
        n.open(Page::Person);
        assert_eq!((n.title(), n.parent_title(), n.place()), ("Profile", "Profile", "profile".to_string()));
        assert!(Nav::from_place("profile/person").is_none());
        n.back();
        n.open(Page::Achievements);
        assert_eq!(n.place(), "profile/achievements");
        assert!(Page::Person.needs_account() && Page::Security.needs_account() && !Page::Achievements.needs_account());
        assert!(!Page::Privacy.needs_account() && !Page::Appearance.needs_account());
        // Settings' sub-pages stack over Settings and are kept
        n.open(Page::Settings);
        n.open(Page::Privacy);
        assert_eq!((n.parent_title(), n.place()), ("Settings", "profile/achievements/settings/privacy".to_string()));
        let back = Nav::from_place("profile/settings/appearance").unwrap();
        assert_eq!((back.page(), back.title()), (Page::Appearance, "Appearance"));
        n.signed_out();
        assert_eq!(n.page(), Page::Privacy); // still there signed out (it says what needs an account)
        n.open(Page::Security);
        n.signed_out();
        assert_eq!(n.page(), Page::Privacy);
        assert!(n.go_to(Dest::Page(Page::Achievements)));
        assert_eq!((n.section, n.depth(), n.current_dest()), (Section::Profile, 2, Some(Dest::Page(Page::Achievements))));
    }

    #[test]
    fn this_device_only_on_a_pc() {
        let common = [Page::Security, Page::Privacy, Page::Alerts, Page::Appearance, Page::Storage];
        assert_eq!(settings_rows(Device::Desktop), [&common[..], &[Page::Device, Page::About]].concat());
        assert_eq!(settings_rows(Device::Phone), [&common[..], &[Page::About]].concat());
        assert_eq!(settings_rows(Device::Web), settings_rows(Device::Phone));
        assert!(!Device::Web.starts_programs());
        if cfg!(target_os = "linux") {
            assert_eq!(Device::current(), Device::Desktop);
        }
    }
}
