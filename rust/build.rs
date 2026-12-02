// Links the Rust library to the engine: the static library okay_c and everything it brings in, as CMake worked it out in
// <build folder>/okay_c_link.txt (engine/src/CApi/CMakeLists.txt). Standard library only. Written from the Cargo book's
// "Build Scripts" chapter (cargo:rustc-link-arg, rerun-if-changed, rerun-if-env-changed).
use std::env;
use std::fs;
use std::path::{Path, PathBuf};

fn main() {
    println!("cargo:rerun-if-env-changed=OKAY_BUILD_DIR");
    println!("cargo:rerun-if-changed=build.rs");
    let manifest = PathBuf::from(env::var("CARGO_MANIFEST_DIR").expect("CARGO_MANIFEST_DIR"));
    let build_dir = match env::var("OKAY_BUILD_DIR") {
        Ok(d) if !d.is_empty() => PathBuf::from(d),
        _ => manifest.join("..").join("build"),
    };
    // A phone app (iOS, Android): the crate is built as a static library (`cargo rustc --lib --crate-type staticlib`, run by
    // platform/ios/tools/build_ios.sh app) and the app's own CMake target links it together with okay_c, so nothing is linked
    // here and no engine build folder is needed.
    let os = env::var("CARGO_CFG_TARGET_OS").unwrap_or_default();
    if os == "ios" || os == "android" {
        return;
    }
    let list = build_dir.join("okay_c_link.txt");
    println!("cargo:rerun-if-changed={}", list.display());
    let text = fs::read_to_string(&list).unwrap_or_else(|e| {
        panic!(
            "\n\nThe engine is not built where this looks for it: {} ({}).\n\
             Build the okay_c target with CMake first, then set OKAY_BUILD_DIR to that build folder.\n\n",
            list.display(),
            e
        )
    });
    let target = env::var("TARGET").unwrap_or_default();
    let msvc = target.contains("msvc");
    let mut files: Vec<String> = Vec::new();
    let mut system: Vec<String> = Vec::new();
    // A line may hold several items separated by ';' (a CMake list: the object files of an object library).
    for item in text.lines().flat_map(|l| l.split(';')).map(str::trim).filter(|s| !s.is_empty()) {
        let p = Path::new(item);
        if p.is_absolute() || item.ends_with(".a") || item.ends_with(".o") || item.ends_with(".lib") || item.ends_with(".obj") {
            println!("cargo:rerun-if-changed={}", item);
            if !files.iter().any(|f| f == item) {
                files.push(item.to_string());
            }
        } else if item.starts_with('-') {
            system.push(item.to_string());
        } else if !item.contains("::") {
            system.push(if msvc { format!("{}.lib", item) } else { format!("-l{}", item) });
        }
    }
    if files.is_empty() {
        panic!("{} lists no libraries", list.display());
    }
    // The engine's static libraries refer to each other both ways: a group lets the GNU linker go round them until done.
    if !msvc {
        println!("cargo:rustc-link-arg=-Wl,--start-group");
    }
    for f in &files {
        println!("cargo:rustc-link-arg={}", f);
    }
    if !msvc {
        println!("cargo:rustc-link-arg=-Wl,--end-group");
    }
    for s in &system {
        println!("cargo:rustc-link-arg={}", s);
    }
    if target.contains("emscripten") {
        // The browser test version (scripts/build-web-app.sh): emcc links, and these are its settings (Emscripten's documented
        // -s options, as player/CMakeLists.txt gives the web player): WebGL 2 for the OpenGL painter, memory that grows, a
        // browser page only, a 1 MB stack, and the C++ runtime (emcc picks libc++ itself). The page (web/app/index.html) loads it.
        for a in [
            "-sMAX_WEBGL_VERSION=2",
            "-sGL_ENABLE_GET_PROC_ADDRESS",
            "-sALLOW_MEMORY_GROWTH=1",
            "-sINITIAL_MEMORY=67108864",
            "-sEXIT_RUNTIME=0",
            "-sENVIRONMENT=web",
            "-sSTACK_SIZE=1048576",
            "-sMODULARIZE=0",
            // Rust's standard library for this target is built with WebAssembly features newer than the wasm-opt of the
            // Emscripten the web player pins (3.1.51), which then refuses the file at -O2 and up: the link stays at -O1 (the C++
            // and Rust code are already optimised when compiled) and drops the names section to keep the download small.
            "-O1",
            "-Wl,--strip-all",
        ] {
            println!("cargo:rustc-link-arg={}", a);
        }
        println!("cargo:rerun-if-env-changed=OKAY_WEB_LINK_ARGS");
        if let Ok(extra) = env::var("OKAY_WEB_LINK_ARGS") {
            for a in extra.split_whitespace() {
                println!("cargo:rustc-link-arg={}", a);
            }
        }
    } else if !msvc {
        // The engine is C++: its runtime library (Rust links with the C compiler driver).
        println!("cargo:rustc-link-arg=-lstdc++");
        println!("cargo:rustc-link-arg=-lm");
    }
    if target.contains("linux") {
        println!("cargo:rustc-link-arg=-ldl");
        println!("cargo:rustc-link-arg=-pthread");
    }
}
