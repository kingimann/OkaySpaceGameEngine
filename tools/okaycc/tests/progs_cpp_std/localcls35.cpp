// Two functions each with a local class Cand: the second, tagged apart, is still Cand in its own
// block (round 35; Physics/Physics2D.cpp: std::vector<Cand> "expected a type").
#include <cstdio>
#include <vector>
#include <algorithm>
int one() {
  struct Cand { int c; float t0, t1; };
  std::vector<Cand> cands;
  cands.push_back({1, 2.0f, 3.0f});
  cands.push_back({2, 1.0f, 3.0f});
  std::sort(cands.begin(), cands.end(), [](const Cand &a, const Cand &b) { return a.t0 < b.t0; });
  return cands[0].c;
}
int two() {
  struct Cand { int c; float t0, t1; double extra; };
  std::vector<Cand> cands;
  cands.push_back({7, 2.0f, 3.0f, 0.5});
  return cands[0].c + (int)sizeof(Cand);
}
int main() { printf("%d %d\n", one(), two()); return 0; }
