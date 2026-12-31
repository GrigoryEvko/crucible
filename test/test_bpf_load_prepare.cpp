// The prepare of the programs of each embedded BPF object
// (crucible/perf/detail/BpfLoad.h), with no kernel.
//
// The fixed type records of bpf_core_known_records.h stand in place of the
// records of a kernel.  They hold each field that the objects read, at other
// offsets, and they hold no raw tracepoint and no variable of the kernel.  So
// each program of a tracepoint has a prepared form, and the programs of tp_btf
// and of steal_clock give their refusal.
//
// For each prepared program the test compares the instructions with the ones of
// the object.  An instruction changes only at a use of a map and at a
// relocation of a field.  The offsets of the fields themselves have their
// known answers in test_bpf_core_known_answers.cpp.  The records of the lines
// of each section must all belong to one of its programs, so no program takes
// the lines of another one: pmu_sample holds 8 programs in one section.
//
// test_bpf_load.cpp gives each prepared program to the running kernel.

#include <crucible/perf/SenseHub.h>
#include <crucible/perf/detail/BpfLoad.h>
#include <crucible/perf/detail/BpfObjects.h>
#include <crucible/perf/detail/BpfModel.h>
#include <crucible/perf/detail/HubCalls.h>
#include <crucible/perf/detail/HubPrograms.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Bpf.h>
#include <fixy/os/Btf.h>
#include <fixy/os/BtfExt.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/AbiRecords.h>
#include <foundation/os/Errno.h>
#include <foundation/os/KernelFloor.h>

#include "bpf_core_known_records.h"
#include "bpf_embedded_objects.h"
#include "bpf_object_model.h"
#include "bpf_object_reader.h"
#include "counted_calls.h"
#include "fixy/btf_records_builder.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace perf = crucible::perf::detail;

namespace {

namespace bpf = ::fixy::bpf;
namespace btf = ::fixy::btf;
namespace os = ::foundation::os;
namespace elf = os::elf;

using ::crucible::test::model_of;
using perf::PrepareRefusal;

constexpr std::uint32_t kInstructionBytes = sizeof(bpf::Instruction);

[[nodiscard]] auto allocation() noexcept { return ::foundation::effects::testing::test().alloc; }

// The type records of the bytes of blob, in the order of their names.
[[nodiscard]] btf::TargetRecords records_of(::crucible::test::BtfBlob const& blob) noexcept {
    btf::TypeRecords records =
        btf::TypeRecords::read(allocation(), blob.view()).expect("the built records follow the format");
    return btf::TargetRecords::order(allocation(), std::move(records)).expect("the built records have few names");
}

// True when the use at instruction of place, or a relocation there, changes
// the instruction or is the first half of a load that does.
[[nodiscard]] bool can_change(perf::ObjectModel const& model, perf::ProgramPlace place, std::uint32_t instruction,
                              btf::RecordRun const& relocations) noexcept {
    for (perf::ObjectUse const& use : model.uses) {
        bool const is_half_of_use =
            use.program == place && (use.instruction.raw() == instruction || use.instruction.raw() + 1 == instruction);
        if (is_half_of_use) return true;
    }
    perf::ObjectProgram const& program = *model.programs.get(place.raw()).expect("the place names a program");
    for (std::uint32_t index = 0; index < relocations.count; ++index) {
        btf::CoreRelocation const relocation =
            btf::record_at<btf::CoreRelocation>(relocations, index).expect("the run holds its relocations");
        std::uint32_t const offset = program.first + instruction * kInstructionBytes;
        if (relocation.instruction_offset == offset || relocation.instruction_offset + kInstructionBytes == offset) {
            return true;
        }
    }
    return false;
}

// Makes sure that ready is the program at place of model: an instruction that
// no use and no relocation changes is the one of the object, each use names
// its map by its index, and the records start at the first instruction.
// Gives the count of the lines.
[[nodiscard]] std::size_t check_program(perf::ObjectModel const& model, perf::ProgramPlace place,
                                        perf::PreparedProgram const& ready) noexcept {
    perf::ObjectProgram const& program = *model.programs.get(place.raw()).expect("the place names a program");
    auto const count = ::fixy::wrapping_narrow<std::uint32_t>(ready.instructions.size());
    CRUCIBLE_TEST_ASSERT(kTest, std::size_t{count} * kInstructionBytes == program.instructions.size());
    btf::RecordRun const relocations =
        model.records.run_of(btf::ExtPart::relocations, model.types, program.section).value_or(btf::RecordRun{});
    for (std::uint32_t index = 0; index < count; ++index) {
        bpf::Instruction const own = ::foundation::os::read_record<bpf::Instruction>(
                                         program.instructions, std::uint64_t{index} * kInstructionBytes)
                                         .expect("the program holds its instruction");
        bpf::Instruction const found = *ready.instructions.view().get(index).expect("the index is below the count");
        bool const is_same = own.opcode == found.opcode && own.registers == found.registers
                          && own.offset == found.offset && own.immediate == found.immediate;
        CRUCIBLE_TEST_ASSERT(kTest, is_same || can_change(model, place, index, relocations));
    }
    for (perf::ObjectUse const& use : model.uses) {
        if (use.program != place) continue;
        bpf::Instruction const load =
            *ready.instructions.view().get(use.instruction.raw()).expect("the use lies in its program");
        std::uint32_t const map =
            use.target.match([](perf::WholeMap const& whole) noexcept { return whole.map.raw(); },
                             [](perf::MapByte const& byte) noexcept { return byte.map.raw(); },
                             [](perf::KernelVariable const&) noexcept { return ~std::uint32_t{0}; });
        bool const names_a_map = bpf::source_register_of(load) == 5 || bpf::source_register_of(load) == 6;
        CRUCIBLE_TEST_ASSERT(kTest, names_a_map && load.immediate == map && map < model.maps.size());
    }
    CRUCIBLE_TEST_ASSERT(kTest, ready.functions.size() == 1);
    CRUCIBLE_TEST_ASSERT(
        kTest, (*ready.functions.view().get(0).expect("the program has its function")).instruction_offset == 0);
    std::uint32_t last = 0;
    std::size_t lines = 0;
    for (btf::LineRecord const& line : ready.lines) {
        CRUCIBLE_TEST_ASSERT(kTest, (lines == 0) == (line.instruction_offset == 0));
        CRUCIBLE_TEST_ASSERT(kTest, line.instruction_offset >= last && line.instruction_offset < count);
        last = line.instruction_offset;
        ++lines;
    }
    CRUCIBLE_TEST_ASSERT(kTest, lines != 0);
    return lines;
}

// The counts of the programs of a walk.
struct Counts {
    std::size_t prepared = 0;
    std::size_t with_no_event = 0;
    std::size_t with_no_variable = 0;
    std::size_t lines = 0;
};

// Prepares each program of the object of name, and gives the refusal of a
// program whose part the fixed records lack.
void prepare_object(::fixy::TextView name, perf::ObjectBytes bytes, btf::TargetRecords const& kernel,
                    Counts& counts) noexcept {
    perf::ObjectModel const model = model_of(name, bytes);
    std::size_t lines = 0;
    std::uint32_t refused = 0;
    std::uint32_t place = 0;
    for (perf::ObjectProgram const& program : model.programs) {
        perf::PrepareText text{};
        perf::ProgramPlace const program_place{place++};
        ::fixy::Result<perf::PreparedProgram, PrepareRefusal> ready =
            perf::prepare_program(allocation(), model, program_place, kernel, text);
        // A load asks has_event which program it leaves out.
        CRUCIBLE_TEST_ASSERT(kTest, perf::has_event(program, kernel)
                                        == (ready.err() != ::fixy::some(PrepareRefusal::event_absent)));
        if (ready.is_ok()) {
            lines += check_program(model, program_place, std::move(ready).expect("the program is prepared"));
            ++counts.prepared;
            continue;
        }
        ++refused;
        PrepareRefusal const refusal = ready.err().expect("a refused program holds its reason");
        ::fixy::FixedText<256> expected{};
        if (perf::traces_many_functions(program)) {
            CRUCIBLE_TEST_ASSERT(kTest, refusal == PrepareRefusal::functions_absent && name == "sense_hub");
            static_cast<void>(::fixy::format(expected,
                                             "{}: the kernel lacks a function of the enum {}, or the object has none",
                                             program.name.view(), program.event.view()));
        } else if (program.type == bpf::ProgramType::tracing) {
            CRUCIBLE_TEST_ASSERT(kTest, refusal == PrepareRefusal::event_absent);
            static_cast<void>(::fixy::format(expected, "{}: the kernel has no raw tracepoint {}", program.name.view(),
                                             program.event.view()));
            ++counts.with_no_event;
        } else {
            CRUCIBLE_TEST_ASSERT(kTest, refusal == PrepareRefusal::kernel_variable_absent && name == "steal_clock");
            static_cast<void>(
                ::fixy::format(expected, "{}: the kernel has no variable steal_time", program.name.view()));
            ++counts.with_no_variable;
        }
        CRUCIBLE_TEST_ASSERT(kTest, text.view() == expected.view());
    }
    if (refused != 0) return;
    // Each line of the sections of the object is a line of one program.  The
    // first program of a section starts at its byte 0.
    std::size_t of_the_sections = 0;
    for (perf::ObjectProgram const& program : model.programs) {
        if (program.first != 0) continue;
        of_the_sections +=
            model.records.run_of(btf::ExtPart::lines, model.types, program.section).value_or(btf::RecordRun{}).count;
    }
    CRUCIBLE_TEST_ASSERT(kTest, lines == of_the_sections);
    counts.lines += lines;
}

// The programs of raw tracepoints of the embedded objects: the ones of the sense hub,
// one of sched_tp_btf and two of syscall_tp_btf.  The fixed records hold no raw
// tracepoint, so each of them is refused.
constexpr std::size_t kTracingProgramsOfTheHub = 34;
constexpr std::size_t kTracingPrograms = kTracingProgramsOfTheHub + 1 + 2;

// Each program has a prepared form, or the refusal of the part that the fixed
// records lack.
void test_prepares_each_program() {
    ::crucible::test::BtfBlob const blob = ::crucible::test::known_record_bytes();
    btf::TargetRecords const kernel = records_of(blob);
    Counts counts{};
    auto const visit = [&](::fixy::TextView name, perf::ObjectBytes bytes) noexcept {
        prepare_object(name, bytes, kernel, counts);
    };
    ::crucible::test::for_each_perf_object(visit);
    ::crucible::test::for_each_stub_object(visit);
    CRUCIBLE_TEST_ASSERT(kTest, counts.with_no_event == kTracingPrograms && counts.with_no_variable == 1);
    CRUCIBLE_TEST_ASSERT(kTest, counts.prepared != 0 && counts.lines != 0);
    ::fixy::check::pass(kTest, "  test_prepares_each_program: {} programs with {} lines, {} with no event\n",
                        counts.prepared, counts.lines, counts.with_no_event);
}

// The type records of a kernel with the raw tracepoint sched_switch, whose
// struct task_struct holds tgid and pid as signed integers of size bytes.
[[nodiscard]] btf::TargetRecords task_records(std::uint32_t size) noexcept {
    ::crucible::test::RecordsBuilder builder{};
    std::uint32_t const integer = builder.type(builder.name("pid_t"), btf::Kind::integer, 0, size);
    builder.word((1U << 24U) | (size * 8));
    builder.type(builder.name("btf_trace_sched_switch"), btf::Kind::type_alias, 0, integer);
    builder.type(builder.name("task_struct"), btf::Kind::structure, 2, 64);
    builder.member(builder.name("tgid"), integer, 0);
    builder.member(builder.name("pid"), integer, 32 * 8);
    ::crucible::test::BtfBlob const blob = builder.bytes();
    return records_of(blob);
}

// A kernel that has one raw tracepoint of the hub and lacks the others.  The load of
// the hub leaves out only the programs of the others, so one absent event does not
// refuse the hub.
void test_leaves_out_only_the_absent_events() {
    btf::TargetRecords const kernel = task_records(4);
    perf::ObjectModel const model = model_of("sense_hub", perf::sense_hub_bpf_object());
    std::size_t left_out = 0;
    for (perf::ObjectProgram const& program : model.programs) {
        bool const is_present =
            program.attach != bpf::ExpectedAttach::raw_tracepoint || program.event.view() == "sched_switch";
        CRUCIBLE_TEST_ASSERT(kTest, perf::has_event(program, kernel) == is_present);
        left_out += is_present ? 0U : 1U;
    }
    CRUCIBLE_TEST_ASSERT(kTest, left_out == kTracingProgramsOfTheHub - 1);
    ::fixy::check::pass(kTest, "  test_leaves_out_only_the_absent_events: PASSED\n");
}

// The two events of a TCP socket fire often and in a task that can lose its CPU, and the
// kernel then skips the raw program of such an event for each other task on that CPU.  A
// lost change of the state leaves the gauge of the connections wrong for ever.  So both
// events have the program of a record, which runs with preemption off.
void test_events_of_a_tcp_socket_keep_their_record() {
    perf::ObjectModel const model = model_of("sense_hub", perf::sense_hub_bpf_object());
    std::size_t records = 0;
    for (perf::ObjectProgram const& program : model.programs) {
        ::fixy::TextView const event = program.event.view();
        CRUCIBLE_TEST_ASSERT(kTest, event != "inet_sock_set_state" && event != "tcp_probe");
        records += event == "sock/inet_sock_set_state" || event == "tcp/tcp_probe" ? 1U : 0U;
    }
    CRUCIBLE_TEST_ASSERT(kTest, records == 2);
    ::fixy::check::pass(kTest, "  test_events_of_a_tcp_socket_keep_their_record: PASSED\n");
}

// The start of the name of a tracepoint of one system call, and of the function of the
// kernel for that call, at one side of the call.
struct CallNames final {
    ::fixy::TextView tracepoint{};
    ::fixy::TextView function{};
    bpf::FunctionSide side = bpf::FunctionSide::entry;
    std::uint32_t pad_after_side = 0;
};
constexpr ::fixy::FixedArray<CallNames, 2> kSides{
    CallNames{.tracepoint = "syscalls/sys_enter_", .function = "__x64_sys_", .side = bpf::FunctionSide::entry},
    CallNames{.tracepoint = "syscalls/sys_exit_", .function = "__x64_sys_", .side = bpf::FunctionSide::exit}};

// The functions of the kernel that make the attach of traced and of probed functions, the one
// that keeps the exits of the calls in progress at another attach to a traced function, and
// the one that runs the program of a system call tracepoint with preemption on.
constexpr ::fixy::TextView kTracedAttach = "bpf_tracing_multi_attach";
constexpr ::fixy::TextView kKeptExits = "arch_bpf_trampoline_skip";
constexpr ::fixy::TextView kProbedAttach = "bpf_kprobe_multi_link_attach";
constexpr ::fixy::TextView kPreemptedRun = "trace_call_bpf_faultable";

// The name in the kernel of the function of the call whose tracepoint event starts with
// names.tracepoint, or no value for another event.
[[nodiscard]] ::fixy::Option<::fixy::FixedText<64>> function_of(::fixy::TextView event, CallNames names) noexcept {
    if (!::fixy::starts_with(event, names.tracepoint)) return ::fixy::none;
    std::size_t const start = names.tracepoint.size();
    ::fixy::FixedText<64> function{};
    bool const is_whole =
        function.append(names.function).is_ok()
        && function.append(event.window(start, event.size() - start).expect("a call follows the start")).is_ok();
    CRUCIBLE_TEST_ASSERT(kTest, is_whole);
    return ::fixy::some(function);
}

// The type records of a kernel that has the function of each tracepoint program of
// model for one system call, kTracedAttach, kKeptExits, kProbedAttach and kPreemptedRun, other
// than the function absent.
[[nodiscard]] btf::TargetRecords call_records(perf::ObjectModel const& model, ::fixy::TextView absent) noexcept {
    ::crucible::test::RecordsBuilder builder{};
    std::uint32_t const prototype = builder.type(0, btf::Kind::function_prototype, 0, 0);
    for (CallNames const names : kSides) {
        for (perf::ObjectProgram const& program : model.programs) {
            for (::fixy::FixedText<64> const& function : function_of(program.event.view(), names)) {
                if (function.view() == absent) continue;
                builder.type(builder.name(function.view()), btf::Kind::function, 0, prototype);
            }
        }
    }
    for (::fixy::TextView const name :
         ::fixy::FixedArray<::fixy::TextView, 4>{kTracedAttach, kKeptExits, kProbedAttach, kPreemptedRun}) {
        if (name != absent) builder.type(builder.name(name), btf::Kind::function, 0, prototype);
    }
    ::crucible::test::BtfBlob const blob = builder.bytes();
    return records_of(blob);
}

using ::crucible::perf::SystemCallForm;

// The two forms whose programs run at many functions, which the object has only where the
// names of the functions are the ones of x86-64.
constexpr ::fixy::FixedArray<SystemCallForm, 2> kFormsOfMany{SystemCallForm::traced_functions,
                                                             SystemCallForm::probed_functions};
#if defined(__x86_64__)
constexpr bool kHasFormsOfMany = true;
#else
constexpr bool kHasFormsOfMany = false;
#endif

// The programs of form in model that trace the function of name at side for a kernel, and
// that fill the groups of the tracepoint program row.
[[nodiscard]] std::size_t count_tracing(perf::ObjectModel const& model, btf::TargetRecords const& kernel,
                                        SystemCallForm form, bpf::FunctionSide side, ::fixy::TextView name,
                                        perf::HubProgram const& row) noexcept {
    std::size_t programs = 0;
    for (perf::ObjectProgram const& program : model.programs) {
        if (perf::call_form_of(program) != ::fixy::some(form) || program.side != side) continue;
        perf::HubProgram const groups = perf::find_hub_program(program.name.view());
        perf::TracedFunctions const functions =
            perf::find_traced_functions(program, model.types, kernel).expect("the kernel has each function");
        for (perf::NamedFunction const& traced : functions) {
            CRUCIBLE_TEST_ASSERT(kTest, traced.cookie != bpf::AttachCookie{0} && traced.type != btf::TypeId{0});
            ::fixy::CText const text = ::fixy::mint_c_text(traced.name.view()).expect("the name ends with a zero");
            if (text.view() != name) continue;
            CRUCIBLE_TEST_ASSERT(kTest, groups.first <= row.first && row.last <= groups.last);
            ++programs;
        }
    }
    return programs;
}

// The side at which a program of many functions counts the call that the tracepoint program
// row counts at side.  A call that a filter refused fires its exit tracepoint and calls no
// function.  So the munmap, whose result tells nothing, counts at its enter with a tracepoint
// and at its exit with a function.
[[nodiscard]] bpf::FunctionSide side_of_function(perf::HubProgram const& row, bpf::FunctionSide side) noexcept {
    return row.name == "sense_munmap_enter" ? bpf::FunctionSide::exit : side;
}

// The hub counts the same system calls in each of its forms.  In each form of many
// functions, one program traces the function of each tracepoint program at its side, and it
// fills the same group.  No program traces another function, because the kernel of the test
// has only these.
void test_each_form_counts_the_same_calls() {
    perf::ObjectModel const model = model_of("sense_hub", perf::sense_hub_bpf_object());
    btf::TargetRecords const kernel = call_records(model, "");
    std::size_t tracepoints = 0;
    for (CallNames const names : kSides) {
        for (perf::ObjectProgram const& program : model.programs) {
            for (::fixy::FixedText<64> const& function : function_of(program.event.view(), names)) {
                ++tracepoints;
                perf::HubProgram const row = perf::find_hub_program(program.name.view());
                bpf::FunctionSide const side = side_of_function(row, names.side);
                for (SystemCallForm const form : kFormsOfMany) {
                    CRUCIBLE_TEST_ASSERT(kTest, count_tracing(model, kernel, form, side, function.view(), row)
                                                    == (kHasFormsOfMany ? 1U : 0U));
                }
            }
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, tracepoints == 20);
    ::fixy::check::pass(kTest, "  test_each_form_counts_the_same_calls: PASSED\n");
}

// A kernel that lacks one function or the attach of a form does not take that form.  A
// kernel that runs the programs of the tracepoints with preemption off does not take the
// probed functions, because its tracepoints lose nothing.
void test_a_kernel_takes_the_forms_that_it_has() {
    perf::ObjectModel const model = model_of("sense_hub", perf::sense_hub_bpf_object());
    perf::ObjectModel const other = model_of("lock_contention", perf::lock_contention_bpf_object());
    auto const takes = [&model](::fixy::TextView absent, SystemCallForm form) noexcept {
        return perf::attaches_many_functions(model, call_records(model, absent), form);
    };
    for (SystemCallForm const form : kFormsOfMany) {
        CRUCIBLE_TEST_ASSERT(kTest, takes("", form) == kHasFormsOfMany);
        CRUCIBLE_TEST_ASSERT(kTest, !takes("__x64_sys_brk", form));
        CRUCIBLE_TEST_ASSERT(kTest, !perf::attaches_many_functions(other, call_records(model, ""), form));
    }
    CRUCIBLE_TEST_ASSERT(kTest, !takes(kTracedAttach, SystemCallForm::traced_functions));
    CRUCIBLE_TEST_ASSERT(kTest, !takes(kKeptExits, SystemCallForm::traced_functions));
    CRUCIBLE_TEST_ASSERT(kTest, takes(kKeptExits, SystemCallForm::probed_functions) == kHasFormsOfMany);
    CRUCIBLE_TEST_ASSERT(kTest, takes(kTracedAttach, SystemCallForm::probed_functions) == kHasFormsOfMany);
    CRUCIBLE_TEST_ASSERT(kTest, takes(kPreemptedRun, SystemCallForm::traced_functions) == kHasFormsOfMany);
    CRUCIBLE_TEST_ASSERT(kTest, !takes(kPreemptedRun, SystemCallForm::probed_functions));
    CRUCIBLE_TEST_ASSERT(kTest, !takes(kProbedAttach, SystemCallForm::probed_functions));
    ::fixy::check::pass(kTest, "  test_a_kernel_takes_the_forms_that_it_has: PASSED\n");
}

using ::crucible::perf::CounterKind;
using ::crucible::perf::CountRange;
using ::crucible::perf::HubGroup;
using ::crucible::perf::HubWindow;
using ::crucible::perf::Idx;
using ::crucible::perf::kNoBound;

// Each program of the hub has one row in the table of the groups, and each row names a
// program.  Only the programs for the system calls fill the groups of them, and only the
// probed functions fill more than one group.
void test_each_program_of_the_hub_has_its_groups() {
    perf::ObjectModel const model = model_of("sense_hub", perf::sense_hub_bpf_object());
    std::size_t of_many = 0;
    for (perf::ObjectProgram const& program : model.programs) {
        std::size_t rows = 0;
        for (perf::HubProgram const& row : perf::kHubPrograms)
            rows += row.name == program.name.view() ? 1U : 0U;
        if (rows != 1) ::fixy::report(::fixy::Sink::Err, "  {} has {} rows\n", program.name.view(), rows);
        CRUCIBLE_TEST_ASSERT(kTest, rows == 1);
        perf::HubProgram const row = perf::find_hub_program(program.name.view());
        ::fixy::Option<SystemCallForm> const form = perf::call_form_of(program);
        bool const is_in_the_calls = row.last <= perf::kSystemCallGroups.last;
        CRUCIBLE_TEST_ASSERT(kTest, is_in_the_calls == form.is_some());
        CRUCIBLE_TEST_ASSERT(kTest, form == ::fixy::some(SystemCallForm::probed_functions) || row.first == row.last);
        of_many += perf::traces_many_functions(program) ? 1U : 0U;
    }
    // The rows of the ten programs of many functions have no program on another architecture.
    CRUCIBLE_TEST_ASSERT(kTest, of_many == (kHasFormsOfMany ? 10U : 0U));
    CRUCIBLE_TEST_ASSERT(kTest, model.programs.size() - of_many == perf::kHubPrograms.size() - 10);
    perf::HubProgram const unknown = perf::find_hub_program("no_program_of_the_hub");
    CRUCIBLE_TEST_ASSERT(kTest, unknown.first == HubGroup::file_io && unknown.last == HubGroup::host_alarms);
    ::fixy::check::pass(kTest, "  test_each_program_of_the_hub_has_its_groups: PASSED\n");
}

#if defined(__x86_64__)
// The table of the calls has one row for each call of the object, with the group of its
// program and the number of the kernel, and no other row.
void test_the_table_of_the_calls() {
    perf::ObjectModel const model = model_of("sense_hub", perf::sense_hub_bpf_object());
    std::size_t covered = 0;
    for (perf::HubCall const& call : perf::kHubCalls) {
        CRUCIBLE_TEST_ASSERT(kTest, crucible::test::number_in_the_kernel(call.name) == ::fixy::some(call.number));
        bool has_program = false;
        for (CallNames const names : kSides) {
            for (perf::ObjectProgram const& program : model.programs) {
                ::fixy::TextView const event = program.event.view();
                if (!::fixy::starts_with(event, names.tracepoint)) continue;
                std::size_t const start = names.tracepoint.size();
                if (event.window(start, event.size() - start) != ::fixy::some(call.name)) continue;
                CRUCIBLE_TEST_ASSERT(kTest, perf::find_hub_program(program.name.view()).first == call.group);
                has_program = true;
                ++covered;
            }
        }
        CRUCIBLE_TEST_ASSERT(kTest, has_program);
    }
    // The 20 programs of one call each: socket and futex have one at each side.
    CRUCIBLE_TEST_ASSERT(kTest, covered == 20);
    ::fixy::check::pass(kTest, "  test_the_table_of_the_calls: PASSED\n");
}
#endif

// A thread in a counted call changes the group of that call, and one that the kernel does not
// tell can change each group of the system calls.  A thread in another call, or in none,
// changes nothing.
void test_reads_the_call_of_a_thread() {
    auto const is_group = [](::fixy::TextView text, HubGroup group) noexcept {
        return perf::groups_of_open_call(text).is_some_and(
            [group](perf::HubGroupRange groups) noexcept { return groups.first == group && groups.last == group; });
    };
    CRUCIBLE_TEST_ASSERT(kTest, is_group("0 0x3 0x7f00 0x4 0x0 0x0 0x0 0x7ffc 0x7f01\n", HubGroup::file_io));
    CRUCIBLE_TEST_ASSERT(kTest, is_group("202 0x7f00 0x80 0x0 0x0 0x0 0x0 0x7ffc 0x7f01\n", HubGroup::futexes));
    CRUCIBLE_TEST_ASSERT(kTest, is_group("45 0x3 0x7f00 0x4 0x0 0x0 0x0 0x7ffc 0x7f01\n", HubGroup::socket_io));
    CRUCIBLE_TEST_ASSERT(kTest, is_group("435 0x7f00\n", HubGroup::threads));
    // The sleep of nanosleep, the wait of epoll_wait, and a page fault outside of a call.
    for (::fixy::TextView const text :
         ::fixy::FixedArray<::fixy::TextView, 3>{"35 0x7f00 0x0\n", "232 0x4 0x7f00\n", "-1 0x7ffc 0x7f01\n"})
        CRUCIBLE_TEST_ASSERT(kTest, perf::groups_of_open_call(text).is_none());
    for (::fixy::TextView const text :
         ::fixy::FixedArray<::fixy::TextView, 4>{"running\n", "", "no call", "99999999999999999999 0x0\n"}) {
        CRUCIBLE_TEST_ASSERT(
            kTest, perf::groups_of_open_call(text).is_some_and([](perf::HubGroupRange groups) noexcept {
                return groups.first == perf::kSystemCallGroups.first && groups.last == perf::kSystemCallGroups.last;
            }));
    }
    CRUCIBLE_TEST_ASSERT(kTest, perf::tells_a_running_thread("running\n") && !perf::tells_a_running_thread("0 0x3\n"));
    ::fixy::check::pass(kTest, "  test_reads_the_call_of_a_thread: PASSED\n");
}

// The index of group in the skipped runs of a window.
[[nodiscard]] ::fixy::Index<crucible::perf::kHubGroups> index_of(HubGroup group) noexcept {
    return ::fixy::Index<crucible::perf::kHubGroups>::check(std::to_underlying(group)).expect("each group has a place");
}

// The index of counter in a snapshot.
[[nodiscard]] ::fixy::Index<crucible::perf::NUM_COUNTERS> index_of(Idx counter) noexcept {
    return ::fixy::Index<crucible::perf::NUM_COUNTERS>::check(std::size_t{counter}).expect("each counter has a slot");
}

// A window tells the truth of each kind of counter: what a skipped run or a drop of its
// group leaves, and that a loss of another group changes nothing.
void test_a_window_gives_the_range_of_a_counter() {
    namespace hub = ::crucible::perf;
    HubWindow whole{};
    for (Idx const counter :
         ::fixy::FixedArray<Idx, 4>{hub::IO_READ_OPS, hub::IO_READ_BYTES, hub::FUTEX_WAIT_COUNT, hub::FUTEX_WAIT_NS})
        whole.growth.counters.set(index_of(counter), 1000);
    whole.end.counters.set(index_of(hub::RECLAIM_STALL_LOOPS), 7);
    constexpr CountRange kExact{.low = 1000, .high = 1000};
    constexpr CountRange kUnknown{.low = 0, .high = kNoBound};
    CRUCIBLE_TEST_ASSERT(kTest, kExact.is_exact() && !kUnknown.is_exact());
    CRUCIBLE_TEST_ASSERT(kTest, whole.range_of(hub::IO_READ_OPS) == kExact);
    CRUCIBLE_TEST_ASSERT(kTest, whole.range_of(hub::IO_READ_BYTES) == kExact);
    CRUCIBLE_TEST_ASSERT(kTest, whole.range_of(hub::FUTEX_WAIT_NS) == kExact);
    CRUCIBLE_TEST_ASSERT(kTest, whole.range_of(hub::RECLAIM_STALL_LOOPS) == (CountRange{.low = 7, .high = 7}));
    CRUCIBLE_TEST_ASSERT(kTest, whole.range_of(hub::NET_TCP_ESTABLISHED) == kUnknown);
    CRUCIBLE_TEST_ASSERT(kTest, whole.range_of(hub::NUM_COUNTERS) == kUnknown);

    // Three skipped runs of the file calls hide at most three reads and any count of bytes.
    HubWindow skipped = whole;
    skipped.skipped.set(index_of(HubGroup::file_io), 3);
    skipped.skipped_since_load.set(index_of(HubGroup::file_io), 3);
    CRUCIBLE_TEST_ASSERT(kTest, skipped.range_of(hub::IO_READ_OPS) == (CountRange{.low = 1000, .high = 1003}));
    CRUCIBLE_TEST_ASSERT(kTest, skipped.range_of(hub::IO_READ_BYTES) == (CountRange{.low = 1000, .high = kNoBound}));
    CRUCIBLE_TEST_ASSERT(kTest, skipped.range_of(hub::FUTEX_WAIT_COUNT) == kExact);

    // A run that the kernel skipped before the window can leave a start for it.  It hides no
    // event of the window.
    HubWindow earlier = whole;
    earlier.skipped_since_load.set(index_of(HubGroup::futexes), 1);
    earlier.skipped_since_load.set(index_of(HubGroup::reclaim), 1);
    CRUCIBLE_TEST_ASSERT(kTest, earlier.range_of(hub::FUTEX_WAIT_COUNT) == kExact);
    CRUCIBLE_TEST_ASSERT(kTest, earlier.range_of(hub::FUTEX_WAIT_NS) == kUnknown);
    CRUCIBLE_TEST_ASSERT(kTest, earlier.range_of(hub::RECLAIM_STALL_LOOPS) == kUnknown);

    // A drop in the window hides a time, and no event.  A drop before it is no loss of the
    // window, but a gauge keeps the loss of it.
    HubWindow dropped = whole;
    dropped.growth.counters.set(index_of(hub::FUTEX_DROPS), 1);
    dropped.end.counters.set(index_of(hub::RECLAIM_DROPS), 1);
    CRUCIBLE_TEST_ASSERT(kTest, dropped.range_of(hub::FUTEX_WAIT_COUNT) == kExact);
    CRUCIBLE_TEST_ASSERT(kTest, dropped.range_of(hub::FUTEX_WAIT_NS) == kUnknown);
    CRUCIBLE_TEST_ASSERT(kTest, dropped.range_of(hub::RECLAIM_STALL_LOOPS) == kUnknown);
    CRUCIBLE_TEST_ASSERT(kTest, dropped.range_of(hub::DIRECT_RECLAIM_NS).is_exact());

    // A program that does not count leaves its group with no upper end.
    HubWindow missing = whole;
    missing.skipped.set(index_of(HubGroup::file_io), kNoBound);
    missing.skipped_since_load.set(index_of(HubGroup::file_io), kNoBound);
    CRUCIBLE_TEST_ASSERT(kTest, missing.range_of(hub::IO_READ_OPS) == (CountRange{.low = 1000, .high = kNoBound}));
    ::fixy::check::pass(kTest, "  test_a_window_gives_the_range_of_a_counter: PASSED\n");
}

// The first program of the object of name with the records kernel must give
// the refusal of a field with the text expected.
void expect_field_refusal(::fixy::TextView name, perf::ObjectBytes bytes, btf::TargetRecords const& kernel,
                          ::fixy::TextView expected) noexcept {
    perf::ObjectModel const model = model_of(name, bytes);
    perf::PrepareText text{};
    ::fixy::Result<perf::PreparedProgram, PrepareRefusal> ready =
        perf::prepare_program(allocation(), model, perf::ProgramPlace{0}, kernel, text);
    CRUCIBLE_TEST_ASSERT(kTest, ready.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, ready.err().expect("the reason") == PrepareRefusal::field_refused);
    if (text.view() != expected) ::fixy::report(::fixy::Sink::Err, "  the text is \"{}\"\n", text.view());
    CRUCIBLE_TEST_ASSERT(kTest, text.view() == expected);
}

// A field of another size gives a refusal that names the program, the record,
// the field and the two sizes, and a field that the kernel lacks one that names
// the field.  The program of sched_tp_btf copies the ids of a task with a fixed
// count of bytes, so it takes no other size.
void test_names_the_field_of_a_refusal() {
    btf::TargetRecords const wide = task_records(8);
    expect_field_refusal("sched_tp_btf", perf::sched_tp_btf_bpf_object(), wide,
                         "handle_sched_switch_btf: the field task_struct.pid has 4 bytes in the object and 8 bytes in "
                         "the kernel: field_size_differs");
    expect_field_refusal("sched_switch", perf::sched_switch_bpf_object(), wide,
                         "handle_sched_switch: the field trace_event_raw_sched_switch.prev_pid has no offset in the "
                         "kernel: no_target");
    // The same program takes ids of the size of the object, at other offsets.
    btf::TargetRecords const same = task_records(4);
    perf::PrepareText text{};
    perf::ObjectModel const model = model_of("sched_tp_btf", perf::sched_tp_btf_bpf_object());
    perf::PreparedProgram const ready =
        perf::prepare_program(allocation(), model, perf::ProgramPlace{0}, same, text).expect("the kernel fits");
    CRUCIBLE_TEST_ASSERT(kTest, ready.event == btf::TypeId{2} && text.size() == 0);
    ::fixy::check::pass(kTest, "  test_names_the_field_of_a_refusal: PASSED\n");
}

// The refusal of the program of a copy of sched_switch whose second record of
// part has an offset of 4 bytes more, which is the middle of an instruction.
[[nodiscard]] PrepareRefusal refusal_of_a_moved_record(btf::ExtPart part, btf::TargetRecords const& kernel) noexcept {
    ::fixy::HeapArray<std::uint8_t> bytes =
        ::fixy::mint_heap_array_copy<std::uint8_t>(allocation(), perf::sched_switch_bpf_object());
    elf::ElfImage const image = ::crucible::test::object_image(bytes.view());
    std::size_t const section =
        ::crucible::test::section_at(image, image.find_section(".BTF.ext").expect("the object holds records")).offset;
    auto const header = ::foundation::os::read_record<btf::ExtHeader>(bytes.view(), section).expect("the header");
    auto const relocations =
        ::foundation::os::read_record<btf::ExtRelocationPart>(bytes.view(), section + sizeof(btf::ExtHeader))
            .expect("the part of the relocations");
    bool const is_line = part == btf::ExtPart::lines;
    // A part starts with the size of its records.  A block of it starts with the
    // name of its section and the count of its records.
    std::size_t const first = section + header.header_bytes
                            + (is_line ? header.line_offset : relocations.relocation_offset)
                            + 3 * sizeof(std::uint32_t);
    std::size_t const second = first + (is_line ? sizeof(btf::LineRecord) : sizeof(btf::CoreRelocation));
    std::uint8_t const low = *bytes.view().get(second).expect("the record is inside the object");
    CRUCIBLE_TEST_ASSERT(kTest, low % kInstructionBytes == 0);
    bytes.set(second, ::fixy::wrapping_narrow<std::uint8_t>(low + 4U));

    perf::ObjectModel const model =
        perf::read_object_model(allocation(), bytes.view()).expect("the model reads no offset of a record");
    perf::PrepareText text{};
    return perf::prepare_program(allocation(), model, perf::ProgramPlace{0}, kernel, text)
        .err()
        .expect("the prepare refuses the record");
}

// A record between two instructions is a refusal, and the prepare never leaves
// it out.
void test_refuses_a_record_between_instructions() {
    ::crucible::test::BtfBlob const blob = ::crucible::test::known_record_bytes();
    btf::TargetRecords const kernel = records_of(blob);
    constexpr ::fixy::FixedArray<btf::ExtPart, 2> kParts{btf::ExtPart::lines, btf::ExtPart::relocations};
    for (btf::ExtPart const part : kParts) {
        CRUCIBLE_TEST_ASSERT(kTest,
                             refusal_of_a_moved_record(part, kernel) == PrepareRefusal::record_between_instructions);
    }
    ::fixy::check::pass(kTest, "  test_refuses_a_record_between_instructions: PASSED\n");
}

// An object with a map needs Linux 5.14, and the refusal has a step of its own.
// An object with no map needs no proof.
void test_needs_the_release_of_the_index() {
    constexpr os::KernelVersion kLastWithout{5, 13, 19};
    constexpr os::KernelVersion kFirstWith{5, 14, 0};
    perf::ObjectModel const with_maps = model_of("sched_switch", perf::sched_switch_bpf_object());
    perf::ObjectLoadRefusal const refusal =
        perf::admit_maps(with_maps, kLastWithout).err().expect("the release does not read an index");
    CRUCIBLE_TEST_ASSERT(kTest, refusal.step == perf::LoadStep::kernel_release);
    CRUCIBLE_TEST_ASSERT(kTest, refusal.error == os::Errno::eopnotsupp);
    CRUCIBLE_TEST_ASSERT(kTest, perf::admit_maps(with_maps, kFirstWith).expect("the release fits").is_some());

    perf::ObjectModel whole = model_of("sched_switch", perf::sched_switch_bpf_object());
    perf::ObjectModel const with_no_map{.types = std::move(whole.types), .records = std::move(whole.records)};
    CRUCIBLE_TEST_ASSERT(kTest, perf::admit_maps(with_no_map, kLastWithout).expect("no map needs it").is_none());
    ::fixy::check::pass(kTest, "  test_needs_the_release_of_the_index: PASSED\n");
}

// Type records of the kernel that did not read refuse the load before its first
// call, with the error of the read.  A process with no right to load reaches
// that refusal too.  The log and the place of an earlier load do not stay.
void test_refuses_records_that_did_not_read() {
    namespace eff = ::foundation::effects;
    using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
    IoBlockCtx const ctx{eff::testing::test()};
    perf::KernelRecords const absent =
        ::fixy::err(btf::KernelRecordsError{.step = btf::KernelRecordsStep::open, .error = os::Errno::enoent});
    perf::LoadText<512> text{};
    CRUCIBLE_TEST_ASSERT(kTest, text.log.append("an earlier log").is_ok() && text.place.append("earlier").is_ok());
    ::fixy::Result<perf::LoadedObject, perf::ObjectLoadRefusal> const loaded = perf::load_object(
        ctx, allocation(), model_of("sched_switch", perf::sched_switch_bpf_object()), absent, perf::ObjectLoadOptions{},
        [](perf::ProgramPlace, perf::ObjectProgram const&) noexcept { return true; }, text);
    perf::ObjectLoadRefusal const refusal = loaded.err().expect("a load with no records has no object");
    CRUCIBLE_TEST_ASSERT(kTest, refusal.step == perf::LoadStep::kernel_records);
    CRUCIBLE_TEST_ASSERT(kTest, refusal.error == os::Errno::enoent);
    CRUCIBLE_TEST_ASSERT(kTest, text.log.size() == 0 && text.place.size() == 0);
    ::fixy::check::pass(kTest, "  test_refuses_records_that_did_not_read: PASSED\n");
}

// The names of the maps in the kernel.
void test_names_of_the_maps() {
    perf::ObjectModel const model = model_of("sched_switch", perf::sched_switch_bpf_object());
    std::size_t constants = 0;
    for (perf::ObjectMap const& map : model.maps) {
        perf::KernelName const name = perf::kernel_name_of(map, "crucible_sched_switch");
        if (map.constants.is_empty()) {
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::starts_with(map.name.view(), name.view()));
            continue;
        }
        ++constants;
        CRUCIBLE_TEST_ASSERT(kTest, name.view() == "crucible.rodata");
    }
    CRUCIBLE_TEST_ASSERT(kTest, constants == 1);
    ::fixy::check::pass(kTest, "  test_names_of_the_maps: PASSED\n");
}

// The id that the cases write, with four different bytes.
constexpr crucible::perf::GlobalProcessId kWatched{0x04030201};

// True when the constants that the load writes hold kWatched at the byte first,
// and the byte of the object at each other place.
[[nodiscard]] bool has_the_id_at(perf::ObjectMap const& map, ::fixy::View<std::uint8_t const> written,
                                 std::uint64_t first) noexcept {
    if (written.size() != map.constants.size()) return false;
    for (std::size_t position = 0; position < written.size(); ++position) {
        bool const is_of_the_id = position >= first && position < first + 4;
        std::uint8_t const expected = is_of_the_id ? ::fixy::wrapping_narrow<std::uint8_t>(position - first + 1)
                                                   : *map.constants.get(position).expect("the position is inside");
        if (*written.get(position).expect("the position is inside") != expected) return false;
    }
    return true;
}

// The offset of the symbol target_tgid of the object of bytes, or no value.  The
// answer comes from the symbol table alone, and the model reads the type records.
[[nodiscard]] ::fixy::Option<std::uint64_t> symbol_of_the_process(perf::ObjectBytes bytes) noexcept {
    elf::ElfImage const image = ::crucible::test::object_image(bytes);
    for (std::uint32_t index = 0; index < image.section_count(); ++index) {
        elf::SectionHeader const table = ::crucible::test::section_at(image, elf::SectionIndex{index});
        if (table.type != elf::SectionType::symbol_table) continue;
        for (std::uint32_t place = 0; place < image.symbol_count(table); ++place) {
            elf::Symbol const symbol =
                image.symbol(table, elf::SymbolIndex{place}).expect("the symbol is inside its table");
            if (image.is_symbol_named(table, symbol, "target_tgid")) return ::fixy::some(std::uint64_t{symbol.value});
        }
    }
    return ::fixy::none;
}

// The load of each embedded object writes the id of the process at the symbol
// target_tgid, and it changes no other constant.  The compiler can put a table of
// its own first, so the place is not always the first word.  An object with no
// such symbol takes no process.
void test_writes_the_process_at_its_symbol() {
    std::size_t watching = 0;
    std::size_t behind_a_table = 0;
    ::crucible::test::for_each_embedded_object([&](::fixy::TextView name, perf::ObjectBytes bytes) noexcept {
        perf::ObjectModel const model = model_of(name, bytes);
        ::fixy::Option<crucible::perf::GlobalProcessId> const process = ::fixy::some(kWatched);
        ::fixy::Option<std::uint64_t> const symbol = symbol_of_the_process(bytes);
        if (symbol.is_none()) {
            CRUCIBLE_TEST_ASSERT(kTest, model.watched_process.is_none());
            CRUCIBLE_TEST_ASSERT(kTest, perf::place_watched_process(model, process).err().value_or({}).step
                                            == perf::LoadStep::process_not_taken);
            CRUCIBLE_TEST_ASSERT(kTest, perf::place_watched_process(model, ::fixy::none)
                                            .expect("an object with no constant needs no process")
                                            .is_none());
            return;
        }
        std::uint64_t const first = ::fixy::Option<std::uint64_t>{symbol}.expect("the test above found the symbol");
        CRUCIBLE_TEST_ASSERT(kTest, perf::place_watched_process(model, ::fixy::none).err().value_or({}).step
                                        == perf::LoadStep::process_not_given);
        ::fixy::Option<perf::WatchedProcess> const watched =
            perf::place_watched_process(model, process).expect("the object takes the process");
        std::uint32_t place = 0;
        std::size_t written = 0;
        for (perf::ObjectMap const& map : model.maps) {
            perf::MapPlace const map_place{place++};
            if (map.constants.is_empty()) continue;
            ::fixy::HeapArray<std::uint8_t> const constants =
                perf::copy_constants(allocation(), map, map_place, watched);
            CRUCIBLE_TEST_ASSERT(kTest, has_the_id_at(map, constants.view(), first));
            ++written;
        }
        CRUCIBLE_TEST_ASSERT(kTest, written == 1);
        ++watching;
        behind_a_table += first != 0 ? 1U : 0U;
    });
    CRUCIBLE_TEST_ASSERT(kTest, watching != 0);
    ::fixy::check::pass(kTest,
                        "  test_writes_the_process_at_its_symbol: {} objects, {} with the process behind a table\n",
                        watching, behind_a_table);
}

// The write goes to the place that it names, whatever the compiler of the objects
// does: in the middle of the constants, and in no map of another place.
void test_writes_only_the_named_place() {
    constexpr ::fixy::FixedArray<std::uint8_t, 12> kConstants{9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9};
    perf::ObjectMap const map{perf::MapDefinition{}, kConstants.view()};
    for (std::uint32_t const first : ::fixy::FixedArray<std::uint32_t, 3>{0, 4, 8}) {
        ::fixy::Option<perf::WatchedProcess> const watched = ::fixy::some(
            perf::WatchedProcess{.place = {.map = perf::MapPlace{1}, .offset = first}, .process = kWatched});
        ::fixy::HeapArray<std::uint8_t> const own = perf::copy_constants(allocation(), map, perf::MapPlace{1}, watched);
        CRUCIBLE_TEST_ASSERT(kTest, has_the_id_at(map, own.view(), first));
        ::fixy::HeapArray<std::uint8_t> const other =
            perf::copy_constants(allocation(), map, perf::MapPlace{0}, watched);
        CRUCIBLE_TEST_ASSERT(kTest, has_the_id_at(map, other.view(), kConstants.size()));
    }
    ::fixy::check::pass(kTest, "  test_writes_only_the_named_place: PASSED\n");
}

// A load whose object needs a process, and that gets none, stops before the first
// call of the kernel, and its text names the constant.
void test_refuses_a_sense_with_no_process() {
    namespace eff = ::foundation::effects;
    using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
    IoBlockCtx const ctx{eff::testing::test()};
    perf::ObjectModel own = model_of("sched_switch", perf::sched_switch_bpf_object());
    perf::KernelRecords const records =
        btf::TargetRecords::order(allocation(), std::move(own.types)).expect("the records of an object have few names");
    perf::LoadText<512> text{};
    ::fixy::Result<perf::LoadedObject, perf::ObjectLoadRefusal> const loaded = perf::load_object(
        ctx, allocation(), model_of("sched_switch", perf::sched_switch_bpf_object()), records,
        perf::ObjectLoadOptions{}, [](perf::ProgramPlace, perf::ObjectProgram const&) noexcept { return true; }, text);
    perf::ObjectLoadRefusal const refusal = loaded.err().expect("a sense with no process has no object");
    CRUCIBLE_TEST_ASSERT(kTest, refusal.step == perf::LoadStep::process_not_given);
    CRUCIBLE_TEST_ASSERT(kTest, text.place.view() == "target_tgid");
    ::fixy::check::pass(kTest, "  test_refuses_a_sense_with_no_process: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_bpf_load_prepare:\n");
    test_prepares_each_program();
    test_leaves_out_only_the_absent_events();
    test_events_of_a_tcp_socket_keep_their_record();
    test_each_form_counts_the_same_calls();
    test_a_kernel_takes_the_forms_that_it_has();
    test_each_program_of_the_hub_has_its_groups();
#if defined(__x86_64__)
    test_the_table_of_the_calls();
#endif
    test_reads_the_call_of_a_thread();
    test_a_window_gives_the_range_of_a_counter();
    test_names_the_field_of_a_refusal();
    test_refuses_a_record_between_instructions();
    test_needs_the_release_of_the_index();
    test_refuses_records_that_did_not_read();
    test_names_of_the_maps();
    test_writes_the_process_at_its_symbol();
    test_writes_only_the_named_place();
    test_refuses_a_sense_with_no_process();
    ::fixy::check::pass(kTest, "test_bpf_load_prepare: all PASSED\n");
    return 0;
}
