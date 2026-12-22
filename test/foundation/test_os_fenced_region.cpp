// The fenced region of the guarded memory door (the fenced region of
// foundation/os/GuardedRegion.h).
//
// The usable bytes read zero, take a write, and keep it through a change of
// the access.  A read of the last byte of the guard below the bytes, and of
// the first byte of the guard above them, ends the process by a segmentation
// fault.  So does a write into the bytes after the change to read-only, and a
// write after the change back passes.  The source of a move holds no map, so
// its end unmaps nothing and the target keeps its bytes.  A count that the
// rounding cannot hold gives enomem.
//
// The write into the read-only bytes takes the address as a number, because
// data_mut gives no byte of a read-only region, and no borrow of the bytes
// lives through a change of the access.

#include <foundation/os/GuardedRegion.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Signal.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <utility>

namespace {

namespace os = ::foundation::os;

using ::fixy::signal::FatalSignal;

// The bytes that each case asks for.  They are no multiple of a guard, so the
// region rounds them up to two guards.
constexpr ::fixy::ByteCount kAskedBytes{os::kGuardBytes + 1};
constexpr std::size_t kUsable = 2 * os::kGuardBytes;

[[nodiscard]] os::FencedRegion map_region() noexcept {
    return os::map_fenced_region(kAskedBytes).expect("a fenced region maps");
}

// The usable bytes are a multiple of a guard, and each end of them takes a
// write.
void test_the_bytes_take_writes(::fixy::TestRunnerCtx const& test) {
    os::FencedRegion region = map_region();
    CRUCIBLE_TEST_ASSERT(test, region.usable_bytes() == ::fixy::ByteCount{kUsable});
    CRUCIBLE_TEST_ASSERT(test, region.access() == os::RegionAccess::ReadWrite);
    CRUCIBLE_TEST_ASSERT(test, region.data()[0] == 0);
    CRUCIBLE_TEST_ASSERT(test, region.data()[kUsable - 1] == 0);
    region.data_mut()[0] = 3;
    region.data_mut()[kUsable - 1] = 4;
    CRUCIBLE_TEST_ASSERT(test, region.data()[0] == 3);
    CRUCIBLE_TEST_ASSERT(test, region.data()[kUsable - 1] == 4);
}

// A read next to each end of the usable bytes ends the process.
void test_each_guard_faults(::fixy::TestRunnerCtx const& test) {
    os::FencedRegion const region = map_region();
    ::fixy::check::expect_dies_by(
        test, [&region] noexcept { static_cast<void>(*static_cast<char const volatile*>(region.data() - 1)); },
        FatalSignal::segmentation_fault);
    ::fixy::check::expect_dies_by(
        test, [&region] noexcept { static_cast<void>(*static_cast<char const volatile*>(region.data() + kUsable)); },
        FatalSignal::segmentation_fault);
}

// Read-only bytes keep their values and refuse a write, and the change back
// gives the write again.
void test_read_only_bytes_refuse_a_write(::fixy::TestRunnerCtx const& test) {
    os::FencedRegion region = map_region();
    region.data_mut()[0] = 5;
    os::RegionAddress const address = region.address();
    CRUCIBLE_TEST_ASSERT(test, region.set_access(os::RegionAccess::ReadOnly).is_ok());
    CRUCIBLE_TEST_ASSERT(test, region.access() == os::RegionAccess::ReadOnly);
    CRUCIBLE_TEST_ASSERT(test, region.data_mut() == nullptr);
    CRUCIBLE_TEST_ASSERT(test, region.data()[0] == 5);
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[write-read-only-byte]: the child writes into a byte that the region refuses to lend")
    ::fixy::check::expect_dies_by(
        test, [address] noexcept { *__builtin_bit_cast(char volatile*, address) = 6; },
        FatalSignal::segmentation_fault);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    CRUCIBLE_TEST_ASSERT(test, region.data()[0] == 5);
    CRUCIBLE_TEST_ASSERT(test, region.set_access(os::RegionAccess::ReadWrite).is_ok());
    CRUCIBLE_TEST_ASSERT(test, region.address() == address);
    region.data_mut()[0] = 6;
    CRUCIBLE_TEST_ASSERT(test, region.data()[0] == 6);
}

// The source of a move holds no map: it gives no byte and refuses a change of
// its access.  Its end leaves the map of the target as it was.
void test_a_move_leaves_one_owner(::fixy::TestRunnerCtx const& test) {
    ::fixy::Option<os::FencedRegion> source = ::fixy::some(map_region());
    os::FencedRegion target = std::move(source).expect("the region is there");
    target.data_mut()[0] = 7;
    source = ::fixy::none;
    CRUCIBLE_TEST_ASSERT(test, target.data()[0] == 7);

    os::FencedRegion first = map_region();
    first.data_mut()[0] = 8;
    os::FencedRegion const second{std::move(first)};
    CRUCIBLE_TEST_ASSERT(test, second.data()[0] == 8);
    CRUCIBLE_TEST_ASSERT(test, second.address() != os::RegionAddress{});
    CRUCIBLE_TEST_ASSERT(test, second.usable_bytes() == ::fixy::ByteCount{kUsable});
}

// A count that the rounding cannot hold gives enomem, and no map.
void test_a_refused_count_gives_its_error(::fixy::TestRunnerCtx const& test) {
    os::Errno const refused = os::map_fenced_region(::fixy::ByteCount{~std::size_t{0}}).err().value_or(os::Errno::eio);
    CRUCIBLE_TEST_ASSERT(test, refused == os::Errno::enomem);
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_the_bytes_take_writes(test);
    test_each_guard_faults(test);
    test_read_only_bytes_refuse_a_write(test);
    test_a_move_leaves_one_owner(test);
    test_a_refused_count_gives_its_error(test);
    ::fixy::check::pass(test, "test_os_fenced_region: each guard and each read-only byte refuses its access\n");
    return 0;
}
