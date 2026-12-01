//! Background threads give way to the interface.
//!
//! The GUI and rendering threads must get a core the moment they need one;
//! listing, building and decoding take whatever is left. Linux's normal
//! scheduler ignores thread priorities, but honours a per-thread nice value.

/// How readily a thread gives way: higher gives way more
pub const SCANNING: i32 = 10;
pub const TAKING_IN: i32 = 5;
pub const BUILDING: i32 = 5;

/// Lowers the calling thread's priority to `nice` (0 is normal, 19 the lowest)
pub fn give_way(nice: i32) {
    #[cfg(target_os = "linux")]
    // SAFETY: plain system calls on the calling thread
    unsafe {
        let tid = libc::gettid();
        libc::setpriority(libc::PRIO_PROCESS, tid as libc::id_t, nice);
    }
    #[cfg(not(target_os = "linux"))]
    let _ = nice;
}
