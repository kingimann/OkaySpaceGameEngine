// Windows command-line quoting and splitting (CommandLine.hpp says which documentation it follows). Our own code.
#include "okayinstall/win/CommandLine.hpp"

namespace okayinstall::win {

std::string QuoteArg(const std::string& arg) {
    if (!arg.empty() && arg.find_first_of(" \t\n\v\"") == std::string::npos) return arg;
    std::string out = "\"";
    std::size_t slashes = 0;
    for (char c : arg) {
        if (c == '\\') { ++slashes; continue; }
        if (c == '"') {
            out.append(slashes * 2 + 1, '\\');   // the backslashes doubled, then one to make the quote literal
            out += '"';
        } else {
            out.append(slashes, '\\');           // not before a quote: literal
            out += c;
        }
        slashes = 0;
    }
    out.append(slashes * 2, '\\');               // before the closing quote: doubled
    out += '"';
    return out;
}

std::string QuoteProgram(const std::string& program) {
    if (program.empty() || program.find('"') != std::string::npos) return {};
    return "\"" + program + "\"";
}

std::string JoinArgs(const std::vector<std::string>& args) {
    std::string out;
    for (const std::string& a : args) {
        if (!out.empty()) out += ' ';
        out += QuoteArg(a);
    }
    return out;
}

std::string JoinCommandLine(const std::string& program, const std::vector<std::string>& args) {
    const std::string p = QuoteProgram(program);
    if (p.empty()) return {};
    const std::string rest = JoinArgs(args);
    return rest.empty() ? p : p + " " + rest;
}

std::vector<std::string> ParseCommandLine(const std::string& line) {
    std::vector<std::string> out;
    std::size_t i = 0;
    const std::size_t n = line.size();
    // The program name: quoted or up to white space, no escapes.
    std::string prog;
    if (i < n && line[i] == '"') {
        ++i;
        while (i < n && line[i] != '"') prog += line[i++];
        if (i < n) ++i;
    } else {
        while (i < n && line[i] != ' ' && line[i] != '\t') prog += line[i++];
    }
    out.push_back(prog);
    for (;;) {
        while (i < n && (line[i] == ' ' || line[i] == '\t')) ++i;
        if (i >= n) break;
        std::string arg;
        bool quoted = false;
        while (i < n) {
            const char c = line[i];
            if (!quoted && (c == ' ' || c == '\t')) break;
            if (c == '\\') {
                std::size_t k = 0;
                while (i < n && line[i] == '\\') { ++k; ++i; }
                if (i < n && line[i] == '"') {
                    arg.append(k / 2, '\\');
                    if (k % 2) { arg += '"'; ++i; }
                } else {
                    arg.append(k, '\\');
                }
                continue;
            }
            if (c == '"') {
                // A doubled quote inside a quoted part is one literal quote (Microsoft's rule for "" since 2008).
                if (quoted && i + 1 < n && line[i + 1] == '"') { arg += '"'; i += 2; continue; }
                quoted = !quoted;
                ++i;
                continue;
            }
            arg += c;
            ++i;
        }
        out.push_back(arg);
    }
    return out;
}

}  // namespace okayinstall::win
