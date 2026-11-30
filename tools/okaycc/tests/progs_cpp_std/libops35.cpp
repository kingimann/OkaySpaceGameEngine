// Comparisons the engine uses on library types (round 35): std::set ==, != and < (Core/
// AccessibilitySettings.cpp, Core/LocTable.cpp), std::pair >, <= and >= (AI/NavMesh.cpp's
// greater), and a duration made by subtracting two time points compared with milliseconds
// (Render/OkayShader.cpp).
#include <chrono>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include <algorithm>
struct Entry { std::chrono::steady_clock::time_point checked{}; int n = 0; };
std::map<std::string, Entry> &Files() { static std::map<std::string, Entry> f; return f; }
int main() {
  std::set<std::string> a = {"Sprint", "Aim"}, b = {"Aim", "Sprint"}, c = {"Aim", "Crouch"};
  printf("%d %d %d %d %d\n", a == b, a != c, c < a, a < c, std::set<std::string>() < a);
  std::pair<float, int> p{1.5f, 2}, q{1.5f, 3};
  printf("%d %d %d %d\n", p > q, p <= q, q >= p, p >= p);
  auto greater = [](const std::pair<float, int> &x, const std::pair<float, int> &y) { return x > y; };
  std::vector<std::pair<float, int>> v = {{1.0f, 1}, {3.0f, 0}, {2.0f, 5}, {3.0f, 2}};
  std::sort(v.begin(), v.end(), greater);
  for (auto &e : v) printf("(%g,%d)", e.first, e.second);
  printf("\n");
  Files()["a"].checked = std::chrono::steady_clock::now();
  auto it = Files().find("a");
  auto now = std::chrono::steady_clock::now();
  int recheckMs = 60000;
  if (it != Files().end() && now - it->second.checked < std::chrono::milliseconds(recheckMs)) printf("fresh\n");
  if (now - it->second.checked >= std::chrono::milliseconds(0)) printf("not negative\n");
  return 0;
}
