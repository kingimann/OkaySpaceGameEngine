#pragma once
// The standard library's module files (okayscript/okay/*.okay) as text inside the compiler. build.sh writes their
// definition (build/gen/StdFiles.cpp) from the files, so the compiler needs nothing on disk at run time.
#include <vector>

namespace okayscript {
namespace native {

struct StdFile {
    const char* name;  // "core.okay"
    const char* text;
};

const std::vector<StdFile>& StdFiles();

// okayscript/native/src/kernel32_standins.okay: the OkayScript stand-ins of the kernel32 functions okay.os.layer's Windows
// file imports, for `--windows-stand-ins` builds only (Driver.cpp, AddStandIns; design note 28).
const char* StandInSource();

// okayscript/native/src/web/okay_loader.js: the JavaScript loader `okayscript build --target wasm32` writes beside the
// .wasm (docs/design/okayscript_wasm.md).
const char* WebLoaderSource();

// okayscript/native/src/serve.okay: the development server `okayscript serve` builds and runs (Driver.cpp, ServeCommand;
// docs/design/okayscript_web.md, W6).
const char* ServeSource();

// okayscript/native/src/package.okay: the step `okayscript build --target wasm32 --site <folder> --package` builds and
// runs on the folder (Driver.cpp, PackageSite; docs/design/okayscript_web.md, W13).
const char* PackageSource();

}  // namespace native
}  // namespace okayscript
