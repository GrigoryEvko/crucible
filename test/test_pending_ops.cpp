// Tests of PendingOps of crucible/BackgroundThread.h.  The seven arrays of the
// ring share one state through its one growth: each growth gives each array
// the capacity of the ring and keeps the held ops in order, also when the
// held ops wrap the end of the ring.  A read before the first push reads the
// null page, and the read ends the process.

#include <crucible/BackgroundThread.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

using crucible::PendingOps;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The capacity of the first growth of the ring.
constexpr std::uint64_t kFirstCapacity = std::uint64_t{1} << 12;

// Writes a word that a death test read, so the read stays in the code of the
// child.  A read whose value no code uses can leave the code.
void keep_read(std::uint64_t word) noexcept { ::fixy::report(::fixy::Sink::Err, "the read gave {}\n", word); }

// Pushes the op of a label: its schema hash, its scope hash and its callsite
// hash carry the label, so a read names the op that it reads.
void push_op(PendingOps& ops, std::uint64_t label) {
    crucible::TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{label};
    ops.push(kAlloc, entry, crucible::HeldRecordPositions{}, crucible::ScopeHash{label}, crucible::CallsiteHash{label},
             crucible::OpDepth{std::uint16_t{1}});
}

// True when the held op at each index carries the label first + index in
// each column that a label names.  Complexity: O(size()).
[[nodiscard]] bool holds_labels_from(PendingOps const& ops, std::uint64_t first) noexcept {
    for (std::uint64_t index = 0; index < ops.size(); ++index) {
        const std::uint64_t label = first + index;
        if (ops.entry(index).schema_hash.raw() != label || ops.scope_hash(index).raw() != label
            || ops.callsite_hash(index).raw() != label || ops.depth(index).raw() != 1) {
            return false;
        }
    }
    return true;
}

// An empty ring has no capacity, and each array agrees.  A read of a column
// before the first push reads the null page.
void test_a_ring_before_its_first_push() {
    PendingOps const ops{};
    CRUCIBLE_TEST_ASSERT(kTest, ops.size() == 0 && ops.capacity() == 0 && ops.has_one_capacity());
    ::fixy::check::expect_null_read_ends(kTest, [] noexcept {
        PendingOps const fresh{};
        keep_read(fresh.scope_hash(0).raw());
    });
    ::fixy::check::expect_null_read_ends(kTest, [] noexcept {
        PendingOps const fresh{};
        keep_read(fresh.entry(3).schema_hash.raw());
    });
    ::fixy::check::pass(kTest, "  test_a_ring_before_its_first_push: PASSED\n");
}

// The first push grows the ring to its first capacity, and the push past a
// full ring doubles it.  After each growth each array holds the capacity of
// the ring.  A growth of a ring whose held ops wrap its end keeps them in
// order.
void test_each_growth_gives_each_array_the_capacity() {
    PendingOps ops{};
    push_op(ops, 0);
    CRUCIBLE_TEST_ASSERT(kTest, ops.capacity() == kFirstCapacity && ops.has_one_capacity());
    for (std::uint64_t label = 1; label < kFirstCapacity; ++label) {
        push_op(ops, label);
    }
    CRUCIBLE_TEST_ASSERT(kTest, ops.capacity() == kFirstCapacity && ops.size() == kFirstCapacity);
    push_op(ops, kFirstCapacity);
    CRUCIBLE_TEST_ASSERT(kTest, ops.capacity() == 2 * kFirstCapacity && ops.has_one_capacity());
    CRUCIBLE_TEST_ASSERT(kTest, holds_labels_from(ops, 0));

    // The dropped ops move the head, so the next pushes wrap the end of the
    // ring before it is full.
    constexpr std::uint64_t kDropped = 4000;
    ops.drop_oldest(kDropped);
    std::uint64_t next_label = kFirstCapacity + 1;
    while (ops.size() < 2 * kFirstCapacity) {
        push_op(ops, next_label);
        ++next_label;
    }
    CRUCIBLE_TEST_ASSERT(kTest, ops.capacity() == 2 * kFirstCapacity && holds_labels_from(ops, kDropped));
    push_op(ops, next_label);
    CRUCIBLE_TEST_ASSERT(kTest, ops.capacity() == 4 * kFirstCapacity && ops.has_one_capacity());
    CRUCIBLE_TEST_ASSERT(kTest, ops.size() == 2 * kFirstCapacity + 1 && holds_labels_from(ops, kDropped));
    ::fixy::check::pass(kTest, "  test_each_growth_gives_each_array_the_capacity: PASSED\n");
}

}  // namespace

int main() {
    test_a_ring_before_its_first_push();
    test_each_growth_gives_each_array_the_capacity();
    ::fixy::check::pass(kTest, "test_pending_ops: 2 groups, all passed\n");
    return 0;
}
