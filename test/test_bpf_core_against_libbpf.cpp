// The instructions that the CO-RE resolver patches are the instructions that
// libbpf gives for the same object and the same type records.
//
// test_bpf_core_offsets.cpp shows that each relocation of the 7 perf objects
// resolves and that each patch takes, and it has no second source for the
// offsets.  libbpf is that source.  bpf_object__prepare relocates each
// program and loads none, and bpf_program__insns gives the result.  For each
// CO-RE relocation of an object, the test resolves the offset and patches the
// instruction with fixy/os/BtfCore.h, and it compares the whole instruction
// with the one of libbpf at the same place of the same program.  A load of a
// 64-bit immediate compares its second half too.
//
// The kernel that wrote the types of the objects is often close to the
// running one.  Then most offsets do not move, and an agreement proves
// little.  So the compare runs against more than the records of the running
// kernel:
//   - two copies of them that move each member of each struct
//   - a copy that also changes the size of each integer member
//   - a copy that also changes the size of each integer element of an array
//   - the fixed records of bpf_core_known_records.h, whose answers stay as
//     known answers of the resolver (test_bpf_core_known_answers.cpp)
// libbpf reads them from a file through btf_custom_path.  The test makes sure
// that libbpf uses the file: its instruction must differ from the one for the
// running kernel.
//
// The sizes
//   For a field of another size, the two agree on each load and store.  Both
//   adapt an unsigned integer.  For a signed one the resolver refuses the
//   patch, and libbpf writes a call that the verifier refuses.  They differ on
//   a load of a 64-bit immediate, on purpose: libbpf patches the offset and
//   does not compare the sizes, and the resolver refuses the patch
//   (fixy/os/BtfCore.h).  The test makes sure that the instruction of libbpf
//   there is the one that the resolver gives when it ignores the size, and
//   that no other relocation differs.
//
// The place of a relocation is its offset in the section less the start of
// the function that holds it.  libbpf appends subprograms after a program, so
// the places of the program stay.  Each relocation must be in a program that
// libbpf gives, so the count of the compares is the count of the relocations.
//
// Whole programs
//   The last part compares each program that the loader of
//   crucible/perf/detail/BpfLoad.h prepares with the one that libbpf prepares,
//   instruction for instruction, for the running kernel and for each of the 35
//   objects.  A load that names a map holds the index of the map in the loader
//   and the number of its descriptor in libbpf, so the test compares the maps
//   by their names.
//
// The prepare of an object creates its maps, so the test needs the rights of a
// load, has the label bpf, and ends with the exit code of a skip without them
// (skipped_test.h).

#include <crucible/perf/detail/BpfLoad.h>
#include <crucible/perf/detail/BpfModel.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Bpf.h>
#include <fixy/os/Btf.h>
#include <fixy/os/BtfCore.h>
#include <fixy/os/BtfExt.h>
#include <fixy/os/Fs.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/AbiRecords.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PathText.h>

#include "bpf_core_known_records.h"
#include "bpf_core_objects.h"
#include "bpf_embedded_objects.h"
#include "bpf_object_model.h"
#include "bpf_object_reader.h"
#include "libbpf_oracle.h"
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

namespace btf = ::fixy::btf;
namespace bpf = ::fixy::bpf;
namespace elf = ::foundation::os::elf;

using ::crucible::test::CoreObject;
using ::crucible::test::is_same_instruction;
using ::crucible::test::PlacedRelocation;
using Instructions = ::fixy::View<bpf::Instruction const>;

// The counts of the relocations of one object or of a set of them.  Each
// relocation is in one of the counts compared, refused_by_both and
// refused_by_the_resolver.
struct Compared {
    std::size_t relocations = 0;
    // The two instructions are the same, and adapted of them have another
    // size than the one of the object.
    std::size_t compared = 0;
    std::size_t adapted = 0;
    // The resolver refuses the size, and libbpf gives an instruction that the
    // verifier refuses.
    std::size_t refused_by_both = 0;
    // The resolver refuses the size, and libbpf patches the offset of an
    // immediate.
    std::size_t refused_by_the_resolver = 0;
    // The offset differs from the one of the object.
    std::size_t moved = 0;
};

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[libbpf-prepared-programs]: libbpf is the oracle of the relocated instructions, and it gives its object, its programs and their instructions as raw pointers of C.  The region goes when libbpf leaves the tree")

namespace {

static_assert(sizeof(bpf::Instruction) == sizeof(bpf_insn), "the instruction of the door is the instruction of libbpf");

// An object that libbpf opened and prepared.  records is the path of the type
// records that take the place of the ones of the kernel for the CO-RE
// relocations, or no value for the ones of the running kernel.  The programs
// and their instructions live as long as the object.
class PreparedObject {
public:
    PreparedObject(perf::ObjectBytes bytes, ::fixy::Option<::fixy::CText> records) noexcept {
        bpf_object_open_opts options{};
        options.sz = sizeof(options);
        if (records.is_some()) {
            options.btf_custom_path =
                ::foundation::core::foreign_c_str(std::move(records).expect("the path of the records"));
        }
        object_ = ::crucible::test::open_with_libbpf(bytes, &options);
        error_ = ::crucible::test::libbpf_error_of(object_);
        if (error_ == 0) error_ = -bpf_object__prepare(object_);
    }
    ~PreparedObject() {
        if (object_ != nullptr && libbpf_get_error(object_) == 0) bpf_object__close(object_);
    }
    PreparedObject(PreparedObject const&) = delete("one owner closes the object of libbpf");
    PreparedObject& operator=(PreparedObject const&) = delete("one owner closes the object of libbpf");

    // The error number of the open or of the prepare, or 0.
    [[nodiscard]] int error() const noexcept { return error_; }

    // Calls visit(section, name, instructions) for each program.
    template <class Visit>
    void for_each_program(Visit visit) const noexcept {
        bpf_program* program = nullptr;
        bpf_object__for_each_program(program, object_) {
            auto const* const first = __builtin_bit_cast(bpf::Instruction const*, bpf_program__insns(program));
            visit(::crucible::test::libbpf_name(bpf_program__section_name(program)),
                  ::crucible::test::libbpf_name(bpf_program__name(program)),
                  ::fixy::mint_foreign_view(first, ::fixy::ElementCount{bpf_program__insn_cnt(program)}));
        }
    }

    // The number of the descriptor of the map of name, as an instruction holds
    // it, or no value for a name of no map.  libbpf names the constants after
    // the object, so .rodata is the end of their name.
    [[nodiscard]] ::fixy::Option<std::uint32_t> descriptor_of(::fixy::TextView name) const noexcept {
        bpf_map* map = nullptr;
        bpf_object__for_each_map(map, object_) {
            ::fixy::TextView const found = ::crucible::test::libbpf_name(bpf_map__name(map));
            bool const is_found = found == name || (name == ".rodata" && ::fixy::ends_with(found, name));
            if (is_found) return ::fixy::narrow<std::uint32_t>(bpf_map__fd(map));
        }
        return ::fixy::none;
    }

private:
    bpf_object* object_ = nullptr;
    int error_ = 0;
};

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// The instruction at place of instructions.  A place past the end ends the
// test.
[[nodiscard]] bpf::Instruction instruction_of(Instructions instructions, std::uint64_t place) noexcept {
    return *instructions.get(place).expect("the program of libbpf holds the place of the relocation");
}

// The function symbol of the section of index with the name name.  The first
// symbol table of an object is its only one.
[[nodiscard]] elf::Symbol function_named(elf::ElfImage const& image, elf::SectionIndex index,
                                         ::fixy::TextView name) noexcept {
    for (std::uint32_t table = 0; table < image.section_count(); ++table) {
        elf::SectionHeader const symbols = ::crucible::test::section_at(image, elf::SectionIndex{table});
        for (std::uint32_t place = 0; place < image.symbol_count(symbols); ++place) {
            elf::Symbol const symbol =
                image.symbol(symbols, elf::SymbolIndex{place}).expect("the symbol is inside its table");
            bool const is_found = elf::has_kind(symbol, elf::SymbolKind::function)
                               && std::uint32_t{symbol.section} == index.raw()
                               && image.is_symbol_named(symbols, symbol, name);
            if (is_found) return symbol;
        }
    }
    ::fixy::fatal("each program of libbpf is a function of its section");
}

// The bytes of a run of instructions that one relocation of the program
// patches, compared with the ones of libbpf.
[[nodiscard]] bool is_same_patch(bpf::InstructionPair const& ours, Instructions theirs, std::uint64_t place) noexcept {
    if (!is_same_instruction(ours.first, instruction_of(theirs, place))) return false;
    return ours.first.opcode != ::crucible::test::kImmediate64
        || is_same_instruction(ours.second, instruction_of(theirs, place + 1));
}

// True for the call of no function that libbpf writes in place of an
// instruction that it cannot relocate (bpf_core_poison_insn).
[[nodiscard]] bool is_poisoned(bpf::Instruction instruction) noexcept {
    return is_same_instruction(instruction,
                               bpf::Instruction{.opcode = 0x85, .registers = 0, .offset = 0, .immediate = 195896080});
}

// The records that both sides relocate against: the ones of the running
// kernel, or the ones of the file at path.
struct Target {
    btf::TargetRecords const& records;
    ::fixy::Option<::fixy::CText> path{};
};

// The place of a relocation in a program of an object, for a report.
struct Site {
    ::fixy::TextView object{};
    ::fixy::TextView program{};
    std::uint64_t place = 0;
};

// Compares one relocation of an object with the instructions theirs of the
// program that holds it, and counts it.
void compare_relocation(Site const& site, btf::TypeRecords const& local, PlacedRelocation const& placed,
                        Instructions theirs, btf::TargetRecords const& kernel, Target const& target,
                        Compared& counted) noexcept {
    bpf::InstructionPair const original = placed.instructions;
    btf::FieldOffset const field = btf::resolve_field_offset(local, placed.relocation, target.records)
                                       .expect("each relocation of an object resolves");
    if (target.path.is_some()) {
        btf::FieldOffset const running = btf::resolve_field_offset(local, placed.relocation, kernel)
                                             .expect("test_bpf_core_offsets resolves each relocation");
        bpf::InstructionPair const for_the_kernel =
            btf::patch_field_offset(original, running).expect("test_bpf_core_offsets patches each relocation");
        CRUCIBLE_TEST_ASSERT(kTest, !is_same_patch(for_the_kernel, theirs, site.place));
    }
    // An offset that moves shows that the compare reads relocated
    // instructions: libbpf then gives no instruction of the object.
    if (field.target != field.local) {
        CRUCIBLE_TEST_ASSERT(kTest, !is_same_patch(original, theirs, site.place));
        ++counted.moved;
    }
    btf::patch_field_offset(original, field)
        .match(
            [&](bpf::InstructionPair ours) noexcept {
                if (!is_same_patch(ours, theirs, site.place)) {
                    bpf::Instruction const other = instruction_of(theirs, site.place);
                    ::fixy::report(::fixy::Sink::Err,
                                   "  {}: {} at {}: the resolver gives the opcode {}, the offset {} and the immediate "
                                   "{}, and libbpf {}, {} and {}\n",
                                   site.object, site.program, site.place, ours.first.opcode, ours.first.offset,
                                   ours.first.immediate, other.opcode, other.offset, other.immediate);
                    ::fixy::fatal("the resolver gives the instruction that libbpf gives");
                }
                ++counted.compared;
                if (ours.first.opcode != original.first.opcode) ++counted.adapted;
            },
            [&](btf::CoreRefusal refusal) noexcept {
                CRUCIBLE_TEST_ASSERT(kTest, refusal == btf::CoreRefusal::field_size_differs);
                if (is_poisoned(instruction_of(theirs, site.place))) {
                    ++counted.refused_by_both;
                    return;
                }
                CRUCIBLE_TEST_ASSERT(kTest, original.first.opcode == ::crucible::test::kImmediate64);
                btf::FieldOffset offset_alone = field;
                offset_alone.fit = btf::FieldFit::same;
                bpf::InstructionPair const without_the_size =
                    btf::patch_field_offset(original, offset_alone).expect("the immediate takes the offset");
                CRUCIBLE_TEST_ASSERT(kTest, is_same_patch(without_the_size, theirs, site.place));
                ++counted.refused_by_the_resolver;
            });
}

// Compares each CO-RE relocation of the object of name with libbpf, both
// against target.  kernel holds the records of the running kernel.
void compare_object(::fixy::TextView name, perf::ObjectBytes bytes, btf::TargetRecords const& kernel,
                    Target const& target, Compared& total) noexcept {
    CoreObject const object = ::crucible::test::read_core_object(bytes);
    PreparedObject const prepared{bytes, target.path};
    if (prepared.error() != 0) {
        ::fixy::report(::fixy::Sink::Err, "  {}: libbpf did not prepare the object (error {})\n", name,
                       prepared.error());
        ::fixy::fatal("libbpf prepares each object for a process with the rights of a load");
    }
    Compared counted{};
    ::crucible::test::for_each_relocation(object, [&](PlacedRelocation) noexcept { ++counted.relocations; });
    prepared.for_each_program([&](::fixy::TextView section_name, ::fixy::TextView program_name,
                                  Instructions theirs) noexcept {
        elf::SectionIndex const section =
            object.image.find_section(section_name).expect("libbpf gives a section of the object");
        elf::Symbol const function = function_named(object.image, section, program_name);
        ::crucible::test::for_each_relocation(object, [&](PlacedRelocation placed) noexcept {
            std::uint64_t const offset = placed.relocation.instruction_offset;
            bool const is_in_the_program =
                placed.section == section && offset >= function.value && offset < function.value + function.size;
            if (!is_in_the_program) return;
            Site const site{
                .object = name, .program = program_name, .place = (offset - function.value) / sizeof(bpf::Instruction)};
            compare_relocation(site, object.local, placed, theirs, kernel, target, counted);
        });
    });
    std::size_t const answered = counted.compared + counted.refused_by_both + counted.refused_by_the_resolver;
    CRUCIBLE_TEST_ASSERT(kTest, counted.relocations != 0 && answered == counted.relocations);
    total.relocations += counted.relocations;
    total.compared += counted.compared;
    total.adapted += counted.adapted;
    total.refused_by_both += counted.refused_by_both;
    total.refused_by_the_resolver += counted.refused_by_the_resolver;
    total.moved += counted.moved;
}

// Prints the counts of the compare against the records that name describes.
void report_compared(::fixy::TextView name, Compared const& total) noexcept {
    ::fixy::check::pass(kTest,
                        "  {}: {} relocations, {} moved, {} the same of which {} adapted, {} refused by both, {} "
                        "refused by the resolver alone\n",
                        name, total.relocations, total.moved, total.compared, total.adapted, total.refused_by_both,
                        total.refused_by_the_resolver);
}

// Compares each perf object against target, which name describes.
[[nodiscard]] Compared compare_each_object(::fixy::TextView name, btf::TargetRecords const& kernel,
                                           Target const& target) noexcept {
    Compared total{};
    ::crucible::test::for_each_core_object([&](::fixy::TextView object, perf::ObjectBytes bytes) noexcept {
        compare_object(object, bytes, kernel, target, total);
    });
    report_compared(name, total);
    return total;
}

// Calls visit(target) for the records of bytes, which a file of a temporary
// directory holds for libbpf during the call.
template <class Visit>
void with_records(::fixy::View<std::uint8_t const> bytes, Visit visit) noexcept {
    btf::TypeRecords read = btf::TypeRecords::read(kTest.cap().alloc, bytes).expect("the records follow the format");
    btf::TargetRecords const records =
        btf::TargetRecords::order(kTest.cap().alloc, std::move(read)).expect("the names are the ones of a kernel");
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(kTest, ::fixy::fs::RootPlan{});
    ::fixy::fs::TemporaryDirectory const directory = ::fixy::fs::mint_temporary_directory(kTest, roots.ref())
                                                         .expect("the test makes a temporary directory")
                                                         .consume();
    using WriteTruncate = ::fixy::atom::fs::mode<::fixy::fs::open_mode::WriteTruncate>;
    {
        ::fixy::fs::FileOf<WriteTruncate> const file =
            ::fixy::fs::mint_file_at<WriteTruncate>(kTest, directory.ref(), "records.btf")
                .expect("the test makes the file of the records")
                .consume();
        CRUCIBLE_TEST_ASSERT(kTest,
                             ::fixy::fs::write_full(kTest, file.ref(), ::foundation::core::byte_view(bytes)).is_ok());
    }
    ::foundation::os::PathText<512> path{};
    CRUCIBLE_TEST_ASSERT(kTest, path.append(directory.path().view()).is_ok()
                                    && path.append(::fixy::TextView{"/records.btf"}).is_ok());
    visit(Target{.records = records, .path = ::fixy::some(path.c_text())});
}

// A layout of a copy of the kernel records.  Each one gives the members of a
// struct distinct offsets, so a wrong member never has the offset of the
// right one.
enum class RecordLayout : std::uint8_t {
    // Each member moves by 8 bytes more than the member before it.
    stretched,
    // The members stand in the reverse order, 8 bytes apart, past the end of
    // the struct, so no member keeps its offset.
    reversed,
    // The offsets of stretched, and each integer member has another size.
    resized_members,
    // The offsets of stretched, and the integers of each array have another
    // size.
    resized_elements,
};

// The place of an integer of size bytes in IntegerIds, or no value for a size
// of no load.
using SizeSlot = ::fixy::Index<4>;

[[nodiscard]] ::fixy::Option<SizeSlot> size_slot(std::uint32_t size) noexcept {
    switch (size) {
        case 1:
            return SizeSlot::check(0);
        case 2:
            return SizeSlot::check(1);
        case 4:
            return SizeSlot::check(2);
        case 8:
            return SizeSlot::check(3);
        default:
            return ::fixy::none;
    }
}

// The size, as its place, that takes the place of the size at slot: 4 bytes
// for 8, 8 for 4, 4 for 2 and 2 for 1.
[[nodiscard]] SizeSlot resized_slot(SizeSlot slot) noexcept {
    return SizeSlot::check(slot.raw() == 3 ? 2 : slot.raw() + 1).expect("the last size becomes a smaller one");
}

// The id of one integer type of the kernel for each size, with the signed
// encoding and with no encoding, or 0 for a size that the kernel lacks.
struct IntegerIds {
    ::fixy::FixedArray<std::uint32_t, 4> with_sign{};
    ::fixy::FixedArray<std::uint32_t, 4> with_no_sign{};
};

// The encoding of the integer type of kernel: 1 for signed, 0 for none, and
// another value for a character and a truth value.
[[nodiscard]] std::uint32_t encoding_of(btf::TypeRecords const& kernel, btf::Type const& type) noexcept {
    return (kernel.integer_encoding(type).expect("an integer has its encoding") >> 24U) & 0xFU;
}

// The integer types of kernel.  Complexity: linear in the types.
[[nodiscard]] IntegerIds integers_of(btf::TypeRecords const& kernel) noexcept {
    IntegerIds ids{};
    for (std::uint32_t id = 1; id <= kernel.count(); ++id) {
        btf::Type const type = kernel.type(btf::TypeId{id}).expect("each id up to the count is a type");
        if (type.kind != btf::Kind::integer) continue;
        std::uint32_t const encoding = encoding_of(kernel, type);
        ::fixy::Option<SizeSlot> found = size_slot(type.size_or_type);
        if (encoding > 1 || found.is_none()) continue;
        SizeSlot const slot = std::move(found).expect("the size has its place");
        (encoding == 1 ? ids.with_sign : ids.with_no_sign).set(slot, id);
    }
    return ids;
}

// The id of an integer type with the encoding of the type of id and another
// size, or no value for a type that is no integer.
[[nodiscard]] ::fixy::Option<std::uint32_t> resized_integer(btf::TypeRecords const& kernel, IntegerIds const& ids,
                                                            std::uint32_t id) noexcept {
    CRUCIBLE_LET_ELSE(bare, kernel.skip_qualifiers(btf::TypeId{id}), ::fixy::none);
    CRUCIBLE_LET_ELSE(type, kernel.type(bare), ::fixy::none);
    if (type.kind != btf::Kind::integer) return ::fixy::none;
    CRUCIBLE_LET_ELSE(slot, size_slot(type.size_or_type), ::fixy::none);
    std::uint32_t const encoding = encoding_of(kernel, type);
    if (encoding > 1) return ::fixy::none;
    std::uint32_t const resized = (encoding == 1 ? ids.with_sign : ids.with_no_sign).at(resized_slot(slot));
    CRUCIBLE_TEST_ASSERT(kTest, resized != 0);
    return ::fixy::some(resized);
}

// The offset in bits of the member of index of owner in layout, for a member
// at the offset bits.
[[nodiscard]] std::uint32_t moved_bits(RecordLayout layout, btf::Type const& owner, std::uint32_t bits,
                                       std::uint32_t index) noexcept {
    constexpr std::uint32_t kStep = 64;
    if (layout == RecordLayout::reversed) return owner.size_or_type * 8 + kStep * (owner.record_count - index);
    return bits + kStep * (index + 1);
}

// Writes the four bytes of word at offset of bytes, low byte first.
void write_word(::fixy::HeapArray<std::uint8_t>& bytes, std::size_t offset, std::uint32_t word) noexcept {
    for (std::size_t byte = 0; byte < sizeof(word); ++byte) {
        bytes.set(offset + byte, ::fixy::wrapping_narrow<std::uint8_t>(word >> (8 * byte)));
    }
}

// The bytes of a copy of kernel in layout.  The size of a bit field, in the
// high 8 bits of the offset word of a struct with the kind flag, stays.
[[nodiscard]] ::fixy::HeapArray<std::uint8_t> copied_records(btf::TypeRecords const& kernel,
                                                             RecordLayout layout) noexcept {
    ::fixy::HeapArray<std::uint8_t> bytes =
        ::fixy::mint_heap_array_copy<std::uint8_t>(kTest.cap().alloc, kernel.bytes());
    btf::Header const header =
        ::foundation::os::read_record<btf::Header>(kernel.bytes(), 0).expect("the reader checked the header");
    std::size_t const types = std::size_t{header.header_bytes} + header.type_offset;
    IntegerIds const integers = integers_of(kernel);
    for (std::uint32_t id = 1; id <= kernel.count(); ++id) {
        btf::Type const type = kernel.type(btf::TypeId{id}).expect("each id up to the count is a type");
        std::size_t const first = types + type.records;
        if (type.kind == btf::Kind::array && layout == RecordLayout::resized_elements) {
            // The first word of the record of an array is the type of its
            // elements.
            btf::ArrayRecord const array = kernel.array(type).expect("an array holds its record");
            write_word(bytes, first, resized_integer(kernel, integers, array.element).value_or(array.element));
        }
        if (type.kind != btf::Kind::structure) continue;
        for (std::uint32_t index = 0; index < type.record_count; ++index) {
            btf::Member const member = kernel.member(type, index).expect("a struct holds its members");
            std::uint32_t const bits = moved_bits(layout, type, btf::bit_offset_of(type, member), index);
            if (type.has_kind_flag && bits > 0xFFFFFFU) {
                ::fixy::fatal("an offset of a struct with the kind flag fits its 24 bits");
            }
            // A member is the word of its name, of its type and of its
            // offset.
            std::uint32_t const bit_field = btf::bit_field_size_of(type, member);
            std::size_t const at = first + index * sizeof(btf::Member);
            if (layout == RecordLayout::resized_members && bit_field == 0) {
                write_word(bytes, at + sizeof(std::uint32_t),
                           resized_integer(kernel, integers, member.type).value_or(member.type));
            }
            write_word(bytes, at + 2 * sizeof(std::uint32_t), (bit_field << 24U) | bits);
        }
    }
    return bytes;
}

// Calls visit(target) for a copy of kernel in layout.
template <class Visit>
void with_copy(btf::TargetRecords const& kernel, RecordLayout layout, Visit visit) noexcept {
    ::fixy::HeapArray<std::uint8_t> const bytes = copied_records(kernel.peek(), layout);
    with_records(bytes.view(), visit);
}

// True when each relocation of total gives the same instruction on both
// sides.
[[nodiscard]] bool is_the_same_for_each(Compared const& total) noexcept { return total.compared == total.relocations; }

// The running kernel, and the two copies that move each member.
void test_agrees_on_the_offsets(btf::TargetRecords const& kernel) {
    Compared const running = compare_each_object("the running kernel", kernel, Target{.records = kernel});
    CRUCIBLE_TEST_ASSERT(kTest, is_the_same_for_each(running) && running.adapted == 0);
    with_copy(kernel, RecordLayout::stretched, [&](Target const& target) noexcept {
        Compared const total = compare_each_object("stretched structs", kernel, target);
        CRUCIBLE_TEST_ASSERT(kTest, is_the_same_for_each(total) && total.moved == total.relocations);
        CRUCIBLE_TEST_ASSERT(kTest, total.adapted == 0);
    });
    with_copy(kernel, RecordLayout::reversed, [&](Target const& target) noexcept {
        Compared const total = compare_each_object("reversed structs", kernel, target);
        CRUCIBLE_TEST_ASSERT(kTest, is_the_same_for_each(total) && total.moved == total.relocations);
        CRUCIBLE_TEST_ASSERT(kTest, total.adapted == 0);
    });
}

// The copy with members of another size holds each case: a load that both
// adapt, a load that both refuse, and an immediate that only the resolver
// refuses.
void test_agrees_on_the_sizes_of_members(btf::TargetRecords const& kernel) {
    with_copy(kernel, RecordLayout::resized_members, [&](Target const& target) noexcept {
        Compared const total = compare_each_object("resized members", kernel, target);
        CRUCIBLE_TEST_ASSERT(kTest, total.moved == total.relocations);
        CRUCIBLE_TEST_ASSERT(kTest, total.adapted != 0 && total.refused_by_both != 0);
        CRUCIBLE_TEST_ASSERT(kTest, total.refused_by_the_resolver != 0);
    });
}

// The copy with array elements of another size changes the loads of the
// arguments of a system call.  lock_contention loads 8 bytes, the size of the
// element, and both adapt the load.  sense_hub loads 4 of the 8 bytes of an
// argument, which has no adapted form.  libbpf refuses the prepare of that
// object, and the resolver refuses the load.
void test_agrees_on_the_sizes_of_elements(btf::TargetRecords const& kernel) {
    with_copy(kernel, RecordLayout::resized_elements, [&](Target const& target) noexcept {
        Compared total{};
        compare_object("lock_contention", perf::lock_contention_bpf_object(), kernel, target, total);
        report_compared("resized elements, lock_contention", total);
        CRUCIBLE_TEST_ASSERT(kTest, is_the_same_for_each(total) && total.adapted == total.relocations);

        PreparedObject const refused{perf::sense_hub_bpf_object(), target.path};
        CRUCIBLE_TEST_ASSERT(kTest, refused.error() == std::to_underlying(::foundation::os::Errno::einval));
        CoreObject const object = ::crucible::test::read_core_object(perf::sense_hub_bpf_object());
        std::size_t refusals = 0;
        ::crucible::test::for_each_relocation(object, [&](PlacedRelocation placed) noexcept {
            btf::FieldOffset const field = btf::resolve_field_offset(object.local, placed.relocation, target.records)
                                               .expect("each relocation of an object resolves");
            btf::patch_field_offset(placed.instructions, field)
                .match([](bpf::InstructionPair) noexcept {},
                       [&refusals](btf::CoreRefusal refusal) noexcept {
                           CRUCIBLE_TEST_ASSERT(kTest, refusal == btf::CoreRefusal::access_size_differs);
                           ++refusals;
                       });
        });
        CRUCIBLE_TEST_ASSERT(kTest, refusals != 0);
        ::fixy::check::pass(kTest, "  resized elements, sense_hub: refused by both, for {} loads\n", refusals);
    });
}

// The fixed records give the known answers of the resolver, so libbpf gives
// them too.
void test_agrees_on_the_known_records(btf::TargetRecords const& kernel) {
    ::crucible::test::BtfBlob const bytes = ::crucible::test::known_record_bytes();
    with_records(bytes.view(), [&](Target const& target) noexcept {
        Compared const total = compare_each_object("known records", kernel, target);
        CRUCIBLE_TEST_ASSERT(kTest, is_the_same_for_each(total) && total.moved == total.relocations);
        CRUCIBLE_TEST_ASSERT(kTest, total.adapted != 0);
    });
}

// The counts of the whole programs that agree.
struct WholePrograms {
    std::size_t programs = 0;
    std::size_t instructions = 0;
    std::size_t maps = 0;
};

// True when ours, an instruction of a prepared program, is theirs, the one of
// libbpf at the same place.  A load that names a map holds the index of the map
// in ours and the number of its descriptor in theirs, so their first halves
// compare through the name of the map.
[[nodiscard]] bool is_same_after_the_names(bpf::Instruction ours, bpf::Instruction theirs,
                                           perf::ObjectModel const& model, PreparedObject const& oracle,
                                           WholePrograms& counts) noexcept {
    std::uint8_t const source = bpf::source_register_of(ours);
    bool const names_a_map = ours.opcode == ::crucible::test::kImmediate64
                          && (source == BPF_PSEUDO_MAP_IDX || source == BPF_PSEUDO_MAP_IDX_VALUE);
    if (!names_a_map) return is_same_instruction(ours, theirs);
    ++counts.maps;
    perf::ObjectMap const& map = *model.maps.get(ours.immediate).expect("each index names a map of the model");
    std::uint32_t const number = oracle.descriptor_of(map.name.view()).expect("libbpf holds each map of the model");
    std::uint32_t const by_number = source == BPF_PSEUDO_MAP_IDX ? BPF_PSEUDO_MAP_FD : BPF_PSEUDO_MAP_VALUE;
    return theirs.opcode == ours.opcode && (theirs.registers & 0x0FU) == (ours.registers & 0x0FU)
        && bpf::source_register_of(theirs) == by_number && theirs.offset == 0 && theirs.immediate == number;
}

// Each program that the loader prepares is the one that libbpf prepares,
// instruction for instruction, for the running kernel.  The objects are all 35,
// also the ones with no relocation of a field.
void test_agrees_on_whole_programs(btf::TargetRecords const& kernel) {
    WholePrograms counts{};
    auto const visit = [&](::fixy::TextView name, perf::ObjectBytes bytes) noexcept {
        perf::ObjectModel const model = ::crucible::test::model_of(name, bytes);
        PreparedObject const oracle{bytes, ::fixy::none};
        std::uint32_t place = 0;
        for (perf::ObjectProgram const& program : model.programs) {
            perf::PrepareText text{};
            perf::ProgramPlace const program_place{place++};
            ::fixy::Result<perf::PreparedProgram, perf::PrepareRefusal> prepared =
                perf::prepare_program(kTest.cap().alloc, model, program_place, kernel, text);
            // A kernel with no steal time refuses the one variable for both.
            if (oracle.error() != 0) {
                CRUCIBLE_TEST_ASSERT(kTest, name == "steal_clock" && prepared.is_err());
                continue;
            }
            perf::PreparedProgram const ready = std::move(prepared).expect("the loader prepares the program");
            std::size_t found = 0;
            oracle.for_each_program([&](::fixy::TextView, ::fixy::TextView their_name, Instructions theirs) noexcept {
                if (their_name != program.name.view()) return;
                ++found;
                CRUCIBLE_TEST_ASSERT(kTest, theirs.size() == ready.instructions.size());
                std::size_t position = 0;
                for (bpf::Instruction const instruction : ready.instructions) {
                    bool const is_same =
                        is_same_after_the_names(instruction, instruction_of(theirs, position), model, oracle, counts);
                    if (!is_same) {
                        ::fixy::report(::fixy::Sink::Err, "  {}: the instruction {} of {} differs\n", name, position,
                                       program.name.view());
                    }
                    CRUCIBLE_TEST_ASSERT(kTest, is_same);
                    ++position;
                }
                counts.instructions += position;
            });
            CRUCIBLE_TEST_ASSERT(kTest, found == 1);
            ++counts.programs;
        }
    };
    ::crucible::test::for_each_perf_object(visit);
    ::crucible::test::for_each_stub_object(visit);
    CRUCIBLE_TEST_ASSERT(kTest, counts.programs != 0 && counts.maps != 0);
    ::fixy::check::pass(kTest, "  test_agrees_on_whole_programs: {} programs, {} instructions, {} names of maps\n",
                        counts.programs, counts.instructions, counts.maps);
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_bpf_core_against_libbpf:\n");
    if (!crucible::test::can_load_bpf()) {
        ::fixy::report(::fixy::Sink::Out, "[skipped] the prepare of libbpf: the process lacks CAP_BPF, CAP_PERFMON or "
                                          "CAP_DAC_READ_SEARCH\n");
        return crucible::test::kSkippedExit;
    }
    // An open of libbpf writes its remarks to stderr with no callback.
    ::crucible::test::silence_libbpf();
    auto const caps = kTest.cap();
    btf::TargetRecords const kernel = btf::read_kernel_target_records(caps.io, caps.block, caps.alloc)
                                          .expect("a kernel that loads the objects gives its type records");
    test_agrees_on_the_offsets(kernel);
    test_agrees_on_the_sizes_of_members(kernel);
    test_agrees_on_the_sizes_of_elements(kernel);
    test_agrees_on_the_known_records(kernel);
    test_agrees_on_whole_programs(kernel);
    ::fixy::check::pass(kTest, "test_bpf_core_against_libbpf: all PASSED\n");
    return 0;
}
