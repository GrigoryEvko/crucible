// The BTF reader of fixy/os/Btf.h and the layout compare of
// fixy/os/BtfLayout.h, on type records that the test builds.
//
// The built records hold one type of each kind that the reads decode: an
// integer, a struct, an alias, a const, an array, a pointer, a variable, a
// data section, an enumeration, a function prototype, a struct with a bit
// field and a union.  The test reads each record, its name, the records after
// it, the chain of an alias and the size of each type.  Each broken header,
// part and record gives its refusal, a cycle of aliases gives no size, and a
// size past 64 bits gives no size.  The layout compare finds no difference
// for a mirror of a struct, and the first difference for each broken mirror.
// The records of the embedded objects are the subject of
// test/test_bpf_mirror_btf.cpp.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Btf.h>
#include <fixy/os/BtfLayout.h>
#include <foundation/effects/Effect.h>

#include "../damaged_bytes.h"
#include "btf_records_builder.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace btf = ::fixy::btf;

using Bytes = ::fixy::View<std::uint8_t const>;

using Blob = ::crucible::test::BtfBlob;
using ::crucible::test::RecordsBuilder;

// The allocation capability of the reads.
[[nodiscard]] auto allocation() noexcept { return ::foundation::effects::testing::test().alloc; }

// The ids of the types of the full set of records.
struct Ids {
    std::uint32_t integer = 0;
    std::uint32_t pair = 0;
    std::uint32_t alias = 0;
    std::uint32_t constant = 0;
    std::uint32_t array = 0;
    std::uint32_t pointer = 0;
    std::uint32_t variable = 0;
    std::uint32_t section = 0;
    std::uint32_t colour = 0;
    std::uint32_t prototype = 0;
    std::uint32_t flags = 0;
    std::uint32_t either = 0;
};

// A builder with one type of each kind that the reads decode.
[[nodiscard]] RecordsBuilder full_records(Ids& ids) noexcept {
    RecordsBuilder builder{};
    ids.integer = builder.type(builder.name("int"), btf::Kind::integer, 0, 4);
    builder.word((1U << 24U) | 32U);
    ids.pair = builder.type(builder.name("pair"), btf::Kind::structure, 2, 8);
    builder.word(builder.name("first"));
    builder.word(ids.integer);
    builder.word(0);
    builder.word(builder.name("_second"));
    builder.word(ids.integer);
    builder.word(32);
    ids.alias = builder.type(builder.name("pair_t"), btf::Kind::type_alias, 0, ids.pair);
    ids.constant = builder.type(0, btf::Kind::const_kind, 0, ids.alias);
    ids.array = builder.type(0, btf::Kind::array, 0, 0);
    builder.word(ids.constant);
    builder.word(ids.integer);
    builder.word(3);
    ids.pointer = builder.type(0, btf::Kind::pointer, 0, ids.pair);
    ids.variable = builder.type(builder.name("counters"), btf::Kind::variable, 0, ids.array);
    builder.word(1);
    ids.section = builder.type(builder.name(".maps"), btf::Kind::data_section, 1, 24);
    builder.word(ids.variable);
    builder.word(0);
    builder.word(24);
    ids.colour = builder.type(builder.name("colour"), btf::Kind::enumeration, 2, 4);
    builder.word(builder.name("red"));
    builder.word(0);
    builder.word(builder.name("blue"));
    builder.word(7);
    ids.prototype = builder.type(0, btf::Kind::function_prototype, 1, ids.integer);
    builder.word(builder.name("count"));
    builder.word(ids.integer);
    ids.flags = builder.type(builder.name("flags"), btf::Kind::structure, 2, 4, 1);
    builder.word(builder.name("low"));
    builder.word(ids.integer);
    builder.word((3U << 24U) | 0U);
    builder.word(builder.name("high"));
    builder.word(ids.integer);
    builder.word((5U << 24U) | 3U);
    ids.either = builder.type(builder.name("either"), btf::Kind::union_kind, 2, 4);
    builder.word(builder.name("whole"));
    builder.word(ids.integer);
    builder.word(0);
    builder.word(builder.name("part"));
    builder.word(ids.integer);
    builder.word(0);
    return builder;
}

// The records of bytes.  A refusal ends the test.
[[nodiscard]] btf::TypeRecords records_of(Bytes bytes) noexcept {
    return btf::TypeRecords::read(allocation(), bytes).expect("the built records follow the format");
}

// True when the read of bytes gives refusal.
[[nodiscard]] bool is_refused_with(Bytes bytes, btf::BtfRefusal refusal) noexcept {
    return btf::TypeRecords::read(allocation(), bytes)
        .match([](btf::TypeRecords) noexcept { return false; },
               [refusal](btf::BtfRefusal found) noexcept { return found == refusal; });
}

// The type of id in records.  An id with no type ends the test.
[[nodiscard]] btf::Type type_of(btf::TypeRecords const& records, std::uint32_t id) noexcept {
    return records.type(btf::TypeId{id}).expect("the id names a built type");
}

// The size of the type of id, or the largest word for no value.
[[nodiscard]] std::uint64_t size_or_none(btf::TypeRecords const& records, std::uint32_t id) noexcept {
    return records.size_of(btf::TypeId{id}).value_or(~std::uint64_t{0});
}

// Each type reads back with its kind, its name and the records after it.
void test_reads_each_kind() {
    Ids ids{};
    Blob const blob = full_records(ids).bytes();
    btf::TypeRecords const records = records_of(blob.view());
    CRUCIBLE_TEST_ASSERT(kTest, records.count() == 12);
    CRUCIBLE_TEST_ASSERT(kTest, records.bytes().size() == blob.size());
    CRUCIBLE_TEST_ASSERT(kTest, records.type(btf::TypeId{0}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, records.type(btf::TypeId{13}).is_none());

    btf::Type const pair = type_of(records, ids.pair);
    CRUCIBLE_TEST_ASSERT(kTest, pair.kind == btf::Kind::structure && pair.record_count == 2 && pair.size_or_type == 8);
    CRUCIBLE_TEST_ASSERT(kTest, records.has_name(pair.name, "pair") && !records.has_name(pair.name, "pai"));
    btf::Member const first = records.member(pair, 0).expect("the pair holds its first member");
    btf::Member const second = records.member(pair, 1).expect("the pair holds its second member");
    CRUCIBLE_TEST_ASSERT(kTest, records.has_name(first.name, "first") && first.type == ids.integer);
    CRUCIBLE_TEST_ASSERT(kTest, btf::bit_offset_of(pair, first) == 0 && btf::bit_offset_of(pair, second) == 32);
    CRUCIBLE_TEST_ASSERT(kTest, records.member(pair, 2).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, records.array(pair).is_none());

    btf::ArrayRecord const array = records.array(type_of(records, ids.array)).expect("the array holds its record");
    CRUCIBLE_TEST_ASSERT(kTest, array.element == ids.constant && array.index == ids.integer && array.count == 3);
    btf::Type const variable = type_of(records, ids.variable);
    CRUCIBLE_TEST_ASSERT(kTest, records.variable(variable).expect("the variable holds its record").linkage == 1);
    CRUCIBLE_TEST_ASSERT(kTest, records.member(variable, 0).is_none());
    btf::SectionEntry const entry =
        records.section_entry(type_of(records, ids.section), 0).expect("the section holds its variable");
    CRUCIBLE_TEST_ASSERT(kTest, entry.type == ids.variable && entry.offset == 0 && entry.size == 24);
    CRUCIBLE_TEST_ASSERT(kTest, records.section_entry(type_of(records, ids.section), 1).is_none());
    btf::EnumValue const blue =
        records.enum_value(type_of(records, ids.colour), 1).expect("the enumeration holds blue");
    CRUCIBLE_TEST_ASSERT(kTest, records.has_name(blue.name, "blue") && blue.value == 7);
    btf::Parameter const count =
        records.parameter(type_of(records, ids.prototype), 0).expect("the prototype holds its parameter");
    CRUCIBLE_TEST_ASSERT(kTest, records.has_name(count.name, "count") && count.type == ids.integer);

    btf::Type const flags = type_of(records, ids.flags);
    btf::Member const high = records.member(flags, 1).expect("the flags hold their second member");
    CRUCIBLE_TEST_ASSERT(kTest, flags.has_kind_flag);
    CRUCIBLE_TEST_ASSERT(kTest, btf::bit_offset_of(flags, high) == 3 && btf::bit_field_size_of(flags, high) == 5);
    btf::Member const part =
        records.member(type_of(records, ids.either), 1).expect("the union holds its second member");
    CRUCIBLE_TEST_ASSERT(kTest, records.has_name(part.name, "part"));

    CRUCIBLE_TEST_ASSERT(kTest,
                         records.find(btf::Kind::structure, "pair").expect("the records hold pair").raw() == ids.pair);
    CRUCIBLE_TEST_ASSERT(kTest, records.find(btf::Kind::union_kind, "pair").is_none());
    CRUCIBLE_TEST_ASSERT(kTest, records.find(btf::Kind::structure, "pairs").is_none());
    ::fixy::check::pass(kTest, "  test_reads_each_kind: PASSED\n");
}

// A chain of an alias and a qualifier ends at its struct, and each type has
// the size of the format.
void test_follows_chains_and_sizes() {
    Ids ids{};
    Blob const blob = full_records(ids).bytes();
    btf::TypeRecords const records = records_of(blob.view());
    CRUCIBLE_TEST_ASSERT(kTest,
                         records.skip_qualifiers(btf::TypeId{ids.constant}).expect("the chain ends").raw() == ids.pair);
    CRUCIBLE_TEST_ASSERT(kTest,
                         records.skip_qualifiers(btf::TypeId{ids.pair}).expect("a struct ends").raw() == ids.pair);
    CRUCIBLE_TEST_ASSERT(kTest, records.skip_qualifiers(btf::TypeId{0}).expect("void ends").raw() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, records.skip_qualifiers(btf::TypeId{13}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, size_or_none(records, ids.integer) == 4);
    CRUCIBLE_TEST_ASSERT(kTest, size_or_none(records, ids.pair) == 8);
    CRUCIBLE_TEST_ASSERT(kTest, size_or_none(records, ids.alias) == 8);
    CRUCIBLE_TEST_ASSERT(kTest, size_or_none(records, ids.constant) == 8);
    CRUCIBLE_TEST_ASSERT(kTest, size_or_none(records, ids.array) == 24);
    CRUCIBLE_TEST_ASSERT(kTest, size_or_none(records, ids.pointer) == 8);
    CRUCIBLE_TEST_ASSERT(kTest, size_or_none(records, ids.colour) == 4);
    CRUCIBLE_TEST_ASSERT(kTest, records.size_of(btf::TypeId{ids.variable}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, records.size_of(btf::TypeId{ids.prototype}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, records.size_of(btf::TypeId{0}).is_none());

    // Two aliases that name each other, and an array of arrays whose size
    // passes 64 bits.
    RecordsBuilder loop{};
    loop.type(loop.name("one"), btf::Kind::type_alias, 0, 2);
    loop.type(loop.name("two"), btf::Kind::type_alias, 0, 1);
    std::uint32_t const big = loop.type(loop.name("big"), btf::Kind::structure, 0, 0xFFFFFFFFU);
    std::uint32_t const inner = loop.type(0, btf::Kind::array, 0, 0);
    loop.word(big);
    loop.word(big);
    loop.word(0xFFFFFFFFU);
    std::uint32_t const outer = loop.type(0, btf::Kind::array, 0, 0);
    loop.word(inner);
    loop.word(big);
    loop.word(0xFFFFFFFFU);
    Blob const loop_blob = loop.bytes();
    btf::TypeRecords const looped = records_of(loop_blob.view());
    CRUCIBLE_TEST_ASSERT(kTest, looped.skip_qualifiers(btf::TypeId{1}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, looped.size_of(btf::TypeId{2}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, size_or_none(looped, inner) == 0xFFFFFFFFULL * 0xFFFFFFFFULL);
    CRUCIBLE_TEST_ASSERT(kTest, looped.size_of(btf::TypeId{outer}).is_none());

    // A chain of kMostChainSteps types with its struct ends at the struct, and
    // a chain of one alias more gives no value.
    RecordsBuilder chain{};
    chain.type(chain.name("end"), btf::Kind::structure, 0, 4);
    for (std::uint32_t id = 2; id <= btf::kMostChainSteps + 1; ++id) {
        chain.type(chain.name("a"), btf::Kind::type_alias, 0, id - 1);
    }
    Blob const chain_blob = chain.bytes();
    btf::TypeRecords const chained = records_of(chain_blob.view());
    btf::TypeId const last_inside{btf::kMostChainSteps};
    btf::TypeId const first_past{btf::kMostChainSteps + 1};
    CRUCIBLE_TEST_ASSERT(kTest, chained.skip_qualifiers(last_inside).expect("the chain ends").raw() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, size_or_none(chained, last_inside.raw()) == 4);
    CRUCIBLE_TEST_ASSERT(kTest, chained.skip_qualifiers(first_past).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, chained.size_of(first_past).is_none());
    ::fixy::check::pass(kTest, "  test_follows_chains_and_sizes: PASSED\n");
}

// Reads each record, each name, each chain and each layout of records, and
// gives the count of the reads that gave a value.
[[nodiscard]] std::size_t read_everything(btf::TypeRecords const& records) noexcept {
    std::size_t values = 0;
    auto const count_value = [&values](bool has_value) noexcept { values += has_value ? 1U : 0U; };
    // The ids go one past the table.
    for (std::uint32_t id = 0; id <= records.count() + 1; ++id) {
        btf::TypeId const type_id{id};
        count_value(records.skip_qualifiers(type_id).is_some());
        count_value(records.size_of(type_id).is_some());
        count_value(btf::find_layout_difference<Ids>(records, type_id).is_some());
        ::fixy::Option<btf::Type> found = records.type(type_id);
        if (found.is_none()) continue;
        btf::Type const type = std::move(found).expect("the record was read");
        count_value(records.name_bytes(type.name).is_some());
        count_value(records.has_name(type.name, "pair") || records.has_name_prefix(type.name, "p"));
        count_value(records.array(type).is_some() || records.variable(type).is_some());
        count_value(records.integer_encoding(type).is_some());
        // The indexes go one past the records of the type.
        for (std::uint32_t index = 0; index <= type.record_count; ++index) {
            count_value(records.member(type, index).is_some());
            count_value(records.section_entry(type, index).is_some());
            count_value(records.enum_value(type, index).is_some());
            count_value(records.parameter(type, index).is_some());
        }
    }
    count_value(records.find(btf::Kind::structure, "absent").is_some());
    return values;
}

// Each cut of the records gives a refusal.  Records with one damaged word give
// a refusal, or records whose each read ends inside the bytes.
void test_reads_damaged_records() {
    Ids ids{};
    Blob const blob = full_records(ids).bytes();
    std::size_t cuts = 0;
    ::crucible::test::for_each_cut(allocation(), blob.view(), [&cuts](Bytes bytes) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, btf::TypeRecords::read(allocation(), bytes).is_err());
        ++cuts;
    });
    std::size_t refused = 0;
    std::size_t accepted = 0;
    std::size_t values = 0;
    ::crucible::test::for_each_damaged_word(allocation(), blob.view(),
                                            [&refused, &accepted, &values](Bytes bytes) noexcept {
                                                btf::TypeRecords::read(allocation(), bytes)
                                                    .match(
                                                        [&accepted, &values](btf::TypeRecords records) noexcept {
                                                            ++accepted;
                                                            values += read_everything(records);
                                                        },
                                                        [&refused](btf::BtfRefusal) noexcept { ++refused; });
                                            });
    // The sweep reaches both arms, so it reads damaged records and not only
    // refuses them.
    CRUCIBLE_TEST_ASSERT(kTest, cuts == blob.size() && refused != 0 && accepted != 0 && values != 0);
    ::fixy::check::pass(kTest, "  test_reads_damaged_records: {} cuts, {} words refused, {} words read\n", cuts,
                        refused, accepted);
}

// True when the read of the bytes of builder with header, with the last cut
// bytes cut, gives refusal.
[[nodiscard]] bool is_refused_with(RecordsBuilder const& builder, btf::Header const& header, std::size_t cut,
                                   btf::BtfRefusal refusal) noexcept {
    Blob const blob = builder.bytes(header, cut);
    return is_refused_with(blob.view(), refusal);
}

// True when the read of the bytes of builder gives refusal.
[[nodiscard]] bool is_refused_with(RecordsBuilder const& builder, btf::BtfRefusal refusal) noexcept {
    return is_refused_with(builder, builder.header(), 0, refusal);
}

// Each broken header, part and record gives the refusal of its rule.
void test_refuses_each_broken_rule() {
    Ids ids{};
    RecordsBuilder const builder = full_records(ids);
    btf::Header const good = builder.header();
    std::size_t const whole = builder.bytes().size();
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(builder, good, whole - 23, btf::BtfRefusal::header_past_the_bytes));
    btf::Header magic = good;
    magic.magic = 0x9FEB;
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(builder, magic, 0, btf::BtfRefusal::bad_magic));
    btf::Header version = good;
    version.version = 2;
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(builder, version, 0, btf::BtfRefusal::bad_version));
    btf::Header small = good;
    small.header_bytes = 20;
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(builder, small, 0, btf::BtfRefusal::bad_header_size));
    btf::Header large = good;
    large.header_bytes = 4096;
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(builder, large, 0, btf::BtfRefusal::bad_header_size));
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(builder, good, 1, btf::BtfRefusal::part_past_the_bytes));
    btf::Header overlap = good;
    overlap.string_offset = good.type_bytes - 4;
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(builder, overlap, 0, btf::BtfRefusal::parts_overlap));
    btf::Header no_first_zero = good;
    no_first_zero.string_offset += 1;
    no_first_zero.string_bytes -= 1;
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(builder, no_first_zero, 0, btf::BtfRefusal::strings_without_zero));
    RecordsBuilder no_last_zero = full_records(ids);
    no_last_zero.end_strings_with('x');
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(no_last_zero, btf::BtfRefusal::strings_without_zero));
    btf::Header cut_type = good;
    cut_type.type_bytes -= 4;
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(builder, cut_type, 0, btf::BtfRefusal::record_past_the_types));

    RecordsBuilder unknown{};
    unknown.type(0, btf::Kind::integer, 0, 4);
    unknown.word(32);
    unknown.raw_type(0, 20, 0, 0);
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(unknown, btf::BtfRefusal::unknown_kind));
    RecordsBuilder no_kind{};
    no_kind.raw_type(0, 0, 0, 0);
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(no_kind, btf::BtfRefusal::unknown_kind));
    RecordsBuilder long_struct{};
    long_struct.type(0, btf::Kind::structure, 3, 8);
    long_struct.word(0);
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(long_struct, btf::BtfRefusal::record_past_the_types));
    ::fixy::check::pass(kTest, "  test_refuses_each_broken_rule: PASSED\n");
}

// The mirrors of the built struct pair: one with its layout, and one for each
// part of a layout that can differ.
struct Pair {
    std::int32_t first = 0;
    std::int32_t second = 0;
};
struct WideSecond {
    std::int32_t first = 0;
    std::int32_t pad = 0;
    std::int64_t second = 0;
};
struct OtherName {
    std::int32_t first = 0;
    std::int32_t later = 0;
};
struct Swapped {
    std::int32_t second = 0;
    std::int32_t first = 0;
};
struct HalfSecond {
    std::int32_t first = 0;
    std::int16_t second = 0;
    std::int16_t pad = 0;
};
struct OneWord {
    std::int64_t first = 0;
};

// The part of the first difference between the type of id and Mirror, or
// kind for no difference, which the struct pair never gives.
template <class Mirror>
[[nodiscard]] bool differs_at(btf::TypeRecords const& records, std::uint32_t id, btf::LayoutPart part) noexcept {
    return btf::find_layout_difference<Mirror>(records, btf::TypeId{id})
        .match([part](btf::LayoutDifference difference) noexcept { return difference.part == part; },
               [] noexcept { return false; });
}

// The layout compare finds no difference for the mirror of a struct, and the
// first difference for each broken mirror.
void test_compares_layouts() {
    Ids ids{};
    Blob const blob = full_records(ids).bytes();
    btf::TypeRecords const records = records_of(blob.view());
    CRUCIBLE_TEST_ASSERT(kTest, btf::find_layout_difference<Pair>(records, btf::TypeId{ids.pair}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, differs_at<Pair>(records, ids.alias, btf::LayoutPart::kind));
    CRUCIBLE_TEST_ASSERT(kTest, differs_at<Pair>(records, 0, btf::LayoutPart::kind));
    CRUCIBLE_TEST_ASSERT(kTest, differs_at<WideSecond>(records, ids.pair, btf::LayoutPart::size));
    CRUCIBLE_TEST_ASSERT(kTest, differs_at<OtherName>(records, ids.pair, btf::LayoutPart::member_name));
    CRUCIBLE_TEST_ASSERT(kTest, differs_at<Swapped>(records, ids.pair, btf::LayoutPart::member_name));
    CRUCIBLE_TEST_ASSERT(kTest, differs_at<HalfSecond>(records, ids.pair, btf::LayoutPart::member_size));
    CRUCIBLE_TEST_ASSERT(kTest, differs_at<OneWord>(records, ids.pair, btf::LayoutPart::member_size));
    CRUCIBLE_TEST_ASSERT(kTest, differs_at<Pair>(records, ids.flags, btf::LayoutPart::size));
    ::fixy::check::pass(kTest, "  test_compares_layouts: PASSED\n");
}

// The records describe a class by its layout and an integer by its size and
// its sign, also through an alias and a qualifier.  The integer of the records
// is a signed one of 4 bytes.
void test_describes_types() {
    Ids ids{};
    Blob const blob = full_records(ids).bytes();
    btf::TypeRecords const records = records_of(blob.view());
    CRUCIBLE_TEST_ASSERT(kTest, btf::describes_type<Pair>(records, btf::TypeId{ids.pair}));
    CRUCIBLE_TEST_ASSERT(kTest, btf::describes_type<Pair>(records, btf::TypeId{ids.alias}));
    CRUCIBLE_TEST_ASSERT(kTest, btf::describes_type<Pair>(records, btf::TypeId{ids.constant}));
    CRUCIBLE_TEST_ASSERT(kTest, !btf::describes_type<Swapped>(records, btf::TypeId{ids.constant}));
    CRUCIBLE_TEST_ASSERT(kTest, btf::describes_type<std::int32_t>(records, btf::TypeId{ids.integer}));
    CRUCIBLE_TEST_ASSERT(kTest, !btf::describes_type<std::uint32_t>(records, btf::TypeId{ids.integer}));
    CRUCIBLE_TEST_ASSERT(kTest, !btf::describes_type<std::int64_t>(records, btf::TypeId{ids.integer}));
    CRUCIBLE_TEST_ASSERT(kTest, !btf::describes_type<std::int32_t>(records, btf::TypeId{ids.pointer}));
    CRUCIBLE_TEST_ASSERT(kTest, !btf::describes_type<std::int32_t>(records, btf::TypeId{ids.pair}));
    CRUCIBLE_TEST_ASSERT(kTest, !btf::describes_type<std::int32_t>(records, btf::TypeId{0}));
    ::fixy::check::pass(kTest, "  test_describes_types: PASSED\n");
}

// The corrections of a load change the words of one record and no other
// byte, and a correction that does not fit changes no byte.
void test_corrects_a_section_and_a_variable() {
    Ids ids{};
    Blob const blob = full_records(ids).bytes();
    btf::TypeRecords records = records_of(blob.view());
    ::fixy::FixedArray<btf::SectionEntry, 1> const entries{
        btf::SectionEntry{.type = ids.variable, .offset = 64, .size = 48}};
    CRUCIBLE_TEST_ASSERT(kTest, records.set_section(btf::TypeId{ids.section}, 112, entries.view()));
    btf::Type const section = type_of(records, ids.section);
    CRUCIBLE_TEST_ASSERT(kTest, section.kind == btf::Kind::data_section && section.record_count == 1);
    CRUCIBLE_TEST_ASSERT(kTest, section.size_or_type == 112 && records.has_name(section.name, ".maps"));
    btf::SectionEntry const entry = records.section_entry(section, 0).expect("the section holds its variable");
    CRUCIBLE_TEST_ASSERT(kTest, entry.type == ids.variable && entry.offset == 64 && entry.size == 48);

    CRUCIBLE_TEST_ASSERT(kTest, records.set_global_variable(btf::TypeId{ids.variable}, btf::TypeId{ids.integer}));
    btf::Type const variable = type_of(records, ids.variable);
    CRUCIBLE_TEST_ASSERT(kTest, variable.size_or_type == ids.integer && records.has_name(variable.name, "counters"));
    CRUCIBLE_TEST_ASSERT(kTest, records.variable(variable).expect("the variable holds its record").linkage == 1);

    // The words that changed: the size of the section, the offset and the
    // size of its entry, and the type of the variable.  The low byte of each
    // holds the whole change, and the linkage was global before.
    std::size_t changed = 0;
    for (std::size_t position = 0; position < blob.size(); ++position)
        changed += *records.bytes().get(position).expect("the records keep their size")
                        != *blob.view().get(position).expect("the position is inside the records")
                     ? 1U
                     : 0U;
    CRUCIBLE_TEST_ASSERT(kTest, changed == 4);

    // The corrected bytes still follow the format.
    btf::TypeRecords again = records_of(records.bytes());
    CRUCIBLE_TEST_ASSERT(kTest, again.count() == records.count());

    // A type of another kind, a count that differs and an id with no type.
    CRUCIBLE_TEST_ASSERT(kTest, !again.set_section(btf::TypeId{ids.pair}, 1, entries.view()));
    CRUCIBLE_TEST_ASSERT(kTest, !again.set_section(btf::TypeId{ids.section}, 1, {}));
    CRUCIBLE_TEST_ASSERT(kTest, !again.set_section(btf::TypeId{0}, 1, entries.view()));
    CRUCIBLE_TEST_ASSERT(kTest, !again.set_global_variable(btf::TypeId{ids.section}, btf::TypeId{ids.integer}));
    CRUCIBLE_TEST_ASSERT(kTest, !again.set_global_variable(btf::TypeId{99}, btf::TypeId{ids.integer}));
    CRUCIBLE_TEST_ASSERT(kTest, type_of(again, ids.section).size_or_type == 112);
    ::fixy::check::pass(kTest, "  test_corrects_a_section_and_a_variable: PASSED\n");
}

}  // namespace

int main() {
    test_reads_each_kind();
    test_corrects_a_section_and_a_variable();
    test_follows_chains_and_sizes();
    test_refuses_each_broken_rule();
    test_compares_layouts();
    test_describes_types();
    test_reads_damaged_records();
    ::fixy::check::pass(kTest, "test_os_btf: all PASSED\n");
    return 0;
}
