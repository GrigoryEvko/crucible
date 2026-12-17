// The mark words of a marked link (foundation/core/MarkedLink.h) are 1 to N,
// and each must be below the alignment of the target, so no address of an
// object equals a mark word.  A target of alignment 2 holds one mark, and a
// Mark of two enumerators would give the word 2, which an object can hold as
// its address.  The constraint MarkedLinkTarget refuses it.
#include <foundation/core/MarkedLink.h>

#include <cstdint>

namespace {

struct RequestBrand {};
struct Request {
    using brand_type = RequestBrand;
    std::uint16_t question = 0;
};

enum class TwoMarks : std::uint8_t {
    closed,
    busy,
};

}  // namespace

int main() {
    [[maybe_unused]] ::foundation::core::MarkedLink<Request, TwoMarks> const link{};
    return 0;
}
