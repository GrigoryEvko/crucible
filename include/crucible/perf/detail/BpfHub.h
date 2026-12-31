#pragma once

// The load sequence and the mapped maps that the BPF facades of the perf layer
// share.  A facade names its object, its maps and its minimum attach count in
// one spec, and the code here does the rest, so a fix to the sequence reaches
// every facade at once.
//
// The sequence of a load
//   1. The model of the embedded object (crucible/perf/detail/BpfModel.h).
//      The caller reads the facts of the load before it, one time for each load of
//      one or more facades (with_load_facts): the type records of the kernel, and
//      the global ids of the calling thread.
//   2. The number of each tracepoint that a program of the model names
//      (crucible/perf/detail/Tracepoint.h).  The load leaves out a program whose
//      tracepoint the kernel lacks, because its fields have no record in the
//      kernel and one refused program refuses the whole object.
//   3. The load of the maps and the programs (crucible/perf/detail/BpfLoad.h).
//      The constant target_tgid of an object gets the global id of the process, so
//      a program counts the events of this process alone.  A load with no global
//      ids stops here, because its programs would count a different process.
//   4. The attach of each program: a tracepoint program to the event of its
//      tracepoint, a tracing program to its raw tracepoint, and a program of many
//      functions, traced or probed, to its functions.
//   5. The mapping of the maps that the facade reads.  Each read of a facade is
//      a read of memory and no call of the kernel.

#include <crucible/perf/CountRange.h>
#include <crucible/perf/LoadOptions.h>
#include <crucible/perf/LockContention.h>
#include <crucible/perf/PmuSample.h>
#include <crucible/perf/SchedSwitch.h>  // TimelineHeader, TIMELINE_CAPACITY
#include <crucible/perf/SchedTpBtf.h>
#include <crucible/perf/SenseHub.h>
#include <crucible/perf/StealClock.h>
#include <crucible/perf/SyscallLatency.h>
#include <crucible/perf/SyscallTpBtf.h>
#include <crucible/perf/detail/BpfLoad.h>
#include <crucible/perf/detail/BpfModel.h>
#include <crucible/perf/detail/BpfObjects.h>
#include <crucible/perf/detail/GlobalTask.h>
#include <crucible/perf/detail/Tracepoint.h>

#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <fixy/Refined.h>
#include <fixy/os/Bpf.h>
#include <fixy/os/Btf.h>
#include <fixy/os/Mmap.h>
#include <fixy/os/OwnedMmap.h>
#include <fixy/os/PerfEvent.h>
#include <fixy/os/Process.h>
#include <fixy/os/UnsharedHandle.h>
#include <foundation/Lifetime.h>
#include <foundation/NoObject.h>
#include <foundation/Pinned.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::perf::detail {

// True when a load with the reports wants the lines of each step.
[[nodiscard]] constexpr bool reports_each_step(LoadReports reports) noexcept {
    return reports == LoadReports::each_step;
}

// True when a load with the reports wants a line for each facade that does
// not come up.
[[nodiscard]] constexpr bool reports_failures(LoadReports reports) noexcept { return reports != LoadReports::none; }

// One line on stderr about a facade that did not come up, unless the reports
// of the load are none.  what names the step or the map, and why says what
// went wrong and what to do.  error is the error of the kernel, for a step that
// the kernel refused.
inline void report_unavailable(LoadReports reports, ::fixy::TextView facade, ::fixy::TextView what,
                               ::fixy::TextView why,
                               ::fixy::Option<::foundation::os::Errno> const& error = ::fixy::none) noexcept {
    if (!reports_failures(reports)) return;
    error.match(
        [facade, what, why](::foundation::os::Errno found) noexcept {
            ::fixy::report(::fixy::Sink::Err, "[crucible::perf] {} unavailable: {} {} (error {})\n", facade, what, why,
                           ::foundation::os::error_number(found));
        },
        [facade, what, why]() noexcept {
            ::fixy::report(::fixy::Sink::Err, "[crucible::perf] {} unavailable: {} {}\n", facade, what, why);
        });
}

// The line of report_unavailable, and then the empty Option of a facade that
// did not come up, for the early value of CRUCIBLE_LET_ELSE.
[[nodiscard]] inline ::fixy::NoValue refuse_unavailable(LoadReports reports, ::fixy::TextView facade,
                                                        ::fixy::TextView what, ::fixy::TextView why) noexcept {
    report_unavailable(reports, facade, what, why);
    return ::fixy::none;
}

// The process whose events the programs of a facade count.  The object states the
// same fact with its constant target_tgid, and a load where the two differ is a
// refusal (crucible/perf/detail/BpfLoad.h).
enum class Watches : std::uint8_t {
    // The process that loads the facade.
    own_process = 1,
    // No process: the object holds no target_tgid.
    no_process,
};

// What a facade tells the loader about its BPF object.
struct LoadSpec {
    // The name in every report line, such as "sched_switch".
    ::fixy::TextView facade{};
    ObjectBytes bytecode{};
    // The advice printed when the kernel refuses the load.
    ::fixy::TextView load_advice = "(apply CAP_BPF+CAP_PERFMON+CAP_DAC_READ_SEARCH; verifier rejected, missing "
                                   "CAP_BPF, or kernel too old)";
    // A facade with fewer attached programs than this is unavailable.
    std::size_t min_attached = 1;
    // The advice printed when fewer than min_attached programs attach.
    ::fixy::TextView attach_advice{};
    Watches watches = Watches::own_process;
    // The lines that the load reports, from the options of the load.
    LoadReports reports = LoadReports::failures;
    // The programs that the load takes for the system calls of an object with more than
    // one form of them.  The load with roots reads it.
    SystemCallForm calls = SystemCallForm::tracepoints;
};

// True when a load in the form calls takes program.  The programs of each form count the
// same system calls, so a load takes one form.  A program of another event belongs to each
// form.
[[nodiscard]] constexpr bool is_of_form(SystemCallForm calls, ObjectProgram const& program) noexcept {
    return call_form_of(program).match([calls](SystemCallForm form) noexcept { return form == calls; },
                                       []() noexcept { return true; });
}

// The name of calls for a line about a form that did not come up, such as
// "traced_functions".  A load can try more than one form.
[[nodiscard]] constexpr ::fixy::TextView name_call_form(SystemCallForm calls) noexcept {
    return ::fixy::enumerator_name_text(calls).value_or("a form of the system calls");
}

// The attach of one program: the event that holds it, or its link.  The end of
// either ends the attach.  No child of a fork keeps the number of either
// (fixy/os/UnsharedHandle.h), so the end also ends the attach while a child lives, such as
// a loader of data.
using AttachedProgram = ::fixy::OneOf<::fixy::os::UnsharedHandle<::fixy::perf::TracepointEventHandle>,
                                      ::fixy::os::UnsharedHandle<::fixy::perf::PerfEventHandle>,
                                      ::fixy::os::UnsharedHandle<::fixy::bpf::LinkHandle>>;

// A load reads the numbers of the tracepoints and the ids of the calling thread,
// and it makes the objects of the bpf door and the events of the perf event door.
template <class Ctx>
concept CtxFitsFacadeLoad =
    CtxFitsTracepointRead<Ctx> && ::fixy::process::CtxFitsIdentityRead<Ctx> && ::fixy::bpf::CtxFitsBpfCall<Ctx>
    && ::fixy::perf::CtxFitsPerfEventMint<Ctx> && ::fixy::os::CtxFitsUnsharedHandle<Ctx>;

// The room of the log of a load, in the frame of the load.  Since Linux 6.4 the
// kernel keeps the end of a longer log, which tells why it refused the program.
inline constexpr std::size_t kLoadLogCharacters = 16384;

// The global ids of the thread that loads, or the refusal of the load of the
// program that reads them.
using CallerTask = ::fixy::Result<GlobalTaskRef, ObjectLoadRefusal>;

// What each facade of one load takes beside its own object: the type records of
// the running kernel, and the global ids of the thread that loads.
struct LoadFacts final {
    ::fixy::Ref<KernelRecords const> kernel;
    CallerTask caller;
};

// A body of with_load_facts: it takes the facts and throws nothing.
template <class Body>
concept TakesLoadFacts = ::foundation::linear::LentNothrowCall<Body&&, LoadFacts const&>;

// The result of a body leaves the frame of the facts, so it borrows only from calls.
template <class Body>
concept FactsResultLeaves =
    ::foundation::core::BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<Body&&, LoadFacts const&>>;

// The bodies that the door takes.  The facts borrow the frame of the door with no
// brand, so the gates of a frame door keep each borrow in it
// (foundation/core/DoorGates.h): the body stores none outside, and its result holds
// none.
template <class Body>
concept LoadFactsBody = ::foundation::core::FrameGates<Body> && TakesLoadFacts<Body> && FactsResultLeaves<Body>;

// Declared here and defined below GlobalTaskDoor, because GlobalTaskDoor names it as
// its friend.
template <::foundation::effects::IsCtx Ctx, class Body>
    requires CtxFitsFacadeLoad<Ctx> && LoadFactsBody<Body>
[[nodiscard]] auto with_load_facts(Ctx const& ctx, Body&& body) noexcept;

// The door to a GlobalTask (crucible/perf/detail/GlobalTask.h).  No object of
// it exists.  Its members are private, and with_load_facts is its one friend.
class GlobalTaskDoor final : ::foundation::NoObject<GlobalTaskDoor> {
    template <::foundation::effects::IsCtx Ctx, class Body>
        requires CtxFitsFacadeLoad<Ctx> && LoadFactsBody<Body>
    friend auto with_load_facts(Ctx const& ctx, Body&& body) noexcept;

    // body(facts) in the frame that holds the ids of the calling thread.  The
    // door loads the program of caller_ids.bpf.c, runs it one time and closes it
    // before it calls body.
    template <::foundation::effects::IsCtx Ctx, class Body>
    [[nodiscard]] static auto with_task_(Ctx const& ctx, KernelRecords const& kernel, Body&& body) noexcept {
        return read_caller_ids_(ctx, kernel)
            .match(
                [&kernel, &body](CallerIds ids) noexcept {
                    GlobalTask const task{ids};
                    return call_body_(kernel, CallerTask{::fixy::erase_brand(::fixy::to(task))},
                                      static_cast<Body&&>(body));
                },
                [&kernel, &body](ObjectLoadRefusal refusal) noexcept {
                    return call_body_(kernel, CallerTask{::fixy::err(refusal)}, static_cast<Body&&>(body));
                });
    }

    // body(facts) with the facts of kernel and of caller, both of the frame of the
    // door.
    template <class Body>
    [[nodiscard]] static auto call_body_(KernelRecords const& kernel, CallerTask caller, Body&& body) noexcept {
        LoadFacts const facts{.kernel = ::fixy::erase_brand(::fixy::to(kernel)), .caller = std::move(caller)};
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), facts);
    }

    // The judged ids of the calling thread, or a refusal of the step caller_ids
    // with the error of the first call that failed.  Records of the kernel that did
    // not read keep their own step, because each facade reports them.
    template <::foundation::effects::IsCtx Ctx>
    [[nodiscard]] static ::fixy::Result<CallerIds, ObjectLoadRefusal>
    read_caller_ids_(Ctx const& ctx, KernelRecords const& kernel) noexcept {
        using ::foundation::os::Errno;
        auto const refuse = [](Errno error) noexcept {
            return ObjectLoadRefusal{.step = LoadStep::caller_ids, .error = error};
        };
        CRUCIBLE_TRY(model,
                     read_object_model(ctx.cap().alloc, caller_ids_bpf_object()).map_err([refuse](ModelError) noexcept {
                         return refuse(Errno::einval);
                     }));
        LoadText<kLoadLogCharacters> text{};
        CRUCIBLE_TRY(object, load_object(
                                 ctx, ctx.cap().alloc, std::move(model), kernel, ObjectLoadOptions{.name = "crucible"},
                                 [](ProgramPlace, ObjectProgram const&) noexcept { return true; }, text)
                                 .map_err([refuse](ObjectLoadRefusal refusal) noexcept {
                                     return refusal.step == LoadStep::kernel_records ? refusal : refuse(refusal.error);
                                 }));
        CRUCIBLE_LET_ELSE(program, object.programs().get(0), ::fixy::err(refuse(Errno::enoent)));
        CallerIdsArgs args{};
        CRUCIBLE_TRY(_, ::fixy::bpf::run_bpf_program(ctx, program->handle.ref(), args).map_err(refuse));
        return judge_caller_word(args.pid_tgid).map_err([refuse](CallerWordRefusal refusal) noexcept {
            return refuse(refusal == CallerWordRefusal::idle_task ? Errno::esrch : Errno::erange);
        });
    }
};

// body(facts) in the frame that holds the facts of one load.  One load of more
// than one facade reads them one time.  The door gives the result of body.
template <::foundation::effects::IsCtx Ctx, class Body>
    requires CtxFitsFacadeLoad<Ctx> && LoadFactsBody<Body>
[[nodiscard]] auto with_load_facts(Ctx const& ctx, Body&& body) noexcept {
    auto const caps = ctx.cap();
    KernelRecords const kernel = ::fixy::btf::read_kernel_target_records(caps.io, caps.block, caps.alloc);
    return GlobalTaskDoor::with_task_(ctx, kernel, static_cast<Body&&>(body));
}

// The bodies that the door refuses, each with one reason.
template <::foundation::effects::IsCtx Ctx, class Body>
    requires CtxFitsFacadeLoad<Ctx> && ::foundation::core::LinearBody<Body>
void with_load_facts(Ctx const& ctx, Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
template <::foundation::effects::IsCtx Ctx, class Body>
    requires CtxFitsFacadeLoad<Ctx> && ::foundation::core::StoringBody<Body>
void with_load_facts(Ctx const& ctx, Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);
template <::foundation::effects::IsCtx Ctx, class Body>
    requires CtxFitsFacadeLoad<Ctx> && ::foundation::core::FrameGates<Body> && TakesLoadFacts<Body>
              && (!FactsResultLeaves<Body>)
void with_load_facts(Ctx const& ctx, Body&& body) = delete(CRUCIBLE_FRAME_RESULT_REFUSAL);

// A BPF object that a load made from embedded bytecode, with the attaches of
// its programs.  The attaches end before the object.  Each program settles
// once, as one kept attach or as one failure, and settle() refuses an outcome
// past MaxLinks.  attached() and attach_failures() therefore stay within the
// bound that they publish.  MaxLinks is an int because the facades publish the
// bound as bounded_above of an int literal.
template <int MaxLinks>
class BpfObject : ::foundation::NonMovable<BpfObject<MaxLinks>> {
    static_assert(MaxLinks > 0, "A BPF facade needs at least one link slot.");

public:
    BpfObject() noexcept = default;
    ~BpfObject() = default;

    // Loads the object and attaches every program to the target that it names.
    // False means that the facade is unavailable, and the reason is already
    // reported.  The destructor releases what a failed load made.  The load
    // with roots probes the tracepoints, as the open_and_load with roots does.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsFacadeLoad<Ctx>
    [[nodiscard]] bool load(Ctx const& ctx, LoadFacts const& facts, LoadSpec const& spec) noexcept {
        return open_and_load(ctx, facts, spec) && attach_all_(ctx, spec);
    }

    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsFacadeLoad<Ctx>
    [[nodiscard]] bool load(Ctx const& ctx, ::foundation::os::RootSetRef const& roots, LoadFacts const& facts,
                            LoadSpec const& spec) noexcept {
        return open_and_load(ctx, roots, facts, spec) && attach_all_(ctx, spec);
    }

    // Attaches each program that open_and_load made, with the spec of that load: the
    // second half of load.  It reads no facts of the load, so another thread can do it.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsFacadeLoad<Ctx>
    [[nodiscard]] bool attach(Ctx const& ctx, LoadSpec const& spec) noexcept {
        return attach_all_(ctx, spec);
    }

    // Loads each map and each program, with the global id of this process in the
    // constant target_tgid, and adds the calling thread to our_tids.  A facade whose
    // programs need an attach target that the object cannot name, such as a perf event,
    // calls this and then settles each program itself.  This form probes no
    // tracepoint, for an object of tracing programs, whose prepare finds the raw
    // tracepoint in the type records of the kernel.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsFacadeLoad<Ctx>
    [[nodiscard]] bool open_and_load(Ctx const& ctx, LoadFacts const& facts, LoadSpec const& spec) noexcept {
        CRUCIBLE_LET_ELSE(model, read_model_(ctx, spec), false);
        return load_model_(ctx, facts, spec, std::move(model),
                           [](ProgramPlace, ObjectProgram const&) noexcept { return true; });
    }

    // The load as above, with the programs of the form spec.calls, and with no program
    // whose tracepoint or raw tracepoint the kernel lacks.  The probe of a tracepoint
    // reads beneath the sys root of roots, and the one of a raw tracepoint reads the
    // type records of the kernel.  Records that did not read leave no program out, so
    // the load refuses them with their own step.  A load in a form of many functions is
    // false on a kernel without it, before the first call.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsFacadeLoad<Ctx>
    [[nodiscard]] bool open_and_load(Ctx const& ctx, ::foundation::os::RootSetRef const& roots, LoadFacts const& facts,
                                     LoadSpec const& spec) noexcept {
        CRUCIBLE_LET_ELSE(model, read_model_(ctx, spec), false);
        if (!has_call_form_(model, *facts.kernel, spec.calls)) {
            report_unavailable(spec.reports, spec.facade, name_call_form(spec.calls),
                               "need an attach or a function that this kernel lacks");
            return false;
        }
        ::fixy::Option<EventsDirectory> const events = open_events_directory(ctx, roots);
        for (ObjectProgram const& program : model.programs) {
            using Found = ::fixy::Option<::fixy::perf::TracepointId>;
            Found const tracepoint = events.match(
                [&ctx, &program, &spec](EventsDirectory const& directory) noexcept {
                    if (program.type != ::fixy::bpf::ProgramType::tracepoint || !is_of_form(spec.calls, program))
                        return Found{};
                    return read_tracepoint_id(ctx, directory, program.event.view());
                },
                []() noexcept { return Found{}; });
            if (is_of_form(spec.calls, program) && !is_in_kernel_(*facts.kernel, program, tracepoint)) {
                missing_.append(ctx.cap().alloc, program.name);
            }
            tracepoints_.append(ctx.cap().alloc, tracepoint);
        }
        return load_model_(ctx, facts, spec, std::move(model),
                           [&tracepoints = std::as_const(tracepoints_), calls = spec.calls,
                            &kernel = *facts.kernel](ProgramPlace place, ObjectProgram const& program) noexcept {
                               return is_of_form(calls, program)
                                   && is_in_kernel_(kernel, program, tracepoint_in_(tracepoints, place));
                           });
    }

    // Records the outcome of one attach.  True means that the object keeps the
    // attach.  An error counts as one failure.  The object counts at most
    // MaxLinks outcomes, so a caller that settles once more gets false, and that
    // attach ends here with no count.
    bool settle(::foundation::effects::Alloc alloc,
                ::fixy::Result<AttachedProgram, ::foundation::os::Errno> outcome) noexcept {
        if (links_.size() + attach_failures_.get() >= static_cast<std::size_t>(MaxLinks)) return false;
        return std::move(outcome).match(
            [this, alloc](AttachedProgram kept) noexcept {
                links_.append(alloc, std::move(kept));
                return true;
            },
            [this](::foundation::os::Errno) noexcept {
                attach_failures_.bump();
                return false;
            });
    }

    // Attaches the program of name to event, whose samples run it.  A name of no
    // loaded program gives enoent.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsFacadeLoad<Ctx>
    [[nodiscard]] ::fixy::Result<AttachedProgram, ::foundation::os::Errno>
    attach_to_event(Ctx const& ctx, ::fixy::TextView name, ::fixy::perf::PerfEventHandle event) const noexcept {
        CRUCIBLE_LET_ELSE(program, find_program(name), ::fixy::err(::foundation::os::Errno::enoent));
        CRUCIBLE_TRY(held, ::fixy::os::mint_unshared_handle(ctx, std::move(event)));
        CRUCIBLE_TRY(_, ::fixy::bpf::attach_bpf_program(ctx, program, held.ref()));
        return AttachedProgram{std::move(held)};
    }

    // A facade with fewer than min_attached kept attaches is unavailable, and
    // the reason is reported here.
    [[nodiscard]] bool require_attached(LoadSpec const& spec) const noexcept {
        if (links_.size() >= spec.min_attached) return true;
        report_unavailable(spec.reports, spec.facade, "attach:", spec.attach_advice);
        return false;
    }

    // The borrow of the map of name, or no value for a name of no map.
    [[nodiscard]] ::fixy::Option<::fixy::bpf::UntypedMapRef<::fixy::bpf::map_rights>>
    find_map(::fixy::TextView name) const noexcept {
        using Found = ::fixy::Option<::fixy::bpf::UntypedMapRef<::fixy::bpf::map_rights>>;
        return object_.match([name](LoadedObject const& object) noexcept { return object.map(name); },
                             []() noexcept { return Found{}; });
    }

    // The borrow of the loaded program of name, or no value for a name of no
    // loaded program.  Complexity: linear in the programs.
    [[nodiscard]] ::fixy::Option<::fixy::bpf::ProgramRef<::fixy::bpf::program_rights>>
    find_program(::fixy::TextView name) const noexcept {
        using Found = ::fixy::Option<::fixy::bpf::ProgramRef<::fixy::bpf::program_rights>>;
        return object_.match(
            [name](LoadedObject const& object) noexcept {
                for (LoadedProgram const& program : object.programs()) {
                    if (program.name.view() == name) return ::fixy::some(program.handle.ref());
                }
                return Found{};
            },
            []() noexcept { return Found{}; });
    }

    [[nodiscard]] ::fixy::MaxBounded<MaxLinks, std::size_t> attached() const noexcept {
        return ::fixy::mint_refined<::fixy::bounded_above<MaxLinks>>(links_.size());
    }

    [[nodiscard]] ::fixy::MaxBounded<MaxLinks, std::size_t> attach_failures() const noexcept {
        return ::fixy::mint_refined<::fixy::bounded_above<MaxLinks>>(attach_failures_.get());
    }

    // Calls visit(name, skipped) for each loaded program, with the runs of it that the
    // kernel skipped since its load (read_bpf_program_runs).  The first read that fails
    // ends the walk with its error.  Complexity: one system call for each program.
    template <class Visit>
    [[nodiscard]] ::fixy::Result<::fixy::Unit, ::foundation::os::Errno>
    visit_skipped_runs(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::bpf> key, Visit visit) const noexcept {
        using Walk = ::fixy::Result<::fixy::Unit, ::foundation::os::Errno>;
        return object_.match(
            [key, &visit](LoadedObject const& object) noexcept -> Walk {
                for (LoadedProgram const& program : object.programs()) {
                    CRUCIBLE_TRY(runs, ::fixy::bpf::read_bpf_program_runs(key, program.handle.ref()));
                    visit(program.name.view(), runs.skipped);
                }
                return ::fixy::Unit{};
            },
            []() noexcept -> Walk { return ::fixy::Unit{}; });
    }

    // Calls visit(name) for each program of the form of the load with roots that does not
    // count: the kernel lacks its event, or its attach failed.
    template <class Visit>
    void visit_missing_programs(Visit visit) const noexcept {
        for (ModelName const& name : missing_)
            visit(name.view());
    }

    // A facade calls this once its maps are in place, so a partial attach
    // is reported only for a facade that did come up.  The reports are the
    // reports of the spec of the load.
    void report_partial(LoadReports reports, ::fixy::TextView facade) const noexcept {
        if (!reports_failures(reports) || attach_failures_.get() == 0) return;
        ::fixy::report(::fixy::Sink::Err,
                       "[crucible::perf] {} partial: {} program(s) failed to attach "
                       "(a load with the reports each_step names them)\n",
                       facade, attach_failures_.get());
    }

private:
    // True when kernel attaches the programs of the form calls of model, and for the
    // tracepoints, whose probe comes later.  Records that did not read tell nothing of the
    // kernel, so they give false for each other form.
    [[nodiscard]] static bool has_call_form_(ObjectModel const& model, KernelRecords const& kernel,
                                             SystemCallForm calls) noexcept {
        if (calls == SystemCallForm::tracepoints) return true;
        return kernel.match(
            [&model, calls](::fixy::btf::TargetRecords const& records) noexcept {
                return attaches_many_functions(model, records, calls);
            },
            [](::fixy::btf::KernelRecordsError const&) noexcept { return false; });
    }

    // True when kernel has the event of program, whose tracepoint has the number
    // tracepoint.  Records that did not read tell nothing of a raw tracepoint, so they
    // give true.
    [[nodiscard]] static bool is_in_kernel_(KernelRecords const& kernel, ObjectProgram const& program,
                                            ::fixy::Option<::fixy::perf::TracepointId> const& tracepoint) noexcept {
        if (program.type == ::fixy::bpf::ProgramType::tracepoint) return tracepoint.is_some();
        return kernel.match(
            [&program](::fixy::btf::TargetRecords const& records) noexcept { return has_event(program, records); },
            [](::fixy::btf::KernelRecordsError const&) noexcept { return true; });
    }

    // The model of the bytecode, or no value with a report.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsFacadeLoad<Ctx>
    [[nodiscard]] static ::fixy::Option<ObjectModel> read_model_(Ctx const& ctx, LoadSpec const& spec) noexcept {
        ::fixy::Result<ObjectModel, ModelError> model = read_object_model(ctx.cap().alloc, spec.bytecode);
        for (ModelError const error : model.err()) {
            ModelName const place = name_model_place(spec.bytecode, error);
            report_unavailable(spec.reports, spec.facade, place.view(),
                               ::fixy::enumerator_name_text(error.reason).value_or("has no model"));
        }
        return std::move(model).ok();
    }

    // Loads the maps of model and each program that wants accepts against the
    // records of the kernel, and adds the calling thread to our_tids.  False means
    // that the facade is unavailable, and the reason is already reported.
    template <::foundation::effects::IsCtx Ctx, class Wants>
        requires CtxFitsFacadeLoad<Ctx>
    [[nodiscard]] bool load_model_(Ctx const& ctx, LoadFacts const& facts, LoadSpec const& spec, ObjectModel model,
                                   Wants wants) noexcept {
        LoadText<kLoadLogCharacters> text{};
        for (ObjectLoadRefusal const refusal : facts.caller.err()) {
            report_refusal_of_load_(spec, refusal, text);
        }
        CRUCIBLE_LET_ELSE(caller, CallerTask{facts.caller}.ok(), false);
        ::fixy::Option<GlobalTaskRef> watched{};
        if (spec.watches == Watches::own_process) watched = ::fixy::some(caller);
        // The kernel names the constants of each object "crucible.rodata".
        ObjectLoadOptions const options{.name = "crucible", .watched = watched};
        ::fixy::Result<LoadedObject, ObjectLoadRefusal> made =
            load_object(ctx, ctx.cap().alloc, std::move(model), *facts.kernel, options, wants, text);
        for (ObjectLoadRefusal const refusal : made.err()) {
            report_refusal_of_load_(spec, refusal, text);
        }
        object_ = std::move(made).ok();
        return object_.is_some() && register_thread_(ctx, spec, caller);
    }

    // The two lines of a refused load: the place that failed with the error of
    // the kernel, and the advice.  A load that reports each step prints the log
    // too.  Records of the kernel that did not read give one line of their own.
    static void report_refusal_of_load_(LoadSpec const& spec, ObjectLoadRefusal refusal,
                                        LoadText<kLoadLogCharacters> const& text) noexcept {
        if (refusal.step == LoadStep::kernel_records) {
            report_unavailable(spec.reports, spec.facade, "the type records of the kernel",
                               "do not read (the kernel has no /sys/kernel/btf/vmlinux: CONFIG_DEBUG_INFO_BTF=n)",
                               ::fixy::some(refusal.error));
            return;
        }
        if (!reports_failures(spec.reports)) return;
        report_refusal_(spec.facade, refusal, text.place.view(),
                        reports_each_step(spec.reports) ? text.log.view() : ::fixy::TextView{});
        report_unavailable(spec.reports, spec.facade, "the load", spec.load_advice);
    }

    // A sched_switch program runs in the context of the task that switches
    // out, so it recognises one of our own threads switching in by its global
    // id in our_tids.  An object without that map needs nothing here.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsFacadeLoad<Ctx>
    [[nodiscard]] bool register_thread_(Ctx const& ctx, LoadSpec const& spec, GlobalTaskRef task) const noexcept {
        std::uint32_t const thread = std::to_underlying(task->thread());
        return object_.match(
            [&ctx, &spec, thread](LoadedObject const& object) noexcept {
                return object.template typed_map<std::uint32_t, std::uint8_t>("our_tids")
                    .match(
                        [&ctx, &spec, thread](auto threads) noexcept {
                            for (::foundation::os::Errno const error :
                                 ::fixy::bpf::update_bpf_map(ctx, threads, thread, std::uint8_t{1}).err()) {
                                report_unavailable(spec.reports, spec.facade, "our_tids",
                                                   "takes no thread of the process", ::fixy::some(error));
                                return false;
                            }
                            return true;
                        },
                        [&spec](MapLookupRefusal refusal) noexcept {
                            if (refusal == MapLookupRefusal::absent) return true;
                            report_unavailable(spec.reports, spec.facade, "our_tids",
                                               "has other types in the object than in the loader (rebuild)");
                            return false;
                        });
            },
            []() noexcept { return false; });
    }

    // The numbers of the tracepoints of the programs of the model, in its order.
    using Tracepoints = ::fixy::SegmentList<::fixy::Option<::fixy::perf::TracepointId>, ::fixy::WithHolder>;

    // The number in tracepoints of the tracepoint of the program at place, or no
    // value for a program with no tracepoint in the kernel.
    [[nodiscard]] static ::fixy::Option<::fixy::perf::TracepointId> tracepoint_in_(Tracepoints const& tracepoints,
                                                                                   ProgramPlace place) noexcept {
        return tracepoints.get(place.raw())
            .match([](auto found) noexcept { return ::fixy::Option<::fixy::perf::TracepointId>{*found}; },
                   []() noexcept { return ::fixy::Option<::fixy::perf::TracepointId>{}; });
    }

    // The attach that holds link.  A refusal of the unshared handle ends the link.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsFacadeLoad<Ctx>
    [[nodiscard]] static ::fixy::Result<AttachedProgram, ::foundation::os::Errno>
    keep_link_(Ctx const& ctx, ::fixy::bpf::LinkHandle link) noexcept {
        CRUCIBLE_TRY(held, ::fixy::os::mint_unshared_handle(ctx, std::move(link)));
        return AttachedProgram{std::move(held)};
    }

    // The link of loaded, a tracing program of many functions, to its functions.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsFacadeLoad<Ctx>
    [[nodiscard]] static ::fixy::Result<AttachedProgram, ::foundation::os::Errno>
    link_function_types_(Ctx const& ctx, LoadedProgram const& loaded) noexcept {
        ::fixy::FixedList<::fixy::bpf::TracedFunctionType, ::fixy::bpf::kMostTracedFunctions> functions{};
        for (NamedFunction const& function : loaded.traced) {
            ::fixy::bpf::TracedFunctionType const traced{.function = function.type, .cookie = function.cookie};
            if (functions.append(traced).is_err()) return ::fixy::err(::foundation::os::Errno::e2big);
        }
        CRUCIBLE_TRY(opened,
                     ::fixy::bpf::mint_bpf_tracing_link(ctx, loaded.handle.ref(), loaded.side, functions.view()));
        return keep_link_(ctx, std::move(opened).consume());
    }

    // The link of loaded, a kprobe program of many functions, to its functions.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsFacadeLoad<Ctx>
    [[nodiscard]] static ::fixy::Result<AttachedProgram, ::foundation::os::Errno>
    link_functions_(Ctx const& ctx, LoadedProgram const& loaded) noexcept {
        // The names borrow loaded, which outlives the call.
        ::fixy::FixedList<::fixy::bpf::TracedFunction, ::fixy::bpf::kMostTracedFunctions> functions{};
        for (NamedFunction const& function : loaded.traced) {
            CRUCIBLE_LET_ELSE(name, ::fixy::mint_c_text(function.name.view()),
                              ::fixy::err(::foundation::os::Errno::einval));
            if (functions.append(::fixy::bpf::TracedFunction{.name = name, .cookie = function.cookie}).is_err()) {
                return ::fixy::err(::foundation::os::Errno::e2big);
            }
        }
        CRUCIBLE_TRY(opened,
                     ::fixy::bpf::mint_bpf_functions_link(ctx, loaded.handle.ref(), loaded.side, functions.view()));
        return keep_link_(ctx, std::move(opened).consume());
    }

    // The attach of loaded to the target that its type names.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsFacadeLoad<Ctx>
    [[nodiscard]] ::fixy::Result<AttachedProgram, ::foundation::os::Errno>
    attach_(Ctx const& ctx, LoadedProgram const& loaded) const noexcept {
        using ::foundation::os::Errno;
        switch (loaded.type) {
            case ::fixy::bpf::ProgramType::tracepoint: {
                CRUCIBLE_LET_ELSE(tracepoint, tracepoint_in_(tracepoints_, loaded.place), ::fixy::err(Errno::enoent));
                CRUCIBLE_TRY(opened, ::fixy::perf::mint_tracepoint_event(ctx, tracepoint));
                CRUCIBLE_TRY(event, ::fixy::os::mint_unshared_handle(ctx, std::move(opened).consume()));
                CRUCIBLE_TRY(_, ::fixy::bpf::attach_bpf_program(ctx, loaded.handle.ref(), event.ref()));
                return AttachedProgram{std::move(event)};
            }
            case ::fixy::bpf::ProgramType::tracing: {
                if (loaded.traced.size() != 0) return link_function_types_(ctx, loaded);
                CRUCIBLE_TRY(opened, ::fixy::bpf::mint_bpf_raw_tracepoint_link(ctx, loaded.handle.ref()));
                return keep_link_(ctx, std::move(opened).consume());
            }
            case ::fixy::bpf::ProgramType::kprobe:
                return link_functions_(ctx, loaded);
            case ::fixy::bpf::ProgramType::sched_cls:
            case ::fixy::bpf::ProgramType::xdp:
            case ::fixy::bpf::ProgramType::perf_event:
            case ::fixy::bpf::ProgramType::sock_ops:
            case ::fixy::bpf::ProgramType::sk_msg:
            case ::fixy::bpf::ProgramType::syscall:
            default:
                return ::fixy::err(Errno::eopnotsupp);
        }
    }

    // The programs are counted before any attach, so an object with more
    // programs than link slots is refused whole, and settle() never sees
    // an outcome past its bound.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsFacadeLoad<Ctx>
    [[nodiscard]] bool attach_all_(Ctx const& ctx, LoadSpec const& spec) noexcept {
        std::size_t const programs =
            object_.match([](LoadedObject const& object) noexcept { return object.programs().size(); },
                          []() noexcept { return std::size_t{0}; });
        if (programs > static_cast<std::size_t>(MaxLinks)) {
            report_unavailable(spec.reports, spec.facade, "attach:",
                               "the object has more programs than the facade has link slots (raise its capacity)");
            return false;
        }
        // The calls of a program of many functions have another form, which the facade
        // loads after the end of this object.  So these programs attach first, and a
        // refusal ends the load before the attach of each other program.
        for (std::size_t position = 0; position < programs; ++position) {
            if (!traces_many_at_(position)) continue;
            if (settle(ctx.cap().alloc, attach_at_(ctx, spec, position))) continue;
            report_unavailable(spec.reports, spec.facade, name_call_form(spec.calls),
                               "do not attach, because the kernel refused a program of them");
            return false;
        }
        for (std::size_t position = 0; position < programs; ++position) {
            if (traces_many_at_(position)) continue;
            if (settle(ctx.cap().alloc, attach_at_(ctx, spec, position))) continue;
            missing_.append(ctx.cap().alloc, name_at_(position));
        }
        return require_attached(spec);
    }

    // True when the loaded program at position is one of many functions.
    [[nodiscard]] bool traces_many_at_(std::size_t position) const noexcept {
        return object_.match(
            [position](LoadedObject const& object) noexcept {
                return object.programs().get(position).match(
                    [](auto loaded) noexcept { return loaded->traced.size() != 0; }, []() noexcept { return false; });
            },
            []() noexcept { return false; });
    }

    // The name of the loaded program at position, or an empty name past the programs.
    [[nodiscard]] ModelName name_at_(std::size_t position) const noexcept {
        return object_.match(
            [position](LoadedObject const& object) noexcept {
                return object.programs().get(position).match(
                    [](auto loaded) noexcept { return ModelName{loaded->name}; },
                    []() noexcept { return ModelName{}; });
            },
            []() noexcept { return ModelName{}; });
    }

    // The attach of the loaded program at position, with a line for a failure
    // when the load reports each step.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsFacadeLoad<Ctx>
    [[nodiscard]] ::fixy::Result<AttachedProgram, ::foundation::os::Errno>
    attach_at_(Ctx const& ctx, LoadSpec const& spec, std::size_t position) const noexcept {
        using Outcome = ::fixy::Result<AttachedProgram, ::foundation::os::Errno>;
        return object_.match(
            [this, &ctx, &spec, position](LoadedObject const& object) noexcept -> Outcome {
                LoadedProgram const& loaded =
                    *object.programs().get(position).expect("the position is below the count");
                Outcome outcome = attach_(ctx, loaded);
                if (!reports_each_step(spec.reports)) return outcome;
                for (::foundation::os::Errno const error : outcome.err()) {
                    ::fixy::report(::fixy::Sink::Err, "[crucible::perf] {} attach failed for {} (error {})\n",
                                   spec.facade, loaded.name.view(), ::foundation::os::error_number(error));
                }
                return outcome;
            },
            []() noexcept -> Outcome { return ::fixy::err(::foundation::os::Errno::enoent); });
    }

    ::fixy::Option<LoadedObject> object_{};
    // The number of the tracepoint of each program of the model, in its order.
    // Empty for a load that probed none.
    Tracepoints tracepoints_{};
    // The names of visit_missing_programs.
    ::fixy::SegmentList<ModelName, ::fixy::WithHolder> missing_{};
    // The attaches end first, because the last member ends first.
    ::fixy::SegmentList<AttachedProgram, ::fixy::WithHolder> links_{};
    ::fixy::Monotonic<std::size_t> attach_failures_ = ::fixy::mint_monotonic<std::size_t>(0);
};

// The region of one mapped BPF map.  It carries the tag of the facade, so the
// mapping of one facade does not pass for the mapping of another.  Its brand
// states that the kernel writes the pages (the writer of a BPF map of
// fixy/os/OwnedMmap.h).
template <class Tag>
using ReadOnlyMapping =
    ::fixy::OwnedMmap<Tag, ::fixy::mmap::prot::ReadOnly, ::fixy::mmap::share::Shared, ::fixy::mmap::KernelWritten>;

// A facade loads under a context that may map a BPF map read-only and
// shared: one that owns IO and Block.
template <class Ctx>
concept CtxFitsMapArray =
    ::fixy::mmap::CtxFitsRegionMint<Ctx, ::fixy::mmap::prot::ReadOnly, ::fixy::mmap::share::Shared>;

// Maps the BPF_F_MMAPABLE array map `map_name` read-only and shared,
// rounded up to whole pages.  Tag keeps one facade's mapping from passing
// for another facade's.  An empty result means that the facade is
// unavailable, and the reason is already reported by the reports of the
// spec of the load.
template <class Tag, int MaxLinks, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsMapArray<Ctx>
[[nodiscard]] ::fixy::Option<ReadOnlyMapping<Tag>> map_array(Ctx const& ctx, BpfObject<MaxLinks> const& object,
                                                             LoadSpec const& spec, ::fixy::TextView map_name,
                                                             ::fixy::ByteCount bytes) noexcept {
    CRUCIBLE_LET_ELSE(map, object.find_map(map_name),
                      refuse_unavailable(spec.reports, spec.facade, map_name,
                                         "map not found in object (bytecode and header out of sync; rebuild)"));
    // The rounding below needs a positive power of two.  The auxiliary
    // vector gives no entry, or the value zero, inside some sandboxes.
    std::size_t const page =
        ::foundation::os::read_auxiliary(::foundation::os::AuxiliaryEntry::page_size).value_or(std::uint64_t{0});
    if (!::fixy::has_single_bit(page)) {
        report_unavailable(spec.reports, spec.facade, "page size",
                           "the auxiliary vector gave no usable page size (hardened sandbox?)");
        return ::fixy::none;
    }
    CRUCIBLE_LET_ELSE(length, ::fixy::align_up(bytes.raw(), page),
                      refuse_unavailable(spec.reports, spec.facade, map_name,
                                         "the bytes of the map, rounded up to whole pages, do not fit in size_t"));
    // The programs of the kernel write the pages, and the mapping only reads them, so
    // it takes no permission (the writer of a BPF map of fixy/os/OwnedMmap.h).  Thus two
    // loads of one facade can map at one time, on one thread or on two.
    ::fixy::Result<ReadOnlyMapping<Tag>, ::foundation::os::Errno> mapped =
        ReadOnlyMapping<Tag>::mint_region(ctx, map, ::fixy::ByteCount{length}, ::fixy::fs::FileOffset{0});
    for (::foundation::os::Errno const error : mapped.err()) {
        report_unavailable(spec.reports, spec.facade, map_name,
                           "mmap failed (apply CAP_BPF; BPF_F_MMAPABLE needs CAP_BPF or kernel 5.5 or later)",
                           ::fixy::some(error));
        return ::fixy::none;
    }
    return std::move(mapped).ok();
}

// What a ring facade tells the loader beyond its object: the ring map and
// the one-element counter map beside it.
struct RingSpec {
    LoadSpec load{};
    ::fixy::TextView timeline_map{};
    ::fixy::TextView counter_map{};
};

// The layout of a mapped ring that a BPF program writes: a Header with a
// write_idx, then Capacity records of type Event.
template <class Header, class Event, std::uint32_t Capacity>
struct RingLayout {
    static_assert(sizeof(Header) % alignof(Event) == 0, "The first event must start aligned after the header.");

    static constexpr ::fixy::ByteCount bytes{sizeof(Header) + std::size_t{Capacity} * sizeof(Event)};

    // The mapping starts with the header, and the events follow it, so
    // the view covers only the events.  view_at of the mapping checks the
    // bounds and the alignment, and it starts the lifetime of the events
    // over their bytes.  The mapping is shared, so the view is a SharedView
    // of fixy/os/OwnedMmap.h, and each read of an event is atomic.  The word
    // commit of an event holds the ticket of its write (the ring ticket of
    // fixy/os/OwnedMmap.h), so a copy through read_ticket is the record of one
    // ticket and mixes no two writes.
    template <class Tag>
    [[nodiscard]] static ::fixy::mmap::SharedView<const Event>
    events(const ::fixy::Option<ReadOnlyMapping<Tag>>& mapping) noexcept {
        return mapping.match(
            [](ReadOnlyMapping<Tag> const& mapped) noexcept {
                for (::fixy::mmap::SharedView<const Event, Capacity> const ring :
                     mapped.template view_at<const Event, Capacity>(sizeof(Header))) {
                    return ::fixy::mmap::SharedView<const Event>{ring};
                }
                return ::fixy::mmap::SharedView<const Event>{};
            },
            []() noexcept { return ::fixy::mmap::SharedView<const Event>{}; });
    }

    // The write index of the header, with an acquire load.  The BPF program
    // claims a ticket with a barriered add to write_idx, and the record of a
    // ticket becomes whole after the claim, so a reader gets it through
    // read_ticket or not at all.
    template <class Tag>
    [[nodiscard]] static uint64_t write_index(const ::fixy::Option<ReadOnlyMapping<Tag>>& mapping) noexcept {
        return header_word_<&Header::write_idx>(mapping);
    }

    // The count of the claims whose write dropped, with an acquire load.
    template <class Tag>
    [[nodiscard]] static uint64_t dropped(const ::fixy::Option<ReadOnlyMapping<Tag>>& mapping) noexcept {
        return header_word_<&Header::dropped>(mapping);
    }

private:
    // The word Word of the header, or zero for no mapping.
    template <auto Word, class Tag>
    [[nodiscard]] static uint64_t header_word_(const ::fixy::Option<ReadOnlyMapping<Tag>>& mapping) noexcept {
        return mapping.match(
            [](ReadOnlyMapping<Tag> const& mapped) noexcept -> uint64_t {
                for (::fixy::mmap::SharedView<const Header, 1> const headers :
                     mapped.template view_at<const Header, 1>(0)) {
                    return headers.template load_acquire<Word>(::fixy::index<0>());
                }
                return 0;
            },
            []() noexcept -> uint64_t { return 0; });
    }
};

// The tag of the counter map of the facade of Tag, so its mapping does not
// pass for the mapping of the ring.
template <class Tag>
struct counter_of final {};

// The state of a facade that reads a ring of Event records with a
// TimelineHeader in front, and one counter.  Tag keeps the mappings of one
// facade from passing for another's.
template <class Tag, class Event>
struct RingState : ::foundation::NonMovable<RingState<Tag, Event>> {
    using tag_type = Tag;
    using event_type = Event;
    using layout = RingLayout<TimelineHeader, Event, TIMELINE_CAPACITY>;
    static constexpr int kMaxLinks = 8;

    BpfObject<kMaxLinks> object{};
    ::fixy::Option<ReadOnlyMapping<Tag>> timeline{};
    ::fixy::Option<ReadOnlyMapping<counter_of<Tag>>> counter{};

    [[nodiscard]] ::fixy::mmap::SharedView<const Event> events() const noexcept { return layout::events(timeline); }

    [[nodiscard]] uint64_t write_index() const noexcept { return layout::write_index(timeline); }

    [[nodiscard]] uint64_t dropped() const noexcept { return layout::dropped(timeline); }

    // The counter, with an acquire load.  The BPF program adds to it with a full
    // barrier, so a reader sees each write of the program before the count.
    [[nodiscard]] uint64_t count() const noexcept {
        return counter.match(
            [](ReadOnlyMapping<counter_of<Tag>> const& mapped) noexcept -> uint64_t {
                for (::fixy::mmap::SharedView<const uint64_t, 1> const words :
                     mapped.template view_at<const uint64_t, 1>(0)) {
                    return words.load_acquire(::fixy::index<0>());
                }
                return 0;
            },
            []() noexcept -> uint64_t { return 0; });
    }
};

// The state that a facade holds on the heap.  A moved-from facade holds
// none, and each read of it gives zero or an empty view.  Place is the word of the
// member, which says when the state ends (the owner of a member of
// foundation/core/Storage.h): with its facade, or handed on, as for a SenseHub that a
// thread ends.
template <class State, class Place>
using HeldState = ::fixy::Option<::fixy::Box<State, Place>>;

// The door to the private state of a facade.  Each facade names this door
// as its one friend, so each load of a facade builds the facade here.
struct FacadeDoor {
    template <class Facade>
    using State = typename Facade::State;

    // Builds the state of a facade with the allocation capability of ctx,
    // and gives the facade when fill(state) is true.  An empty result means
    // that the facade is unavailable, and fill already reported the reason.
    template <class Facade, ::foundation::effects::IsCtx Ctx, class Fill>
    [[nodiscard]] static ::fixy::Option<Facade> load(Ctx const& ctx, Fill const& fill) noexcept {
        return FacadeDoor::fill(::fixy::mint_box<State<Facade>>(ctx.cap().alloc), fill).map(&make<Facade>);
    }

    // The state when fill_part(state) is true, for a load of more than one step.  Else the
    // state ends here.
    template <class Held, class Fill>
    [[nodiscard]] static ::fixy::Option<::fixy::Box<Held>> fill(::fixy::Box<Held> started,
                                                                Fill const& fill_part) noexcept {
        auto [is_filled, state] =
            ::fixy::with_mut(std::move(started), [&fill_part](Held& held) noexcept { return fill_part(held); });
        if (!is_filled) return ::fixy::none;
        return ::fixy::some(std::move(state));
    }

    // The facade of a state that each step filled, and the state of a facade that ends.  A
    // moved-from facade has none.
    template <class Facade>
    [[nodiscard]] static Facade make(::fixy::Box<State<Facade>> state) noexcept {
        return Facade{std::move(state)};
    }
    template <class Facade>
    [[nodiscard]] static ::fixy::Option<::fixy::Box<State<Facade>>> take_state(Facade facade) noexcept {
        return std::move(facade.state_);
    }

    // The load of a facade alone: fill(state, facts) gets the facts of the load,
    // which end with the fill.  So the facade holds no borrow of them.
    template <class Facade, ::foundation::effects::IsCtx Ctx, class Fill>
    [[nodiscard]] static ::fixy::Option<Facade> load_alone(Ctx const& ctx, Fill const& fill) noexcept {
        return load<Facade>(ctx, [&ctx, &fill](State<Facade>& held) noexcept {
            return with_load_facts(ctx, [&held, &fill](LoadFacts const& facts) noexcept { return fill(held, facts); });
        });
    }
};

// read(state) of the state that a facade holds, in the read frame of its
// Box, or fallback for a moved-from facade.  read gives a value that holds no
// borrow of the state.
template <class State, class Place, class Value, class Read>
[[nodiscard]] Value read_held(HeldState<State, Place> const& held, Value fallback, Read read) noexcept {
    return held.match(
        [&read](::fixy::Box<State, Place> const& state) noexcept -> Value {
            return ::foundation::core::with_view(state, read);
        },
        [&fallback] noexcept -> Value { return fallback; });
}

// read(state) of the state that a facade holds, or fallback for a
// moved-from facade, where read gives a view of the state.  The facade gives
// its key, so the owner door of its Box (borrow_owned of
// foundation/core/Ref.h) reads the state, and the view stays a borrow of the
// facade.  The view door of the facade is bound to the facade.
template <class Owner, class State, class Place, class Value, class Read>
[[nodiscard]] Value view_held(::foundation::core::box_owner_key<Owner> const& key,
                              HeldState<State, Place> const& held CRUCIBLE_LIFETIMEBOUND, Value fallback,
                              Read read) noexcept {
    return held.match(
        [&key, &read](::fixy::Box<State, Place> const& state) noexcept -> Value {
            return read(borrow_owned(key, state));
        },
        [&fallback] noexcept -> Value { return fallback; });
}
template <class Owner, class State, class Place, class Value, class Read>
void view_held(::foundation::core::box_owner_key<Owner> const& key, HeldState<State, Place> const&& held,
               Value fallback,
               Read read) = delete("a view of a temporary state dangles at the end of the full expression");

// Maps the timeline and the counter of a ring facade whose object loaded.
// False means that the facade is unavailable, and the reason is already
// reported.
template <class State, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsMapArray<Ctx>
[[nodiscard]] bool map_ring_(Ctx const& ctx, State& state, const RingSpec& spec) noexcept {
    using Tag = typename State::tag_type;
    state.timeline = map_array<Tag>(ctx, state.object, spec.load, spec.timeline_map, State::layout::bytes);
    if (state.timeline.is_none()) return false;
    state.counter =
        map_array<counter_of<Tag>>(ctx, state.object, spec.load, spec.counter_map, ::fixy::ByteCount{sizeof(uint64_t)});
    if (state.counter.is_none()) return false;
    state.object.report_partial(spec.load.reports, spec.load.facade);
    return true;
}

// Loads a ring facade.  An empty result means that the facade is
// unavailable, and the reason is already reported.  The form with no roots
// probes no tracepoint, for a tp_btf object.  The form with roots leaves out
// each program whose tracepoint the kernel lacks, with a probe beneath the
// sys root of roots.  Each form reads the facts of the load itself.
template <class Facade, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsMapArray<Ctx> && CtxFitsFacadeLoad<Ctx>
[[nodiscard]] ::fixy::Option<Facade> load_ring(Ctx const& ctx, const RingSpec& spec) noexcept {
    using State = FacadeDoor::State<Facade>;
    return FacadeDoor::load_alone<Facade>(ctx, [&ctx, &spec](State& state, LoadFacts const& facts) noexcept {
        return state.object.load(ctx, facts, spec.load) && map_ring_(ctx, state, spec);
    });
}

template <class Facade, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsMapArray<Ctx> && CtxFitsFacadeLoad<Ctx>
[[nodiscard]] ::fixy::Option<Facade> load_ring(Ctx const& ctx, ::foundation::os::RootSetRef const& roots,
                                               const RingSpec& spec) noexcept {
    using State = FacadeDoor::State<Facade>;
    return FacadeDoor::load_alone<Facade>(ctx, [&ctx, &roots, &spec](State& state, LoadFacts const& facts) noexcept {
        return state.object.load(ctx, roots, facts, spec.load) && map_ring_(ctx, state, spec);
    });
}

// The two loads above with the facts of a load of more than one facade.
template <class Facade, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsMapArray<Ctx> && CtxFitsFacadeLoad<Ctx>
[[nodiscard]] ::fixy::Option<Facade> load_ring(Ctx const& ctx, LoadFacts const& facts, const RingSpec& spec) noexcept {
    using State = FacadeDoor::State<Facade>;
    return FacadeDoor::load<Facade>(ctx, [&ctx, &facts, &spec](State& state) noexcept {
        return state.object.load(ctx, facts, spec.load) && map_ring_(ctx, state, spec);
    });
}

template <class Facade, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsMapArray<Ctx> && CtxFitsFacadeLoad<Ctx>
[[nodiscard]] ::fixy::Option<Facade> load_ring(Ctx const& ctx, ::foundation::os::RootSetRef const& roots,
                                               LoadFacts const& facts, const RingSpec& spec) noexcept {
    using State = FacadeDoor::State<Facade>;
    return FacadeDoor::load<Facade>(ctx, [&ctx, &roots, &facts, &spec](State& state) noexcept {
        return state.object.load(ctx, roots, facts, spec.load) && map_ring_(ctx, state, spec);
    });
}

// The four reads of a ring facade.
template <class State, class Place>
[[nodiscard]] uint64_t ring_count(HeldState<State, Place> const& held) noexcept {
    return read_held(held, uint64_t{0}, [](State const& state) noexcept { return state.count(); });
}

template <class State, class Place>
[[nodiscard]] uint64_t ring_write_index(HeldState<State, Place> const& held) noexcept {
    return read_held(held, uint64_t{0}, [](State const& state) noexcept { return state.write_index(); });
}

template <class State, class Place>
[[nodiscard]] uint64_t ring_dropped(HeldState<State, Place> const& held) noexcept {
    return read_held(held, uint64_t{0}, [](State const& state) noexcept { return state.dropped(); });
}

// The events since the counter of a ring facade stood at older, for the count_since of the
// facade: at least the growth of the counter, and at most the growth with each event that the
// programs can have lost since the load.  A loss before older can hide an event after it,
// because the exit of a call finds the start that its enter kept.  A moved-from facade gives
// ebadf.  Complexity: one bpf system call for each program.
template <class State, class Place>
[[nodiscard]] ::fixy::Result<CountRange, ::foundation::os::Errno>
ring_count_since(HeldState<State, Place> const& held, SkippedRunsKey key, uint64_t older) noexcept {
    using Range = ::fixy::Result<CountRange, ::foundation::os::Errno>;
    return read_held(held, Range{::fixy::err(::foundation::os::Errno::ebadf)},
                     [key, older](State const& state) noexcept -> Range {
                         uint64_t const grown = ::fixy::saturating_sub(state.count(), older);
                         uint64_t lost = state.dropped();
                         CRUCIBLE_TRY(_, state.object.visit_skipped_runs(
                                             key, [&lost](::fixy::TextView /*program*/, uint64_t skipped) noexcept {
                                                 lost = ::fixy::saturating_add(lost, skipped);
                                             }));
                         return CountRange{.low = grown, .high = ::fixy::saturating_add(grown, lost)};
                     });
}

// The view of the events of the ring, with the key of the facade.
template <class Owner, class State, class Place>
[[nodiscard]] ::fixy::mmap::SharedView<const typename State::event_type>
ring_events(::foundation::core::box_owner_key<Owner> const& key,
            HeldState<State, Place> const& held CRUCIBLE_LIFETIMEBOUND) noexcept {
    return view_held(key, held, ::fixy::mmap::SharedView<const typename State::event_type>{},
                     [](State const& state) noexcept { return state.events(); });
}
template <class Owner, class State, class Place>
void ring_events(::foundation::core::box_owner_key<Owner> const& key, HeldState<State, Place> const&& held) =
    delete("a view of a temporary state dangles at the end of the full expression");

// A moved-from facade reports zero for both attach counts.
template <class State, class Place>
[[nodiscard]] ::fixy::MaxBounded<State::kMaxLinks, std::size_t>
attached_programs(HeldState<State, Place> const& held) noexcept {
    return read_held(held, ::fixy::mint_refined<::fixy::bounded_above<State::kMaxLinks>>(std::size_t{0}),
                     [](State const& state) noexcept { return state.object.attached(); });
}

template <class State, class Place>
[[nodiscard]] ::fixy::MaxBounded<State::kMaxLinks, std::size_t>
attach_failures(HeldState<State, Place> const& held) noexcept {
    return read_held(held, ::fixy::mint_refined<::fixy::bounded_above<State::kMaxLinks>>(std::size_t{0}),
                     [](State const& state) noexcept { return state.object.attach_failures(); });
}

// The load of each facade with the facts of the caller.  The aggregate Senses
// reads the facts one time for each facade that it loads.  The load of a facade
// alone, such as load_sense_hub, reads them itself.
[[nodiscard]] ::fixy::Option<SenseHub> load_sense_hub_against(::fixy::InitLoadCtx const& ctx,
                                                              ::foundation::os::RootSetRef const& roots,
                                                              LoadFacts const& facts,
                                                              LoadOptions const& options) noexcept;
[[nodiscard]] ::fixy::Option<SchedSwitch> load_sched_switch_against(::fixy::InitLoadCtx const& ctx,
                                                                    ::foundation::os::RootSetRef const& roots,
                                                                    LoadFacts const& facts,
                                                                    LoadOptions const& options) noexcept;
[[nodiscard]] ::fixy::Option<PmuSample> load_pmu_sample_against(::fixy::InitLoadCtx const& ctx, LoadFacts const& facts,
                                                                LoadOptions const& options) noexcept;
[[nodiscard]] ::fixy::Option<LockContention> load_lock_contention_against(::fixy::InitLoadCtx const& ctx,
                                                                          ::foundation::os::RootSetRef const& roots,
                                                                          LoadFacts const& facts,
                                                                          LoadOptions const& options) noexcept;
[[nodiscard]] ::fixy::Option<SyscallLatency> load_syscall_latency_against(::fixy::InitLoadCtx const& ctx,
                                                                          ::foundation::os::RootSetRef const& roots,
                                                                          LoadFacts const& facts,
                                                                          LoadOptions const& options) noexcept;
[[nodiscard]] ::fixy::Option<SchedTpBtf>
load_sched_tp_btf_against(::fixy::InitLoadCtx const& ctx, LoadFacts const& facts, LoadOptions const& options) noexcept;
[[nodiscard]] ::fixy::Option<SyscallTpBtf> load_syscall_tp_btf_against(::fixy::InitLoadCtx const& ctx,
                                                                       LoadFacts const& facts,
                                                                       LoadOptions const& options) noexcept;
[[nodiscard]] ::fixy::Option<StealClock>
load_steal_clock_against(::fixy::InitLoadCtx const& ctx, LoadFacts const& facts, LoadOptions const& options) noexcept;

}  // namespace crucible::perf::detail
