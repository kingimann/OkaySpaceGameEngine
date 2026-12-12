#pragma once
// The WebAssembly binary format's numbers (WebAssembly Core Specification 2.0, chapter 5 "Binary Format"): the section
// ids, value types and opcodes OkayCodegen's wasm32 back end writes and its validator reads, and the LEB128 integers
// (5.2.2) both use. One place for them, so the writer (wasm/module.cpp) and the validator (wasm/validate.cpp) cannot
// disagree. Our own code, written from the specification's text.
#include <cstdint>
#include <string>
#include <vector>

namespace okaycodegen {
namespace wasm {

// 5.5.2: section ids.
enum Section : unsigned char {
    kSecCustom = 0, kSecType = 1, kSecImport = 2, kSecFunction = 3, kSecTable = 4, kSecMemory = 5, kSecGlobal = 6,
    kSecExport = 7, kSecStart = 8, kSecElement = 9, kSecCode = 10, kSecData = 11, kSecDataCount = 12
};

// 5.3.1 to 5.3.6: value types, the function type's lead byte, the empty block type, a funcref table.
enum ValType : unsigned char { kI32 = 0x7F, kI64 = 0x7E, kF32 = 0x7D, kF64 = 0x7C, kV128 = 0x7B, kFuncRef = 0x70 };
const unsigned char kFuncTypeLead = 0x60;
const unsigned char kBlockEmpty = 0x40;

// 5.4: the opcodes used (one byte each, except the 0xFC group).
enum Opcode : unsigned char {
    kUnreachable = 0x00, kNop = 0x01, kBlock = 0x02, kLoop = 0x03, kIf = 0x04, kElse = 0x05, kEnd = 0x0B,
    kBr = 0x0C, kBrIf = 0x0D, kBrTable = 0x0E, kReturn = 0x0F, kCall = 0x10, kCallIndirect = 0x11,
    kDrop = 0x1A, kSelect = 0x1B,
    kLocalGet = 0x20, kLocalSet = 0x21, kLocalTee = 0x22, kGlobalGet = 0x23, kGlobalSet = 0x24,
    kI32Load = 0x28, kI64Load = 0x29, kF32Load = 0x2A, kF64Load = 0x2B,
    kI32Load8S = 0x2C, kI32Load8U = 0x2D, kI32Load16S = 0x2E, kI32Load16U = 0x2F,
    kI64Load8S = 0x30, kI64Load8U = 0x31, kI64Load16S = 0x32, kI64Load16U = 0x33, kI64Load32S = 0x34,
    kI64Load32U = 0x35,
    kI32Store = 0x36, kI64Store = 0x37, kF32Store = 0x38, kF64Store = 0x39, kI32Store8 = 0x3A, kI32Store16 = 0x3B,
    kI64Store8 = 0x3C, kI64Store16 = 0x3D, kI64Store32 = 0x3E, kMemorySize = 0x3F, kMemoryGrow = 0x40,
    kI32Const = 0x41, kI64Const = 0x42, kF32Const = 0x43, kF64Const = 0x44,
    kI32Eqz = 0x45, kI32Eq = 0x46, kI32Ne = 0x47, kI32LtS = 0x48, kI32LtU = 0x49, kI32GtS = 0x4A, kI32GtU = 0x4B,
    kI32LeS = 0x4C, kI32LeU = 0x4D, kI32GeS = 0x4E, kI32GeU = 0x4F,
    kI64Eqz = 0x50, kI64Eq = 0x51, kI64Ne = 0x52, kI64LtS = 0x53, kI64LtU = 0x54, kI64GtS = 0x55, kI64GtU = 0x56,
    kI64LeS = 0x57, kI64LeU = 0x58, kI64GeS = 0x59, kI64GeU = 0x5A,
    kF32Eq = 0x5B, kF32Ne = 0x5C, kF32Lt = 0x5D, kF32Gt = 0x5E, kF32Le = 0x5F, kF32Ge = 0x60,
    kF64Eq = 0x61, kF64Ne = 0x62, kF64Lt = 0x63, kF64Gt = 0x64, kF64Le = 0x65, kF64Ge = 0x66,
    kI32Clz = 0x67, kI32Ctz = 0x68, kI32Popcnt = 0x69, kI32Add = 0x6A, kI32Sub = 0x6B, kI32Mul = 0x6C,
    kI32DivS = 0x6D, kI32DivU = 0x6E, kI32RemS = 0x6F, kI32RemU = 0x70, kI32And = 0x71, kI32Or = 0x72,
    kI32Xor = 0x73, kI32Shl = 0x74, kI32ShrS = 0x75, kI32ShrU = 0x76, kI32Rotl = 0x77, kI32Rotr = 0x78,
    kI64Clz = 0x79, kI64Ctz = 0x7A, kI64Popcnt = 0x7B, kI64Add = 0x7C, kI64Sub = 0x7D, kI64Mul = 0x7E,
    kI64DivS = 0x7F, kI64DivU = 0x80, kI64RemS = 0x81, kI64RemU = 0x82, kI64And = 0x83, kI64Or = 0x84,
    kI64Xor = 0x85, kI64Shl = 0x86, kI64ShrS = 0x87, kI64ShrU = 0x88, kI64Rotl = 0x89, kI64Rotr = 0x8A,
    kF32Abs = 0x8B, kF32Neg = 0x8C, kF32Sqrt = 0x91, kF32Add = 0x92, kF32Sub = 0x93, kF32Mul = 0x94, kF32Div = 0x95,
    kF64Abs = 0x99, kF64Neg = 0x9A, kF64Sqrt = 0x9F, kF64Add = 0xA0, kF64Sub = 0xA1, kF64Mul = 0xA2, kF64Div = 0xA3,
    kI32WrapI64 = 0xA7, kI32TruncF32S = 0xA8, kI32TruncF64S = 0xAA, kI64ExtendI32S = 0xAC, kI64ExtendI32U = 0xAD,
    kI64TruncF32S = 0xAE, kI64TruncF64S = 0xB0, kF32ConvertI64S = 0xB4, kF32DemoteF64 = 0xB6,
    kF64ConvertI64S = 0xB9, kF64PromoteF32 = 0xBB, kI32ReinterpretF32 = 0xBC, kI64ReinterpretF64 = 0xBD,
    kF32ReinterpretI32 = 0xBE, kF64ReinterpretI64 = 0xBF,
    kI32Extend8S = 0xC0, kI32Extend16S = 0xC1, kI64Extend8S = 0xC2, kI64Extend16S = 0xC3, kI64Extend32S = 0xC4,
    kPrefixFC = 0xFC
};
// 5.4.6 and 5.4.7, after 0xFC: the bulk memory instructions.
enum OpcodeFC : unsigned char { kMemoryInit = 8, kDataDrop = 9, kMemoryCopy = 10, kMemoryFill = 11 };

// After 0xFE: the atomic instructions of the WebAssembly threads proposal (shared memory; the i64 forms OkayCodegen
// writes, each with a memarg whose alignment is the access's width), and atomic.fence (followed by a 0 byte).
const unsigned char kPrefixFE = 0xFE;
enum OpcodeFE : unsigned {
    kMemoryAtomicNotify = 0x00, kMemoryAtomicWait32 = 0x01, kMemoryAtomicWait64 = 0x02, kAtomicFence = 0x03,
    kI64AtomicLoad = 0x11, kI64AtomicLoad8U = 0x14, kI64AtomicLoad16U = 0x15, kI64AtomicLoad32U = 0x16,
    kI64AtomicStore = 0x18, kI64AtomicStore8 = 0x1B, kI64AtomicStore16 = 0x1C, kI64AtomicStore32 = 0x1D,
    kI64AtomicRmwAdd = 0x1F, kI64AtomicRmw8AddU = 0x22, kI64AtomicRmw16AddU = 0x23, kI64AtomicRmw32AddU = 0x24,
    kI64AtomicRmwXchg = 0x42, kI64AtomicRmw8XchgU = 0x45, kI64AtomicRmw16XchgU = 0x46, kI64AtomicRmw32XchgU = 0x47,
    kI64AtomicRmwCmpxchg = 0x49, kI64AtomicRmw8CmpxchgU = 0x4C, kI64AtomicRmw16CmpxchgU = 0x4D,
    kI64AtomicRmw32CmpxchgU = 0x4E
};

// 5.4.8, after 0xFD: the vector (SIMD128) instructions used, each opcode a LEB128 number. Where an operation exists for
// several lane shapes the comment gives the others' opcodes; the writer and the validator take them from here.
const unsigned char kPrefixFD = 0xFD;
enum OpcodeFD : unsigned {
    kV128Load = 0x00, kV128Store = 0x0B, kV128Const = 0x0C, kI8x16Shuffle = 0x0D,
    kI8x16Splat = 0x0F, kI16x8Splat = 0x10, kI32x4Splat = 0x11, kI64x2Splat = 0x12, kF32x4Splat = 0x13,
    kF64x2Splat = 0x14,
    kI8x16ExtractLaneS = 0x15, kI8x16ExtractLaneU = 0x16, kI8x16ReplaceLane = 0x17,
    kI16x8ExtractLaneS = 0x18, kI16x8ExtractLaneU = 0x19, kI16x8ReplaceLane = 0x1A,
    kI32x4ExtractLane = 0x1B, kI32x4ReplaceLane = 0x1C, kI64x2ExtractLane = 0x1D, kI64x2ReplaceLane = 0x1E,
    kF32x4ExtractLane = 0x1F, kF32x4ReplaceLane = 0x20, kF64x2ExtractLane = 0x21, kF64x2ReplaceLane = 0x22,
    kI8x16Eq = 0x23,  // then ne, lt_s, lt_u, gt_s, gt_u, le_s, le_u, ge_s, ge_u (0x23..0x2C); i16x8 0x2D.., i32x4 0x37..
    kI16x8Eq = 0x2D, kI32x4Eq = 0x37,
    kF32x4Eq = 0x41,  // then ne, lt, gt, le, ge (0x41..0x46); f64x2 0x47..0x4C
    kF64x2Eq = 0x47,
    kV128Not = 0x4D, kV128And = 0x4E, kV128AndNot = 0x4F, kV128Or = 0x50, kV128Xor = 0x51, kV128Bitselect = 0x52,
    kV128AnyTrue = 0x53,
    kI8x16Abs = 0x60, kI8x16Neg = 0x61, kI8x16AllTrue = 0x63, kI8x16Shl = 0x6B, kI8x16ShrS = 0x6C, kI8x16ShrU = 0x6D,
    kI8x16Add = 0x6E, kI8x16Sub = 0x71, kI8x16MinS = 0x76, kI8x16MinU = 0x77, kI8x16MaxS = 0x78, kI8x16MaxU = 0x79,
    kI16x8Abs = 0x80, kI16x8Neg = 0x81, kI16x8AllTrue = 0x83, kI16x8Shl = 0x8B, kI16x8ShrS = 0x8C, kI16x8ShrU = 0x8D,
    kI16x8Add = 0x8E, kI16x8Sub = 0x91, kI16x8Mul = 0x95, kI16x8MinS = 0x96, kI16x8MinU = 0x97, kI16x8MaxS = 0x98,
    kI16x8MaxU = 0x99,
    kI32x4Abs = 0xA0, kI32x4Neg = 0xA1, kI32x4AllTrue = 0xA3, kI32x4Shl = 0xAB, kI32x4ShrS = 0xAC, kI32x4ShrU = 0xAD,
    kI32x4Add = 0xAE, kI32x4Sub = 0xB1, kI32x4Mul = 0xB5, kI32x4MinS = 0xB6, kI32x4MinU = 0xB7, kI32x4MaxS = 0xB8,
    kI32x4MaxU = 0xB9,
    kI64x2Abs = 0xC0, kI64x2Neg = 0xC1, kI64x2AllTrue = 0xC3, kI64x2Shl = 0xCB, kI64x2ShrS = 0xCC, kI64x2ShrU = 0xCD,
    kI64x2Add = 0xCE, kI64x2Sub = 0xD1, kI64x2Mul = 0xD5,
    kI64x2Eq = 0xD6, kI64x2Ne = 0xD7, kI64x2LtS = 0xD8, kI64x2GtS = 0xD9, kI64x2LeS = 0xDA, kI64x2GeS = 0xDB,
    kF32x4Abs = 0xE0, kF32x4Neg = 0xE1, kF32x4Sqrt = 0xE3, kF32x4Add = 0xE4, kF32x4Sub = 0xE5, kF32x4Mul = 0xE6,
    kF32x4Div = 0xE7, kF32x4Pmin = 0xEA, kF32x4Pmax = 0xEB,
    kF64x2Abs = 0xEC, kF64x2Neg = 0xED, kF64x2Sqrt = 0xEF, kF64x2Add = 0xF0, kF64x2Sub = 0xF1, kF64x2Mul = 0xF2,
    kF64x2Div = 0xF3, kF64x2Pmin = 0xF6, kF64x2Pmax = 0xF7,
    kI32x4TruncSatF32x4S = 0xF8, kF32x4ConvertI32x4S = 0xFA, kF32x4ConvertI32x4U = 0xFB
};
// After 0xFC: the saturating truncation of f64 to i64 (signed), used lane by lane.
const unsigned char kI64TruncSatF64S = 6;
// Scalar f64 from an unsigned i64 (5.4.5).
const unsigned char kF64ConvertI64U = 0xBA;

// 5.2.2: unsigned and signed LEB128.
inline void uleb(std::vector<unsigned char>& out, std::uint64_t v) {
    do {
        unsigned char b = static_cast<unsigned char>(v & 0x7F);
        v >>= 7;
        if (v != 0) b |= 0x80;
        out.push_back(b);
    } while (v != 0);
}
inline void sleb(std::vector<unsigned char>& out, std::int64_t v) {
    bool more = true;
    while (more) {
        unsigned char b = static_cast<unsigned char>(v & 0x7F);
        v >>= 7;  // arithmetic: the sign stays (C++20 defines it; every compiler we use does it)
        if ((v == 0 && !(b & 0x40)) || (v == -1 && (b & 0x40))) more = false;
        else b |= 0x80;
        out.push_back(b);
    }
}
// 5.2.4: a name is its UTF-8 bytes after their count.
inline void name(std::vector<unsigned char>& out, const std::string& s) {
    uleb(out, s.size());
    out.insert(out.end(), s.begin(), s.end());
}

// The module's first 8 bytes (5.5.16): "\0asm" and version 1.
const unsigned char kMagic[8] = {0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00};

}  // namespace wasm
}  // namespace okaycodegen
