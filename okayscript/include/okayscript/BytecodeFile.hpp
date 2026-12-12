#pragma once
// OkayScript bytecode files (.okbc): a whole compiled program saved to bytes and read back, so a script can run
// without its source and without the parser (the CLI: `okayscript --compile a.okay -o a.okbc`, then
// `okayscript a.okbc`). The same chunks the source path runs are saved: there is one compiler and one instruction set.
//
// Written for this project. The layout (a fixed header with a magic number, versions, flags and a checksum, then
// tagged, length-prefixed sections) is a common file-format idea; the CRC-32 is the standard IEEE 802.3 polynomial,
// written here from its definition. Format, sections and every instruction: docs/scripting/okayscript_bytecode.md.
//
// Reading never trusts the bytes: every count is checked against the bytes left, every index against its table, and
// every chunk goes through the verifier (Verify.hpp) before anything can run. A file that fails any check is refused
// with a BytecodeError (a SyntaxError: "the program can't be read") that says what is wrong.
#include "okayscript/Ast.hpp"
#include "okayscript/Error.hpp"
#include <cstdint>
#include <string>

namespace okayscript {

/// The file starts with these 8 bytes. The first is not text (a text file is never taken for bytecode), and the
/// CR LF and Ctrl-Z bytes show a file damaged by a text-mode copy.
constexpr unsigned char kBytecodeMagic[8] = {0x89, 'O', 'K', 'B', 'C', 0x0D, 0x0A, 0x1A};
/// The file layout. A different major is refused; a newer minor is read as long as it has no section this reader
/// must understand but does not.
constexpr std::uint16_t kBytecodeFormatMajor = 1;
constexpr std::uint16_t kBytecodeFormatMinor = 10;   // 1 (2026-12-08): value kind 2, PushReal, PushInt's type, exact kinds; 2 (2026-12-10): RangeStart; 3 (2026-12-10): CopyValue and a class's struct byte; 4 (2026-12-10): PlaceGuard; 5 (2026-12-10): a `T?` parameter's or field's item byte; 6 (2026-12-10): a `List<T?>`'s item byte (design note 192); 7 (2026-12-10): type parameters of functions, structs and fields, and a class's interfaces (design notes 153, 156); 8 (2026-12-10): a function's flags byte may have 2, a `Get` method's `-> ref` result (design note 197); 9 (2026-12-12): the item byte of a `dynamic` (kDynamicValue, design note 236); 10 (2026-12-12): AppendSlot (design note 241)
/// The language the chunks were compiled for (instruction meanings, operand rules). A different one is refused: the
/// file must be compiled again from its source.
constexpr std::uint16_t kBytecodeLanguageVersion = 3;   // 2: ~ << >> and `is` (2026-11-30); 3: a member's visibility byte may be 2 (internal) and `new` may name its arguments (2026-12-05, design note 75)
constexpr std::size_t kBytecodeHeaderSize = 32;

/// A bytecode file could not be read: damaged, cut short, from another version, or refused by the verifier.
struct BytecodeError : SyntaxError {
    explicit BytecodeError(const std::string& msg) : SyntaxError("bytecode: " + msg, 0) {}
};

/// What a file's header and tables say (for `okayscript --verify` and tests).
struct BytecodeInfo {
    std::uint16_t formatMajor = 0, formatMinor = 0, languageVersion = 0;
    /// 0: the program runs the same on any value type; 1: it has 64-bit whole numbers (123L), which a value type
    /// without them (the engine's) runs as floats, exactly as it runs the same source; 2: it was compiled for the typed
    /// number model (Limits::nativeNumbers): typed whole numbers and floats (PushInt's type, PushReal) and the exact
    /// number kinds of declarations (KI8 ... KChar), which a value type without them runs as floats.
    unsigned char valueKind = 0;
    std::uint32_t flags = 0;
    std::string sourceName;
    std::size_t chunks = 0, functions = 0, classes = 0, lambdas = 0, instructions = 0, bytes = 0;
};

/// The bytes start with the bytecode magic.
bool IsBytecode(const std::string& bytes);
/// Compile every body of `prog` (CompileProgram) and save the program. `sourceName` is kept for messages.
std::string WriteBytecode(const Program& prog, const std::string& sourceName = "");
/// Read a saved program into `out` (functions, classes, local names; every body as checked bytecode). Throws
/// BytecodeError and leaves `out` unusable on any problem.
void ReadBytecode(const std::string& bytes, Program& out, BytecodeInfo* info = nullptr);
/// The source name a bytecode file was compiled from, or "" when the file can't say (damaged: ReadBytecode tells why).
/// Reads only the header and two sections; checks nothing else.
std::string BytecodeSourceName(const std::string& bytes);
/// Bytecode when `text` starts with the magic (ReadBytecode), else source (ParseSource). Throws SyntaxError.
void LoadProgram(const std::string& text, Program& out);

/// The CRC-32 (IEEE 802.3, reflected, as in zip and PNG) of `n` bytes.
std::uint32_t Crc32(const unsigned char* data, std::size_t n);

} // namespace okayscript
