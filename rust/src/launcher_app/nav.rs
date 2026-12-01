//! Where the app is: one of the five sections (the bottom tab bar on a phone, the sidebar on a PC), and inside Profile a
//! stack of pages with a Back button. Pure: no engine, no window, so it is tested as is.

/// The five sections, in the tab bar's order.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Section {
    Home,
    Games,
    Projects,
    Editor,
    Profile,
}

pub const SECTIONS: [(Section, &str); 5] = [
    (Section::Home, "Home"),
    (Section::Games, "Games"),
    (Section::Projects, "Projects"),
    (Section::Editor, "Editor"),
    (Section::Profile, "Profile"),
];

/// The pages inside Profile.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum ProfilePage {
    /// Signed out: the sign-in form. Signed in: the profile card and the links below.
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
}

impl ProfilePage {
    pub fn title(self) -> &'static str {
        match self {
            ProfilePage::Main => "Profile",
            ProfilePage::Edit => "Edit profile",
            ProfilePage::Friends => "Friends",
            ProfilePage::Notifications => "Notifications",
            ProfilePage::Settings => "Settings",
            ProfilePage::Device => "This device",
            ProfilePage::Delete => "Delete account",
            ProfilePage::About => "About",
        }
    }
    /// The page needs a signed-in account.
    pub fn needs_account(self) -> bool {
        matches!(self, ProfilePage::Edit | ProfilePage::Friends | ProfilePage::Notifications | ProfilePage::Delete)
    }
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

/// The Settings page's rows on `device`.
pub fn settings_rows(device: Device) -> Vec<ProfilePage> {
    let mut rows = Vec::new();
    if device.has_installs() {
        rows.push(ProfilePage::Device);
    }
    rows.push(ProfilePage::About);
    rows
}

/// The section shown and, inside Profile, the pages opened (the first is always Main).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Nav {
    pub section: Section,
    stack: Vec<ProfilePage>,
}

impl Default for Nav {
    fn default() -> Self {
        Nav { section: Section::Home, stack: vec![ProfilePage::Main] }
    }
}

impl Nav {
    /// Show a section. Choosing Profile while it is shown goes back to its first page (as a phone's tab bar does).
    pub fn go(&mut self, s: Section) {
        if s == Section::Profile && self.section == Section::Profile {
            self.stack.truncate(1);
        }
        self.section = s;
    }
    /// Open a page inside Profile (and show Profile). Opening the page already on top does nothing; a page that is lower in
    /// the stack is brought back to the top by going back to it.
    pub fn open(&mut self, p: ProfilePage) {
        self.section = Section::Profile;
        if p == ProfilePage::Main {
            self.stack.truncate(1);
            return;
        }
        if let Some(i) = self.stack.iter().position(|&x| x == p) {
            self.stack.truncate(i + 1);
        } else {
            self.stack.push(p);
        }
    }
    /// Back one page in Profile; false when already on its first page.
    pub fn back(&mut self) -> bool {
        if self.stack.len() > 1 {
            self.stack.pop();
            true
        } else {
            false
        }
    }
    /// The Profile page on top.
    pub fn page(&self) -> ProfilePage {
        *self.stack.last().unwrap_or(&ProfilePage::Main)
    }
    /// The page that shows a Back button (not the first).
    pub fn can_go_back(&self) -> bool {
        self.section == Section::Profile && self.stack.len() > 1
    }
    /// Signed out: pages that need an account fall back to Main (the sign-in form).
    pub fn signed_out(&mut self) {
        if let Some(i) = self.stack.iter().position(|p| p.needs_account()) {
            self.stack.truncate(i.max(1));
        }
    }
    /// The heading of what is shown.
    pub fn title(&self) -> &'static str {
        match self.section {
            Section::Profile => self.page().title(),
            s => SECTIONS.iter().find(|(x, _)| *x == s).map(|(_, n)| *n).unwrap_or(""),
        }
    }
    /// The title of the page Back goes to (the one under the top), for the Back button's words.
    pub fn parent_title(&self) -> &'static str {
        if self.stack.len() > 1 {
            self.stack[self.stack.len() - 2].title()
        } else {
            ""
        }
    }
    pub fn section_index(&self) -> usize {
        SECTIONS.iter().position(|(s, _)| *s == self.section).unwrap_or(0)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn five_sections_in_order() {
        let names: Vec<&str> = SECTIONS.iter().map(|(_, n)| *n).collect();
        assert_eq!(names, ["Home", "Games", "Projects", "Editor", "Profile"]);
        let mut n = Nav::default();
        assert_eq!((n.section, n.title(), n.section_index()), (Section::Home, "Home", 0));
        n.go(Section::Editor);
        assert_eq!((n.title(), n.section_index()), ("Editor", 3));
        assert!(!n.can_go_back());
    }

    #[test]
    fn profile_pages_stack_and_back() {
        let mut n = Nav::default();
        n.open(ProfilePage::Settings);
        assert_eq!((n.section, n.page(), n.title()), (Section::Profile, ProfilePage::Settings, "Settings"));
        n.open(ProfilePage::Delete);
        assert!(n.can_go_back());
        assert_eq!(n.parent_title(), "Settings");
        n.open(ProfilePage::Delete); // the page on top again: nothing changes
        assert!(n.back());
        assert_eq!(n.page(), ProfilePage::Settings);
        n.open(ProfilePage::About);
        n.open(ProfilePage::Settings); // lower in the stack: back to it
        assert_eq!(n.page(), ProfilePage::Settings);
        assert!(n.back());
        assert!(!n.back());
        assert_eq!(n.page(), ProfilePage::Main);
        // Leaving Profile keeps its page; choosing Profile while it is shown goes to its first page.
        n.open(ProfilePage::Friends);
        n.go(Section::Games);
        n.go(Section::Profile);
        assert_eq!(n.page(), ProfilePage::Friends);
        n.go(Section::Profile);
        assert_eq!(n.page(), ProfilePage::Main);
    }

    #[test]
    fn signing_out_leaves_account_pages() {
        let mut n = Nav::default();
        n.open(ProfilePage::Settings);
        n.open(ProfilePage::Delete);
        n.signed_out();
        assert_eq!(n.page(), ProfilePage::Settings);
        n.open(ProfilePage::Friends);
        n.signed_out();
        assert_eq!(n.page(), ProfilePage::Settings);
        let mut m = Nav::default();
        m.open(ProfilePage::Notifications);
        m.signed_out();
        assert_eq!(m.page(), ProfilePage::Main);
    }

    #[test]
    fn this_device_only_on_a_pc() {
        assert_eq!(settings_rows(Device::Desktop), [ProfilePage::Device, ProfilePage::About]);
        assert_eq!(settings_rows(Device::Phone), [ProfilePage::About]);
        assert_eq!(settings_rows(Device::Web), [ProfilePage::About]);
        assert!(!Device::Web.starts_programs());
        if cfg!(target_os = "linux") {
            assert_eq!(Device::current(), Device::Desktop);
        }
    }
}
