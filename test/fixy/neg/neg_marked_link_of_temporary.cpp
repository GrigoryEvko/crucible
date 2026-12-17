// A link of a temporary names an object that ends at the end of the full
// expression.  The deleted twin of MarkedLink::of
// (foundation/core/MarkedLink.h) refuses it.
#include <foundation/core/MarkedLink.h>

#include <cstdint>

namespace {

struct RequestBrand {};
struct Request {
    using brand_type = RequestBrand;
    std::uint64_t question = 0;
};

}  // namespace

int main() {
    auto const link = ::foundation::core::MarkedLink<Request, ::foundation::core::NoMark>::of(Request{});
    return link.is_empty() ? 0 : 1;
}
