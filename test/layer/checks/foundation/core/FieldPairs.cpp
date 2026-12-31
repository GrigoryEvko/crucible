// The compile-time checks of foundation/core/FieldPairs.h.

#include <foundation/core/FieldPairs.h>

#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Index.h>
#include <foundation/core/Scalar.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::field_pairs_self_test {

enum class Level : std::uint8_t {
    low = 1,
    high = 2
};

struct Counts {
    std::uint16_t inputs = 0;
    std::uint16_t outputs = 0;
};

class Op {
    [[= local_part{}]] std::uint64_t address_ = 77;

public:
    Level level = Level::low;
    [[= pad_part{}]] std::uint8_t pad = 0;
    bool is_leaf = false;

    [[nodiscard]] constexpr std::uint64_t address() const noexcept { return address_; }
};

// The fields of an op and of its counts, in another order than those classes have.
struct Record {
    std::uint16_t inputs = 0;
    std::uint16_t outputs = 0;
    bool is_leaf = false;
    std::uint8_t level = 0;
};

struct WriteRule {
    [[nodiscard]] constexpr std::uint8_t operator()(Level level, std::type_identity<std::uint8_t>) const noexcept {
        return static_cast<std::uint8_t>(level);
    }
};

// A level comes only from the byte of an enumerator.
struct ReadRule {
    [[nodiscard]] constexpr Option<Level> operator()(std::uint8_t byte, std::type_identity<Level>) const noexcept {
        return enum_from<Level>(byte);
    }
};

struct RuleWithState {
    std::uint8_t kept = 0;
};

static_assert(FieldRule<WriteRule> && FieldRule<ReadRule> && !FieldRule<RuleWithState>);

// A C array has no copy by assignment, so a pair takes none.  A pair of two types takes
// only the answers that its door names, so gather_fields takes no Option.
static_assert(is_plain_field_<std::uint32_t> && !is_plain_field_<std::uint32_t[4]>);
static_assert(takes_pair_<std::uint8_t, WriteRule, Level, std::uint8_t>());
static_assert(!takes_pair_<Level, ReadRule, std::uint8_t, Level>());
static_assert(takes_pair_<Level, ReadRule, std::uint8_t, Level, Option<Level>>());

// A rule takes the type of the field itself, as a value, as a const reference and through
// a template with a constraint or with a deduced answer.
struct Word {
    std::uint8_t byte = 5;

    [[nodiscard]] constexpr std::uint8_t bits() const noexcept { return byte; }
};
struct WiderWord : Word {
    std::uint8_t more = 6;
};
struct ReferenceRule {
    [[nodiscard]] constexpr std::uint8_t operator()(Word const& word, std::type_identity<std::uint8_t>) const noexcept {
        return word.bits();
    }
};
struct TemplateRule {
    template <class T>
        requires requires(T const& word) { word.bits(); }
    [[nodiscard]] constexpr auto operator()(T const& word, std::type_identity<std::uint8_t>) const noexcept {
        return word.bits();
    }
};
struct ThrowingRule {
    [[nodiscard]] constexpr std::uint8_t operator()(Word word, std::type_identity<std::uint8_t>) const {
        return word.bits();
    }
};
static_assert(takes_pair_<std::uint8_t, ReferenceRule, Word, std::uint8_t>());
static_assert(takes_pair_<std::uint8_t, TemplateRule, Word, std::uint8_t>());
static_assert(!takes_pair_<std::uint8_t, ThrowingRule, Word, std::uint8_t>());

// A rule for a base class would lose the own field of a derived class, and a rule for a
// byte would cut a wider integer.  The template takes the derived class itself.
static_assert(!takes_pair_<std::uint8_t, ReferenceRule, WiderWord, std::uint8_t>());
static_assert(takes_pair_<std::uint8_t, TemplateRule, WiderWord, std::uint8_t>());
static_assert(!takes_pair_<Level, ReadRule, std::uint32_t, Level, Option<Level>>());
static_assert(!takes_pair_<Level, ReadRule, bool, Level, Option<Level>>());

[[nodiscard]] consteval Op make_op() {
    Op op{};
    op.level = Level::high;
    op.is_leaf = true;
    return op;
}
constexpr Op kOp = make_op();
constexpr Counts kCounts{.inputs = 3, .outputs = 1};

// Each field of the record comes from the source that has its name.
constexpr Record kRecord = gather_fields<Record, WriteRule>(kOp, kCounts);
static_assert(kRecord.inputs == 3 && kRecord.outputs == 1 && kRecord.is_leaf && kRecord.level == 2);

// The record gives each field back, and the part with a mark stays as it was.
[[nodiscard]] consteval bool gives_each_field_back() {
    Op op{};
    Counts counts{};
    bool const is_taken = scatter_fields<ReadRule>(kRecord, op, counts);
    return is_taken && op.level == Level::high && op.is_leaf && op.address() == 77 && counts.inputs == 3
        && counts.outputs == 1;
}
static_assert(gives_each_field_back());

// A value that the rule refuses gives false, and its target keeps its value.
[[nodiscard]] consteval bool refuses_a_level_of_no_name() {
    Record record = kRecord;
    record.level = 3;
    Op op{};
    Counts counts{};
    return !scatter_fields<ReadRule>(record, op, counts) && op.level == Level::low;
}
static_assert(refuses_a_level_of_no_name());

// A class with a base at two depths, a pad on each side and two fields that take no
// assignment: the const kind, and a counter that only its own door writes.
struct Counter {
    std::uint32_t value = 0;

    constexpr Counter() noexcept = default;
    constexpr Counter(Counter const&) noexcept = default;
    Counter& operator=(Counter const&) = delete("a counter only advances");
    ~Counter() = default;
};
struct Root {
    std::uint8_t const kind = 7;
    [[= pad_part{}]] std::uint8_t pad = 0;
    std::uint16_t depth = 0;
};
struct Middle : Root {
    std::uint32_t hash = 0;
};
struct Leaf : Middle {
    Counter variant{};
    [[= local_part{}]] std::uint64_t address = 5;
};
struct LeafRecord {
    std::uint32_t variant = 0;
    std::uint8_t kind = 0;
    [[= pad_part{}]] std::uint8_t pad = 0;
    std::uint16_t depth = 0;
    std::uint32_t hash = 0;
};
struct LeafToRecord {
    [[nodiscard]] constexpr std::uint32_t operator()(Counter const& counter,
                                                     std::type_identity<std::uint32_t>) const noexcept {
        return counter.value;
    }
};
struct LeafFromRecord {
    [[nodiscard]] constexpr bool operator()(std::uint8_t stored, std::uint8_t const& own) const noexcept {
        return stored == own;
    }
    [[nodiscard]] constexpr bool operator()(std::uint32_t stored, Counter& counter) const noexcept {
        counter.value = stored;
        return true;
    }
};

// The pairs of the fields of the bases come first, the deepest base before the others,
// and a field with a mark is in no pair.
static_assert(public_field_count_(^^Leaf) == 6);
static_assert(field_pairs_v_<void, Leaf, LeafRecord>.count == 4);
static_assert(field_pairs_v_<void, Leaf, LeafRecord>.fields[0] == ^^Root::kind);
static_assert(field_pairs_v_<void, Leaf, LeafRecord>.fields[1] == ^^Root::depth);
static_assert(field_pairs_v_<void, Leaf, LeafRecord>.fields[2] == ^^Middle::hash);
static_assert(field_pairs_v_<void, Leaf, LeafRecord>.fields[3] == ^^Leaf::variant);
static_assert(field_pairs_v_<void, Leaf, LeafRecord>.partners[3] == ^^LeafRecord::variant);

[[nodiscard]] consteval bool pairs_the_fields_of_each_base() {
    Leaf leaf{};
    leaf.depth = 3;
    leaf.hash = 9;
    leaf.variant.value = 4;
    LeafRecord const record = gather_fields<LeafRecord, LeafToRecord>(leaf);
    Leaf read{};
    bool const is_taken = scatter_fields<LeafFromRecord>(record, read);
    return is_taken && record.kind == 7 && read.depth == 3 && read.hash == 9 && read.variant.value == 4
        && read.address == 5;
}
static_assert(pairs_the_fields_of_each_base());

// The check of the pairs alone takes a class of names that no conversion fills: the types
// of a pair can differ, and it asks no rule for a call.
struct LeafNames {
    bool kind = false;
    bool depth = false;
    bool hash = false;
};
struct LeafNamesRule {
    using left_out = LeftOut<^^Leaf::variant, ^^Leaf::address, ^^Root::pad>;
};
static_assert(pairs_each_field<LeafNames, LeafNamesRule, Leaf>());

// A field of the list and a pad part are out of the pairs, and each other field is in one.
static_assert(keeps_field_out<LeafNamesRule>(^^Leaf::variant) && keeps_field_out<LeafNamesRule>(^^Leaf::address));
static_assert(keeps_field_out<LeafNamesRule>(^^Root::pad) && !keeps_field_out<LeafNamesRule>(^^Root::depth));
static_assert(keeps_field_out<LeafToRecord>(^^Leaf::address) && !keeps_field_out<LeafToRecord>(^^Leaf::variant));

// The doors of one public field read and write the value of the field.  A field of a base class,
// a field of another class and a bit-field are no such field.  The fixtures neg_core_public_field_*
// hold the other refusals.
struct HoldsBits {
    std::uint32_t low : 4 = 0;
};
static_assert(PublicFieldOf<Leaf, ^^Leaf::variant> && !PublicFieldOf<Leaf, ^^Root::depth>);
static_assert(!PublicFieldOf<Leaf, ^^LeafRecord::depth> && !PublicFieldOf<HoldsBits, ^^HoldsBits::low>);
static_assert(std::is_same_v<decltype(read_public_field<^^Counts::inputs>(kCounts)), std::uint16_t>);
static_assert(read_public_field<^^Root::kind>(Root{}) == 7);
[[nodiscard]] consteval bool writes_one_public_field() {
    Counts counts = kCounts;
    write_public_field<^^Counts::inputs>(counts, 8);
    return read_public_field<^^Counts::inputs>(counts) == 8 && counts.outputs == kCounts.outputs;
}
static_assert(writes_one_public_field());

// A record with another kind than the constructor wrote gives false.
[[nodiscard]] consteval bool refuses_another_kind() {
    Leaf read{};
    return !scatter_fields<LeafFromRecord>(LeafRecord{.kind = 8}, read);
}
static_assert(refuses_another_kind());

// A block whose copy is private, as the lanes of a descriptor are.  Its own door writes it.
class SealedBlock {
    std::uint32_t word_ = 0;

    constexpr SealedBlock(SealedBlock const&) noexcept = default;
    constexpr SealedBlock& operator=(SealedBlock const&) noexcept = default;

public:
    constexpr SealedBlock() noexcept = default;
    constexpr void set(std::uint32_t word) noexcept { word_ = word; }
    [[nodiscard]] constexpr std::uint32_t word() const noexcept { return word_; }
};
struct HoldsBlock {
    SealedBlock block{};
};
struct BlockWord {
    std::uint32_t block = 0;
};
struct BlockRule {
    [[nodiscard]] constexpr std::uint32_t operator()(SealedBlock const& block,
                                                     std::type_identity<std::uint32_t>) const noexcept {
        return block.word();
    }
    [[nodiscard]] constexpr bool operator()(std::uint32_t word, SealedBlock& block) const noexcept {
        block.set(word);
        return true;
    }
};
[[nodiscard]] consteval bool pairs_a_field_with_no_public_copy() {
    HoldsBlock holder{};
    bool const is_taken = scatter_fields<BlockRule>(BlockWord{.block = 6}, holder);
    return is_taken && gather_fields<BlockWord, BlockRule>(holder).block == 6;
}
static_assert(pairs_a_field_with_no_public_copy());

// Two classes that carry an owner number in one process, and an address that only the
// first one has.
struct Handle {
    std::uint32_t version = 0;
    [[= local_part{}]] std::uint64_t owner = 0;
    [[= local_part{}]] std::uint64_t address = 5;
    [[= pad_part{}]] std::uint32_t pad = 0;
};
struct HandleCopy {
    std::uint32_t version = 0;
    [[= pad_part{}]] std::uint32_t pad = 0;
    [[= local_part{}]] std::uint64_t owner = 0;
};
struct KeepsLocalParts {};
struct TakesTheOwner {
    using left_out = LeftOut<^^Handle::address>;
};

// A rule with no statement leaves each local part out.  The statement takes each field
// that it does not name, and a pad part stays out for each rule.
[[nodiscard]] consteval bool pairs_each_field_past_the_named_ones() {
    Handle const handle{.version = 2, .owner = 9, .address = 8, .pad = 3};
    HandleCopy const without = gather_fields<HandleCopy, KeepsLocalParts>(handle);
    HandleCopy const with = gather_fields<HandleCopy, TakesTheOwner>(handle);
    Handle read{};
    bool const is_taken = scatter_fields<TakesTheOwner>(with, read);
    return without.version == 2 && without.owner == 0 && with.version == 2 && with.owner == 9 && with.pad == 0
        && is_taken && read.owner == 9 && read.address == 5;
}
static_assert(pairs_each_field_past_the_named_ones());

// A field with no mark that no pair takes, such as an array of another element type here.
// The rule names it on both sides, and the caller of the door fills it.
struct NarrowLanes {
    FixedArray<std::int32_t, 2> lanes{1, 2};
    std::uint32_t version = 7;
};
struct WideLanes {
    FixedArray<std::int64_t, 2> lanes{};
    std::uint32_t version = 0;
};
struct LeavesTheLanes {
    using left_out = LeftOut<^^NarrowLanes::lanes, ^^WideLanes::lanes>;
};
[[nodiscard]] consteval bool leaves_a_named_field_to_the_caller() {
    WideLanes wide{};
    bool const is_taken = scatter_fields<LeavesTheLanes>(NarrowLanes{}, wide);
    return is_taken && wide.version == 7 && wide.lanes.at(index<0>()) == 0;
}
static_assert(leaves_a_named_field_to_the_caller());

// The statement names data members only.
template <std::meta::info Field>
concept CanLeaveOut = requires { typename LeftOut<Field>; };
static_assert(CanLeaveOut<^^Handle::address> && CanLeaveOut<^^NarrowLanes::lanes> && !CanLeaveOut<^^Handle>);

// Two readings of the same counters.  The base of a reading and each type that the rule
// knows are in the result.  The order of the two arguments counts, and a marked field
// keeps its first value.
struct Reading : Counts {
    std::uint64_t bytes = 0;
    Level peak = Level::low;
    [[= local_part{}]] std::uint64_t address = 5;
    [[= pad_part{}]] std::uint32_t pad = 0;
};
struct Difference {
    template <class T>
        requires std::is_integral_v<T>
    [[nodiscard]] constexpr T operator()(T left, T right) const noexcept {
        return wrapping_sub(left, right);
    }
    [[nodiscard]] constexpr Level operator()(Level left, Level right) const noexcept {
        return left == Level::high ? left : right;
    }
};
[[nodiscard]] consteval bool combines_each_field() {
    Reading const newer{{.inputs = 9, .outputs = 7}, 100, Level::low, 8, 3};
    Reading const older{{.inputs = 4, .outputs = 1}, 30, Level::high, 6, 1};
    Reading const grown = combine_fields<Difference>(newer, older);
    return grown.inputs == 5 && grown.outputs == 6 && grown.bytes == 70 && grown.peak == Level::high
        && grown.address == 5 && grown.pad == 0;
}
static_assert(combines_each_field());

// The fields of a base take part in the compare, and each field that the list does not name.  A
// local part is in no list here, so it takes part too.  A rule with no list compares nothing,
// because a mark would then leave a field out in silence.
struct SameReading {
    using left_out = LeftOut<^^Reading::pad>;
};
struct SameReadingOfOtherBytes {
    using left_out = LeftOut<^^Reading::bytes, ^^Reading::pad>;
};
static_assert(ListedFieldRule<SameReading> && FieldRule<Difference> && !ListedFieldRule<Difference>);
[[nodiscard]] consteval bool compares_each_field() {
    Reading const reading{{.inputs = 9, .outputs = 7}, 100, Level::low, 8, 3};
    Reading const padded{{.inputs = 9, .outputs = 7}, 100, Level::low, 8, 4};
    Reading const other_base{{.inputs = 9, .outputs = 6}, 100, Level::low, 8, 3};
    Reading const other_bytes{{.inputs = 9, .outputs = 7}, 101, Level::low, 8, 3};
    Reading const other_address{{.inputs = 9, .outputs = 7}, 100, Level::low, 9, 3};
    return equal_fields<SameReading>(reading, padded) && !equal_fields<SameReading>(reading, other_base)
        && !equal_fields<SameReading>(reading, other_bytes) && !equal_fields<SameReading>(reading, other_address)
        && equal_fields<SameReadingOfOtherBytes>(reading, other_bytes)
        && !equal_fields<SameReadingOfOtherBytes>(reading, other_address);
}
static_assert(compares_each_field());

// The rule takes the type of the field itself.  A conversion of the language could cut a
// value, so a rule for another type does not combine the field.
struct WideSum {
    [[nodiscard]] constexpr std::uint64_t operator()(std::uint64_t left, std::uint64_t right) const noexcept {
        return left + right;
    }
};
struct ThrowingSum {
    [[nodiscard]] constexpr std::uint64_t operator()(std::uint64_t left, std::uint64_t right) const {
        return left + right;
    }
};
static_assert(combines_field_<std::uint64_t, WideSum>);
static_assert(!combines_field_<std::uint32_t, WideSum>);
static_assert(!combines_field_<Level, WideSum>);
static_assert(!combines_field_<std::uint64_t, ThrowingSum>);
static_assert(!combines_field_<std::uint64_t const, WideSum>);

// A rule that puts the value into the field itself has the same condition.
struct PlacesQuietly {
    [[nodiscard]] constexpr bool operator()(std::uint64_t from, std::uint32_t& to) const noexcept {
        to = wrapping_narrow<std::uint32_t>(from);
        return from == to;
    }
};
struct PlacesWithAThrow {
    [[nodiscard]] constexpr bool operator()(std::uint64_t from, std::uint32_t& to) const {
        to = wrapping_narrow<std::uint32_t>(from);
        return from == to;
    }
};
static_assert(places_field_<std::uint32_t, PlacesQuietly, std::uint64_t>);
static_assert(!places_field_<std::uint32_t, PlacesWithAThrow, std::uint64_t>);

}  // namespace foundation::core::detail::field_pairs_self_test
