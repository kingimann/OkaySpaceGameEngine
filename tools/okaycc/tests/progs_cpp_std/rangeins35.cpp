// insert(first, last) of set, unordered_set, map and unordered_map ([associative.reqmts],
// [unord.req]; round 35, Physics/Physics2DEngine.inl: exists.insert(cols.begin(), cols.end())).
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <algorithm>
int main() {
  std::vector<int> v = {5, 3, 5, 9, 1};
  std::set<int> s;
  s.insert(v.begin(), v.end());
  s.insert(7);
  for (int x : s) printf("%d ", x);
  printf("\n");
  std::vector<const int *> addrs = {&v[0], &v[2], &v[2]};
  std::unordered_set<const int *> ptrs;
  ptrs.insert(addrs.begin(), addrs.end());
  printf("%d %d\n", (int)ptrs.size(), (int)ptrs.count(&v[2]));
  std::vector<std::pair<std::string, int>> kv = {{"b", 2}, {"a", 1}, {"b", 3}};
  std::map<std::string, int> m;
  m.insert(kv.begin(), kv.end());
  for (auto &e : m) printf("%s=%d ", e.first.c_str(), e.second);
  printf("\n");
  std::unordered_map<std::string, int> um;
  um.insert(m.begin(), m.end());
  printf("%d %d\n", (int)um.size(), um["b"]);
  return 0;
}
