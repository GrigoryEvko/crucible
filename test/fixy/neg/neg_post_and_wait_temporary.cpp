// A posted temporary ends at the end of the full expression, before the reader
// takes the link from the slot.  The deleted twin of post_and_wait
// (fixy/concurrent/MarkedLink.h) refuses it.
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
    ::foundation::core::Atomic<Link> slot{Link{}};
    static_cast<void>(::fixy::concurrent::post_and_wait(slot, Link{}, Request{}, [] noexcept {}));
    return 0;
}
