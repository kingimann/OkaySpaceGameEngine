// OkayConsole system services: no host outside Windows (SystemHost.hpp). Every model works without one. Our own code.
#include "okayconsole/system/SystemHost.hpp"

namespace okayconsole::sys {

std::unique_ptr<SystemHost> MakeHostSystem() { return nullptr; }

}  // namespace okayconsole::sys
