// (*v.AsMap())[k]: an index on the object a call's class operator* returns (round 35; the
// OkayScript VM files: "operand is not a pointer").
#include <memory>
#include <map>
#include <string>
#include <cstdio>
struct V {
  std::shared_ptr<std::map<std::string,int>> m;
  std::shared_ptr<std::map<std::string,int>> AsMap() const { return m; }
};
int main() {
  V v; v.m = std::make_shared<std::map<std::string,int>>();
  std::string k = "a";
  (*v.AsMap())[k] = 5;
  (*v.AsMap())["b"] = 7;
  int x = (*v.AsMap())[k];
  printf("%d %d %d\n", x, (int)v.m->size(), (*v.AsMap())["b"]);
  return 0;
}
