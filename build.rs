use cxx_qt_build::CxxQtBuilder;

fn main() {
    let builder = CxxQtBuilder::new()
        .qt_module("Gui")
        .qt_module("Qml")
        .files([
            "src/core_api.rs",
            "src/tree_model.rs",
            "src/scan_notifier.rs",
        ]);
    // SAFETY: only adds a warning flag; GCC misreads CXX's generated Vec
    // constructors as reads of uninitialised memory
    let builder = unsafe {
        builder.cc_builder(|cc| {
            cc.flag_if_supported("-Wno-maybe-uninitialized");
        })
    };
    builder.build();
}
