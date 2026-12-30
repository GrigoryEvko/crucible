// A masked array lends no part of itself to the frame of an Option, and take() does not
// give out one that ends with its holder.  The refusal names a class behind a Box.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Storage.h>

namespace core = ::foundation::core;

struct Holder {
    core::Option<core::MaskedArray<int, core::WithHolder>> slots{};
};

int main() {
    Holder holder{};
    holder.slots.with_mut([](auto slots) noexcept { slots->set_masked(0, 3); }, []() noexcept {});
    return 0;
}
