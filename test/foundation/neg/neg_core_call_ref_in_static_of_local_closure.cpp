// A function keeps a CallRef of a closure of its first call in a static
// local.  The closure lives in the frame of that call, so a later call runs a
// closure whose frame ended, and reads a parameter of the ended frame.  A
// CallRef holds an erased address, which is a borrow of its object, so the
// rule view-escape refuses the static local that holds the CallRef.

#include <foundation/core/CallRef.h>

namespace fc = ::foundation::core;

namespace {

[[nodiscard]] int read_first_value(int value) noexcept {
    auto read = [&value]() noexcept { return value; };
    static fc::CallRef<int() noexcept> kept_call{read};
    return kept_call();
}

}  // namespace

int main() {
    int const first = read_first_value(1);
    int const second = read_first_value(2);
    return first + second == 2 ? 0 : 1;
}
