// CXX-Qt's start-up code initialises these crates, so they are always linked
extern crate cxx_qt;
extern crate cxx_qt_lib;

mod aggregates;
mod builder;
mod core;
mod core_api;
mod filter;
mod grid;
mod intake;
mod model;
mod priority;
mod rename;
mod scan;
mod scan_notifier;
mod tree_model;

use std::collections::HashSet;
use std::ffi::c_void;
#[cfg(not(test))]
use std::ffi::CString;
#[cfg(not(test))]
use std::ffi::{c_char, c_int};

use crate::core::AppCore;

pub struct PendingInitConfig {
    pub target_path: Option<String>,
    pub initial_zoom: Option<f64>,
    pub no_recursive: bool,
    pub supported_exts: HashSet<String>,
}

#[cfg(not(test))]
extern "C" {
    fn cpp_run_kirigami_app(
        argc: c_int,
        argv: *mut *mut c_char,
        init_cfg: *mut c_void,
        self_test_mode: bool,
        screenshot_dir_ptr: *const u8,
        screenshot_dir_len: usize,
    ) -> c_int;
}

/// Adds an image format Qt can read (called for each before the core exists).
///
/// # Safety
/// `cfg_ptr` must point to a live `PendingInitConfig`; `ptr` to `len` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn rust_core_add_ext(cfg_ptr: *mut c_void, ptr: *const u8, len: usize) {
    let cfg = unsafe { &mut *(cfg_ptr as *mut PendingInitConfig) };
    let bytes = if ptr.is_null() || len == 0 {
        &[][..]
    } else {
        unsafe { std::slice::from_raw_parts(ptr, len) }
    };
    let ext = String::from_utf8_lossy(bytes)
        .trim()
        .trim_start_matches('.')
        .to_ascii_lowercase();
    if !ext.is_empty() {
        cfg.supported_exts.insert(ext);
    }
}

/// The one core, for the CXX-Qt objects that read it. The C++ controller owns it
/// (through the pointer `rust_core_create_from_cfg` returns) and everything runs
/// on the GUI thread.
static CORE: std::sync::atomic::AtomicPtr<AppCore> =
    std::sync::atomic::AtomicPtr::new(std::ptr::null_mut());

pub(crate) fn with_core<R>(f: impl FnOnce(&AppCore) -> R) -> Option<R> {
    let core = CORE.load(std::sync::atomic::Ordering::Acquire);
    // SAFETY: set while the core is alive and only read on the GUI thread,
    // never while a C call is mutating it
    (!core.is_null()).then(|| f(unsafe { &*core }))
}

/// Called from C++ AFTER `KIconTheme::initTheme()` and `QApplication` have been constructed
/// and all Qt6 / KDE `kimageformats` plugins have been enumerated.
///
/// # Safety
/// `cfg_ptr` must be a valid, non-null pointer to a live `PendingInitConfig` struct.
#[no_mangle]
pub unsafe extern "C" fn rust_core_create_from_cfg(cfg_ptr: *mut c_void) -> *mut c_void {
    let cfg = unsafe { &mut *(cfg_ptr as *mut PendingInitConfig) };
    let exts = std::mem::take(&mut cfg.supported_exts);
    let mut core = Box::new(AppCore::new(exts));
    if cfg.no_recursive {
        core.recursive = false;
    }
    core.init_target(cfg.target_path.as_deref());
    if let Some(pct) = cfg.initial_zoom {
        core.set_explicit_zoom(pct / 100.0);
    }
    let core = Box::into_raw(core);
    CORE.store(core, std::sync::atomic::Ordering::Release);
    core as *mut c_void
}

/// Destroys the boxed `AppCore` instance allocated by `rust_core_create_from_cfg`.
///
/// # Safety
/// `core_ptr` must be either null or a pointer previously returned by `rust_core_create_from_cfg`
/// that has not already been destroyed.
#[no_mangle]
pub unsafe extern "C" fn rust_core_destroy(core_ptr: *mut c_void) {
    if !core_ptr.is_null() {
        CORE.store(std::ptr::null_mut(), std::sync::atomic::Ordering::Release);
        unsafe {
            drop(Box::from_raw(core_ptr as *mut AppCore));
        }
    }
}

#[cfg(not(test))]
fn print_help() {
    println!(
        "M3ga Panopticon {} (Rust + Qt6 QML + KDE Kirigami)\n\
         Recursive ls-R style Linux photo overview & pixel-exact image viewer.\n\n\
         USAGE:\n\
         \x20   m3ga-panopticon [OPTIONS] [PATH]\n\n\
         ARGS:\n\
         \x20   [PATH]                  Folder or image file to open (defaults to ~/Pictures or .)\n\n\
         OPTIONS:\n\
         \x20   -z, --zoom <PERCENT>    Initial persistent zoom percentage (e.g. --zoom 200)\n\
         \x20   --no-recursive          Start with recursive child-folder scan disabled (toggle with R)\n\
         \x20   --self-test             Run automated end-to-end UI & pixel-exactness verification\n\
         \x20   --screenshots <DIR>     Capture overview & viewer screenshots to <DIR> and exit\n\
         \x20   -h, --help              Print help information",
        env!("CARGO_PKG_VERSION")
    );
}

/// The application's entry point, called by the C++ `main`.
///
/// # Safety
/// `argv` must hold `argc` valid C strings, as passed to `main`.
#[cfg(not(test))]
#[no_mangle]
pub unsafe extern "C" fn panopticon_main(argc: c_int, argv: *const *const c_char) -> c_int {
    let raw_args: Vec<String> = (0..argc.max(0) as usize)
        .map(|i| {
            unsafe { std::ffi::CStr::from_ptr(*argv.add(i)) }
                .to_string_lossy()
                .into_owned()
        })
        .collect();

    let mut target_path: Option<String> = None;
    let mut initial_zoom: Option<f64> = None;
    let mut no_recursive = false;
    let mut self_test = false;
    let mut screenshot_dir = String::new();
    let mut qt_passthrough: Vec<String> = vec![raw_args
        .first()
        .cloned()
        .unwrap_or_else(|| "m3ga-panopticon".to_string())];

    let mut i = 1;
    while i < raw_args.len() {
        let arg = &raw_args[i];
        match arg.as_str() {
            "-h" | "--help" => {
                print_help();
                return 0;
            }
            "--no-recursive" => {
                no_recursive = true;
            }
            "--self-test" => {
                self_test = true;
            }
            "--screenshots" => {
                i += 1;
                if i >= raw_args.len() {
                    eprintln!("Error: --screenshots requires a directory path");
                    return 2;
                }
                screenshot_dir = raw_args[i].clone();
            }
            "-z" | "--zoom" => {
                i += 1;
                if i >= raw_args.len() {
                    eprintln!("Error: --zoom requires a percentage number (e.g. 200)");
                    return 2;
                }
                match raw_args[i].parse::<f64>() {
                    Ok(v) if v > 0.0 => initial_zoom = Some(v),
                    _ => {
                        eprintln!("Error: invalid --zoom value '{}'", raw_args[i]);
                        return 2;
                    }
                }
            }
            s if s.starts_with('-') => {
                qt_passthrough.push(s.to_string());
            }
            path_arg => {
                if target_path.is_none() {
                    target_path = Some(path_arg.to_string());
                } else {
                    qt_passthrough.push(path_arg.to_string());
                }
            }
        }
        i += 1;
    }

    let mut init_cfg = PendingInitConfig {
        target_path,
        initial_zoom,
        no_recursive,
        supported_exts: HashSet::new(),
    };

    let mut c_strings: Vec<CString> = qt_passthrough
        .iter()
        .filter_map(|s| CString::new(s.as_bytes()).ok())
        .collect();
    let mut c_ptrs: Vec<*mut c_char> = c_strings
        .iter_mut()
        .map(|cs| cs.as_ptr() as *mut c_char)
        .collect();
    let argc = c_ptrs.len() as c_int;
    c_ptrs.push(std::ptr::null_mut());

    unsafe {
        cpp_run_kirigami_app(
            argc,
            c_ptrs.as_mut_ptr(),
            (&mut init_cfg as *mut PendingInitConfig) as *mut c_void,
            self_test,
            screenshot_dir.as_ptr(),
            screenshot_dir_len_or_zero(&screenshot_dir),
        )
    }
}

#[cfg(not(test))]
fn screenshot_dir_len_or_zero(s: &str) -> usize {
    s.len()
}
