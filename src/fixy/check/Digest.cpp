// The write of a digest line of the Check family (output_digest of
// fixy/check/Check.h), and the start-up hook of the heap pad.  A test links
// this unit when it calls output_digest, so only a test with a digest line
// takes the pad.

#include <fixy/check/Check.h>

#include <fixy/os/Args.h>
#include <foundation/StartOrder.h>
#include <foundation/core/Array.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace fixy::check::detail {

namespace {

namespace core = ::foundation::core;

// The heap pad of a test process with a digest line.  The runner of
// repetitions (utils/assay/loop/evidence/repetition.py) gives each round its
// own pad, and the test launcher gives it to the test as the reserved
// argument --crucible-heap-pad (the reserved arguments of fixy/os/Args.h).
// With the argument, the hook below takes one block of that size from the
// heap before main, and the process keeps it to its end.  Each later block that the
// allocator cuts from the same free run then starts at an address that the
// pad moves, also in its bits below 12, which the random layout of the
// address space does not move.  So an order from such bits changes between
// two rounds, and the address leg of the runner sees the change.  The pad has
// two limits:
//   - A block that the allocator maps alone, 128 KiB or more in the C
//     library, keeps its offset in its page, so the pad does not move it.
//   - AddressSanitizer serves each size class from a region of its own, so
//     the pad moves only the blocks of its own class.
// With no argument, the process takes no block.  The block is in an Immortal,
// so no destructor of the unit registers with the C library, and the static
// holder keeps the block reachable for LeakSanitizer.
constinit core::Immortal<core::HeapArray<std::byte>> heap_pad{};

// The start-up hook of the heap pad.  It is a process entry point: it runs
// before main, so it takes the allocation of the init context through the
// init door (the row door-use of utils/ledgers/owners.txt).  Its start step
// heap_pad of foundation/StartOrder.h is the last step, after each start
// step of the base, so the arguments of the process are read.  It comes
// before each constructor with no priority, so the pad comes before each
// block of a static object of a test.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::heap_pad))]] void
take_heap_pad_at_start() noexcept {
    ::fixy::os::reserved_heap_pad().match(
        [](core::ByteCount bytes) noexcept {
            ::foundation::effects::Init const init = ::foundation::effects::host::InitOwner::mint_init_context();
            static_cast<void>(heap_pad.fill(core::mint_heap_array(
                init.alloc,
                core::HeapCount<std::byte>::expect_fits(bytes.raw(), "the heap pad of a test run fits a layout"),
                std::byte{0})));
        },
        [] noexcept {});
}

}  // namespace

void write_output_digest_(core::TextView name, OutputDigest digest) noexcept {
    core::report(core::Sink::Out, "crucible-digest {} {}\n", digest.raw(), name);
}

}  // namespace fixy::check::detail
