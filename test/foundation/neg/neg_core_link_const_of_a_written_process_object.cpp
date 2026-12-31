// A const Link gives its object only as a Ref of const (foundation/core/Link.h).  A const
// Ref with the brand of static storage tells that no thread writes the object.  Code can
// write the object below, so the const Link gives no Ref of it, and the refusal tells why.

#include <foundation/core/Link.h>
#include <foundation/core/Ref.h>

namespace fc = ::foundation::core;

namespace {

constinit int written_number = 1;

}  // namespace

int main() {
    fc::Link<int, fc::StaticStorageBrand> const link{fc::ref_of_static<^^written_number>()};
    return link.is_some_and([](auto const& number) noexcept { return *number == 1; }) ? 0 : 1;
}
