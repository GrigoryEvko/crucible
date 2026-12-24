// A link of a marked link (foundation/core/MarkedLink.h) names an object of the
// frame of its poster.  A class that states the tag of an arena would give the Ref
// of such a link the brand of the arena, and an object of the arena would keep it.
// The constraint MarkedLinkTarget refuses such a class.
#include <foundation/Brand.h>
#include <foundation/core/MarkedLink.h>

#include <cstdint>

namespace {

struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};

struct Request {
    using brand_type = Family;
    std::uint64_t question = 0;
};

}  // namespace

int main() {
    [[maybe_unused]] ::foundation::core::MarkedLink<Request, ::foundation::core::NoMark> const link{};
    return 0;
}
