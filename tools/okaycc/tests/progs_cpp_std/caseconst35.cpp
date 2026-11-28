// case K: with K a static constexpr member of the class, in member functions defined inside and
// outside it, also K = static_cast<char>(153), negative in a signed char ([stmt.label] p2,
// [expr.const]; round 35: Input/Input.cpp, Input::KeyName).
#include <cstdio>
#include <string>
class Input {
public:
  static constexpr char KeyShift = 16;
  static constexpr int KeyCtrl = 17;
  static std::string KeyName(char key);
  int Which(int k) const;
};
std::string Input::KeyName(char key) {
  switch (key) {
  case 0: return "None";
  case KeyShift: return "Shift";
  case KeyCtrl: return "Ctrl";
  default: return "?";
  }
}
int Input::Which(int k) const {
  switch (k) { case KeyShift: return 1; case KeyCtrl: return 2; }
  return 0;
}
int main1() {
  Input in;
  printf("%s %s %s %d\n", Input::KeyName(16).c_str(), Input::KeyName(17).c_str(), Input::KeyName(3).c_str(), in.Which(17));
  return 0;
}
struct In {
  static constexpr char KeyCmd = static_cast<char>(153);
  static constexpr char KeyAlt = (char)150;
  static int Inside(char k) { switch (k) { case KeyCmd: return 1; case KeyAlt: return 2; } return 0; }
  static int Outside(char k);
};
int In::Outside(char k) { switch (k) { case KeyCmd: return 1; case KeyAlt: return 2; } return 0; }
int main() {
  main1();
  char a[In::KeyAlt < 0 ? 3 : 5];
  printf("%d %d %d %d %d %d\n", In::Inside(In::KeyCmd), In::Inside((char)150), In::Outside(In::KeyCmd), In::Outside(In::KeyAlt), (int)In::KeyCmd, (int)sizeof(a));
  return 0;
}
