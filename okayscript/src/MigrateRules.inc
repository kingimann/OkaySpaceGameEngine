R"OKAYMIGRATE(
# OkayScript's migration rules: the one copy of the old names and their new names.
#
# Read by scripts/okayscript_migrate_types.py (the repository's own migration) and by `okayscript migrate`
# (okayscript/src/Migrate.cpp, which includes this file as one string, so the program needs no file at run time).
# The first and the last line are what lets C++ include it; the readers skip them. Edit the rules here only.
#
# Format: `[section]` starts a table; `old = new` is one renaming; any other line is a list of words. `#` starts a comment.
# Written for OkayScript (docs/wiki/okayscript/Cpp-to-OkayScript-Migration-Guide.md); our own rules, not taken from
# any other tool.

# Step 1: the C++-style type names (owner, 2026-12-04).
[types]
i8 = signed char
i16 = short
i32 = int
i64 = long
u8 = unsigned char
u16 = unsigned short
u32 = unsigned int
u64 = unsigned long
f32 = float
f64 = double
str = string_view
String = string
isize = long
usize = unsigned long
sbyte = signed char
byte = unsigned char
ushort = unsigned short
uint = unsigned int
ulong = unsigned long

# The old names that can only mean a type, so they are rewritten in comments and messages too.
[prose_types]
i8 i16 i32 i64 u8 u16 u32 u64 f32 f64 isize usize

# Step 2: declarations. Words that never start a type where a result type goes.
[not_a_type]
return new throw else case await yield delete goto in is as not import module using namespace const var if while for
foreach switch match do try catch finally break continue function when spawn typeof struct class enum interface extend
event operator constructor destructor repeat until print

# Words a script file accepted where a result type goes that are not types: `func on_start() { }` has no result.
[not_result]
func def fn

# Words a script file's statement starts with, never a function's name: `foreach (x in xs) { .. }`.
[bare_not]
foreach switch lock using fixed checked unchecked repeat until print super this base sizeof nameof default

# Words in front of a declaration that stay in front of it.
[modifiers]
public private protected internal static unsafe override virtual abstract sealed async extern readonly

# Step 3: the library's modules are okay.*, not std.* (the planned ones too; std.x is "any module x" in prose).
[library_modules]
core math mem text thread sync collections fs os arch dynamic dylib io net async json time crypto ffi x

# Step 4: math.WrappingAdd/Sub/Mul(a, b) are the operators.
[wrapping]
Add = +%
Sub = -%
Mul = *%

# Step 5: okay.math's F32 names (math.SinF32 -> math.Sin) and constants (math.PI_F32 -> math.PI).
[math_functions]
IsNan IsInf IsFinite Abs CopySign Min Max Clamp Trunc Ceil Round Fmod Hypot Sin Cos Tan Asin Acos Atan Atan2 Exp Exp2
Log Log2 Log10 Pow

[math_bits]
Bits FromBits

[math_constants]
PI TAU E INF NAN

# Step 7: okay.text's method names.
[text_renames]
find = Find
startsWith = StartsWith
endsWith = EndsWith

# Step 9: visibility (owner point 3, design note 74). A member with no word is private to its type; the native compiler
# lists the declarations a use needs made visible. The words, narrowest first: a word is only replaced by a wider one.
[visibility]
private internal public

# The errors for the old forms. A file (or a Markdown block) that names one is a test of the refused form: the step
# that would remove that form leaves it as it is written.
[refused]
declarations = OS2100 OS2101
modules = OS2102
wrapping = OS2109
maths = OS2120
text = OS2153
visibility = OS2190 OS2192

# A file that holds these words is left as it is written by the steps that would remove its old forms.
[keep]
okayscript-migrate: keep
)OKAYMIGRATE"
