// Silent wrong code until round 35: a namespace-scope object built by __okay_init_ looked the names
// of its initializer up from the global namespace, so app::kName = Pick() called ::Pick.
#include <cstdio>
#include <string>
std::string Pick() { return "global"; }
struct Box {
  std::string s;
  Box(const std::string &v) : s(v) {}
};
namespace app {
std::string Pick() { return "app"; }
const std::string kName = Pick();
Box kBox(Pick());
}
int main() {
  printf("%s %s\n", app::kName.c_str(), app::kBox.s.c_str());
  return 0;
}
