mod core;
mod ffi;

use std::collections::HashSet;
use std::env;
use std::ffi::{c_char, c_int, c_void, CString};
use std::process::ExitCode;

use crate::core::AppCore;

const MAIN_QML: &str = include_str!("../qml/Main.qml");
const OVERVIEW_PAGE_QML: &str = include_str!("../qml/OverviewPage.qml");
const PHOTO_VIEWER_PAGE_QML: &str = include_str!("../qml/PhotoViewerPage.qml");

pub struct PendingInitConfig {
    pub target_path: Option<String>,
    pub initial_zoom: Option<f64>,
    pub no_recursive: bool,
    pub supported_exts: HashSet<String>,
}

extern "C" {
    fn cpp_run_kirigami_app(
        argc: c_int,
        argv: *mut *mut c_char,
        init_cfg: *mut c_void,
        main_qml_ptr: *const u8,
        main_qml_len: usize,
        overview_qml_ptr: *const u8,
        overview_qml_len: usize,
        viewer_qml_ptr: *const u8,
        viewer_qml_len: usize,
        self_test_mode: bool,
        screenshot_dir_ptr: *const u8,
        screenshot_dir_len: usize,
    ) -> c_int;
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
    Box::into_raw(core) as *mut c_void
}

/// Destroys the boxed `AppCore` instance allocated by `rust_core_create_from_cfg`.
///
/// # Safety
/// `core_ptr` must be either null or a pointer previously returned by `rust_core_create_from_cfg`
/// that has not already been destroyed.
#[no_mangle]
pub unsafe extern "C" fn rust_core_destroy(core_ptr: *mut c_void) {
    if !core_ptr.is_null() {
        unsafe {
            drop(Box::from_raw(core_ptr as *mut AppCore));
        }
    }
}

fn print_help() {
    println!(
        "photos-overview 0.2.1 (Rust + Qt6 QML + KDE Kirigami)\n\
         Recursive ls-R style Linux photo overview & pixel-exact image viewer.\n\n\
         USAGE:\n\
         \x20   photos-overview [OPTIONS] [PATH]\n\n\
         ARGS:\n\
         \x20   [PATH]                  Folder or image file to open (defaults to ~/Pictures or .)\n\n\
         OPTIONS:\n\
         \x20   -z, --zoom <PERCENT>    Initial persistent zoom percentage (e.g. --zoom 200)\n\
         \x20   --no-recursive          Start with recursive child-folder scan disabled (toggle with R)\n\
         \x20   --self-test             Run automated end-to-end UI & pixel-exactness verification\n\
         \x20   --screenshots <DIR>     Capture overview & viewer screenshots to <DIR> and exit\n\
         \x20   -h, --help              Print help information"
    );
}

fn main() -> ExitCode {
    let raw_args: Vec<String> = env::args().collect();

    let mut target_path: Option<String> = None;
    let mut initial_zoom: Option<f64> = None;
    let mut no_recursive = false;
    let mut self_test = false;
    let mut screenshot_dir = String::new();
    let mut qt_passthrough: Vec<String> = vec![raw_args
        .first()
        .cloned()
        .unwrap_or_else(|| "photos-overview".to_string())];

    let mut i = 1;
    while i < raw_args.len() {
        let arg = &raw_args[i];
        match arg.as_str() {
            "-h" | "--help" => {
                print_help();
                return ExitCode::SUCCESS;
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
                    return ExitCode::from(2);
                }
                screenshot_dir = raw_args[i].clone();
            }
            "-z" | "--zoom" => {
                i += 1;
                if i >= raw_args.len() {
                    eprintln!("Error: --zoom requires a percentage number (e.g. 200)");
                    return ExitCode::from(2);
                }
                match raw_args[i].parse::<f64>() {
                    Ok(v) if v > 0.0 => initial_zoom = Some(v),
                    _ => {
                        eprintln!("Error: invalid --zoom value '{}'", raw_args[i]);
                        return ExitCode::from(2);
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

    let exit_code = unsafe {
        cpp_run_kirigami_app(
            argc,
            c_ptrs.as_mut_ptr(),
            (&mut init_cfg as *mut PendingInitConfig) as *mut c_void,
            MAIN_QML.as_ptr(),
            MAIN_QML.len(),
            OVERVIEW_PAGE_QML.as_ptr(),
            OVERVIEW_PAGE_QML.len(),
            PHOTO_VIEWER_PAGE_QML.as_ptr(),
            PHOTO_VIEWER_PAGE_QML.len(),
            self_test,
            screenshot_dir.as_ptr(),
            screenshot_dir_len_or_zero(&screenshot_dir),
        )
    };

    if exit_code == 0 {
        ExitCode::SUCCESS
    } else {
        ExitCode::from((exit_code.unsigned_abs() & 0xff) as u8)
    }
}

fn screenshot_dir_len_or_zero(s: &str) -> usize {
    s.len()
}
