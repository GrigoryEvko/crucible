// The next payload of a Seat takes the storage of the old one, so it borrows no part of it.
//
// Violation: the payload keeps a Ref of the number of the payload before it.  After the step the Ref
// would read the number of the next payload.
//
// Expected diagnostic: the twin of step tells that the two payloads share one storage.

#include <foundation/core/Ref.h>
#include <foundation/core/Seat.h>

#include <cstdint>

namespace {
namespace core = ::foundation::core;

struct Turn final {
    std::uint64_t number = 0;
    core::Option<core::Ref<std::uint64_t const>> before{};
};
}  // namespace

int main() {
    auto seat = core::mint_seat(Turn{.number = 1, .before = {}});
    seat.step([](Turn&& old) noexcept {
        std::uint64_t const& number = old.number;
        return Turn{.number = number + 1, .before = core::some(core::erase_brand(core::to(number)))};
    });
    return 0;
}
