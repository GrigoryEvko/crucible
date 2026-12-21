// The load of the host profile of the process (load_host_topology of
// fixy/concurrent/ParallelismRule.h): the trust of the host in the cell of
// the rule, and the wake cost of the process (the wait facts of
// foundation/os/WaitBudget.h).  Before the load, the trust is the SMT declaration
// and no source wrote the wake cost.  After it, the trust is the measure of
// the kept profile, and the wake cost is the measured futex wake of that
// profile.
//
// The load keeps one profile for each process, so each case is a part of
// its own, in a process of its own (fixy_parted_test of
// test/fixy/CMakeLists.txt):
//   part 0  the kept profile holds the line futex-wake kPlantedWakeNanos
//   part 1  the kept profile holds no futex-wake line, so the wake cost
//           stays unwritten
//   part 2  the load takes no directory, so it reads no file and keeps the
//           defaults of the facts
//
// Each part writes its profile into a new temporary directory of its own and
// gives that directory to the load, so the test never reads or writes the
// cache of the user.

#include "../scratch_dir.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/os/Args.h>
#include <fixy/os/Fs.h>
#include <fixy/os/HostProfile.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/Path.h>
#include <fixy/os/SpinBudget.h>
#include <fixy/os/Topology.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PathText.h>
#include <foundation/os/WaitBudget.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace ft = ::fixy::topology;
namespace os = ::foundation::os;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// The count of the parts: one for each kind of profile, and one for a load
// with no directory.
constexpr std::uint32_t kParts = 3;

// The futex wake that part 0 plants in the profile.
constexpr std::uint32_t kPlantedWakeNanos = 4200;

// The futex-wake line of the planted profile of a part.
enum class WakeLine : std::uint8_t {
    planted = 0,
    absent = 1,
};

[[nodiscard]] eff::cap::Nondet nondet() noexcept { return eff::extract_bare_from_ctx<eff::Effect::Nondet>(kTest); }

// A new directory of the host profiles of the part, under the temporary
// directory of the test.  The end of the owner removes it.
[[nodiscard]] ::fixy::fs::TemporaryDirectory make_profile_directory() {
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(kTest, ::fixy::fs::RootPlan{});
    return std::move(::fixy::fs::mint_temporary_directory(kTest, roots.ref()).expect("the temporary directory opens"))
        .consume();
}

// The path of the directory of the owner as a directory of host profiles.
[[nodiscard]] ft::ProfileDirectory profile_directory_of(::fixy::fs::TemporaryDirectory const& owner) {
    ft::ProfileDirectory directory{};
    directory.append(owner.path().view()).expect("the path of a temporary directory fits a path");
    return directory;
}

// Writes text into the file of the identity in the directory, and gives
// whether the write ended.
[[nodiscard]] bool write_profile(ft::ProfileDirectory const& directory, ft::HostIdentity const& identity,
                                 ::fixy::TextView text) {
    ::fixy::AbsolutePath const root =
        ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(directory.c_text().view()))
            .expect("the directory of the profiles is an absolute path");
    ::fixy::FixedText<32> const name = ft::profile_file_name(identity);
    ::foundation::os::PathText<64> leaf{};
    leaf.append(name.view()).expect("a name fits 64 characters");
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(kTest, ::fixy::fs::RootPlan{});
    ::fixy::fs::ProcRoot const proc =
        ::fixy::fs::open_proc_root(kTest, roots.ref()).expect("the set of the test holds the proc root");
    return ::crucible::test::open_planned_root<::fixy::fs::durable_directory_rights>(kTest, root)
        .match(
            [&proc, &leaf, text](::fixy::fs::RootHandle<::fixy::fs::durable_directory_rights> handle) noexcept {
                return ::fixy::fs::replace_file_at<::fixy::fs::atomicity::Rename>(kTest, proc.ref(), handle.ref(),
                                                                                  leaf.c_text(), text)
                    .is_ok();
            },
            [](::foundation::os::Errno) noexcept { return false; });
}

// The cell gives the declaration before the load, and the measured trust of
// the kept file of the user after it.  The wake cost of the process is none
// before the load, and after it the measured futex wake of the kept file, or
// none for a file with no futex-wake line.
void test_the_load_keeps_the_profile(WakeLine line) {
    namespace cc = ::fixy::concurrent;
    CRUCIBLE_TEST_ASSERT(kTest, cc::ParallelismRule::host_trust()
                                    == ft::HostTrust::of_declaration(ft::SmtDeclaration::trusted));
    CRUCIBLE_TEST_ASSERT(kTest, os::wait_facts_of_process(nondet()).wake.is_none());
    ::fixy::InitLoadCtx const startup{eff::testing::init()};
    ft::Topology const topology = ft::Topology::load(startup);
    ::fixy::FixedText<64> const kernel = ft::read_kernel_release(kTest.cap().io, kTest.cap().block);
    ft::HostIdentity const identity = ft::host_identity_of(topology, kernel.view());
    ::fixy::FixedArray<ft::AffinityMask, 1> const groups{topology.online_cpus()};
    ft::HostProfile profile = ft::HostProfile::measured_of(kTest.cap().alloc, identity, groups.view());
    ft::MeasuredTrust const measured{.levels = ft::LevelTrust::of_declaration(ft::SmtDeclaration::trusted)
                                                   .with(ft::TopologyLevel::sibling, ft::LevelConfidence::contradicted),
                                     .covered = topology.online_cpus()};
    profile.set_trust(measured);
    bool const is_planted = line == WakeLine::planted;
    if (is_planted) profile.set_futex_wake(ft::Nanoseconds{kPlantedWakeNanos});
    ::foundation::core::HeapText const text =
        ft::format_host_profile(kTest.cap().alloc, profile).expect("a profile of one group fits its capacity");
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::find(text.view(), "\nfutex-wake ").is_some() == is_planted);
    ::fixy::fs::TemporaryDirectory const owner = make_profile_directory();
    ft::ProfileDirectory const directory = profile_directory_of(owner);
    CRUCIBLE_TEST_ASSERT(kTest, write_profile(directory, identity, text.view()));

    static_cast<void>(
        cc::ParallelismRule::load_host_topology(startup, ::fixy::Option<ft::ProfileDirectory>::some(directory)));
    ft::HostTrust const trust = cc::ParallelismRule::host_trust();
    CRUCIBLE_TEST_ASSERT(kTest, trust.measured() == measured);
    ft::LevelTrust const core = trust.trust_of_core(topology, topology.online_cpus().first().expect("an online CPU"));
    CRUCIBLE_TEST_ASSERT(kTest, core.confidence(ft::TopologyLevel::sibling) == ft::LevelConfidence::contradicted);
    CRUCIBLE_TEST_ASSERT(kTest, core.is_trusted(ft::TopologyLevel::l3_group));

    ::fixy::Option<os::WaitNanoseconds> const wake = os::wait_facts_of_process(nondet()).wake;
    if (is_planted) {
        CRUCIBLE_TEST_ASSERT(kTest, wake.is_some_and([](os::WaitNanoseconds measure) noexcept {
            return measure.raw() == kPlantedWakeNanos;
        }));
    } else {
        CRUCIBLE_TEST_ASSERT(kTest, wake.is_none());
    }
    ::fixy::check::pass(kTest, "  the load keeps the trust and the futex wake of the profile\n");
}

[[nodiscard]] std::uint32_t argument_at(::fixy::os::Args const& arguments, std::size_t position) noexcept {
    return ::fixy::parse<std::uint32_t>(arguments.get(position).expect("the command is: PART PARTS").view())
        .expect("PART and PARTS are decimal integers");
}

// A load with no directory of host profiles reads no file: the kept profile
// has the defaults of the facts, and the wake cost stays unwritten.
void test_a_load_with_no_directory_keeps_the_defaults() {
    namespace cc = ::fixy::concurrent;
    CRUCIBLE_TEST_ASSERT(kTest, os::wait_facts_of_process(nondet()).wake.is_none());
    ::fixy::InitLoadCtx const startup{eff::testing::init()};
    static_cast<void>(cc::ParallelismRule::load_host_topology(startup));
    bool const has_defaults = cc::ParallelismRule::with_host_profile(
        [](ft::HostProfile const& profile) noexcept { return profile.origin() == ft::ProfileOrigin::Defaults; },
        []() noexcept { return false; });
    CRUCIBLE_TEST_ASSERT(kTest, has_defaults);
    CRUCIBLE_TEST_ASSERT(kTest, cc::ParallelismRule::host_trust()
                                    == ft::HostTrust::of_declaration(ft::SmtDeclaration::trusted));
    CRUCIBLE_TEST_ASSERT(kTest, os::wait_facts_of_process(nondet()).wake.is_none());
    ::fixy::check::pass(kTest, "  a load with no directory keeps the defaults and no wake cost\n");
}

// Runs part PART of kParts.
int run_part(::fixy::os::Args const& arguments) {
    std::uint32_t const part = argument_at(arguments, 1);
    std::uint32_t const parts = argument_at(arguments, 2);
    CRUCIBLE_TEST_ASSERT(kTest, parts == kParts && part < parts);
    if (part == 2) {
        test_a_load_with_no_directory_keeps_the_defaults();
    } else {
        test_the_load_keeps_the_profile(part == 0 ? WakeLine::planted : WakeLine::absent);
    }
    ::fixy::check::pass(kTest, "test_host_profile_load: part {} of {} PASSED\n", std::uint64_t{part},
                        std::uint64_t{parts});
    return 0;
}

}  // namespace

int main() { return run_part(::fixy::os::args()); }
