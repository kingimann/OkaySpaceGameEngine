//! How a chat message's words are laid out in its bubble: links and @mentions picked out, emoji drawn as the chat's own
//! drawings (the font has no emoji: [`crate::Frame::emoji`], the launcher's shared drawings), long words and addresses broken
//! so nothing runs past the bubble. Pure (the measuring is passed in), so it is tested as is. Our own rules, written from what
//! the launcher's chat already shows (launcher/ChatText.cpp: its emoji keys and short codes) and from Unicode's code charts for
//! which code points are emoji, variation selectors, skin tones and joiners; no code from anywhere else.

/// How a word is drawn.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Style {
    Plain,
    /// An http(s) address.
    Link,
    /// "@name".
    Mention,
}

/// One piece of a message.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Piece {
    Word(String, Style),
    /// One of the chat's drawings ("heart", "laugh", ...; "unknown" for an emoji it has no drawing for).
    Emoji(&'static str),
    Space,
    Break,
}

/// A piece placed on a line: `x` from the line's start.
#[derive(Clone, Debug, PartialEq)]
pub struct Placed {
    pub x: f32,
    pub line: usize,
    pub piece: Piece,
    pub w: f32,
}

/// The laid-out message: its pieces, its widest line and how many lines.
#[derive(Clone, Debug, PartialEq)]
pub struct Layout {
    pub placed: Vec<Placed>,
    pub width: f32,
    pub lines: usize,
}

/// The drawing for a Unicode emoji (None: not an emoji).
fn emoji_key(c: char) -> Option<&'static str> {
    let k = match c as u32 {
        0x1F642 | 0x263A | 0x1F60A | 0x1F607 | 0x1F609 => "smile",
        0x1F600 | 0x1F601 | 0x1F603 | 0x1F604 | 0x1F605 => "grin",
        0x1F641 | 0x2639 | 0x1F622 | 0x1F61E | 0x1F62D | 0x1F614 => "sad",
        0x2764 | 0x2665 | 0x1F496 | 0x1F495 | 0x1F497 | 0x1F493 | 0x1F60D => "heart",
        0x1F525 => "fire",
        0x2B50 | 0x1F31F => "star",
        0x1F602 | 0x1F923 | 0x1F606 => "laugh",
        0x1F62E | 0x1F632 | 0x1F62F | 0x1F631 => "wow",
        0x1F60E => "cool",
        0x1F44D => "thumbsup",
        0x1F300..=0x1FAFF | 0x2600..=0x27BF | 0x2B00..=0x2BFF | 0x1F000..=0x1F2FF => "unknown",
        _ => return None,
    };
    Some(k)
}

/// Parts of an emoji that are not drawn on their own: variation selectors, the zero-width joiner, skin tones, keycap.
fn emoji_part(c: char) -> bool {
    matches!(c as u32, 0xFE0E | 0xFE0F | 0x200D | 0x1F3FB..=0x1F3FF | 0x20E3)
}

/// The launcher's short codes (launcher/ChatText.hpp kEmojis): a whole word that is one of them is that drawing.
fn short_code(w: &str) -> Option<&'static str> {
    Some(match w {
        ":)" | ":smile:" => "smile",
        ":D" | ":grin:" => "grin",
        ":(" | ":sad:" => "sad",
        "<3" | ":heart:" => "heart",
        ":fire:" | ":flame:" => "fire",
        ":star:" => "star",
        ":laugh:" | "xD" => "laugh",
        ":wow:" | ":o" => "wow",
        ":cool:" | ":sunglasses:" => "cool",
        ":thumbsup:" | ":+1:" => "thumbsup",
        _ => return None,
    })
}

fn style_of(w: &str) -> Style {
    if w.starts_with("http://") || w.starts_with("https://") {
        Style::Link
    } else if w.len() > 1 && w.starts_with('@') && w[1..].chars().next().is_some_and(|c| c.is_alphanumeric() || c == '_') {
        Style::Mention
    } else {
        Style::Plain
    }
}

/// A message's pieces: words (with their style), emoji, spaces and line breaks.
pub fn pieces(body: &str) -> Vec<Piece> {
    let mut out = Vec::new();
    for (li, line) in body.split('\n').enumerate() {
        if li > 0 {
            out.push(Piece::Break);
        }
        for (wi, word) in line.split(' ').enumerate() {
            if wi > 0 {
                out.push(Piece::Space);
            }
            if word.is_empty() {
                continue;
            }
            if let Some(k) = short_code(word) {
                out.push(Piece::Emoji(k));
                continue;
            }
            // a word with emoji inside it: the letters around them stay words
            let style = style_of(word);
            let mut cur = String::new();
            for c in word.chars() {
                if style == Style::Plain || style == Style::Mention {
                    if emoji_part(c) {
                        continue;
                    }
                    if let Some(k) = emoji_key(c) {
                        if !cur.is_empty() {
                            out.push(Piece::Word(std::mem::take(&mut cur), style));
                        }
                        out.push(Piece::Emoji(k));
                        continue;
                    }
                }
                cur.push(c);
            }
            if !cur.is_empty() {
                out.push(Piece::Word(cur, style));
            }
        }
    }
    out
}

/// 1 to 3 emoji and nothing else: drawn big, without a bubble (as the launcher shows them).
pub fn emoji_only(p: &[Piece]) -> usize {
    let mut n = 0;
    for x in p {
        match x {
            Piece::Emoji(_) => n += 1,
            Piece::Space | Piece::Break => {}
            Piece::Word(..) => return 0,
        }
    }
    if n <= 3 {
        n
    } else {
        0
    }
}

/// Lay the pieces out in lines at most `maxw` wide: an emoji is `emoji_w` wide; a word too wide for a line by itself is broken
/// between characters; a space at the start of a wrapped line is dropped.
pub fn layout(p: &[Piece], maxw: f32, emoji_w: f32, measure: impl Fn(&str) -> f32) -> Layout {
    let space = measure(" ");
    let mut placed = Vec::new();
    let (mut x, mut line, mut width) = (0.0f32, 0usize, 0.0f32);
    let mut pending_space = false;
    let put = |placed: &mut Vec<Placed>, x: &mut f32, line: usize, piece: Piece, w: f32, width: &mut f32| {
        placed.push(Placed { x: *x, line, piece, w });
        *x += w;
        *width = width.max(*x);
    };
    for piece in p {
        match piece {
            Piece::Break => {
                line += 1;
                x = 0.0;
                pending_space = false;
            }
            Piece::Space => pending_space = true,
            Piece::Emoji(_) | Piece::Word(..) => {
                let w = match piece {
                    Piece::Word(s, _) => measure(s),
                    _ => emoji_w,
                };
                let lead = if pending_space && x > 0.0 { space } else { 0.0 };
                pending_space = false;
                if x > 0.0 && x + lead + w > maxw {
                    line += 1;
                    x = 0.0;
                } else {
                    x += lead;
                }
                if w <= maxw || !matches!(piece, Piece::Word(..)) {
                    put(&mut placed, &mut x, line, piece.clone(), w, &mut width);
                    continue;
                }
                // too wide for any line: broken between characters
                let Piece::Word(s, st) = piece else { continue };
                let mut part = String::new();
                for c in s.chars() {
                    part.push(c);
                    if part.chars().count() > 1 && x + measure(&part) > maxw {
                        part.pop();
                        let pw = measure(&part);
                        put(&mut placed, &mut x, line, Piece::Word(std::mem::take(&mut part), *st), pw, &mut width);
                        line += 1;
                        x = 0.0;
                        part.push(c);
                    }
                }
                if !part.is_empty() {
                    let pw = measure(&part);
                    put(&mut placed, &mut x, line, Piece::Word(part, *st), pw, &mut width);
                }
            }
        }
    }
    Layout { placed, width: width.min(maxw.max(0.0)), lines: line + 1 }
}

/// The first web address in a message ("" when none), for "Open link" and "Copy link".
pub fn first_link(body: &str) -> String {
    body.split([' ', '\n']).find(|w| style_of(w) == Style::Link).unwrap_or("").to_string()
}

/// The host of a web address, as "Open link" shows it ("example.com").
pub fn link_host(url: &str) -> String {
    let rest = url.split_once("://").map(|(_, r)| r).unwrap_or(url);
    let host = rest.split(['/', '?', '#']).next().unwrap_or("");
    let host = host.rsplit('@').next().unwrap_or(host);
    host.split(':').next().unwrap_or(host).to_ascii_lowercase()
}

/// Does a message match a search (every word of it, any case)?
pub fn matches(body: &str, sender: &str, query: &str) -> bool {
    let hay = format!("{} {}", body, sender).to_lowercase();
    query.split_whitespace().all(|w| hay.contains(&w.to_lowercase()))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn m(s: &str) -> f32 {
        s.chars().count() as f32 * 10.0
    }

    #[test]
    fn words_links_mentions_and_emoji() {
        let p = pieces("hi @sam see https://okay.example/x \u{1F525}\u{FE0F} :heart:");
        assert_eq!(p[0], Piece::Word("hi".into(), Style::Plain));
        assert_eq!(p[2], Piece::Word("@sam".into(), Style::Mention));
        assert_eq!(p[6], Piece::Word("https://okay.example/x".into(), Style::Link));
        assert_eq!(p[8], Piece::Emoji("fire"));
        assert_eq!(p[10], Piece::Emoji("heart"));
        assert_eq!(pieces("a\nb")[1], Piece::Break);
        // a family emoji (people joined by zero-width joiners) is drawings, never boxes; a skin tone is dropped
        let fam = pieces("\u{1F468}\u{200D}\u{1F469}\u{200D}\u{1F467}");
        assert!(fam.iter().all(|x| matches!(x, Piece::Emoji("unknown"))));
        assert_eq!(pieces("\u{1F44D}\u{1F3FD}"), vec![Piece::Emoji("thumbsup")]);
        assert_eq!(pieces("@"), vec![Piece::Word("@".into(), Style::Plain)]);
        assert_eq!(pieces("ok\u{1F602}"), vec![Piece::Word("ok".into(), Style::Plain), Piece::Emoji("laugh")]);
    }

    #[test]
    fn emoji_only_messages() {
        assert_eq!(emoji_only(&pieces("\u{2764}\u{FE0F}")), 1);
        assert_eq!(emoji_only(&pieces("\u{1F602} \u{1F602} \u{1F602}")), 3);
        assert_eq!(emoji_only(&pieces("\u{1F602}\u{1F602}\u{1F602}\u{1F602}")), 0);
        assert_eq!(emoji_only(&pieces("ha \u{1F602}")), 0);
        assert_eq!(emoji_only(&pieces("")), 0);
    }

    #[test]
    fn lines_wrap_and_long_words_break() {
        // "aaa bbb ccc" in 75: "aaa bbb" (70) then "ccc"
        let l = layout(&pieces("aaa bbb ccc"), 75.0, 20.0, m);
        assert_eq!(l.lines, 2);
        assert_eq!((l.placed[2].x, l.placed[2].line), (0.0, 1));
        assert_eq!(l.width, 70.0);
        // a 12-character address in 50 points: broken into 5 + 5 + 2, nothing past the edge
        let l = layout(&pieces("https://a.bc"), 50.0, 20.0, m);
        assert_eq!(l.lines, 3);
        assert!(l.placed.iter().all(|p| p.x + p.w <= 50.0));
        assert!(l.placed.iter().all(|p| matches!(&p.piece, Piece::Word(_, Style::Link))));
        // an emoji is emoji_w wide; a line break starts a line
        let l = layout(&pieces("a \u{1F525}\nb"), 200.0, 20.0, m);
        assert_eq!((l.lines, l.placed[1].x, l.placed[1].w, l.placed[2].line), (2, 20.0, 20.0, 1));
        assert_eq!(layout(&[], 100.0, 20.0, m).lines, 1);
    }

    #[test]
    fn links_and_search() {
        assert_eq!(first_link("look https://Example.com:8080/a?b and"), "https://Example.com:8080/a?b");
        assert_eq!(first_link("no link"), "");
        assert_eq!(link_host("https://user@Example.com:8080/a?b"), "example.com");
        assert!(matches("Bring the NEW map", "lee", "new map"));
        assert!(matches("hello", "Lee", "lee"));
        assert!(!matches("hello", "lee", "map"));
    }
}
