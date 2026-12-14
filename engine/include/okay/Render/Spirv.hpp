#pragma once
// ---------------------------------------------------------------------------
// SPIR-V: the binary shader form Vulkan takes. Three parts, all ours:
//
//   Module     builds one shader module (one entry point) instruction by instruction: types and
//              constants are made once and shared, functions are written block by block, and
//              Finish() lays the sections out in the order the specification requires. OkayShader's
//              SPIR-V output (OkayShader.hpp, Compiled::spirvPass / spirvSurface) and the RHI's
//              hand-built stages (RHI/SpirvStage.hpp) are written with it.
//   Validate   our own structural checker of a module: the header, instruction sizes, the logical
//              layout (section order), every <id> below the bound, defined once and defined before
//              it is used where the rules require it, types well formed and not repeated, the
//              operand types of the instructions we emit, decorations (Block, Offset, MatrixStride,
//              Location, BuiltIn, DescriptorSet, Binding), entry points and their interfaces,
//              execution modes, capabilities, and the block structure of functions (labels,
//              terminators, merge instructions). It knows the instructions in kOps below and
//              refuses any other: a module it passes uses nothing it has not checked.
//   Disassemble   a module as text, one instruction per line (`%5 = OpTypeFloat 32`), for tests and
//              error messages.
//
// The version written is SPIR-V 1.0 (what Vulkan 1.0 takes), Shader capability, GLSL.std.450
// extended instructions, the Logical addressing model and the GLSL450 memory model.
//
// Written by us from the SPIR-V specification (Khronos, "SPIR-V Specification", unified edition:
// 2.3 physical layout, 2.4 logical layout, 2.16 validation rules, 3 binary form: the enumerants and
// the opcode numbers, 3.32 instructions) and the GLSL.std.450 extended instruction set
// specification (the instruction numbers). No code, header or table from SPIRV-Tools, glslang,
// shaderc or any other project; nothing was downloaded. Validation rules that come from the
// Vulkan specification's "Shader Interfaces" chapter (Offset on every Block member, MatrixStride on
// matrices, OriginUpperLeft) are marked "Vulkan" below.
// ---------------------------------------------------------------------------
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace okay {
namespace spirv {

using Id = std::uint32_t;

constexpr std::uint32_t kMagic = 0x07230203u;
constexpr std::uint32_t kVersion10 = 0x00010000u;

// ---- Enumerants used here (SPIR-V specification, section 3) ----
enum class ExecModel : std::uint32_t { Vertex = 0, Fragment = 4, GLCompute = 5 };
enum StorageClass : std::uint32_t { UniformConstant = 0, Input = 1, Uniform = 2, Output = 3, Private = 6, Function = 7, PushConstant = 9 };
enum Decoration : std::uint32_t {
    DecBlock = 2, DecBufferBlock = 3, DecRowMajor = 4, DecColMajor = 5, DecArrayStride = 6, DecMatrixStride = 7, DecBuiltIn = 11,
    DecNoPerspective = 13, DecFlat = 14, DecNonWritable = 24, DecNonReadable = 25, DecLocation = 30, DecBinding = 33, DecDescriptorSet = 34, DecOffset = 35
};
enum BuiltIn : std::uint32_t { BuiltInPosition = 0, BuiltInFragCoord = 15, BuiltInGlobalInvocationId = 28, BuiltInVertexIndex = 42, BuiltInInstanceIndex = 43 };
enum Capability : std::uint32_t { CapMatrix = 0, CapShader = 1 };
enum ExecMode : std::uint32_t { ModeOriginUpperLeft = 7, ModeLocalSize = 17 };

// ---- Opcodes (section 3.32; only the ones this code writes or checks) ----
enum Op : std::uint16_t {
    OpNop = 0, OpUndef = 1, OpSource = 3, OpName = 5, OpMemberName = 6, OpExtInstImport = 11, OpExtInst = 12,
    OpMemoryModel = 14, OpEntryPoint = 15, OpExecutionMode = 16, OpCapability = 17,
    OpTypeVoid = 19, OpTypeBool = 20, OpTypeInt = 21, OpTypeFloat = 22, OpTypeVector = 23, OpTypeMatrix = 24, OpTypeImage = 25,
    OpTypeSampler = 26, OpTypeSampledImage = 27, OpTypeArray = 28, OpTypeRuntimeArray = 29, OpTypeStruct = 30, OpTypePointer = 32, OpTypeFunction = 33,
    OpConstantTrue = 41, OpConstantFalse = 42, OpConstant = 43, OpConstantComposite = 44,
    OpFunction = 54, OpFunctionParameter = 55, OpFunctionEnd = 56, OpFunctionCall = 57,
    OpVariable = 59, OpLoad = 61, OpStore = 62, OpAccessChain = 65,
    OpDecorate = 71, OpMemberDecorate = 72,
    OpVectorShuffle = 79, OpCompositeConstruct = 80, OpCompositeExtract = 81, OpCompositeInsert = 82,
    OpSampledImage = 86, OpImageSampleImplicitLod = 87, OpImageSampleExplicitLod = 88, OpImageSampleDrefExplicitLod = 89,
    OpConvertFToU = 109, OpConvertFToS = 110, OpConvertSToF = 111, OpConvertUToF = 112, OpBitcast = 124,
    OpFNegate = 127, OpIAdd = 128, OpFAdd = 129, OpFSub = 131, OpIMul = 132, OpFMul = 133, OpFDiv = 136,
    OpVectorTimesScalar = 142, OpMatrixTimesVector = 145, OpMatrixTimesMatrix = 146, OpDot = 148,
    OpLogicalEqual = 164, OpLogicalNotEqual = 165, OpLogicalOr = 166, OpLogicalAnd = 167, OpLogicalNot = 168, OpSelect = 169,
    OpSLessThan = 177,
    OpFOrdEqual = 180, OpFUnordNotEqual = 183, OpFOrdLessThan = 184, OpFOrdGreaterThan = 186, OpFOrdLessThanEqual = 188,
    OpFOrdGreaterThanEqual = 190,
    OpAtomicIAdd = 234,
    OpLoopMerge = 246, OpSelectionMerge = 247, OpLabel = 248, OpBranch = 249, OpBranchConditional = 250, OpKill = 252,
    OpReturn = 253, OpReturnValue = 254, OpUnreachable = 255
};

/// GLSL.std.450 extended instructions (the GLSL.std.450 specification's numbers).
enum Glsl : std::uint32_t {
    GlslFAbs = 4, GlslFSign = 6, GlslFloor = 8, GlslCeil = 9, GlslFract = 10, GlslRadians = 11, GlslDegrees = 12,
    GlslSin = 13, GlslCos = 14, GlslTan = 15, GlslAsin = 16, GlslAcos = 17, GlslAtan = 18, GlslAtan2 = 25, GlslPow = 26,
    GlslExp = 27, GlslLog = 28, GlslExp2 = 29, GlslLog2 = 30, GlslSqrt = 31, GlslFMin = 37, GlslFMax = 40, GlslFClamp = 43,
    GlslSClamp = 45,
    GlslFMix = 46, GlslStep = 48, GlslSmoothStep = 49, GlslLength = 66, GlslDistance = 67, GlslCross = 68, GlslNormalize = 69,
    GlslReflect = 71
};

/// The RHI's Vulkan binding rule (docs/rendering/rhi.md "Vulkan"), shared by OkayShader's SPIR-V output and the RHI's
/// hand-built stages: everything in descriptor set 0; the uniform block at binding 0; texture slot i at binding 1 + i, a
/// combined image and sampler (the RHI binds a texture and its sampler together).
constexpr std::uint32_t kRhiSet = 0, kRhiUniformBinding = 0, kRhiFirstTextureBinding = 1;

/// The name of an opcode ("OpTypeFloat"), or "" for one this code does not know.
const char* OpcodeName(std::uint32_t op);

// ---- The builder ----
/// The member kinds of a uniform block (the RHI's UniformType, without depending on the RHI).
enum class MemberType : std::uint8_t { Float, Vec2, Vec3, Vec4, Mat4, Int };
struct BlockMember {
    std::string name;
    MemberType type = MemberType::Float;
    std::uint32_t offset = 0;
    /// 0: one value. n > 0: an array of n values (Vec4 or Mat4 only), ArrayStride 16 (Vec4) or 64 (Mat4), the std140 rule.
    std::uint32_t count = 0;
};

class Module {
public:
    explicit Module(ExecModel stage);

    ExecModel Stage() const { return m_stage; }
    Id NewId() { return m_bound++; }

    // Types (each made once; asking again returns the same id).
    Id TVoid();
    Id TBool();
    Id TFloat();
    Id TInt();                                   ///< 32-bit signed
    Id TUInt();                                  ///< 32-bit unsigned (compute: buffer indexes, draw commands)
    Id TUVec(int n);                             ///< n = 1 gives uint
    Id TVec(int n);                              ///< n = 1 gives float
    Id TBVec(int n);                             ///< n = 1 gives bool
    Id TMat4();                                  ///< 4 columns of vec4
    Id TPtr(StorageClass sc, Id pointee);
    Id TFn(Id ret);                              ///< a function taking nothing
    Id TSampledImage2D();                        ///< a sampled 2D float image (a combined image and sampler)
    Id TImage2D(bool depth = false, bool cube = false);   ///< a 2D float image that is sampled (the image of TSampledImage2D); depth: a Depth image (compare sampling); cube: Dim Cube (sampled with a direction)
    Id TSampler();                               ///< a sampler (separate from its image: bgfx's Vulkan binding model)
    /// An array of `n` `elem` with ArrayStride `stride` (made once per element, length and stride).
    Id TArray(Id elem, std::uint32_t n, std::uint32_t stride);
    Id TStruct(const std::vector<Id>& members);  ///< never shared (decorated per use)
    /// Components of a float / bool scalar or vector type (1..4), 0 for anything else.
    int Width(Id type) const;
    bool IsBoolType(Id type) const;
    Id TypeOf(Id value) const;                   ///< result type of a value, 0 if unknown
    Id PointeeOf(Id ptrType) const;

    // Constants (each made once).
    Id CFloat(float v);
    Id CInt(std::int32_t v);
    Id CUInt(std::uint32_t v);
    Id CBool(bool v);
    Id CVec(const std::vector<float>& v);        ///< 1 value gives a float constant

    // Globals and debug / annotation instructions.
    Id GlobalVar(StorageClass sc, Id pointee, const char* name = nullptr);
    void Name(Id id, const std::string& name);
    void MemberName(Id structType, std::uint32_t member, const std::string& name);
    void Decorate(Id id, Decoration d, std::vector<std::uint32_t> literals = {});
    void MemberDecorate(Id structType, std::uint32_t member, Decoration d, std::vector<std::uint32_t> literals = {});
    /// A uniform block (Block struct, explicit offsets, column-major matrices with a 16-byte stride) at descriptor set
    /// `set`, binding `binding`. Returns the variable; member i is members[i].
    Id UniformBlock(const std::vector<BlockMember>& members, std::uint32_t set, std::uint32_t binding, const char* name);
    Id BlockMemberType(MemberType t);
    /// A sampled 2D image variable (UniformConstant) at `set`, `binding`.
    Id SampledImage(std::uint32_t set, std::uint32_t binding, const char* name);
    /// A separate 2D image variable / a sampler variable (UniformConstant) at `set`, `binding`.
    Id ImageVar(std::uint32_t set, std::uint32_t binding, const char* name, bool depth = false, bool cube = false);
    Id SamplerVar(std::uint32_t set, std::uint32_t binding, const char* name);
    Id Input(Id type, int location, const char* name);    ///< a stage input at `location`
    Id Output(Id type, int location, const char* name);   ///< a stage output at `location`
    Id BuiltInVar(StorageClass sc, Id type, BuiltIn b, const char* name);

    // The entry point: `main`, void, no parameters. Begin it, write blocks, End it.
    void BeginMain();
    void EndMain();                               ///< ends the current block with OpReturn when it is still open
    Id LocalVar(Id pointee, const char* name = nullptr);   ///< a Function variable (placed at the start of main)

    // Instructions inside main.
    Id Emit(Op op, Id resultType, const std::vector<std::uint32_t>& operands);   ///< with a result id
    void EmitVoid(Op op, const std::vector<std::uint32_t>& operands);            ///< without one
    Id Load(Id ptr);
    void Store(Id ptr, Id value);
    Id Member(Id blockVar, std::uint32_t member);          ///< load member `member` of a uniform block variable
    /// Load element `index` (a 32-bit int value) of array member `member` of a uniform block variable.
    Id MemberElement(Id blockVar, std::uint32_t member, Id index);
    Id Ext(Glsl inst, Id resultType, const std::vector<Id>& args);
    Id Extract(Id composite, std::uint32_t index);
    Id Shuffle(Id a, Id b, const std::vector<std::uint32_t>& comps);
    Id Construct(Id type, const std::vector<Id>& parts);
    Id Splat(Id scalar, int n);                              ///< n copies of a float or bool; n = 1 gives the scalar
    Id Bin(Op op, Id a, Id b);                               ///< a and b of the result type (FAdd, FSub, FMul, FDiv, logical)
    Id Cmp(Op op, Id a, Id b);                               ///< float / bool comparisons: bool (or a bool vector)
    Id Not(Id a);
    Id Neg(Id a);
    /// cond ? a : b. A scalar bool condition picking between vectors is widened to a bool vector (SPIR-V 1.0's rule).
    Id Select(Id cond, Id a, Id b);
    Id Sample(Id sampledImageVar, Id uv);                    ///< vec4: OpImageSampleImplicitLod (fragment stage only)
    Id MatTimesVec(Id m, Id v);
    Id MatTimesMat(Id a, Id b);
    /// vec4: a separate image and sampler combined (OpSampledImage), then sampled. lod = 0: implicit LOD (fragment
    /// stage only); else an explicit level of detail (the float value `lod`), allowed in every stage. `bias` (with lod 0):
    /// the implicit level moved by the float value `bias` (Image Operands: Bias; fragment stage only).
    Id SampleSeparate(Id imageVar, Id samplerVar, Id uv, Id lod = 0, Id bias = 0);
    /// float: a depth image (ImageVar with depth) and a sampler combined, then compared against `dref` at level 0
    /// (OpImageSampleDrefExplicitLod; the sampler's compare function decides, its filter blends), allowed in every stage.
    Id SampleCompare(Id imageVar, Id samplerVar, Id uv, Id dref);
    Id FloatToInt(Id f);                                     ///< OpConvertFToS (a float scalar to a 32-bit int)

    // Compute (GLCompute modules).
    /// The workgroup size (ExecutionMode LocalSize, written by Finish).
    void SetLocalSize(std::uint32_t x, std::uint32_t y, std::uint32_t z) { m_localSize[0] = x; m_localSize[1] = y; m_localSize[2] = z; }
    /// A storage buffer of `elem` elements (vec4 or uvec4) in SPIR-V 1.0's form: a BufferBlock struct whose one member
    /// is a runtime array (ArrayStride 16), a Uniform variable at `set`, `binding`. NonWritable / NonReadable on the
    /// member for a read-only / write-only buffer.
    Id StorageBuffer(std::uint32_t set, std::uint32_t binding, Id elem, bool readOnly, bool writeOnly, const char* name);
    /// A pointer to element `index` (a uint value) of a StorageBuffer variable, for Load / Store.
    Id BufferElement(Id bufferVar, Id index);
    /// A pointer to component `comp` of element `index` (a uint value) of a StorageBuffer variable of vectors.
    Id BufferComponent(Id bufferVar, Id index, std::uint32_t comp);
    /// OpAtomicIAdd of 1 at `ptr` (an unsigned int in a buffer), Device scope, relaxed: the value before.
    Id AtomicAddOne(Id ptr);

    // Structured control flow.
    Id NewLabel() { return NewId(); }
    /// OpLabel. When the previous block is still open (no terminator yet) it is ended first with a branch here.
    void StartBlock(Id label);
    void Branch(Id target);
    void BranchIf(Id cond, Id ifTrue, Id ifFalse);
    void SelectionMerge(Id merge);
    void LoopMerge(Id merge, Id cont);
    void Kill();                                             ///< discard (fragment stage)
    bool BlockOpen() const { return m_inBlock; }

    /// The interface variables of the entry point (every Input / Output variable made so far) and the execution mode
    /// (fragment: OriginUpperLeft, Vulkan's rule). The words of the module.
    std::vector<std::uint32_t> Finish();

private:
    Id Type(const std::vector<std::uint32_t>& key, Op op, const std::vector<std::uint32_t>& operands);
    Id Constant(const std::vector<std::uint32_t>& key, Op op, Id type, const std::vector<std::uint32_t>& operands);
    static void Put(std::vector<std::uint32_t>& sec, Op op, const std::vector<std::uint32_t>& operands);
    static void PutString(std::vector<std::uint32_t>& words, const std::string& s);

    ExecModel m_stage;
    Id m_bound = 1;
    Id m_glsl = 0;
    std::vector<std::uint32_t> m_debug, m_annot, m_globals, m_body, m_locals;
    std::map<std::vector<std::uint32_t>, Id> m_types, m_consts;
    struct TypeInfo { std::uint32_t op = 0; Id comp = 0; std::uint32_t count = 0; };
    // By id (ids are dense): what a type is, a value's type, a pointer type's pointee. Vectors, not maps: a module of a few
    // thousand words is written in well under a millisecond.
    std::vector<TypeInfo> m_typeInfo;
    std::vector<Id> m_valueType;
    std::vector<Id> m_pointee;
    std::map<Id, std::vector<Id>> m_structMembers;
    std::map<std::uint32_t, Id> m_floatConsts;   // float bits -> constant
    std::map<std::vector<std::uint32_t>, Id> m_arrays;   // {elem, n, stride} -> array type
    Id m_tVoid = 0, m_tBool = 0, m_tFloat = 0, m_tInt = 0, m_tUInt = 0, m_tVec[5] = {}, m_tBVec[5] = {}, m_tUVec[5] = {};
    std::uint32_t m_localSize[3] = {1, 1, 1};
    std::map<Id, Id> m_bufferElem;       // StorageBuffer variable -> its element type
    std::map<Id, bool> m_strideDone;     // runtime array types already given an ArrayStride
    template <class T> static T& At(std::vector<T>& v, Id id) { if (id >= v.size()) v.resize(id + 64); return v[id]; }
    std::vector<Id> m_interface;
    Id m_main = 0, m_mainType = 0;
    bool m_inBlock = false, m_firstBlock = false;
    std::size_t m_firstBlockAt = 0;      // where in m_body the first block's instructions start (locals go there)
};

// ---- Checking ----
/// What Validate learned about a module, for tests.
struct ModuleInfo {
    std::uint32_t version = 0, bound = 0, instructions = 0;
    ExecModel stage = ExecModel::Vertex;
    std::vector<int> inputLocations, outputLocations;   ///< Location of every Input / Output variable that has one
    std::vector<std::uint32_t> bindings;                ///< (set << 16) | binding of every Uniform / UniformConstant variable
    bool writesPosition = false;                        ///< a vertex module with an Output BuiltIn Position
};
/// Our structural check (see the top of this file). "" when the module passes, else the first problem, naming the
/// instruction's index and opcode.
std::string Validate(const std::vector<std::uint32_t>& words, ModuleInfo* info = nullptr);
/// The module as text, one instruction per line. Unknown opcodes print as "Op<number>".
std::string Disassemble(const std::vector<std::uint32_t>& words);

} // namespace spirv
} // namespace okay
