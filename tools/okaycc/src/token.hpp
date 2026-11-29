#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace okaycc {

// The name of a source file, kept once (interned): every token and tree node names its file, and
// a copy of the path in each (a heap block per path longer than a short string) took more memory
// than the rest of a token. A FileName is one pointer to the one copy; two are equal when they
// point at the same one. It reads as a const std::string &.
class FileName {
public:
    FileName() = default;
    FileName(const std::string& s);  // NOLINT: implicit, as the std::string it replaces
    FileName(const char* s);         // NOLINT
    operator const std::string&() const { return *p_; }  // NOLINT
    const std::string& str() const { return *p_; }
    bool empty() const { return p_->empty(); }
    std::size_t size() const { return p_->size(); }
    const char* c_str() const { return p_->c_str(); }
    int compare(std::size_t pos, std::size_t n, const char* s) const { return p_->compare(pos, n, s); }
    int compare(std::size_t pos, std::size_t n, const std::string& s) const { return p_->compare(pos, n, s); }
    std::size_t rfind(char c, std::size_t pos = std::string::npos) const { return p_->rfind(c, pos); }
    std::size_t find(const char* s, std::size_t pos = 0) const { return p_->find(s, pos); }
    std::string substr(std::size_t pos, std::size_t n = std::string::npos) const { return p_->substr(pos, n); }
    friend bool operator==(const FileName& a, const FileName& b) { return a.p_ == b.p_; }
    friend bool operator!=(const FileName& a, const FileName& b) { return a.p_ != b.p_; }
    friend bool operator==(const FileName& a, const std::string& b) { return *a.p_ == b; }
    friend bool operator!=(const FileName& a, const std::string& b) { return *a.p_ != b; }
    friend bool operator==(const std::string& a, const FileName& b) { return a == *b.p_; }
    friend bool operator!=(const std::string& a, const FileName& b) { return a != *b.p_; }
    friend bool operator==(const FileName& a, const char* b) { return *a.p_ == b; }
    friend bool operator!=(const FileName& a, const char* b) { return *a.p_ != b; }
    friend std::string operator+(const std::string& a, const FileName& b) { return a + *b.p_; }
    friend std::string operator+(const FileName& a, const std::string& b) { return *a.p_ + b; }
    friend std::string operator+(const char* a, const FileName& b) { return a + *b.p_; }
    friend std::string operator+(const FileName& a, const char* b) { return *a.p_ + b; }
    friend bool operator<(const FileName& a, const FileName& b) { return *a.p_ < *b.p_; }

private:
    static const std::string* intern(const std::string& s);
    static const std::string* none();  // the empty name
    const std::string* p_ = none();
};

// A preprocessing token, plus a newline we keep so the preprocessor can see
// line boundaries (C17 6.10: a directive is a line that starts with #).
enum class Tok : unsigned {
    End,
    Newline,
    Ident,
    Keyword,
    Int,
    Float,
    CharLit,
    StringLit,
    Punct,
    Placemarker,  // empty macro argument next to ## (C17 6.10.3.3); not from the lexer
};

struct Token {
    Tok kind = Tok::End;
    std::string text;
    std::string decoded;    // string literal contents after escapes
    std::string rawInside;  // characters between the quotes, escapes not interpreted
    int line = 1;
    int column = 1;
    bool leadSpace = false;
    bool fromExpansion = false;
    FileName file;

    uint64_t uval = 0;
    bool isUnsigned = false;
    int longRank = 0;  // 0 none, 1 long, 2 long long
    int base = 10;

    double fval = 0;
    int floatRank = 0;  // 0 double, 1 float, 2 long double

    uint32_t charValue = 0;
    int litWidth = 1;  // 1 narrow or u8, 2 char16, 4 char32 / wide

    // Macro names that must not be expanded again (C17 6.10.3.4).
    std::vector<std::string> hide;

    bool isName() const { return kind == Tok::Ident || kind == Tok::Keyword; }
};

std::string formatToken(const Token& t);
bool isKeywordSpelling(const std::string& spelling);

}  // namespace okaycc
