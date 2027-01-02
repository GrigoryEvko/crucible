// The memory headroom of the cgroup of fixy/os/Cgroup.h.  The parse of each
// file runs at run time on texts that a volatile read picks, and the read of
// the host gives a headroom, no limit, or eopnotsupp on a host of cgroup v1
// alone.

#include <fixy/os/Cgroup.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/WaitBudget.h>

#include <cstdint>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;
namespace cgroup = ::fixy::cgroup;

[[nodiscard]] constexpr ::fixy::InitLoadCtx grant_startup() noexcept {
    return ::fixy::InitLoadCtx{::foundation::effects::testing::init()};
}

// One of two texts, by a volatile choice, so no parse folds.
[[nodiscard]] core::TextView pick(core::TextView first, core::TextView second) noexcept {
    volatile bool is_first = true;
    return is_first ? first : second;
}

void parse_of_each_file_runs_at_run_time() {
    core::TextView const membership = pick("12:memory:/legacy\n0::/app/worker\n", "");
    CRUCIBLE_FATAL_INVARIANT(cgroup::cgroup_path_of(membership).is_some_and([](core::TextView path) noexcept {
        return path == core::TextView{"/app/worker"};
    }));
    CRUCIBLE_FATAL_INVARIANT(
        cgroup::parent_cgroup_of(pick("/app/worker", "")).is_some_and([](core::TextView path) noexcept {
            return path == core::TextView{"/app"};
        }));
    CRUCIBLE_FATAL_INVARIANT(
        cgroup::memory_limit_of(pick("4096\n", "")).is_ok_and([](core::Option<std::uint64_t> limit) noexcept {
            return limit.is_some_and([](std::uint64_t bytes) noexcept { return bytes == 4096; });
        }));
    CRUCIBLE_FATAL_INVARIANT(
        cgroup::memory_limit_of(pick("max\n", "")).is_ok_and([](core::Option<std::uint64_t> limit) noexcept {
            return limit.is_none();
        }));
}

void headroom_of_the_host_reads() {
    core::Result<core::Option<core::ByteCount>, os::Errno> const headroom =
        cgroup::read_memory_headroom(grant_startup());
    CRUCIBLE_FATAL_INVARIANT(headroom.is_ok() || headroom.err().value_or(os::Errno::eio) == os::Errno::eopnotsupp);
}

// The parse of memory.stat runs at run time.  Each program of the host can change the pages of a level, so the test
// compares the answer for a level of the process with nothing.  A level that is not there tells none.
void pages_of_a_level_read() {
    cgroup::LevelPages const pages = cgroup::level_pages_of(pick("file 9\ninactive_file 8\nactive_file 4\n", ""));
    CRUCIBLE_FATAL_INVARIANT(pages.cache.raw() == 9 && pages.offered.raw() == 3);
    static_cast<void>(cgroup::read_level_pages(grant_startup(), "/"));
    CRUCIBLE_FATAL_INVARIANT(cgroup::read_level_pages(grant_startup(), "/no-such-level-of-a-test").is_none());
}

// Two reads of the limit of the host agree.  A program with no conversation holds no CPU
// allowance, also after such a read.
void cpu_limit_of_the_host_reads() {
    CRUCIBLE_FATAL_INVARIANT(cgroup::is_cpu_limited(grant_startup()) == cgroup::is_cpu_limited(grant_startup()));
    CRUCIBLE_FATAL_INVARIANT(os::cpu_allowance_of_process(::foundation::effects::testing::test().nondet).is_none());
}

}  // namespace

int main() {
    parse_of_each_file_runs_at_run_time();
    headroom_of_the_host_reads();
    pages_of_a_level_read();
    cpu_limit_of_the_host_reads();
    return 0;
}
