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

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace btf = ::fixy::btf;

using Bytes = ::fixy::View<std::uint8_t const>;

// The most bytes of a built part.
inline constexpr std::size_t kMostPartBytes = 1024;
using Part = ::fixy::FixedList<std::uint8_t, kMostPartBytes>;
using Blob = ::fixy::FixedList<std::uint8_t, 3 * kMostPartBytes>;

// The allocation capability of the reads.
[[nodiscard]] auto allocation() noexcept { return ::foundation::effects::testing::test().alloc; }

// Appends byte to part.  A part past its room ends the test.
template <std::size_t Room>
void push(::fixy::FixedList<std::uint8_t, Room>& part, std::uint8_t byte) noexcept {
    if (part.append(byte).is_err()) ::fixy::fatal("a built part of the test holds at most its room");
}

// Appends the four bytes of word to part, low byte first.
template <std::size_t Room>
void push_word(::fixy::FixedList<std::uint8_t, Room>& part, std::uint32_t word) noexcept {
    for (std::uint32_t shift = 0; shift < 32; shift += 8)
        push(part, ::fixy::wrapping_narrow<std::uint8_t>(word >> shift));
}

// A builder of type records: the type part, the string part, and the header
// that the bytes of the records start with.
class RecordsBuilder {
public:
    RecordsBuilder() noexcept { push(strings_, 0); }

    // Appends a type record, and gives the id of the type.
    std::uint32_t type(std::uint32_t name, btf::Kind kind, std::uint16_t count, std::uint32_t size_or_type,
                       std::uint32_t kind_flag = 0) noexcept {
        return raw_type(name, std::to_underlying(kind), count, size_or_type, kind_flag);
    }

    // Appends a type record of the kind word kind, which can name no kind of
    // the format, and gives the id of the type.
    std::uint32_t raw_type(std::uint32_t name, std::uint32_t kind, std::uint16_t count, std::uint32_t size_or_type,
                           std::uint32_t kind_flag = 0) noexcept {
        push_word(types_, name);
        push_word(types_, (kind_flag << 31U) | (kind << 24U) | std::uint32_t{count});
        push_word(types_, size_or_type);
        return ++count_;
    }

    // Appends a word of the records after a type record.
    void word(std::uint32_t value) noexcept { push_word(types_, value); }

    // Appends text and its zero to the string part, and gives its offset.
    std::uint32_t name(::fixy::TextView text) noexcept {
        auto const offset = ::fixy::wrapping_narrow<std::uint32_t>(strings_.size());
        for (char const character : text)
            push(strings_, ::fixy::bit_cast<std::uint8_t>(character));
        push(strings_, 0);
        return offset;
    }

    // The header of the records as the builder lays them out.
    [[nodiscard]] btf::Header header() const noexcept {
        auto const type_bytes = ::fixy::wrapping_narrow<std::uint32_t>(types_.size());
        return btf::Header{.magic = btf::kMagic,
                           .version = btf::kVersion,
                           .flags = 0,
                           .header_bytes = sizeof(btf::Header),
                           .type_offset = 0,
                           .type_bytes = type_bytes,
                           .string_offset = type_bytes,
                           .string_bytes = ::fixy::wrapping_narrow<std::uint32_t>(strings_.size())};
    }

    // The bytes of the records with header, and the cut of the last cut bytes.
    [[nodiscard]] Blob bytes(btf::Header const& header, std::size_t cut = 0) const noexcept {
        Blob blob{};
        push(blob, ::fixy::wrapping_narrow<std::uint8_t>(header.magic));
        push(blob, ::fixy::wrapping_narrow<std::uint8_t>(header.magic >> 8U));
        push(blob, header.version);
        push(blob, header.flags);
        push_word(blob, header.header_bytes);
        push_word(blob, header.type_offset);
        push_word(blob, header.type_bytes);
        push_word(blob, header.string_offset);
        push_word(blob, header.string_bytes);
        for (std::uint8_t const byte : types_.view())
            push(blob, byte);
        for (std::uint8_t const byte : strings_.view())
            push(blob, byte);
        Blob cut_blob{};
        std::size_t const keep = blob.size() - cut;
        std::size_t index = 0;
        for (std::uint8_t const byte : blob.view()) {
            if (index++ < keep) push(cut_blob, byte);
        }
        return cut_blob;
    }

    // The bytes of the records with the header of the builder.
    [[nodiscard]] Blob bytes() const noexcept { return bytes(header()); }

    // Writes the last string byte with byte.
    void end_strings_with(std::uint8_t byte) noexcept {
        Part changed{};
        std::size_t index = 0;
        for (std::uint8_t const old : strings_.view()) {
            push(changed, ++index == strings_.size() ? byte : old);
        }
        strings_ = changed;
    }

private:
    Part types_{};
    Part strings_{};
    std::uint32_t count_ = 0;
};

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

}  // namespace

int main() {
    test_reads_each_kind();
    test_follows_chains_and_sizes();
    test_refuses_each_broken_rule();
    test_compares_layouts();
    ::fixy::check::pass(kTest, "test_os_btf: all PASSED\n");
    return 0;
}
