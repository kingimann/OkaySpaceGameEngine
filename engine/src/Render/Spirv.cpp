// SPIR-V module builder, structural checker and disassembler (see Spirv.hpp). Written by us from the SPIR-V
// specification (physical and logical layout, validation rules, binary form, instruction descriptions) and the
// GLSL.std.450 extended instruction set specification; the Vulkan specification's shader interface rules where marked.
#include "okay/Render/Spirv.hpp"

#include <cstdio>
#include <cstring>
#include <set>

namespace okay {
namespace spirv {

namespace {

// ---- The instruction table ----------------------------------------------------------------------------------------
// Operand formats, one letter per operand after the result type and result id:
//   i  an <id>                        f  an <id> that may be defined later (forward reference allowed)
//   l  one literal word               s  a literal string (nul-terminated, padded to words)
//   I  any number of <id>s (rest)     F  any number of forward <id>s (rest)
//   L  any number of literal words (rest)
struct OpInfo {
    std::uint16_t op;
    const char* name;
    bool hasType, hasResult;
    const char* fmt;
};
const OpInfo kOps[] = {
    {OpNop, "OpNop", false, false, ""},
    {OpUndef, "OpUndef", true, true, ""},
    {OpName, "OpName", false, false, "fs"},
    {OpMemberName, "OpMemberName", false, false, "fls"},
    {OpExtInstImport, "OpExtInstImport", false, true, "s"},
    {OpExtInst, "OpExtInst", true, true, "ilI"},
    {OpMemoryModel, "OpMemoryModel", false, false, "ll"},
    {OpEntryPoint, "OpEntryPoint", false, false, "lfsF"},
    {OpExecutionMode, "OpExecutionMode", false, false, "flL"},
    {OpCapability, "OpCapability", false, false, "l"},
    {OpTypeVoid, "OpTypeVoid", false, true, ""},
    {OpTypeBool, "OpTypeBool", false, true, ""},
    {OpTypeInt, "OpTypeInt", false, true, "ll"},
    {OpTypeFloat, "OpTypeFloat", false, true, "l"},
    {OpTypeVector, "OpTypeVector", false, true, "il"},
    {OpTypeMatrix, "OpTypeMatrix", false, true, "il"},
    {OpTypeImage, "OpTypeImage", false, true, "illlllL"},
    {OpTypeSampler, "OpTypeSampler", false, true, ""},
    {OpTypeSampledImage, "OpTypeSampledImage", false, true, "i"},
    {OpTypeArray, "OpTypeArray", false, true, "ii"},
    {OpTypeRuntimeArray, "OpTypeRuntimeArray", false, true, "i"},
    {OpTypeStruct, "OpTypeStruct", false, true, "I"},
    {OpTypePointer, "OpTypePointer", false, true, "li"},
    {OpTypeFunction, "OpTypeFunction", false, true, "iI"},
    {OpConstantTrue, "OpConstantTrue", true, true, ""},
    {OpConstantFalse, "OpConstantFalse", true, true, ""},
    {OpConstant, "OpConstant", true, true, "L"},
    {OpConstantComposite, "OpConstantComposite", true, true, "I"},
    {OpFunction, "OpFunction", true, true, "li"},
    {OpFunctionParameter, "OpFunctionParameter", true, true, ""},
    {OpFunctionEnd, "OpFunctionEnd", false, false, ""},
    {OpFunctionCall, "OpFunctionCall", true, true, "fI"},
    {OpVariable, "OpVariable", true, true, "lI"},
    {OpLoad, "OpLoad", true, true, "iL"},
    {OpStore, "OpStore", false, false, "iiL"},
    {OpAccessChain, "OpAccessChain", true, true, "iI"},
    {OpDecorate, "OpDecorate", false, false, "flL"},
    {OpMemberDecorate, "OpMemberDecorate", false, false, "fllL"},
    {OpVectorShuffle, "OpVectorShuffle", true, true, "iiL"},
    {OpCompositeConstruct, "OpCompositeConstruct", true, true, "I"},
    {OpCompositeExtract, "OpCompositeExtract", true, true, "iL"},
    {OpCompositeInsert, "OpCompositeInsert", true, true, "iiL"},
    {OpSampledImage, "OpSampledImage", true, true, "ii"},
    {OpImageSampleImplicitLod, "OpImageSampleImplicitLod", true, true, "iiO"},
    {OpImageSampleExplicitLod, "OpImageSampleExplicitLod", true, true, "iilI"},
    {OpImageSampleDrefExplicitLod, "OpImageSampleDrefExplicitLod", true, true, "iiilI"},
    {OpConvertFToU, "OpConvertFToU", true, true, "i"},
    {OpConvertFToS, "OpConvertFToS", true, true, "i"},
    {OpConvertSToF, "OpConvertSToF", true, true, "i"},
    {OpConvertUToF, "OpConvertUToF", true, true, "i"},
    {OpBitcast, "OpBitcast", true, true, "i"},
    {OpAtomicIAdd, "OpAtomicIAdd", true, true, "iiii"},
    {OpFNegate, "OpFNegate", true, true, "i"},
    {OpIAdd, "OpIAdd", true, true, "ii"},
    {OpIMul, "OpIMul", true, true, "ii"},
    {OpFAdd, "OpFAdd", true, true, "ii"},
    {OpFSub, "OpFSub", true, true, "ii"},
    {OpFMul, "OpFMul", true, true, "ii"},
    {OpFDiv, "OpFDiv", true, true, "ii"},
    {OpVectorTimesScalar, "OpVectorTimesScalar", true, true, "ii"},
    {OpMatrixTimesVector, "OpMatrixTimesVector", true, true, "ii"},
    {OpMatrixTimesMatrix, "OpMatrixTimesMatrix", true, true, "ii"},
    {OpDot, "OpDot", true, true, "ii"},
    {OpLogicalEqual, "OpLogicalEqual", true, true, "ii"},
    {OpLogicalNotEqual, "OpLogicalNotEqual", true, true, "ii"},
    {OpLogicalOr, "OpLogicalOr", true, true, "ii"},
    {OpLogicalAnd, "OpLogicalAnd", true, true, "ii"},
    {OpLogicalNot, "OpLogicalNot", true, true, "i"},
    {OpSelect, "OpSelect", true, true, "iii"},
    {OpSLessThan, "OpSLessThan", true, true, "ii"},
    {OpFOrdEqual, "OpFOrdEqual", true, true, "ii"},
    {OpFUnordNotEqual, "OpFUnordNotEqual", true, true, "ii"},
    {OpFOrdLessThan, "OpFOrdLessThan", true, true, "ii"},
    {OpFOrdGreaterThan, "OpFOrdGreaterThan", true, true, "ii"},
    {OpFOrdLessThanEqual, "OpFOrdLessThanEqual", true, true, "ii"},
    {OpFOrdGreaterThanEqual, "OpFOrdGreaterThanEqual", true, true, "ii"},
    {OpLoopMerge, "OpLoopMerge", false, false, "ffL"},
    {OpSelectionMerge, "OpSelectionMerge", false, false, "fl"},
    {OpLabel, "OpLabel", false, true, ""},
    {OpBranch, "OpBranch", false, false, "f"},
    {OpBranchConditional, "OpBranchConditional", false, false, "iffL"},
    {OpKill, "OpKill", false, false, ""},
    {OpReturn, "OpReturn", false, false, ""},
    {OpReturnValue, "OpReturnValue", false, false, "i"},
    {OpUnreachable, "OpUnreachable", false, false, ""},
};
const OpInfo* FindOp(std::uint32_t op) {
    for (const OpInfo& o : kOps) if (o.op == op) return &o;
    return nullptr;
}

bool IsTerminator(std::uint32_t op) {
    return op == OpBranch || op == OpBranchConditional || op == OpKill || op == OpReturn || op == OpReturnValue || op == OpUnreachable;
}
bool IsTypeOp(std::uint32_t op) { return op >= OpTypeVoid && op <= OpTypeFunction; }
bool IsConstOp(std::uint32_t op) { return op >= OpConstantTrue && op <= OpConstantComposite; }

// The GLSL.std.450 instructions this code knows: their operand counts.
int GlslArgs(std::uint32_t inst) {
    switch (inst) {
        case GlslFAbs: case GlslFSign: case GlslFloor: case GlslCeil: case GlslFract: case GlslRadians: case GlslDegrees:
        case GlslSin: case GlslCos: case GlslTan: case GlslAsin: case GlslAcos: case GlslAtan: case GlslExp: case GlslLog:
        case GlslExp2: case GlslLog2: case GlslSqrt: case GlslLength: case GlslNormalize: return 1;
        case GlslAtan2: case GlslPow: case GlslFMin: case GlslFMax: case GlslStep: case GlslDistance: case GlslCross: case GlslReflect: return 2;
        case GlslFClamp: case GlslFMix: case GlslSmoothStep: case GlslSClamp: return 3;
        default: return -1;
    }
}

} // namespace

const char* OpcodeName(std::uint32_t op) {
    const OpInfo* o = FindOp(op);
    return o ? o->name : "";
}

// =====================================================================================================================
// Builder
// =====================================================================================================================

Module::Module(ExecModel stage) : m_stage(stage) {}

void Module::Put(std::vector<std::uint32_t>& sec, Op op, const std::vector<std::uint32_t>& operands) {
    sec.push_back((std::uint32_t)((operands.size() + 1) << 16) | (std::uint32_t)op);
    sec.insert(sec.end(), operands.begin(), operands.end());
}

void Module::PutString(std::vector<std::uint32_t>& words, const std::string& s) {
    // Bytes in order, the first in the lowest-order byte of a word, a nul at the end, padded with nuls to a word.
    const std::size_t n = s.size() / 4 + 1;
    for (std::size_t w = 0; w < n; ++w) {
        std::uint32_t v = 0;
        for (std::size_t b = 0; b < 4; ++b) {
            const std::size_t i = w * 4 + b;
            if (i < s.size()) v |= (std::uint32_t)(unsigned char)s[i] << (8 * b);
        }
        words.push_back(v);
    }
}

Id Module::Type(const std::vector<std::uint32_t>& key, Op op, const std::vector<std::uint32_t>& operands) {
    auto it = m_types.find(key);
    if (it != m_types.end()) return it->second;
    const Id id = NewId();
    std::vector<std::uint32_t> w{id};
    w.insert(w.end(), operands.begin(), operands.end());
    Put(m_globals, op, w);
    m_types[key] = id;
    TypeInfo ti; ti.op = op;
    if (op == OpTypeVector || op == OpTypeMatrix) { ti.comp = operands[0]; ti.count = operands[1]; }
    At(m_typeInfo, id) = ti;
    return id;
}

Id Module::TVoid() { return m_tVoid ? m_tVoid : (m_tVoid = Type({OpTypeVoid}, OpTypeVoid, {})); }
Id Module::TBool() { return m_tBool ? m_tBool : (m_tBool = Type({OpTypeBool}, OpTypeBool, {})); }
Id Module::TFloat() { return m_tFloat ? m_tFloat : (m_tFloat = Type({OpTypeFloat, 32}, OpTypeFloat, {32})); }
Id Module::TInt() { return m_tInt ? m_tInt : (m_tInt = Type({OpTypeInt, 32, 1}, OpTypeInt, {32, 1})); }
Id Module::TUInt() { return m_tUInt ? m_tUInt : (m_tUInt = Type({OpTypeInt, 32, 0}, OpTypeInt, {32, 0})); }
Id Module::TUVec(int n) {
    const Id u = TUInt();
    if (n <= 1) return u;
    if (n > 4) n = 4;
    if (!m_tUVec[n]) m_tUVec[n] = Type({OpTypeVector, u, (std::uint32_t)n}, OpTypeVector, {u, (std::uint32_t)n});
    return m_tUVec[n];
}
Id Module::TVec(int n) {
    const Id f = TFloat();
    if (n <= 1) return f;
    if (n > 4) n = 4;
    if (!m_tVec[n]) m_tVec[n] = Type({OpTypeVector, f, (std::uint32_t)n}, OpTypeVector, {f, (std::uint32_t)n});
    return m_tVec[n];
}
Id Module::TBVec(int n) {
    const Id b = TBool();
    if (n <= 1) return b;
    if (n > 4) n = 4;
    if (!m_tBVec[n]) m_tBVec[n] = Type({OpTypeVector, b, (std::uint32_t)n}, OpTypeVector, {b, (std::uint32_t)n});
    return m_tBVec[n];
}
Id Module::TMat4() {
    const Id c = TVec(4);
    return Type({OpTypeMatrix, c, 4}, OpTypeMatrix, {c, 4});
}
Id Module::TPtr(StorageClass sc, Id pointee) {
    const Id id = Type({OpTypePointer, sc, pointee}, OpTypePointer, {sc, pointee});
    At(m_pointee, id) = pointee;
    return id;
}
Id Module::TFn(Id ret) { return Type({OpTypeFunction, ret}, OpTypeFunction, {ret}); }
Id Module::TSampledImage2D() {
    // Sampled type float, Dim 2D (1), not depth (0), not arrayed, not multisampled, sampled (1), format Unknown (0).
    const Id f = TFloat();
    const Id img = Type({OpTypeImage, f, 1, 0, 0, 0, 1, 0}, OpTypeImage, {f, 1, 0, 0, 0, 1, 0});
    return Type({OpTypeSampledImage, img}, OpTypeSampledImage, {img});
}
Id Module::TImage2D(bool depth, bool cube) {
    // Dim (SPIR-V section 3.8): 2D = 1, Cube = 3. A cube image is sampled with a 3-component direction.
    const Id f = TFloat();
    const std::uint32_t d = depth ? 1u : 0u, dim = cube ? 3u : 1u;
    return Type({OpTypeImage, f, dim, d, 0, 0, 1, 0}, OpTypeImage, {f, dim, d, 0, 0, 1, 0});
}
Id Module::TSampler() { return Type({OpTypeSampler}, OpTypeSampler, {}); }
Id Module::TArray(Id elem, std::uint32_t n, std::uint32_t stride) {
    const std::vector<std::uint32_t> key{elem, n, stride};
    auto it = m_arrays.find(key);
    if (it != m_arrays.end()) return it->second;
    const Id len = CInt((std::int32_t)n);   // the length: an integer constant (section 3.32.6, OpTypeArray)
    const Id id = NewId();
    Put(m_globals, OpTypeArray, {id, elem, len});
    TypeInfo ti; ti.op = OpTypeArray; ti.comp = elem; ti.count = n;
    At(m_typeInfo, id) = ti;
    Decorate(id, DecArrayStride, {stride});
    m_arrays[key] = id;
    return id;
}
Id Module::TStruct(const std::vector<Id>& members) {
    const Id id = NewId();
    std::vector<std::uint32_t> w{id};
    w.insert(w.end(), members.begin(), members.end());
    Put(m_globals, OpTypeStruct, w);
    TypeInfo ti; ti.op = OpTypeStruct; ti.count = (std::uint32_t)members.size();
    At(m_typeInfo, id) = ti;
    m_structMembers[id] = members;
    return id;
}

int Module::Width(Id type) const {
    if (type >= m_typeInfo.size()) return 0;
    const TypeInfo& t = m_typeInfo[type];
    if (t.op == OpTypeFloat || t.op == OpTypeBool || t.op == OpTypeInt) return 1;
    if (t.op == OpTypeVector) return (int)t.count;
    return 0;
}
bool Module::IsBoolType(Id type) const {
    if (type >= m_typeInfo.size()) return false;
    const TypeInfo& t = m_typeInfo[type];
    if (t.op == OpTypeBool) return true;
    return t.op == OpTypeVector && t.comp < m_typeInfo.size() && m_typeInfo[t.comp].op == OpTypeBool;
}
Id Module::TypeOf(Id value) const { return value < m_valueType.size() ? m_valueType[value] : 0; }
Id Module::PointeeOf(Id ptrType) const { return ptrType < m_pointee.size() ? m_pointee[ptrType] : 0; }

Id Module::Constant(const std::vector<std::uint32_t>& key, Op op, Id type, const std::vector<std::uint32_t>& operands) {
    auto it = m_consts.find(key);
    if (it != m_consts.end()) return it->second;
    const Id id = NewId();
    std::vector<std::uint32_t> w{type, id};
    w.insert(w.end(), operands.begin(), operands.end());
    Put(m_globals, op, w);
    m_consts[key] = id;
    At(m_valueType, id) = type;
    return id;
}
Id Module::CFloat(float v) {
    std::uint32_t bits; std::memcpy(&bits, &v, 4);
    auto it = m_floatConsts.find(bits);
    if (it != m_floatConsts.end()) return it->second;
    const Id t = TFloat();
    const Id id = Constant({OpConstant, t, bits}, OpConstant, t, {bits});
    m_floatConsts[bits] = id;
    return id;
}
Id Module::CInt(std::int32_t v) {
    const Id t = TInt();
    return Constant({OpConstant, t, (std::uint32_t)v}, OpConstant, t, {(std::uint32_t)v});
}
Id Module::CUInt(std::uint32_t v) {
    const Id t = TUInt();
    return Constant({OpConstant, t, v}, OpConstant, t, {v});
}
Id Module::CBool(bool v) {
    const Id t = TBool();
    return Constant({v ? (std::uint32_t)OpConstantTrue : (std::uint32_t)OpConstantFalse, t}, v ? OpConstantTrue : OpConstantFalse, t, {});
}
Id Module::CVec(const std::vector<float>& v) {
    if (v.size() <= 1) return CFloat(v.empty() ? 0.0f : v[0]);
    std::vector<std::uint32_t> parts;
    for (float f : v) parts.push_back(CFloat(f));
    const Id t = TVec((int)v.size());
    std::vector<std::uint32_t> key{OpConstantComposite, t};
    key.insert(key.end(), parts.begin(), parts.end());
    return Constant(key, OpConstantComposite, t, parts);
}

Id Module::GlobalVar(StorageClass sc, Id pointee, const char* name) {
    const Id ptr = TPtr(sc, pointee);
    const Id id = NewId();
    Put(m_globals, OpVariable, {ptr, id, (std::uint32_t)sc});
    At(m_valueType, id) = ptr;
    if (sc == spirv::Input || sc == spirv::Output) m_interface.push_back(id);
    if (name && *name) Name(id, name);
    return id;
}
void Module::Name(Id id, const std::string& name) {
    std::vector<std::uint32_t> w{id};
    PutString(w, name);
    Put(m_debug, OpName, w);
}
void Module::MemberName(Id st, std::uint32_t member, const std::string& name) {
    std::vector<std::uint32_t> w{st, member};
    PutString(w, name);
    Put(m_debug, OpMemberName, w);
}
void Module::Decorate(Id id, Decoration d, std::vector<std::uint32_t> lits) {
    std::vector<std::uint32_t> w{id, (std::uint32_t)d};
    w.insert(w.end(), lits.begin(), lits.end());
    Put(m_annot, OpDecorate, w);
}
void Module::MemberDecorate(Id st, std::uint32_t member, Decoration d, std::vector<std::uint32_t> lits) {
    std::vector<std::uint32_t> w{st, member, (std::uint32_t)d};
    w.insert(w.end(), lits.begin(), lits.end());
    Put(m_annot, OpMemberDecorate, w);
}
Id Module::BlockMemberType(MemberType t) {
    switch (t) {
        case MemberType::Float: return TFloat();
        case MemberType::Vec2: return TVec(2);
        case MemberType::Vec3: return TVec(3);
        case MemberType::Vec4: return TVec(4);
        case MemberType::Mat4: return TMat4();
        case MemberType::Int: return TInt();
    }
    return TFloat();
}
Id Module::UniformBlock(const std::vector<BlockMember>& members, std::uint32_t set, std::uint32_t binding, const char* name) {
    std::vector<Id> types;
    for (const BlockMember& m : members) {
        const Id t = BlockMemberType(m.type);
        types.push_back(m.count > 0 ? TArray(t, m.count, m.type == MemberType::Mat4 ? 64u : 16u) : t);
    }
    const Id st = TStruct(types);
    Decorate(st, DecBlock);
    for (std::size_t i = 0; i < members.size(); ++i) {
        MemberDecorate(st, (std::uint32_t)i, DecOffset, {members[i].offset});
        if (members[i].type == MemberType::Mat4) {
            MemberDecorate(st, (std::uint32_t)i, DecColMajor);
            MemberDecorate(st, (std::uint32_t)i, DecMatrixStride, {16});
        }
        if (!members[i].name.empty()) MemberName(st, (std::uint32_t)i, members[i].name);
    }
    const Id var = GlobalVar(Uniform, st, name);
    Decorate(var, DecDescriptorSet, {set});
    Decorate(var, DecBinding, {binding});
    return var;
}
Id Module::SampledImage(std::uint32_t set, std::uint32_t binding, const char* name) {
    const Id var = GlobalVar(UniformConstant, TSampledImage2D(), name);
    Decorate(var, DecDescriptorSet, {set});
    Decorate(var, DecBinding, {binding});
    return var;
}
Id Module::ImageVar(std::uint32_t set, std::uint32_t binding, const char* name, bool depth, bool cube) {
    const Id var = GlobalVar(UniformConstant, TImage2D(depth, cube), name);
    Decorate(var, DecDescriptorSet, {set});
    Decorate(var, DecBinding, {binding});
    return var;
}
Id Module::SamplerVar(std::uint32_t set, std::uint32_t binding, const char* name) {
    const Id var = GlobalVar(UniformConstant, TSampler(), name);
    Decorate(var, DecDescriptorSet, {set});
    Decorate(var, DecBinding, {binding});
    return var;
}
Id Module::Input(Id type, int location, const char* name) {
    const Id v = GlobalVar(spirv::Input, type, name);
    Decorate(v, DecLocation, {(std::uint32_t)location});
    return v;
}
Id Module::Output(Id type, int location, const char* name) {
    const Id v = GlobalVar(spirv::Output, type, name);
    Decorate(v, DecLocation, {(std::uint32_t)location});
    return v;
}
Id Module::BuiltInVar(StorageClass sc, Id type, BuiltIn b, const char* name) {
    const Id v = GlobalVar(sc, type, name);
    Decorate(v, DecBuiltIn, {(std::uint32_t)b});
    return v;
}

void Module::BeginMain() {
    const Id v = TVoid();
    m_mainType = TFn(v);
    m_main = NewId();
    Name(m_main, "main");
    Put(m_body, OpFunction, {v, m_main, 0, m_mainType});
    const Id l = NewId();
    Put(m_body, OpLabel, {l});
    m_firstBlockAt = m_body.size();
    m_inBlock = true;
}
void Module::EndMain() {
    if (m_inBlock) { Put(m_body, OpReturn, {}); m_inBlock = false; }
    Put(m_body, OpFunctionEnd, {});
    m_body.insert(m_body.begin() + (std::ptrdiff_t)m_firstBlockAt, m_locals.begin(), m_locals.end());
    m_locals.clear();
}
Id Module::LocalVar(Id pointee, const char* name) {
    const Id ptr = TPtr(Function, pointee);
    const Id id = NewId();
    Put(m_locals, OpVariable, {ptr, id, (std::uint32_t)Function});
    At(m_valueType, id) = ptr;
    if (name && *name) Name(id, name);
    return id;
}

Id Module::Emit(Op op, Id rt, const std::vector<std::uint32_t>& operands) {
    if (!m_inBlock) StartBlock(NewLabel());   // code after a terminator: a block of its own (never reached)
    const Id id = NewId();
    m_body.push_back((std::uint32_t)((operands.size() + 3) << 16) | (std::uint32_t)op);
    m_body.push_back(rt);
    m_body.push_back(id);
    m_body.insert(m_body.end(), operands.begin(), operands.end());
    At(m_valueType, id) = rt;
    return id;
}
void Module::EmitVoid(Op op, const std::vector<std::uint32_t>& operands) {
    if (!m_inBlock) StartBlock(NewLabel());
    Put(m_body, op, operands);
}
Id Module::Load(Id ptr) { return Emit(OpLoad, PointeeOf(TypeOf(ptr)), {ptr}); }
void Module::Store(Id ptr, Id value) { EmitVoid(OpStore, {ptr, value}); }
Id Module::Member(Id blockVar, std::uint32_t member) {
    const Id st = PointeeOf(TypeOf(blockVar));
    const Id mt = m_structMembers[st].at(member);
    const Id ac = Emit(OpAccessChain, TPtr(Uniform, mt), {blockVar, CInt((std::int32_t)member)});
    return Load(ac);
}
Id Module::MemberElement(Id blockVar, std::uint32_t member, Id index) {
    const Id st = PointeeOf(TypeOf(blockVar));
    const Id at = m_structMembers[st].at(member);
    const Id et = at < m_typeInfo.size() ? m_typeInfo[at].comp : 0;
    const Id ac = Emit(OpAccessChain, TPtr(Uniform, et), {blockVar, CInt((std::int32_t)member), index});
    return Load(ac);
}
Id Module::Ext(Glsl inst, Id rt, const std::vector<Id>& args) {
    if (!m_glsl) m_glsl = NewId();
    std::vector<std::uint32_t> w{m_glsl, (std::uint32_t)inst};
    w.insert(w.end(), args.begin(), args.end());
    return Emit(OpExtInst, rt, w);
}
Id Module::Extract(Id c, std::uint32_t index) {
    const Id t = TypeOf(c);
    const TypeInfo ti = t < m_typeInfo.size() ? m_typeInfo[t] : TypeInfo{};
    Id rt = ti.comp;
    if (ti.op == OpTypeStruct) rt = m_structMembers[t].at(index);
    return Emit(OpCompositeExtract, rt, {c, index});
}
Id Module::Shuffle(Id a, Id b, const std::vector<std::uint32_t>& comps) {
    if (comps.size() == 1) {   // one component: an extract from whichever vector holds it
        const std::uint32_t na = (std::uint32_t)Width(TypeOf(a));
        return comps[0] < na ? Extract(a, comps[0]) : Extract(b, comps[0] - na);
    }
    std::vector<std::uint32_t> w{a, b};
    w.insert(w.end(), comps.begin(), comps.end());
    return Emit(OpVectorShuffle, TVec((int)comps.size()), w);
}
Id Module::Construct(Id type, const std::vector<Id>& parts) {
    if (parts.size() == 1 && TypeOf(parts[0]) == type) return parts[0];
    return Emit(OpCompositeConstruct, type, std::vector<std::uint32_t>(parts.begin(), parts.end()));
}
Id Module::Splat(Id s, int n) {
    if (n <= 1) return s;
    const Id t = IsBoolType(TypeOf(s)) ? TBVec(n) : TVec(n);
    return Construct(t, std::vector<Id>((std::size_t)n, s));
}
Id Module::Bin(Op op, Id a, Id b) { return Emit(op, TypeOf(a), {a, b}); }
Id Module::Cmp(Op op, Id a, Id b) { return Emit(op, TBVec(Width(TypeOf(a))), {a, b}); }
Id Module::Not(Id a) { return Emit(OpLogicalNot, TypeOf(a), {a}); }
Id Module::Neg(Id a) { return Emit(OpFNegate, TypeOf(a), {a}); }
Id Module::Select(Id cond, Id a, Id b) {
    const Id rt = TypeOf(a);
    const int w = Width(rt);
    if (w > 1 && Width(TypeOf(cond)) != w) cond = Splat(cond, w);
    return Emit(OpSelect, rt, {cond, a, b});
}
Id Module::Sample(Id var, Id uv) {
    const Id si = Load(var);
    return Emit(OpImageSampleImplicitLod, TVec(4), {si, uv});
}
Id Module::MatTimesVec(Id m, Id v) { return Emit(OpMatrixTimesVector, TVec(4), {m, v}); }
Id Module::MatTimesMat(Id a, Id b) { return Emit(OpMatrixTimesMatrix, TMat4(), {a, b}); }
Id Module::SampleSeparate(Id imageVar, Id samplerVar, Id uv, Id lod, Id bias) {
    const Id img = Load(imageVar), smp = Load(samplerVar);
    const Id it = TypeOf(img);   // a 2D or a cube image (ImageVar)
    const Id si = Emit(OpSampledImage, Type({OpTypeSampledImage, it}, OpTypeSampledImage, {it}), {img, smp});
    if (!lod && bias) return Emit(OpImageSampleImplicitLod, TVec(4), {si, uv, 0x1u /* Image Operands: Bias */, bias});
    if (!lod) return Emit(OpImageSampleImplicitLod, TVec(4), {si, uv});
    return Emit(OpImageSampleExplicitLod, TVec(4), {si, uv, 0x2u /* Image Operands: Lod */, lod});
}
Id Module::SampleCompare(Id imageVar, Id samplerVar, Id uv, Id dref) {
    const Id img = Load(imageVar), smp = Load(samplerVar);
    const Id it = TImage2D(true);
    const Id si = Emit(OpSampledImage, Type({OpTypeSampledImage, it}, OpTypeSampledImage, {it}), {img, smp});
    return Emit(OpImageSampleDrefExplicitLod, TFloat(), {si, uv, dref, 0x2u /* Image Operands: Lod */, CFloat(0.0f)});
}
Id Module::FloatToInt(Id f) { return Emit(OpConvertFToS, TInt(), {f}); }

Id Module::StorageBuffer(std::uint32_t set, std::uint32_t binding, Id elem, bool readOnly, bool writeOnly, const char* name) {
    const Id arr = Type({OpTypeRuntimeArray, elem}, OpTypeRuntimeArray, {elem});
    if (!m_strideDone[arr]) { Decorate(arr, DecArrayStride, {16}); m_strideDone[arr] = true; }
    const Id st = TStruct({arr});
    Decorate(st, DecBufferBlock);
    MemberDecorate(st, 0, DecOffset, {0});
    if (readOnly) MemberDecorate(st, 0, DecNonWritable);
    if (writeOnly) MemberDecorate(st, 0, DecNonReadable);
    const Id var = GlobalVar(Uniform, st, name);
    Decorate(var, DecDescriptorSet, {set});
    Decorate(var, DecBinding, {binding});
    m_bufferElem[var] = elem;
    return var;
}
Id Module::BufferComponent(Id bufferVar, Id index, std::uint32_t comp) {
    const Id comps = m_bufferElem[bufferVar];
    const Id scalar = m_typeInfo[comps].comp;
    return Emit(OpAccessChain, TPtr(Uniform, scalar), {bufferVar, CInt(0), index, CInt((std::int32_t)comp)});
}
Id Module::AtomicAddOne(Id ptr) {
    // Scope Device (1), memory semantics None (0: relaxed), as constants (section 3.27 / 3.25).
    return Emit(OpAtomicIAdd, TUInt(), {ptr, CUInt(1), CUInt(0), CUInt(1)});
}
Id Module::BufferElement(Id bufferVar, Id index) {
    const Id elem = m_bufferElem[bufferVar];
    return Emit(OpAccessChain, TPtr(Uniform, elem), {bufferVar, CInt(0), index});
}

void Module::StartBlock(Id label) {
    if (m_inBlock) Put(m_body, OpBranch, {label});
    Put(m_body, OpLabel, {label});
    m_inBlock = true;
}
void Module::Branch(Id t) { if (!m_inBlock) return; Put(m_body, OpBranch, {t}); m_inBlock = false; }
void Module::BranchIf(Id c, Id a, Id b) { if (!m_inBlock) return; Put(m_body, OpBranchConditional, {c, a, b}); m_inBlock = false; }
void Module::SelectionMerge(Id merge) { EmitVoid(OpSelectionMerge, {merge, 0}); }
void Module::LoopMerge(Id merge, Id cont) { EmitVoid(OpLoopMerge, {merge, cont, 0}); }
void Module::Kill() { if (!m_inBlock) return; Put(m_body, OpKill, {}); m_inBlock = false; }

std::vector<std::uint32_t> Module::Finish() {
    std::vector<std::uint32_t> w = {kMagic, kVersion10, 0u, 0u, 0u};
    Put(w, OpCapability, {CapShader});
    if (m_glsl) {
        std::vector<std::uint32_t> imp{m_glsl};
        PutString(imp, "GLSL.std.450");
        Put(w, OpExtInstImport, imp);
    }
    Put(w, OpMemoryModel, {0u, 1u});   // Logical, GLSL450
    std::vector<std::uint32_t> ep{(std::uint32_t)m_stage, m_main};
    PutString(ep, "main");
    ep.insert(ep.end(), m_interface.begin(), m_interface.end());
    Put(w, OpEntryPoint, ep);
    if (m_stage == ExecModel::Fragment) Put(w, OpExecutionMode, {m_main, ModeOriginUpperLeft});
    if (m_stage == ExecModel::GLCompute) Put(w, OpExecutionMode, {m_main, ModeLocalSize, m_localSize[0], m_localSize[1], m_localSize[2]});
    w.insert(w.end(), m_debug.begin(), m_debug.end());
    w.insert(w.end(), m_annot.begin(), m_annot.end());
    w.insert(w.end(), m_globals.begin(), m_globals.end());
    w.insert(w.end(), m_body.begin(), m_body.end());
    w[3] = m_bound;
    return w;
}

// =====================================================================================================================
// Checker
// =====================================================================================================================

namespace {

struct Ins {
    std::uint32_t op = 0;
    std::size_t at = 0;            // word index in the module
    std::uint32_t type = 0, result = 0;
    std::vector<std::uint32_t> ids, fwd, lits;   // operands by kind
    std::vector<std::uint32_t> raw;               // every operand word after type / result
    std::string str;                              // the string operand
};

struct Def {
    std::size_t ins = 0;     // defining instruction
    int fn = -1;             // function index (-1: module level)
};

class Checker {
public:
    Checker(const std::vector<std::uint32_t>& w, ModuleInfo* info) : W(w), info_(info) {}

    std::string Run() {
        if (W.size() < 5) return "the module is shorter than its 5-word header";
        if (W[0] != kMagic) return "bad magic number (not a SPIR-V module, or the other byte order)";
        const std::uint32_t ver = W[1];
        if ((ver & 0xFF0000FFu) != 0 || ((ver >> 16) & 0xFF) != 1 || ((ver >> 8) & 0xFF) > 6) return "unknown version word";
        bound_ = W[3];
        if (bound_ == 0) return "the bound is 0";
        if (W[4] != 0) return "the schema word is not 0";
        if (info_) { info_->version = ver; info_->bound = bound_; }
        if (!Parse()) return err_;
        if (!Layout()) return err_;
        if (!Ids()) return err_;
        if (!Types()) return err_;
        if (!Functions()) return err_;
        if (!Decorations()) return err_;
        if (!EntryPoints()) return err_;
        if (info_) info_->instructions = (std::uint32_t)ins_.size();
        return std::string();
    }

private:
    const std::vector<std::uint32_t>& W;
    std::map<std::uint32_t, std::uint32_t> arrayStride_;   // array type -> its ArrayStride (Decorations)
    ModuleInfo* info_;
    std::uint32_t bound_ = 0;
    std::vector<Ins> ins_;
    std::vector<int> fnOf_;                 // per instruction: the function it is in (-1: none)
    std::vector<Def> defs_;                 // by id (ins == SIZE_MAX: not defined)
    std::string err_;

    bool Fail(std::size_t i, const std::string& m) {
        char b[64];
        std::snprintf(b, sizeof b, "instruction %zu (%s): ", i, i < ins_.size() ? OpcodeName(ins_[i].op) : "?");
        err_ = b + m;
        return false;
    }
    const Ins* DefIns(std::uint32_t id) const {
        if (id == 0 || id >= bound_ || defs_[id].ins == SIZE_MAX) return nullptr;
        return &ins_[defs_[id].ins];
    }
    std::uint32_t DefOp(std::uint32_t id) const { const Ins* d = DefIns(id); return d ? d->op : 0; }
    std::uint32_t TypeOfValue(std::uint32_t id) const { const Ins* d = DefIns(id); return d ? d->type : 0; }

    // ---- parsing ----
    bool Parse() {
        std::size_t at = 5;
        while (at < W.size()) {
            const std::uint32_t wc = W[at] >> 16, op = W[at] & 0xFFFFu;
            Ins in; in.op = op; in.at = at;
            const std::size_t idx = ins_.size();
            ins_.push_back(in);
            if (wc == 0) return Fail(idx, "word count 0");
            if (at + wc > W.size()) return Fail(idx, "runs past the end of the module");
            const OpInfo* oi = FindOp(op);
            if (!oi) { char b[64]; std::snprintf(b, sizeof b, "opcode %u is not one our checker knows", op); return Fail(idx, b); }
            std::size_t p = at + 1;
            const std::size_t end = at + wc;
            Ins& I = ins_.back();
            if (oi->hasType) { if (p >= end) return Fail(idx, "missing result type"); I.type = W[p++]; }
            if (oi->hasResult) { if (p >= end) return Fail(idx, "missing result id"); I.result = W[p++]; }
            I.raw.assign(W.begin() + (std::ptrdiff_t)p, W.begin() + (std::ptrdiff_t)end);
            for (const char* f = oi->fmt; *f; ++f) {
                switch (*f) {
                    case 'i': if (p >= end) return Fail(idx, "too few operands"); I.ids.push_back(W[p++]); break;
                    case 'f': if (p >= end) return Fail(idx, "too few operands"); I.fwd.push_back(W[p++]); break;
                    case 'l': if (p >= end) return Fail(idx, "too few operands"); I.lits.push_back(W[p++]); break;
                    case 's': {
                        bool term = false;
                        while (p < end && !term) {
                            const std::uint32_t v = W[p++];
                            for (int b = 0; b < 4; ++b) {
                                const char c = (char)((v >> (8 * b)) & 0xFF);
                                if (term) { if (c != 0) return Fail(idx, "string padding is not zero"); continue; }
                                if (c == 0) term = true; else I.str += c;
                            }
                        }
                        if (!term) return Fail(idx, "string without its terminating nul");
                        break;
                    }
                    case 'O': if (p < end) { I.lits.push_back(W[p++]); while (p < end) I.ids.push_back(W[p++]); } break;   // optional image operands
                    case 'I': while (p < end) I.ids.push_back(W[p++]); break;
                    case 'F': while (p < end) I.fwd.push_back(W[p++]); break;
                    case 'L': while (p < end) I.lits.push_back(W[p++]); break;
                    default: break;
                }
            }
            if (p != end) return Fail(idx, "too many operands");
            at = end;
        }
        return true;
    }

    // ---- logical layout (section 2.4) ----
    static int Section(std::uint32_t op, bool inFunction) {
        switch (op) {
            case OpCapability: return 0;
            case OpExtInstImport: return 2;
            case OpMemoryModel: return 3;
            case OpEntryPoint: return 4;
            case OpExecutionMode: return 5;
            case OpName: case OpMemberName: return 6;
            case OpDecorate: case OpMemberDecorate: return 7;
            default: break;
        }
        if (IsTypeOp(op) || IsConstOp(op) || ((op == OpVariable || op == OpUndef) && !inFunction)) return 8;
        return 9;
    }
    bool Layout() {
        int sec = 0, memModels = 0, fn = -1, fns = 0;
        bool inFn = false;
        fnOf_.assign(ins_.size(), -1);
        for (std::size_t i = 0; i < ins_.size(); ++i) {
            const std::uint32_t op = ins_[i].op;
            if (op == OpFunction) { if (inFn) return Fail(i, "a function inside a function"); inFn = true; fn = fns++; }
            const int s = Section(op, inFn);
            if (s < sec) return Fail(i, "out of the logical layout order (section 2.4)");
            sec = s;
            if (s == 9 && !inFn) return Fail(i, "outside a function");
            if (inFn && s != 9) return Fail(i, "not allowed inside a function");
            if (op == OpMemoryModel) {
                ++memModels;
                if (ins_[i].lits[0] != 0 || ins_[i].lits[1] != 1) return Fail(i, "not Logical / GLSL450");
            }
            if (op == OpCapability) {
                const std::uint32_t c = ins_[i].lits[0];
                if (c != CapShader && c != CapMatrix) return Fail(i, "a capability our checker does not know");
            }
            if (op == OpExtInstImport && ins_[i].str != "GLSL.std.450") return Fail(i, "only GLSL.std.450 is known");
            fnOf_[i] = inFn ? fn : -1;
            if (op == OpFunctionEnd) { if (!inFn) return Fail(i, "OpFunctionEnd without OpFunction"); inFn = false; }
        }
        if (inFn) return Fail(ins_.size() - 1, "the last function has no OpFunctionEnd");
        if (memModels != 1) return Fail(0, "there must be exactly one OpMemoryModel");
        bool shader = false;
        for (const Ins& in : ins_) if (in.op == OpCapability && in.lits[0] == CapShader) shader = true;
        if (!shader) return Fail(0, "the Shader capability is not declared (Vulkan requires it)");
        return true;
    }

    // ---- ids: below the bound, defined once, defined before use ----
    bool Ids() {
        defs_.assign(bound_, Def{SIZE_MAX, -1});
        for (std::size_t i = 0; i < ins_.size(); ++i) {
            const Ins& in = ins_[i];
            if (in.result) {
                if (in.result >= bound_) return Fail(i, "result id " + std::to_string(in.result) + " is not below the bound");
                if (defs_[in.result].ins != SIZE_MAX) return Fail(i, "id " + std::to_string(in.result) + " is defined twice");
            }
            auto use = [&](std::uint32_t id) -> bool {
                if (id == 0 || id >= bound_) return Fail(i, "operand id " + std::to_string(id) + " is 0 or not below the bound");
                const Def& d = defs_[id];
                if (d.ins == SIZE_MAX) return Fail(i, "id " + std::to_string(id) + " is used before it is defined");
                if (d.fn >= 0 && d.fn != fnOf_[i]) return Fail(i, "id " + std::to_string(id) + " belongs to another function");
                return true;
            };
            if (in.type && !use(in.type)) return false;
            for (std::uint32_t id : in.ids) if (!use(id)) return false;
            if (in.result) defs_[in.result] = Def{i, fnOf_[i]};
        }
        // Forward references must be defined somewhere (and be the right kind of thing).
        for (std::size_t i = 0; i < ins_.size(); ++i)
            for (std::uint32_t id : ins_[i].fwd)
                if (id == 0 || id >= bound_ || defs_[id].ins == SIZE_MAX) return Fail(i, "id " + std::to_string(id) + " is never defined");
        // Result types must be types.
        for (std::size_t i = 0; i < ins_.size(); ++i)
            if (ins_[i].type && !IsTypeOp(DefOp(ins_[i].type))) return Fail(i, "the result type is not a type");
        return true;
    }

    // ---- types and the operand types of instructions ----
    struct TInfo { std::uint32_t op = 0; std::uint32_t comp = 0, count = 0; };
    TInfo T(std::uint32_t type) const {
        TInfo t; const Ins* d = DefIns(type);
        if (!d || !IsTypeOp(d->op)) return t;
        t.op = d->op;
        if (d->op == OpTypeVector || d->op == OpTypeMatrix) { t.comp = d->ids[0]; t.count = d->lits[0]; }
        if (d->op == OpTypeArray) { t.comp = d->ids[0]; std::uint32_t n = 0; t.count = IsConstInt(d->ids[1], &n) ? n : 0; }
        if (d->op == OpTypeRuntimeArray) t.comp = d->ids[0];
        return t;
    }
    bool IsFloatScalar(std::uint32_t t) const { return DefOp(t) == OpTypeFloat; }
    bool IsIntScalar(std::uint32_t t) const { return DefOp(t) == OpTypeInt; }
    bool IsBoolScalar(std::uint32_t t) const { return DefOp(t) == OpTypeBool; }
    bool IsFloatish(std::uint32_t t) const { const TInfo x = T(t); return IsFloatScalar(t) || (x.op == OpTypeVector && IsFloatScalar(x.comp)); }
    bool IsIntish(std::uint32_t t) const { const TInfo x = T(t); return IsIntScalar(t) || (x.op == OpTypeVector && IsIntScalar(x.comp)); }
    bool IsUintScalar(std::uint32_t t) const { const Ins* d = DefIns(t); return d && d->op == OpTypeInt && d->lits[1] == 0; }
    bool IsUintish(std::uint32_t t) const { const TInfo x = T(t); return IsUintScalar(t) || (x.op == OpTypeVector && IsUintScalar(x.comp)); }
    bool IsBoolish(std::uint32_t t) const { const TInfo x = T(t); return IsBoolScalar(t) || (x.op == OpTypeVector && IsBoolScalar(x.comp)); }
    std::uint32_t Comps(std::uint32_t t) const { const TInfo x = T(t); return x.op == OpTypeVector ? x.count : 1; }
    std::uint32_t Scalar(std::uint32_t t) const { const TInfo x = T(t); return x.op == OpTypeVector ? x.comp : t; }
    std::uint32_t PtrPointee(std::uint32_t t) const { const Ins* d = DefIns(t); return d && d->op == OpTypePointer ? d->ids[0] : 0; }
    std::uint32_t PtrClass(std::uint32_t t) const { const Ins* d = DefIns(t); return d && d->op == OpTypePointer ? d->lits[0] : ~0u; }
    bool IsConstInt(std::uint32_t id, std::uint32_t* value) const {
        const Ins* d = DefIns(id);
        if (!d || d->op != OpConstant || !IsIntScalar(d->type) || d->lits.size() != 1) return false;
        if (value) *value = d->lits[0];
        return true;
    }
    // The type reached from `t` by composite index `index` (0 when out of range).
    std::uint32_t Member(std::uint32_t t, std::uint32_t index) const {
        const Ins* d = DefIns(t);
        if (!d) return 0;
        if (d->op == OpTypeVector || d->op == OpTypeMatrix) return index < d->lits[0] ? d->ids[0] : 0;
        if (d->op == OpTypeStruct) return index < d->ids.size() ? d->ids[index] : 0;
        if (d->op == OpTypeArray) { std::uint32_t n = 0; return IsConstInt(d->ids[1], &n) && index < n ? d->ids[0] : 0; }
        if (d->op == OpTypeRuntimeArray) return d->ids[0];
        return 0;
    }
    // A decoration on an id / a struct member, read straight from the module (the modules checked here are small).
    bool HasDecoration(std::uint32_t id, std::uint32_t d) const {
        for (const Ins& in : ins_) if (in.op == OpDecorate && in.fwd[0] == id && in.lits[0] == d) return true;
        return false;
    }
    bool HasMemberDecoration(std::uint32_t st, std::uint32_t member, std::uint32_t d) const {
        for (const Ins& in : ins_) if (in.op == OpMemberDecorate && in.fwd[0] == st && in.lits[0] == member && in.lits[1] == d) return true;
        return false;
    }
    // A pointer into a storage buffer's array (an access chain off a BufferBlock variable), and whether it may be written.
    bool BufferPointer(std::uint32_t ptr, bool* writable) const {
        const Ins* ac = DefIns(ptr);
        if (!ac || ac->op != OpAccessChain || ac->ids.size() < 2) return false;
        const Ins* v = DefIns(ac->ids[0]);
        if (!v || v->op != OpVariable || v->lits[0] != Uniform) return false;
        const std::uint32_t st = PtrPointee(v->type);
        if (!HasDecoration(st, DecBufferBlock)) return false;
        std::uint32_t m = 0;
        if (!IsConstInt(ac->ids[1], &m)) return false;
        if (writable) *writable = !HasMemberDecoration(st, m, DecNonWritable);
        return true;
    }

    bool Types() {
        std::set<std::vector<std::uint32_t>> unique;
        for (std::size_t i = 0; i < ins_.size(); ++i) {
            const Ins& in = ins_[i];
            const std::uint32_t op = in.op;
            if (IsTypeOp(op) && op != OpTypeStruct && op != OpTypeArray && op != OpTypePointer) {
                std::vector<std::uint32_t> key{op};
                key.insert(key.end(), in.raw.begin(), in.raw.end());
                if (!unique.insert(key).second) return Fail(i, "the same non-aggregate type is declared twice (section 2.8)");
            }
            switch (op) {
                case OpTypeInt:
                    if (in.lits[0] != 32 || in.lits[1] > 1) return Fail(i, "only 32-bit integers (signedness 0 or 1)");
                    break;
                case OpTypeFloat: if (in.lits[0] != 32) return Fail(i, "only 32-bit floats (others need capabilities)"); break;
                case OpTypeVector: {
                    const std::uint32_t c = DefOp(in.ids[0]);
                    if (c != OpTypeFloat && c != OpTypeInt && c != OpTypeBool) return Fail(i, "component type is not a scalar");
                    if (in.lits[0] < 2 || in.lits[0] > 4) return Fail(i, "component count must be 2 to 4");
                    break;
                }
                case OpTypeMatrix:
                    if (!(T(in.ids[0]).op == OpTypeVector && IsFloatScalar(T(in.ids[0]).comp))) return Fail(i, "column type is not a float vector");
                    if (in.lits[0] < 2 || in.lits[0] > 4) return Fail(i, "column count must be 2 to 4");
                    break;
                case OpTypeImage:
                    if (!IsFloatScalar(in.ids[0]) && !IsIntScalar(in.ids[0])) return Fail(i, "sampled type is not a 32-bit scalar");
                    if (in.lits[0] > 6 || in.lits[1] > 2 || in.lits[2] > 1 || in.lits[3] > 1 || in.lits[4] > 2) return Fail(i, "bad image operands");
                    if (in.lits[5] != 0) return Fail(i, "only the Unknown image format is known here");
                    if (in.lits.size() > 6) return Fail(i, "an access qualifier needs the Kernel capability");
                    break;
                case OpTypeSampledImage: {
                    const Ins* d = DefIns(in.ids[0]);
                    if (!d || d->op != OpTypeImage) return Fail(i, "image type is not an OpTypeImage");
                    if (d->lits[4] == 2) return Fail(i, "a storage image (Sampled 2) cannot be sampled");
                    break;
                }
                case OpTypeRuntimeArray:
                    if (!IsTypeOp(DefOp(in.ids[0])) || DefOp(in.ids[0]) == OpTypeVoid) return Fail(i, "element type is not a type");
                    break;
                case OpTypeArray: {
                    std::uint32_t n = 0;
                    if (!IsTypeOp(DefOp(in.ids[0])) || DefOp(in.ids[0]) == OpTypeVoid) return Fail(i, "element type is not a type");
                    if (!IsConstInt(in.ids[1], &n) || n == 0) return Fail(i, "length is not a positive integer constant");
                    break;
                }
                case OpTypeStruct:
                    for (std::uint32_t m : in.ids)
                        if (!IsTypeOp(DefOp(m)) || DefOp(m) == OpTypeVoid || DefOp(m) == OpTypeFunction) return Fail(i, "a member is not a data type");
                    break;
                case OpTypePointer: {
                    const std::uint32_t sc = in.lits[0];
                    if (sc != UniformConstant && sc != Input && sc != Uniform && sc != Output && sc != Private && sc != Function && sc != PushConstant)
                        return Fail(i, "unknown storage class");
                    if (!IsTypeOp(DefOp(in.ids[0]))) return Fail(i, "pointee is not a type");
                    break;
                }
                case OpTypeFunction:
                    if (!IsTypeOp(DefOp(in.ids[0]))) return Fail(i, "return type is not a type");
                    for (std::size_t k = 1; k < in.ids.size(); ++k)
                        if (!IsTypeOp(DefOp(in.ids[k])) || DefOp(in.ids[k]) == OpTypeVoid) return Fail(i, "a parameter type is not a data type");
                    break;
                case OpConstantTrue: case OpConstantFalse:
                    if (!IsBoolScalar(in.type)) return Fail(i, "type is not bool");
                    break;
                case OpConstant:
                    if (!IsFloatScalar(in.type) && !IsIntScalar(in.type)) return Fail(i, "type is not a 32-bit number");
                    if (in.lits.size() != 1) return Fail(i, "a 32-bit constant takes one word");
                    break;
                case OpConstantComposite: {
                    const TInfo t = T(in.type);
                    if (t.op == OpTypeVector) {
                        if (in.ids.size() != t.count) return Fail(i, "wrong number of constituents");
                        for (std::uint32_t c : in.ids) if (!IsConstOp(DefOp(c)) || TypeOfValue(c) != t.comp) return Fail(i, "a constituent is not a constant of the component type");
                    } else return Fail(i, "only vector constants are known here");
                    break;
                }
                default: break;
            }
            if (!Operands(i)) return false;
        }
        return true;
    }

    bool Operands(std::size_t i) {
        const Ins& in = ins_[i];
        const std::uint32_t rt = in.type;
        auto same = [&](std::size_t k) { return TypeOfValue(in.ids[k]) == rt; };
        switch (in.op) {
            case OpVariable: {
                if (DefOp(rt) != OpTypePointer) return Fail(i, "result type is not a pointer");
                if (PtrClass(rt) != in.lits[0]) return Fail(i, "storage class differs from its pointer type's");
                if (in.lits[0] == Function && fnOf_[i] < 0) return Fail(i, "a Function variable outside a function");
                if (in.lits[0] != Function && fnOf_[i] >= 0) return Fail(i, "a variable inside a function must be Function");
                if (!in.ids.empty()) return Fail(i, "initializers are not used here");
                break;
            }
            case OpLoad:
                if (DefOp(TypeOfValue(in.ids[0])) != OpTypePointer) return Fail(i, "operand is not a pointer");
                if (PtrPointee(TypeOfValue(in.ids[0])) != rt) return Fail(i, "result type differs from the pointee type");
                if (!in.lits.empty()) return Fail(i, "memory access operands are not used here");
                break;
            case OpStore: {
                const std::uint32_t pt = TypeOfValue(in.ids[0]);
                if (DefOp(pt) != OpTypePointer) return Fail(i, "operand is not a pointer");
                if (PtrPointee(pt) != TypeOfValue(in.ids[1])) return Fail(i, "object type differs from the pointee type");
                const std::uint32_t sc = PtrClass(pt);
                bool bufWritable = false;
                const bool buf = sc == Uniform && BufferPointer(in.ids[0], &bufWritable);
                if (buf && !bufWritable) return Fail(i, "a store into a NonWritable buffer");
                if (!buf && (sc == Input || sc == Uniform || sc == UniformConstant || sc == PushConstant)) return Fail(i, "a store into read-only storage");
                if (!in.lits.empty()) return Fail(i, "memory access operands are not used here");
                break;
            }
            case OpAccessChain: {
                const std::uint32_t bt = TypeOfValue(in.ids[0]);
                if (DefOp(bt) != OpTypePointer || DefOp(rt) != OpTypePointer) return Fail(i, "base or result is not a pointer");
                if (PtrClass(bt) != PtrClass(rt)) return Fail(i, "storage class changes");
                std::uint32_t t = PtrPointee(bt);
                for (std::size_t k = 1; k < in.ids.size(); ++k) {
                    if (!IsIntScalar(TypeOfValue(in.ids[k]))) return Fail(i, "an index is not an integer");
                    std::uint32_t v = 0;
                    if (DefOp(t) == OpTypeStruct) {
                        if (!IsConstInt(in.ids[k], &v)) return Fail(i, "a struct index must be a constant");
                        t = Member(t, v);
                    } else if (DefOp(t) == OpTypeRuntimeArray) {
                        t = DefIns(t)->ids[0];
                    } else if (DefOp(t) == OpTypeVector || DefOp(t) == OpTypeMatrix || DefOp(t) == OpTypeArray) {
                        t = IsConstInt(in.ids[k], &v) ? Member(t, v) : DefIns(t)->ids[0];
                    } else t = 0;
                    if (!t) return Fail(i, "an index walks past the type");
                }
                if (PtrPointee(rt) != t) return Fail(i, "result pointee type differs from the type reached");
                break;
            }
            case OpFAdd: case OpFSub: case OpFMul: case OpFDiv:
                if (!IsFloatish(rt) || !same(0) || !same(1)) return Fail(i, "operands and result must be the same float type");
                break;
            case OpFNegate:
                if (!IsFloatish(rt) || !same(0)) return Fail(i, "operand and result must be the same float type");
                break;
            case OpIAdd: case OpIMul:
                if (!IsIntish(rt) || !same(0) || !same(1)) return Fail(i, "operands and result must be the same integer type");
                break;
            case OpConvertSToF:
                if (!IsFloatish(rt) || !IsIntish(TypeOfValue(in.ids[0])) || Comps(rt) != Comps(TypeOfValue(in.ids[0]))) return Fail(i, "int to float of the same width");
                break;
            case OpConvertFToS:
                if (!IsIntish(rt) || !IsFloatish(TypeOfValue(in.ids[0])) || Comps(rt) != Comps(TypeOfValue(in.ids[0]))) return Fail(i, "float to int of the same width");
                break;
            case OpConvertFToU:
                if (!IsUintish(rt) || !IsFloatish(TypeOfValue(in.ids[0])) || Comps(rt) != Comps(TypeOfValue(in.ids[0]))) return Fail(i, "float to unsigned int of the same width");
                break;
            case OpConvertUToF:
                if (!IsFloatish(rt) || !IsUintish(TypeOfValue(in.ids[0])) || Comps(rt) != Comps(TypeOfValue(in.ids[0]))) return Fail(i, "unsigned int to float of the same width");
                break;
            case OpAtomicIAdd: {   // pointer, scope, semantics, value: a 32-bit integer in a writable storage buffer
                const std::uint32_t pt = TypeOfValue(in.ids[0]);
                if (DefOp(pt) != OpTypePointer || PtrPointee(pt) != rt || !IsIntScalar(rt)) return Fail(i, "an atomic add of an integer through a pointer to it");
                bool writable = false;
                if (PtrClass(pt) != Uniform || !BufferPointer(in.ids[0], &writable) || !writable) return Fail(i, "an atomic on something that is not a writable storage buffer");
                std::uint32_t scope = 0, sem = 0;
                if (!IsConstInt(in.ids[1], &scope) || !IsConstInt(in.ids[2], &sem)) return Fail(i, "the scope and memory semantics must be constants");
                if (scope > 4) return Fail(i, "an unknown scope");
                if (TypeOfValue(in.ids[3]) != rt) return Fail(i, "the value differs from the result type");
                break;
            }
            case OpBitcast:   // here only between 32-bit integers of the same width (signed <-> unsigned)
                if (!IsIntish(rt) || !IsIntish(TypeOfValue(in.ids[0])) || Comps(rt) != Comps(TypeOfValue(in.ids[0]))) return Fail(i, "a bitcast between integers of the same width");
                break;
            case OpMatrixTimesMatrix: {
                const TInfo a = T(TypeOfValue(in.ids[0])), b = T(TypeOfValue(in.ids[1])), r = T(rt);
                if (a.op != OpTypeMatrix || b.op != OpTypeMatrix || r.op != OpTypeMatrix) return Fail(i, "operands and result must be matrices");
                if (T(b.comp).count != a.count || r.comp != a.comp || r.count != b.count) return Fail(i, "matrix sizes do not fit (left columns = right rows)");
                break;
            }
            case OpSampledImage: {
                const Ins* st = DefIns(rt);
                if (!st || st->op != OpTypeSampledImage) return Fail(i, "result type is not an OpTypeSampledImage");
                if (TypeOfValue(in.ids[0]) != st->ids[0]) return Fail(i, "the image's type differs from the sampled image type's image");
                if (DefOp(TypeOfValue(in.ids[1])) != OpTypeSampler) return Fail(i, "the second operand is not a sampler");
                break;
            }
            case OpImageSampleExplicitLod:
            case OpImageSampleImplicitLod: {   // both samplings: a vec4 result from a sampled image at float coordinates
                if (!(T(rt).op == OpTypeVector && T(rt).count == 4)) return Fail(i, "result must be a 4-component vector");
                if (DefOp(TypeOfValue(in.ids[0])) != OpTypeSampledImage) return Fail(i, "first operand is not a sampled image");
                if (!IsFloatish(TypeOfValue(in.ids[1]))) return Fail(i, "coordinate is not float");
                {   // a cube image (Dim Cube = 3) takes a direction: a 3-component float vector
                    const Ins* st = DefIns(TypeOfValue(in.ids[0]));
                    const Ins* im = st ? DefIns(st->ids[0]) : nullptr;
                    if (im && im->op == OpTypeImage && im->lits[0] == 3u &&
                        !(T(TypeOfValue(in.ids[1])).op == OpTypeVector && T(TypeOfValue(in.ids[1])).count == 3))
                        return Fail(i, "a cube image is sampled with a 3-component direction");
                }
                if (in.op == OpImageSampleImplicitLod) {
                    // Image operands: none, or only Bias (0x1) with one float scalar.
                    if (in.lits.empty()) break;
                    if (in.lits.size() != 1 || in.lits[0] != 0x1u) return Fail(i, "implicit-LOD sampling takes only the Bias image operand here");
                    if (in.ids.size() != 3 || !IsFloatScalar(TypeOfValue(in.ids[2]))) return Fail(i, "the Bias operand is not one float");
                    break;
                }
                // Image operands (section 3.14): only Lod (0x2) is known here, and it takes exactly one float scalar.
                if (in.lits.size() != 1 || in.lits[0] != 0x2u) return Fail(i, "explicit-LOD sampling needs exactly the Lod image operand");
                if (in.ids.size() != 3 || !IsFloatScalar(TypeOfValue(in.ids[2]))) return Fail(i, "the Lod operand is not one float");
                break;
            }
            case OpImageSampleDrefExplicitLod: {   // a depth compare: a float result from a Depth image's sampled image
                if (!IsFloatScalar(rt)) return Fail(i, "result must be a float scalar");
                const Ins* st = DefIns(TypeOfValue(in.ids[0]));
                if (!st || st->op != OpTypeSampledImage) return Fail(i, "first operand is not a sampled image");
                const Ins* im = DefIns(st->ids[0]);
                if (!im || im->op != OpTypeImage || im->lits[1] != 1u) return Fail(i, "a depth compare needs a Depth image (Depth 1)");
                if (!IsFloatish(TypeOfValue(in.ids[1]))) return Fail(i, "coordinate is not float");
                if (!IsFloatScalar(TypeOfValue(in.ids[2]))) return Fail(i, "the depth reference is not one float");
                if (in.lits.size() != 1 || in.lits[0] != 0x2u) return Fail(i, "explicit-LOD sampling needs exactly the Lod image operand");
                if (in.ids.size() != 4 || !IsFloatScalar(TypeOfValue(in.ids[3]))) return Fail(i, "the Lod operand is not one float");
                break;
            }
            case OpVectorTimesScalar:
                if (T(rt).op != OpTypeVector || !IsFloatScalar(T(rt).comp) || !same(0) || TypeOfValue(in.ids[1]) != T(rt).comp)
                    return Fail(i, "a float vector times its component type");
                break;
            case OpMatrixTimesVector: {
                const TInfo m = T(TypeOfValue(in.ids[0]));
                if (m.op != OpTypeMatrix) return Fail(i, "first operand is not a matrix");
                const std::uint32_t v = TypeOfValue(in.ids[1]);
                if (T(v).op != OpTypeVector || Comps(v) != m.count || Scalar(v) != Scalar(m.comp)) return Fail(i, "vector size differs from the column count");
                if (rt != m.comp) return Fail(i, "result type differs from the column type");
                break;
            }
            case OpDot: {
                const std::uint32_t a = TypeOfValue(in.ids[0]);
                if (T(a).op != OpTypeVector || !IsFloatScalar(T(a).comp) || TypeOfValue(in.ids[1]) != a || rt != T(a).comp)
                    return Fail(i, "two float vectors of one type, a scalar result");
                break;
            }
            case OpLogicalEqual: case OpLogicalNotEqual: case OpLogicalOr: case OpLogicalAnd:
                if (!IsBoolish(rt) || !same(0) || !same(1)) return Fail(i, "bool operands and result of one type");
                break;
            case OpLogicalNot:
                if (!IsBoolish(rt) || !same(0)) return Fail(i, "bool operand and result of one type");
                break;
            case OpSLessThan: case OpFOrdEqual: case OpFUnordNotEqual: case OpFOrdLessThan: case OpFOrdGreaterThan:
            case OpFOrdLessThanEqual: case OpFOrdGreaterThanEqual: {
                const std::uint32_t a = TypeOfValue(in.ids[0]);
                const bool okOp = in.op == OpSLessThan ? IsIntish(a) : IsFloatish(a);
                if (!okOp || TypeOfValue(in.ids[1]) != a) return Fail(i, "operands must be one numeric type of the comparison's kind");
                if (!IsBoolish(rt) || Comps(rt) != Comps(a)) return Fail(i, "result must be bool with the operands' component count");
                break;
            }
            case OpSelect: {
                const std::uint32_t c = TypeOfValue(in.ids[0]);
                if (!IsBoolish(c)) return Fail(i, "condition is not bool");
                if (Comps(c) != Comps(rt)) return Fail(i, "condition's component count differs from the result's (SPIR-V 1.0)");
                if (!same(1) || !same(2)) return Fail(i, "objects must have the result type");
                break;
            }
            case OpCompositeConstruct: {
                const TInfo t = T(rt);
                if (t.op == OpTypeVector) {
                    std::uint32_t n = 0;
                    for (std::uint32_t c : in.ids) {
                        const std::uint32_t ct = TypeOfValue(c);
                        if (Scalar(ct) != t.comp) return Fail(i, "a constituent is not of the component type");
                        n += Comps(ct);
                    }
                    if (n != t.count || in.ids.size() < 2) return Fail(i, "constituents do not add up to the vector size");
                } else if (DefOp(rt) == OpTypeStruct) {
                    const Ins* d = DefIns(rt);
                    if (in.ids.size() != d->ids.size()) return Fail(i, "wrong number of struct members");
                    for (std::size_t k = 0; k < in.ids.size(); ++k) if (TypeOfValue(in.ids[k]) != d->ids[k]) return Fail(i, "a member has the wrong type");
                } else if (t.op == OpTypeMatrix) {
                    if (in.ids.size() != t.count) return Fail(i, "wrong number of columns");
                    for (std::uint32_t c : in.ids) if (TypeOfValue(c) != t.comp) return Fail(i, "a column has the wrong type");
                } else return Fail(i, "result type is not a composite");
                break;
            }
            case OpCompositeExtract: {
                std::uint32_t t = TypeOfValue(in.ids[0]);
                if (in.lits.empty()) return Fail(i, "no index");
                for (std::uint32_t k : in.lits) { t = Member(t, k); if (!t) return Fail(i, "an index walks past the type"); }
                if (t != rt) return Fail(i, "result type differs from the type reached");
                break;
            }
            case OpCompositeInsert: {
                if (TypeOfValue(in.ids[1]) != rt) return Fail(i, "composite type differs from the result type");
                std::uint32_t t = rt;
                if (in.lits.empty()) return Fail(i, "no index");
                for (std::uint32_t k : in.lits) { t = Member(t, k); if (!t) return Fail(i, "an index walks past the type"); }
                if (TypeOfValue(in.ids[0]) != t) return Fail(i, "object type differs from the type reached");
                break;
            }
            case OpVectorShuffle: {
                const std::uint32_t a = TypeOfValue(in.ids[0]), b = TypeOfValue(in.ids[1]);
                if (T(a).op != OpTypeVector || T(b).op != OpTypeVector || T(rt).op != OpTypeVector) return Fail(i, "operands and result must be vectors");
                if (T(a).comp != T(rt).comp || T(b).comp != T(rt).comp) return Fail(i, "component types differ");
                if (in.lits.size() != T(rt).count) return Fail(i, "component count differs from the result's");
                for (std::uint32_t c : in.lits) if (c != 0xFFFFFFFFu && c >= T(a).count + T(b).count) return Fail(i, "a component index is out of range");
                break;
            }
            case OpExtInst: {
                const Ins* set = DefIns(in.ids[0]);
                if (!set || set->op != OpExtInstImport) return Fail(i, "the set is not an OpExtInstImport");
                const std::uint32_t inst = in.lits[0];
                const int n = GlslArgs(inst);
                if (n < 0) return Fail(i, "a GLSL.std.450 instruction our checker does not know");
                if ((int)in.ids.size() - 1 != n) return Fail(i, "wrong number of operands for the GLSL.std.450 instruction");
                if (inst == GlslSClamp) {   // the one integer instruction used here: all operands and the result one int type
                    if (!IsIntish(rt)) return Fail(i, "SClamp's result is not an integer");
                    for (std::size_t k = 1; k < in.ids.size(); ++k) if (TypeOfValue(in.ids[k]) != rt) return Fail(i, "an SClamp operand differs from the result type");
                    break;
                }
                if (!IsFloatish(rt)) return Fail(i, "result is not float");
                for (std::size_t k = 1; k < in.ids.size(); ++k) {
                    const std::uint32_t at = TypeOfValue(in.ids[k]);
                    if (inst == GlslLength || inst == GlslDistance) {
                        if (!IsFloatish(at) || Scalar(at) != rt || TypeOfValue(in.ids[1]) != at) return Fail(i, "operands must be one float type with the result as component");
                    } else if (at != rt) return Fail(i, "an operand differs from the result type");
                }
                if (inst == GlslCross && Comps(rt) != 3) return Fail(i, "Cross takes 3-component vectors");
                break;
            }
            case OpFunction: {
                const Ins* ft = DefIns(in.ids[0]);
                if (!ft || ft->op != OpTypeFunction) return Fail(i, "function type is not an OpTypeFunction");
                if (ft->ids[0] != rt) return Fail(i, "result type differs from the function type's return type");
                if (ft->ids.size() > 1) return Fail(i, "parameters are not used here");
                break;
            }
            default: break;
        }
        return true;
    }

    // ---- functions and blocks ----
    bool Functions() {
        std::set<std::uint32_t> mergeBlocks;
        std::size_t i = 0;
        while (i < ins_.size()) {
            if (ins_[i].op != OpFunction) { ++i; continue; }
            const std::size_t fnAt = i;
            const std::uint32_t ret = ins_[i].type;
            const int fn = fnOf_[i];
            ++i;
            if (i >= ins_.size() || ins_[i].op != OpLabel) return Fail(i, "a function's body must start with OpLabel");
            bool inBlock = false, firstBlock = true, pastVars = false;
            std::size_t blockStart = 0;
            for (; i < ins_.size() && ins_[i].op != OpFunctionEnd; ++i) {
                const Ins& in = ins_[i];
                if (in.op == OpLabel) {
                    if (inBlock) return Fail(i, "a block starts before the previous one ended with a terminator");
                    if (i != fnAt + 1) { firstBlock = false; }
                    inBlock = true; blockStart = i;
                    continue;
                }
                if (!inBlock) return Fail(i, "an instruction outside a block (after a terminator, before OpLabel)");
                if (in.op == OpVariable) {
                    if (!firstBlock || pastVars) return Fail(i, "Function variables must come first in the first block");
                } else pastVars = true;
                if (in.op == OpSelectionMerge || in.op == OpLoopMerge) {
                    if (i + 1 >= ins_.size()) return Fail(i, "a merge instruction at the end");
                    const std::uint32_t next = ins_[i + 1].op;
                    if (in.op == OpSelectionMerge && next != OpBranchConditional) return Fail(i, "OpSelectionMerge must come just before OpBranchConditional");
                    if (in.op == OpLoopMerge && next != OpBranch && next != OpBranchConditional) return Fail(i, "OpLoopMerge must come just before a branch");
                    const std::uint32_t merge = in.fwd[0];
                    if (DefOp(merge) != OpLabel || defs_[merge].fn != fn) return Fail(i, "the merge block is not a label of this function");
                    if (merge == ins_[blockStart].result) return Fail(i, "a construct cannot merge into its own header");
                    if (!mergeBlocks.insert(merge).second) return Fail(i, "a block is the merge block of two constructs");
                    if (in.op == OpLoopMerge) {
                        const std::uint32_t cont = in.fwd[1];
                        if (DefOp(cont) != OpLabel || defs_[cont].fn != fn) return Fail(i, "the continue target is not a label of this function");
                        if (cont == merge) return Fail(i, "the continue target and the merge block must differ");
                    }
                }
                if (in.op == OpBranch || in.op == OpBranchConditional) {
                    for (std::uint32_t t : in.fwd) if (DefOp(t) != OpLabel || defs_[t].fn != fn) return Fail(i, "a branch target is not a label of this function");
                    if (in.op == OpBranchConditional && !IsBoolScalar(TypeOfValue(in.ids[0]))) return Fail(i, "the condition is not a bool");
                }
                if (in.op == OpReturn && DefOp(ret) != OpTypeVoid) return Fail(i, "OpReturn in a function that returns a value");
                if (in.op == OpReturnValue && TypeOfValue(in.ids[0]) != ret) return Fail(i, "returned value has the wrong type");
                if (in.op == OpKill && !AllEntryPointsAre(ExecModel::Fragment)) return Fail(i, "OpKill outside the fragment stage");
                if (in.op == OpImageSampleImplicitLod && !AllEntryPointsAre(ExecModel::Fragment)) return Fail(i, "implicit-LOD sampling outside the fragment stage");
                if (in.op == OpFunctionParameter) return Fail(i, "parameters are not used here");
                if (IsTerminator(in.op)) inBlock = false;
            }
            if (inBlock) return Fail(i, "the last block has no terminator");
            ++i;   // OpFunctionEnd
        }
        return true;
    }
    bool AllEntryPointsAre(ExecModel m) const {
        bool any = false;
        for (const Ins& in : ins_) if (in.op == OpEntryPoint) { any = true; if (in.lits[0] != (std::uint32_t)m) return false; }
        return any;
    }

    // ---- decorations ----
    static int MemberAlign(const Checker& c, std::uint32_t t) {   // extended (std140-style) base alignment, Vulkan
        const TInfo x = c.T(t);
        if (x.op == OpTypeArray) return 16;   // std140: an array is aligned like a vec4 at least
        if (x.op == OpTypeVector) return x.count == 2 ? 8 : 16;
        if (x.op == OpTypeMatrix) return 16;
        return 4;
    }
    int MemberSize(const Checker& c, std::uint32_t t) {
        const TInfo x = c.T(t);
        if (x.op == OpTypeArray) { auto it = arrayStride_.find(t); return (int)x.count * (it == arrayStride_.end() ? 16 : (int)it->second); }
        if (x.op == OpTypeVector) return 4 * (int)x.count;
        if (x.op == OpTypeMatrix) return 16 * (int)x.count;
        return 4;
    }
    bool Decorations() {
        std::map<std::uint32_t, std::map<std::uint32_t, std::vector<std::uint32_t>>> dec;                 // id -> decoration -> literals
        std::map<std::uint32_t, std::map<std::uint32_t, std::map<std::uint32_t, std::vector<std::uint32_t>>>> mdec;   // struct -> member -> ...
        for (std::size_t i = 0; i < ins_.size(); ++i) {
            const Ins& in = ins_[i];
            if (in.op != OpDecorate && in.op != OpMemberDecorate) continue;
            const bool member = in.op == OpMemberDecorate;
            const std::uint32_t target = in.fwd[0];
            const std::uint32_t d = in.lits[member ? 1 : 0];
            const std::size_t nlit = in.lits.size() - (member ? 2 : 1);
            int want = -1;
            switch (d) {
                case DecBlock: case DecBufferBlock: case DecRowMajor: case DecColMajor: case DecFlat: case DecNoPerspective:
                case DecNonWritable: case DecNonReadable: want = 0; break;
                case DecArrayStride: case DecMatrixStride: case DecBuiltIn: case DecLocation: case DecBinding: case DecDescriptorSet: case DecOffset: want = 1; break;
                default: return Fail(i, "a decoration our checker does not know");
            }
            if ((int)nlit != want) return Fail(i, "wrong number of decoration literals");
            if (member) {
                const Ins* st = DefIns(target);
                if (!st || st->op != OpTypeStruct) return Fail(i, "OpMemberDecorate on something that is not a struct");
                if (in.lits[0] >= st->ids.size()) return Fail(i, "member index out of range");
                if (d == DecBlock || d == DecBufferBlock) return Fail(i, "Block / BufferBlock decorates a struct, not a member");
                mdec[target][in.lits[0]][d] = std::vector<std::uint32_t>(in.lits.begin() + 2, in.lits.end());
            } else {
                if ((d == DecBlock || d == DecBufferBlock) && DefOp(target) != OpTypeStruct) return Fail(i, "Block / BufferBlock on something that is not a struct");
                if (d == DecNonWritable || d == DecNonReadable) return Fail(i, "NonWritable / NonReadable are used here on buffer members only");
                if (d == DecOffset || d == DecMatrixStride || d == DecColMajor || d == DecRowMajor) return Fail(i, "a member decoration used on an id");
                if (d == DecArrayStride) {
                    if (DefOp(target) != OpTypeArray && DefOp(target) != OpTypeRuntimeArray) return Fail(i, "ArrayStride on something that is not an array type");
                    if (in.lits[1] == 0) return Fail(i, "an ArrayStride of 0");
                    arrayStride_[target] = in.lits[1];
                }
                if (d == DecBuiltIn) {
                    const std::uint32_t b = in.lits[1];
                    if (b != BuiltInPosition && b != BuiltInFragCoord && b != BuiltInVertexIndex && b != BuiltInInstanceIndex && b != BuiltInGlobalInvocationId)
                        return Fail(i, "a BuiltIn our checker does not know");
                }
                if (d == DecLocation || d == DecBuiltIn) {
                    const Ins* v = DefIns(target);
                    if (!v || v->op != OpVariable || (v->lits[0] != Input && v->lits[0] != Output)) return Fail(i, "Location / BuiltIn on something that is not an Input or Output variable");
                }
                if (d == DecBinding || d == DecDescriptorSet) {
                    const Ins* v = DefIns(target);
                    if (!v || v->op != OpVariable || (v->lits[0] != Uniform && v->lits[0] != UniformConstant)) return Fail(i, "Binding / DescriptorSet on something that is not a resource variable");
                }
                if (dec[target].count(d)) return Fail(i, "the same decoration twice");
                dec[target][d] = std::vector<std::uint32_t>(in.lits.begin() + 1, in.lits.end());
            }
        }
        // Variables: the interface and resource rules (Vulkan).
        std::set<std::uint32_t> inLoc, outLoc;
        for (std::size_t i = 0; i < ins_.size(); ++i) {
            const Ins& in = ins_[i];
            if (in.op != OpVariable || fnOf_[i] >= 0) continue;
            const std::uint32_t sc = in.lits[0];
            const std::uint32_t pointee = PtrPointee(in.type);
            auto& dv = dec[in.result];
            if (sc == Input || sc == Output) {
                const bool builtin = dv.count(DecBuiltIn) != 0;
                if (!builtin && !dv.count(DecLocation)) return Fail(i, "an Input / Output variable without a Location (Vulkan)");
                if (builtin && dv.count(DecLocation)) return Fail(i, "a BuiltIn variable with a Location");
                if (builtin) {
                    const std::uint32_t b = dv[DecBuiltIn][0];
                    if (b == BuiltInPosition && (sc != Output || pointee != FindVec4())) return Fail(i, "Position must be an Output vec4");
                    if (b == BuiltInPosition && info_) info_->writesPosition = true;
                    if (b == BuiltInGlobalInvocationId && (sc != Input || !(T(pointee).op == OpTypeVector && T(pointee).count == 3 && IsIntScalar(T(pointee).comp))))
                        return Fail(i, "GlobalInvocationId must be an Input vector of three integers");
                } else {
                    const std::uint32_t loc = dv[DecLocation][0];
                    std::set<std::uint32_t>& used = sc == Input ? inLoc : outLoc;
                    if (!used.insert(loc).second) return Fail(i, "two variables at one Location");
                    if (!IsFloatish(pointee) && !IsIntish(pointee)) return Fail(i, "a located interface variable must be a number or vector");
                    if (info_) (sc == Input ? info_->inputLocations : info_->outputLocations).push_back((int)loc);
                }
            } else if (sc == Uniform || sc == UniformConstant) {
                if (!dv.count(DecBinding) || !dv.count(DecDescriptorSet)) return Fail(i, "a resource without DescriptorSet and Binding (Vulkan)");
                if (info_) info_->bindings.push_back((dv[DecDescriptorSet][0] << 16) | dv[DecBinding][0]);
                if (sc == UniformConstant && DefOp(pointee) != OpTypeSampledImage && DefOp(pointee) != OpTypeImage && DefOp(pointee) != OpTypeSampler)
                    return Fail(i, "a UniformConstant variable that is not an image, a sampler or a sampled image");
                if (sc == Uniform) {
                    const Ins* st = DefIns(pointee);
                    const bool bufferBlock = st && dec[pointee].count(DecBufferBlock);
                    if (!st || st->op != OpTypeStruct || (!dec[pointee].count(DecBlock) && !bufferBlock)) return Fail(i, "a Uniform variable whose type is not a Block or BufferBlock struct");
                    if (bufferBlock && dec[pointee].count(DecBlock)) return Fail(i, "a struct that is both Block and BufferBlock");
                    // Every member: an Offset at its alignment, no overlap; matrices with a MatrixStride and an order (Vulkan).
                    std::vector<std::pair<int, int>> spans;
                    for (std::uint32_t m = 0; m < st->ids.size(); ++m) {
                        auto& md = mdec[pointee][m];
                        if (!md.count(DecOffset)) return Fail(i, "a Block member without an Offset (Vulkan)");
                        const int off = (int)md[DecOffset][0];
                        const std::uint32_t mt = st->ids[m];
                        if (off % MemberAlign(*this, mt) != 0) return Fail(i, "a Block member's Offset is not a multiple of its alignment");
                        std::uint32_t et = mt;   // an array member: its element must be a known type too, its stride std140's
                        if (T(mt).op == OpTypeRuntimeArray) {   // a storage buffer's elements: the last member of a BufferBlock
                            if (!bufferBlock || m + 1 != st->ids.size()) return Fail(i, "a runtime array that is not the last member of a BufferBlock");
                            et = T(mt).comp;
                            auto st2 = arrayStride_.find(mt);
                            if (st2 == arrayStride_.end()) return Fail(i, "a runtime array without an ArrayStride (Vulkan)");
                            if ((int)st2->second < MemberSize(*this, et)) return Fail(i, "an ArrayStride smaller than its element");
                            if (T(et).op != OpTypeVector && !IsFloatScalar(et) && !IsIntScalar(et)) return Fail(i, "a buffer element type our checker does not know");
                            spans.push_back({off, off});
                            continue;
                        }
                        if (md.count(DecNonWritable) || md.count(DecNonReadable)) return Fail(i, "NonWritable / NonReadable on a member that is not a buffer's array");
                        if (T(mt).op == OpTypeArray) {
                            et = T(mt).comp;
                            auto st2 = arrayStride_.find(mt);
                            if (st2 == arrayStride_.end()) return Fail(i, "an array in a Block without an ArrayStride (Vulkan)");
                            if (st2->second % 16 != 0) return Fail(i, "an ArrayStride in a Block that is not a multiple of 16 (std140)");
                            if ((int)st2->second < MemberSize(*this, et)) return Fail(i, "an ArrayStride smaller than its element");
                            if (T(et).op == OpTypeArray) return Fail(i, "arrays of arrays are not used here");
                        }
                        if (T(et).op == OpTypeMatrix) {
                            if (!md.count(DecMatrixStride) || (!md.count(DecColMajor) && !md.count(DecRowMajor))) return Fail(i, "a matrix member without MatrixStride and ColMajor / RowMajor");
                            if (md[DecMatrixStride][0] % 16 != 0) return Fail(i, "a MatrixStride that is not a multiple of 16");
                        } else if (T(et).op != OpTypeVector && !IsFloatScalar(et) && !IsIntScalar(et)) {
                            return Fail(i, "a Block member type our checker does not know");
                        }
                        spans.push_back({off, off + MemberSize(*this, mt)});
                    }
                    for (std::size_t a = 0; a < spans.size(); ++a)
                        for (std::size_t b = a + 1; b < spans.size(); ++b)
                            if (spans[a].first < spans[b].second && spans[b].first < spans[a].second) return Fail(i, "two Block members overlap");
                }
            } else if (sc != Private) {
                return Fail(i, "a module-level variable of a storage class not used here");
            }
        }
        return true;
    }
    std::uint32_t FindVec4() const {
        for (const Ins& in : ins_)
            if (in.op == OpTypeVector && in.lits[0] == 4 && IsFloatScalar(in.ids[0])) return in.result;
        return 0;
    }

    // ---- entry points ----
    bool EntryPoints() {
        int count = 0;
        std::set<std::uint32_t> entryFns;
        for (std::size_t i = 0; i < ins_.size(); ++i) {
            const Ins& in = ins_[i];
            if (in.op != OpEntryPoint) continue;
            ++count;
            const std::uint32_t model = in.lits[0];
            if (model != (std::uint32_t)ExecModel::Vertex && model != (std::uint32_t)ExecModel::Fragment && model != (std::uint32_t)ExecModel::GLCompute)
                return Fail(i, "an execution model our checker does not know");
            const Ins* f = DefIns(in.fwd[0]);
            if (!f || f->op != OpFunction) return Fail(i, "the entry point is not a function");
            const Ins* ft = DefIns(f->ids[0]);
            if (!ft || DefOp(ft->ids[0]) != OpTypeVoid || ft->ids.size() != 1) return Fail(i, "an entry point returns void and takes nothing");
            if (in.str.empty()) return Fail(i, "the entry point has no name");
            std::set<std::uint32_t> iface;
            for (std::size_t k = 1; k < in.fwd.size(); ++k) {
                const Ins* v = DefIns(in.fwd[k]);
                if (!v || v->op != OpVariable || defs_[in.fwd[k]].fn >= 0 || (v->lits[0] != Input && v->lits[0] != Output))
                    return Fail(i, "an interface id is not a module-level Input or Output variable");
                if (!iface.insert(in.fwd[k]).second) return Fail(i, "an interface variable listed twice");
            }
            // Every Input / Output variable of the module is in the interface (stricter than the rule, which asks for those used).
            for (std::size_t k = 0; k < ins_.size(); ++k)
                if (ins_[k].op == OpVariable && fnOf_[k] < 0 && (ins_[k].lits[0] == Input || ins_[k].lits[0] == Output) && !iface.count(ins_[k].result))
                    return Fail(i, "an Input / Output variable is missing from the interface");
            bool upperLeft = false;
            for (const Ins& m : ins_)
                if (m.op == OpExecutionMode && m.fwd[0] == in.fwd[0] && m.lits[0] == ModeOriginUpperLeft) upperLeft = true;
            if (model == (std::uint32_t)ExecModel::Fragment && !upperLeft) return Fail(i, "a fragment entry point without OriginUpperLeft (Vulkan)");
            if (model == (std::uint32_t)ExecModel::GLCompute) {
                int sizes = 0;
                for (const Ins& m : ins_)
                    if (m.op == OpExecutionMode && m.fwd[0] == in.fwd[0] && m.lits[0] == ModeLocalSize) {
                        ++sizes;
                        if (m.lits.size() != 4 || m.lits[1] == 0 || m.lits[2] == 0 || m.lits[3] == 0) return Fail(i, "a LocalSize needs three sizes of at least 1");
                    }
                if (sizes != 1) return Fail(i, "a compute entry point needs one LocalSize execution mode");
            }
            entryFns.insert(in.fwd[0]);
            if (info_) info_->stage = (ExecModel)model;
        }
        if (count == 0) return Fail(0, "no entry point");
        for (std::size_t i = 0; i < ins_.size(); ++i) {
            const Ins& in = ins_[i];
            if (in.op != OpExecutionMode) continue;
            if (!entryFns.count(in.fwd[0])) return Fail(i, "an execution mode for something that is not an entry point");
            const bool known = (in.lits[0] == ModeOriginUpperLeft && in.lits.size() == 1) || (in.lits[0] == ModeLocalSize && in.lits.size() == 4);
            if (!known) return Fail(i, "an execution mode our checker does not know");
        }
        return true;
    }
};

} // namespace

std::string Validate(const std::vector<std::uint32_t>& words, ModuleInfo* info) {
    if (info) *info = ModuleInfo{};
    Checker c(words, info);
    return c.Run();
}

std::string Disassemble(const std::vector<std::uint32_t>& w) {
    std::string o;
    if (w.size() < 5) return "; not a module\n";
    char b[96];
    std::snprintf(b, sizeof b, "; SPIR-V %u.%u, bound %u\n", (w[1] >> 16) & 0xFF, (w[1] >> 8) & 0xFF, w[3]);
    o += b;
    std::size_t at = 5;
    while (at < w.size()) {
        const std::uint32_t wc = w[at] >> 16, op = w[at] & 0xFFFFu;
        if (wc == 0 || at + wc > w.size()) { o += "; bad word count\n"; break; }
        const OpInfo* oi = FindOp(op);
        std::size_t p = at + 1;
        const std::size_t end = at + wc;
        std::string line;
        if (!oi) {
            std::snprintf(b, sizeof b, "Op%u", op);
            line = b;
            for (; p < end; ++p) { std::snprintf(b, sizeof b, " %u", w[p]); line += b; }
        } else {
            std::string type;
            if (oi->hasType && p < end) { std::snprintf(b, sizeof b, " %%%u", w[p++]); type = b; }
            if (oi->hasResult && p < end) { std::snprintf(b, sizeof b, "%%%u = ", w[p++]); line = b; }
            line += oi->name;
            line += type;
            for (const char* f = oi->fmt; *f && p < end; ++f) {
                const bool rest = *f == 'I' || *f == 'F' || *f == 'L';
                do {
                    if (*f == 's') {
                        std::string s; bool term = false;
                        while (p < end && !term) {
                            const std::uint32_t v = w[p++];
                            for (int k = 0; k < 4 && !term; ++k) { const char c = (char)((v >> (8 * k)) & 0xFF); if (c == 0) term = true; else s += c; }
                        }
                        line += " \"" + s + "\"";
                    } else if (*f == 'l' || *f == 'L') {
                        std::snprintf(b, sizeof b, " %u", w[p++]); line += b;
                    } else {
                        std::snprintf(b, sizeof b, " %%%u", w[p++]); line += b;
                    }
                } while (rest && p < end);
            }
        }
        o += line + "\n";
        at = end;
    }
    return o;
}

} // namespace spirv
} // namespace okay
