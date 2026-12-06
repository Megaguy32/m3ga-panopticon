//! The photo filter: what the search field means.
//!
//! A filter is matched against the path of each photo *relative to the prime folder*
//! (`Holiday/Coast/coast_01.jpg`), ignoring case. Three ways to read the text:
//!
//! * **Regex** (the default): a regular expression, found anywhere in the path.
//!   The engine is PCRE2, so its whole syntax works, including look-around
//!   (`(?!…)`, `(?<!…)`, or spelled `(*nla:…)`, `(*nlb:…)`) and back-references.
//! * **Glob**: wildcards, as in a shell: `*` any run, `?` one character, `[abc]` a set.
//!   With a wildcard the pattern must match the whole file name or the whole path;
//!   without one it is found anywhere, like a fixed string.
//! * **Fixed**: the text itself, found anywhere in the path.

use pcre2::bytes::{Regex, RegexBuilder};

/// Caps the backtracking spent on one path. Ordinary patterns need a tiny fraction of it;
/// one that explodes would otherwise stall the build of a big tree for minutes. A path that
/// runs into the cap does not pass.
const LIMIT: &str = "(*LIMIT_MATCH=100000)";

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum FilterMode {
    #[default]
    Regex,
    Glob,
    Fixed,
}

impl FilterMode {
    pub fn from_index(i: i32) -> Self {
        match i {
            1 => Self::Glob,
            2 => Self::Fixed,
            _ => Self::Regex,
        }
    }

    pub fn index(self) -> i32 {
        match self {
            Self::Regex => 0,
            Self::Glob => 1,
            Self::Fixed => 2,
        }
    }
}

#[derive(Debug)]
enum Kind {
    Off,
    Regex(Regex),
    Fixed(String),
}

/// A compiled filter. One that is empty, or whose text is not valid, hides nothing.
#[derive(Debug)]
pub struct Filter {
    kind: Kind,
    error: Option<String>,
}

impl Filter {
    pub fn new(text: &str, mode: FilterMode) -> Self {
        let text = text.trim();
        if text.is_empty() {
            return Self::off(None);
        }
        match mode {
            FilterMode::Fixed => Self::fixed(text),
            FilterMode::Regex => Self::regex(text, true),
            FilterMode::Glob => {
                if text.contains(['*', '?', '[']) {
                    Self::regex(&glob_to_regex(text), false)
                } else {
                    Self::fixed(text)
                }
            }
        }
    }

    fn off(error: Option<String>) -> Self {
        Self {
            kind: Kind::Off,
            error,
        }
    }

    fn fixed(text: &str) -> Self {
        Self {
            kind: Kind::Fixed(text.to_lowercase()),
            error: None,
        }
    }

    /// `typed` says the pattern is the user's own text, so a position in it means something
    fn regex(pattern: &str, typed: bool) -> Self {
        match RegexBuilder::new()
            .caseless(true)
            .utf(true)
            .ucp(true)
            .jit_if_available(true)
            .max_jit_stack_size(Some(1 << 20))
            .build(&format!("{LIMIT}{pattern}"))
        {
            Ok(re) => Self {
                kind: Kind::Regex(re),
                error: None,
            },
            Err(e) => Self::off(Some(describe(&e, pattern, typed))),
        }
    }

    /// Whether anything is being filtered
    pub fn is_active(&self) -> bool {
        !matches!(self.kind, Kind::Off)
    }

    /// Why the text is not a valid filter, if it is not
    pub fn error(&self) -> Option<&str> {
        self.error.as_deref()
    }

    /// Whether a path (relative to the prime folder) passes
    pub fn matches(&self, path: &str) -> bool {
        match &self.kind {
            Kind::Off => true,
            Kind::Regex(re) => re.is_match(path.as_bytes()).unwrap_or(false),
            Kind::Fixed(text) => path.to_lowercase().contains(text.as_str()),
        }
    }
}

/// PCRE2's complaint without its preamble, with the place in what was typed
fn describe(error: &pcre2::Error, pattern: &str, typed: bool) -> String {
    let message = error.to_string();
    let Some(offset) = error.offset() else {
        return message;
    };
    let preamble = format!("PCRE2: error compiling pattern at offset {offset}: ");
    let reason = message.strip_prefix(&preamble).unwrap_or(&message);
    let at = offset.saturating_sub(LIMIT.len()).min(pattern.len());
    match pattern.get(..at) {
        Some(before) if typed => format!("{reason} (at character {})", before.chars().count()),
        _ => reason.to_string(),
    }
}

/// A glob with wildcards as a regular expression that must match the whole path or the whole
/// file name (a match may start at the beginning or just after a `/`)
fn glob_to_regex(glob: &str) -> String {
    let mut out = String::from("(?:^|/)");
    let mut chars = glob.chars().peekable();
    while let Some(c) = chars.next() {
        match c {
            '*' => out.push_str("[^/]*"),
            '?' => out.push_str("[^/]"),
            '[' => {
                // A set, up to the closing bracket; `!` negates; an unclosed one is literal
                let mut set = String::new();
                let mut closed = false;
                let mut first = true;
                for s in chars.by_ref() {
                    if s == ']' && !first {
                        closed = true;
                        break;
                    }
                    first = false;
                    match s {
                        '!' if set.is_empty() => set.push('^'),
                        '\\' | '[' | '^' if !set.is_empty() => {
                            set.push('\\');
                            set.push(s);
                        }
                        _ => set.push(s),
                    }
                }
                if closed {
                    out.push('[');
                    out.push_str(&set);
                    out.push(']');
                } else {
                    out.push_str("\\[");
                    out.push_str(&pcre2::escape(&set.replace('^', "!")));
                }
            }
            other => out.push_str(&pcre2::escape(&other.to_string())),
        }
    }
    out.push('$');
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    fn passes(text: &str, mode: FilterMode, path: &str) -> bool {
        Filter::new(text, mode).matches(path)
    }

    #[test]
    fn regex_is_the_default_and_ignores_case() {
        assert_eq!(FilterMode::default(), FilterMode::Regex);
        assert!(passes(
            "holiday/.*_0[1-3]",
            FilterMode::Regex,
            "Holiday/Coast/coast_02.jpg"
        ));
        assert!(!passes(
            "holiday/.*_0[1-3]",
            FilterMode::Regex,
            "Holiday/Coast/coast_04.jpg"
        ));
        assert!(passes("^city/", FilterMode::Regex, "City/city_01.jpg"));
        assert!(!passes("^city/", FilterMode::Regex, "Holiday/city_01.jpg"));
        assert!(passes(
            "(coast|woods)",
            FilterMode::Regex,
            "Woods/forest_01.jpg"
        ));
    }

    #[test]
    fn an_invalid_regex_hides_nothing_and_says_why() {
        let f = Filter::new("coast(", FilterMode::Regex);
        assert!(!f.is_active());
        assert_eq!(f.error(), Some("missing closing parenthesis (at character 6)"));
        assert!(f.matches("anything.jpg"));
        // The position counts characters of what was typed, not bytes
        let f = Filter::new("é)", FilterMode::Regex);
        assert!(f.error().unwrap().ends_with("(at character 2)"), "{f:?}");
        assert!(Filter::new("coast", FilterMode::Regex).error().is_none());
    }

    #[test]
    fn regex_takes_pcre_assertions_in_both_spellings() {
        let regex = |text, path| passes(text, FilterMode::Regex, path);
        // Not followed by
        for text in ["coast_(*nla:01)", "coast_(?!01)", "coast_(*negative_lookahead:01)"] {
            assert!(!regex(text, "Coast/coast_01.jpg"), "{text}");
            assert!(regex(text, "Coast/coast_02.jpg"), "{text}");
        }
        // Not preceded by
        for text in ["(*nlb:coast_)01", "(?<!coast_)01", "(*negative_lookbehind:coast_)01"] {
            assert!(!regex(text, "Coast/COAST_01.jpg"), "{text}");
            assert!(regex(text, "City/city_01.jpg"), "{text}");
        }
        // Followed by, preceded by
        assert!(regex("(*pla:coast)c.*(*plb:_0)2", "coast_02.jpg"));
        assert!(!regex("(*plb:city_)02", "coast_02.jpg"));
        // At the start of the pattern: a path that holds the word nowhere
        let without = "^(*nla:.*private).*\\.jpg$";
        assert!(regex(without, "Holiday/beach.jpg"));
        assert!(!regex(without, "Holiday/Private/beach.jpg"));
        // Back-references
        assert!(regex("([a-z]+)/\\1_", "Coast/coast_01.jpg"));
        assert!(!regex("([a-z]+)/\\1_", "Coast/city_01.jpg"));
    }

    #[test]
    fn regex_classes_and_case_know_unicode() {
        assert!(passes("^été/\\w+\\.jpg$", FilterMode::Regex, "ÉTÉ/Noël.jpg"));
    }

    #[test]
    fn a_pattern_that_backtracks_without_end_gives_up() {
        let path = format!("{}!.jpg", "a".repeat(200));
        let start = std::time::Instant::now();
        let f = Filter::new("^(a|a?)+$", FilterMode::Regex);
        for _ in 0..100 {
            assert!(!f.matches(&path));
        }
        assert!(start.elapsed().as_secs() < 5, "{:?}", start.elapsed());
    }

    #[test]
    fn a_long_path_does_not_run_out_of_stack() {
        let path = format!("{}x.jpg", "folder/".repeat(500));
        assert!(passes("^(?:(*nla:private).)*$", FilterMode::Regex, &path));
    }

    #[test]
    fn glob_wildcards_match_a_whole_name_or_path() {
        assert!(passes(
            "*.jpg",
            FilterMode::Glob,
            "Holiday/Coast/coast_01.jpg"
        ));
        assert!(!passes(
            "*.jpg",
            FilterMode::Glob,
            "Holiday/Coast/coast_01.png"
        ));
        assert!(passes(
            "coast_0?.jpg",
            FilterMode::Glob,
            "Holiday/Coast/coast_01.jpg"
        ));
        assert!(!passes(
            "coast_0?.jpg",
            FilterMode::Glob,
            "Holiday/Coast/coast_010.jpg"
        ));
        assert!(passes(
            "holiday/*/coast_0[1-3]*",
            FilterMode::Glob,
            "Holiday/Coast/coast_02.jpg"
        ));
        assert!(!passes(
            "coast_0[!1]*",
            FilterMode::Glob,
            "Holiday/Coast/coast_01.jpg"
        ));
        assert!(passes(
            "coast_0[!1]*",
            FilterMode::Glob,
            "Holiday/Coast/coast_02.jpg"
        ));
        // `*` does not cross a folder boundary
        assert!(!passes(
            "holiday*coast_01.jpg",
            FilterMode::Glob,
            "Holiday/Coast/coast_01.jpg"
        ));
        // Literal characters stay literal
        assert!(passes("a+b*", FilterMode::Glob, "a+b.png"));
        assert!(!passes("a+b*", FilterMode::Glob, "aab.png"));
    }

    #[test]
    fn glob_without_wildcards_and_fixed_find_the_text_anywhere() {
        assert!(passes("coast", FilterMode::Glob, "Holiday/Coast/x.jpg"));
        assert!(passes("Coast/x", FilterMode::Fixed, "Holiday/coast/x.jpg"));
        // Fixed means fixed: these are not patterns
        assert!(!passes("c.*t", FilterMode::Fixed, "coast.jpg"));
        assert!(passes("a.b", FilterMode::Fixed, "a.b.jpg"));
        assert!(!passes("a.b", FilterMode::Fixed, "axb.jpg"));
    }

    #[test]
    fn empty_text_filters_nothing() {
        for mode in [FilterMode::Regex, FilterMode::Glob, FilterMode::Fixed] {
            let f = Filter::new("   ", mode);
            assert!(!f.is_active());
            assert!(f.matches("x"));
        }
    }
}
