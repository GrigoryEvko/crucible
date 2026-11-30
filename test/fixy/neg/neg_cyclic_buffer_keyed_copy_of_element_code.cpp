// A copy of a held ring whose element has a copy of its own.  Code of an
// element that a fresh claim ends could copy the ring, and the copy would read
// the ended element.  A held ring holds its key, so it does not copy.

#include <fixy/CyclicBuffer.h>

struct Counted {
    int value = 0;

    Counted() noexcept = default;
    Counted(Counted const& other) noexcept : value{other.value} {}
    Counted& operator=(Counted const&) noexcept = default;
};

int main() {
    auto ring = ::fixy::mint_keyed(::fixy::cyclic_buffer_owner<Counted, 2>);
    auto const copied = ring;
    static_cast<void>(copied.size());
    return 0;
}
