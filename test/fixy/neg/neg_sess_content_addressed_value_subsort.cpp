// The content-addressed marker names its payload and holds no value of
// it.  A payload with a value has a size and bytes that the marker does
// not have, and a receiver would read the value from bytes that the sender
// never wrote.  So the payload order does not put a payload with a value
// below its marker.

#include <fixy/session/ContentAddressed.h>
#include <fixy/session/Subtype.h>

namespace {

struct Sized {
    int value = 0;
};

template <class Sub, class Super>
    requires fixy::session::is_payload_subsort_v<Sub, Super>
constexpr void accept_subsort() noexcept {}

}  // namespace

int main() {
    accept_subsort<Sized, ::fixy::session::ContentAddressed<Sized>>();
    return 0;
}
