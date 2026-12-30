// The part of the load of a BPF object that makes no call of the kernel
// (crucible/perf/detail/BpfLoad.h): the prepare of a program, the constants,
// the names, and the report of a refusal.

#include <crucible/perf/detail/BpfLoad.h>

#include <fixy/os/BtfCore.h>
#include <foundation/os/AbiRecords.h>
#include <foundation/os/FlagAdmitted.h>
#include <foundation/os/KernelFloor.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::perf::detail {

namespace bpf = ::fixy::bpf;
namespace btf = ::fixy::btf;
namespace os = ::foundation::os;

namespace {

using Alloc = ::foundation::effects::Alloc;
using Bytes = ::fixy::View<std::uint8_t const>;
using Step = ::fixy::Result<::fixy::Unit, PrepareRefusal>;

constexpr std::uint32_t kInstructionBytes = sizeof(bpf::Instruction);

// A function that a kernel has when a load can take the form of the row.
struct FormFunction final {
    SystemCallForm form = SystemCallForm::tracepoints;
    ::fixy::TextView name{};
};

// The kernel functions that make an attach to many functions, and the one that runs the
// program of a system call tracepoint with preemption on.  A kernel without the last one
// loses no run of the tracepoint programs.  An older one of them can lose an exit of a
// probed function with no count, because all return probes of the host share a fixed pool.
// A kernel without arch_bpf_trampoline_skip, up to Linux 7.2.9, loses the exits of the calls
// in progress at each later attach to a traced function, also at one of another process.
constexpr ::fixy::FixedArray<FormFunction, 4> kFormFunctions{
    FormFunction{SystemCallForm::traced_functions, "bpf_tracing_multi_attach"},
    FormFunction{SystemCallForm::traced_functions, "arch_bpf_trampoline_skip"},
    FormFunction{SystemCallForm::probed_functions, "bpf_kprobe_multi_link_attach"},
    FormFunction{SystemCallForm::probed_functions, "trace_call_bpf_faultable"},
};

// The characters of the name of an object that the name of its constants
// takes: the kernel takes 15, and ".rodata" has 7.
constexpr std::size_t kObjectNameCharacters = 8;

// The pair of the instruction at place and the next one, which is the zero
// instruction past the end.
[[nodiscard]] bpf::InstructionPair pair_at(::fixy::HeapArray<bpf::Instruction> const& instructions,
                                           std::size_t place) noexcept {
    auto const instruction_at = [&instructions](std::size_t position) noexcept {
        return instructions.view()
            .get(position)
            .map([](auto found) noexcept { return bpf::Instruction{*found}; })
            .value_or(bpf::Instruction{});
    };
    return bpf::InstructionPair{.first = instruction_at(place), .second = instruction_at(place + 1)};
}

// Puts pair at place.  The second half goes only into a place that exists.
void put_pair(::fixy::HeapArray<bpf::Instruction>& instructions, std::size_t place,
              bpf::InstructionPair const& pair) noexcept {
    instructions.set(place, pair.first);
    if (place + 1 < instructions.size()) instructions.set(place + 1, pair.second);
}

// The instructions of program, as records.
[[nodiscard]] ::fixy::Option<::fixy::HeapArray<bpf::Instruction>> copy_instructions(Alloc alloc,
                                                                                    Bytes program) noexcept {
    std::size_t const count = program.size() / kInstructionBytes;
    CRUCIBLE_LET_ELSE(instructions,
                      ::fixy::try_mint_heap_array_zeroed<bpf::Instruction>(alloc, ::fixy::ElementCount{count}).ok(),
                      ::fixy::none);
    for (std::size_t place = 0; place < count; ++place) {
        CRUCIBLE_LET_ELSE(instruction, os::read_record<bpf::Instruction>(program, place * kInstructionBytes),
                          ::fixy::none);
        instructions.set(place, instruction);
    }
    return ::fixy::some(std::move(instructions));
}

// The text of the bytes of a name, cut at the room of a ModelName.
[[nodiscard]] ModelName text_of(Bytes name) noexcept {
    ModelName text{};
    for (std::uint8_t const byte : name) {
        if (text.append(::fixy::bit_cast<char>(byte)).is_err()) break;
    }
    return text;
}

// Writes the name of target into the load at place of instructions.  A
// variable of the kernel gets its type in kernel.
[[nodiscard]] Step write_use(ObjectModel const& model, ObjectProgram const& program, ObjectUse const& use,
                             btf::TargetRecords const& kernel, ::fixy::HeapArray<bpf::Instruction>& instructions,
                             PrepareText& text) noexcept {
    std::size_t const place = use.instruction.raw();
    bpf::InstructionPair const load = pair_at(instructions, place);
    // The type of a variable of the kernel, or void for a use of a map.
    btf::TypeId const variable = use.target.match([](WholeMap const&) noexcept { return btf::TypeId{0}; },
                                                  [](MapByte const&) noexcept { return btf::TypeId{0}; },
                                                  [](KernelVariable const& named) noexcept { return named.variable; });
    btf::TypeId found{0};
    if (variable != btf::TypeId{0}) {
        CRUCIBLE_LET_ELSE(type, model.types.type(variable), ::fixy::err(PrepareRefusal::kernel_variable_absent));
        ModelName const name = text_of(model.types.name_bytes(type.name).value_or(Bytes{}));
        found = kernel.find(btf::Kind::variable, name.view()).value_or(btf::TypeId{0});
        if (found == btf::TypeId{0}) {
            static_cast<void>(
                ::fixy::format(text, "{}: the kernel has no variable {}", program.name.view(), name.view()));
            return ::fixy::err(PrepareRefusal::kernel_variable_absent);
        }
    }
    ::fixy::Option<bpf::InstructionPair> named = use.target.match(
        [load](WholeMap const& whole) noexcept { return bpf::name_map(load, bpf::ProgramMapIndex{whole.map.raw()}); },
        [load](MapByte const& byte) noexcept {
            return bpf::name_map_byte(load, bpf::ProgramMapIndex{byte.map.raw()}, byte.offset);
        },
        [load, found](KernelVariable const&) noexcept { return bpf::name_kernel_variable(load, found); });
    CRUCIBLE_LET_ELSE(written, std::move(named), ::fixy::err(PrepareRefusal::use_of_another_instruction));
    put_pair(instructions, place, written);
    return ::fixy::Unit{};
}

// True when the byte offset of the section of program lies in the program.  The
// records of a section belong to each of its programs.
[[nodiscard]] bool holds_offset(ObjectProgram const& program, std::uint32_t offset) noexcept {
    return offset >= program.first && offset - program.first < program.instructions.size();
}

// The place in program of the instruction at the byte offset of its section,
// which lies in the program.  An offset between two instructions names none.
[[nodiscard]] ::fixy::Result<std::uint32_t, PrepareRefusal> place_of(ObjectProgram const& program,
                                                                     std::uint32_t offset) noexcept {
    std::uint32_t const inside = offset - program.first;
    if (inside % kInstructionBytes != 0) return ::fixy::err(PrepareRefusal::record_between_instructions);
    return inside / kInstructionBytes;
}

// Writes the offset of the field of relocation in kernel into the instruction
// at place.
[[nodiscard]] Step write_field(ObjectModel const& model, ObjectProgram const& program,
                               btf::CoreRelocation const& relocation, std::uint32_t place,
                               btf::TargetRecords const& kernel, ::fixy::HeapArray<bpf::Instruction>& instructions,
                               PrepareText& text) noexcept {
    btf::FieldName const field = btf::name_field(model.types, relocation).ok().value_or(btf::FieldName{});
    auto const reason_of = [](btf::CoreRefusal refusal) noexcept {
        return ::fixy::enumerator_name_text(refusal).value_or("unknown");
    };
    ::fixy::Result<btf::FieldOffset, btf::CoreRefusal> resolved =
        btf::resolve_field_offset(model.types, relocation, kernel);
    if (resolved.is_err()) {
        static_cast<void>(::fixy::format(text, "{}: the field {} has no offset in the kernel: {}", program.name.view(),
                                         field.view(),
                                         reason_of(resolved.err().expect("a refused field holds its reason"))));
        return ::fixy::err(PrepareRefusal::field_refused);
    }
    btf::FieldOffset const offset = std::move(resolved).expect("the field has its offset");
    ::fixy::Result<bpf::InstructionPair, btf::CoreRefusal> patched =
        btf::patch_field_offset(pair_at(instructions, place), offset);
    if (patched.is_err()) {
        static_cast<void>(::fixy::format(text,
                                         "{}: the field {} has {} bytes in the object and {} bytes in the kernel: {}",
                                         program.name.view(), field.view(), offset.local_size, offset.target_size,
                                         reason_of(patched.err().expect("a refused patch holds its reason"))));
        return ::fixy::err(PrepareRefusal::field_refused);
    }
    put_pair(instructions, place, std::move(patched).expect("the instruction holds the offset"));
    return ::fixy::Unit{};
}

// The records of the part part of the section of program that lie in the
// program, with the offset of each in instructions from its first one.  The
// load needs them in the order of the section, which the compiler gives.
template <class Record>
[[nodiscard]] ::fixy::Result<::fixy::HeapArray<Record>, PrepareRefusal>
copy_records(Alloc alloc, ObjectModel const& model, ObjectProgram const& program, btf::ExtPart part) noexcept {
    btf::RecordRun const run = model.records.run_of(part, model.types, program.section).value_or(btf::RecordRun{});
    std::size_t count = 0;
    for (std::uint32_t index = 0; index < run.count; ++index) {
        CRUCIBLE_LET_ELSE(record, btf::record_at<Record>(run, index),
                          ::fixy::err(PrepareRefusal::record_past_the_program));
        count += holds_offset(program, record.instruction_offset) ? 1U : 0U;
    }
    CRUCIBLE_LET_ELSE(records, ::fixy::try_mint_heap_array_zeroed<Record>(alloc, ::fixy::ElementCount{count}).ok(),
                      ::fixy::err(PrepareRefusal::no_storage));
    std::size_t kept = 0;
    for (std::uint32_t index = 0; index < run.count && kept < count; ++index) {
        CRUCIBLE_LET_ELSE(record, btf::record_at<Record>(run, index),
                          ::fixy::err(PrepareRefusal::record_past_the_program));
        if (!holds_offset(program, record.instruction_offset)) continue;
        CRUCIBLE_TRY(place, place_of(program, record.instruction_offset));
        record.instruction_offset = place;
        records.set(kept++, record);
    }
    return records;
}

// The type in kernel of the event of program: the alias btf_trace_EVENT of a program
// of a raw tracepoint, and void for each other program.  A raw tracepoint that the
// kernel lacks gives no value.
[[nodiscard]] ::fixy::Option<btf::TypeId> event_type_of(ObjectProgram const& program,
                                                        btf::TargetRecords const& kernel) noexcept {
    if (program.attach != bpf::ExpectedAttach::raw_tracepoint) return ::fixy::some(btf::TypeId{0});
    constexpr ::fixy::TextView kPrefix = "btf_trace_";
    ::fixy::FixedText<kPrefix.size() + sizeof(ModelName)> name{};
    bool const is_whole = name.append(kPrefix).is_ok() && name.append(program.event.view()).is_ok();
    if (!is_whole) return ::fixy::none;
    return kernel.find(btf::Kind::type_alias, name.view());
}

// The type of event_type_of, or a refusal with its reason in text.
[[nodiscard]] ::fixy::Result<btf::TypeId, PrepareRefusal>
find_event(ObjectProgram const& program, btf::TargetRecords const& kernel, PrepareText& text) noexcept {
    ::fixy::Option<btf::TypeId> event = event_type_of(program, kernel);
    if (event.is_none()) {
        static_cast<void>(
            ::fixy::format(text, "{}: the kernel has no raw tracepoint {}", program.name.view(), program.event.view()));
    }
    return std::move(event).ok_or(PrepareRefusal::event_absent);
}

// The function of find_traced_functions that value, an enumerator of the enum of the
// name set in types, names.
[[nodiscard]] ::fixy::Option<NamedFunction> find_traced_function(btf::TypeRecords const& types, Bytes set,
                                                                 btf::EnumValue value,
                                                                 btf::TargetRecords const& kernel) noexcept {
    CRUCIBLE_LET_ELSE(name, types.name_bytes(value.name), ::fixy::none);
    bool const starts_with_set =
        types.has_name_start(value.name, set)
        && name.get(set.size())
               .match([](auto found) noexcept { return *found == '_'; }, []() noexcept { return false; });
    if (!starts_with_set) return ::fixy::none;
    std::size_t const start = set.size() + 1;
    CRUCIBLE_LET_ELSE(rest, name.window(start, name.size() - start), ::fixy::none);
    CRUCIBLE_LET_ELSE(cookie, ::fixy::narrow<std::uint32_t>(value.value), ::fixy::none);
    NamedFunction function{.name = text_of(rest), .cookie = bpf::AttachCookie{cookie}};
    if (function.name.view().size() != rest.size()) return ::fixy::none;
    CRUCIBLE_LET_ELSE(type, kernel.find(btf::Kind::function, function.name.view()), ::fixy::none);
    function.type = type;
    // The kernel reads the name up to its zero.
    if (function.name.append('\0').is_err()) return ::fixy::none;
    return ::fixy::some(function);
}

// The functions of a program of many functions on the heap, an empty array for each
// other program, or a refusal with its reason in text.
[[nodiscard]] ::fixy::Result<::fixy::HeapArray<NamedFunction>, PrepareRefusal>
keep_traced_functions(Alloc alloc, ObjectProgram const& program, btf::TypeRecords const& types,
                      btf::TargetRecords const& kernel, PrepareText& text) noexcept {
    if (!traces_many_functions(program)) return ::fixy::HeapArray<NamedFunction>{};
    ::fixy::Option<TracedFunctions> const found = find_traced_functions(program, types, kernel);
    if (found.is_none()) {
        static_cast<void>(::fixy::format(text, "{}: the kernel lacks a function of the enum {}, or the object has none",
                                         program.name.view(), program.event.view()));
        return ::fixy::err(PrepareRefusal::functions_absent);
    }
    return found.match(
        [alloc](TracedFunctions const& functions) noexcept {
            return ::fixy::mint_heap_array_copy<NamedFunction>(alloc, functions.view());
        },
        []() noexcept { return ::fixy::HeapArray<NamedFunction>{}; });
}

}  // namespace

bool has_event(ObjectProgram const& program, btf::TargetRecords const& kernel) noexcept {
    return event_type_of(program, kernel).is_some();
}

::fixy::Option<TracedFunctions> find_traced_functions(ObjectProgram const& program, btf::TypeRecords const& types,
                                                      btf::TargetRecords const& kernel) noexcept {
    if (!traces_many_functions(program)) return ::fixy::none;
    CRUCIBLE_LET_ELSE(id, types.find(btf::Kind::enumeration, program.event.view()), ::fixy::none);
    CRUCIBLE_LET_ELSE(set, types.type(id), ::fixy::none);
    Bytes const set_name = types.name_bytes(set.name).value_or(Bytes{});
    TracedFunctions functions{};
    for (std::uint32_t index = 0; index < set.record_count; ++index) {
        CRUCIBLE_LET_ELSE(value, types.enum_value(set, index), ::fixy::none);
        CRUCIBLE_LET_ELSE(function, find_traced_function(types, set_name, value, kernel), ::fixy::none);
        if (functions.append(function).is_err()) return ::fixy::none;
    }
    if (functions.size() == 0) return ::fixy::none;
    return ::fixy::some(functions);
}

bool attaches_many_functions(ObjectModel const& model, btf::TargetRecords const& kernel,
                             SystemCallForm calls) noexcept {
    for (FormFunction const& needed : kFormFunctions) {
        if (needed.form == calls && kernel.find(btf::Kind::function, needed.name).is_none()) return false;
    }
    bool has_program = false;
    for (ObjectProgram const& program : model.programs) {
        if (!traces_many_functions(program) || call_form_of(program) != ::fixy::some(calls)) continue;
        if (find_traced_functions(program, model.types, kernel).is_none()) return false;
        has_program = true;
    }
    return has_program;
}

::fixy::Result<PreparedProgram, PrepareRefusal> prepare_program(::foundation::effects::Alloc alloc,
                                                                ObjectModel const& model, ProgramPlace place,
                                                                btf::TargetRecords const& kernel,
                                                                PrepareText& text) noexcept {
    text.clear();
    ObjectProgram const& program = *model.programs.get(place.raw()).expect("the place names a program of the model");
    CRUCIBLE_TRY(event, find_event(program, kernel, text));
    CRUCIBLE_TRY(traced, keep_traced_functions(alloc, program, model.types, kernel, text));
    CRUCIBLE_LET_ELSE(instructions, copy_instructions(alloc, program.instructions),
                      ::fixy::err(PrepareRefusal::no_storage));
    for (ObjectUse const& use : model.uses) {
        if (use.program != place) continue;
        CRUCIBLE_TRY(_, write_use(model, program, use, kernel, instructions, text));
    }
    btf::RecordRun const relocations =
        model.records.run_of(btf::ExtPart::relocations, model.types, program.section).value_or(btf::RecordRun{});
    for (std::uint32_t index = 0; index < relocations.count; ++index) {
        CRUCIBLE_LET_ELSE(relocation, btf::record_at<btf::CoreRelocation>(relocations, index),
                          ::fixy::err(PrepareRefusal::record_past_the_program));
        if (!holds_offset(program, relocation.instruction_offset)) continue;
        CRUCIBLE_TRY(instruction, place_of(program, relocation.instruction_offset));
        CRUCIBLE_TRY(_, write_field(model, program, relocation, instruction, kernel, instructions, text));
    }
    CRUCIBLE_TRY(functions, (copy_records<btf::FunctionRecord>(alloc, model, program, btf::ExtPart::functions)));
    CRUCIBLE_TRY(lines, (copy_records<btf::LineRecord>(alloc, model, program, btf::ExtPart::lines)));
    return PreparedProgram{.instructions = std::move(instructions),
                           .functions = std::move(functions),
                           .lines = std::move(lines),
                           .event = event,
                           .traced = std::move(traced)};
}

::fixy::Result<::fixy::Option<WatchedProcess>, ObjectLoadRefusal>
place_watched_process(ObjectModel const& model, ::fixy::Option<GlobalProcessId> const& process) noexcept {
    if (model.watched_process.is_none() && process.is_none()) return ::fixy::Option<WatchedProcess>{};
    CRUCIBLE_LET_ELSE(place, ::fixy::Option<MapByte>{model.watched_process},
                      ::fixy::err(ObjectLoadRefusal{.step = LoadStep::process_not_taken}));
    CRUCIBLE_LET_ELSE(given, ::fixy::Option<GlobalProcessId>{process},
                      ::fixy::err(ObjectLoadRefusal{.step = LoadStep::process_not_given}));
    return ::fixy::some(WatchedProcess{.place = place, .process = given});
}

::fixy::HeapArray<std::uint8_t> copy_constants(::foundation::effects::Alloc alloc, ObjectMap const& map, MapPlace place,
                                               ::fixy::Option<WatchedProcess> const& watched) noexcept {
    ::fixy::HeapArray<std::uint8_t> copy = ::fixy::mint_heap_array_copy<std::uint8_t>(alloc, map.constants);
    for (WatchedProcess const word : ::fixy::Option<WatchedProcess>{watched}) {
        if (word.place.map != place) continue;
        std::uint32_t const process = std::to_underlying(word.process);
        for (std::size_t index = 0; index < sizeof(process); ++index)
            copy.set(word.place.offset + index, ::fixy::wrapping_narrow<std::uint8_t>(process >> (8 * index)));
    }
    return copy;
}

KernelName kernel_name_of(ObjectMap const& map, ::fixy::TextView object) noexcept {
    KernelName name{};
    auto const append_start = [&name](::fixy::TextView text, std::size_t most) noexcept {
        for (char const character : text) {
            if (name.size() == most || name.append(character).is_err()) return;
        }
    };
    if (!map.constants.is_empty()) append_start(object, kObjectNameCharacters);
    append_start(map.name.view(), bpf::kMostNameCharacters);
    return name;
}

::fixy::Result<::fixy::Option<bpf::MapIndexProof>, ObjectLoadRefusal> admit_maps(ObjectModel const& model,
                                                                                 os::KernelVersion release) noexcept {
    ::fixy::Option<bpf::MapIndexProof> const proof = os::mint_flag_admitted<os::KernelFlag::bpf_map_index>(release);
    if (model.maps.size() != 0 && proof.is_none()) {
        return ::fixy::err(ObjectLoadRefusal{.step = LoadStep::kernel_release, .error = os::Errno::eopnotsupp});
    }
    return proof;
}

ModelName name_refused_place(ObjectModel const& model, ObjectLoadRefusal refusal) noexcept {
    auto const name_of = [](auto found) noexcept { return ModelName{(*found).name}; };
    switch (refusal.step) {
        case LoadStep::prepare:
        case LoadStep::program:
            return model.programs.get(refusal.place).map(name_of).value_or(ModelName{});
        case LoadStep::map:
        case LoadStep::constants:
        case LoadStep::freeze:
            return model.maps.get(refusal.place).map(name_of).value_or(ModelName{});
        case LoadStep::process_not_given:
        case LoadStep::process_not_taken:
            return ModelName{"target_tgid"};
        case LoadStep::type_records:
        case LoadStep::kernel_release:
        case LoadStep::kernel_records:
        case LoadStep::caller_ids:
        default:
            return ModelName{};
    }
}

void report_refusal_(::fixy::TextView name, ObjectLoadRefusal refusal, ::fixy::TextView place,
                     ::fixy::TextView log) noexcept {
    if (refusal.step == LoadStep::kernel_release) {
        os::KernelVersion const needed = os::flag_floor(os::KernelFlag::bpf_map_index).release;
        os::KernelVersion const running = os::running_kernel();
        ::fixy::report(::fixy::Sink::Err,
                       "[crucible::perf] {}: the maps of the programs need Linux {}.{}, and the running kernel is "
                       "{}.{}.{}\n",
                       name, needed.major, needed.minor, running.major, running.minor, running.patch);
        return;
    }
    ::fixy::report(::fixy::Sink::Err, "[crucible::perf] {}: the step {} of the load failed at \"{}\" (error {})\n",
                   name, ::fixy::enumerator_name_text(refusal.step).value_or("unknown"), place,
                   os::error_number(refusal.error));
    if (log.size() == 0) return;
    ::fixy::report(::fixy::Sink::Err, "{}\n{}", log,
                   refusal.is_log_whole ? ::fixy::TextView{}
                                        : ::fixy::TextView{"(the log is longer than its buffer)\n"});
}

::fixy::Option<MapPlace> LoadedObject::place_of_map_(::fixy::TextView name) const noexcept {
    std::uint32_t place = 0;
    for (LoadedMap const& map : parts_.maps) {
        if (map.name.view() == name) return ::fixy::some(MapPlace{place});
        ++place;
    }
    return ::fixy::none;
}

::fixy::Option<bpf::UntypedMapRef<bpf::map_rights>> LoadedObject::map(::fixy::TextView name) const& noexcept {
    CRUCIBLE_LET_ELSE(place, place_of_map_(name), ::fixy::none);
    return ::fixy::some((*parts_.maps.get(place.raw()).expect("the place names a loaded map")).handle.ref());
}

}  // namespace crucible::perf::detail
