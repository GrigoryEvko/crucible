// Tests of the next region of bytes in the block of the one before it, with ranges that move
// (foundation/RegionMoves.h).
//
// The reference is a plain copy: each range goes from a copy of the old region into a second
// buffer that reads zero.  Random plans compare each byte of the door with it.  A second
// judge, which takes the moves out one after the other by hand, tells which plans hold a
// cycle, so the test knows that it compares plans of both kinds.
//
// The waiting room of a cycle does not show in the bytes.  So some plans run in a child whose
// address space has room for the shortest range of a cycle, and not for a longer one or for the
// ranges of two cycles.

#include <foundation/RegionMoves.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/AlignedBytes.h>
#include <foundation/Platform.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/List.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "limited_child.h"
#include "near_memory.h"
#include "philox_stream.h"

namespace {

namespace core = ::foundation::core;

using ::crucible::test::PhiloxStream;
using ::foundation::ByteMove;
using ::foundation::ByteWindow;
using ::foundation::move_region;
using ::foundation::alloc::BlockBytes;

using Region = ::foundation::AnyAlignedBytes<64>;
using Unmoved = ::foundation::UnmovedRegion<64>;

// Each block of the small plans has 1024 bytes.  A region of more than 896 bytes stands in the
// same size class.
constexpr std::size_t kStorageBytes = 1024;
constexpr std::size_t kLeastNextBytes = 897;
constexpr std::size_t kMostMoves = 10;
constexpr std::size_t kMiB = std::size_t{1} << 20;

using Moves = core::FixedList<ByteMove, kMostMoves>;
using Bytes = core::HeapArray<std::uint8_t>;
using Numbers = core::HeapArray<std::size_t>;

[[nodiscard]] ::foundation::effects::Alloc allocation() noexcept {
    return ::foundation::effects::testing::test().alloc;
}

[[nodiscard]] BlockBytes<64> count_of(std::size_t bytes) noexcept {
    return BlockBytes<64>::check(bytes).expect("the test gives a count of a layout");
}

[[nodiscard]] Bytes mint_zeros() noexcept {
    return core::mint_heap_array(allocation(), core::HeapCount<std::uint8_t>::constant<kStorageBytes>(),
                                 std::uint8_t{0});
}
[[nodiscard]] Numbers mint_numbers() noexcept {
    return core::mint_heap_array(allocation(), core::HeapCount<std::size_t>::constant<kMostMoves>(), std::size_t{0});
}

template <class Element>
[[nodiscard]] Element read_at(core::View<Element const> list, std::size_t at) noexcept {
    return *list.get(at).expect("the test reads a position of the list");
}

[[nodiscard]] ByteMove move_of(std::size_t from, std::size_t length, std::size_t to) noexcept {
    return ByteMove{ByteWindow{core::side_as<core::side::WindowStart>(core::ByteCount{from}),
                               core::side_as<core::side::WindowLength>(core::ByteCount{length})},
                    core::side_as<core::side::MoveTarget>(core::ByteCount{to})};
}

template <class... Given>
[[nodiscard]] Moves moves_of(Given const&... given) noexcept {
    Moves moves{};
    (static_cast<void>(moves.append(given).expect("the list has room for each move")), ...);
    return moves;
}

[[nodiscard]] auto address_of_first(Region const& region) noexcept {
    return core::address_of(region.view().get(0).expect("the region holds a byte"));
}

// ── Small plans against a plain copy ───────────────────────────────────────

// The bytes of a region at their offsets, and zero past it.
[[nodiscard]] Bytes bytes_of(Region const& region) noexcept {
    Bytes bytes = mint_zeros();
    std::size_t at = 0;
    for (std::uint8_t const byte : region.view())
        bytes.set(at++, byte);
    return bytes;
}

[[nodiscard]] bool is_same(Bytes const& left, Bytes const& right) noexcept {
    unsigned different = 0;
    for (std::size_t at = 0; at < kStorageBytes; ++at) {
        different |= static_cast<unsigned>(read_at(left.view(), at) ^ read_at(right.view(), at));
    }
    return different == 0;
}

// The next region by a plain copy through a second buffer.
[[nodiscard]] Bytes copy_plainly(Bytes const& old_bytes, core::View<ByteMove const> moves) noexcept {
    Bytes next = mint_zeros();
    for (ByteMove const& move : moves) {
        for (std::size_t at = 0; at < move.source().length().raw(); ++at) {
            next.set(move.target().raw() + at, read_at(old_bytes.view(), move.source().start().raw() + at));
        }
    }
    return next;
}

// True when the target of one move shares a byte with the source of the other one.
[[nodiscard]] bool writes_over(ByteMove const& writer, ByteMove const& reader) noexcept {
    std::size_t const source = reader.source().start().raw();
    std::size_t const target = writer.target().raw();
    return writer.source().length().raw() != 0 && reader.source().length().raw() != 0
        && target < source + reader.source().length().raw() && source < target + writer.source().length().raw();
}

// True when no order of the moves works: takes out each move that writes over no other source
// that waits, until no such move is left.  Complexity: O(moves^3), on lists of at most ten.
[[nodiscard]] bool holds_cycle(core::View<ByteMove const> moves) noexcept {
    Numbers is_gone = mint_numbers();
    std::size_t left = moves.size();
    for (bool has_taken = true; has_taken;) {
        has_taken = false;
        for (std::size_t at = 0; at < moves.size(); ++at) {
            if (read_at(is_gone.view(), at) != 0) continue;
            bool is_blocked = false;
            for (std::size_t other = 0; other < moves.size(); ++other) {
                is_blocked = is_blocked
                          || (other != at && read_at(is_gone.view(), other) == 0
                              && writes_over(read_at(moves, at), read_at(moves, other)));
            }
            if (is_blocked) continue;
            is_gone.set(at, 1);
            has_taken = true;
            --left;
        }
    }
    return left != 0;
}

// What a move of a region gave.
enum class Outcome : std::uint8_t {
    moved,
    refused,
};

// Moves the region, and compares each byte with the plain copy.  A refused region holds each
// byte as it was, at the address where it was.
[[nodiscard]] Outcome move_and_compare(Region old_region, std::size_t next, core::View<ByteMove const> moves) noexcept {
    Bytes const old_bytes = bytes_of(old_region);
    std::size_t const ended = old_region.view().size();
    auto const first = address_of_first(old_region);
    return move_region(allocation(), std::move(old_region), count_of(next), moves)
        .match(
            [&old_bytes, next, first, moves](Region region) noexcept {
                CRUCIBLE_FATAL_INVARIANT(region.view().size() == next && address_of_first(region) == first);
                CRUCIBLE_FATAL_INVARIANT(is_same(bytes_of(region), copy_plainly(old_bytes, moves)));
                return Outcome::moved;
            },
            [&old_bytes, ended, first](Unmoved refused) noexcept {
                Region const same = std::move(refused).into_block();
                CRUCIBLE_FATAL_INVARIANT(same.view().size() == ended && address_of_first(same) == first);
                CRUCIBLE_FATAL_INVARIANT(is_same(bytes_of(same), old_bytes));
                return Outcome::refused;
            });
}

// A region of random bytes in a block that other regions wrote.  No byte of it is zero, so a
// cleared byte differs from each.
[[nodiscard]] Region mint_random_region(PhiloxStream& stream, std::size_t bytes) noexcept {
    Region block{::foundation::mint_aligned_bytes(allocation(), count_of(kStorageBytes)).fill(0xEE)};
    Region region = std::move(block).recounted(core::ByteCount{bytes});
    for (std::uint8_t& byte : region.view())
        byte = core::wrapping_narrow<std::uint8_t>(1 + stream.below(255));
    return region;
}

// Random offsets for ranges of the lengths, apart from each other and inside the region.  The
// range places[0] stands first, then places[1], and the free bytes go between them.
[[nodiscard]] Numbers place_at_random(PhiloxStream& stream, Numbers const& lengths, Numbers const& places,
                                      std::size_t count, std::size_t region) noexcept {
    std::size_t free_bytes = region;
    for (std::size_t at = 0; at < count; ++at)
        free_bytes -= read_at(lengths.view(), at);
    Numbers offsets = mint_numbers();
    std::size_t next = 0;
    for (std::size_t at = 0; at < count; ++at) {
        std::size_t const gap = stream.below(free_bytes / (count - at) + 1);
        free_bytes -= gap;
        next += gap;
        std::size_t const range = read_at(places.view(), at);
        offsets.set(range, next);
        next += read_at(lengths.view(), range);
    }
    return offsets;
}

// The ranges of a random plan.  The sources stand in the order of the list, and the targets in
// the same order or in a random one.
[[nodiscard]] Moves make_random_moves(PhiloxStream& stream, std::size_t ended, std::size_t next) noexcept {
    std::size_t const count = stream.below(kMostMoves + 1);
    Numbers lengths = mint_numbers();
    Numbers source_places = mint_numbers();
    Numbers target_places = mint_numbers();
    for (std::size_t at = 0; at < count; ++at) {
        lengths.set(at, stream.below(core::min(ended, next) / count + 1));
        source_places.set(at, at);
        target_places.set(at, at);
    }
    bool const is_shuffled = stream.below(2) == 0;
    for (std::size_t at = count; is_shuffled && at > 1; --at) {
        std::size_t const other = stream.below(at);
        std::size_t const held = read_at(target_places.view(), at - 1);
        target_places.set(at - 1, read_at(target_places.view(), other));
        target_places.set(other, held);
    }
    Numbers const from = place_at_random(stream, lengths, source_places, count, ended);
    Numbers const to = place_at_random(stream, lengths, target_places, count, next);
    Moves moves{};
    for (std::size_t at = 0; at < count; ++at) {
        ByteMove const move = move_of(read_at(from.view(), at), read_at(lengths.view(), at), read_at(to.view(), at));
        static_cast<void>(moves.append(move).expect("the list has room for each move"));
    }
    return moves;
}

// Random plans against the plain copy.  Each of them moves, with a cycle and with none.
void test_random_plans_match_a_plain_copy() {
    constexpr int kPlans = 4000;
    PhiloxStream stream{0x6d6f766573ULL};
    int cycles = 0;
    for (int plan = 0; plan < kPlans; ++plan) {
        std::size_t const ended = 1 + stream.below(kStorageBytes);
        std::size_t const next = kLeastNextBytes + stream.below(kStorageBytes - kLeastNextBytes + 1);
        Moves const moves = make_random_moves(stream, ended, next);
        cycles += holds_cycle(moves.view()) ? 1 : 0;
        Outcome const outcome = move_and_compare(mint_random_region(stream, ended), next, moves.view());
        CRUCIBLE_FATAL_INVARIANT(outcome == Outcome::moved);
    }
    // The two kinds of plans each come often, so the comparison reads both ways of the order.
    CRUCIBLE_FATAL_INVARIANT(cycles > kPlans / 20 && cycles < kPlans / 2);
}

// Moves a region of random bytes by one plan, and asks for the outcome.
void expect_outcome(Outcome expected, std::size_t ended, std::size_t next, Moves const& moves) noexcept {
    PhiloxStream stream{7};
    CRUCIBLE_FATAL_INVARIANT(move_and_compare(mint_random_region(stream, ended), next, moves.view()) == expected);
}

// Plans with no cycle: no range, a range that shares bytes with its own target in each
// direction, a chain that works in one order alone, and a range of no byte.
void test_plans_with_no_cycle() {
    expect_outcome(Outcome::moved, 1000, 1000, moves_of());
    expect_outcome(Outcome::moved, 1000, 1000, moves_of(move_of(0, 600, 300)));
    expect_outcome(Outcome::moved, 1000, 900, moves_of(move_of(300, 600, 0)));
    expect_outcome(Outcome::moved, 900, 1024, moves_of(move_of(0, 300, 300), move_of(300, 300, 600)));
    expect_outcome(Outcome::moved, 900, 1024, moves_of(move_of(300, 300, 600), move_of(0, 300, 300)));
    expect_outcome(Outcome::moved, 100, 1000, moves_of(move_of(0, 100, 900), move_of(50, 0, 950)));
}

// Plans with a cycle: two ranges that change places, three in a ring, two cycles apart from each
// other, a cycle whose long range also shares bytes with its own new place, a move that waits for
// a cycle and is no part of it, and two cycles that hold each other.
void test_plans_with_a_cycle() {
    expect_outcome(Outcome::moved, 1000, 1000, moves_of(move_of(0, 300, 300), move_of(300, 300, 0)));
    expect_outcome(Outcome::moved, 1000, 1000,
                   moves_of(move_of(0, 300, 300), move_of(300, 300, 600), move_of(600, 300, 0)));
    expect_outcome(
        Outcome::moved, 1000, 1000,
        moves_of(move_of(0, 200, 200), move_of(200, 200, 0), move_of(400, 300, 700), move_of(700, 300, 400)));
    expect_outcome(Outcome::moved, 1000, 1000, moves_of(move_of(0, 700, 100), move_of(700, 100, 0)));
    expect_outcome(Outcome::moved, 1000, 1000,
                   moves_of(move_of(0, 300, 500), move_of(500, 200, 100), move_of(850, 100, 0)));
    expect_outcome(
        Outcome::moved, 1000, 1000,
        moves_of(move_of(0, 300, 350), move_of(300, 200, 650), move_of(500, 200, 0), move_of(700, 150, 200)));
}

// The lists that break their rules, and a region that does not fit: two sources or two targets
// that share a byte, a range that ends past its region or past the last address, and a region
// that needs more storage or another size class.
void test_plans_that_stay() {
    std::size_t const last = ~std::size_t{0};
    expect_outcome(Outcome::refused, 1000, 1000, moves_of(move_of(0, 300, 0), move_of(299, 300, 300)));
    expect_outcome(Outcome::refused, 1000, 1000, moves_of(move_of(0, 300, 0), move_of(300, 300, 299)));
    expect_outcome(Outcome::refused, 900, 1000, moves_of(move_of(601, 300, 0)));
    expect_outcome(Outcome::refused, 1000, 900, moves_of(move_of(0, 300, 601)));
    expect_outcome(Outcome::refused, 1000, 1000, moves_of(move_of(1, last, 0)));
    expect_outcome(Outcome::refused, 1000, 1000, moves_of(move_of(0, 2, last)));
    expect_outcome(Outcome::refused, 1000, 1025, moves_of());
    expect_outcome(Outcome::refused, 1000, 800, moves_of());

    // A block of 960 bytes has the size class of one of 1024, and not its storage.
    Region shorter{::foundation::mint_aligned_bytes(allocation(), count_of(960)).fill(7)};
    Moves const none = moves_of();
    CRUCIBLE_FATAL_INVARIANT(move_and_compare(std::move(shorter), 1000, none.view()) == Outcome::refused);
}

// A span of three units of 2 MiB has room for a region of three units, and for no shorter one.
// The allocator keeps the free span, and a child of the waiting room would take it for a room
// that it must not get.  So this test runs after them.
void test_span_takes_its_units() {
    Region const span{::foundation::mint_aligned_bytes_zeroed(allocation(), count_of(6 * kMiB))};
    CRUCIBLE_FATAL_INVARIANT(::foundation::can_hold_region(span, count_of(6 * kMiB)));
    CRUCIBLE_FATAL_INVARIANT(::foundation::can_hold_region(span, count_of(4 * kMiB + 1)));
    CRUCIBLE_FATAL_INVARIANT(!::foundation::can_hold_region(span, count_of(4 * kMiB)));
    CRUCIBLE_FATAL_INVARIANT(!::foundation::can_hold_region(span, count_of(6 * kMiB + 1)));
    CRUCIBLE_FATAL_INVARIANT(!::foundation::can_hold_region(span, count_of(kMiB)));
}

// ── The waiting room ───────────────────────────────────────────────────────

// A region of a span.
constexpr std::size_t kSpanRegion = 14 * kMiB;

// The address space that a child can take after it holds the region.  It gives a room of 3 MiB,
// and no room of 4.5 MiB.  The child gave a block of 3 MiB back before the limit, and the
// allocator of the base keeps its span for the next one of that size.
constexpr core::ByteCount kRoomLimit{4 * kMiB};

// The byte that the old region holds at the offset.  No such byte is zero.
[[nodiscard]] std::uint8_t mark_at(std::size_t offset) noexcept {
    return core::wrapping_narrow<std::uint8_t>(1 + offset * 31 % 251);
}

// Calls body with some offsets of a range: each 509th one, and the last one.
template <class Body>
void each_sample(std::size_t length, Body body) noexcept {
    for (std::size_t at = 0; at < length; at += 509)
        body(at);
    body(length - 1);
}

// Moves the region of a span, and compares samples of each range of the next region, or of the
// whole region that did not move.
[[nodiscard]] Outcome move_and_sample(Region region, Moves const& moves) noexcept {
    return move_region(allocation(), std::move(region), count_of(kSpanRegion), moves.view())
        .match(
            [&moves](Region next) noexcept {
                for (ByteMove const& move : moves.view()) {
                    std::size_t const from = move.source().start().raw();
                    std::size_t const to = move.target().raw();
                    each_sample(move.source().length().raw(), [&next, from, to](std::size_t at) noexcept {
                        bool const is_sample = (from + at) % 509 == 0;
                        std::uint8_t const byte = read_at(::fixy::as_const(next).view(), to + at);
                        CRUCIBLE_FATAL_INVARIANT(byte == (is_sample ? mark_at(from + at) : 0xEE));
                    });
                }
                return Outcome::moved;
            },
            [](Unmoved refused) noexcept {
                Region const same = std::move(refused).into_block();
                each_sample(kSpanRegion, [&same](std::size_t at) noexcept {
                    CRUCIBLE_FATAL_INVARIANT(read_at(same.view(), at) == mark_at(at));
                });
                return Outcome::refused;
            });
}

// Moves a region of 14 MiB in a child that takes the region before its limit, so the limit holds
// for the room alone.  The allocator keeps a free span for its memory node, so the child goes to
// the node of the region first, and then takes its first blocks there.  On a host that tells no
// node, no region of a span moves, so the child then says nothing about the room.
void expect_in_span(::fixy::TestRunnerCtx const& test, Outcome expected, Moves const& moves) {
    Region region{};
    bool is_near = false;
    ::fixy::process::ChildReport const report = ::crucible::test::run_limited_child(
        test, kRoomLimit,
        [&region, &is_near] noexcept {
            region = Region{::foundation::mint_aligned_bytes(allocation(), count_of(kSpanRegion)).fill(0xEE)};
            each_sample(kSpanRegion, [bytes = region.view()](std::size_t at) noexcept {
                *bytes.get(at).expect("a sample is inside the region") = mark_at(at);
            });
            is_near = ::crucible::test::stand_near(::fixy::as_const(region).view());
            ::crucible::test::take_first_blocks();
        },
        [&region, &is_near, &moves, expected] noexcept {
            if (!is_near) {
                ::fixy::report(::fixy::Sink::Out, "  [skipped] the host tells no node of the region\n");
                return;
            }
            CRUCIBLE_FATAL_INVARIANT(move_and_sample(std::move(region), moves) == expected);
        });
    ::crucible::test::require_clean_exit(test, report);
}

// The shortest range of a cycle waits, and not the long one, also when the long one stands first
// in the next region.  Two cycles use the same bytes of the room.  Ranges that only touch each
// other need no room.  A refused room leaves each byte of the old region as it was.
void test_waiting_room(::fixy::TestRunnerCtx const& test) {
    expect_in_span(test, Outcome::moved, moves_of(move_of(0, 10 * kMiB, 3 * kMiB), move_of(10 * kMiB, 3 * kMiB, 0)));
    expect_in_span(test, Outcome::moved, moves_of(move_of(0, 3 * kMiB, 10 * kMiB), move_of(3 * kMiB, 10 * kMiB, 0)));
    constexpr std::size_t kThird = 4 * kMiB + kMiB / 2;
    expect_in_span(test, Outcome::moved, moves_of(move_of(kThird, kThird, kThird), move_of(2 * kThird, kThird, 0)));
    expect_in_span(test, Outcome::moved,
                   moves_of(move_of(0, 3 * kMiB, 3 * kMiB), move_of(3 * kMiB, 3 * kMiB, 0),
                            move_of(6 * kMiB, 3 * kMiB, 9 * kMiB), move_of(9 * kMiB, 3 * kMiB, 6 * kMiB)));
    expect_in_span(test, Outcome::refused, moves_of(move_of(0, 6 * kMiB, 6 * kMiB), move_of(6 * kMiB, 6 * kMiB, 0)));
}

}  // namespace

int main() {
    test_plans_with_no_cycle();
    test_plans_with_a_cycle();
    test_plans_that_stay();
    test_random_plans_match_a_plain_copy();
    test_waiting_room(::fixy::TestRunnerCtx{::foundation::effects::testing::test()});
    test_span_takes_its_units();
    return 0;
}
