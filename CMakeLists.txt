cmake_minimum_required(VERSION 3.24)
project(photos-overview VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(ECM 6.0 REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH})
include(KDEInstallDirs)
include(KDECMakeSettings)
include(ECMQmlModule)

set(QT_COMPONENTS Core Gui Widgets Qml Quick QuickControls2 QmlImportScanner)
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
    CRATES photos_overview
    LOCKED
    QT_MODULES Qt::Core Qt::Gui Qt::Qml)

add_executable(photos-overview
    cpp/main.cpp
    cpp/bridge.cpp cpp/bridge.h
    cpp/navigation.cpp cpp/navigation.h
    cpp/photogrid.cpp cpp/photogrid.h
    cpp/photoview.cpp cpp/photoview.h cpp/momentum.h
    cpp/kineticscroller.cpp cpp/kineticscroller.h)
target_compile_definitions(photos-overview PRIVATE PHOTOS_OVERVIEW_VERSION="${PROJECT_VERSION}")
target_include_directories(photos-overview PRIVATE cpp)

# The QML, compiled ahead of time into a module together with the C++ items it uses
ecm_add_qml_module(photos-overview URI org.kde.photosoverview)
ecm_target_qml_sources(photos-overview SOURCES
    qml/Main.qml
    qml/OverviewPage.qml
    qml/PhotoViewerPage.qml
    qml/ShortcutsWindow.qml
    qml/ActionItem.qml
    qml/LocationField.qml
    qml/PaneResizer.qml
    qml/PaneHandle.qml
    qml/AppMenu.qml)

target_link_libraries(photos-overview PRIVATE
    photos_overview
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Qml Qt6::Quick Qt6::QuickControls2
    KF6::ConfigCore KF6::ConfigGui KF6::CoreAddons KF6::IconThemes KF6::XmlGui
    KF6::KIOCore KF6::KIOGui KF6::KIOWidgets KF6::KIOFileWidgets
    KF6::Completion KF6::WidgetsAddons KF6::JobWidgets)

install(TARGETS photos-overview ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
