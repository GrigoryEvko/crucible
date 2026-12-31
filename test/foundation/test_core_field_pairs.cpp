// The pairs of fields by name (foundation/core/FieldPairs.h) at run time, under the
// sanitizers.  The check file of the header holds the same facts in constant evaluation.

#include <foundation/core/FieldPairs.h>
#include <foundation/core/Scalar.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <type_traits>

namespace {

constexpr ::fixy::TestRunnerCtx kTestRunner{::foundation::effects::testing::test()};

namespace core = ::foundation::core;

enum class Kind : std::uint8_t {
    none = 0,
    view = 1,
    copy = 2
};

// An object with a part that is local to it, and a pad byte.
struct Node {
    [[= core::local_part{}]] std::uint64_t address = 0;
    std::uint64_t key = 0;
    Kind kind = Kind::none;
    [[= core::pad_part{}]] std::uint8_t pad = 0;
    std::int16_t device = -1;
};

struct Sizes {
    std::uint32_t rows = 0;
    std::uint32_t columns = 0;
};

// The record has the fields of both, in another order.
struct NodeRecord {
    std::uint32_t columns = 0;
    std::uint8_t kind = 0;
    std::uint64_t key = 0;
    std::uint32_t rows = 0;
    std::int16_t device = 0;
};

struct ToRecord {
    [[nodiscard]] constexpr std::uint8_t operator()(Kind kind, std::type_identity<std::uint8_t> /*to*/) const noexcept {
        return core::bit_cast<std::uint8_t>(kind);
    }
};

struct FromRecord {
    [[nodiscard]] constexpr core::Option<Kind> operator()(std::uint8_t byte,
                                                          std::type_identity<Kind> /*to*/) const noexcept {
        return core::enum_from<Kind>(byte);
    }
};

// Each value goes to its own field and back, for keys and sizes of each width.
void test_round_trip() {
    for (std::uint32_t shift = 0; shift < 64; ++shift) {
        std::uint64_t const key = std::uint64_t{0x9E3779B97F4A7C15u} >> shift;
        Node const node{.address = 0xDEAD, .key = key, .kind = Kind::view, .pad = 0, .device = 5};
        Sizes const sizes{.rows = shift, .columns = ~shift};
        NodeRecord const record = core::gather_fields<NodeRecord, ToRecord>(node, sizes);
        CRUCIBLE_FATAL_INVARIANT(record.key == key && record.kind == 1 && record.device == 5);
        CRUCIBLE_FATAL_INVARIANT(record.rows == shift && record.columns == ~shift);

        Node read{.address = 0xBEEF};
        Sizes read_sizes{};
        CRUCIBLE_FATAL_INVARIANT(core::scatter_fields<FromRecord>(record, read, read_sizes));
        CRUCIBLE_FATAL_INVARIANT(read.key == key && read.kind == Kind::view && read.device == 5);
        CRUCIBLE_FATAL_INVARIANT(read_sizes.rows == shift && read_sizes.columns == ~shift);
        CRUCIBLE_FATAL_INVARIANT(read.address == 0xBEEF);
    }
    ::fixy::check::pass(kTestRunner, "  each field goes to the field of its name and back\n");
}

// The rule refuses each byte that names no enumerator, and the field keeps its value.
void test_refused_value() {
    std::uint32_t refused = 0;
    for (std::uint32_t byte = 0; byte < 256; ++byte) {
        NodeRecord const record{.columns = 7, .kind = core::wrapping_narrow<std::uint8_t>(byte)};
        Node read{.kind = Kind::copy};
        Sizes read_sizes{};
        bool const is_taken = core::scatter_fields<FromRecord>(record, read, read_sizes);
        CRUCIBLE_FATAL_INVARIANT(is_taken == (byte < 3));
        CRUCIBLE_FATAL_INVARIANT(is_taken || read.kind == Kind::copy);
        if (!is_taken) ++refused;
    }
    CRUCIBLE_FATAL_INVARIANT(refused == 253);
    ::fixy::check::pass(kTestRunner, "  a value that the rule refuses ends the walk\n");
}

// The address of a node takes no part, and each other field does.
struct SameNode {
    using left_out = core::LeftOut<^^Node::address, ^^Node::pad>;
};
struct SameNodeInOneProcess {
    using left_out = core::LeftOut<^^Node::pad>;
};

// Two nodes are equal exactly when each field is that the list does not name.
void test_equal_fields() {
    for (std::uint32_t shift = 0; shift < 64; ++shift) {
        Node const node{.address = 3, .key = 5, .kind = Kind::view, .device = 2};
        Node moved = node;
        moved.address ^= std::uint64_t{1} << shift;
        moved.pad = 9;
        CRUCIBLE_FATAL_INVARIANT(core::equal_fields<SameNode>(node, moved));
        CRUCIBLE_FATAL_INVARIANT(!core::equal_fields<SameNodeInOneProcess>(node, moved));
        Node other = node;
        other.key ^= std::uint64_t{1} << shift;
        CRUCIBLE_FATAL_INVARIANT(!core::equal_fields<SameNode>(node, other));
    }
    Node const node{};
    CRUCIBLE_FATAL_INVARIANT(!core::equal_fields<SameNode>(node, Node{.kind = Kind::copy}));
    CRUCIBLE_FATAL_INVARIANT(!core::equal_fields<SameNode>(node, Node{.device = 0}));
    ::fixy::check::pass(kTestRunner, "  two objects are equal in each field that the rule takes\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTestRunner, "test_core_field_pairs:\n");
    test_round_trip();
    test_refused_value();
    test_equal_fields();
    ::fixy::check::pass(kTestRunner, "test_core_field_pairs: ALL PASSED\n");
    return 0;
}
