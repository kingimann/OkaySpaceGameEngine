// <regex> ([re]), the ECMAScript grammar: regex_match, regex_search, smatch with prefix and suffix,
// sregex_iterator, regex_replace, icase, lazy quantifiers, back-references, classes. Round 44 (the
// header did not exist; five engine tests include it).
#include <cstdio>
#include <regex>
#include <set>
#include <string>
static void show(const char *what, bool ok, const std::smatch &m) {
    std::printf("%s %d", what, ok);
    for (unsigned long i = 0; ok && i < m.size(); ++i) std::printf(" [%s|%d]", m[i].str().c_str(), (int)m[i].matched);
    std::printf("\n");
}
int main() {
    std::smatch m;
    std::string tx;
    const std::regex typed("^\\s+(?:char|int|float|bool|std::string|std::vector<[A-Za-z]+>)\\s+(.*)$");
    std::string line = "    std::vector<Item> items, more;";
    show("typed", std::regex_match(line, m, typed), m);
    std::string bad = "int x;";
    show("typed2", std::regex_match(bad, m, typed), m);
    const std::regex ident("([A-Za-z_][A-Za-z0-9_]*)");
    std::string cur = "  = 3, name_2";
    show("ident", std::regex_search(cur, m, ident), m);
    std::printf("prefix '%s' suffix '%s' pos %ld len %ld\n", m.prefix().str().c_str(), m.suffix().str().c_str(), m.position(1),
                m.length(1));
    std::set<std::string> out;
    out.insert(m[1]);
    std::printf("set %s\n", out.begin()->c_str());
    const std::regex iso("\"([0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}Z)\"");
    std::string rest = "{\"a\":\"2024-01-02T03:04:05Z\",\"b\":\"x\",\"c\":\"2099-12-31T23:59:59Z\"}";
    std::string acc;
    while (std::regex_search(rest, m, iso)) {
        acc += m.prefix().str() + "<T " + m[1].str() + ">";
        rest = m.suffix().str();
    }
    acc += rest;
    std::printf("%s\n", acc.c_str());
    const std::regex ere("\\{\"([^\"]+)\",\\s+&E::\\w+\\}");
    std::string es = "{\"Move\", &E::Move}, {\"Jump\",   &E::Jump}, {\"bad\" &E::x}";
    for (std::sregex_iterator it(es.begin(), es.end(), ere), end; it != end; ++it) std::printf("it %s\n", (*it)[1].str().c_str());
    std::printf("replace %s\n", std::regex_replace(std::string("a1b22c333"), std::regex("[0-9]+"), "<$&>").c_str());
    std::printf("swap %s\n", std::regex_replace(std::string("key=value; k2=v2"), std::regex("(\\w+)=(\\w+)"), "$2:$1").c_str());
    show("icase", std::regex_search(tx = std::string("Hello WORLD"), m, std::regex("world", std::regex::icase)), m);
    show("lazy", std::regex_search(tx = std::string("<a><b>"), m, std::regex("<(.+?)>")), m);
    show("greedy", std::regex_search(tx = std::string("<a><b>"), m, std::regex("<(.+)>")), m);
    show("backref", std::regex_search(tx = std::string("xyzabcabcq"), m, std::regex("(abc)\\1")), m);
    show("alt", std::regex_match(tx = std::string("cat"), m, std::regex("dog|ca(t|r)")), m);
    show("opt", std::regex_match(tx = std::string("color"), m, std::regex("colou?r")), m);
    show("range", std::regex_match(tx = std::string("aaaa"), m, std::regex("a{2,3}")), m);
    show("range2", std::regex_match(tx = std::string("aaa"), m, std::regex("(a{2,3})")), m);
    show("word", std::regex_search(tx = std::string("an apple pie"), m, std::regex("\\bp\\w*")), m);
    show("neg", std::regex_search(tx = std::string("abc123def"), m, std::regex("[^a-z]+")), m);
    show("unmatched", std::regex_match(tx = std::string("ac"), m, std::regex("a(b)?c")), m);
    std::printf("plain %d %d\n", std::regex_search("find the 42", std::regex("\\d+")), std::regex_match("abc", std::regex("a.c")));
    try {
        std::regex broken("(abc");
        std::printf("no error\n");
    } catch (const std::regex_error &e) {
        std::printf("regex_error %d\n", e.code() == std::regex_constants::error_paren);
    }
    return 0;
}
