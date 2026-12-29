// The model of a BPF object (crucible/perf/detail/BpfModel.h) refuses each
// object with a part that it does not describe, with the reason and with the
// name of the place.
//
// Each case changes some bytes of a copy of an embedded object.  The objects
// are sched_switch, which holds one program, maps and one constant,
// lock_contention, which holds five maps, and steal_clock, which reads a
// variable of the kernel.  Two cases change an object that the model still
// accepts: the maps in another order than the one of the compiler, and a
// reference to a byte inside the constants.  The test makes no call of the
// kernel, so it needs no capability.

#include <crucible/perf/detail/BpfModel.h>
#include <crucible/perf/detail/BpfObjects.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Bpf.h>
#include <fixy/os/Btf.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/AbiRecords.h>
#include <foundation/os/Elf.h>

#include "bpf_object_reader.h"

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
namespace elf = ::foundation::os::elf;

using perf::ModelRefusal;
using Bytes = ::fixy::View<std::uint8_t const>;

// The section and the program of sched_switch.
constexpr ::fixy::TextView kCode = "tracepoint/sched/sched_switch";
constexpr ::fixy::TextView kRelocations = ".reltracepoint/sched/sched_switch";

// The places of the words of the ELF records and of the type records that the
// cases change.
constexpr std::size_t kSectionTypeAt = 4;
constexpr std::size_t kSectionFlagsAt = 8;
constexpr std::size_t kSymbolInfoAt = 4;
constexpr std::size_t kSymbolValueAt = 8;
constexpr std::size_t kSymbolSizeAt = 16;
constexpr std::size_t kRelocationTypeAt = 8;
constexpr std::size_t kRelocationSymbolAt = 12;
constexpr std::size_t kRegistersAt = 1;
constexpr std::size_t kImmediateAt = 4;
constexpr std::size_t kMemberTypeAt = 4;
constexpr std::size_t kArrayCountAt = 8;
constexpr std::size_t kEntrySizeAt = 8;

[[nodiscard]] auto allocation() noexcept { return ::foundation::effects::testing::test().alloc; }

// The text of the bytes of a name.
[[nodiscard]] perf::ModelName text_of(Bytes name) noexcept {
    perf::ModelName text{};
    for (std::uint8_t const byte : name)
        CRUCIBLE_TEST_ASSERT(kTest, text.append(::fixy::bit_cast<char>(byte)).is_ok());
    return text;
}

// A copy of an embedded object that a case changes.  Each function that gives
// a place gives the offset of a record in the object, and a record that the
// object does not hold ends the test.
class AlteredObject {
public:
    explicit AlteredObject(perf::ObjectBytes bytes) noexcept
        : bytes_{::fixy::mint_heap_array_copy<std::uint8_t>(allocation(), bytes)} {}

    [[nodiscard]] Bytes bytes() const noexcept { return bytes_.view(); }
    [[nodiscard]] elf::ElfImage image() const noexcept { return ::crucible::test::object_image(bytes_.view()); }

    AlteredObject& set_byte(std::size_t place, std::uint8_t byte) noexcept {
        bytes_.set(place, byte);
        return *this;
    }
    AlteredObject& set_word(std::size_t place, std::uint32_t word) noexcept {
        for (std::size_t index = 0; index < sizeof(word); ++index)
            bytes_.set(place + index, ::fixy::wrapping_narrow<std::uint8_t>(word >> (8 * index)));
        return *this;
    }

    // The section of name, and the place of its header.
    [[nodiscard]] elf::SectionHeader section(::fixy::TextView name) const noexcept {
        return ::crucible::test::section_at(image(), index_of(name));
    }
    [[nodiscard]] std::size_t header_of(::fixy::TextView name) const noexcept {
        return image().header().section_offset + std::size_t{index_of(name).raw()} * sizeof(elf::SectionHeader);
    }

    // The place of the first character of the name of the section of name.
    // The compiler keeps ".BTF" as the end of ".rel.BTF", so the place comes
    // from the header of the section.
    [[nodiscard]] std::size_t name_of(::fixy::TextView name) const noexcept {
        elf::SectionHeader const names =
            ::crucible::test::section_at(image(), elf::SectionIndex{image().header().section_names});
        return names.offset + section(name).name;
    }

    // The place of the symbol of name.
    [[nodiscard]] std::size_t symbol_of(::fixy::TextView name) const noexcept {
        elf::SectionHeader const table = section(".symtab");
        for (std::uint32_t place = 0; place < image().symbol_count(table); ++place) {
            elf::Symbol const symbol =
                image().symbol(table, elf::SymbolIndex{place}).expect("the symbol is inside its table");
            if (image().is_symbol_named(table, symbol, name)) {
                return table.offset + std::size_t{place} * sizeof(elf::Symbol);
            }
        }
        ::fixy::fatal("the object holds the symbol");
    }

    // The place of the first relocation of the section relocations whose
    // symbol is in the section target.
    [[nodiscard]] std::size_t relocation_to(::fixy::TextView relocations, ::fixy::TextView target) const noexcept {
        elf::SectionHeader const section_of_relocations = section(relocations);
        for (std::uint32_t place = 0; place < image().relocation_count(section_of_relocations); ++place) {
            elf::Relocation const relocation =
                image().relocation(section_of_relocations, place).expect("the relocation is inside its section");
            elf::Symbol const symbol =
                image().symbol(section(".symtab"), elf::symbol_of(relocation)).expect("the relocation names a symbol");
            if (std::uint32_t{symbol.section} == index_of(target).raw()) {
                return section_of_relocations.offset + std::size_t{place} * sizeof(elf::Relocation);
            }
        }
        ::fixy::fatal("the section holds a relocation to the target");
    }

    // The place of the instruction of the section code that the relocation at
    // relocation changes.
    [[nodiscard]] std::size_t instruction_of(::fixy::TextView code, std::size_t relocation) const noexcept {
        return section(code).offset
             + ::foundation::os::read_record<elf::Relocation>(bytes(), relocation)
                   .expect("the relocation is inside the object")
                   .offset;
    }

    // The type records of the object, and the place of the bytes at offset of
    // their type part.
    [[nodiscard]] btf::TypeRecords types() const noexcept {
        return btf::TypeRecords::read(allocation(), ::crucible::test::bytes_of(image(), section(".BTF")))
            .expect("the type records follow the format");
    }
    [[nodiscard]] std::size_t type_place(std::uint32_t offset) const noexcept {
        std::size_t const first = section(".BTF").offset;
        btf::Header const header =
            ::foundation::os::read_record<btf::Header>(bytes(), first).expect("the section holds its header");
        return first + header.header_bytes + header.type_offset + offset;
    }

    // The offset of the name text in the strings of the type records.  The
    // strings start with a zero, so a zero stands before each whole name.
    [[nodiscard]] std::uint32_t string_of(::fixy::TextView text) const noexcept {
        std::size_t const first = strings();
        std::size_t const end = section(".BTF").offset + section(".BTF").size;
        for (std::size_t place = first + 1; place + text.size() < end; ++place) {
            bool const is_start = *bytes().get(place - 1).expect("the place is inside the object") == 0;
            if (is_start && ::foundation::os::has_name_at(bytes(), place, text)) {
                return ::fixy::wrapping_narrow<std::uint32_t>(place - first);
            }
        }
        ::fixy::fatal("the strings of the type records hold the text");
    }

    // Puts X in the place of the last character of the name text of the type
    // records.
    AlteredObject& cross_out(::fixy::TextView text) noexcept {
        return set_byte(strings() + string_of(text) + text.size() - 1, 'X');
    }

private:
    [[nodiscard]] elf::SectionIndex index_of(::fixy::TextView name) const noexcept {
        return image().find_section(name).expect("the object has the section");
    }

    // The place of the strings of the type records.
    [[nodiscard]] std::size_t strings() const noexcept {
        std::size_t const first = section(".BTF").offset;
        btf::Header const header =
            ::foundation::os::read_record<btf::Header>(bytes(), first).expect("the section holds its header");
        return first + header.header_bytes + header.string_offset;
    }

    ::fixy::HeapArray<std::uint8_t> bytes_;
};

[[nodiscard]] AlteredObject sched_switch() noexcept { return AlteredObject{perf::sched_switch_bpf_object()}; }
[[nodiscard]] AlteredObject lock_contention() noexcept { return AlteredObject{perf::lock_contention_bpf_object()}; }
[[nodiscard]] AlteredObject steal_clock() noexcept { return AlteredObject{perf::steal_clock_bpf_object()}; }

// The model of object, which the model accepts.  It borrows the bytes of object.
[[nodiscard]] perf::ObjectModel accepted_model(AlteredObject const& object CRUCIBLE_LIFETIMEBOUND) noexcept {
    return perf::read_object_model(allocation(), object.bytes()).expect("the model accepts the object");
}
void accepted_model(AlteredObject const&&) = delete("the model of a temporary object borrows bytes that end first");

// The model of object must be a refusal with reason at place.
void expect_refusal(AlteredObject const& object, ModelRefusal reason, ::fixy::TextView place) noexcept {
    ::fixy::Result<perf::ObjectModel, perf::ModelError> read = perf::read_object_model(allocation(), object.bytes());
    if (read.is_ok()) {
        ::fixy::report(::fixy::Sink::Err, "  the model accepts the object, and the test expects {} at \"{}\"\n",
                       ::fixy::enumerator_name_text(reason).value_or("?"), place);
    }
    CRUCIBLE_TEST_ASSERT(kTest, read.is_err());
    perf::ModelError const error = read.err().expect("a refused read holds its refusal");
    perf::ModelName const found = perf::name_model_place(object.bytes(), error);
    bool const is_expected = error.reason == reason && found.view() == place;
    if (!is_expected) {
        ::fixy::report(::fixy::Sink::Err, "  the model gives {} at \"{}\", and the test expects {} at \"{}\"\n",
                       ::fixy::enumerator_name_text(error.reason).value_or("?"), found.view(),
                       ::fixy::enumerator_name_text(reason).value_or("?"), place);
    }
    CRUCIBLE_TEST_ASSERT(kTest, is_expected);
}

// A section that is missing, that breaks its format, or that no part of the
// model reads.
void test_refuses_sections() {
    AlteredObject const whole = sched_switch();
    expect_refusal(sched_switch().set_byte(0, 0), ModelRefusal::not_an_object, "");
    expect_refusal(sched_switch().set_word(whole.header_of(".symtab") + kSectionTypeAt, 1), ModelRefusal::no_symbols,
                   "");
    expect_refusal(sched_switch().set_byte(whole.name_of(".BTF"), 'X'), ModelRefusal::no_types, "");
    expect_refusal(sched_switch().set_byte(whole.name_of(".BTF.ext"), 'X'), ModelRefusal::no_records, "");
    expect_refusal(sched_switch().set_byte(whole.name_of("license"), 'X'), ModelRefusal::no_license, "");
    expect_refusal(sched_switch().set_byte(whole.section(".BTF").offset, 0), ModelRefusal::bad_types, "");
    expect_refusal(sched_switch().set_byte(whole.section(".BTF.ext").offset, 0), ModelRefusal::bad_records, "");
    expect_refusal(sched_switch().set_byte(whole.name_of(kCode), 'X'), ModelRefusal::program_section_unknown,
                   "Xracepoint/sched/sched_switch");

    // A section that the programs get in their memory, with no reader of it.
    std::uint32_t const allocated = std::to_underlying(elf::SectionFlag::allocate);
    expect_refusal(sched_switch().set_word(whole.header_of(".BTF") + kSectionFlagsAt, allocated),
                   ModelRefusal::data_not_supported, ".BTF");
    ::fixy::check::pass(kTest, "  test_refuses_sections: PASSED\n");
}

// A data section with no bytes, a variable with no symbol, and a function in
// the place of a variable of the kernel.
void test_refuses_variables() {
    expect_refusal(sched_switch().set_byte(sched_switch().name_of(".rodata"), 'X'),
                   ModelRefusal::data_section_without_bytes, ".rodata");
    expect_refusal(sched_switch().cross_out("target_tgid"), ModelRefusal::variable_without_symbol, "target_tgiX");

    // The constant of the watched process with 8 bytes, and one that ends past the
    // constants.
    AlteredObject const watching = sched_switch();
    btf::TypeRecords const watching_types = watching.types();
    btf::Type const constants =
        watching_types
            .type(watching_types.find(btf::Kind::data_section, ".rodata").expect("the object holds constants"))
            .expect("the search gives a type");
    expect_refusal(sched_switch().set_word(watching.type_place(constants.records) + kEntrySizeAt, 8),
                   ModelRefusal::watched_process_broken, "target_tgid");
    expect_refusal(sched_switch().set_word(watching.symbol_of("target_tgid") + kSymbolValueAt, 1),
                   ModelRefusal::watched_process_broken, "target_tgid");

    AlteredObject const whole = steal_clock();
    btf::TypeRecords const types = whole.types();
    btf::Type const section =
        types.type(types.find(btf::Kind::data_section, ".ksyms").expect("the object reads a variable of the kernel"))
            .expect("the search gives a type");
    for (std::uint32_t id = 1; id <= types.count(); ++id) {
        if (types.type(btf::TypeId{id}).expect("the id is at most the count").kind != btf::Kind::function) continue;
        expect_refusal(steal_clock().set_word(whole.type_place(section.records), id),
                       ModelRefusal::kernel_function_not_supported, ".ksyms");
        ::fixy::check::pass(kTest, "  test_refuses_variables: PASSED\n");
        return;
    }
    ::fixy::fatal("the object holds a function");
}

// The variables of a data section stand in the order of their offsets, also
// when the order of the compiler is another one.
void test_orders_the_variables() {
    AlteredObject object = lock_contention();
    std::size_t const first = object.symbol_of("wait_start") + kSymbolValueAt;
    std::size_t const last = object.symbol_of("lock_wait_count") + kSymbolValueAt;
    auto const value_at = [&object](std::size_t place) noexcept {
        return ::foundation::os::read_record<std::uint32_t>(object.bytes(), place).expect("the symbol has its value");
    };
    std::uint32_t const first_value = value_at(first);
    std::uint32_t const last_value = value_at(last);
    CRUCIBLE_TEST_ASSERT(kTest, first_value != last_value);
    object.set_word(first, last_value).set_word(last, first_value);

    perf::ObjectModel const model = accepted_model(object);
    btf::Type const section =
        model.types.type(model.types.find(btf::Kind::data_section, ".maps").expect("the object holds maps"))
            .expect("the search gives a type");
    CRUCIBLE_TEST_ASSERT(kTest, section.record_count == 5);
    std::uint32_t next = 0;
    std::size_t moved = 0;
    for (std::uint32_t place = 0; place < section.record_count; ++place) {
        btf::SectionEntry const entry = model.types.section_entry(section, place).expect("the section holds its maps");
        btf::Type const variable = model.types.type(btf::TypeId{entry.type}).expect("the entry has its type");
        CRUCIBLE_TEST_ASSERT(kTest, place == 0 || entry.offset > next);
        next = entry.offset;
        if (model.types.has_name(variable.name, "wait_start")) moved += entry.offset == last_value ? 1U : 0U;
        if (model.types.has_name(variable.name, "lock_wait_count")) moved += entry.offset == first_value ? 1U : 0U;
    }
    CRUCIBLE_TEST_ASSERT(kTest, moved == 2);
    ::fixy::check::pass(kTest, "  test_orders_the_variables: PASSED\n");
}

// A member of the first definition of an object that has the attribute name:
// the offset in the type part of its record, and its record.
struct FoundMember {
    std::uint32_t record = 0;
    btf::Member member{};
};

[[nodiscard]] FoundMember find_attribute(btf::TypeRecords const& types, ::fixy::TextView name) noexcept {
    for (std::uint32_t id = 1; id <= types.count(); ++id) {
        btf::Type const owner = types.type(btf::TypeId{id}).expect("the id is at most the count");
        if (owner.kind != btf::Kind::structure) continue;
        for (std::uint32_t place = 0; place < owner.record_count; ++place) {
            btf::Member const member = types.member(owner, place).expect("the struct holds its member");
            btf::Type const type = types.type(btf::TypeId{member.type}).expect("the member has its type");
            if (type.kind != btf::Kind::pointer || !types.has_name(member.name, name)) continue;
            return FoundMember{.record =
                                   owner.records + place * ::fixy::wrapping_narrow<std::uint32_t>(sizeof(btf::Member)),
                               .member = member};
        }
    }
    ::fixy::fatal("a definition holds the attribute");
}

// A definition with an attribute, a number or a type that the door does not
// know, and one whose parts disagree.
void test_refuses_maps() {
    expect_refusal(sched_switch().cross_out("max_entries"), ModelRefusal::map_attribute_unknown, "max_entrieX");

    // The number of an attribute is the count of an array.
    AlteredObject const whole = sched_switch();
    btf::TypeRecords const types = whole.types();
    auto const place_of_number = [&whole, &types](::fixy::TextView name) noexcept {
        btf::Type const pointer =
            types.type(btf::TypeId{find_attribute(types, name).member.type}).expect("the member has its type");
        btf::Type const array =
            types.type(btf::TypeId{pointer.size_or_type}).expect("the pointer names the type of the array");
        return whole.type_place(array.records) + kArrayCountAt;
    };
    expect_refusal(sched_switch().set_word(place_of_number("type"), 99), ModelRefusal::map_type_unknown, "type");
    expect_refusal(sched_switch().set_word(place_of_number("map_flags"), std::uint32_t{1} << 30U),
                   ModelRefusal::map_flag_unknown, "map_flags");

    btf::TypeId const integer = types.find(btf::Kind::integer, "int").expect("the types hold int");
    std::size_t const type_member = whole.type_place(find_attribute(types, "type").record);
    expect_refusal(sched_switch().set_word(type_member + kMemberTypeAt, integer.raw()),
                   ModelRefusal::map_attribute_broken, "type");

    // The type of a key that the records do not have: the one after the last, and
    // the largest number, which no Option of an id can hold.
    btf::Type const key_pointer =
        types.type(btf::TypeId{find_attribute(types, "key").member.type}).expect("the member has its type");
    std::size_t const pointed_at = whole.type_place(key_pointer.records) - sizeof(std::uint32_t);
    for (std::uint32_t const missing :
         ::fixy::FixedArray<std::uint32_t, 2>{types.count() + 1, ::fixy::max_of<std::uint32_t>}) {
        expect_refusal(sched_switch().set_word(pointed_at, missing), ModelRefusal::map_attribute_broken, "key");
    }

    // A map whose type is no struct.  The type of a variable is the word before
    // its linkage.
    AlteredObject const maps = lock_contention();
    btf::TypeRecords const map_types = maps.types();
    btf::Type const variable =
        map_types.type(map_types.find(btf::Kind::variable, "contention").expect("the object holds the map contention"))
            .expect("the search gives a type");
    btf::TypeId const other_integer = map_types.find(btf::Kind::integer, "int").expect("the types hold int");
    expect_refusal(lock_contention().set_word(maps.type_place(variable.records) - 4, other_integer.raw()),
                   ModelRefusal::map_without_definition, "contention");

    // The count of the entries takes the name key_size, and the type of the key
    // after it has another size.
    expect_refusal(lock_contention().set_word(maps.type_place(find_attribute(map_types, "max_entries").record),
                                              maps.string_of("key_size")),
                   ModelRefusal::map_attribute_broken, "key");
    ::fixy::check::pass(kTest, "  test_refuses_maps: PASSED\n");
}

// A function that is no program, and a program that is no run of whole
// instructions inside its section.
void test_refuses_programs() {
    AlteredObject const whole = sched_switch();
    perf::ObjectModel const model = accepted_model(whole);
    perf::ModelName const program = (*model.programs.get(0).expect("the model holds its program")).name;
    std::size_t const symbol = whole.symbol_of(program.view());
    std::size_t const code = whole.section(kCode).offset;

    // A call with the source register 1 calls a function of the object, and a
    // local function is one that a program calls.
    expect_refusal(sched_switch().set_byte(code, 0x85).set_byte(code + kRegistersAt, 0x10),
                   ModelRefusal::function_call_not_supported, program.view());
    expect_refusal(sched_switch().set_byte(symbol + kSymbolInfoAt, std::to_underlying(elf::SymbolKind::function)),
                   ModelRefusal::function_call_not_supported, program.view());

    expect_refusal(sched_switch().set_word(symbol + kSymbolSizeAt, 12), ModelRefusal::program_past_the_section,
                   program.view());
    expect_refusal(sched_switch().set_word(symbol + kSymbolSizeAt, 0), ModelRefusal::program_past_the_section,
                   program.view());
    expect_refusal(sched_switch().set_word(symbol + kSymbolValueAt, 8), ModelRefusal::program_past_the_section,
                   program.view());
    ::fixy::check::pass(kTest, "  test_refuses_programs: PASSED\n");
}

// A relocation of another form, at another instruction or to another symbol.
void test_refuses_relocations() {
    AlteredObject const whole = sched_switch();
    std::size_t const to_map = whole.relocation_to(kRelocations, ".maps");
    std::size_t const to_constant = whole.relocation_to(kRelocations, ".rodata");
    std::size_t const load = whole.instruction_of(kCode, to_map);
    auto const code_bytes = ::fixy::wrapping_narrow<std::uint32_t>(whole.section(kCode).size);

    expect_refusal(sched_switch().set_word(whole.header_of(kRelocations) + kSectionTypeAt,
                                           std::to_underlying(elf::SectionType::relocations_with_addends)),
                   ModelRefusal::relocation_unknown, kRelocations);
    expect_refusal(sched_switch().set_word(to_map + kRelocationTypeAt, 10), ModelRefusal::relocation_unknown,
                   kRelocations);
    expect_refusal(sched_switch().set_word(to_map, code_bytes), ModelRefusal::relocation_past_the_programs,
                   kRelocations);

    ModelRefusal const another = ModelRefusal::relocation_of_another_instruction;
    expect_refusal(sched_switch().set_byte(load, 0xb7), another, kRelocations);
    expect_refusal(sched_switch().set_byte(load + kRegistersAt, 0x10), another, kRelocations);
    // A load at the last instruction has no second half in the program.
    std::size_t const last = whole.section(kCode).offset + code_bytes - sizeof(bpf::Instruction);
    expect_refusal(sched_switch()
                       .set_word(to_map, code_bytes - ::fixy::wrapping_narrow<std::uint32_t>(sizeof(bpf::Instruction)))
                       .set_byte(last, 0x18)
                       .set_byte(last + kRegistersAt, 0),
                   another, kRelocations);

    // The symbol 0 has no name and no definition.
    ModelRefusal const unknown = ModelRefusal::relocation_symbol_unknown;
    expect_refusal(sched_switch().set_word(to_map + kRelocationSymbolAt, 0), unknown, "");
    expect_refusal(steal_clock().cross_out("steal_time"), unknown, "steal_time");

    // A byte inside a map has no meaning, and a byte past the constants has no
    // value.
    elf::SectionHeader const table = whole.section(".symtab");
    auto const target_name = [&whole, &table](std::size_t relocation) noexcept {
        elf::Relocation const found = ::foundation::os::read_record<elf::Relocation>(whole.bytes(), relocation)
                                          .expect("the relocation is inside the object");
        elf::Symbol const symbol =
            whole.image().symbol(table, elf::symbol_of(found)).expect("the relocation names a symbol");
        return text_of(whole.image().symbol_name(table, symbol).expect("the symbol has its name"));
    };
    perf::ModelName const map_name = target_name(to_map);
    expect_refusal(sched_switch().set_word(load + kImmediateAt, 8), unknown, map_name.view());
    perf::ModelName const constant_name = target_name(to_constant);
    std::size_t const constant = whole.instruction_of(kCode, to_constant);
    expect_refusal(sched_switch().set_word(constant + kImmediateAt, 4), unknown, constant_name.view());

    // The object has one constant of four bytes, and its third byte is a place
    // inside it.
    AlteredObject at_two = sched_switch();
    at_two.set_word(constant + kImmediateAt, 2);
    perf::ObjectModel const model = accepted_model(at_two);
    std::size_t bytes_at_two = 0;
    for (perf::ObjectUse const& use : model.uses) {
        bytes_at_two += use.target.match([](perf::WholeMap const&) noexcept { return 0U; },
                                         [](perf::MapByte const& byte) noexcept { return byte.offset == 2 ? 1U : 0U; },
                                         [](perf::KernelVariable const&) noexcept { return 0U; });
    }
    CRUCIBLE_TEST_ASSERT(kTest, bytes_at_two == 1);
    ::fixy::check::pass(kTest, "  test_refuses_relocations: PASSED\n");
}

}  // namespace

int main() {
    test_refuses_sections();
    test_refuses_variables();
    test_orders_the_variables();
    test_refuses_maps();
    test_refuses_programs();
    test_refuses_relocations();
    ::fixy::check::pass(kTest, "test_bpf_model_refusals: all PASSED\n");
    return 0;
}
