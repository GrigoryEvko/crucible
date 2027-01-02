// The running kernel accepts each embedded BPF object through the loader of
// crucible/perf/detail/BpfLoad.h, which uses no libbpf.
//
// The test reads the model of each object, loads its maps and each of its
// programs, and attaches none.  The model tells the rights that a load needs:
//   * trace: CAP_BPF and CAP_PERFMON
//   * network: an xdp, tc, sockops or sk_msg program needs CAP_NET_ADMIN too
//   * steal time: a program that names a variable of the kernel needs the
//     record steal_time, which only the kernel of a KVM guest whose host shares
//     steal time has
// ctest runs the binary one time for each of these rights, because one exit
// code cannot say that a part of the objects loaded.  The argument names the
// rights, and no argument names trace.  A run whose rights the process lacks
// ends with the exit code of a skip (skipped_test.h).
//
// Each run reads the global ids of its thread first, as the load of a facade
// does.  In the first pid namespace they are the ids of getpid and gettid, and
// a child of a fork gets ids of its own.
//
// The run of the trace objects also reads the maps of sched_switch through
// their typed borrows, and it gives a load the type records of another kernel,
// whose refusal must carry its text in the log.  test_bpf_load_prepare.cpp has
// the refusals of the prepare, which need no kernel.

#include <crucible/perf/detail/BpfHub.h>
#include <crucible/perf/detail/BpfLoad.h>
#include <crucible/perf/detail/BpfObjects.h>
#include <crucible/perf/detail/BpfModel.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Args.h>
#include <fixy/os/Bpf.h>
#include <fixy/os/Btf.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Hypervisor.h>

#include "bpf_embedded_objects.h"
#include "bpf_object_model.h"
#include "perf_capabilities.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace perf = crucible::perf::detail;

namespace {

namespace eff = ::foundation::effects;
namespace bpf = ::fixy::bpf;
namespace btf = ::fixy::btf;

using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
using LoadText = perf::LoadText<65536>;

// The rights that the load of one object needs.
enum class LoadRights : std::uint8_t {
    trace,
    network,
    steal_time,
};

// The rights of the load of model, from its program types and its uses.
[[nodiscard]] LoadRights rights_of(perf::ObjectModel const& model) noexcept {
    for (perf::ObjectUse const& use : model.uses) {
        bool const is_variable = use.target.match([](perf::WholeMap const&) noexcept { return false; },
                                                  [](perf::MapByte const&) noexcept { return false; },
                                                  [](perf::KernelVariable const&) noexcept { return true; });
        if (is_variable) return LoadRights::steal_time;
    }
    for (perf::ObjectProgram const& program : model.programs) {
        bool const is_network = program.type == bpf::ProgramType::xdp || program.type == bpf::ProgramType::sched_cls
                             || program.type == bpf::ProgramType::sock_ops || program.type == bpf::ProgramType::sk_msg;
        if (is_network) return LoadRights::network;
    }
    return LoadRights::trace;
}

// True on a KVM guest whose host shares steal time.  The facts of a
// hypervisor come from CPUID, so a host that is no x86 host has none.
[[nodiscard]] bool is_kvm_with_steal_time() noexcept {
#if defined(__x86_64__)
    for (::foundation::os::HypervisorFacts const& facts : ::foundation::os::read_hypervisor_facts()) {
        for (::foundation::os::KvmFacts const& kvm : facts.kvm) {
            return kvm.features.named.test(::foundation::os::KvmFeature::steal_time);
        }
    }
#endif
    return false;
}

// True when the process holds rights.
[[nodiscard]] bool holds(LoadRights rights) noexcept {
    if (!crucible::test::can_load_bpf()) return false;
    if (rights == LoadRights::network) return crucible::test::can_load_network_bpf();
    return rights == LoadRights::trace || is_kvm_with_steal_time();
}

using crucible::perf::SystemCallForm;

// The programs of an object that a load makes: none, or the ones of one target with the
// programs of each form of many functions that the kernel attaches.
struct Programs final {
    bool has_one_target = false;
    bool has_traced = false;
    bool has_probed = false;
};

// True when a load of wanted makes program.
[[nodiscard]] bool is_wanted(Programs wanted, perf::ObjectProgram const& program) noexcept {
    if (!perf::traces_many_functions(program)) return wanted.has_one_target;
    bool const is_traced = perf::call_form_of(program) == ::fixy::some(SystemCallForm::traced_functions);
    return is_traced ? wanted.has_traced : wanted.has_probed;
}

// The programs of model that kernel can take.
[[nodiscard]] Programs programs_for(perf::ObjectModel const& model, perf::KernelRecords const& kernel) noexcept {
    return kernel.match(
        [&model](btf::TargetRecords const& records) noexcept {
            return Programs{
                .has_one_target = true,
                .has_traced = perf::attaches_many_functions(model, records, SystemCallForm::traced_functions),
                .has_probed = perf::attaches_many_functions(model, records, SystemCallForm::probed_functions)};
        },
        [](btf::KernelRecordsError const&) noexcept { return Programs{.has_one_target = true}; });
}

// The load of the maps of model and of the programs that wanted names.  An object
// that watches a process gets the one of task.
[[nodiscard]] ::fixy::Result<perf::LoadedObject, perf::ObjectLoadRefusal>
load(::fixy::TextView name, perf::ObjectModel model, perf::KernelRecords const& kernel, perf::GlobalTaskRef task,
     Programs wanted, LoadText& text) noexcept {
    auto const caps = eff::testing::test();
    IoBlockCtx const ctx{caps};
    ::fixy::Option<perf::GlobalTaskRef> watched{};
    if (model.watched_process.is_some()) watched = ::fixy::some(task);
    perf::ObjectLoadOptions const options{.name = name, .watched = watched};
    return perf::load_object(
        ctx, caps.alloc, std::move(model), kernel, options,
        [wanted](perf::ProgramPlace, perf::ObjectProgram const& program) noexcept {
            return is_wanted(wanted, program);
        },
        text);
}

// The counts of the objects of a run.
struct Counts {
    std::size_t objects = 0;
    std::size_t loaded = 0;
    std::size_t programs = 0;
};

// Loads each object whose load needs rights.
void load_each_object(LoadRights rights, perf::KernelRecords const& kernel, perf::GlobalTaskRef task) noexcept {
    Counts counts{};
    LoadText text{};
    auto const visit = [&](::fixy::TextView name, perf::ObjectBytes bytes) noexcept {
        ++counts.objects;
        perf::ObjectModel model = crucible::test::model_of(name, bytes);
        if (rights_of(model) != rights) return;
        Programs const wanted = programs_for(model, kernel);
        std::size_t programs = 0;
        for (perf::ObjectProgram const& program : model.programs)
            programs += is_wanted(wanted, program) ? 1U : 0U;
        ::fixy::Result<perf::LoadedObject, perf::ObjectLoadRefusal> loaded =
            load(name, std::move(model), kernel, task, wanted, text);
        for (perf::ObjectLoadRefusal const refusal : loaded.err())
            perf::report_load_refusal(name, refusal, text);
        CRUCIBLE_TEST_ASSERT(kTest, loaded.is_ok());
        perf::LoadedObject const object = std::move(loaded).expect("the kernel took the object");
        CRUCIBLE_TEST_ASSERT(kTest, object.programs().size() == programs);
        ::fixy::report(::fixy::Sink::Out, "  {}: {} programs\n", name, programs);
        ++counts.loaded;
        counts.programs += programs;
    };
    crucible::test::for_each_perf_object(visit);
    crucible::test::for_each_stub_object(visit);
    CRUCIBLE_TEST_ASSERT(kTest, counts.objects == crucible::test::kPerfObjects + crucible::test::kStubObjects);
    CRUCIBLE_TEST_ASSERT(kTest, counts.loaded != 0);
    ::fixy::check::pass(kTest, "  load_each_object: {} objects with {} programs\n", counts.loaded, counts.programs);
}

// True when the map of name of object has no borrow as a map of Key and Value,
// for the reason refusal.
template <class Key, class Value>
[[nodiscard]] bool has_no_typed_map(perf::LoadedObject const& object, ::fixy::TextView name,
                                    perf::MapLookupRefusal refusal) noexcept {
    return object.typed_map<Key, Value>(name).match(
        [](auto) noexcept { return false; },
        [refusal](perf::MapLookupRefusal found) noexcept { return found == refusal; });
}

// A load with no program gives the maps alone.  A typed borrow of a map moves
// whole values, and a map gives no borrow of another type.
void test_reads_typed_maps(perf::KernelRecords const& kernel, perf::GlobalTaskRef task) noexcept {
    IoBlockCtx const ctx{eff::testing::test()};
    LoadText text{};
    perf::LoadedObject const object =
        load("sched_switch", crucible::test::model_of("sched_switch", perf::sched_switch_bpf_object()), kernel, task,
             Programs{}, text)
            .expect("the kernel took the maps");
    CRUCIBLE_TEST_ASSERT(kTest, object.programs().size() == 0 && object.maps().size() == 8);

    auto const threads = object.typed_map<std::uint32_t, std::uint8_t>("our_tids").expect("the types agree");
    CRUCIBLE_TEST_ASSERT(kTest, bpf::lookup_bpf_map(ctx, threads, std::uint32_t{77}).expect("the lookup").is_none());
    CRUCIBLE_TEST_ASSERT(kTest, bpf::update_bpf_map(ctx, threads, std::uint32_t{77}, std::uint8_t{1}).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest,
                         bpf::lookup_bpf_map(ctx, threads, std::uint32_t{77}).expect("the lookup").value_or(0) == 1);
    auto const counter = object.typed_map<std::uint32_t, std::uint64_t>("cs_count").expect("the types agree");
    CRUCIBLE_TEST_ASSERT(kTest,
                         bpf::lookup_bpf_map(ctx, counter, std::uint32_t{0}).expect("the lookup").value_or(1) == 0);

    using perf::MapLookupRefusal;
    CRUCIBLE_TEST_ASSERT(kTest,
                         (has_no_typed_map<std::uint32_t, std::uint64_t>(object, "none", MapLookupRefusal::absent)));
    CRUCIBLE_TEST_ASSERT(
        kTest, (has_no_typed_map<std::uint32_t, std::uint32_t>(object, "cs_count", MapLookupRefusal::type_differs)));
    CRUCIBLE_TEST_ASSERT(
        kTest, (has_no_typed_map<std::uint64_t, std::uint64_t>(object, "cs_count", MapLookupRefusal::type_differs)));
    // The map of the stack traces has no types, and the constants have no type
    // of a key.
    CRUCIBLE_TEST_ASSERT(
        kTest, (has_no_typed_map<std::uint32_t, std::uint64_t>(object, "stacks", MapLookupRefusal::type_differs)));
    CRUCIBLE_TEST_ASSERT(
        kTest, (has_no_typed_map<std::uint32_t, std::uint32_t>(object, ".rodata", MapLookupRefusal::type_differs)));
    CRUCIBLE_TEST_ASSERT(kTest, object.map(".rodata").is_some() && object.map("none").is_none());
    ::fixy::check::pass(kTest, "  test_reads_typed_maps: PASSED\n");
}

// A load for the records of another kernel gives the step, the place and the
// text of the refusal, and the maps that it made end with it.  The records of
// the object itself hold no raw tracepoint.
void test_explains_a_refusal(perf::GlobalTaskRef task) {
    LoadText text{};
    perf::ObjectModel own = crucible::test::model_of("sched_tp_btf", perf::sched_tp_btf_bpf_object());
    perf::KernelRecords const other = btf::TargetRecords::order(eff::testing::test().alloc, std::move(own.types))
                                          .expect("the records of an object have few names");
    ::fixy::Result<perf::LoadedObject, perf::ObjectLoadRefusal> refused =
        load("sched_tp_btf", crucible::test::model_of("sched_tp_btf", perf::sched_tp_btf_bpf_object()), other, task,
             Programs{.has_one_target = true}, text);
    CRUCIBLE_TEST_ASSERT(kTest, refused.is_err());
    perf::ObjectLoadRefusal const refusal = refused.err().expect("a refused load holds its refusal");
    CRUCIBLE_TEST_ASSERT(kTest, refusal.step == perf::LoadStep::prepare && refusal.place == 0);
    CRUCIBLE_TEST_ASSERT(kTest, refusal.error == ::foundation::os::Errno::einval);
    CRUCIBLE_TEST_ASSERT(kTest, text.place.view() == "handle_sched_switch_btf");
    CRUCIBLE_TEST_ASSERT(kTest,
                         text.log.view() == "handle_sched_switch_btf: the kernel has no raw tracepoint sched_switch");
    perf::report_load_refusal("sched_tp_btf", refusal, text);
    ::fixy::check::pass(kTest, "  test_explains_a_refusal: PASSED\n");
}

// The inode number of the first pid namespace, PROC_PID_INIT_INO of
// include/linux/proc_ns.h.
constexpr ::fixy::process::PidNamespaceId kFirstPidNamespace{0xEFFFFFFCU};

// The startup context of a load of a facade.
[[nodiscard]] constexpr ::fixy::InitLoadCtx grant_startup() noexcept {
    return ::fixy::InitLoadCtx{eff::testing::init()};
}

// True when task holds the ids that the calling thread has in the first pid
// namespace.  A process of another namespace cannot compare the two kinds of ids,
// so the answer is true there.
[[nodiscard]] bool names_the_calling_thread(perf::GlobalTaskRef task) noexcept {
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(grant_startup(), ::fixy::fs::RootPlan{});
    auto const space = ::fixy::fs::read_pid_namespace(grant_startup(), roots.ref()).expect("/proc gives the namespace");
    if (space != kFirstPidNamespace) return true;
    return std::to_underlying(task->process()) == std::to_underlying(::fixy::process::current_process(grant_startup()))
        && std::to_underlying(task->thread()) == std::to_underlying(::fixy::process::current_thread(grant_startup()));
}

// The ids are the ones of the thread that called the door.  A child of a fork that
// calls the door gets the ids of the child, which are not the ids of its parent.
void test_reads_the_ids_of_the_caller(perf::GlobalTaskRef task) {
    CRUCIBLE_TEST_ASSERT(kTest, names_the_calling_thread(task));
    auto child = ::fixy::process::spawn_child(kTest, [parent = task->process()]() noexcept {
        bool const has_own_ids =
            perf::with_load_facts(grant_startup(), [parent](perf::LoadFacts const& facts) noexcept {
                return perf::CallerTask{facts.caller}.match(
                    [parent](perf::GlobalTaskRef own) noexcept {
                        return own->process() != parent && names_the_calling_thread(own);
                    },
                    [](perf::ObjectLoadRefusal) noexcept { return false; });
            });
        CRUCIBLE_TEST_ASSERT(kTest, has_own_ids);
    });
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(std::move(child).expect("the child starts")).expect("the child ends");
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
    ::fixy::check::pass(kTest, "  test_reads_the_ids_of_the_caller: PASSED\n");
}

// The rights that the first argument names, trace with no argument, or no
// value for another word.
[[nodiscard]] ::fixy::Option<LoadRights> rights_of_the_run() noexcept {
    ::fixy::CText const argument = ::fixy::os::args().get(1).value_or(::fixy::CText{"trace"});
    ::fixy::TextView const word = argument.view();
    if (word == ::fixy::TextView{"trace"}) return ::fixy::some(LoadRights::trace);
    if (word == ::fixy::TextView{"network"}) return ::fixy::some(LoadRights::network);
    if (word == ::fixy::TextView{"steal_time"}) return ::fixy::some(LoadRights::steal_time);
    return ::fixy::none;
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_bpf_load:\n");
    ::fixy::Option<LoadRights> named = rights_of_the_run();
    if (named.is_none()) {
        ::fixy::report(::fixy::Sink::Err, "the argument is trace, network or steal_time\n");
        return 1;
    }
    LoadRights const rights = std::move(named).expect("the argument names the rights");
    if (!holds(rights)) {
        ::fixy::report(::fixy::Sink::Out, "[skipped] the process or the host lacks the rights of the run\n");
        return crucible::test::kSkippedExit;
    }
    perf::with_load_facts(grant_startup(), [rights](perf::LoadFacts const& facts) noexcept {
        perf::GlobalTaskRef const task =
            perf::CallerTask{facts.caller}.expect("the kernel gives the ids of the thread");
        load_each_object(rights, *facts.kernel, task);
        if (rights == LoadRights::trace) {
            test_reads_the_ids_of_the_caller(task);
            test_reads_typed_maps(*facts.kernel, task);
            test_explains_a_refusal(task);
        }
    });
    ::fixy::check::pass(kTest, "test_bpf_load: all PASSED\n");
    return 0;
}
