// Negative compile test.  This file must fail to compile.
//
// The word keeps the number of a number state and nothing else.  Here the state has a
// second member, and its answer reads it.  The state that a waiter reads back from the
// word has lost that member, so its answer can differ from the one of the changer.  So
// no word takes the class.
//
// Expected diagnostic: the class template refuses the class, with a note on the size
// that a number state has.

#include <foundation/os/SleeperWord.h>

#include <cstdint>

namespace {

namespace os = ::foundation::os;

struct PartsLeft final {
    std::uint32_t raw = 0;
    bool is_urgent = false;

    [[nodiscard]] constexpr bool is_waited_on() const noexcept { return raw != 0 || is_urgent; }
};

}  // namespace

int main() { return sizeof(os::SleeperWord<PartsLeft>) == 4 ? 0 : 1; }
