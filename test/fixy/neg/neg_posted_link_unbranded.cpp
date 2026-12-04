// A link of the wait door (fixy/concurrent/PostedLink.h) names an object of a
// class that states its brand.  A class with no brand_type would give each
// link the erased brand, so a slot could take a link of an object of each
// kind.  The alias refuses such a class.
#include <fixy/concurrent/PostedLink.h>

#include <cstdint>

namespace {

struct Request {
    std::uint64_t question = 0;
};

}  // namespace

int main() {
    ::fixy::concurrent::PostedLink<Request> const link{};
    static_cast<void>(link);
    return 0;
}
