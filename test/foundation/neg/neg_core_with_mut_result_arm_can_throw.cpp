// An arm of the frame door of a Result can throw.  The arms pass the gates,
// and they are no arms of the door, so the twin of the gates alone gives the
// reason, and it reads no call of the arm with a brand of its own.

#include <foundation/core/Choice.h>

namespace {

enum class Code : unsigned char {
    closed
};

}  // namespace

int main() {
    ::foundation::core::Result<int, Code> outcome{1};
    return outcome.with_mut([](auto value) { return *value; }, [](auto) noexcept { return 0; });
}
