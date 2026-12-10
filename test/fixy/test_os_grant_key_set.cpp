// The key set of fixy/os/GrantKey.h.  A set from mint_grant_keys gives the key
// of each of its calls, and a subset gives the same keys.  The test reads the
// affinity mask of the thread through the key of the set, through the key of a
// subset and through a key of mint_grant_key, and each read gives the same
// mask.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/CpuPinned.h>
#include <fixy/os/GrantKey.h>
#include <foundation/effects/Effect.h>

namespace {

namespace sc = ::fixy::atom::syscall;

using AffinityRead = ::foundation::core::Result<::fixy::AffinityMask, ::foundation::os::Errno>;

// The mask of a read, or an empty mask for a read that failed.
[[nodiscard]] ::fixy::AffinityMask mask_of(AffinityRead const& read) noexcept {
    return read.match([](::fixy::AffinityMask const& mask) noexcept { return mask; },
                      [](::foundation::os::Errno) noexcept { return ::fixy::AffinityMask{}; });
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};

    auto const keys = ::fixy::mint_grant_keys<sc::SyscallId::sched_getaffinity, sc::SyscallId::sched_setaffinity>(test);
    AffinityRead const by_set = ::fixy::detail::sched_getaffinity_sys(keys.key<sc::SyscallId::sched_getaffinity>());
    AffinityRead const by_subset = ::fixy::detail::sched_getaffinity_sys(
        keys.subset<sc::SyscallId::sched_getaffinity>().key<sc::SyscallId::sched_getaffinity>());
    AffinityRead const by_key =
        ::fixy::detail::sched_getaffinity_sys(::fixy::mint_grant_key<sc::SyscallId::sched_getaffinity>(test));

    CRUCIBLE_TEST_ASSERT(test, by_set.is_ok());
    CRUCIBLE_TEST_ASSERT(test, by_subset.is_ok());
    CRUCIBLE_TEST_ASSERT(test, by_key.is_ok());
    CRUCIBLE_TEST_ASSERT(test, mask_of(by_set).popcount() > 0);
    CRUCIBLE_TEST_ASSERT(test, mask_of(by_set) == mask_of(by_key));
    CRUCIBLE_TEST_ASSERT(test, mask_of(by_subset) == mask_of(by_key));

    // A subset in another order holds the same keys.
    auto const turned = keys.subset<sc::SyscallId::sched_setaffinity, sc::SyscallId::sched_getaffinity>();
    AffinityRead const by_turned =
        ::fixy::detail::sched_getaffinity_sys(turned.key<sc::SyscallId::sched_getaffinity>());
    CRUCIBLE_TEST_ASSERT(test, mask_of(by_turned) == mask_of(by_key));

    ::fixy::check::pass(test, "test_os_grant_key_set: PASSED with {} CPUs in the mask\n", mask_of(by_set).popcount());
    return 0;
}
