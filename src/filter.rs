//! The photo filter: what the search field means.
//!
//! A filter is matched against the path of each photo *relative to the prime folder*
//! (`Holiday/Coast/coast_01.jpg`), ignoring case. Three ways to read the text:
//!
//! * **Regex** (the default): a regular expression, found anywhere in the path.
//!   The syntax is PCRE-like (`.*`, `\d`, `[a-c]`, `(a|b)`, `^`, `$`); look-around and
//!   back-references are not supported.
//! * **Glob**: wildcards, as in a shell: `*` any run, `?` one character, `[abc]` a set.
//!   With a wildcard the pattern must match the whole file name or the whole path;
//!   without one it is found anywhere, like a fixed string.
//! * **Fixed**: the text itself, found anywhere in the path.

use regex::{Regex, RegexBuilder};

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
            FilterMode::Regex => Self::regex(text),
            FilterMode::Glob => {
                if text.contains(['*', '?', '[']) {
                    Self::regex(&glob_to_regex(text))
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

    fn regex(pattern: &str) -> Self {
        match RegexBuilder::new(pattern)
            .case_insensitive(true)
            .size_limit(1 << 20)
            .build()
        {
            Ok(re) => Self {
                kind: Kind::Regex(re),
                error: None,
            },
            Err(e) => {
                // The first line of the message names the problem; the rest repeats the pattern
                let message = e.to_string();
                let line = message
                    .lines()
                    .rev()
                    .find(|l| l.trim_start().starts_with("error:"))
                    .map(|l| {
                        l.trim_start()
                            .trim_start_matches("error:")
                            .trim()
                            .to_string()
                    })
                    .unwrap_or_else(|| message.lines().next().unwrap_or("invalid").to_string());
                Self::off(Some(line))
            }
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
            Kind::Regex(re) => re.is_match(path),
            Kind::Fixed(text) => path.to_lowercase().contains(text.as_str()),
        }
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
                    out.push_str(&regex::escape(&set.replace('^', "!")));
                }
            }
            other => out.push_str(&regex::escape(&other.to_string())),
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
        assert!(f.error().is_some());
        assert!(f.matches("anything.jpg"));
        assert!(Filter::new("coast", FilterMode::Regex).error().is_none());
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
