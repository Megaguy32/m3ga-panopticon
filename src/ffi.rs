//! Safe C ABI FFI layer exposing `AppCore` to the Qt6 / KDE Kirigami C++ QObject bridge.

use std::ffi::c_void;
use std::slice;
use std::str;

use crate::core::{Activation, format_bytes, AppCore, CursorTarget, ModelRow, NavMode, ViewMode, ZoomMode};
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

#[inline]
fn nav_mode_from_int(mode: i32) -> NavMode {
    match mode {
        1 => NavMode::Ctrl,
        2 => NavMode::Shift,
        _ => NavMode::Normal,
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_add_ext(cfg_ptr: *mut c_void, ptr: *const u8, len: usize) {
    let cfg = unsafe { &mut *(cfg_ptr as *mut PendingInitConfig) };
    let ext = unsafe { slice_to_str(ptr, len) }
        .trim()
        .trim_start_matches('.')
        .to_ascii_lowercase();
    if !ext.is_empty() {
        cfg.supported_exts.insert(ext);
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_root_path(core: *const AppCore, cb: WriteStrFn, ctx: *mut c_void) {
    send_str(cb, ctx, &unsafe { &*core }.root_path);
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_root_name(core: *const AppCore, cb: WriteStrFn, ctx: *mut c_void) {
    let name = unsafe { &*core }.root_name();
    send_str(cb, ctx, &name);
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_search_query(
    core: *const AppCore,
    cb: WriteStrFn,
    ctx: *mut c_void,
) {
    send_str(cb, ctx, &unsafe { &*core }.search_query);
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
pub unsafe extern "C" fn rust_core_cursor_photo_index(core: *const AppCore) -> i32 {
    match unsafe { &*core }.cursor {
        CursorTarget::Photo(idx) => idx as i32,
        _ => -1,
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_cursor_folder_path(
    core: *const AppCore,
    cb: WriteStrFn,
    ctx: *mut c_void,
) {
    if let Some(fp) = unsafe { &*core }.focused_folder_path() {
        send_str(cb, ctx, fp);
    }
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
        // The tile may show a longer, relative name; this is the file's own.
        let name = std::path::Path::new(&p.file_path)
            .file_name()
            .map_or_else(String::new, |n| n.to_string_lossy().to_string());
        send_str(cb, name_ctx, &name);
        send_str(cb, path_ctx, &p.file_path);
        send_str(cb, rel_ctx, &p.rel_folder);
        send_str(cb, folder_ctx, &p.folder_path);
        send_str(cb, full_url_ctx, &p.full_url);
        // Stat-ed only for the photo on screen: listings never need to.
        let sz = format_bytes(std::fs::metadata(&p.file_path).map_or(0, |m| m.len()));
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
    if let Some((list_row, header_row)) = core.current_list_and_header_rows() {
        unsafe {
            *out_list_row = list_row as i32;
            *out_header_row = header_row as i32;
        }
        true
    } else {
        false
    }
}

// ── Multi-Selection & Undo Banner Queries ────────────────────────────────────

#[no_mangle]
pub unsafe extern "C" fn rust_core_selected_count(core: *const AppCore) -> i32 {
    unsafe { &*core }.total_selected_count() as i32
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_is_photo_selected(core: *const AppCore, idx: i32) -> bool {
    if idx < 0 {
        return false;
    }
    unsafe { &*core }.is_photo_selected(idx as usize)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_is_folder_selected(
    core: *const AppCore,
    ptr: *const u8,
    len: usize,
) -> bool {
    let fp = unsafe { slice_to_str(ptr, len) };
    unsafe { &*core }.is_folder_selected(fp)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_is_folder_collapsed(
    core: *const AppCore,
    ptr: *const u8,
    len: usize,
) -> bool {
    let fp = unsafe { slice_to_str(ptr, len) };
    unsafe { &*core }.is_folder_collapsed(fp)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_cleared_banner_visible(core: *const AppCore) -> bool {
    unsafe { &*core }.cleared_selection_banner_visible
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_cleared_selection_count(core: *const AppCore) -> i32 {
    unsafe { &*core }.cleared_selection_count as i32
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_show_clear_banner_setting(core: *const AppCore) -> bool {
    unsafe { &*core }.show_clear_selection_banner
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_set_show_clear_banner_setting(core: *mut AppCore, show: bool) {
    unsafe { &mut *core }.set_show_clear_selection_banner(show);
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_undo_selection(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.undo_selection()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_redo_selection(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.redo_selection()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_record_selection(core: *mut AppCore) {
    unsafe { &mut *core }.record_selection()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_go_up_directory(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.go_up_directory()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_tree_raise_top(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.tree_raise_top()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_tree_lower_top(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.tree_lower_top()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_dismiss_cleared_banner(core: *mut AppCore) {
    unsafe { &mut *core }.dismiss_cleared_banner();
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

// ── Virtualized Overview Row Model Queries ───────────────────────────────────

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
    out_is_collapsed: *mut bool,
    out_is_loading: *mut bool,
    out_is_flattened: *mut bool,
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
        *out_is_collapsed = core.collapsed_folders.contains(&sec.folder_path);
        *out_is_loading = sec.is_loading;
        *out_is_flattened = sec.is_flattened;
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

#[no_mangle]
pub unsafe extern "C" fn rust_core_row_has_selection(core: *const AppCore, row: i32) -> bool {
    let core = unsafe { &*core };
    match core.rows.get(row.max(0) as usize) {
        Some(ModelRow::Header { section_index }) => core
            .sections
            .get(*section_index)
            .map(|s| core.selected_folders.contains(&s.folder_path))
            .unwrap_or(false),
        Some(ModelRow::Photos { photo_indices, .. }) => photo_indices
            .iter()
            .any(|gidx| core.selected_photos.contains(gidx)),
        None => false,
    }
}

// ── File Tree Model Queries & Navigation ─────────────────────────────────────

#[no_mangle]
pub unsafe extern "C" fn rust_core_tree_row_count(core: *const AppCore) -> i32 {
    unsafe { &*core }.tree_rows.len() as i32
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_tree_current_index(core: *const AppCore) -> i32 {
    unsafe { &*core }.tree_current_index
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_tree_row_info(
    core: *const AppCore,
    row: i32,
    cb: WriteStrFn,
    name_ctx: *mut c_void,
    path_ctx: *mut c_void,
    rel_ctx: *mut c_void,
    out_depth: *mut i32,
    out_has_children: *mut bool,
    out_is_expanded: *mut bool,
    out_photo_count: *mut i32,
    out_is_location: *mut bool,
    out_is_loading: *mut bool,
) -> bool {
    let core = unsafe { &*core };
    let Some(tr) = core.tree_rows.get(row.max(0) as usize) else {
        return false;
    };
    send_str(cb, name_ctx, &tr.name);
    send_str(cb, path_ctx, &tr.path);
    send_str(cb, rel_ctx, &tr.rel_path);
    unsafe {
        *out_depth = tr.depth;
        *out_has_children = tr.has_children;
        *out_is_expanded = tr.is_expanded;
        *out_photo_count = tr.direct_photo_count;
        *out_is_location = tr.is_location;
        *out_is_loading = tr.is_loading;
    }
    true
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_tree_move_up(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.tree_move_up()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_tree_move_down(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.tree_move_down()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_tree_select_row(core: *mut AppCore, row: i32) -> bool {
    unsafe { &mut *core }.tree_select_row(row)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_tree_toggle_expand(core: *mut AppCore, row: i32) -> bool {
    unsafe { &mut *core }.tree_toggle_expand(row)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_tree_expand_or_enter(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.tree_expand_or_enter()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_tree_collapse_or_parent(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.tree_collapse_or_parent()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_tree_activate_row(
    core: *mut AppCore,
    row: i32,
    out_scrolled_row: *mut i32,
) -> i32 {
    let result = unsafe { &mut *core }.tree_activate_row(row);
    unsafe { activation_code(result, out_scrolled_row) }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_tree_click_row(
    core: *mut AppCore,
    row: i32,
    out_scrolled_row: *mut i32,
) -> i32 {
    let result = unsafe { &mut *core }.tree_click_row(row);
    unsafe { activation_code(result, out_scrolled_row) }
}

/// Returns: 0 = focus moved only, 1 = scrolled to a section, 2 = new prime folder,
/// 3 = nothing to show in that folder.
unsafe fn activation_code(result: Activation, out_scrolled_row: *mut i32) -> i32 {
    match result {
        Activation::Nothing => 0,
        Activation::Scrolled(row) => {
            unsafe { *out_scrolled_row = row as i32 };
            1
        }
        Activation::Entered => 2,
        Activation::Empty => 3,
    }
}

// ── Clipboard File Path Lists & Paste Execution ──────────────────────────────

#[no_mangle]
pub unsafe extern "C" fn rust_core_collect_selected_paths(
    core: *const AppCore,
    cb: WriteStrFn,
    ctx: *mut c_void,
) {
    let paths = unsafe { &*core }.selected_file_paths();
    for p in paths {
        send_str(cb, ctx, &p);
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_collect_paste_candidates(
    core: *const AppCore,
    cb: WriteStrFn,
    ctx: *mut c_void,
) {
    let dirs = unsafe { &*core }.paste_destination_candidates();
    for d in dirs {
        send_str(cb, ctx, &d);
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_paste_into_dir(
    core: *mut AppCore,
    src_ptrs: *const *const u8,
    src_lens: *const usize,
    src_count: usize,
    dest_ptr: *const u8,
    dest_len: usize,
    is_cut: bool,
    cb: WriteStrFn,
    err_ctx: *mut c_void,
) -> i32 {
    let mut srcs = Vec::with_capacity(src_count);
    for i in 0..src_count {
        let p = unsafe { *src_ptrs.add(i) };
        let l = unsafe { *src_lens.add(i) };
        let s = unsafe { slice_to_str(p, l) };
        if !s.is_empty() {
            srcs.push(s.to_string());
        }
    }
    let dest = unsafe { slice_to_str(dest_ptr, dest_len) };
    match unsafe { &mut *core }.paste_into_dir(&srcs, dest, is_cut) {
        Ok(n) => n as i32,
        Err(msg) => {
            send_str(cb, err_ctx, &msg);
            -1
        }
    }
}

// ── Mutating Navigation, Selection & Collapse Actions ────────────────────────

#[no_mangle]
pub unsafe extern "C" fn rust_core_select_photo(core: *mut AppCore, idx: i32) -> bool {
    unsafe { &mut *core }.select_photo(idx)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_click_photo(core: *mut AppCore, idx: i32, mode: i32) -> bool {
    unsafe { &mut *core }.click_photo(idx, nav_mode_from_int(mode))
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_click_folder(
    core: *mut AppCore,
    ptr: *const u8,
    len: usize,
    mode: i32,
) -> bool {
    let fp = unsafe { slice_to_str(ptr, len) };
    unsafe { &mut *core }.click_folder(fp, nav_mode_from_int(mode))
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_toggle_photo_selection(core: *mut AppCore, idx: i32) -> bool {
    unsafe { &mut *core }.toggle_photo_selection(idx)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_toggle_folder_selection(
    core: *mut AppCore,
    ptr: *const u8,
    len: usize,
) -> bool {
    let fp = unsafe { slice_to_str(ptr, len) };
    unsafe { &mut *core }.toggle_folder_selection(fp)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_select_all(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.select_all()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_begin_band(core: *mut AppCore) {
    unsafe { &mut *core }.begin_band()
}

/// # Safety
/// `indices` and `folders` must point to `len` / `folders_len` readable bytes or
/// values (either may be null when its length is 0). Folders are NUL-separated.
#[no_mangle]
pub unsafe extern "C" fn rust_core_update_band(
    core: *mut AppCore,
    indices: *const i32,
    len: usize,
    folders: *const u8,
    folders_len: usize,
    mode: i32,
) -> bool {
    let raw: &[i32] = if len == 0 {
        &[]
    } else {
        unsafe { std::slice::from_raw_parts(indices, len) }
    };
    let covered: Vec<usize> = raw.iter().filter_map(|&i| usize::try_from(i).ok()).collect();
    let bytes: &[u8] = if folders_len == 0 {
        &[]
    } else {
        unsafe { std::slice::from_raw_parts(folders, folders_len) }
    };
    let folder_list: Vec<String> = String::from_utf8_lossy(bytes)
        .split('\0')
        .filter(|f| !f.is_empty())
        .map(str::to_string)
        .collect();
    unsafe { &mut *core }.update_band(&covered, &folder_list, mode)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_end_band(core: *mut AppCore, mode: i32, last: i32) {
    unsafe { &mut *core }.end_band(mode, last)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_unselect(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.unselect()
}

/// Writes the folder to offer in the breadcrumbs, if the cursor could not move up.
#[no_mangle]
pub unsafe extern "C" fn rust_core_cursor_up(core: *mut AppCore, cb: WriteStrFn, ctx: *mut c_void) {
    if let Some(above) = unsafe { &mut *core }.cursor_up() {
        send_str(cb, ctx, &above);
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_set_view_scroll(core: *mut AppCore, y: f64) {
    unsafe { &mut *core }.view_scroll = y;
}

/// Returns the scroll position to restore, or a negative number if there is none.
#[no_mangle]
pub unsafe extern "C" fn rust_core_take_restore_scroll(core: *mut AppCore) -> f64 {
    unsafe { &mut *core }.take_restore_scroll().unwrap_or(-1.0)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_tree_top_is_fs_root(core: *const AppCore) -> bool {
    unsafe { &*core }.tree_top_is_fs_root
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_set_tree_top_is_fs_root(core: *mut AppCore, pinned: bool) {
    unsafe { &mut *core }.set_tree_top_is_fs_root(pinned)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_toggle_cursor_selection(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.toggle_cursor_selection()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_toggle_folder_collapsed(
    core: *mut AppCore,
    ptr: *const u8,
    len: usize,
) -> bool {
    let fp = unsafe { slice_to_str(ptr, len) };
    unsafe { &mut *core }.toggle_folder_collapsed(fp)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_toggle_collapse_selected_or_current(
    core: *mut AppCore,
) -> bool {
    unsafe { &mut *core }.toggle_collapse_selected_or_current()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_open_photo_at(core: *mut AppCore, idx: i32) -> bool {
    let core = unsafe { &mut *core };
    core.select_photo(idx);
    if core.current_index >= 0 && core.view_mode != ViewMode::Viewer {
        core.view_mode = ViewMode::Viewer;
        true
    } else {
        false
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_open_selected_photo(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.activate_cursor()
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
pub unsafe extern "C" fn rust_core_move_left_mode(core: *mut AppCore, mode: i32) -> bool {
    unsafe { &mut *core }.move_left_with_mode(nav_mode_from_int(mode))
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_move_right_mode(core: *mut AppCore, mode: i32) -> bool {
    unsafe { &mut *core }.move_right_with_mode(nav_mode_from_int(mode))
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_move_up_mode(core: *mut AppCore, mode: i32) -> bool {
    unsafe { &mut *core }.move_up_with_mode(nav_mode_from_int(mode))
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_move_down_mode(core: *mut AppCore, mode: i32) -> bool {
    unsafe { &mut *core }.move_down_with_mode(nav_mode_from_int(mode))
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_jump_rows_mode(
    core: *mut AppCore,
    delta: isize,
    mode: i32,
) -> bool {
    unsafe { &mut *core }.jump_rows_with_mode(delta, nav_mode_from_int(mode))
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_move_home_mode(core: *mut AppCore, mode: i32) -> bool {
    unsafe { &mut *core }.move_home_with_mode(nav_mode_from_int(mode))
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_move_end_mode(core: *mut AppCore, mode: i32) -> bool {
    unsafe { &mut *core }.move_end_with_mode(nav_mode_from_int(mode))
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
    unsafe { &mut *core }.rescan_current_root()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_toggle_recursive(core: *mut AppCore) {
    unsafe { &mut *core }.toggle_recursive()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_toggle_empty_folders(core: *mut AppCore) {
    unsafe { &mut *core }.toggle_show_empty_folders()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_poll(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.poll()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_is_loading(core: *const AppCore) -> bool {
    unsafe { &*core }.is_loading()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_set_blocking(core: *mut AppCore, blocking: bool) {
    unsafe { &mut *core }.blocking = blocking
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_take_unwatched(
    core: *mut AppCore,
    limit: usize,
    cb: WriteStrFn,
    ctx: *mut c_void,
) {
    for dir in unsafe { &mut *core }.take_unwatched(limit) {
        send_str(cb, ctx, &dir);
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_directory_changed(
    core: *mut AppCore,
    ptr: *const u8,
    len: usize,
) -> bool {
    let dir = unsafe { slice_to_str(ptr, len) };
    unsafe { &mut *core }.directory_changed(dir)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_file_changed(
    core: *mut AppCore,
    ptr: *const u8,
    len: usize,
) -> bool {
    let path = unsafe { slice_to_str(ptr, len) };
    unsafe { &mut *core }.file_changed(path)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_toggle_show_hidden(core: *mut AppCore) {
    unsafe { &mut *core }.toggle_show_hidden()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_show_hidden(core: *const AppCore) -> bool {
    unsafe { &*core }.show_hidden
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_set_columns(core: *mut AppCore, columns: i32) -> bool {
    unsafe { &mut *core }.set_columns(columns.max(1) as usize)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_invert_selection(core: *mut AppCore) -> bool {
    unsafe { &mut *core }.invert_selection()
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_collect_deletable_paths(
    core: *const AppCore,
    cb: WriteStrFn,
    ctx: *mut c_void,
) {
    for path in unsafe { &*core }.deletable_paths() {
        send_str(cb, ctx, &path);
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_is_folder_flattened(
    core: *const AppCore,
    ptr: *const u8,
    len: usize,
) -> bool {
    let folder = unsafe { slice_to_str(ptr, len) };
    unsafe { &*core }.flattened_folders.contains(folder)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_toggle_flattened(
    core: *mut AppCore,
    ptr: *const u8,
    len: usize,
) -> bool {
    let folder = unsafe { slice_to_str(ptr, len) };
    unsafe { &mut *core }.toggle_flattened(folder)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_aggregate_selection(core: *mut AppCore, recursive: bool) -> bool {
    unsafe { &mut *core }.aggregate_selection(recursive)
}

#[no_mangle]
pub unsafe extern "C" fn rust_core_in_aggregate(core: *const AppCore) -> bool {
    unsafe { &*core }.aggregate.is_some()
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
pub unsafe extern "C" fn rust_core_set_zoom_raw(core: *mut AppCore, factor: f64) {
    unsafe { &mut *core }.set_zoom_raw(factor)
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
