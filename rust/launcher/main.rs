//! okay-launcher: the Rust front end for the OkaySpace launcher (the app is `okay::launcher_app`, so a platform's glue can
//! start the same app through `okay_rust_app_main`).
use std::process::ExitCode;

fn main() -> ExitCode {
    let code = okay::launcher_app::run(std::env::args().skip(1).collect());
    ExitCode::from(code.clamp(0, 255) as u8)
}
