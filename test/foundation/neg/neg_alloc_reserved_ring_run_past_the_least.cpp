// Negative-compile test. This file must fail to compile.
//
// A write into a ring tests no count, because the type of its run bounds the
// count by the least capacity of the ring.  A run that can hold one record more
// than the least capacity has no such bound, so the ring does not take it.
//
// Expected diagnostic: the bound of the run is past the least capacity.

#include <foundation/alloc/ReservedRing.h>

#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;

struct Owner {
    using Ring = alloc::ReservedRing<std::uint64_t, Owner, 1024>;

    static void write(Ring& ring, alloc::RingRun<std::uint64_t, 1025> run) noexcept {
        static_cast<void>(ring.try_put_run(0, 0, run, [] noexcept { return std::uint64_t{0}; }));
    }
};

}  // namespace

int main() {
    static_cast<void>(&Owner::write);
    return 0;
}
