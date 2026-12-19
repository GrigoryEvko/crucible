// Only envelope_key_of builds a key that is not none.  A key from a number
// would name an owner and a class that no post chose, so a drain would give
// the words of the envelope to another heap.  No number converts to a key.

#include <foundation/alloc/Envelope.h>

#include <cstdint>

int main() {
    ::foundation::alloc::EnvelopeKey const key{std::uint32_t{0x0101}};
    return key.is_none() ? 0 : 1;
}
