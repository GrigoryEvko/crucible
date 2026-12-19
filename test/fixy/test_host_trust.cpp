// The trust of the host in the cell of fixy/concurrent/ParallelismRule.h:
// the SMT declaration before the load, and the measure of the profile that
// the load reads from the directory of the host profiles after it.  The test
// launcher gives the test an empty directory of host profiles of its own in
// the build directory (CRUCIBLE_HOST_PROFILE_DIR), so the test never reads or
// writes the cache of the user.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/os/Environment.h>
#include <fixy/os/Fs.h>
#include <fixy/os/HostProfile.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/Path.h>
#include <fixy/os/Topology.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PathText.h>

#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace ft = ::fixy::topology;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// Writes text into the file of the identity in the directory of the profiles
// of the switches of the process, and gives whether the write ended.
[[nodiscard]] bool write_user_profile(ft::HostIdentity const& identity, ::fixy::TextView text) {
    ft::ProfileDirectory const directory = ft::host_profile_directory_of(*::fixy::env::switches())
                                               .expect("the test launcher sets CRUCIBLE_HOST_PROFILE_DIR");
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::find(directory.c_text().view(), "/test-host-profiles/").is_some()
                                    && ::fixy::ends_with(directory.c_text().view(), "/test_host_trust"));
    ::fixy::AbsolutePath const root =
        ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(directory.c_text().view()))
            .expect("the directory of the profiles is an absolute path");
    ::fixy::FixedText<32> const name = ft::profile_file_name(identity);
    ::foundation::os::PathText<64> leaf{};
    leaf.append(name.view()).expect("a name fits 64 characters");
    return ::fixy::fs::open_root_directory(kTest, root)
        .match(
            [&leaf, text](::fixy::fs::DirectoryHandle handle) noexcept {
                return ::fixy::fs::replace_file_at<::fixy::fs::atomicity::Rename>(kTest, handle.ref(), leaf.c_text(),
                                                                                  text)
                    .is_ok();
            },
            [](::foundation::os::Errno) noexcept { return false; });
}

// The cell gives the declaration before the load, and the measured trust of
// the kept file of the user after it.
void test_trust_comes_from_the_kept_profile() {
    namespace cc = ::fixy::concurrent;
    CRUCIBLE_TEST_ASSERT(kTest, cc::ParallelismRule::host_trust()
                                    == ft::HostTrust::of_declaration(ft::SmtDeclaration::trusted));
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
    ::foundation::core::HeapText const text =
        ft::format_host_profile(kTest.cap().alloc, profile).expect("a profile of one group fits its capacity");
    CRUCIBLE_TEST_ASSERT(kTest, write_user_profile(identity, text.view()));

    static_cast<void>(cc::ParallelismRule::load_host_topology(startup));
    ft::HostTrust const trust = cc::ParallelismRule::host_trust();
    CRUCIBLE_TEST_ASSERT(kTest, trust.measured() == measured);
    ft::LevelTrust const core = trust.trust_of_core(topology, topology.online_cpus().first().expect("an online CPU"));
    CRUCIBLE_TEST_ASSERT(kTest, core.confidence(ft::TopologyLevel::sibling) == ft::LevelConfidence::contradicted);
    CRUCIBLE_TEST_ASSERT(kTest, core.is_trusted(ft::TopologyLevel::l3_group));
    ::fixy::check::pass(kTest, "  the trust of the host is the declaration, then the measure of the kept profile\n");
}

}  // namespace

int main() {
    test_trust_comes_from_the_kept_profile();
    ::fixy::check::pass(kTest, "test_host_trust: ALL PASSED\n");
    return 0;
}
