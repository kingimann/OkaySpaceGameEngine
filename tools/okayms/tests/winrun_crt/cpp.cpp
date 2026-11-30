// okay-winrun test program (tools/okayms/tests/test_winrun_crt.cpp): a MinGW g++ program (iostream, strings, files), compared with Wine.
#include <iostream>
#include <iomanip>
#include <sstream>
#include <fstream>
#include <string>
#include <vector>
#include <map>
#include <algorithm>
#include <cmath>
#include <cstdio>
int main(int argc, char** argv) {
    std::vector<std::string> words = {"pear", "apple", "fig", "banana"};
    std::sort(words.begin(), words.end());
    for (const auto& w : words) std::cout << w << ' ';
    std::cout << '\n';
    std::map<std::string, int> counts;
    for (const char* s : {"a", "b", "a", "c", "a"}) ++counts[s];
    for (const auto& kv : counts) std::cout << kv.first << '=' << kv.second << ';';
    std::cout << std::endl;
    std::cout << std::fixed << std::setprecision(3) << 3.14159265 << ' ' << std::scientific << 12345.678 << ' ' << std::defaultfloat << 0.1 << '\n';
    std::cout << std::hex << 255 << ' ' << std::oct << 8 << std::dec << ' ' << std::setw(6) << std::setfill('*') << 42 << '\n';
    std::cout << std::sqrt(2.0) << ' ' << std::pow(2.0, 10) << ' ' << std::sin(1.0) << ' ' << std::atan2(1.0, 2.0) << '\n';
    std::ostringstream os; os << "x=" << 12 << ",y=" << 3.5; std::cout << os.str() << '\n';
    std::istringstream is("10 20 30"); int a, b, c; is >> a >> b >> c; std::cout << a + b + c << '\n';
    { std::ofstream out("cpptest.txt"); out << "line one\nline two\n" << 99 << '\n'; }
    { std::ifstream in("cpptest.txt"); std::string line; int n = 0; while (std::getline(in, line)) std::cout << ++n << ':' << line << '\n'; }
    { std::ifstream in("cpptest.txt", std::ios::binary); in.seekg(0, std::ios::end); std::cout << "size=" << in.tellg() << '\n'; }
    std::remove("cpptest.txt");
    std::cerr << "cerr line\n";
    std::string s = "Hello"; s += ", world"; std::cout << s.size() << ' ' << s.substr(7) << ' ' << s.find("world") << '\n';
    std::cout << std::stoi("123") + 1 << ' ' << std::to_string(2.5) << ' ' << std::stod("1e3") << '\n';
    std::printf("printf %5.2f %s %d\n", 2.345, "mix", argc);
    return static_cast<int>(words.size());
}
