// The compile-time checks of foundation/core/FieldPairs.h.

#include <foundation/core/FieldPairs.h>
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
static_assert(field_pairs_v_<Leaf, LeafRecord>.count == 4);
static_assert(field_pairs_v_<Leaf, LeafRecord>.fields[0] == ^^Root::kind);
static_assert(field_pairs_v_<Leaf, LeafRecord>.fields[1] == ^^Root::depth);
static_assert(field_pairs_v_<Leaf, LeafRecord>.fields[2] == ^^Middle::hash);
static_assert(field_pairs_v_<Leaf, LeafRecord>.fields[3] == ^^Leaf::variant);
static_assert(field_pairs_v_<Leaf, LeafRecord>.partners[3] == ^^LeafRecord::variant);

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

// A record with another kind than the constructor wrote gives false.
[[nodiscard]] consteval bool refuses_another_kind() {
    Leaf read{};
    return !scatter_fields<LeafFromRecord>(LeafRecord{.kind = 8}, read);
}
static_assert(refuses_another_kind());

}  // namespace foundation::core::detail::field_pairs_self_test
