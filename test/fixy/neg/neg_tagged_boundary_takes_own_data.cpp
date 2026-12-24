// A door at the boundary of the process gives only data whose type says that it
// comes from outside.  This door gives the bytes of a peer in a plain class, so
// its caller would read them as own data, with no check.  The gate OutsideData
// reads the source from the record of the bytes, and a class with no carrier of
// a source has none.

#include <foundation/core/ByteFacts.h>

#include <cstdint>

struct PeerHeader {
    std::uint32_t length = 0;
    std::uint32_t kind = 0;
};

template <::foundation::core::OutsideData Header>
Header read_header_of_peer() noexcept;

int main() { return static_cast<int>(read_header_of_peer<PeerHeader>().kind); }
