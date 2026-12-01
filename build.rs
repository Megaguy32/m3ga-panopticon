use std::env;
use std::path::PathBuf;
use std::process::Command;

fn main() {
    println!("cargo:rerun-if-changed=cpp/bridge.h");
    println!("cargo:rerun-if-changed=cpp/bridge.cpp");
    println!("cargo:rerun-if-changed=cpp/navigation.h");
    println!("cargo:rerun-if-changed=cpp/navigation.cpp");
    println!("cargo:rerun-if-changed=cpp/photogrid.h");
    println!("cargo:rerun-if-changed=cpp/photogrid.cpp");
    println!("cargo:rerun-if-changed=qml");

    let out_dir = PathBuf::from(env::var("OUT_DIR").expect("OUT_DIR not set"));
    let moc_cpp = out_dir.join("moc_bridge.cpp");
    let bridge_obj = out_dir.join("bridge.o");
    let moc_obj = out_dir.join("moc_bridge.o");
    let archive = out_dir.join("libqtbridge.a");

    // 1. Query Qt6 + KF6 compiler flags via pkg-config
    let pkg_out = Command::new("pkg-config")
        .args([
            "--cflags",
            "Qt6Core",
            "Qt6Gui",
            "Qt6Widgets",
            "Qt6Qml",
            "Qt6Quick",
            "Qt6QuickControls2",
            "KF6CoreAddons",
        ])
        .output()
        .expect("Failed to execute pkg-config for Qt6/KF6");
    if !pkg_out.status.success() {
        panic!(
            "pkg-config failed: {}",
            String::from_utf8_lossy(&pkg_out.stderr)
        );
    }
    let cflags_str = String::from_utf8(pkg_out.stdout).expect("Invalid UTF-8 from pkg-config");
    let mut cflags: Vec<String> = cflags_str
        .split_whitespace()
        .map(|s| s.to_string())
        .collect();
    // KDE Frameworks ship no pkg-config files for these modules.
    for module in [
        "KIconThemes",
        "KXmlGui",
        "KConfig",
        "KConfigCore",
        "KConfigGui",
        "KConfigWidgets",
        "KWidgetsAddons",
        "KCoreAddons",
        "KIO",
        "KIOCore",
        "KIOGui",
        "KIOWidgets",
        "KIOFileWidgets",
        "KJobWidgets",
        "KCompletion",
        "KService",
    ] {
        cflags.push(format!("-I/usr/include/KF6/{module}"));
    }

    // 2. Run Qt6 moc on cpp/bridge.h
    let moc_bin = if PathBuf::from("/usr/lib/qt6/moc").exists() {
        "/usr/lib/qt6/moc"
    } else {
        "moc"
    };
    let moc_status = Command::new(moc_bin)
        .arg("cpp/bridge.h")
        .arg("-o")
        .arg(&moc_cpp)
        .status()
        .expect("Failed to run Qt6 moc");
    assert!(moc_status.success(), "Qt6 moc failed on cpp/bridge.h");

    // 3. Compile cpp/bridge.cpp and moc_bridge.cpp with C++20 + -fPIC
    let cxx = env::var("CXX").unwrap_or_else(|_| "g++".to_string());

    let status1 = Command::new(&cxx)
        .args(["-std=c++20", "-fPIC", "-O2", "-Wall", "-Wextra", "-c"])
        .args(&cflags)
        .arg(format!("-DPHOTOS_OVERVIEW_VERSION=\"{}\"", env!("CARGO_PKG_VERSION")))
        .arg("-Icpp")
        .arg("cpp/bridge.cpp")
        .arg("-o")
        .arg(&bridge_obj)
        .status()
        .expect("Failed to invoke C++ compiler on bridge.cpp");
    assert!(status1.success(), "Compilation of cpp/bridge.cpp failed");

    let status2 = Command::new(&cxx)
        .args(["-std=c++20", "-fPIC", "-O2", "-c"])
        .args(&cflags)
        .arg("-Icpp")
        .arg(&moc_cpp)
        .arg("-o")
        .arg(&moc_obj)
        .status()
        .expect("Failed to invoke C++ compiler on moc_bridge.cpp");
    assert!(status2.success(), "Compilation of moc_bridge.cpp failed");

    let mut nav_objs = Vec::new();
    let nav_moc = out_dir.join("moc_navigation.cpp");
    let moc_nav_status = Command::new(moc_bin)
        .arg("cpp/navigation.h")
        .arg("-o")
        .arg(&nav_moc)
        .status()
        .expect("Failed to run Qt6 moc");
    assert!(moc_nav_status.success(), "Qt6 moc failed on cpp/navigation.h");
    let grid_moc = out_dir.join("moc_photogrid.cpp");
    let moc_grid_status = Command::new(moc_bin)
        .arg("cpp/photogrid.h")
        .arg("-o")
        .arg(&grid_moc)
        .status()
        .expect("Failed to run Qt6 moc");
    assert!(moc_grid_status.success(), "Qt6 moc failed on cpp/photogrid.h");
    for (source, name) in [
        (PathBuf::from("cpp/navigation.cpp"), "navigation.o"),
        (nav_moc, "moc_navigation.o"),
        (PathBuf::from("cpp/photogrid.cpp"), "photogrid.o"),
        (grid_moc, "moc_photogrid.o"),
    ] {
        let object = out_dir.join(name);
        let status = Command::new(&cxx)
            .args(["-std=c++20", "-fPIC", "-O2", "-Wall", "-Wextra", "-c"])
            .args(&cflags)
            .arg("-Icpp")
            .arg(&source)
            .arg("-o")
            .arg(&object)
            .status()
            .expect("Failed to invoke C++ compiler");
        assert!(status.success(), "Compilation of {name} failed");
        nav_objs.push(object);
    }

    // 4. Pack static archive libqtbridge.a
    let ar_status = Command::new("ar")
        .arg("crus")
        .arg(&archive)
        .arg(&bridge_obj)
        .arg(&moc_obj)
        .args(&nav_objs)
        .status()
        .expect("Failed to invoke ar");
    assert!(ar_status.success(), "ar failed creating libqtbridge.a");

    // 5. Link static bridge + system Qt6 & KDE Frameworks 6 libraries
    println!("cargo:rustc-link-search=native={}", out_dir.display());
    println!("cargo:rustc-link-lib=static=qtbridge");

    for lib in [
        "Qt6Widgets",
        "Qt6QuickControls2",
        "Qt6Quick",
        "Qt6OpenGL",
        "Qt6Gui",
        "Qt6Qml",
        "Qt6Network",
        "Qt6Core",
        "KF6CoreAddons",
        "KF6IconThemes",
        "KF6XmlGui",
        "KF6ConfigCore",
        "KF6ConfigGui",
        "KF6KIOCore",
        "KF6KIOGui",
        "KF6KIOWidgets",
        "KF6KIOFileWidgets",
        "KF6JobWidgets",
        "KF6Completion",
        "KF6WidgetsAddons",
        "stdc++",
    ] {
        println!("cargo:rustc-link-lib=dylib={lib}");
    }
}
