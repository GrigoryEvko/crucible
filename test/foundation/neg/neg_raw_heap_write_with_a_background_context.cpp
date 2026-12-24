// The testing door that writes into a freed block takes a context that owns the Test
// capability.  So the context of a background thread, which code that ships holds, does
// not reach it.

#include <foundation/alloc/OwnerMap.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RawHeap.h>

#include <cstdint>

int main() {
    ::foundation::heap::RawHeap::write_first_word(
        ::foundation::effects::testing::bg(), ::foundation::alloc::AddressWord{std::uint64_t{16}}, std::uint64_t{0});
    return 0;
}
