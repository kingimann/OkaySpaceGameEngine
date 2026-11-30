// N::C::e with C brought into N by a using-declaration ([namespace.udecl] p1), C::Alias::type as
// the return type of a member defined outside its class ([class.qual]), a function N::f called
// beside a class f of another namespace ([basic.lookup.qual] p1).
#include <cstdio>
#include <map>
namespace og { namespace json {
struct Value { enum Kind { Null, Bool, Object } kind = Null; };
} }
namespace okay {
struct Rollback { int n = 0; };
namespace detail {
using og::json::Value;
inline int K(const Value &v) { return v.kind == Value::Object ? 1 : 0; }
inline int Rollback(int a, int b) { return a * b; }
}
inline int Count(const og::json::Value &o) { return o.kind != detail::Value::Object ? 10 : 20; }
class Relay {
public:
    using PeerMap = std::map<int, int>;
    PeerMap peers{{1, 10}, {2, 20}, {3, 30}};
    PeerMap::iterator Remove(PeerMap::iterator it);
};
Relay::PeerMap::iterator Relay::Remove(PeerMap::iterator it) { return peers.erase(it); }
}
int main() {
    og::json::Value v;
    v.kind = og::json::Value::Object;
    okay::Relay r;
    auto next = r.Remove(r.peers.find(2));
    std::printf("%d %d %d %d %d\n", okay::detail::K(v), okay::Count(v), next->first, (int)r.peers.size(),
                okay::detail::Rollback(6, 7));
    return 0;
}
