#pragma once

// The load of a BPF object into the kernel from its model
// (crucible/perf/detail/BpfModel.h), through the bpf door of fixy/os/Bpf.h.
//
//   load_object(ctx, alloc, model, kernel, options, wants, text)
//       the maps and the programs of model in the kernel, or the
//       ObjectLoadRefusal of the first step that fails
//   prepare_program(alloc, model, place, kernel, text)
//       one program as the kernel takes it: its instructions with each name
//       of a map and each offset of a field, and its records
//
// The steps of a load
//   1. The type records of the object.
//   2. Each map, in the order of the model.  So the place of a map in the model
//      is its index in the instructions.
//   3. The value of the constants with the id of the watched process, and the
//      end of each write to them.
//   4. Each program that wants accepts.  A program of a tracepoint that the
//      kernel lacks fails its load, so a caller refuses such a program there.
//
// The release of the kernel
//   A program names its maps by their index, which the kernel reads since Linux
//   5.14.  On an older kernel the load of an object with a map stops before its
//   first call, with the step kernel_release and the error eopnotsupp, and the
//   report names both releases.  There is no second path for an older kernel.
//
// The offsets of the fields
//   A program reads a field of a struct of the kernel at the offset that the
//   compiler wrote, and a relocation of the object names the field.  The
//   prepare finds the field in kernel, the type records of the running kernel,
//   and writes its offset (fixy/os/BtfCore.h).
//
// The watched process
//   The programs of a sense count the events of the process that the constant
//   target_tgid names, and they count nothing while it is zero.  The model gives
//   the place of the constant, and the load writes the id there.  An object with
//   the constant needs a process, and an object with no such constant takes none.
//   Each other pair is a refusal before the first call of the kernel, because its
//   programs would load, attach and tell nothing of the process.
//
// The log
//   The verifier writes its log into the LoadText of the caller, and the
//   refusal tells whether the log is whole.  A refusal of the prepare writes
//   its text there too: the program, the record, the field and the two sizes
//   for a field of another size.  report_load_refusal reports both.
//
// A LoadedObject owns the maps and the programs, and its end closes them.  It
// keeps the type records of its maps beside them, so typed_map compares each
// map with the records of its own object.  It keeps no model: the Views of a
// model borrow the bytes of the object, and each part of a LoadedObject holds
// the name and the numbers that a reader needs after the load.

#include <crucible/perf/detail/BpfModel.h>
#include <crucible/perf/detail/GlobalTask.h>

#include <fixy/Core.h>
#include <fixy/os/Bpf.h>
#include <fixy/os/BpfTypedMap.h>
#include <fixy/os/Btf.h>
#include <fixy/os/BtfCore.h>
#include <fixy/os/BtfExt.h>
#include <foundation/NoObject.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/KernelFloor.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::perf::detail {

// The step of a load that failed.
enum class LoadStep : std::uint8_t {
    type_records = 1,
    map,
    constants,
    freeze,
    prepare,
    program,
    kernel_release,
    kernel_records,
    caller_ids,
    // The object holds target_tgid, and the caller names no process.
    process_not_given,
    // The caller names a process, and the object holds no target_tgid.
    process_not_taken,
};

// The refusal of a load: the step, the error of the kernel, the place of the
// map or of the program in the model, and whether log holds the whole log of
// the kernel.  A refusal of the step prepare holds einval, and one of the step
// kernel_records the error of the read of the type records of the kernel.  One of
// the step caller_ids holds the error of the load or of the run of the program
// that reads the global ids, esrch for the ids of the idle task, and erange for a
// word past the limit of the ids.
struct ObjectLoadRefusal final {
    LoadStep step = LoadStep::type_records;
    bool is_log_whole = true;
    ::foundation::os::Errno error = ::foundation::os::Errno::einval;
    std::uint32_t place = 0;
};

// The type records of the running kernel, or the error of their read.  The read
// takes some million bytes, so a load of more than one object reads them one
// time and gives them to each object.  Each load refuses a failed read itself.
using KernelRecords = ::fixy::Result<::fixy::btf::TargetRecords, ::fixy::btf::KernelRecordsError>;

// What a caller gives a load beside the model.
struct ObjectLoadOptions final {
    // The start of the name of the map of the constants in the kernel, of which
    // the load takes the first 8 characters.
    ::fixy::TextView name{};
    // The task whose process the programs watch, for an object with the constant
    // target_tgid, and no value for each other object.
    ::fixy::Option<GlobalTaskRef> watched{};
};

// The word that the load writes into the constants: the global id of the watched
// process, at the place of target_tgid.
struct WatchedProcess final {
    MapByte place{};
    GlobalProcessId process{};
};

// The reason that a program has no prepared form.
enum class PrepareRefusal : std::uint8_t {
    no_storage = 1,
    use_of_another_instruction,
    kernel_variable_absent,
    event_absent,
    functions_absent,
    field_refused,
    record_past_the_program,
    record_between_instructions,
};

// The text of a refusal of the prepare.
using PrepareText = ::fixy::FixedText<512>;

// A function that a program of many functions traces: its name in the kernel with a zero
// at its end, its cookie, and its id in the types of the kernel.
struct NamedFunction final {
    ModelName name{};
    ::fixy::bpf::AttachCookie cookie{0};
    ::fixy::btf::TypeId type{0};
    std::uint32_t pad_after_type = 0;
};

// The functions of one program of many functions.
using TracedFunctions = ::fixy::FixedList<NamedFunction, ::fixy::bpf::kMostTracedFunctions>;

// One program as the kernel takes it.  The offset of each record counts the
// instructions from the first one of the program.
struct PreparedProgram final {
    ::fixy::HeapArray<::fixy::bpf::Instruction, ::fixy::WithHolder> instructions{};
    ::fixy::HeapArray<::fixy::btf::FunctionRecord, ::fixy::WithHolder> functions{};
    ::fixy::HeapArray<::fixy::btf::LineRecord, ::fixy::WithHolder> lines{};
    // The type of the raw tracepoint of a program in kernel, or void.
    ::fixy::btf::TypeId event{0};
    // The functions of a program of many functions, and none for each other program.  The
    // loaded program takes them.
    ::fixy::HeapArray<NamedFunction, ::fixy::HandedOn> traced{};
};

// True when a kernel with the type records kernel has the raw tracepoint of program,
// and for a program of no raw tracepoint.
[[nodiscard]] bool has_event(ObjectProgram const& program, ::fixy::btf::TargetRecords const& kernel) noexcept;

// The functions of program, a program of many functions of an object with
// the type records types.  The event of the program names an enum of types.  Each
// enumerator is the name of the enum, an underscore and the name of the function, and
// its value is the cookie.  So the object is the one place that names the functions.
// No value for a program of another form, for an enum that types lacks, that has no
// enumerator or whose enumerators break this rule, and for a function that the kernel
// lacks.  Complexity: linear in types and in the enumerators.
[[nodiscard]] ::fixy::Option<TracedFunctions> find_traced_functions(ObjectProgram const& program,
                                                                    ::fixy::btf::TypeRecords const& types,
                                                                    ::fixy::btf::TargetRecords const& kernel) noexcept;

// True when model has programs of many functions of the form calls, and a kernel with the
// type records kernel has the attach of this form and each of their functions.  For the
// probed functions the kernel must also have a reason: it runs the program of a system call
// tracepoint with preemption on.  The kernel can still refuse the attach.
[[nodiscard]] bool attaches_many_functions(ObjectModel const& model, ::fixy::btf::TargetRecords const& kernel,
                                           SystemCallForm calls) noexcept;

// The program at place of model for a kernel with the type records kernel.  A
// refusal writes its reason into text.  Complexity: linear in the instructions
// and in the records of the section, and for each relocation logarithmic in the
// types of kernel.
[[nodiscard]] ::fixy::Result<PreparedProgram, PrepareRefusal>
prepare_program(::foundation::effects::Alloc alloc, ObjectModel const& model, ProgramPlace place,
                ::fixy::btf::TargetRecords const& kernel, PrepareText& text) noexcept;

// The place and the id of the process that the programs of model watch, or no value
// for an object that watches none.  An object that needs a process and gets none
// gives the refusal process_not_given, and an object that gets a process and takes
// none gives process_not_taken.
[[nodiscard]] ::fixy::Result<::fixy::Option<WatchedProcess>, ObjectLoadRefusal>
place_watched_process(ObjectModel const& model, ::fixy::Option<GlobalProcessId> const& process) noexcept;

// The constants of map, the map at place of its model, with the id of watched at
// its place.  Each other byte keeps the value of the object.
[[nodiscard]] ::fixy::HeapArray<std::uint8_t> copy_constants(::foundation::effects::Alloc alloc, ObjectMap const& map,
                                                             MapPlace place,
                                                             ::fixy::Option<WatchedProcess> const& watched) noexcept;

// The name of map in the kernel, which takes at most 15 characters.  The
// constants get the first 8 characters of object before their own name.
using KernelName = ::fixy::FixedText<::fixy::bpf::kMostNameCharacters>;
[[nodiscard]] KernelName kernel_name_of(ObjectMap const& map, ::fixy::TextView object) noexcept;

// The proof that a kernel of release reads the maps of model by their index.  A
// kernel before Linux 5.14 gives no proof.  Then a model with a map gives the
// refusal kernel_release, and a model with no map gives no value, which its
// programs do not need.
[[nodiscard]] ::fixy::Result<::fixy::Option<::fixy::bpf::MapIndexProof>, ObjectLoadRefusal>
admit_maps(ObjectModel const& model, ::foundation::os::KernelVersion release) noexcept;

// What a refused load tells beside its ObjectLoadRefusal: the name of the map or
// of the program that failed, or an empty name, and the log of the kernel or the
// text of the prepare.
template <std::size_t Capacity>
struct LoadText final {
    ModelName place{};
    ::fixy::FixedText<Capacity> log{};
};

// The name in model of the map or of the program that refusal names, or an
// empty name for a step of the whole object.
[[nodiscard]] ModelName name_refused_place(ObjectModel const& model, ObjectLoadRefusal refusal) noexcept;

// Reports the refusal of the load of the object of name on stderr, with the
// name place and the text log.
void report_refusal_(::fixy::TextView name, ObjectLoadRefusal refusal, ::fixy::TextView place,
                     ::fixy::TextView log) noexcept;

// Reports the refusal of the load of the object of name on stderr, with what the
// load wrote into text.
template <std::size_t Capacity>
void report_load_refusal(::fixy::TextView name, ObjectLoadRefusal refusal, LoadText<Capacity> const& text) noexcept {
    report_refusal_(name, refusal, text.place.view(), text.log.view());
}

// The part of a LoadedObject that has no typed form.
enum class MapLookupRefusal : std::uint8_t {
    absent = 1,
    type_differs,
};

// A map of a loaded object: its name and its handle.
struct LoadedMap final {
    ModelName name{};
    ::fixy::bpf::UntypedMap handle;
};

// A program of a loaded object: its place in the model, its name, its type and its
// handle.  A program of many functions has their side and their names too.
struct LoadedProgram final {
    ProgramPlace place{0};
    ModelName name{};
    ::fixy::bpf::ProgramType type = ::fixy::bpf::ProgramType::syscall;
    ::fixy::bpf::FunctionSide side = ::fixy::bpf::FunctionSide::entry;
    ::fixy::bpf::ProgramHandle handle{};
    ::fixy::HeapArray<NamedFunction, ::fixy::WithHolder> traced{};
};

// The maps of a model in the kernel, in the order of the model, and the programs
// that a load made.
struct LoadedParts final {
    ::fixy::SegmentList<LoadedMap, ::fixy::WithHolder> maps{};
    ::fixy::SegmentList<LoadedProgram, ::fixy::WithHolder> programs{};
};

// The maps and the programs of one object in the kernel.  Only load_object
// makes it.
class LoadedObject final {
public:
    LoadedObject(LoadedObject&&) noexcept = default;
    LoadedObject(LoadedObject const&) = delete("one owner closes the maps and the programs of an object");
    LoadedObject& operator=(LoadedObject const&) = delete("one owner closes the maps and the programs of an object");
    ~LoadedObject() = default;

    // The maps, in the order of the model.
    [[nodiscard]] ::fixy::SegmentList<LoadedMap, ::fixy::WithHolder> const& maps() const& noexcept {
        return parts_.maps;
    }
    void maps() const&& = delete("the maps of a temporary object end at the end of the full expression");

    // The programs that the load made, in the order of the model.
    [[nodiscard]] ::fixy::SegmentList<LoadedProgram, ::fixy::WithHolder> const& programs() const& noexcept {
        return parts_.programs;
    }
    void programs() const&& = delete("the programs of a temporary object end at the end of the full expression");

    // The borrow of the map of name as a map of bytes, or no value for a name
    // of no map.  Complexity: linear in the maps.
    [[nodiscard]] ::fixy::Option<::fixy::bpf::UntypedMapRef<::fixy::bpf::map_rights>>
    map(::fixy::TextView name) const& noexcept;
    void map(::fixy::TextView name) const&& =
        delete("the borrow of a map of a temporary object dangles at the end of the full expression");

    // The borrow of the map of name as a map of Key and Value, after a compare
    // of its type records with the two types (mint_typed_bpf_map_ref).
    template <class Key, class Value>
        requires ::fixy::bpf::DescribedEntries<Key, Value>
    [[nodiscard]] ::fixy::Result<::fixy::bpf::MapRef<Key, Value, ::fixy::bpf::map_rights>, MapLookupRefusal>
    typed_map(::fixy::TextView name) const& noexcept {
        CRUCIBLE_LET_ELSE(place, place_of_map_(name), ::fixy::err(MapLookupRefusal::absent));
        LoadedMap const& found = *parts_.maps.get(place.raw()).expect("the place names a loaded map");
        return ::fixy::bpf::mint_typed_bpf_map_ref<Key, Value>(found.handle, types_)
            .map_err([](::fixy::bpf::MapTypeRefusal) noexcept { return MapLookupRefusal::type_differs; });
    }
    template <class Key, class Value>
    void typed_map(::fixy::TextView name) const&& =
        delete("the borrow of a map of a temporary object dangles at the end of the full expression");

private:
    friend class LoadedObjectDoor;

    LoadedObject(::fixy::btf::TypeRecords types, LoadedParts parts) noexcept
        : types_{std::move(types)}, parts_{std::move(parts)} {}

    // The place of the map of name in the maps.
    [[nodiscard]] ::fixy::Option<MapPlace> place_of_map_(::fixy::TextView name) const noexcept;

    ::fixy::btf::TypeRecords types_;
    LoadedParts parts_{};
};

// Makes map, the map at place of its model, whose type records are records.
// object starts the name of the constants in the kernel.  The constants get their
// value here, with the id of watched, and no write follows it.
template <::foundation::effects::IsCtx Ctx>
    requires ::fixy::bpf::CtxFitsBpfCall<Ctx>
[[nodiscard]] ::fixy::Result<::fixy::bpf::UntypedMap, ObjectLoadRefusal>
load_map(Ctx const& ctx, ::foundation::effects::Alloc alloc, ObjectMap const& map, MapPlace place,
         ::fixy::bpf::TypeInfoRef records, ::fixy::TextView object,
         ::fixy::Option<WatchedProcess> const& watched) noexcept {
    namespace bpf = ::fixy::bpf;
    using ::foundation::os::Errno;
    auto const refuse_at = [place](LoadStep step) noexcept {
        return [place, step](Errno error) noexcept {
            return ObjectLoadRefusal{.step = step, .error = error, .place = place.raw()};
        };
    };
    KernelName const name = kernel_name_of(map, object);
    // A map of stack traces has no types, and the constants have the type of
    // their value alone.
    ::fixy::Option<bpf::MapTypeIds> types{};
    if (map.value != ::fixy::btf::TypeId{0}) {
        types = ::fixy::some(bpf::MapTypeIds{.records = records, .key = map.key, .value = map.value});
    }
    CRUCIBLE_TRY(held, bpf::mint_untyped_bpf_map(ctx, bpf::UntypedMapShape{.type = map.type,
                                                                           .entries = map.entries,
                                                                           .flags = map.flags,
                                                                           .name = name.view(),
                                                                           .types = types,
                                                                           .key_bytes = map.key_bytes,
                                                                           .value_bytes = map.value_bytes})
                           .map_err(refuse_at(LoadStep::map)));
    bpf::UntypedMap made = std::move(held).consume();
    if (map.constants.is_empty()) return made;
    ::fixy::HeapArray<std::uint8_t> const value = copy_constants(alloc, map, place, watched);
    ::fixy::FixedArray<std::uint8_t, sizeof(std::uint32_t)> const key{};
    CRUCIBLE_TRY(
        _, bpf::update_bpf_map_bytes(ctx, made, key.view(), value.view()).map_err(refuse_at(LoadStep::constants)));
    CRUCIBLE_TRY(_, bpf::freeze_bpf_map(ctx, made.ref()).map_err(refuse_at(LoadStep::freeze)));
    return made;
}

// What each program of an object shares at its load: the type records of the
// object, its maps in the order of the model, and its license.
struct SharedParts final {
    ::fixy::bpf::TypeInfoRef records;
    ::fixy::bpf::ProgramMaps maps{};
    ::fixy::CText license{""};
};

// Prepares and loads the program at place of model.
template <::foundation::effects::IsCtx Ctx, std::size_t Capacity>
    requires ::fixy::bpf::CtxFitsBpfLoad<Ctx, Capacity>
[[nodiscard]] ::fixy::Result<LoadedProgram, ObjectLoadRefusal>
load_program(Ctx const& ctx, ::foundation::effects::Alloc alloc, ObjectModel const& model, ProgramPlace place,
             ::fixy::btf::TargetRecords const& kernel, SharedParts const& shared,
             ::fixy::FixedText<Capacity>& log) noexcept {
    namespace bpf = ::fixy::bpf;
    ObjectProgram const& program = *model.programs.get(place.raw()).expect("the place names a program of the model");
    PrepareText text{};
    CRUCIBLE_TRY(
        ready,
        prepare_program(alloc, model, place, kernel, text).map_err([place, &text, &log](PrepareRefusal) noexcept {
            log.clear();
            for (char const character : text.view()) {
                if (log.append(character).is_err()) break;
            }
            return ObjectLoadRefusal{.step = LoadStep::prepare, .place = place.raw()};
        }));
    std::size_t const name_size = ::fixy::min(program.name.view().size(), bpf::kMostNameCharacters);
    bpf::ProgramShape const shape{.type = program.type,
                                  .attach = program.attach,
                                  .instructions = ready.instructions.view(),
                                  .maps = shared.maps,
                                  .license = shared.license,
                                  .name = program.name.view().window(0, name_size).value_or(::fixy::TextView{}),
                                  .records = ::fixy::some(bpf::ProgramRecords{.records = shared.records,
                                                                              .functions = ready.functions.view(),
                                                                              .lines = ready.lines.view()}),
                                  .attach_type_id = ready.event};
    CRUCIBLE_TRY(held, bpf::mint_bpf_program(ctx, shape, log).map_err([place](bpf::LoadRefusal refusal) noexcept {
        return ObjectLoadRefusal{.step = LoadStep::program,
                                 .is_log_whole = refusal.is_log_whole,
                                 .error = refusal.error,
                                 .place = place.raw()};
    }));
    return LoadedProgram{.place = place,
                         .name = program.name,
                         .type = program.type,
                         .side = program.side,
                         .handle = std::move(held).consume(),
                         .traced = std::move(ready.traced)};
}

// The door to the constructor of a LoadedObject.  No object of it exists.  Its
// member is private, and load_object is its one friend.
class LoadedObjectDoor final : ::foundation::NoObject<LoadedObjectDoor> {
    template <::foundation::effects::IsCtx Ctx, std::size_t Capacity, class Wants>
        requires ::fixy::bpf::CtxFitsBpfLoad<Ctx, Capacity>
    friend auto load_object(Ctx const& ctx, ::foundation::effects::Alloc alloc, ObjectModel model,
                            KernelRecords const& kernel, ObjectLoadOptions const& options, Wants wants,
                            LoadText<Capacity>& text) noexcept -> ::fixy::Result<LoadedObject, ObjectLoadRefusal>;

    [[nodiscard]] static LoadedObject make_(::fixy::btf::TypeRecords types, LoadedParts parts) noexcept {
        return LoadedObject{std::move(types), std::move(parts)};
    }
};

// Loads the maps and the programs of model into the kernel, whose type records
// are kernel.  wants(place, program) tells for the ObjectProgram at each
// ProgramPlace of model whether the load makes it.  Complexity: one call for
// each map and for each program, and the prepare of each program.
template <::foundation::effects::IsCtx Ctx, std::size_t Capacity, class Wants>
    requires ::fixy::bpf::CtxFitsBpfLoad<Ctx, Capacity>
[[nodiscard]] ::fixy::Result<LoadedParts, ObjectLoadRefusal>
load_parts(Ctx const& ctx, ::foundation::effects::Alloc alloc, ObjectModel const& model,
           ::fixy::btf::TargetRecords const& kernel, ObjectLoadOptions const& options, Wants wants,
           ::fixy::FixedText<Capacity>& log) noexcept {
    namespace bpf = ::fixy::bpf;
    using ::foundation::os::Errno;
    ::fixy::Option<GlobalProcessId> const process =
        ::fixy::Option<GlobalTaskRef>{options.watched}.map([](GlobalTaskRef task) noexcept { return task->process(); });
    CRUCIBLE_TRY(watched, place_watched_process(model, process));
    CRUCIBLE_TRY(proof, admit_maps(model, ::foundation::os::running_kernel()));
    CRUCIBLE_TRY(held,
                 bpf::mint_bpf_type_info(ctx, model.types.bytes(), log).map_err([](bpf::LoadRefusal refusal) noexcept {
                     return ObjectLoadRefusal{
                         .step = LoadStep::type_records, .is_log_whole = refusal.is_log_whole, .error = refusal.error};
                 }));
    bpf::TypeInfoHandle const records = std::move(held).consume();

    LoadedParts parts{};
    ::fixy::FixedList<bpf::UntypedMapRef<bpf::map_rights>, bpf::kMostProgramMaps> borrows{};
    std::uint32_t place = 0;
    for (ObjectMap const& map : model.maps) {
        CRUCIBLE_TRY(made, load_map(ctx, alloc, map, MapPlace{place}, records.ref(), options.name, watched));
        if (borrows.append(made.ref()).is_err()) {
            return ::fixy::err(ObjectLoadRefusal{.step = LoadStep::map, .error = Errno::e2big, .place = place});
        }
        parts.maps.append(alloc, LoadedMap{.name = map.name, .handle = std::move(made)});
        ++place;
    }

    // The kernel reads the license up to its zero.
    ::fixy::FixedText<sizeof(ModelName)> license{};
    bool const is_license_whole = license.append(model.license.view()).is_ok() && license.append('\0').is_ok();
    CRUCIBLE_LET_ELSE(license_text, ::fixy::mint_c_text(license.view()),
                      ::fixy::err(ObjectLoadRefusal{.step = LoadStep::program}));
    if (!is_license_whole) return ::fixy::err(ObjectLoadRefusal{.step = LoadStep::program, .error = Errno::e2big});

    bpf::ProgramMaps const program_maps = proof.match(
        [&borrows](bpf::MapIndexProof admitted) noexcept { return bpf::ProgramMaps{admitted, borrows.view()}; },
        []() noexcept { return bpf::ProgramMaps{}; });
    SharedParts const shared{.records = records.ref(), .maps = program_maps, .license = license_text};
    place = 0;
    for (ObjectProgram const& program : model.programs) {
        ProgramPlace const program_place{place++};
        if (!wants(program_place, program)) continue;
        CRUCIBLE_TRY(made, load_program(ctx, alloc, model, program_place, kernel, shared, log));
        parts.programs.append(alloc, std::move(made));
    }
    return parts;
}

// Loads model into the kernel with load_parts, and gives the object that owns
// the type records of the model and the parts.  A refused load writes the name of the place that
// failed and the log into text.  Records that did not read give the step
// kernel_records before the first call of the kernel.
//
// The object holds no borrow of the kernel records and none of the bytes of
// the model.  The match of the records gives only the parts, whose names,
// handles and numbers can hold no borrow, and the model ends with the load.
template <::foundation::effects::IsCtx Ctx, std::size_t Capacity, class Wants>
    requires ::fixy::bpf::CtxFitsBpfLoad<Ctx, Capacity>
[[nodiscard]] auto load_object(Ctx const& ctx, ::foundation::effects::Alloc alloc, ObjectModel model,
                               KernelRecords const& kernel, ObjectLoadOptions const& options, Wants wants,
                               LoadText<Capacity>& text) noexcept -> ::fixy::Result<LoadedObject, ObjectLoadRefusal> {
    using Loaded = ::fixy::Result<LoadedParts, ObjectLoadRefusal>;
    text.place = ModelName{};
    text.log.clear();
    Loaded loaded = kernel.match(
        [&ctx, alloc, &model = std::as_const(model), &options, wants,
         &log = text.log](::fixy::btf::TargetRecords const& records) noexcept -> Loaded {
            return load_parts(ctx, alloc, model, records, options, wants, log);
        },
        [](::fixy::btf::KernelRecordsError const& error) noexcept -> Loaded {
            return ::fixy::err(ObjectLoadRefusal{.step = LoadStep::kernel_records, .error = error.error});
        });
    CRUCIBLE_TRY(parts, std::move(loaded).map_err([&model, &text](ObjectLoadRefusal refusal) noexcept {
        text.place = name_refused_place(model, refusal);
        return refusal;
    }));
    return LoadedObjectDoor::make_(std::move(model.types), std::move(parts));
}

}  // namespace crucible::perf::detail
