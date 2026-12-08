// A link of a marked link (fixy/concurrent/MarkedLink.h) names an object of a
// class that states its brand.  A class with no brand_type would give each
// link the erased brand, so a slot could take a link of an object of each
// kind.  The constraint MarkedLinkTarget refuses such a class.
#include <fixy/concurrent/MarkedLink.h>

#include <cstdint>

namespace {

struct Request {
    std::uint64_t question = 0;
};

}  // namespace

int main() {
    [[maybe_unused]] ::fixy::concurrent::MarkedLink<Request, ::fixy::concurrent::NoMark> const link{};
    return 0;
}
