// The reader of .BTF.ext of fixy/os/BtfExt.h and the CO-RE resolver of
// fixy/os/BtfCore.h, on records that the test builds.
//
// The resolver tests give a local struct and a target struct whose members
// moved, and read the offsets of the members, of an element of an array and
// of a second object of the root.  A flavor of the local name matches the
// target, a member inside an embedded struct of the target matches, two
// candidates with different offsets are ambiguous, and each broken access,
// root, type and kind gives its refusal.  The order of the names of a target
// finds the type that the walk of all types finds, and it refuses records with
// too many bytes of names.  The patch tests change the offset of
// a load, the immediate of an arithmetic instruction and of a load of a 64-bit
// immediate, and refuse each instruction that holds another offset or none.
// The size tests give each pair of sizes of a field, for each kind of field
// and of instruction.  The name tests read the name of a field for a report.
// The reader tests read the three parts of built records, and refuse each
// broken header, part and block.  The relocations of the embedded objects
// against the running kernel are the subject of
// test/test_bpf_core_offsets.cpp.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Bpf.h>
#include <fixy/os/Btf.h>
#include <fixy/os/BtfCore.h>
#include <fixy/os/BtfExt.h>
#include <foundation/effects/Effect.h>

#include "../damaged_bytes.h"
#include "btf_records_builder.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace btf = ::fixy::btf;
namespace bpf = ::fixy::bpf;

using Bytes = ::fixy::View<std::uint8_t const>;
using ::crucible::test::BtfBlob;
using ::crucible::test::RecordsBuilder;

// The allocation capability of the reads.
[[nodiscard]] auto allocation() noexcept { return ::foundation::effects::testing::test().alloc; }

// The encoding words of a signed integer of 32 and of 64 bits.
inline constexpr std::uint32_t kSigned32 = (1U << 24U) | 32U;
inline constexpr std::uint32_t kSigned64 = (1U << 24U) | 64U;

// The records of a builder.  A refusal ends the test.
[[nodiscard]] btf::TypeRecords records_of(RecordsBuilder const& builder) noexcept {
    BtfBlob const blob = builder.bytes();
    return btf::TypeRecords::read(allocation(), blob.view()).expect("the built records follow the format");
}

// records in the order of their names, as the target of a relocation.
[[nodiscard]] btf::TargetRecords ordered(btf::TypeRecords records) noexcept {
    return btf::TargetRecords::order(allocation(), std::move(records)).expect("the names of the test are few");
}
[[nodiscard]] btf::TargetRecords target_of(RecordsBuilder const& builder) noexcept {
    return ordered(records_of(builder));
}

// The local records: the struct task {int pid; int tgid;}, with its root
// name root, and the struct box {int items[4];}.  The ids and the access
// strings of the builder.
struct LocalIds {
    std::uint32_t task = 0;
    std::uint32_t box = 0;
    std::uint32_t unnamed = 0;
    std::uint32_t flags = 0;
    std::uint32_t pid = 0;
    std::uint32_t tgid = 0;
    std::uint32_t second_tgid = 0;
    std::uint32_t third_item = 0;
    std::uint32_t fifth_item = 0;
    std::uint32_t low = 0;
};

[[nodiscard]] RecordsBuilder local_records(::fixy::TextView root, LocalIds& ids) noexcept {
    RecordsBuilder local{};
    std::uint32_t const integer = local.type(local.name("int"), btf::Kind::integer, 0, 4);
    local.word(kSigned32);
    ids.task = local.type(local.name(root), btf::Kind::structure, 2, 8);
    local.member(local.name("pid"), integer, 0);
    local.member(local.name("tgid"), integer, 32);
    std::uint32_t const items = local.type(0, btf::Kind::array, 0, 0);
    local.word(integer);
    local.word(integer);
    local.word(4);
    ids.box = local.type(local.name("box"), btf::Kind::structure, 1, 16);
    local.member(local.name("items"), items, 0);
    ids.unnamed = local.type(0, btf::Kind::structure, 1, 4);
    local.member(local.name("pid"), integer, 0);
    ids.flags = local.type(local.name("flags"), btf::Kind::structure, 1, 4, 1);
    local.member(local.name("low"), integer, (3U << 24U) | 0U);
    ids.pid = local.name("0:0");
    ids.tgid = local.name("0:1");
    ids.second_tgid = local.name("1:1");
    ids.third_item = local.name("0:0:2");
    ids.fifth_item = local.name("0:0:4");
    ids.low = local.name("0:0");
    return local;
}

// The target records: the struct task {long x; int tgid; int pid;}, and the
// struct box {long pad; int items[4];}.
[[nodiscard]] RecordsBuilder target_records() noexcept {
    RecordsBuilder target{};
    std::uint32_t const wide = target.type(target.name("long"), btf::Kind::integer, 0, 8);
    target.word(kSigned64);
    std::uint32_t const integer = target.type(target.name("int"), btf::Kind::integer, 0, 4);
    target.word(kSigned32);
    target.type(target.name("task"), btf::Kind::structure, 3, 16);
    target.member(target.name("x"), wide, 0);
    target.member(target.name("tgid"), integer, 64);
    target.member(target.name("pid"), integer, 96);
    std::uint32_t const items = target.type(0, btf::Kind::array, 0, 0);
    target.word(integer);
    target.word(integer);
    target.word(4);
    target.type(target.name("box"), btf::Kind::structure, 2, 24);
    target.member(target.name("pad"), wide, 0);
    target.member(target.name("items"), items, 64);
    return target;
}

// The relocation of the kind byte_offset of the access at access on root.
[[nodiscard]] btf::CoreRelocation relocation_of(std::uint32_t root, std::uint32_t access) noexcept {
    return btf::CoreRelocation{.instruction_offset = 0, .type = root, .access = access};
}

// The offsets of relocation, or the end of the test.
[[nodiscard]] btf::FieldOffset offset_of(btf::TypeRecords const& local, btf::CoreRelocation const& relocation,
                                         btf::TargetRecords const& target) noexcept {
    return btf::resolve_field_offset(local, relocation, target).expect("the relocation resolves");
}

// True when the resolve of relocation gives refusal.
[[nodiscard]] bool is_refused_with(btf::TypeRecords const& local, btf::CoreRelocation const& relocation,
                                   btf::TargetRecords const& target, btf::CoreRefusal refusal) noexcept {
    return btf::resolve_field_offset(local, relocation, target)
        .match([](btf::FieldOffset) noexcept { return false; },
               [refusal](btf::CoreRefusal found) noexcept { return found == refusal; });
}

// Each member, element and root object reads its offset in both records.
void test_resolves_moved_fields() {
    LocalIds ids{};
    btf::TypeRecords const local = records_of(local_records("task", ids));
    btf::TargetRecords const target = target_of(target_records());
    btf::FieldOffset const pid = offset_of(local, relocation_of(ids.task, ids.pid), target);
    CRUCIBLE_TEST_ASSERT(kTest, pid.local == 0 && pid.target == 12 && pid.local_size == 4 && pid.target_size == 4);
    btf::FieldOffset const tgid = offset_of(local, relocation_of(ids.task, ids.tgid), target);
    CRUCIBLE_TEST_ASSERT(kTest, tgid.local == 4 && tgid.target == 8);
    btf::FieldOffset const second = offset_of(local, relocation_of(ids.task, ids.second_tgid), target);
    CRUCIBLE_TEST_ASSERT(kTest, second.local == 12 && second.target == 24);
    btf::FieldOffset const item = offset_of(local, relocation_of(ids.box, ids.third_item), target);
    CRUCIBLE_TEST_ASSERT(kTest, item.local == 8 && item.target == 16 && item.target_size == 4);
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(local, relocation_of(ids.box, ids.fifth_item), target,
                                                btf::CoreRefusal::access_past_the_type));

    // A flavor of the local name matches the target struct.
    LocalIds flavored_ids{};
    btf::TypeRecords const flavored = records_of(local_records("task___old", flavored_ids));
    CRUCIBLE_TEST_ASSERT(kTest,
                         offset_of(flavored, relocation_of(flavored_ids.task, flavored_ids.pid), target).target == 12);
    ::fixy::check::pass(kTest, "  test_resolves_moved_fields: PASSED\n");
}

// A member inside an embedded struct of the target matches, two candidates
// of one offset are one match, and two of different offsets are ambiguous.
void test_matches_embedded_and_ambiguous_candidates() {
    LocalIds ids{};
    btf::TypeRecords const local = records_of(local_records("task", ids));

    RecordsBuilder embedded{};
    std::uint32_t const integer = embedded.type(embedded.name("int"), btf::Kind::integer, 0, 4);
    embedded.word(kSigned32);
    std::uint32_t const inner = embedded.type(0, btf::Kind::structure, 2, 8);
    embedded.member(embedded.name("a"), integer, 0);
    embedded.member(embedded.name("pid"), integer, 32);
    embedded.type(embedded.name("task"), btf::Kind::structure, 2, 16);
    embedded.member(embedded.name("tgid"), integer, 0);
    embedded.member(0, inner, 64);
    btf::TargetRecords const embedded_target = target_of(embedded);
    CRUCIBLE_TEST_ASSERT(kTest, offset_of(local, relocation_of(ids.task, ids.pid), embedded_target).target == 12);
    CRUCIBLE_TEST_ASSERT(kTest, offset_of(local, relocation_of(ids.task, ids.tgid), embedded_target).target == 0);

    RecordsBuilder same{};
    std::uint32_t const same_integer = same.type(same.name("int"), btf::Kind::integer, 0, 4);
    same.word(kSigned32);
    same.type(same.name("task"), btf::Kind::structure, 2, 8);
    same.member(same.name("pid"), same_integer, 0);
    same.member(same.name("tgid"), same_integer, 32);
    same.type(same.name("task___v2"), btf::Kind::structure, 2, 8);
    same.member(same.name("pid"), same_integer, 0);
    same.member(same.name("tgid"), same_integer, 32);
    btf::TargetRecords const same_target = target_of(same);
    CRUCIBLE_TEST_ASSERT(kTest, offset_of(local, relocation_of(ids.task, ids.tgid), same_target).target == 4);

    RecordsBuilder ambiguous{};
    std::uint32_t const ambiguous_integer = ambiguous.type(ambiguous.name("int"), btf::Kind::integer, 0, 4);
    ambiguous.word(kSigned32);
    ambiguous.type(ambiguous.name("task"), btf::Kind::structure, 2, 8);
    ambiguous.member(ambiguous.name("pid"), ambiguous_integer, 0);
    ambiguous.member(ambiguous.name("tgid"), ambiguous_integer, 32);
    ambiguous.type(ambiguous.name("task___v2"), btf::Kind::structure, 2, 8);
    ambiguous.member(ambiguous.name("tgid"), ambiguous_integer, 0);
    ambiguous.member(ambiguous.name("pid"), ambiguous_integer, 32);
    btf::TargetRecords const ambiguous_target = target_of(ambiguous);
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(local, relocation_of(ids.task, ids.pid), ambiguous_target,
                                                btf::CoreRefusal::ambiguous_target));
    ::fixy::check::pass(kTest, "  test_matches_embedded_and_ambiguous_candidates: PASSED\n");
}

// Each broken access, root, type and kind gives its refusal.
void test_refuses_each_broken_relocation() {
    LocalIds ids{};
    RecordsBuilder local_builder = local_records("task", ids);
    std::uint32_t const empty = 0;
    std::uint32_t const trailing = local_builder.name("0:");
    std::uint32_t const leading = local_builder.name(":0");
    std::uint32_t const letter = local_builder.name("0:a");
    std::uint32_t const doubled = local_builder.name("0::1");
    std::uint32_t const huge = local_builder.name("0:99999999999");
    btf::TypeRecords const local = records_of(local_builder);
    btf::TargetRecords const target = target_of(target_records());
    ::fixy::FixedArray<std::uint32_t, 6> const broken{empty, trailing, leading, letter, doubled, huge};
    for (std::uint32_t const access : broken.view()) {
        CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(local, relocation_of(ids.task, access), target,
                                                    btf::CoreRefusal::bad_access_string));
    }
    CRUCIBLE_TEST_ASSERT(
        kTest, is_refused_with(local, relocation_of(ids.unnamed, ids.pid), target, btf::CoreRefusal::unnamed_root));
    CRUCIBLE_TEST_ASSERT(
        kTest, is_refused_with(local, relocation_of(ids.flags, ids.low), target, btf::CoreRefusal::bit_field));
    CRUCIBLE_TEST_ASSERT(
        kTest, is_refused_with(local, relocation_of(500, ids.pid), target, btf::CoreRefusal::access_past_the_type));
    btf::CoreRelocation size_kind = relocation_of(ids.task, ids.pid);
    size_kind.kind = btf::CoreKind::byte_size;
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(local, size_kind, target, btf::CoreRefusal::kind_not_supported));

    // A target with no struct of the name, and a target whose member of the
    // name has a type of another kind, give no target.
    RecordsBuilder other{};
    std::uint32_t const integer = other.type(other.name("int"), btf::Kind::integer, 0, 4);
    other.word(kSigned32);
    other.type(other.name("other"), btf::Kind::structure, 1, 4);
    other.member(other.name("pid"), integer, 0);
    std::uint32_t const inner = other.type(other.name("inner"), btf::Kind::structure, 0, 4);
    other.type(other.name("task"), btf::Kind::structure, 2, 8);
    other.member(other.name("pid"), inner, 0);
    other.member(other.name("tgid"), integer, 32);
    btf::TargetRecords const other_target = target_of(other);
    CRUCIBLE_TEST_ASSERT(
        kTest, is_refused_with(local, relocation_of(ids.task, ids.pid), other_target, btf::CoreRefusal::no_target));
    CRUCIBLE_TEST_ASSERT(kTest, offset_of(local, relocation_of(ids.task, ids.tgid), other_target).target == 4);
    ::fixy::check::pass(kTest, "  test_refuses_each_broken_relocation: PASSED\n");
}

// The patch of pair with offset, or the end of the test.
[[nodiscard]] bpf::InstructionPair patched(bpf::InstructionPair pair, btf::FieldOffset const& offset) noexcept {
    return btf::patch_field_offset(pair, offset).expect("the instruction holds the local offset");
}

// True when the patch of pair with offset gives refusal.
[[nodiscard]] bool is_patch_refused_with(bpf::InstructionPair pair, btf::FieldOffset const& offset,
                                         btf::CoreRefusal refusal) noexcept {
    return btf::patch_field_offset(pair, offset)
        .match([](bpf::InstructionPair) noexcept { return false; },
               [refusal](btf::CoreRefusal found) noexcept { return found == refusal; });
}

// A load, an arithmetic instruction and a load of a 64-bit immediate take
// the target offset, and each instruction of another offset or of none is
// refused.
void test_patches_instructions() {
    btf::FieldOffset const offset{
        .local = 4, .target = 8, .local_size = 4, .target_size = 4, .fit = btf::FieldFit::same};
    bpf::Instruction const load{.opcode = 0x61, .registers = 0x21, .offset = 4, .immediate = 0};
    bpf::InstructionPair const loaded = patched(bpf::InstructionPair{.first = load}, offset);
    CRUCIBLE_TEST_ASSERT(kTest,
                         loaded.first.offset == 8 && loaded.first.opcode == 0x61 && loaded.first.registers == 0x21);
    bpf::Instruction const add{.opcode = 0x07, .registers = 0x01, .offset = 0, .immediate = 4};
    CRUCIBLE_TEST_ASSERT(kTest, patched(bpf::InstructionPair{.first = add}, offset).first.immediate == 8);
    bpf::Instruction const wide{.opcode = 0x18, .registers = 0x01, .offset = 0, .immediate = 4};
    bpf::Instruction const high{};
    bpf::InstructionPair const widened = patched(bpf::InstructionPair{.first = wide, .second = high}, offset);
    CRUCIBLE_TEST_ASSERT(kTest, widened.first.immediate == 8 && widened.second.immediate == 0);

    btf::FieldOffset other_local = offset;
    other_local.local = 5;
    CRUCIBLE_TEST_ASSERT(kTest, is_patch_refused_with(bpf::InstructionPair{.first = load}, other_local,
                                                      btf::CoreRefusal::local_offset_differs));
    btf::FieldOffset far_target = offset;
    far_target.target = 0x8000;
    CRUCIBLE_TEST_ASSERT(kTest, is_patch_refused_with(bpf::InstructionPair{.first = load}, far_target,
                                                      btf::CoreRefusal::offset_past_the_word));
    bpf::Instruction const map_load{.opcode = 0x18, .registers = 0x11, .offset = 0, .immediate = 4};
    CRUCIBLE_TEST_ASSERT(kTest, is_patch_refused_with(bpf::InstructionPair{.first = map_load}, offset,
                                                      btf::CoreRefusal::instruction_of_no_offset));
    bpf::Instruction const add_register{.opcode = 0x0f, .registers = 0x21, .offset = 0, .immediate = 4};
    CRUCIBLE_TEST_ASSERT(kTest, is_patch_refused_with(bpf::InstructionPair{.first = add_register}, offset,
                                                      btf::CoreRefusal::instruction_of_no_offset));
    bpf::Instruction const jump{.opcode = 0x05, .registers = 0, .offset = 4, .immediate = 0};
    CRUCIBLE_TEST_ASSERT(kTest, is_patch_refused_with(bpf::InstructionPair{.first = jump}, offset,
                                                      btf::CoreRefusal::instruction_of_no_offset));
    ::fixy::check::pass(kTest, "  test_patches_instructions: PASSED\n");
}

// The size bits of the opcode of an access of size bytes.
[[nodiscard]] std::uint8_t size_bits_of(std::uint32_t size) noexcept {
    switch (size) {
        case 1:
            return 0x10;
        case 2:
            return 0x08;
        case 4:
            return 0x00;
        default:
            return 0x18;
    }
}

// An access through memory takes the size of a field that extends with zeros,
// for each pair of sizes and each class of access, and keeps its other bits.
// An instruction of another size, a load that extends the sign, an atomic
// access and an immediate are refused.
void test_patches_the_size_of_an_access() {
    constexpr std::uint8_t kModeMemory = 0x60;
    constexpr std::uint8_t kModeSignExtend = 0x80;
    constexpr std::uint8_t kModeAtomic = 0xC0;
    ::fixy::FixedArray<std::uint32_t, 4> const sizes{1U, 2U, 4U, 8U};
    ::fixy::FixedArray<std::uint8_t, 3> const classes{std::uint8_t{1}, std::uint8_t{2}, std::uint8_t{3}};
    auto const access = [](std::uint8_t mode, std::uint32_t size, std::uint8_t kind) noexcept {
        auto const opcode = ::fixy::wrapping_narrow<std::uint8_t>(std::uint32_t{mode} | size_bits_of(size) | kind);
        return bpf::InstructionPair{.first = {.opcode = opcode, .registers = 0x21, .offset = 4, .immediate = 9}};
    };
    for (std::uint32_t const local : sizes.view()) {
        for (std::uint32_t const target : sizes.view()) {
            btf::FieldOffset const offset{.local = 4,
                                          .target = 40,
                                          .local_size = local,
                                          .target_size = target,
                                          .fit = btf::FieldFit::zero_extends};
            for (std::uint8_t const kind : classes.view()) {
                bpf::Instruction const found = patched(access(kModeMemory, local, kind), offset).first;
                bpf::Instruction const expected = access(kModeMemory, target, kind).first;
                CRUCIBLE_TEST_ASSERT(kTest, found.opcode == expected.opcode && found.offset == 40
                                                && found.registers == 0x21 && found.immediate == 9);
                std::uint32_t const other = local == 8 ? 4 : local * 2;
                CRUCIBLE_TEST_ASSERT(kTest, is_patch_refused_with(access(kModeMemory, other, kind), offset,
                                                                  btf::CoreRefusal::access_size_differs));
            }
            CRUCIBLE_TEST_ASSERT(kTest, is_patch_refused_with(access(kModeSignExtend, local, 1), offset,
                                                              btf::CoreRefusal::field_size_differs));
            CRUCIBLE_TEST_ASSERT(kTest, is_patch_refused_with(access(kModeAtomic, local, 3), offset,
                                                              btf::CoreRefusal::field_size_differs));
        }
    }

    // No instruction has 16 bytes, an immediate has no size to adapt, and a
    // field that differs is refused for each instruction.
    bpf::InstructionPair const load = access(kModeMemory, 4, 1);
    bpf::InstructionPair const add{.first = {.opcode = 0x07, .registers = 0x01, .offset = 0, .immediate = 4}};
    bpf::InstructionPair const wide{.first = {.opcode = 0x18, .registers = 0x01, .offset = 0, .immediate = 4}};
    btf::FieldOffset offset{
        .local = 4, .target = 8, .local_size = 4, .target_size = 16, .fit = btf::FieldFit::zero_extends};
    CRUCIBLE_TEST_ASSERT(kTest, is_patch_refused_with(load, offset, btf::CoreRefusal::field_size_differs));
    offset.target_size = 8;
    CRUCIBLE_TEST_ASSERT(kTest, is_patch_refused_with(add, offset, btf::CoreRefusal::field_size_differs));
    CRUCIBLE_TEST_ASSERT(kTest, is_patch_refused_with(wide, offset, btf::CoreRefusal::field_size_differs));
    offset.fit = btf::FieldFit::differs;
    CRUCIBLE_TEST_ASSERT(kTest, is_patch_refused_with(load, offset, btf::CoreRefusal::field_size_differs));
    CRUCIBLE_TEST_ASSERT(kTest, is_patch_refused_with(add, offset, btf::CoreRefusal::field_size_differs));
    CRUCIBLE_TEST_ASSERT(kTest, is_patch_refused_with(wide, offset, btf::CoreRefusal::field_size_differs));
    ::fixy::check::pass(kTest, "  test_patches_the_size_of_an_access: PASSED\n");
}

// The type of the one field of a struct holder: an integer of an encoding, or
// a type of another kind, of size bytes.  A count makes it an array, and an
// inner count an array of arrays.
struct FieldShape {
    btf::Kind kind = btf::Kind::integer;
    std::uint32_t size = 4;
    std::uint32_t encoding = 0;
    std::uint32_t count = 0;
    std::uint32_t inner_count = 0;
};

struct HolderIds {
    std::uint32_t holder = 0;
    std::uint32_t field = 0;
};

// The records of the struct holder {shape value;}.
[[nodiscard]] btf::TypeRecords holder_records(FieldShape shape, HolderIds& ids) noexcept {
    RecordsBuilder records{};
    std::uint32_t const index_type = records.type(records.name("int"), btf::Kind::integer, 0, 4);
    records.word(kSigned32);
    bool const has_members = shape.kind == btf::Kind::structure || shape.kind == btf::Kind::union_kind;
    std::uint32_t field = records.type(0, shape.kind, has_members ? 1 : 0, shape.size);
    if (shape.kind == btf::Kind::integer) records.word((shape.encoding << 24U) | (shape.size * 8));
    if (has_members) records.member(records.name("inner"), index_type, 0);
    ::fixy::FixedArray<std::uint32_t, 2> const counts{shape.inner_count, shape.count};
    for (std::uint32_t const count : counts.view()) {
        if (count == 0) continue;
        std::uint32_t const element = field;
        field = records.type(0, btf::Kind::array, 0, 0);
        records.word(element);
        records.word(index_type);
        records.word(count);
    }
    ids.holder = records.type(records.name("holder"), btf::Kind::structure, 1, 256);
    records.member(records.name("value"), field, 64);
    ids.field = records.name("0:0");
    return records_of(records);
}

// The fit of the field of the shape target for a program of the shape local.
[[nodiscard]] btf::FieldFit fit_between(FieldShape local_shape, FieldShape target_shape) noexcept {
    HolderIds ids{};
    HolderIds target_ids{};
    btf::TypeRecords const local = holder_records(local_shape, ids);
    btf::TargetRecords const target = ordered(holder_records(target_shape, target_ids));
    return offset_of(local, relocation_of(ids.holder, ids.field), target).fit;
}

// Two integers with no signed encoding extend with zeros at each pair of
// sizes, and no other kind does.  An array holds the elements of a longer or
// an equal array with the same elements.  A field with members is refused.
void test_fits_the_size_of_a_field() {
    using Kind = btf::Kind;
    using Fit = btf::FieldFit;
    constexpr std::uint32_t kSigned = 1;
    constexpr std::uint32_t kBool = 4;
    ::fixy::FixedArray<std::uint32_t, 4> const sizes{1U, 2U, 4U, 8U};
    for (std::uint32_t const local : sizes.view()) {
        for (std::uint32_t const target : sizes.view()) {
            bool const is_equal = local == target;
            auto const fit = [&](std::uint32_t local_encoding, std::uint32_t target_encoding) noexcept {
                return fit_between(FieldShape{.size = local, .encoding = local_encoding},
                                   FieldShape{.size = target, .encoding = target_encoding});
            };
            CRUCIBLE_TEST_ASSERT(kTest, fit(0, 0) == (is_equal ? Fit::same : Fit::zero_extends));
            CRUCIBLE_TEST_ASSERT(kTest, fit(0, kBool) == (is_equal ? Fit::same : Fit::zero_extends));
            CRUCIBLE_TEST_ASSERT(kTest, fit(kSigned, kSigned) == (is_equal ? Fit::same : Fit::differs));
            CRUCIBLE_TEST_ASSERT(kTest, fit(0, kSigned) == (is_equal ? Fit::same : Fit::differs));
            CRUCIBLE_TEST_ASSERT(kTest, fit(kSigned, 0) == (is_equal ? Fit::same : Fit::differs));
        }
    }
    FieldShape const pointer{.kind = Kind::pointer, .size = 0};
    CRUCIBLE_TEST_ASSERT(kTest, fit_between(pointer, pointer) == Fit::same);
    ::fixy::FixedArray<Kind, 2> const sized_kinds{Kind::enumeration, Kind::floating};
    for (Kind const kind : sized_kinds.view()) {
        FieldShape const word{.kind = kind, .size = 4};
        FieldShape const wide{.kind = kind, .size = 8};
        CRUCIBLE_TEST_ASSERT(kTest, fit_between(word, word) == Fit::same && fit_between(word, wide) == Fit::differs
                                        && fit_between(wide, word) == Fit::differs);
    }

    auto const array = [](std::uint32_t size, std::uint32_t count, std::uint32_t inner = 0) noexcept {
        return FieldShape{.size = size, .count = count, .inner_count = inner};
    };
    CRUCIBLE_TEST_ASSERT(kTest, fit_between(array(1, 16), array(1, 16)) == Fit::same);
    CRUCIBLE_TEST_ASSERT(kTest, fit_between(array(1, 16), array(1, 32)) == Fit::same);
    CRUCIBLE_TEST_ASSERT(kTest, fit_between(array(1, 16), array(1, 15)) == Fit::differs);
    CRUCIBLE_TEST_ASSERT(kTest, fit_between(array(1, 16), array(2, 16)) == Fit::differs);
    CRUCIBLE_TEST_ASSERT(kTest, fit_between(array(8, 6), array(4, 12)) == Fit::differs);
    CRUCIBLE_TEST_ASSERT(kTest, fit_between(array(4, 2, 3), array(4, 3, 3)) == Fit::same);
    CRUCIBLE_TEST_ASSERT(kTest, fit_between(array(4, 2, 3), array(4, 2, 4)) == Fit::differs);
    CRUCIBLE_TEST_ASSERT(kTest, fit_between(array(4, 2, 3), array(4, 3, 2)) == Fit::differs);

    ::fixy::FixedArray<Kind, 2> const member_kinds{Kind::structure, Kind::union_kind};
    ::fixy::FixedArray<std::uint32_t, 2> const member_counts{0U, 3U};
    for (Kind const kind : member_kinds.view()) {
        for (std::uint32_t const count : member_counts.view()) {
            HolderIds ids{};
            btf::TargetRecords const target =
                ordered(holder_records(FieldShape{.kind = kind, .size = 4, .count = count}, ids));
            CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(target.peek(), relocation_of(ids.holder, ids.field), target,
                                                        btf::CoreRefusal::field_of_members));
        }
    }
    ::fixy::check::pass(kTest, "  test_fits_the_size_of_a_field: PASSED\n");
}

// True when the field of the access at access on root has the name name.
[[nodiscard]] bool is_field_named(btf::TypeRecords const& local, std::uint32_t root, std::uint32_t access,
                                  ::fixy::TextView name) noexcept {
    btf::FieldName const found =
        btf::name_field(local, relocation_of(root, access)).expect("the relocation names a field");
    return found.view() == name;
}

// True when the name of the field of the access at access on root is refused
// with refusal.
[[nodiscard]] bool is_name_refused_with(btf::TypeRecords const& local, std::uint32_t root, std::uint32_t access,
                                        btf::CoreRefusal refusal) noexcept {
    return btf::name_field(local, relocation_of(root, access))
        .match([](btf::FieldName) noexcept { return false; },
               [refusal](btf::CoreRefusal found) noexcept { return found == refusal; });
}

// The records of a struct r with one member, whose name has count characters.
[[nodiscard]] btf::TypeRecords long_name_records(std::size_t count, HolderIds& ids) noexcept {
    RecordsBuilder records{};
    std::uint32_t const word = records.type(records.name("int"), btf::Kind::integer, 0, 4);
    records.word(kSigned32);
    ::fixy::FixedText<200> member{};
    while (member.size() < count)
        CRUCIBLE_TEST_ASSERT(kTest, member.append('m').is_ok());
    ids.holder = records.type(records.name("r"), btf::Kind::structure, 1, 4);
    records.member(records.name(member.view()), word, 0);
    ids.field = records.name("0:0");
    return records_of(records);
}

// A name holds the record, each member and each index, and a name past the
// room is refused and not cut.
void test_names_fields() {
    LocalIds ids{};
    btf::TypeRecords const local = records_of(local_records("task", ids));
    CRUCIBLE_TEST_ASSERT(kTest, is_field_named(local, ids.task, ids.pid, "task.pid"));
    CRUCIBLE_TEST_ASSERT(kTest, is_field_named(local, ids.task, ids.second_tgid, "task[1].tgid"));
    CRUCIBLE_TEST_ASSERT(kTest, is_field_named(local, ids.box, ids.third_item, "box.items[2]"));
    CRUCIBLE_TEST_ASSERT(kTest, is_name_refused_with(local, ids.unnamed, ids.pid, btf::CoreRefusal::unnamed_root));

    // The record "r" and the dot leave room for 158 characters.
    HolderIds long_ids{};
    btf::TypeRecords const longest = long_name_records(btf::FieldName::capacity - 2, long_ids);
    btf::FieldName const name =
        btf::name_field(longest, relocation_of(long_ids.holder, long_ids.field)).expect("a name of the capacity fits");
    CRUCIBLE_TEST_ASSERT(kTest, name.size() == btf::FieldName::capacity);
    btf::TypeRecords const too_long = long_name_records(btf::FieldName::capacity - 1, long_ids);
    CRUCIBLE_TEST_ASSERT(
        kTest, is_name_refused_with(too_long, long_ids.holder, long_ids.field, btf::CoreRefusal::access_too_long));
    ::fixy::check::pass(kTest, "  test_names_fields: PASSED\n");
}

// The bytes of a built .BTF.ext: a header of header_bytes, then the parts of
// the functions, of the lines and of the relocations, each with one block of
// the section of the name section.
struct ExtShape {
    std::uint16_t magic = btf::kMagic;
    std::uint8_t version = btf::kVersion;
    std::uint32_t header_bytes = 32;
    std::uint32_t function_record_bytes = 8;
    std::uint32_t function_count = 1;
    std::uint32_t function_bytes_cut = 0;
};

[[nodiscard]] BtfBlob ext_bytes(ExtShape const& shape, std::uint32_t section, std::uint32_t task,
                                std::uint32_t access) noexcept {
    namespace builder = ::crucible::test;
    BtfBlob functions{};
    builder::push_word(functions, shape.function_record_bytes);
    builder::push_word(functions, section);
    builder::push_word(functions, shape.function_count);
    builder::push_word(functions, 0);
    builder::push_word(functions, 3);
    BtfBlob lines{};
    builder::push_word(lines, 16);
    builder::push_word(lines, section);
    builder::push_word(lines, 1);
    builder::push_word(lines, 8);
    builder::push_word(lines, 0);
    builder::push_word(lines, 0);
    builder::push_word(lines, (5U << 10U) | 2U);
    BtfBlob relocations{};
    builder::push_word(relocations, 16);
    builder::push_word(relocations, section);
    builder::push_word(relocations, 1);
    builder::push_word(relocations, 16);
    builder::push_word(relocations, task);
    builder::push_word(relocations, access);
    builder::push_word(relocations, 0);

    auto const function_bytes = ::fixy::wrapping_narrow<std::uint32_t>(functions.size()) - shape.function_bytes_cut;
    auto const line_bytes = ::fixy::wrapping_narrow<std::uint32_t>(lines.size());
    auto const relocation_bytes = ::fixy::wrapping_narrow<std::uint32_t>(relocations.size());
    BtfBlob blob{};
    builder::push_byte(blob, ::fixy::wrapping_narrow<std::uint8_t>(shape.magic));
    builder::push_byte(blob, ::fixy::wrapping_narrow<std::uint8_t>(shape.magic >> 8U));
    builder::push_byte(blob, shape.version);
    builder::push_byte(blob, 0);
    builder::push_word(blob, shape.header_bytes);
    builder::push_word(blob, 0);
    builder::push_word(blob, function_bytes);
    builder::push_word(blob, function_bytes);
    builder::push_word(blob, line_bytes);
    if (shape.header_bytes >= 32) {
        builder::push_word(blob, function_bytes + line_bytes);
        builder::push_word(blob, relocation_bytes);
    }
    std::size_t index = 0;
    for (std::uint8_t const byte : functions.view()) {
        if (index++ < function_bytes) builder::push_byte(blob, byte);
    }
    for (std::uint8_t const byte : lines.view())
        builder::push_byte(blob, byte);
    if (shape.header_bytes >= 32) {
        for (std::uint8_t const byte : relocations.view())
            builder::push_byte(blob, byte);
    }
    return blob;
}

// True when the read of the built records of shape gives refusal.
[[nodiscard]] bool is_ext_refused_with(ExtShape const& shape, btf::ExtRefusal refusal) noexcept {
    BtfBlob const blob = ext_bytes(shape, 1, 2, 3);
    return btf::ExtRecords::read(blob.view())
        .match([](btf::ExtRecords) noexcept { return false; },
               [refusal](btf::ExtRefusal found) noexcept { return found == refusal; });
}

// The three parts read back for their section, and each broken header, part
// and block gives its refusal.
void test_reads_the_records_of_programs() {
    LocalIds ids{};
    RecordsBuilder names_builder = local_records("task", ids);
    std::uint32_t const text = names_builder.name(".text");
    btf::TypeRecords const names = records_of(names_builder);
    BtfBlob const blob = ext_bytes(ExtShape{}, text, ids.task, ids.tgid);
    btf::ExtRecords const records = btf::ExtRecords::read(blob.view()).expect("the built records follow the format");

    btf::RecordRun const functions =
        records.run_of(btf::ExtPart::functions, names, ".text").expect("the section has its functions");
    CRUCIBLE_TEST_ASSERT(kTest, functions.count == 1 && functions.record_bytes == 8);
    CRUCIBLE_TEST_ASSERT(kTest, btf::record_at<btf::FunctionRecord>(functions, 0).expect("one function").type == 3);
    CRUCIBLE_TEST_ASSERT(kTest, btf::record_at<btf::FunctionRecord>(functions, 1).is_none());
    btf::RecordRun const lines =
        records.run_of(btf::ExtPart::lines, names, ".text").expect("the section has its lines");
    btf::LineRecord const line = btf::record_at<btf::LineRecord>(lines, 0).expect("one line");
    CRUCIBLE_TEST_ASSERT(kTest, line.instruction_offset == 8 && line.line_column == ((5U << 10U) | 2U));
    btf::RecordRun const relocations =
        records.run_of(btf::ExtPart::relocations, names, ".text").expect("the section has its relocations");
    btf::CoreRelocation const relocation = btf::record_at<btf::CoreRelocation>(relocations, 0).expect("one relocation");
    CRUCIBLE_TEST_ASSERT(kTest, relocation.instruction_offset == 16 && relocation.type == ids.task
                                    && relocation.access == ids.tgid && relocation.kind == btf::CoreKind::byte_offset);
    CRUCIBLE_TEST_ASSERT(kTest, records.run_of(btf::ExtPart::functions, names, ".tex").is_none());
    CRUCIBLE_TEST_ASSERT(kTest, btf::record_at<btf::LineRecord>(functions, 0).is_none());

    // A header of 24 bytes holds no part of relocations.
    BtfBlob const short_blob = ext_bytes(ExtShape{.header_bytes = 24}, text, ids.task, ids.tgid);
    btf::ExtRecords const short_records = btf::ExtRecords::read(short_blob.view()).expect("a header of 24 bytes");
    CRUCIBLE_TEST_ASSERT(kTest, short_records.run_of(btf::ExtPart::relocations, names, ".text").is_none());
    CRUCIBLE_TEST_ASSERT(kTest, short_records.run_of(btf::ExtPart::functions, names, ".text").is_some());

    CRUCIBLE_TEST_ASSERT(kTest, is_ext_refused_with(ExtShape{.magic = 0x9FEB}, btf::ExtRefusal::bad_magic));
    CRUCIBLE_TEST_ASSERT(kTest, is_ext_refused_with(ExtShape{.version = 2}, btf::ExtRefusal::bad_version));
    CRUCIBLE_TEST_ASSERT(kTest, is_ext_refused_with(ExtShape{.header_bytes = 20}, btf::ExtRefusal::bad_header_size));
    CRUCIBLE_TEST_ASSERT(kTest,
                         is_ext_refused_with(ExtShape{.function_record_bytes = 4}, btf::ExtRefusal::bad_record_size));
    CRUCIBLE_TEST_ASSERT(kTest,
                         is_ext_refused_with(ExtShape{.function_count = 9}, btf::ExtRefusal::block_past_the_part));
    CRUCIBLE_TEST_ASSERT(kTest,
                         is_ext_refused_with(ExtShape{.function_bytes_cut = 2}, btf::ExtRefusal::block_past_the_part));
    BtfBlob const whole = ext_bytes(ExtShape{}, text, ids.task, ids.tgid);
    Bytes const cut = whole.view().window(0, 10).expect("the records hold ten bytes");
    CRUCIBLE_TEST_ASSERT(kTest, btf::ExtRecords::read(cut).is_err());
    ::fixy::check::pass(kTest, "  test_reads_the_records_of_programs: PASSED\n");
}

}  // namespace

namespace {

// The records of a target task of rungs structs.  Each struct holds two
// embedded members of the next one, and the last one holds last_member, or
// embeds the first struct again when last_member is empty.
[[nodiscard]] btf::TargetRecords ladder_records(std::uint32_t rungs, ::fixy::TextView last_member) noexcept {
    RecordsBuilder target{};
    std::uint32_t const integer = target.type(target.name("int"), btf::Kind::integer, 0, 4);
    target.word(kSigned32);
    std::uint32_t const first = integer + 1;
    for (std::uint32_t rung = 0; rung < rungs; ++rung) {
        bool const is_last = rung + 1 == rungs;
        std::uint32_t const name = rung == 0 ? target.name("task") : 0;
        if (is_last && last_member.size() != 0) {
            target.type(name, btf::Kind::structure, 1, 8);
            target.member(target.name(last_member), integer, 0);
            continue;
        }
        std::uint32_t const next = is_last ? first : first + rung + 1;
        target.type(name, btf::Kind::structure, 2, 8);
        target.member(0, next, 0);
        target.member(0, next, 32);
    }
    return target_of(target);
}

// A search that doubles at each level ends at the bound on its total steps,
// with a refusal of its own.  A bound on the depth alone does not end it: two
// embedded members at each of 64 levels are 2^64 steps.
void test_ends_the_search_of_a_cycle() {
    LocalIds ids{};
    btf::TypeRecords const local = records_of(local_records("task", ids));
    btf::CoreRelocation const pid = relocation_of(ids.task, ids.pid);
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(local, pid, ladder_records(1, ""), btf::CoreRefusal::search_too_long));
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(local, pid, ladder_records(3, ""), btf::CoreRefusal::search_too_long));

    // Ten levels are 2046 steps, inside the bound.  A field of the last level
    // resolves, and an absent field is absent and not a search too long.
    CRUCIBLE_TEST_ASSERT(kTest, offset_of(local, pid, ladder_records(10, "pid")).target == 0);
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(local, pid, ladder_records(10, "other"), btf::CoreRefusal::no_target));

    // One embedded member of its own type does not double, and the bound on
    // the depth ends its search.
    RecordsBuilder single{};
    single.type(single.name("task"), btf::Kind::structure, 1, 8);
    single.member(0, 1, 0);
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(local, pid, target_of(single), btf::CoreRefusal::search_too_long));

    // An embedded member whose type is a cycle of aliases is no struct.
    RecordsBuilder aliases{};
    aliases.type(aliases.name("task"), btf::Kind::structure, 1, 8);
    aliases.member(0, 2, 0);
    aliases.type(aliases.name("one"), btf::Kind::type_alias, 0, 3);
    aliases.type(aliases.name("two"), btf::Kind::type_alias, 0, 2);
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(local, pid, target_of(aliases), btf::CoreRefusal::no_target));
    ::fixy::check::pass(kTest, "  test_ends_the_search_of_a_cycle: PASSED\n");
}

// The text of the name at name of records, for a name of the tests.
[[nodiscard]] ::fixy::FixedText<64> name_text(btf::TypeRecords const& records, std::uint32_t name) noexcept {
    ::fixy::FixedText<64> text{};
    for (std::uint8_t const byte : records.name_bytes(name).expect("each type has a name in the strings")) {
        CRUCIBLE_TEST_ASSERT(kTest, text.append(::fixy::bit_cast<char>(byte)).is_ok());
    }
    return text;
}

// The order of the names finds what the walk of all types finds: the first type
// of a kind and a name, for a name with no flavor, with one and with two, for
// two types of one name, and for a name of underscores.  The candidates of a
// name are its types and the types of its flavors, in the order of their ids.
void test_finds_each_name_in_the_order() {
    RecordsBuilder builder{};
    ::fixy::FixedArray<::fixy::TextView, 12> const names{
        "task",      "task___v2", "task", "task___v2___v3", "",         "a_name_of_more_than_eight_characters",
        "___before", "after___",  "_",    "four____lines",  "task__v2", "a_name_of_more_than_eight_letters"};
    ::fixy::FixedArray<btf::Kind, 3> const kinds{btf::Kind::structure, btf::Kind::floating, btf::Kind::structure};
    for (btf::Kind const kind : kinds.view()) {
        for (::fixy::TextView const name : names.view())
            builder.type(builder.name(name), kind, 0, 4);
    }
    btf::TargetRecords const target = target_of(builder);
    btf::TypeRecords const& records = target.peek();
    for (std::uint32_t raw = 1; raw <= records.count(); ++raw) {
        btf::Type const type = records.type(btf::TypeId{raw}).expect("each id up to the count is a type");
        ::fixy::FixedText<64> const name = name_text(records, type.name);
        btf::TypeId const found = target.find(type.kind, name.view()).expect("the order holds each type");
        CRUCIBLE_TEST_ASSERT(kTest, found == records.find(type.kind, name.view()).expect("the walk finds it"));
        CRUCIBLE_TEST_ASSERT(kTest, target.find(btf::Kind::union_kind, name.view()).is_none());
    }
    ::fixy::FixedArray<::fixy::TextView, 4> const absent{"tas", "task_", "task___v3", "v2"};
    for (::fixy::TextView const name : absent.view()) {
        CRUCIBLE_TEST_ASSERT(kTest, target.find(btf::Kind::structure, name).is_none());
    }

    // The names of the ids 1, 2 and 3 of each kind are "task" before their
    // flavor.  The name of the id 4 is "task___v2" before its last flavor.
    std::uint32_t const task = records.type(btf::TypeId{1}).expect("the first type").name;
    ::fixy::FixedArray<std::uint32_t, 9> const expected{1, 2, 3, 13, 14, 15, 25, 26, 27};
    // A chain can hold types of other names, so the walk skips each other id.
    std::size_t position = 0;
    std::uint32_t before = 0;
    btf::TypeId candidate = target.first_candidate(records.name_bytes(task).expect("the name of the first type"));
    for (; candidate != btf::TypeId{0}; candidate = target.next_candidate(candidate)) {
        CRUCIBLE_TEST_ASSERT(kTest, candidate.raw() > before);
        before = candidate.raw();
        if (position < expected.size()
            && candidate.raw() == *expected.view().get(position).expect("the position is less than the count"))
            ++position;
    }
    CRUCIBLE_TEST_ASSERT(kTest, position == expected.size());
    CRUCIBLE_TEST_ASSERT(kTest, target.next_candidate(btf::TypeId{0}) == btf::TypeId{0});
    ::fixy::check::pass(kTest, "  test_finds_each_name_in_the_order: {} types\n", records.count());
}

// The count of the candidates of name in target, which are all in the order of
// their ids, and whether one of them is wanted.
struct CandidateWalk {
    std::uint32_t count = 0;
    bool has_wanted = false;
};
[[nodiscard]] CandidateWalk walk_candidates(btf::TargetRecords const& target, ::fixy::View<std::uint8_t const> name,
                                            btf::TypeId wanted) noexcept {
    CandidateWalk walk{};
    for (btf::TypeId id = target.first_candidate(name); id != btf::TypeId{0}; id = target.next_candidate(id)) {
        ++walk.count;
        walk.has_wanted = walk.has_wanted || id == wanted;
    }
    return walk;
}

// The walk of eight bytes at a time gives a name the chain that the walk of its
// bytes gives the part before its flavor.  The test makes a name and its flavor
// for each length from 1 to 40, with one underscore, with two and with three at
// each place of a word, and with the end of the strings at each place after the
// name.  The type of the plain name and the type of its flavor are candidates of
// the plain name.
void test_reads_each_length_of_a_name() {
    constexpr std::uint32_t kLongest = 40;
    ::fixy::FixedArray<::fixy::TextView, 5> const ends{"", "_x", "__x", "___x", "___v2___v3"};
    std::uint32_t names = 0;
    for (std::uint32_t length = 1; length <= kLongest; ++length) {
        ::fixy::FixedText<64> plain{};
        for (std::uint32_t place = 0; place < length; ++place)
            CRUCIBLE_TEST_ASSERT(kTest, plain.append(place % 7 == 3 ? '_' : 'n').is_ok());
        for (::fixy::TextView const end : ends.view()) {
            ::fixy::FixedText<64> name{};
            CRUCIBLE_TEST_ASSERT(kTest, name.append(plain.view()).is_ok() && name.append(end).is_ok());
            RecordsBuilder builder{};
            // The name of the last type ends the strings, so its last word crosses
            // their end.
            builder.type(builder.name("another_name_of_the_records"), btf::Kind::structure, 0, 4);
            builder.type(builder.name(plain.view()), btf::Kind::structure, 0, 4);
            builder.type(builder.name(name.view()), btf::Kind::structure, 0, 4);
            btf::TargetRecords const target = target_of(builder);
            btf::TypeRecords const& records = target.peek();
            for (std::uint32_t raw = 1; raw <= records.count(); ++raw) {
                ::fixy::FixedText<64> const text = name_text(records, records.name_of(btf::TypeId{raw}));
                CRUCIBLE_TEST_ASSERT(
                    kTest, target.find(btf::Kind::structure, text.view()).expect("the chains hold each type")
                               == records.find(btf::Kind::structure, text.view()).expect("the walk finds each type"));
            }
            // A name that ends with an underscore has no flavor of "___x", because the
            // byte before a flavor is no underscore.
            bool const has_flavor = end.size() > 3 && length % 7 != 4;
            if (has_flavor && end != ::fixy::TextView{"___v2___v3"}) {
                auto const bytes = records.name_bytes(records.name_of(btf::TypeId{2})).expect("the plain name");
                CRUCIBLE_TEST_ASSERT(kTest, walk_candidates(target, bytes, btf::TypeId{3}).has_wanted);
            }
            ++names;
        }
    }
    ::fixy::check::pass(kTest, "  test_reads_each_length_of_a_name: {} names\n", names);
}

// The types with no name are in a chain of their own, so no search of a name
// walks them, and the search of the empty name finds the first of its kind.
void test_keeps_the_types_with_no_name_apart() {
    constexpr std::uint32_t kUnnamed = 60;
    RecordsBuilder builder{};
    for (std::uint32_t type = 0; type < kUnnamed; ++type)
        builder.type(0, type % 2 == 0 ? btf::Kind::structure : btf::Kind::floating, 0, 4);
    builder.type(builder.name("task"), btf::Kind::structure, 0, 4);
    btf::TargetRecords const target = target_of(builder);
    btf::TypeRecords const& records = target.peek();
    btf::TypeId const task{kUnnamed + 1};
    auto const name = records.name_bytes(records.name_of(task)).expect("the name of the last type");
    CandidateWalk const named = walk_candidates(target, name, task);
    CRUCIBLE_TEST_ASSERT(kTest, named.count == 1 && named.has_wanted);
    CRUCIBLE_TEST_ASSERT(kTest, walk_candidates(target, ::fixy::View<std::uint8_t const>{}, task).count == kUnnamed);
    CRUCIBLE_TEST_ASSERT(kTest, target.find(btf::Kind::floating, "").expect("a type with no name") == btf::TypeId{2});
    CRUCIBLE_TEST_ASSERT(kTest, target.find(btf::Kind::union_kind, "").is_none());
    CRUCIBLE_TEST_ASSERT(kTest, records.name_of(btf::TypeId{0}) == 0
                                    && records.name_of(btf::TypeId{records.count() + 1}) == 0);
    ::fixy::check::pass(kTest, "  test_keeps_the_types_with_no_name_apart: PASSED\n");
}

// Only the last flavor of a local name goes.  The root "task___v2___v3" is a
// flavor of "task___v2", so the target "task___v2___v4" matches it, and the
// target "task___v2", which is a flavor of "task", does not.
void test_drops_only_the_last_flavor() {
    LocalIds ids{};
    btf::TypeRecords const local = records_of(local_records("task___v2___v3", ids));
    btf::CoreRelocation const pid = relocation_of(ids.task, ids.pid);
    auto const target_named = [](::fixy::TextView name) noexcept {
        LocalIds target_ids{};
        return target_of(local_records(name, target_ids));
    };
    CRUCIBLE_TEST_ASSERT(kTest, offset_of(local, pid, target_named("task___v2___v4")).target == 0);
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(local, pid, target_named("task___v2"), btf::CoreRefusal::no_target));
    ::fixy::check::pass(kTest, "  test_drops_only_the_last_flavor: PASSED\n");
}

// The characters of one long name, and the least count of types that share it
// and hold more bytes of names than the order reads.
inline constexpr std::uint32_t kSharedNameBytes = 1U << 16U;
inline constexpr std::uint32_t kSharingTypes = btf::kMostNameBytes / kSharedNameBytes + 1;

// The bytes of a type record with no record after it, of the records of the
// sharing types, of the strings (the zero, the name and its zero) and of all.
inline constexpr std::uint32_t kTypeBytes = 12;
inline constexpr std::uint32_t kSharingTypeBytes = kSharingTypes * kTypeBytes;
inline constexpr std::uint32_t kSharedStringBytes = kSharedNameBytes + 2;
inline constexpr std::size_t kSharedRecordBytes = sizeof(btf::Header) + kSharingTypeBytes + kSharedStringBytes;

// The bytes of the records of kSharingTypes floating types that share one name.
[[nodiscard]] ::fixy::HeapArray<std::uint8_t> shared_name_records() noexcept {
    ::fixy::HeapArray<std::uint8_t> bytes =
        ::fixy::try_mint_heap_array_zeroed<std::uint8_t>(allocation(), ::fixy::ElementCount{kSharedRecordBytes})
            .expect("the records of the test fit the memory");
    auto const write = [&bytes](std::size_t offset, std::uint32_t word) noexcept {
        for (std::size_t index = 0; index < sizeof(word); ++index)
            bytes.set(offset + index, ::fixy::wrapping_narrow<std::uint8_t>(word >> (8 * index)));
    };
    write(0, std::uint32_t{btf::kMagic} | (std::uint32_t{btf::kVersion} << 16U));
    write(4, sizeof(btf::Header));
    write(12, kSharingTypeBytes);
    write(16, kSharingTypeBytes);
    write(20, kSharedStringBytes);
    for (std::uint32_t type = 0; type < kSharingTypes; ++type) {
        std::size_t const at = sizeof(btf::Header) + std::size_t{type} * kTypeBytes;
        write(at, 1);
        write(at + 4, std::uint32_t{std::to_underlying(btf::Kind::floating)} << 24U);
        write(at + 8, 4);
    }
    for (std::uint32_t index = 0; index < kSharedNameBytes; ++index)
        bytes.set(sizeof(btf::Header) + kSharingTypeBytes + 1 + index, std::uint8_t{'n'});
    return bytes;
}

// Some thousand types that share one long name are small records with more bytes
// of names than the order reads.  Then the order refuses them, and it does not
// read each name.
void test_refuses_too_many_bytes_of_names() {
    ::fixy::HeapArray<std::uint8_t> const bytes = shared_name_records();
    btf::TypeRecords records = btf::TypeRecords::read(allocation(), bytes.view()).expect("the records are valid");
    CRUCIBLE_TEST_ASSERT(kTest, btf::TargetRecords::order(allocation(), std::move(records))
                                    .match([](btf::TargetRecords) noexcept { return false; },
                                           [](::foundation::os::Errno error) noexcept {
                                               return error == ::foundation::os::Errno::e2big;
                                           }));
    ::fixy::check::pass(kTest, "  test_refuses_too_many_bytes_of_names: {} types\n", kSharingTypes);
}

// Resolves each access of ids from the records local to the records target,
// and gives the count of the accesses that resolve.
[[nodiscard]] std::size_t resolve_each(btf::TypeRecords const& local, LocalIds const& ids,
                                       btf::TargetRecords const& target) noexcept {
    std::size_t resolved = 0;
    auto const resolve = [&](std::uint32_t root, std::uint32_t access) noexcept {
        static_cast<void>(btf::name_field(local, relocation_of(root, access)));
        if (btf::resolve_field_offset(local, relocation_of(root, access), target).is_ok()) ++resolved;
    };
    resolve(ids.task, ids.pid);
    resolve(ids.task, ids.second_tgid);
    resolve(ids.box, ids.third_item);
    resolve(ids.flags, ids.low);
    return resolved;
}

// A damaged word in the local records, in the target records and in the
// relocations gives a refusal or an answer, and each read ends inside the
// bytes.  Each cut of .BTF.ext gives a refusal.
void test_reads_damaged_relocations() {
    LocalIds ids{};
    RecordsBuilder local_builder = local_records("task", ids);
    std::uint32_t const text = local_builder.name(".text");
    BtfBlob const local_blob = local_builder.bytes();
    BtfBlob const target_blob = target_records().bytes();
    btf::TypeRecords const local = records_of(local_builder);
    btf::TargetRecords const target = target_of(target_records());
    std::size_t resolved = 0;
    std::size_t runs = 0;
    ::crucible::test::for_each_damaged_word(allocation(), local_blob.view(), [&](Bytes bytes) noexcept {
        ::fixy::Option<btf::TypeRecords> damaged = btf::TypeRecords::read(allocation(), bytes).ok();
        if (damaged.is_none()) return;
        ++runs;
        resolved += resolve_each(std::move(damaged).expect("the records were read"), ids, target);
    });
    ::crucible::test::for_each_damaged_word(allocation(), target_blob.view(), [&](Bytes bytes) noexcept {
        ::fixy::Option<btf::TypeRecords> damaged = btf::TypeRecords::read(allocation(), bytes).ok();
        if (damaged.is_none()) return;
        ++runs;
        resolved += resolve_each(local, ids, ordered(std::move(damaged).expect("the records were read")));
    });
    CRUCIBLE_TEST_ASSERT(kTest, runs != 0 && resolved != 0);

    BtfBlob const ext_blob = ext_bytes(ExtShape{}, text, ids.task, ids.tgid);
    ::crucible::test::for_each_cut(allocation(), ext_blob.view(), [](Bytes bytes) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, btf::ExtRecords::read(bytes).is_err());
    });
    std::size_t relocations = 0;
    ::crucible::test::for_each_damaged_word(allocation(), ext_blob.view(), [&](Bytes bytes) noexcept {
        ::fixy::Option<btf::ExtRecords> damaged = btf::ExtRecords::read(bytes).ok();
        if (damaged.is_none()) return;
        btf::ExtRecords const records = std::move(damaged).expect("the records were read");
        static_cast<void>(records.run_of(btf::ExtPart::functions, local, ".text"));
        static_cast<void>(records.run_of(btf::ExtPart::lines, local, ".text"));
        ::fixy::Option<btf::RecordRun> found = records.run_of(btf::ExtPart::relocations, local, ".text");
        if (found.is_none()) return;
        btf::RecordRun const run = std::move(found).expect("the run was found");
        for (std::uint32_t index = 0; index < run.count; ++index) {
            btf::CoreRelocation const relocation =
                btf::record_at<btf::CoreRelocation>(run, index).expect("the check of read bounds each run");
            static_cast<void>(btf::resolve_field_offset(local, relocation, target));
            ++relocations;
        }
    });
    CRUCIBLE_TEST_ASSERT(kTest, relocations != 0);
    ::fixy::check::pass(kTest, "  test_reads_damaged_relocations: {} records, {} offsets, {} relocations\n", runs,
                        resolved, relocations);
}

}  // namespace

int main() {
    test_resolves_moved_fields();
    test_finds_each_name_in_the_order();
    test_reads_each_length_of_a_name();
    test_keeps_the_types_with_no_name_apart();
    test_drops_only_the_last_flavor();
    test_refuses_too_many_bytes_of_names();
    test_ends_the_search_of_a_cycle();
    test_reads_damaged_relocations();
    test_matches_embedded_and_ambiguous_candidates();
    test_refuses_each_broken_relocation();
    test_patches_instructions();
    test_patches_the_size_of_an_access();
    test_fits_the_size_of_a_field();
    test_names_fields();
    test_reads_the_records_of_programs();
    ::fixy::check::pass(kTest, "test_os_btf_core: all PASSED\n");
    return 0;
}
