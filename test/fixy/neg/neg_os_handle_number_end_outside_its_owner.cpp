// The end of the number of a Handle is a private class of the Handle (the core
// of an owner of a number of fixy/os/Handle.h).  Code outside the Handle
// cannot name it, so it builds no core that closes a number of its choice at
// its end.

#include <fixy/os/Handle.h>

namespace os = fixy::os;

using File = os::Handle<os::kind::File, os::RightSet::read>;

int main() {
    File::Close::end_(3);
    return 0;
}
