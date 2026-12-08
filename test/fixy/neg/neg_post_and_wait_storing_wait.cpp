// A wait body of post_and_wait (fixy/concurrent/MarkedLink.h) passes the gates
// of a frame body.  This body stores a View of a list into a View of the
// caller through a capture by reference, so it stores a borrow outside the
// frame, and PostWait refuses it.
#include <fixy/Core.h>
#include <fixy/concurrent/MarkedLink.h>
#include <foundation/core/Atomic.h>

#include <cstdint>

namespace {

struct RequestBrand {};
struct Request {
    using brand_type = RequestBrand;
    std::uint64_t question = 0;
};

using Link = ::fixy::concurrent::MarkedLink<Request, ::fixy::concurrent::NoMark>;

}  // namespace

int main() {
    Request const request{};
    ::foundation::core::Atomic<Link> slot{Link{}};
    ::fixy::FixedList<int, 2> const list{};
    ::fixy::View<int const> kept{};
    auto const storing = [&kept, &list] noexcept { kept = list.view(); };
    static_cast<void>(::fixy::concurrent::post_and_wait(slot, Link{}, request, storing));
    return 0;
}
