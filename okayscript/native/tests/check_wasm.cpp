// check_wasm: our own WebAssembly validator (OkayCodegen wasm/validate.hpp) on .wasm files, for the wasm32 tests
// (tests/wasm/run_wasm.sh). Prints "ok <file> <bytes> code <n> data <n> functions <n> pages <n>" per valid file, or the
// reason it is not valid; exit code 1 when any file is not valid. Our own code.
#include "wasm/validate.hpp"

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    int status = 0;
    for (int i = 1; i < argc; ++i) {
        std::ifstream in(argv[i], std::ios::binary);
        if (!in) {
            std::cerr << "check_wasm: can't read " << argv[i] << "\n";
            status = 1;
            continue;
        }
        std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::string error;
        okaycodegen::wasm::WasmSummary s;
        if (!okaycodegen::wasm::validateModule(bytes, error, &s)) {
            std::cout << "invalid " << argv[i] << ": " << error << "\n";
            status = 1;
            continue;
        }
        std::cout << "ok " << argv[i] << " " << bytes.size() << " code " << s.codeBytes << " data " << s.dataBytes
                  << " functions " << s.functions << " pages " << s.memoryPages << "\n";
    }
    return status;
}
