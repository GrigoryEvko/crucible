// A posted temporary ends at the end of the full expression, before the reader
// takes the link from the slot.  The deleted twin of post_and_wait
// (fixy/concurrent/PostedLink.h) refuses it.
#include <fixy/Core.h>
#include <fixy/concurrent/PostedLink.h>
#include <foundation/core/Atomic.h>

#include <cstdint>

namespace {

struct RequestBrand {};
struct Request {
    using brand_type = RequestBrand;
    std::uint64_t question = 0;
};

using Link = ::fixy::concurrent::PostedLink<Request>;

}  // namespace

int main() {
    ::foundation::core::Atomic<Link> slot{Link{::fixy::none}};
    static_cast<void>(::fixy::concurrent::post_and_wait(slot, Link{::fixy::none}, Request{}, [] noexcept {}));
    return 0;
}
