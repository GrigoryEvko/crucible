// A payload of a class of the user that holds a std::move_only_function as a
// private member.  The walk reads each member of the class, so it reaches the
// function wrapper and refuses the payload.

#include <fixy/session/Flow.h>

#include <functional>

namespace sess = ::fixy::session;

namespace {
class Job {
    int priority_ = 0;
    std::move_only_function<void()> run_{};
};
}  // namespace

int main() {
    using Delta = sess::payload_perm_delta<Job>;
    return static_cast<int>(sizeof(typename Delta::sender_requires));
}
