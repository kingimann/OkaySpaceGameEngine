//! How long the editor's own work takes each frame, per screen (the scene, Objects, Object Settings, Add, More, Play, the
//! Projects page), not counting the 3D picture (the software raster is timed apart and taken off). Turned on by the
//! OKAY_PERF_DUMP variable (a file path): every 30 frames of a screen the file is written again with each screen's frame
//! count, median, 95th percentile and worst time in milliseconds. Off, nothing is timed. Our own code.

use std::collections::BTreeMap;

/// The frames kept per screen (the newest).
const KEEP: usize = 600;

#[derive(Default, Debug)]
pub struct Perf {
    /// Where the summary goes (None: off).
    pub path: Option<String>,
    samples: BTreeMap<String, Vec<f64>>,
    /// The 3D picture's time this frame (taken off the frame's time).
    pub raster_ms: f64,
}

/// (frames, median, 95th percentile, worst) of a list of times.
pub fn stats(v: &[f64]) -> (usize, f64, f64, f64) {
    if v.is_empty() {
        return (0, 0.0, 0.0, 0.0);
    }
    let mut s = v.to_vec();
    s.sort_by(|a, b| a.total_cmp(b));
    let at = |q: f64| s[((s.len() - 1) as f64 * q).round() as usize];
    (s.len(), at(0.5), at(0.95), s[s.len() - 1])
}

impl Perf {
    /// On when OKAY_PERF_DUMP names a file.
    pub fn from_env() -> Perf {
        Perf { path: std::env::var("OKAY_PERF_DUMP").ok().filter(|p| !p.is_empty()), ..Default::default() }
    }
    pub fn on(&self) -> bool {
        self.path.is_some()
    }
    /// One frame of `screen` took `ms` (the picture's time already taken off).
    pub fn add(&mut self, screen: &str, ms: f64) {
        if !self.on() {
            return;
        }
        let v = self.samples.entry(screen.to_string()).or_default();
        v.push(ms.max(0.0));
        if v.len() > KEEP {
            v.remove(0);
        }
        if v.len().is_multiple_of(30) {
            self.write();
        }
    }
    /// The summary as text: one line per screen.
    pub fn summary(&self) -> String {
        let mut out = String::from("screen frames median_ms p95_ms worst_ms (the editor's own work, without the 3D picture)\n");
        for (k, v) in &self.samples {
            let (n, med, p95, worst) = stats(v);
            out += &format!("{} {} {:.3} {:.3} {:.3}\n", k, n, med, p95, worst);
        }
        out
    }
    fn write(&self) {
        if let Some(p) = &self.path {
            let _ = std::fs::write(p, self.summary());
        }
    }
}

/// A value worked out once and kept until its key changes (what a list shows, built again only after an edit, an undo, a
/// new selection or a new search).
#[derive(Debug)]
pub struct Memo<K: PartialEq, V> {
    kept: Option<(K, V)>,
    /// How many times it was worked out (for the tests and the timing).
    pub builds: u32,
}

impl<K: PartialEq, V> Default for Memo<K, V> {
    fn default() -> Self {
        Memo { kept: None, builds: 0 }
    }
}

impl<K: PartialEq, V> Memo<K, V> {
    /// The value for `key`: the kept one, else `make()` (kept for next time).
    pub fn get(&mut self, key: K, make: impl FnOnce() -> V) -> &V {
        if self.kept.as_ref().is_none_or(|(k, _)| *k != key) {
            self.builds += 1;
            self.kept = Some((key, make()));
        }
        &self.kept.as_ref().expect("just kept").1
    }
    /// Forget it (the next get builds it again).
    pub fn clear(&mut self) {
        self.kept = None;
    }
}

/// Autosave's clock, moved on only while no finger works the view: a copy is never written in the middle of a drag (the
/// time of a busy frame is added to the next idle one).
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct IdleClock {
    pending: f32,
}

impl IdleClock {
    /// This frame took `dt`; the time to pass on now (None while `busy`).
    pub fn step(&mut self, dt: f32, busy: bool) -> Option<f32> {
        self.pending += dt.max(0.0);
        if busy {
            return None;
        }
        Some(std::mem::take(&mut self.pending))
    }
}

/// Play reads the game's error log every this many frames (a tenth of a second at 60 frames), not every frame.
pub const LOG_EVERY: u32 = 6;

/// Whether frame `n` of Play reads the log (the first one does).
pub fn reads_log(n: u32) -> bool {
    n.is_multiple_of(LOG_EVERY)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_memo_builds_again_only_when_its_key_changes() {
        let mut m: Memo<(u32, String), Vec<usize>> = Memo::default();
        assert_eq!(m.get((1, "".into()), || vec![1, 2]), &vec![1, 2]);
        assert_eq!(m.get((1, "".into()), || panic!("kept: not built again")), &vec![1, 2]);
        assert_eq!(m.builds, 1);
        // an edit (a new version) or a new search builds it again
        assert_eq!(m.get((2, "".into()), || vec![3]), &vec![3]);
        assert_eq!(m.get((2, "cu".into()), || vec![4]), &vec![4]);
        assert_eq!(m.builds, 3);
        m.clear();
        m.get((2, "cu".into()), || vec![5]);
        assert_eq!(m.builds, 4);
    }

    #[test]
    fn autosave_waits_for_the_finger_and_play_reads_the_log_now_and_then() {
        let mut c = IdleClock::default();
        assert_eq!(c.step(0.1, false), Some(0.1));
        assert_eq!(c.step(0.1, true), None);
        assert_eq!(c.step(0.2, true), None);
        let t = c.step(0.1, false).unwrap();
        assert!((t - 0.4).abs() < 1e-6); // nothing lost
        assert_eq!(c.step(0.0, false), Some(0.0));
        assert!(reads_log(0) && !reads_log(1) && !reads_log(5) && reads_log(6));
    }

    #[test]
    fn stats_and_the_summary() {
        assert_eq!(stats(&[]), (0, 0.0, 0.0, 0.0));
        let v: Vec<f64> = (1..=100).map(|i| i as f64).collect();
        let (n, med, p95, worst) = stats(&v);
        assert_eq!((n, worst), (100, 100.0));
        assert!((50.0..=51.0).contains(&med) && (94.0..=96.0).contains(&p95));
        let mut off = Perf::default();
        off.add("scene", 1.0);
        assert!(off.summary().lines().count() == 1); // off: nothing kept
        let mut p = Perf {
            path: Some(std::env::temp_dir().join(format!("okay_perf_{}.txt", std::process::id())).to_string_lossy().into_owned()),
            ..Default::default()
        };
        for i in 0..30 {
            p.add("scene", i as f64 * 0.1);
        }
        let written = std::fs::read_to_string(p.path.as_ref().unwrap()).unwrap();
        assert!(written.contains("scene 30 "));
        let _ = std::fs::remove_file(p.path.as_ref().unwrap());
    }
}
