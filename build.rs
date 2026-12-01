use cxx_qt_build::CxxQtBuilder;

fn main() {
    CxxQtBuilder::new()
        .qt_module("Gui")
        .qt_module("Qml")
        .files(["src/grid.rs", "src/tree_model.rs"])
        .build();
}
