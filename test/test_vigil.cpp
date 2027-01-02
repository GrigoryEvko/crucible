// The test is several source files that compile as two units.
// test_vigil_depth_divergence_metadata.cpp includes the three files of its name,
// and this file includes each other file, so each unit compiles the Vigil one
// time.  Each file also parses alone (crucible_test of test/CMakeLists.txt):
//
//   vigil_rig.h                   the shared part
//   this file                     the persistence test and main
//   ..._divergence.cpp            the rig, and a divergence that drops what
//                                 the foreground has not observed
//   ..._producer.cpp              the producer role and its surface
//   ..._metadata.cpp              a region keeps its tensor metadata after
//                                 the foreground writes over the log
//   ..._depth.cpp                 the nesting depth of each op
//   ..._external.cpp              the data address of an external slot
//   ..._thread_names.cpp          the names of the threads of the pipeline

#include "vigil_rig.h"

#include <crucible/Cipher.h>
#include <crucible/Vigil.h>
#include <fixy/check/Check.h>
#include <fixy/os/Args.h>
#include <fixy/os/Process.h>
#include "vigil_harness.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

// The content hash and the numerics of the newest region of a Vigil, which the
// door reads in the body that lends the region.
struct NewestRegion {
    crucible::ContentHash content_hash{};
    crucible::NumericsHash numerics{};
};

[[nodiscard]] NewestRegion newest_region(crucible::Vigil& vigil) noexcept {
    return vigil
        .with_active_region(vigil.mint_producer_context(),
                            [](crucible::RegionNode const& region) noexcept {
                                return NewestRegion{.content_hash = region.content_hash, .numerics = region.numerics};
                            })
        .expect("the Vigil holds a newest region");
}

// True when the Vigil holds a newest region.
[[nodiscard]] bool has_newest_region(crucible::Vigil& vigil) noexcept {
    return vigil.with_active_region(vigil.mint_producer_context(), [](crucible::RegionNode const&) noexcept {})
        .is_some();
}

}  // namespace

using crucible::SchemaHash;
using crucible::ShapeHash;

// The startup load context of the test door, which each Vigil of the test
// takes.
[[nodiscard]] constexpr ::fixy::InitLoadCtx grant_startup() noexcept {
    return ::fixy::InitLoadCtx{::foundation::effects::testing::init()};
}

// The key of the store root at the path name under directory, which plan
// holds as a made root, so the mint of the set makes it.  The set of the plan
// outlives each Vigil of the store, because the Vigil holds a borrow of it.
[[nodiscard]] static crucible::Cipher::RootKey plan_store(::fixy::fs::RootPlan& plan, ::fixy::TextView directory,
                                                          ::fixy::TextView name) {
    ::foundation::os::PathText<::fixy::kPathBytes> path{};
    path.append(directory).expect("the store path fits the bound of the path");
    path.append(name).expect("the store path fits the bound of the path");
    return plan
        .add_made<::fixy::fs::directory_rights>(
            ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(path.c_text().view()))
                .expect("the store path is an absolute path"))
        .expect("the plan holds the store root");
}

// A Vigil whose store is the root of key in roots.
[[nodiscard]] static crucible::Vigil
vigil_of_store(::foundation::os::RootSetRef const& roots, crucible::Cipher::RootKey key,
               ::fixy::fs::LockReach reach = ::fixy::fs::LockReach::local_file_system) {
    return crucible::mint_vigil(grant_startup(),
                                crucible::Vigil::Config{.cipher_root = ::fixy::some(crucible::Vigil::CipherRoot{
                                                            .roots = roots, .key = key, .reach = reach})});
}

static crucible::TraceRing::Entry make_entry(SchemaHash schema_hash) {
    crucible::TraceRing::Entry e{};
    e.schema_hash = schema_hash;
    e.shape_hash = ShapeHash{0x1234};
    e.num_inputs = 1;
    e.num_outputs = 1;
    e.num_scalar_args = 0;
    e.op_flags = crucible::OpFlags{};
    return e;
}

static crucible::TensorMeta make_meta() {
    crucible::TensorMeta m{};
    m.set_shape(::crucible::vector_tensor_shape(::crucible::tensor_dim(8)));
    m.dtype = crucible::ScalarType::Float;
    m.device_type = crucible::DeviceType::CPU;
    m.device_idx = -1;
    m.layout = crucible::Layout::Strided;
    m.data_ptr = crucible::external_data_ptr(nullptr);
    return m;
}

static std::filesystem::path object_path_for(const std::filesystem::path& root, crucible::ContentHash hash) {
    char hex[16]{};
    uint64_t value = hash.raw();
    static constexpr char kHex[] = "0123456789abcdef";
    for (std::size_t i = 0; i < 16; ++i) {
        hex[15 - i] = kHex[value & 0x0FULL];
        value >>= 4;
    }
    return root / "objects" / std::string(hex, 2) / std::string(hex + 2, 14);
}

// True when a persist gave the refusal of the Vigil and no error of its store.
[[nodiscard]] static bool is_refused_with(::fixy::Result<::fixy::Unit, crucible::VigilPersistError> const& persisted,
                                          crucible::VigilPersistRefusal refusal) {
    return persisted.is_err_and([refusal](crucible::VigilPersistError const& error) noexcept {
        return error.match([refusal](crucible::VigilPersistRefusal const& given) noexcept { return given == refusal; },
                           [](crucible::StoreError const&) noexcept { return false; },
                           [](crucible::StoreCommitError const&) noexcept { return false; });
    });
}

// A store root under /dev/null, which is no directory, gives a Vigil with no
// store.  The Vigil reports the reason, and persist gives no_store.
static void test_store_that_does_not_open_gives_no_store() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    ::fixy::fs::RootPlan plan{};
    crucible::Cipher::RootKey const key = plan_store(plan, "/dev/null", "/store");
    const ::foundation::os::RootSet set = ::fixy::fs::mint_test_root_set(ctx, plan);
    crucible::Vigil vigil = vigil_of_store(set.ref(), key);
    if (vigil.has_store() || static_cast<bool>(vigil.head_hash())
        || !is_refused_with(vigil.persist(ctx), crucible::VigilPersistRefusal::no_store)) {
        ::fixy::fatal("a store path under /dev/null gave a Vigil with a store");
    }
    ::fixy::check::pass(kTest, "  store_that_does_not_open_gives_no_store: PASSED\n");
}

// The head of a store names an object that the store does not hold, so a
// load gives no region, and the Vigil reports the reason.  A Cipher of the
// test commits that head under directory.  The load runs in a child, so the
// test reads the report.  The child only loads: it reads files, allocates
// and writes the report, and it starts no thread and waits for none.
static void test_refused_load_reports_its_reason(::fixy::TextView directory) {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    ::fixy::fs::RootPlan plan{};
    crucible::Cipher::RootKey const key = plan_store(plan, directory, "/refused");
    const ::foundation::os::RootSet set = ::fixy::fs::mint_test_root_set(ctx, plan);
    {
        crucible::Cipher store =
            crucible::Cipher::open(ctx, ctx.cap().alloc, set.ref(), key).expect("the test opens its store");
        const auto open_view = store.mint_open_view(ctx);
        const crucible::StoredObject object =
            store.mint_test_stored_object(ctx, crucible::ContentHash{0x0123456789ABCDEFULL});
        store.record_event(ctx, open_view, object, ::fixy::session::StepId{1})
            .expect("the store commits a head that names no object");
    }
    crucible::Vigil vigil = vigil_of_store(set.ref(), key);
    if (!vigil.has_store()) ::fixy::fatal("the store of the test does not open");
    const ::fixy::process::ChildReport report =
        ::fixy::process::wait(::fixy::process::spawn_child(ctx,
                                                           [&vigil, &ctx] noexcept {
                                                               if (vigil.load(ctx, ctx.cap().alloc)) {
                                                                   ::fixy::fatal("a head with no object gave a region");
                                                               }
                                                           })
                                  .expect("the test starts a child"))
            .expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(
        kTest,
        ::fixy::find(report.output(), ::fixy::TextView{"[crucible] the Cipher store gives no region of its head: "})
            .is_some());
    CRUCIBLE_TEST_ASSERT(
        kTest,
        ::fixy::find(report.output(), crucible::load_error_text(crucible::LoadError::file_open_failed)).is_some());
    ::fixy::check::pass(kTest, "  refused_load_reports_its_reason: PASSED\n");
}

// The second process of the test below: a Vigil whose store root the first
// process owns.  It has no store, it records, and it ends with no error.
static int run_beside_the_owner_of_a_store(::fixy::CText root) {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    ::fixy::fs::RootPlan plan{};
    crucible::Cipher::RootKey const key = plan_store(plan, root.view(), "");
    const ::foundation::os::RootSet set = ::fixy::fs::mint_test_root_set(ctx, plan);
    crucible::Vigil vigil = vigil_of_store(set.ref(), key);
    if (vigil.has_store()) ::fixy::fatal("two processes own one store");
    if (!vigil.store_refusal().is_some_and([](crucible::StoreOpenError const& reason) noexcept {
            return reason == crucible::StoreOpenError::store_in_use;
        })) {
        ::fixy::fatal("a Vigil does not tell its caller that the store is in use");
    }
    divrig::feed_one_region(vigil, 0);
    crucible::test::flush_and_wait_region_published(kTest, vigil);
    if (!has_newest_region(vigil)) ::fixy::fatal("a Vigil with no store records no region");
    if (!is_refused_with(vigil.persist(ctx), crucible::VigilPersistRefusal::no_store)) {
        ::fixy::fatal("a Vigil with no store persists a region");
    }
    return 0;
}

// True when text holds the part one time.
[[nodiscard]] static bool holds_one_time(::fixy::TextView text, ::fixy::TextView part) noexcept {
    return ::fixy::find(text, part).is_some_and([text, part](std::size_t const& place) noexcept {
        const ::fixy::TextView rest =
            text.window(place + 1, text.size() - place - 1).expect("the rest is inside the text");
        return ::fixy::find(rest, part).is_none();
    });
}

// Two processes have one store root, as two ranks of a run with one
// configuration.  The first one owns the store.  The second one reports one time
// that its store does not open, and it runs on with no store.  The persist of the
// first one passes after that.
static void test_second_process_runs_with_no_store(::fixy::TextView directory) {
    namespace fp = ::fixy::process;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    ::foundation::os::PathText<::fixy::kPathBytes> root{};
    root.append(directory).expect("the store path fits the bound of the path");
    root.append(::fixy::TextView{"/shared"}).expect("the store path fits the bound of the path");
    ::fixy::fs::RootPlan plan{};
    crucible::Cipher::RootKey const key = plan_store(plan, root.c_text().view(), "");
    const ::foundation::os::RootSet set = ::fixy::fs::mint_test_root_set(ctx, plan);
    crucible::Vigil vigil = vigil_of_store(set.ref(), key);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.has_store() && vigil.store_refusal().is_none());
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(vigil.persist(ctx), crucible::VigilPersistRefusal::no_region)
                                    && "a persist before the first region commits nothing and tells why");
    divrig::feed_one_region(vigil, 0);
    crucible::test::flush_and_wait_region_published(kTest, vigil);

    fp::ProgramArguments arguments{};
    arguments.append(root.c_text().view()).expect("the argument of the second process fits the list");
    const fp::ProgramPath self = ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(
                                                                    ::fixy::TextView{"/proc/self/exe"}))
                                     .expect("the path of the program is a sanitized path");
    const fp::ChildReport report =
        fp::wait_program_within(fp::start_program(ctx, set.ref(), self, arguments, fp::ProgramEnvironment{})
                                    .expect("the second process starts"),
                                fp::WaitLimit{60000})
            .expect("the test waits for the second process");
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0) && "the second process runs on with no store");
    CRUCIBLE_TEST_ASSERT(kTest, holds_one_time(report.output(), ::fixy::TextView{"[crucible] the Cipher store at "})
                                    && holds_one_time(report.output(), crucible::Cipher::open_error_text(
                                                                           crucible::Cipher::OpenError::store_in_use))
                                    && "the second process reports one time that its store does not open");
    CRUCIBLE_TEST_ASSERT(kTest,
                         vigil.persist(ctx).is_ok() && "the owner of the store commits beside the second process");
    ::fixy::check::pass(kTest, "  second_process_runs_with_no_store: PASSED\n");
}

// The Vigil gives the statement of its configuration to the store.  The directory of
// the process in the proc file system is on no local file system, so the store opens
// there only with the statement.
static void test_statement_reaches_the_store() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    ::fixy::fs::RootPlan plan{};
    crucible::Cipher::RootKey const key =
        plan.add<::fixy::fs::directory_rights>(
                ::fixy::sanitize_absolute_path(
                    ::fixy::mint_tagged<::fixy::tags::source::External>(::fixy::TextView{"/proc/self"}))
                    .expect("the path of the test is an absolute path"))
            .expect("the plan holds the root of the test");
    const ::foundation::os::RootSet set = ::fixy::fs::mint_test_root_set(ctx, plan);
    const auto opens_with = [&set, key](::fixy::fs::LockReach reach) {
        return vigil_of_store(set.ref(), key, reach).has_store();
    };
    CRUCIBLE_TEST_ASSERT(kTest, !opens_with(::fixy::fs::LockReach::local_file_system));
    CRUCIBLE_TEST_ASSERT(kTest, opens_with(::fixy::fs::LockReach::stated_one_machine_and_mount));
    ::fixy::check::pass(kTest, "  statement_reaches_the_store: PASSED\n");
}

// The store of an earlier run holds the commits of the steps 1 to 10.  A new
// Vigil on that store starts its step after the last commit, so its persist
// commits at a later step.  The old Vigil started at the step 0, and its first
// persist ended the process at the order check of the store.  The persist runs
// in the process of the Vigil, because a child does not own the store.
static void test_store_of_an_earlier_run_takes_a_later_step(::fixy::TextView directory) {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    ::fixy::fs::RootPlan plan{};
    crucible::Cipher::RootKey const key = plan_store(plan, directory, "/earlier_run");
    const ::foundation::os::RootSet set = ::fixy::fs::mint_test_root_set(ctx, plan);
    {
        crucible::Cipher store =
            crucible::Cipher::open(ctx, ctx.cap().alloc, set.ref(), key).expect("the test opens its store");
        const auto open_view = store.mint_open_view(ctx);
        for (std::uint64_t step = 1; step <= 10; ++step) {
            store
                .record_event(ctx, open_view,
                              store.mint_test_stored_object(ctx, crucible::ContentHash{0x5A00000000000000ULL + step}),
                              ::fixy::session::StepId{step})
                .expect("the earlier run commits its step");
        }
    }
    crucible::Vigil vigil = vigil_of_store(set.ref(), key);
    if (!vigil.has_store()) ::fixy::fatal("the store of the earlier run does not open");
    divrig::feed_one_region(vigil, 0);
    crucible::test::flush_and_wait_region_published(kTest, vigil);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.persist(ctx).is_ok() && "a persist to the store of an earlier run commits");
    CRUCIBLE_TEST_ASSERT(kTest, vigil.current_step() > 10 && "the new run starts after the last committed step");
    ::fixy::check::pass(kTest, "  store_of_an_earlier_run_takes_a_later_step: PASSED\n");
}

// The eager word of a thread that flushes denormal floats.
static constexpr crucible::EagerNumerics kFlushing =
    crucible::EagerNumerics{}.with_mode(::foundation::core::kFpModeFlushToZero);

// A Vigil hashes each region that it publishes under the numerics policy and
// the eager word of its Config.  Two Vigils that record the same ops under two
// policies publish two content hashes.
static void test_region_hashes_under_the_numerics_of_the_config() {
    crucible::Vigil::Config strict_config;
    strict_config.numerics.determinism = crucible::ReductionDeterminism::BITEXACT_STRICT;
    strict_config.eager = kFlushing;
    crucible::Vigil strict = crucible::mint_vigil(grant_startup(), std::move(strict_config));
    crucible::Vigil ordered = crucible::mint_vigil(grant_startup(), {});
    divrig::feed_one_region(strict, 0);
    divrig::feed_one_region(ordered, 0);
    crucible::test::flush_and_wait_region_published(kTest, strict);
    crucible::test::flush_and_wait_region_published(kTest, ordered);

    const NewestRegion strict_region = newest_region(strict);
    const NewestRegion ordered_region = newest_region(ordered);
    crucible::NumericsPolicy strict_policy{};
    strict_policy.determinism = crucible::ReductionDeterminism::BITEXACT_STRICT;
    CRUCIBLE_TEST_ASSERT(kTest,
                         strict_region.numerics == crucible::compute_numerics_hash(strict_policy, kFlushing).value());
    CRUCIBLE_TEST_ASSERT(kTest, ordered_region.numerics == crucible::kDefaultNumerics.value());
    CRUCIBLE_TEST_ASSERT(kTest, strict_region.content_hash != ordered_region.content_hash
                                    && "the numerics of the run separate two regions of the same ops");
    ::fixy::check::pass(kTest, "  region_hashes_under_the_numerics_of_the_config: PASSED\n");
}

// The Config of a Vigil whose store is the root of key in roots, under the
// numerics policy.
[[nodiscard]] static crucible::Vigil::Config config_with_store(::foundation::os::RootSetRef const& roots,
                                                               crucible::Cipher::RootKey key,
                                                               crucible::NumericsPolicy policy) {
    return crucible::Vigil::Config{.cipher_root = ::fixy::some(crucible::Vigil::CipherRoot{.roots = roots, .key = key}),
                                   .numerics = policy};
}

// A region replays only under the numerics that its content hash folds.  A
// Vigil under the default policy replays a region with a memory plan and
// stores it.  A Vigil under another policy loads that region and records, and
// a Vigil under the default policy loads it and replays it.  The old doors of
// the replay read no numerics, so the second Vigil replayed the region.
static void test_region_of_other_numerics_does_not_replay(::fixy::TextView directory) {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    ::fixy::fs::RootPlan plan{};
    crucible::Cipher::RootKey const key = plan_store(plan, directory, "/numerics");
    const ::foundation::os::RootSet set = ::fixy::fs::mint_test_root_set(ctx, plan);
    {
        crucible::Vigil recorder =
            crucible::mint_vigil(grant_startup(), config_with_store(set.ref(), key, crucible::NumericsPolicy{}));
        divrig::feed_one_region(recorder, 0);
        crucible::test::flush_and_wait_region_published(kTest, recorder);
        for (uint32_t i = 0; i < divrig::NUM_OPS; i++) {
            auto aligned = divrig::op_at(3, i);
            (void)crucible::test::dispatch_synthetic(recorder, aligned.entry, aligned.metas, aligned.n_metas);
        }
        CRUCIBLE_TEST_ASSERT(kTest, recorder.context().is_compiled() && "the recorder replays its region");
        CRUCIBLE_TEST_ASSERT(kTest, recorder.persist(ctx).is_ok() && "the recorder stores its region");
    }

    crucible::NumericsPolicy strict{};
    strict.determinism = crucible::ReductionDeterminism::BITEXACT_STRICT;
    {
        crucible::Vigil other = crucible::mint_vigil(grant_startup(), config_with_store(set.ref(), key, strict));
        CRUCIBLE_TEST_ASSERT(kTest, other.load(ctx, ctx.cap().alloc) && "the store gives the region of its head");
        CRUCIBLE_TEST_ASSERT(kTest, !other.context().is_compiled() && "a region of other numerics must not replay");
        CRUCIBLE_TEST_ASSERT(kTest, !other.is_compiled());
    }

    crucible::Vigil same =
        crucible::mint_vigil(grant_startup(), config_with_store(set.ref(), key, crucible::NumericsPolicy{}));
    CRUCIBLE_TEST_ASSERT(kTest, same.load(ctx, ctx.cap().alloc) && "the store gives the region of its head");
    CRUCIBLE_TEST_ASSERT(kTest, same.context().is_compiled() && "the region replays under its own numerics");
    ::fixy::check::pass(kTest, "  region_of_other_numerics_does_not_replay: PASSED\n");
}

// The count of the ops of the region of a replay that were recorded with gradients on.
[[nodiscard]] static uint32_t count_ops_with_gradients(crucible::Vigil const& vigil) {
    return vigil.context()
        .with_active_region([](crucible::RegionNode const& region) noexcept {
            uint32_t count = 0;
            for (crucible::TraceEntry const& op : region.ops.view())
                count += op.grad_enabled ? 1 : 0;
            return count;
        })
        .expect("the Vigil replays a region");
}

// The content hash of a region leaves the gradient mode of an op out (TraceEntry::HashRule of
// crucible/MerkleDag.h).  So a store holds one region for a loop with gradients on and for the
// loop with gradients off.  One Vigil records the loop with gradients on and stores the region,
// and a second one gets the same name with gradients off.  A third one loads the region and
// replays the loop with gradients off, because no guard reads the mode.  The region then still
// says that gradients are on.  So the modes in a loaded region are those of its recording, and
// a kernel must not take them for the modes of the run.
static void test_loaded_region_replays_under_another_gradient_mode(::fixy::TextView directory) {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    ::fixy::fs::RootPlan plan{};
    crucible::Cipher::RootKey const key = plan_store(plan, directory, "/gradients");
    const ::foundation::os::RootSet set = ::fixy::fs::mint_test_root_set(ctx, plan);
    const auto replay_one_iteration = [](crucible::Vigil& vigil, crucible::OpFlags flags) {
        crucible::ReplayStatus last = crucible::ReplayStatus::DIVERGED;
        for (uint32_t i = 0; i < divrig::NUM_OPS; i++) {
            auto live = divrig::op_at(3, i);
            live.entry.op_flags = flags;
            last = crucible::test::dispatch_synthetic(vigil, live.entry, live.metas, live.n_metas).status();
        }
        return last;
    };
    const crucible::OpFlags with_gradients = crucible::OpFlags{}.with_grad_enabled();
    crucible::ContentHash stored{};
    {
        crucible::Vigil recorder =
            crucible::mint_vigil(grant_startup(), config_with_store(set.ref(), key, crucible::NumericsPolicy{}));
        divrig::feed_one_region(recorder, 0, with_gradients);
        crucible::test::flush_and_wait_region_published(kTest, recorder);
        (void)replay_one_iteration(recorder, with_gradients);
        CRUCIBLE_TEST_ASSERT(kTest, recorder.persist(ctx).is_ok() && "the recorder stores its region");
        stored = newest_region(recorder).content_hash;
    }
    crucible::Vigil without_gradients = crucible::mint_vigil(grant_startup(), {});
    divrig::feed_one_region(without_gradients, 0);
    crucible::test::flush_and_wait_region_published(kTest, without_gradients);
    CRUCIBLE_TEST_ASSERT(kTest, newest_region(without_gradients).content_hash == stored);

    crucible::Vigil loader =
        crucible::mint_vigil(grant_startup(), config_with_store(set.ref(), key, crucible::NumericsPolicy{}));
    CRUCIBLE_TEST_ASSERT(kTest, loader.load(ctx, ctx.cap().alloc) && "the store gives the region of its head");
    CRUCIBLE_TEST_ASSERT(kTest, replay_one_iteration(loader, {}) == crucible::ReplayStatus::COMPLETE);
    CRUCIBLE_TEST_ASSERT(kTest, loader.diverged_count() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, count_ops_with_gradients(loader) == divrig::NUM_OPS);
    ::fixy::check::pass(kTest, "  loaded_region_replays_under_another_gradient_mode: PASSED\n");
}

// Repeated loads of one head keep only the regions that the foreground can
// still read.  Each load puts its region in an arena of its own, and the
// next load ends each arena whose region no holder names.  The holders name
// three loaded regions: the first, which the region cache keeps for its
// content hash, the one before the last, which the replay held at the last
// load, and the last.  The old Vigil put each loaded region in one arena that
// never ended its bytes.  The store of
// test_region_of_other_numerics_does_not_replay holds the head.
static void test_repeated_loads_keep_a_bounded_heap(::fixy::TextView directory) {
    constexpr uint32_t kLoads = 2000;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    ::fixy::fs::RootPlan plan{};
    crucible::Cipher::RootKey const key = plan_store(plan, directory, "/numerics");
    const ::foundation::os::RootSet set = ::fixy::fs::mint_test_root_set(ctx, plan);
    crucible::Vigil loader =
        crucible::mint_vigil(grant_startup(), config_with_store(set.ref(), key, crucible::NumericsPolicy{}));
    const crucible::VigilFgCtx fg = loader.mint_producer_context();
    for (uint32_t load = 0; load < kLoads; ++load) {
        CRUCIBLE_TEST_ASSERT(ctx, loader.load(ctx, ctx.cap().alloc));
        CRUCIBLE_TEST_ASSERT(ctx, loader.kept_load_count(fg) <= 3);
    }
    CRUCIBLE_TEST_ASSERT(ctx, loader.context().is_compiled());
    CRUCIBLE_TEST_ASSERT(ctx, loader.kept_load_count(fg) == 3);
    ::fixy::check::pass(kTest, "  repeated_loads_keep_a_bounded_heap: PASSED\n");
}

// A change of the eager word stops the replay of the region of the old word,
// counts one divergence, and the pipeline cuts the next region under the new
// word, which replays.  The dispatch that activates a region and the
// dispatch that completes it report a region entry, and no other dispatch
// does.  The old Vigil had no door for the eager word after the attach, so
// the region of the old word kept on replaying.
static void test_eager_word_change_is_a_divergence() {
    crucible::Vigil vigil = crucible::mint_vigil(grant_startup(), {});
    const crucible::VigilFgCtx fg = vigil.mint_producer_context();
    divrig::feed_one_region(vigil, 0);
    crucible::test::flush_and_wait_region_published(kTest, vigil);
    uint32_t entries = 0;
    for (uint32_t i = 0; i < divrig::NUM_OPS; i++) {
        auto aligned = divrig::op_at(3, i);
        const crucible::DispatchResult result =
            crucible::test::dispatch_synthetic(vigil, aligned.entry, aligned.metas, aligned.n_metas);
        if (result.enters_region()) {
            ++entries;
            CRUCIBLE_TEST_ASSERT(kTest, (i + 1 == divrig::K || i + 1 == divrig::NUM_OPS)
                                            && "only the activation and the completion of the region report an entry");
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, entries == 2 && "the activation and the completion each report a region entry");
    CRUCIBLE_TEST_ASSERT(kTest,
                         vigil.context().is_compiled() && "the foreground replays the region of the attach word");
    const crucible::ContentHash attach_hash = newest_region(vigil).content_hash;
    const uint64_t diverged = vigil.diverged_count();

    vigil.observe_eager_numerics(fg, crucible::EagerNumerics{});
    CRUCIBLE_TEST_ASSERT(kTest, vigil.context().is_compiled() && vigil.diverged_count() == diverged
                                    && "the same word changes nothing");

    vigil.observe_eager_numerics(fg, kFlushing);
    CRUCIBLE_TEST_ASSERT(kTest,
                         !vigil.context().is_compiled() && !vigil.is_compiled() && "a changed word stops the replay");
    CRUCIBLE_TEST_ASSERT(kTest, vigil.diverged_count() == diverged + 1 && "a changed word counts one divergence");
    CRUCIBLE_TEST_ASSERT(kTest, vigil.eager_numerics() == kFlushing);

    divrig::feed_one_region(vigil, 4);
    crucible::test::flush_and_wait_region_published(kTest, vigil);
    const NewestRegion flushed = newest_region(vigil);
    CRUCIBLE_TEST_ASSERT(
        kTest, flushed.numerics == crucible::compute_numerics_hash(crucible::NumericsPolicy{}, kFlushing).value()
                   && "the region after the change holds the hash of the new word");
    CRUCIBLE_TEST_ASSERT(kTest,
                         flushed.content_hash != attach_hash && "the new word gives the region a new content hash");
    for (uint32_t i = 0; i < divrig::NUM_OPS; i++) {
        auto aligned = divrig::op_at(7, i);
        (void)crucible::test::dispatch_synthetic(vigil, aligned.entry, aligned.metas, aligned.n_metas);
    }
    CRUCIBLE_TEST_ASSERT(kTest, vigil.context().is_compiled() && "the region of the new word replays");
    CRUCIBLE_TEST_ASSERT(kTest, vigil.diverged_count() == diverged + 1);
    ::fixy::check::pass(kTest, "  eager_word_change_is_a_divergence: PASSED\n");
}

#include "test_vigil_external.cpp"
#include "test_vigil_producer.cpp"
#include "test_vigil_thread_names.cpp"

int main() {
    // The one argument is the store root of the second process of a case.
    const ::fixy::os::Args arguments = ::fixy::os::args();
    for (const ::fixy::CText root : arguments.get(1))
        return run_beside_the_owner_of_a_store(root);
    test_region_hashes_under_the_numerics_of_the_config();
    test_eager_word_change_is_a_divergence();
    test_vigil::test_divergence_drops_the_unobserved_region();
    test_vigil::test_divergence_drops_the_regions_of_the_backlog();
    test_vigil::test_divergence_drops_a_half_finished_alignment();
    test_vigil::test_rollback_drops_the_region_in_the_slot();
    test_vigil::test_rollback_drops_the_region_on_its_way();
    test_vigil::test_rollback_closes_an_open_alignment();
    test_vigil::test_region_store_stays_bounded();
    test_vigil::test_small_region_store_discards_and_counts();
    test_vigil::test_full_region_store_sweeps_again();
    test_vigil::test_full_region_store_counts_each_drop();
    test_vigil::test_divergence_leaves_no_stale_active_region();
    test_vigil::test_same_region_keeps_the_alignment();
    test_vigil::test_record_op_claims_the_producer_role();
    test_vigil::test_counters_count_the_recorded_op();
    test_vigil::test_each_record_moves_the_head_by_one_op();
    test_vigil::test_foreground_reads_the_iteration_count();
    test_vigil::test_region_keeps_its_metadata_after_the_log_wraps();
    test_vigil::test_region_keeps_the_depth_of_each_op();
    test_vigil::test_region_keeps_the_depth_past_a_growth_of_the_held_ops();
    test_vigil::test_op_nest_counts_the_open_records();
    test_vigil::test_unrecorded_op_gives_its_opaque_op();
    test_vigil::test_a_nest_dispatches_its_op_at_its_depth();
    test_vigil::test_opaque_op_builds_a_region();
    test_vigil::test_replay_diverges_at_the_close_of_a_nest();
    test_vigil::test_raise_in_each_iteration_after_a_replay_replays_the_opaque_op();
    test_vigil::test_external_follows_the_live_op();
    test_vigil::test_views_of_an_external_bind_its_storage();
    test_vigil::test_internal_slot_of_a_nest_keeps_its_pool_bytes();
    test_vigil::test_register_external_checks_the_plan();
    test_vigil::test_an_input_with_no_address_empties_its_slot();
    test_vigil::test_a_second_reader_with_no_address_empties_the_slot();
    test_vigil::test_a_reader_of_a_written_external_binds_its_slot();
    test_vigil::test_a_start_in_the_middle_gives_no_recorded_storage();
    test_vigil::test_an_external_waits_for_its_reader_in_each_iteration();
    test_vigil::test_each_pipeline_thread_has_its_name();
    test_store_that_does_not_open_gives_no_store();
    test_statement_reaches_the_store();

    char tmpdir[] = "/tmp/crucible_vigil_XXXXXX";
    char* dir = mkdtemp(tmpdir);
    CRUCIBLE_TEST_ASSERT(kTest, dir != nullptr);

    // The text of the path copies each character of the directory, and the
    // store of the Vigil below is the directory itself.
    ::fixy::GrowText directory = ::fixy::mint_grow_text(::fixy::kPathBytes);
    for (std::size_t index = 0; dir[index] != '\0'; ++index) {
        directory.append(::foundation::effects::testing::test().alloc, dir[index])
            .expect("the directory fits the bound of the path");
    }
    ::fixy::fs::RootPlan plan{};
    crucible::Cipher::RootKey const key = directory.with_view([&plan](::fixy::TextView path) {
        test_refused_load_reports_its_reason(path);
        test_store_of_an_earlier_run_takes_a_later_step(path);
        test_second_process_runs_with_no_store(path);
        test_region_of_other_numerics_does_not_replay(path);
        test_loaded_region_replays_under_another_gradient_mode(path);
        test_repeated_loads_keep_a_bounded_heap(path);
        return plan_store(plan, path, "");
    });
    const ::foundation::os::RootSet set = ::fixy::fs::mint_test_root_set(kTest, plan);
    crucible::Vigil vigil = vigil_of_store(set.ref(), key);

    CRUCIBLE_TEST_ASSERT(kTest, !vigil.is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, vigil.current_step() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, !has_newest_region(vigil));

    // Fifteen ops, as three repeats of the same five schema hashes. The
    // detector needs a signature of five, then a first match, then a second
    // match before it confirms a boundary, so three repeats is the minimum
    // that produces a region. Each op carries two tensor metas, one in and
    // one out, or the trace cannot be rebuilt.

    const SchemaHash schemas[5] = {SchemaHash{0xAA01}, SchemaHash{0xBB02}, SchemaHash{0xCC03}, SchemaHash{0xDD04},
                                   SchemaHash{0xEE05}};
    const crucible::TensorMeta meta = make_meta();
    const ::fixy::FixedArray<crucible::TensorMeta, 2> io_metas{meta, meta};  // [0]=input, [1]=output

    for (int iter = 0; iter < 3; iter++) {
        for (int j = 0; j < 5; j++) {
            auto e = make_entry(schemas[j]);
            const bool ok = crucible::test::record_synthetic(vigil, e, io_metas, 2);
            CRUCIBLE_TEST_ASSERT(kTest, ok && "record_op must succeed (ring not full)");
        }
    }

    crucible::test::flush_and_wait_region_published(kTest, vigil);

    // A published region is not a replay. The mode turns COMPILED only when
    // the foreground aligns to the region and activates the context, and
    // this test dispatches nothing after the flush.
    CRUCIBLE_TEST_ASSERT(kTest, vigil.has_pending_region());
    CRUCIBLE_TEST_ASSERT(kTest, !vigil.is_compiled() && "publication alone must not report a replay");
    CRUCIBLE_TEST_ASSERT(kTest, !vigil.context().is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, has_newest_region(vigil));
    CRUCIBLE_TEST_ASSERT(kTest, vigil.current_step() >= 1);
    const auto object_path = object_path_for(dir, newest_region(vigil).content_hash);
    CRUCIBLE_TEST_ASSERT(kTest, !std::filesystem::exists(object_path)
                                    && "background Vigil callback must not pre-store Cipher objects");
    CRUCIBLE_TEST_ASSERT(kTest, !std::filesystem::exists(std::string(dir) + "/HEAD")
                                    && "background Vigil callback must not advance Cipher HEAD");

    // The store writes and flushes files, so persist takes a context whose row
    // admits IO and Block.
    const bool persisted = vigil.persist(::fixy::TestRunnerCtx{::foundation::effects::testing::test()}).is_ok();
    CRUCIBLE_TEST_ASSERT(kTest, persisted && "persist() must succeed with a store root");
    CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(vigil.head_hash()) && "Cipher HEAD must be non-zero after persist()");
    CRUCIBLE_TEST_ASSERT(kTest, std::filesystem::exists(object_path)
                                    && "foreground persist() must be the direct Cipher object writer");

    std::ifstream hf(std::string(dir) + "/HEAD");
    CRUCIBLE_TEST_ASSERT(kTest, hf.is_open() && "HEAD file must exist on disk after persist()");
    std::string head_hex;
    std::getline(hf, head_hex);
    CRUCIBLE_TEST_ASSERT(kTest, !head_hex.empty() && "HEAD file must be non-empty");

    int region_exec_count = 0;
    crucible::ContentHash exec_region_hash{};

    const bool replayed = vigil.replay(
        // Guard evaluation. The region is linear, so there is no guard.
        [](const crucible::Guard&) -> int64_t { return 0; },
        // Region execution.
        [&region_exec_count, &exec_region_hash](const crucible::RegionNode& r) {
            region_exec_count++;
            exec_region_hash = r.content_hash;
        });

    CRUCIBLE_TEST_ASSERT(kTest, replayed && "replay() must return true for a linear region");
    CRUCIBLE_TEST_ASSERT(kTest,
                         region_exec_count == 1 && "RegionExec must be called exactly once for a single-region DAG");
    CRUCIBLE_TEST_ASSERT(kTest, exec_region_hash == newest_region(vigil).content_hash
                                    && "replay() must execute the active region");

    // The stored region has no memory plan: its tensors have no data.  A load
    // of it while the context replays a different region stops that replay,
    // because the loaded region is the active region and cannot replay.
    const crucible::ContentHash stored_hash = newest_region(vigil).content_hash;
    CRUCIBLE_TEST_ASSERT(kTest, vigil.with_active_region(vigil.mint_producer_context(),
                                                         [](crucible::RegionNode const& region) noexcept {
                                                             return region.plan.is_none();
                                                         })
                                        .value_or(false)
                                    && "the stored region must have no memory plan");
    divrig::feed_one_region(vigil, 0);
    crucible::test::flush_and_wait_region_published(kTest, vigil);
    for (uint32_t i = 0; i < divrig::NUM_OPS; i++) {
        auto aligned = divrig::op_at(3, i);
        (void)crucible::test::dispatch_synthetic(vigil, aligned.entry, aligned.metas, aligned.n_metas);
    }
    CRUCIBLE_TEST_ASSERT(kTest,
                         vigil.context().is_compiled() && "the foreground must align on the region with tensors");

    CRUCIBLE_TEST_ASSERT(kTest, vigil.load(::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                                           ::foundation::effects::testing::test().alloc)
                                    && "load() must find the stored head");
    CRUCIBLE_TEST_ASSERT(kTest, newest_region(vigil).content_hash == stored_hash
                                    && "load() must make the stored region active");
    CRUCIBLE_TEST_ASSERT(kTest, !vigil.context().is_compiled()
                                    && "the context replays a region that is not the active region");
    CRUCIBLE_TEST_ASSERT(kTest,
                         !vigil.is_compiled() && "the mode reports a replay of a region that is not the active region");

    std::filesystem::remove_all(dir);

    ::fixy::check::pass(kTest, "test_vigil: all tests passed\n");
    return 0;
}
