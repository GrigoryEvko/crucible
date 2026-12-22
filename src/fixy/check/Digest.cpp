// The write of a digest line of the Check family (output_digest of
// fixy/check/Check.h), and the start-up hook of the heap pad.  A test links
// this unit when it calls output_digest, so only a test with a digest line
// takes the pad.

#include <fixy/check/Check.h>

#include <fixy/os/Args.h>
#include <foundation/AlignedBytes.h>
#include <foundation/StartOrder.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Array.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace fixy::check::detail {

namespace {

namespace core = ::foundation::core;
namespace alloc = ::foundation::alloc;

// The heap pad of a test process with a digest line.  The runner of
// repetitions (utils/assay/loop/evidence/repetition.py) gives each round its
// own pad, and the test launcher gives it to the test as the reserved
// argument --crucible-heap-pad (the reserved arguments of fixy/os/Args.h).
// With the argument, the hook below takes some blocks of each size class from
// the heap before main, and the process keeps them to its end.  Each allocator
// behind the allocation door serves a size class from slabs of its own
// (foundation/alloc/Layout.h), so a pad of one block would move only the
// blocks of one class.  The pad moves the first block of each class by a count
// of slots that depends on the class and on the round.  So the bits of an
// address that the random layout of the address space does not move also
// change between two rounds: the bits below 12, and in the window of the
// allocator of the base the bits below its alignment.  An order from such bits
// then changes between two rounds, and the address leg of the runner sees the
// change.  A block of more than 2 MiB is a mapping of its own, which the pad
// does not move.
// With no argument, the process takes no block.  The blocks are in an
// Immortal, so no destructor of the unit registers with the C library, and the
// static holder keeps them reachable for LeakSanitizer.
//
// The array that holds the blocks has a row of kMostPadCounts places for each
// class, and an empty place holds no block.  So its size is the same for each
// pad, and it does not move the blocks of its own class from pad to pad.
using PadBlock = ::foundation::UnwrittenBytes<alloc::kSlotStepBytes>;
using PadPlace = core::Option<PadBlock>;
constexpr std::size_t kMostPadCounts = 64;
constexpr std::size_t kPadPlaces = std::size_t{alloc::kSizeClassCount} * kMostPadCounts;
constinit core::Immortal<core::HeapArray<PadPlace>> heap_pad{};

// The slots of a class that cover one page, as a power of two of 4 to 64: the
// counts of a pad of the class are the numbers below it.
[[nodiscard]] constexpr std::size_t pad_counts_of(std::size_t slot) noexcept {
    return core::bit_floor(
        core::clamp(::fixy::os::kTestHeapPadBound / slot, core::bounds<std::size_t{4}, kMostPadCounts>()));
}

// The blocks of the pad of steps for the class of the number: an odd multiple
// of the steps, modulo the counts of the class, a power of two.  So an odd
// count of steps moves each class, and two pads whose steps differ by an odd
// count move each class by two counts.
[[nodiscard]] constexpr std::size_t pad_blocks_of(std::size_t steps, std::size_t number, std::size_t slot) noexcept {
    return steps * (2 * number + 1) % pad_counts_of(slot);
}

// The place of the pad of steps at the position: a block of the class of its
// row, or none past the blocks of the class.  No block takes a write, so the
// blocks of a large class take address space and no memory.
[[nodiscard]] PadPlace place_of(core::Alloc capability, std::size_t steps, std::size_t position) noexcept {
    auto const key = alloc::SizeClassKey::check(position / kMostPadCounts).expect("the pad has a row for each class");
    std::size_t const slot = alloc::slot_bytes(alloc::SizeClass::of_key(key)).raw();
    if (position % kMostPadCounts >= pad_blocks_of(steps, key.raw() + 1, slot)) return core::none;
    auto const bytes = alloc::BlockBytes<alloc::kSlotStepBytes>::check(slot).expect("a slot of a class is a block");
    return PadPlace::some(::foundation::mint_aligned_bytes(capability, bytes));
}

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
            std::size_t const steps = bytes.raw() / ::fixy::os::kTestHeapPadStep;
            static_cast<void>(heap_pad.fill(
                core::mint_heap_array_with<PadPlace>(init.alloc, core::HeapCount<PadPlace>::constant<kPadPlaces>(),
                                                     [capability = init.alloc, steps](std::size_t position) noexcept {
                                                         return place_of(capability, steps, position);
                                                     })));
        },
        [] noexcept {});
}

}  // namespace

void write_output_digest_(core::TextView name, OutputDigest digest) noexcept {
    core::report(core::Sink::Out, "crucible-digest {} {}\n", digest.raw(), name);
}

}  // namespace fixy::check::detail
