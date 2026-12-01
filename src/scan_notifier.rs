//! Wakes the GUI thread when the scanner has results, instead of polling for them.

use core::pin::Pin;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Mutex;

use cxx_qt::{CxxQtThread, Threading};

#[cxx_qt::bridge]
pub mod qobject {
    extern "RustQt" {
        #[qobject]
        type ScanNotifier = super::ScanNotifierRust;
    }

    impl cxx_qt::Threading for ScanNotifier {}
    impl cxx_qt::Initialize for ScanNotifier {}

    extern "RustQt" {
        /// Listings are waiting to be collected (emitted on the GUI thread)
        #[qsignal]
        #[cxx_name = "resultsReady"]
        fn results_ready(self: Pin<&mut ScanNotifier>);
    }
}

use qobject::ScanNotifier;

#[derive(Default)]
pub struct ScanNotifierRust;

/// The GUI thread of the notifier, once there is one
static THREAD: Mutex<Option<CxxQtThread<ScanNotifier>>> = Mutex::new(None);
/// A wake-up is already queued: later results are collected with it
static PENDING: AtomicBool = AtomicBool::new(false);

impl cxx_qt::Initialize for ScanNotifier {
    fn initialize(self: Pin<&mut Self>) {
        if let Ok(mut thread) = THREAD.lock() {
            *thread = Some(self.qt_thread());
        }
    }
}

/// Called by scanner threads after they deliver a result
pub fn wake() {
    if PENDING.swap(true, Ordering::AcqRel) {
        return;
    }
    let queued = THREAD.lock().ok().and_then(|thread| {
        thread.as_ref().map(|t| {
            t.queue(|notifier: Pin<&mut ScanNotifier>| {
                PENDING.store(false, Ordering::Release);
                notifier.results_ready();
            })
        })
    });
    // No notifier (tests, or it is gone): nothing will collect, so do not block later wakes
    if !matches!(queued, Some(Ok(()))) {
        PENDING.store(false, Ordering::Release);
    }
}
