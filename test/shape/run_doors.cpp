// The probes of the doors that copy a run.
//
// test/shape/check_run_doors.py compiles this unit with its own command of the
// compile database, and it reads the calls and the count of the instructions of
// each probe below.  A probe is one call of one door.  A copy of a small fixed
// extent stands in line, so its probe holds no call.  Each other copy is one call
// of the function that its facts name: memmove for two runs that can overlap, and
// a body of foundation/core/MemoryBodies.h for two runs apart.
//
// Each probe takes its runs and its holders as parameters, so the optimizer
// cannot fold them into the code.  Each probe is [[gnu::used]] and
// [[gnu::noinline]], so the compiler emits it, and it is static, so its name
// stays in this unit.

#include <foundation/core/Array.h>
#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/MemoryFacts.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::shape {

using ::foundation::core::copy;
using ::foundation::core::CopySource;
using ::foundation::core::CopyTarget;
using ::foundation::core::ElementCount;
using ::foundation::core::FixedArray;
using ::foundation::core::FixedHeapArray;
using ::foundation::core::Keyed;
using ::foundation::core::View;

struct TargetBrand final {};
struct SourceBrand final {};

// The holders of two frames with one brand each: a run of 64 bytes, a run of
// 4 KiB and a run of 4 KiB on the heap.
using SmallTarget = Keyed<FixedArray<std::uint64_t, 8>, TargetBrand>;
using SmallSource = Keyed<FixedArray<std::uint64_t, 8>, SourceBrand>;
using LargeTarget = Keyed<FixedArray<std::uint64_t, 512>, TargetBrand>;
using LargeSource = Keyed<FixedArray<std::uint64_t, 512>, SourceBrand>;
using HeapTarget = Keyed<FixedHeapArray<std::uint64_t, 512>, TargetBrand>;

[[gnu::used, gnu::noinline]] static void copy_two_small_views(View<std::uint64_t, 8> target,
                                                              View<std::uint64_t const, 8> source) noexcept {
    copy(target, source);
}

[[gnu::used, gnu::noinline]] static void copy_two_large_views(View<std::uint64_t, 512> target,
                                                              View<std::uint64_t const, 512> source) noexcept {
    copy(target, source);
}

[[gnu::used, gnu::noinline]] static bool copy_two_counted_views(View<std::uint64_t> target,
                                                                View<std::uint64_t const> source) noexcept {
    return copy(target, source).is_ok();
}

[[gnu::used, gnu::noinline]] static void copy_two_small_frames(SmallTarget& target, SmallSource& source) noexcept {
    source.with_mut(
        [&target](auto in) noexcept { target.with_mut([&in](auto out) noexcept { copy(std::move(out), in); }); });
}

[[gnu::used, gnu::noinline]] static void copy_two_large_frames(LargeTarget& target, LargeSource& source) noexcept {
    source.with_mut(
        [&target](auto in) noexcept { target.with_mut([&in](auto out) noexcept { copy(std::move(out), in); }); });
}

[[gnu::used, gnu::noinline]] static void copy_two_frames_through_caches(LargeTarget& target,
                                                                        LargeSource& source) noexcept {
    source.with_mut([&target](auto in) noexcept {
        target.with_mut([&in](auto out) noexcept { copy(std::move(out), in, ::foundation::core::through_caches); });
    });
}

[[gnu::used, gnu::noinline]] static void copy_two_frames_past_caches(HeapTarget& target, LargeSource& source) noexcept {
    source.with_mut([&target](auto in) noexcept {
        target.with_mut([&in](auto out) noexcept { copy(std::move(out), in, ::foundation::core::past_caches); });
    });
}

[[gnu::used, gnu::noinline]] static bool copy_view_into_frame(HeapTarget& target,
                                                              View<std::uint64_t const> source) noexcept {
    return target.with_mut([source](auto out) noexcept { return copy(std::move(out), source).is_ok(); });
}

[[gnu::used, gnu::noinline]] static bool copy_inside_run(HeapTarget& target, CopySource source, ElementCount count,
                                                         CopyTarget offset) noexcept {
    return target.with_mut(
        [source, count, offset](auto out) noexcept { return copy_within(out, source, count, offset).is_ok(); });
}

// The value doors of an array, and the run door of the lease of a new array.
[[gnu::used, gnu::noinline]] static void copy_into_small_array(FixedArray<std::uint64_t, 8>& target,
                                                               View<std::uint64_t const, 8> source) noexcept {
    target.copy_from(source);
}

[[gnu::used, gnu::noinline]] static bool copy_window_into_array(FixedArray<std::uint64_t, 512>& target,
                                                                std::size_t start,
                                                                View<std::uint64_t const> source) noexcept {
    return target.copy_window(start, source).is_ok();
}

[[gnu::used, gnu::noinline]] static std::size_t copy_prefix_into_array(FixedArray<std::uint64_t, 512>& target,
                                                                       ::foundation::core::Ranged<0, 511> start,
                                                                       View<std::uint64_t const> source) noexcept {
    return target.copy_prefix_at(start, source).raw();
}

[[gnu::used, gnu::noinline]] static void put_run_into_lease(::foundation::core::WriteLease<std::uint64_t>& lease,
                                                            View<std::uint64_t const> source) noexcept {
    lease.put_run(source);
}

}  // namespace crucible::shape
