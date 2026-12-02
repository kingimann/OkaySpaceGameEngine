//! okay-launcher: the OkaySpace app (the app is `okay::launcher_app`, so a platform's glue can start the same app through
//! `okay_rust_app_start` / `okay_rust_app_frame`). On a desktop `main` runs the frame loop itself. In the browser (the
//! WebAssembly test version, built for wasm32-unknown-emscripten by scripts/build-web-app.sh) the page's animation frames
//! drive it: `main` starts the app and hands its frame to the browser (emscripten_set_main_loop_arg, Emscripten's documented
//! C API in emscripten.h), and returns while the page keeps running.

#[cfg(not(target_os = "emscripten"))]
fn main() -> std::process::ExitCode {
    let code = okay::launcher_app::run(std::env::args().skip(1).collect());
    std::process::ExitCode::from(code.clamp(0, 255) as u8)
}

#[cfg(target_os = "emscripten")]
mod web {
    use std::os::raw::{c_int, c_void};

    extern "C" {
        // emscripten.h: call `func(arg)` once per animation frame (fps 0 = requestAnimationFrame); `simulate_infinite_loop` 0 =
        // return to the caller.
        pub fn emscripten_set_main_loop_arg(func: extern "C" fn(*mut c_void), arg: *mut c_void, fps: c_int, simulate_infinite_loop: c_int);
        pub fn emscripten_cancel_main_loop();
    }

    pub extern "C" fn frame(app: *mut c_void) {
        let r = unsafe { &mut *(app as *mut okay::launcher_app::Running) };
        if !r.frame() {
            unsafe { emscripten_cancel_main_loop() };
        }
    }
}

#[cfg(target_os = "emscripten")]
fn main() {
    // The page's own folder in memory: the launcher's data folder and the account's (the sign-in is also kept in the page's
    // storage by the account service, so it survives a reload).
    let data = "/okay";
    let _ = std::fs::create_dir_all(format!("{}/Projects", data));
    let mut args: Vec<String> = ["--data", data, "--config", "/okay/account"].iter().map(|s| s.to_string()).collect();
    args.extend(std::env::args().skip(1));
    match okay::launcher_app::start(args) {
        Ok(Some(r)) => {
            let app = Box::into_raw(Box::new(r)) as *mut std::os::raw::c_void; // lives as long as the page
            unsafe { web::emscripten_set_main_loop_arg(web::frame, app, 0, 0) };
        }
        Ok(None) => {}
        Err(code) => eprintln!("okay-launcher: could not start (code {})", code),
    }
}
