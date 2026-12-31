#pragma once

// The model of a BPF object: what the maps, the programs and the relocations
// of the object are, read from its bytes before any call of the kernel.
//
//   read_object_model(alloc, bytes)
//       the model of the relocatable BPF object of bytes, or the ModelError of
//       the first part that the model does not describe
//
// The parts
//   maps       each definition of the section .maps, in the order of the type
//              records, and then the constants of the section .rodata as an
//              array map of one entry
//   programs   each global function of each section of instructions, in the
//              order of the sections and of the symbols
//   uses       each instruction that names a map, a byte of a map or a
//              variable of the kernel.  The compiler writes a relocation for
//              such an instruction, and the loader writes its immediate
//   types      the type records of the object with the layout of each data
//              section, as the kernel takes them
//   records    the records of the functions, of the lines and of the field
//              offsets of the programs
//   watched    the place of the constant target_tgid, which names the process
//              whose events the programs count, when the object holds one.  The
//              model finds it by its name, because the compiler puts constants
//              of its own, such as the table of a switch, in the same section
//
// The layout of the data sections
//   The compiler leaves the size of a data section and the offsets of its
//   variables at zero, because a link can change them.  The model takes the
//   size from the ELF section and each offset from the symbol of the variable,
//   and it puts the variables in the order of their offsets.  The section
//   .ksyms has no bytes, because its variables live in the kernel.  The model
//   makes each one a global integer of four bytes, one after the other.  The
//   kernel checks this layout and gives it no other use.
//
// What the model refuses
//   The perf objects have no call of a function of their own, no .data and no
//   .bss.  The model refuses each of the three and each map attribute, section
//   and relocation that it does not know.  So a new form in an object is a
//   refusal with the name of its place, and never a part that a load leaves
//   out.
//
// Lifetime
//   A model borrows the bytes of the object.  The embedded objects of the
//   build have static storage (BpfObjects.h).

#include <crucible/perf/LoadOptions.h>

#include <fixy/Core.h>
#include <fixy/os/Bpf.h>
#include <fixy/os/Btf.h>
#include <fixy/os/BtfExt.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace crucible::perf::detail {

// The name of a map, a program or a section, or the event of a program.  The
// longest name of the perf objects has 40 characters.
using ModelName = ::fixy::FixedText<64>;

// The place of a map and of a program in the lists of a model, and the place
// of an instruction in its program.
struct MapPlaceTag final {};
struct ProgramPlaceTag final {};
struct InstructionPlaceTag final {};
using MapPlace = ::fixy::Id<MapPlaceTag, std::uint32_t>;
using ProgramPlace = ::fixy::Id<ProgramPlaceTag, std::uint32_t>;
using InstructionPlace = ::fixy::Id<InstructionPlaceTag, std::uint32_t>;

// The reason that an object has no model.
enum class ModelRefusal : std::uint8_t {
    no_storage = 1,
    not_an_object,
    record_past_the_bytes,
    name_too_long,
    no_types,
    bad_types,
    no_records,
    bad_records,
    no_license,
    no_symbols,
    variable_without_symbol,
    no_integer_type,
    kernel_function_not_supported,
    data_section_without_bytes,
    data_not_supported,
    map_without_definition,
    map_attribute_unknown,
    map_attribute_broken,
    map_type_unknown,
    map_flag_unknown,
    program_section_unknown,
    program_past_the_section,
    function_call_not_supported,
    relocation_unknown,
    relocation_past_the_programs,
    relocation_of_another_instruction,
    relocation_symbol_unknown,
    watched_process_broken,
};

// What the index of a refusal counts: nothing, the sections of the object, the
// symbols of its symbol table, or the bytes of the strings of its type records.
enum class ModelPlace : std::uint8_t {
    whole_object = 0,
    section,
    symbol,
    type_name,
};

// A refusal, and the place in the object where it stands.  name_model_place
// gives the name of the place.
struct ModelError final {
    ModelRefusal reason = ModelRefusal::not_an_object;
    ModelPlace place = ModelPlace::whole_object;
    std::uint16_t pad_after_place = 0;
    std::uint32_t index = 0;
};

// The definition of a map.  The sizes and the ids of a key and of a value come
// from the type records.  An id of zero is void: the records give only the
// size.  A definition holds its name and its numbers, so it borrows nothing of
// the records that it comes from.
struct MapDefinition {
    ModelName name{};
    ::fixy::bpf::UntypedMapType type = ::fixy::bpf::UntypedMapType::array;
    ::fixy::bpf::EntryCount entries{0};
    ::fixy::bpf::MapFlags flags = ::fixy::bpf::MapFlags::none;
    ::fixy::ByteCount key_bytes{0};
    ::fixy::ByteCount value_bytes{0};
    ::fixy::btf::TypeId key{0};
    ::fixy::btf::TypeId value{0};
};

// A map of an object: its definition, and the bytes of the one entry of a map
// of constants, which the loader writes before it freezes the map.  The bytes
// are empty for each other map.
struct ObjectMap final : MapDefinition {
    ::fixy::View<std::uint8_t const> constants{};
};

// A program of an object.  Its instructions start at the byte first of the
// section, whose name the records of the programs hold.
struct ObjectProgram final {
    ModelName name{};
    ::fixy::bpf::ProgramType type = ::fixy::bpf::ProgramType::syscall;
    ::fixy::bpf::ExpectedAttach attach = ::fixy::bpf::ExpectedAttach::none;
    // The side of the functions of a program of many functions.  It says nothing for
    // each other program.
    ::fixy::bpf::FunctionSide side = ::fixy::bpf::FunctionSide::entry;
    // The tracepoint of the program: "sched/sched_switch" for a program of the
    // type tracepoint, and "sched_switch" for one of the type tracing.  A program of
    // many functions has the name of the enum of its functions here
    // (find_traced_functions of crucible/perf/detail/BpfLoad.h), and each other
    // program an empty name.
    ModelName event{};
    ::fixy::View<std::uint8_t const> section{};
    std::uint32_t first = 0;
    ::fixy::View<std::uint8_t const> instructions{};
};

// The form of the programs for the system calls that program belongs to, or no value for a
// program of another event, which belongs to each form.
[[nodiscard]] constexpr ::fixy::Option<SystemCallForm> call_form_of(ObjectProgram const& program) noexcept {
    using ::fixy::bpf::ExpectedAttach;
    if (program.attach == ExpectedAttach::many_functions) return ::fixy::some(SystemCallForm::probed_functions);
    if (program.attach == ExpectedAttach::function_entries || program.attach == ExpectedAttach::function_exits)
        return ::fixy::some(SystemCallForm::traced_functions);
    bool const is_of_one_call =
        program.type == ::fixy::bpf::ProgramType::tracepoint && ::fixy::starts_with(program.event.view(), "syscalls/");
    return is_of_one_call ? ::fixy::some(SystemCallForm::tracepoints) : ::fixy::Option<SystemCallForm>{};
}

// True for a program that runs at one side of many functions.
[[nodiscard]] constexpr bool traces_many_functions(ObjectProgram const& program) noexcept {
    return call_form_of(program).match([](SystemCallForm form) noexcept { return form != SystemCallForm::tracepoints; },
                                       []() noexcept { return false; });
}

// What an instruction of a program names: a map, a byte of the one entry of a
// map of constants, or a variable of the running kernel, by its type in the
// type records of the object.
struct WholeMap final {
    MapPlace map{0};
};
struct MapByte final {
    MapPlace map{0};
    std::uint32_t offset = 0;
};
struct KernelVariable final {
    ::fixy::btf::TypeId variable{0};
};
using UseTarget = ::fixy::OneOf<WholeMap, MapByte, KernelVariable>;

// The load of a 64-bit immediate that names target.
struct ObjectUse final {
    ProgramPlace program{0};
    InstructionPlace instruction{0};
    UseTarget target{WholeMap{}};
};

// The model of one object.
struct ObjectModel final {
    ::fixy::btf::TypeRecords types;
    ::fixy::btf::ExtRecords records;
    ModelName license{};
    ::fixy::SegmentList<ObjectMap, ::fixy::WithHolder> maps{};
    ::fixy::SegmentList<ObjectProgram, ::fixy::WithHolder> programs{};
    ::fixy::SegmentList<ObjectUse, ::fixy::WithHolder> uses{};
    // The first byte of the constant target_tgid, a word of 4 bytes inside the
    // constants, or no value for an object that watches no process.
    ::fixy::Option<MapByte> watched_process{};
};

// The model of the object of bytes.  Complexity: linear in the bytes, and for
// each variable, map and relocation linear in the symbols.
[[nodiscard]] ::fixy::Result<ObjectModel, ModelError>
read_object_model(::foundation::effects::Alloc alloc, ::fixy::View<std::uint8_t const> bytes) noexcept;

// The name of the place of error in the object of bytes, for the report of the
// refusal.  The text is empty for a refusal of the whole object, and a name
// that is too long is cut at the room of the text.  Complexity: linear in the
// sections and in the characters of the name.
[[nodiscard]] ModelName name_model_place(::fixy::View<std::uint8_t const> bytes, ModelError error) noexcept;

}  // namespace crucible::perf::detail
