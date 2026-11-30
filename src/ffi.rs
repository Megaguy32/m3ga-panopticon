//! Safe C ABI FFI layer exposing `AppCore` to the Qt6 / KDE Kirigami C++ QObject bridge.

use std::ffi::c_void;
use std::slice;
use std::str;

use crate::core::{format_bytes, AppCore, ModelRow, ViewMode, ZoomMode};
use crate::PendingInitConfig;

pub type WriteStrFn = extern "C" fn(ctx: *mut c_void, ptr: *const u8, len: usize);

#[inline]
fn send_str(cb: WriteStrFn, ctx: *mut c_void, s: &str) {
    cb(ctx, s.as_ptr(), s.len());
}

#[inline]
unsafe fn slice_to_str<'a>(ptr: *const u8, len: usize) -> &'a str {
    if ptr.is_null() || len == 0 {
        return "";
    }
    let bytes = unsafe { slice::from_raw_parts(ptr, len) };
    str::from_utf8(bytes).unwrap_or("")
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_add_ext(cfg_ptr: *mut c_void, ptr: *const u8, len: usize) {
    let cfg = unsafe { &mut *(cfg_ptr as *mut PendingInitConfig) };
    let ext = unsafe { slice_to_str(ptr, len) }.trim().trim_start_matches('.').to_ascii_lowercase();
    if !ext.is_empty() {
        cfg.supported_exts.insert(ext);
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_root_path(core: *const AppCore, cb: WriteStrFn, ctx: *mut c_void) {
    let core = unsafe { &*core };
    send_str(cb, ctx, &core.root_path);
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_root_name(core: *const AppCore, cb: WriteStrFn, ctx: *mut c_void) {
    let core = unsafe { &*core };
    let name = core.root_name();
    send_str(cb, ctx, &name);
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_search_query(core: *const AppCore, cb: WriteStrFn, ctx: *mut c_void) {
    let core = unsafe { &*core };
    send_str(cb, ctx, &core.search_query);
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_can_go_up(core: *const AppCore) -> bool {
    unsafe { &*core }.can_go_up()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_can_go_back(core: *const AppCore) -> bool {
    unsafe { &*core }.can_go_back()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_can_go_forward(core: *const AppCore) -> bool {
    unsafe { &*core }.can_go_forward()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_breadcrumbs_count(core: *const AppCore) -> usize {
    unsafe { &*core }.breadcrumbs().len()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_breadcrumb_at(
    core: *const AppCore,
    idx: usize,
    cb: WriteStrFn,
    label_ctx: *mut c_void,
    path_ctx: *mut c_void,
) {
    let crumbs = unsafe { &*core }.breadcrumbs();
    if let Some(c) = crumbs.get(idx) {
        send_str(cb, label_ctx, &c.label);
        send_str(cb, path_ctx, &c.path);
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_is_viewer_mode(core: *const AppCore) -> bool {
    unsafe { &*core }.view_mode == ViewMode::Viewer
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_recursive(core: *const AppCore) -> bool {
    unsafe { &*core }.recursive
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_show_empty_folders(core: *const AppCore) -> bool {
    unsafe { &*core }.show_empty_folders
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_total_photos(core: *const AppCore) -> i32 {
    unsafe { &*core }.photos.len() as i32
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_total_sections(core: *const AppCore) -> i32 {
    unsafe { &*core }.sections.len() as i32
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_cell_size(core: *const AppCore) -> i32 {
    unsafe { &*core }.cell_size
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_columns(core: *const AppCore) -> i32 {
    unsafe { &*core }.columns as i32
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_current_index(core: *const AppCore) -> i32 {
    unsafe { &*core }.current_index
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_current_photo_info(
    core: *const AppCore,
    cb: WriteStrFn,
    name_ctx: *mut c_void,
    path_ctx: *mut c_void,
    rel_ctx: *mut c_void,
    folder_ctx: *mut c_void,
    full_url_ctx: *mut c_void,
    size_ctx: *mut c_void,
) {
    let core = unsafe { &*core };
    if let Some(p) = core.current_photo() {
        send_str(cb, name_ctx, &p.file_name);
        send_str(cb, path_ctx, &p.file_path);
        send_str(cb, rel_ctx, &p.rel_folder);
        send_str(cb, folder_ctx, &p.folder_path);
        send_str(cb, full_url_ctx, &p.full_url);
        let sz = format_bytes(p.file_size);
        send_str(cb, size_ctx, &sz);
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_current_grid_rows(
    core: *const AppCore,
    out_list_row: *mut i32,
    out_header_row: *mut i32,
) -> bool {
    let core = unsafe { &*core };
    if let Some(pos) = core.current_grid_pos() {
        unsafe {
            *out_list_row = pos.list_row as i32;
            *out_header_row = pos.header_row as i32;
        }
        true
    } else {
        false
    }
}

// ── Zoom & Pan Queries ───────────────────────────────────────────────────────

#[no_mangle]
pub unsafe extern "C" fn rust_core_is_zoom_explicit(core: *const AppCore) -> bool {
    unsafe { &*core }.zoom_mode == ZoomMode::Explicit
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_zoom_factor(core: *const AppCore) -> f64 {
    unsafe { &*core }.zoom_factor
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_pan_norm_x(core: *const AppCore) -> f64 {
    unsafe { &*core }.pan_norm_x
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_pan_norm_y(core: *const AppCore) -> f64 {
    unsafe { &*core }.pan_norm_y
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_show_pixel_grid(core: *const AppCore) -> bool {
    unsafe { &*core }.show_pixel_grid
}

// ── Virtualized Row Model Queries ────────────────────────────────────────────

#[no_mangle]
pub unsafe extern "C" fn rust_core_row_count(core: *const AppCore) -> i32 {
    unsafe { &*core }.rows.len() as i32
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_row_is_header(core: *const AppCore, row: i32) -> bool {
    let core = unsafe { &*core };
    if row < 0 || (row as usize) >= core.rows.len() {
        return false;
    }
    matches!(core.rows[row as usize], ModelRow::Header { .. })
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_row_section_info(
    core: *const AppCore,
    row: i32,
    cb: WriteStrFn,
    heading_ctx: *mut c_void,
    folder_path_ctx: *mut c_void,
    folder_name_ctx: *mut c_void,
    out_direct_count: *mut i32,
    out_is_root: *mut bool,
    out_sec_index: *mut i32,
    out_child_dir_count: *mut usize,
) -> bool {
    let core = unsafe { &*core };
    if row < 0 || (row as usize) >= core.rows.len() {
        return false;
    }
    let (sec_idx, is_hdr) = match &core.rows[row as usize] {
        ModelRow::Header { section_index } => (*section_index, true),
        ModelRow::Photos { section_index, .. } => (*section_index, false),
    };
    let Some(sec) = core.sections.get(sec_idx) else {
        return false;
    };
    send_str(cb, heading_ctx, &sec.heading);
    send_str(cb, folder_path_ctx, &sec.folder_path);
    send_str(cb, folder_name_ctx, &sec.folder_name);
    unsafe {
        *out_direct_count = sec.photo_indices.len() as i32;
        *out_is_root = sec.is_root;
        *out_sec_index = sec_idx as i32;
        *out_child_dir_count = if is_hdr { sec.child_dirs.len() } else { 0 };
    }
    true
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_row_child_dir_at(
    core: *const AppCore,
    row: i32,
    child_idx: usize,
    cb: WriteStrFn,
    name_ctx: *mut c_void,
    path_ctx: *mut c_void,
) -> bool {
    let core = unsafe { &*core };
    let Some(ModelRow::Header { section_index }) = core.rows.get(row.max(0) as usize) else {
        return false;
    };
    let Some(sec) = core.sections.get(*section_index) else {
        return false;
    };
    let Some(cd) = sec.child_dirs.get(child_idx) else {
        return false;
    };
    send_str(cb, name_ctx, &cd.name);
    send_str(cb, path_ctx, &cd.path);
    true
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_row_photo_count(core: *const AppCore, row: i32) -> usize {
    let core = unsafe { &*core };
    match core.rows.get(row.max(0) as usize) {
        Some(ModelRow::Photos { photo_indices, .. }) => photo_indices.len(),
        _ => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_row_photo_at(
    core: *const AppCore,
    row: i32,
    col_idx: usize,
    out_global_idx: *mut i32,
    cb: WriteStrFn,
    name_ctx: *mut c_void,
    path_ctx: *mut c_void,
    thumb_ctx: *mut c_void,
    rel_ctx: *mut c_void,
) -> bool {
    let core = unsafe { &*core };
    let Some(ModelRow::Photos { photo_indices, .. }) = core.rows.get(row.max(0) as usize) else {
        return false;
    };
    let Some(&gidx) = photo_indices.get(col_idx) else {
        return false;
    };
    let Some(p) = core.photos.get(gidx) else {
        return false;
    };
    unsafe {
        *out_global_idx = p.global_index as i32;
    }
    send_str(cb, name_ctx, &p.file_name);
    send_str(cb, path_ctx, &p.file_path);
    send_str(cb, thumb_ctx, &p.thumb_url);
    send_str(cb, rel_ctx, &p.rel_folder);
    true
}

// ── Mutating Actions from QML ────────────────────────────────────────────────

#[no_mangle]
pub unsafe extern "C" fn rust_core_select_photo(core: *mut AppCore, idx: i32) -> bool {
    unsafe { &mut *core }.set_current_index(idx, true)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_open_photo_at(core: *mut AppCore, idx: i32) -> bool {
    let core = unsafe { &mut *core };
    core.set_current_index(idx, true);
    if core.current_index >= 0 && core.view_mode != ViewMode::Viewer {
        core.view_mode = ViewMode::Viewer;
        true
    } else {
        false
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_open_selected_photo(core: *mut AppCore) -> bool {
    let core = unsafe { &mut *core };
    if core.current_index >= 0 && core.view_mode != ViewMode::Viewer {
        core.view_mode = ViewMode::Viewer;
        true
    } else {
        false
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_close_viewer(core: *mut AppCore) -> bool {
    let core = unsafe { &mut *core };
    if core.view_mode != ViewMode::Overview {
        core.view_mode = ViewMode::Overview;
        true
    } else {
        false
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_move_left(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.move_left()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_move_right(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.move_right()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_move_up(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.move_up()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_move_down(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.move_down()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_jump_rows(core: *mut AppCore, delta: isize) -> bool {
    unsafe { &mut *core }.jump_rows(delta)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_move_home(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.move_home()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_move_end(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.move_end()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_go_up_directory(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.go_up_directory()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_enter_subfolder(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.enter_current_photo_subfolder()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_open_directory(
    core: *mut AppCore,
    ptr: *const u8,
    len: usize,
) -> bool {
    let core = unsafe { &mut *core };
    let path = unsafe { slice_to_str(ptr, len) };
    if path.is_empty() {
        return false;
    }
    core.view_mode = ViewMode::Overview;
    core.load_directory(path, true, None, None)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_go_back(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.go_back()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_go_forward(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.go_forward()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_refresh(core: *mut AppCore) {
    let core = unsafe { &mut *core };
    let cur = core.current_photo().map(|p| p.file_path.clone());
    core.rescan_current_root(cur.as_deref(), None);
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_toggle_recursive(core: *mut AppCore) {
    let core = unsafe { &mut *core };
    let cur = core.current_photo().map(|p| p.file_path.clone());
    core.recursive = !core.recursive;
    core.rescan_current_root(cur.as_deref(), None);
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_toggle_empty_folders(core: *mut AppCore) {
    let core = unsafe { &mut *core };
    let cur = core.current_photo().map(|p| p.file_path.clone());
    core.show_empty_folders = !core.show_empty_folders;
    core.rescan_current_root(cur.as_deref(), None);
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_set_search_query(core: *mut AppCore, ptr: *const u8, len: usize) {
    let core = unsafe { &mut *core };
    let q = unsafe { slice_to_str(ptr, len) };
    core.set_search_query(q);
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_set_viewport_width(core: *mut AppCore, width: i32) -> bool {
    unsafe { &mut *core }.set_viewport_width(width)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_set_cell_size(core: *mut AppCore, size: i32, vw: i32) -> bool {
    unsafe { &mut *core }.set_cell_size(size, vw)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_reset_zoom_to_fit(core: *mut AppCore) {
    unsafe { &mut *core }.reset_zoom_to_fit();
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_set_explicit_zoom(core: *mut AppCore, factor: f64) {
    unsafe { &mut *core }.set_explicit_zoom(factor);
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_step_zoom(core: *mut AppCore, cur_scale: f64, mult: f64) {
    unsafe { &mut *core }.step_zoom(cur_scale, mult);
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_set_pan_norm(core: *mut AppCore, nx: f64, ny: f64) -> bool {
    unsafe { &mut *core }.set_pan_norm(nx, ny)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_toggle_pixel_grid(core: *mut AppCore) {
    let core = unsafe { &mut *core };
    core.show_pixel_grid = !core.show_pixel_grid;
}
