// A link of a marked link (foundation/core/MarkedLink.h) names an object of the
// frame of its poster.  A class that states the brand of static storage would give the
// Ref of such a link that brand, and the quarantine plugin lets a static keep the Ref.
// Then a read of the static reaches the dead frame.  The constraint MarkedLinkTarget
// refuses such a class.
#include <foundation/core/MarkedLink.h>
#include <foundation/core/Ref.h>

#include <cstdint>

namespace {

struct Request {
    using brand_type = ::foundation::core::StaticStorageBrand;
    std::uint64_t question = 0;
};

}  // namespace

int main() {
    [[maybe_unused]] ::foundation::core::MarkedLink<Request, ::foundation::core::NoMark> const link{};
    return 0;
}
