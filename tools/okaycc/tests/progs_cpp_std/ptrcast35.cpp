// std::dynamic_pointer_cast, const_pointer_cast and std::addressof ([util.smartptr.shared.cast],
// [specialized.addressof]; round 35: Scripting/OkayScriptVM_Tween.cpp, Core/Jobs.hpp).
#include <cstdio>
#include <memory>
struct Tween { virtual ~Tween() { printf("~Tween\n"); } virtual int Kind() const { return 1; } };
struct TweenSequence : Tween { int steps = 3; int Kind() const override { return 2; } };
int main() {
  std::shared_ptr<Tween> a = std::make_shared<TweenSequence>();
  std::shared_ptr<Tween> b = std::make_shared<Tween>();
  auto sa = std::dynamic_pointer_cast<TweenSequence>(a);
  auto sb = std::dynamic_pointer_cast<TweenSequence>(b);
  printf("%d %d %ld %d\n", sa != nullptr, sb == nullptr, a.use_count(), sa ? sa->steps : -1);
  std::shared_ptr<const Tween> c = a;
  std::shared_ptr<Tween> d = std::const_pointer_cast<Tween>(c);
  printf("%d %ld\n", d->Kind(), a.use_count());
  int x = 5;
  int *px = std::addressof(x);
  *px = 9;
  printf("%d\n", x);
  return 0;
}
