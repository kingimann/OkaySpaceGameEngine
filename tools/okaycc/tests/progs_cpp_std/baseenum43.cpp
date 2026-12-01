// An enumerator of a base class named bare in a derived class: in a static data member's initializer and in a member
// function ([class.member.lookup] p1, [basic.lookup.unqual] p7). Round 43: engine/include/okay/Components/
// VehicleControlScheme.hpp's `static constexpr Result Driver = Tap;` in a class derived from okay::TapHold did not compile.
#include <cstdio>
namespace okay { struct TapHold { enum Result { None, Tap, Hold }; Result last = None; }; }
struct EnterHold : okay::TapHold {
  static constexpr Result Driver = Tap, Passenger = Hold;
  int Pick(bool b) const { return b ? Tap : Hold; }
};
int main() { EnterHold e; std::printf("%d %d %d %d\n", (int)EnterHold::Driver, (int)EnterHold::Passenger, e.Pick(true), e.Pick(false)); return 0; }
