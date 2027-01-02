// A poster reads the slot and posts over what it found.  The slot can hold the link of another poster,
// whose object the reader did not take, and that poster would then wait for ever.  The state that
// post_and_wait expects is the empty word or a mark (FreeSlot of foundation/core/MarkedLink.h).  The
// deleted twin of the door refuses a word of the slot.
//
// The post into the empty slot is the correct twin, which test_marked_link.cpp runs.
#include <fixy/Core.h>
#include <foundation/core/Atomic.h>

#include <cstdint>

namespace {

struct RequestBrand {};
struct Request {
    using brand_type = RequestBrand;
    std::uint64_t question = 0;
};

using Link = ::foundation::core::MarkedLink<Request, ::foundation::core::NoMark>;

}  // namespace

int main() {
    Request const request{};
    ::foundation::core::Atomic<Link> slot{Link{}};
    static_cast<void>(::foundation::core::post_and_wait(slot, slot.load_acquire(), request, [] noexcept {}));
    return 0;
}
