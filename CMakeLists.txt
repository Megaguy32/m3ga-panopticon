cmake_minimum_required(VERSION 3.24)
project(m3ga-panopticon VERSION 0.0.4 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(ECM 6.0 REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH})
include(KDEInstallDirs)
include(KDECMakeSettings)
include(ECMQmlModule)

set(QT_COMPONENTS Core Gui Widgets Qml Quick QuickControls2 Svg QmlImportScanner GuiPrivate QuickPrivate)
find_package(Qt6 6.8 REQUIRED COMPONENTS ${QT_COMPONENTS})
find_package(KF6 6.0 REQUIRED COMPONENTS
    Config CoreAddons IconThemes XmlGui KIO Completion WidgetsAddons JobWidgets)

# The Rust core, built with Cargo through CXX-Qt's CMake support. The version
# matches the pinned cxx-qt commit in Cargo.toml.
find_package(CxxQt QUIET)
if(NOT CxxQt_FOUND)
    include(FetchContent)
    FetchContent_Declare(CxxQt
        GIT_REPOSITORY https://github.com/KDAB/cxx-qt-cmake.git
        GIT_TAG 64e63f5)
    FetchContent_MakeAvailable(CxxQt)
endif()
cxx_qt_import_crate(
    MANIFEST_PATH Cargo.toml
    CRATES panopticon_core
    LOCKED
    QT_MODULES Qt::Core Qt::Gui Qt::Qml)
# The filter's regular expressions are PCRE2's. Cargo does not pass a static library's system
# libraries on to this link, so it is named here.
find_package(PkgConfig REQUIRED)
pkg_check_modules(PCRE2 REQUIRED IMPORTED_TARGET libpcre2-8)
target_link_libraries(panopticon_core INTERFACE PkgConfig::PCRE2)

add_executable(m3ga-panopticon
    cpp/main.cpp
    cpp/profile.cpp cpp/profile.h
    cpp/cardlayer.cpp cpp/cardlayer.h cpp/thumbservice.h cpp/logoparts.h
    cpp/folderwatcher.cpp cpp/folderwatcher.h
    cpp/bridge.cpp cpp/bridge.h
    cpp/navigation.cpp cpp/navigation.h
    cpp/photogrid.cpp cpp/photogrid.h
    cpp/photoview.cpp cpp/photoview.h cpp/momentum.h
    cpp/kineticscroller.cpp cpp/kineticscroller.h)
# The C++ includes headers that Cargo's build generates (core_api.cxxqt.h): without this, a clean
# build may compile the C++ before they exist
add_dependencies(m3ga-panopticon cargo-build_panopticon_core)
target_compile_definitions(m3ga-panopticon PRIVATE PANOPTICON_VERSION="${PROJECT_VERSION}")
target_include_directories(m3ga-panopticon PRIVATE cpp)

# For qmlprofiler / QML debugging only: lets a debugger connect, so never in releases
option(PANOPTICON_QML_DEBUG "Allow qmlprofiler and the QML debugger to connect" OFF)
if(PANOPTICON_QML_DEBUG)
    target_compile_definitions(m3ga-panopticon PRIVATE QT_QML_DEBUG)
endif()

# The QML, compiled ahead of time into a module together with the C++ items it uses
ecm_add_qml_module(m3ga-panopticon URI io.github.megaguy32.panopticon)
ecm_target_qml_sources(m3ga-panopticon SOURCES
    qml/Main.qml
    qml/OverviewPage.qml
    qml/PhotoViewerPage.qml
    qml/ShortcutsWindow.qml
    qml/AboutWindow.qml
    qml/AssemblingLogo.qml
    qml/ActionItem.qml
    qml/LocationField.qml
    qml/PaneResizer.qml
    qml/PaneHandle.qml
    qml/AppMenu.qml)

target_link_libraries(m3ga-panopticon PRIVATE
    panopticon_core
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg
    Qt6::GuiPrivate Qt6::QuickPrivate
    KF6::ConfigCore KF6::ConfigGui KF6::CoreAddons KF6::IconThemes KF6::XmlGui
    KF6::KIOCore KF6::KIOGui KF6::KIOWidgets KF6::KIOFileWidgets
    KF6::Completion KF6::WidgetsAddons KF6::JobWidgets)

install(TARGETS m3ga-panopticon ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
install(FILES io.github.megaguy32.panopticon.desktop DESTINATION ${KDE_INSTALL_APPDIR})

# The icon: installed into the icon theme, and built in for runs from a build folder
install(DIRECTORY icons/hicolor DESTINATION ${KDE_INSTALL_ICONDIR})
qt_add_resources(m3ga-panopticon app_icon
    PREFIX /icons BASE icons/hicolor/scalable/apps
    FILES icons/hicolor/scalable/apps/io.github.megaguy32.panopticon.svg)
