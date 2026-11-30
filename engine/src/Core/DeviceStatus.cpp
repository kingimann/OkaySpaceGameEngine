// The device status the host feeds and scripts read (okay/Core/DeviceStatus.hpp). Written for this engine.
#include "okay/Core/DeviceStatus.hpp"

namespace okay::device {

namespace {
std::vector<Event>& Queue() { static std::vector<Event> q; return q; }
}  // namespace

Status& Current() { static Status s; return s; }

void Reset() {
    Current() = Status{};
    Queue().clear();
}

void Post(const std::string& name, const std::string& arg) {
    std::vector<Event>& q = Queue();
    if (q.size() >= 256) q.erase(q.begin());   // nobody is taking them: keep the newest
    q.push_back(Event{name, arg});
}

std::vector<Event> TakeEvents() {
    std::vector<Event> out;
    out.swap(Queue());
    return out;
}

} // namespace okay::device
