// Tests of foundation/core/Paired.h: the order of the ends, a build that
// refuses, the owner that leaves the pair, and the statement of an owner that
// its move keeps its storage.

#include <foundation/core/Paired.h>

#include <foundation/AlignedBytes.h>
#include <foundation/core/Array.h>
#include <foundation/core/Values.h>
#include <foundation/effects/Effect.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using ::foundation::core::err;
using ::foundation::core::exchange;
using ::foundation::core::FixedArray;
using ::foundation::core::HeapArray;
using ::foundation::core::HeapCount;
using ::foundation::core::keeps_storage_in_move;
using ::foundation::core::mint_heap_array;
using ::foundation::core::none;
using ::foundation::core::Option;
using ::foundation::core::Paired;
using ::foundation::core::Record;
using ::foundation::core::Result;
using ::foundation::core::some;
using ::foundation::core::View;
using ::foundation::effects::Alloc;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

[[nodiscard]] Alloc allocation() noexcept { return ::foundation::effects::testing::test().alloc; }

// The events of the owners and the dependents, one decimal digit for each: the
// first event is the highest digit.  A number names an object, and the end of
// the object writes it.  A build writes 9.
std::uint64_t events = 0;
constexpr std::uint64_t kBuilt = 9;
void note(std::uint64_t event) noexcept { events = events * 10 + event; }
[[nodiscard]] std::uint64_t take_events() noexcept { return exchange(events, 0); }

// An owner of rows with a number.  The end of an owner with a number writes it,
// and a move hands the number on.
class[[= keeps_storage_in_move{}]] LoggedRows final {
    HeapArray<int> rows_{};
    std::uint64_t number_ = 0;

    void end_() noexcept {
        if (number_ != 0) note(number_);
        number_ = 0;
    }

public:
    LoggedRows() noexcept = default;
    LoggedRows(HeapArray<int> rows, std::uint64_t number) noexcept : rows_{std::move(rows)}, number_{number} {}
    LoggedRows(LoggedRows const&) = delete;
    LoggedRows& operator=(LoggedRows const&) = delete;
    LoggedRows(LoggedRows&& other) noexcept : rows_{std::move(other.rows_)}, number_{exchange(other.number_, 0)} {}
    LoggedRows& operator=(LoggedRows&& other) noexcept {
        end_();
        rows_ = std::move(other.rows_);
        number_ = exchange(other.number_, 0);
        return *this;
    }
    ~LoggedRows() { end_(); }

    [[nodiscard]] View<int const> view() const& noexcept { return rows_.view(); }
    void view() const&& = delete("the rows end with their owner");
};

// A dependent with a number: a window of the rows.
class LoggedWindow final {
    View<int const> window_{};
    std::uint64_t number_ = 0;

    void end_() noexcept {
        if (number_ != 0) note(number_);
        number_ = 0;
    }

public:
    LoggedWindow() noexcept = default;
    LoggedWindow(View<int const> window, std::uint64_t number) noexcept : window_{window}, number_{number} {}
    LoggedWindow(LoggedWindow const&) = delete;
    LoggedWindow& operator=(LoggedWindow const&) = delete;
    LoggedWindow(LoggedWindow&& other) noexcept : window_{other.window_}, number_{exchange(other.number_, 0)} {}
    LoggedWindow& operator=(LoggedWindow&& other) noexcept {
        end_();
        window_ = other.window_;
        number_ = exchange(other.number_, 0);
        return *this;
    }
    ~LoggedWindow() { end_(); }

    [[nodiscard]] View<int const> window() const noexcept { return window_; }
};

using LoggedPair = Paired<LoggedRows, LoggedWindow>;

// The projection of a run of numbers to the numbers, and a run with no number for a
// build that reads nothing.
constexpr auto kSameNumber = [](std::size_t const& number) noexcept -> std::size_t { return number; };
constexpr View<std::size_t const> kNoNumbers{};

[[nodiscard]] LoggedRows rows_of(int value, std::uint64_t number) noexcept {
    return LoggedRows{mint_heap_array(allocation(), HeapCount<int>::constant<8>(), value), number};
}

// Puts an owner with the number owner into the pair, and a window of its rows
// with the number dependent.  The two places of the window come from a plan that
// ends with this call.
void fill(LoggedPair& pair, int value, std::uint64_t owner, std::uint64_t dependent) noexcept {
    FixedArray<std::size_t, 2> const plan{2, 4};
    pair.replace(rows_of(value, owner), plan.view(), kSameNumber,
                 [dependent](View<int const> rows, auto places) noexcept -> LoggedWindow {
                     note(kBuilt);
                     return LoggedWindow{rows.window(places.at(0), places.at(1)).expect("the window is in the rows"),
                                         dependent};
                 });
}

[[nodiscard]] int sum(View<int const> run) noexcept {
    int total = 0;
    for (int const value : run)
        total += value;
    return total;
}

// A replace ends the old dependent, then the old owner, and only then it builds
// the new dependent from the new owner.  The end of the pair keeps that order.
void test_order_of_the_ends() {
    static_cast<void>(take_events());
    {
        LoggedPair pair{};
        fill(pair, 3, 1, 2);
        CRUCIBLE_TEST_ASSERT(kTest, take_events() == kBuilt);
        CRUCIBLE_TEST_ASSERT(kTest, pair.peek().window().size() == 4);
        CRUCIBLE_TEST_ASSERT(kTest, sum(pair.peek().window()) == 12);

        fill(pair, 5, 3, 4);
        CRUCIBLE_TEST_ASSERT(kTest, take_events() == 219);
        CRUCIBLE_TEST_ASSERT(kTest, sum(pair.peek().window()) == 20);
        CRUCIBLE_TEST_ASSERT(kTest, pair.storage().size() == 8);
    }
    CRUCIBLE_TEST_ASSERT(kTest, take_events() == 43);
}

// end() leaves an empty pair, and a second end() ends nothing.
void test_end_leaves_an_empty_pair() {
    static_cast<void>(take_events());
    LoggedPair pair{};
    fill(pair, 3, 1, 2);
    static_cast<void>(take_events());
    pair.end();
    CRUCIBLE_TEST_ASSERT(kTest, take_events() == 21);
    CRUCIBLE_TEST_ASSERT(kTest, pair.storage().size() == 0 && pair.peek().window().size() == 0);
    pair.end();
    CRUCIBLE_TEST_ASSERT(kTest, take_events() == 0);
}

// take() ends the dependent, and the owner lives on with its rows.
void test_take_gives_the_owner_with_no_dependent() {
    static_cast<void>(take_events());
    LoggedPair pair{};
    fill(pair, 3, 1, 2);
    static_cast<void>(take_events());
    {
        LoggedRows const taken = pair.take();
        CRUCIBLE_TEST_ASSERT(kTest, take_events() == 2);
        CRUCIBLE_TEST_ASSERT(kTest, sum(taken.view()) == 24);
        CRUCIBLE_TEST_ASSERT(kTest, pair.storage().size() == 0 && pair.peek().window().size() == 0);
    }
    CRUCIBLE_TEST_ASSERT(kTest, take_events() == 1);
}

enum class Refusal : std::uint8_t {
    no_room,
};

// A build that refuses leaves an empty pair: the old parts ended before it, and
// neither the new owner nor a dependent stays.  The caller keeps the new owner.
void test_refused_build_leaves_no_half_pair() {
    static_cast<void>(take_events());
    LoggedPair pair{};
    fill(pair, 3, 1, 2);
    static_cast<void>(take_events());

    {
        LoggedRows fresh = rows_of(5, 3);
        Result<::foundation::core::Unit, Refusal> const refused =
            pair.replace(std::move(fresh), kNoNumbers, kSameNumber,
                         [](View<int const>, auto) noexcept -> Result<LoggedWindow, Refusal> {
                             note(kBuilt);
                             return err(Refusal::no_room);
                         });
        CRUCIBLE_TEST_ASSERT(kTest, refused.err() == some(Refusal::no_room));
        CRUCIBLE_TEST_ASSERT(kTest, take_events() == 219);
        CRUCIBLE_TEST_ASSERT(kTest, pair.storage().size() == 0 && pair.peek().window().size() == 0);
    }
    CRUCIBLE_TEST_ASSERT(kTest, take_events() == 3);

    auto const kept = pair.replace(
        rows_of(7, 5), kNoNumbers, kSameNumber,
        [](View<int const> rows, auto) noexcept -> Result<LoggedWindow, Refusal> { return LoggedWindow{rows, 6}; });
    CRUCIBLE_TEST_ASSERT(kTest, kept.is_ok() && sum(pair.peek().window()) == 56);
}

// update_dependent changes the dependent in place, and gives the result of its
// body.
void test_update_of_the_dependent() {
    Paired<HeapArray<int>, HeapArray<View<int const>>> pair{};
    FixedArray<std::size_t, 2> const plan{0, 1};
    pair.replace(
        mint_heap_array(allocation(), HeapCount<int>::constant<8>(), 3), plan.view(),
        [](std::size_t const& block) noexcept -> std::size_t { return block * 4; },
        [alloc = allocation()](View<int const> rows, auto starts) noexcept -> HeapArray<View<int const>> {
            HeapArray<View<int const>> windows =
                mint_heap_array(alloc, HeapCount<View<int const>>::constant<2>(), View<int const>{});
            starts.for_each([&windows, rows](std::size_t position, std::size_t start) noexcept {
                windows.set(position, rows.window(start, 4).expect("the window is in the rows"));
            });
            return windows;
        });
    std::size_t const count = pair.update_dependent([](HeapArray<View<int const>>& windows) noexcept {
        windows.set(1, View<int const>{});
        return windows.size();
    });
    CRUCIBLE_TEST_ASSERT(kTest, count == 2);
    CRUCIBLE_TEST_ASSERT(kTest, pair.peek().view().get(0).expect("two windows")->size() == 4);
    CRUCIBLE_TEST_ASSERT(kTest, pair.peek().view().get(1).expect("two windows")->size() == 0);
}

// with_owner_out lends the owner by a move, and the dependent stays valid.  A
// second call in the body finds an empty owner.
void test_owner_out_and_back() {
    static_cast<void>(take_events());
    LoggedPair pair{};
    fill(pair, 3, 1, 2);
    static_cast<void>(take_events());
    int const total = pair.with_owner_out([](LoggedRows rows) noexcept {
        int const answer = sum(rows.view());
        return Record{answer, std::move(rows)};
    });
    CRUCIBLE_TEST_ASSERT(kTest, total == 24);
    CRUCIBLE_TEST_ASSERT(kTest, take_events() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, sum(pair.peek().window()) == 12 && pair.storage().size() == 8);
}

// with_storage_mut lends the storage for a write, and the dependent reads the new
// values through its borrow.  The door gives the result of the body, or nothing for a
// body that gives nothing.  An empty pair lends no element.
void test_storage_for_a_write() {
    Paired<HeapArray<int>, View<int const>> pair{};
    int calls = 0;
    pair.with_storage_mut([&calls](auto run) noexcept { calls += run.size() == 0 ? 1 : 100; });
    pair.replace(mint_heap_array(allocation(), HeapCount<int>::constant<6>(), 0), kNoNumbers, kSameNumber,
                 [](View<int const> rows, auto) noexcept -> View<int const> {
                     return rows.window(2, 3).expect("the window fits");
                 });
    std::size_t const written = pair.with_storage_mut([](auto run) noexcept {
        int value = 1;
        for (int& row : run) {
            row = value;
            value *= 2;
        }
        return run.size();
    });
    CRUCIBLE_TEST_ASSERT(kTest, calls == 1 && written == 6);
    CRUCIBLE_TEST_ASSERT(kTest, sum(pair.peek()) == 4 + 8 + 16 && sum(pair.storage()) == 63);
}

// The owner of a block of a run-time alignment lends its bytes to the window door, and
// the pair keeps its block and its dependent.
void test_windows_of_the_storage() {
    using Start = ::foundation::core::side::WindowStart;
    using Length = ::foundation::core::side::WindowLength;
    using ::foundation::core::ByteCount;
    using ::foundation::core::side_as;
    Paired<::foundation::AnyAlignedBytes<64>, View<std::uint8_t>> pair{};
    pair.replace(::foundation::AnyAlignedBytes<64>{::foundation::mint_aligned_bytes_zeroed(
                     allocation(), ::foundation::alloc::BlockBytes<256>::constant<128>())},
                 kNoNumbers, kSameNumber,
                 [](View<std::uint8_t> bytes, auto) noexcept -> View<std::uint8_t> { return bytes; });
    ::fixy::FixedList<::foundation::ByteWindow, 2> windows{};
    static_cast<void>(windows.append({side_as<Start>(ByteCount{64}), side_as<Length>(ByteCount{8})}).is_ok());
    static_cast<void>(windows.append({side_as<Start>(ByteCount{0}), side_as<Length>(ByteCount{16})}).is_ok());
    auto const written = pair.with_storage_mut([&windows](auto bytes) noexcept {
        return ::foundation::with_mut_windows<std::uint32_t>(std::move(bytes), windows, [](auto& views) noexcept {
            std::size_t count = 0;
            std::move(views).drain([&count](auto view) noexcept {
                for (std::uint32_t& word : view) {
                    word = 0x01010101u;
                    ++count;
                }
            });
            return count;
        });
    });
    CRUCIBLE_TEST_ASSERT(kTest, written.is_ok_and([](std::size_t const& count) noexcept { return count == 6; }));
    int ones = 0;
    for (std::uint8_t const byte : pair.peek()) {
        ones += byte;
    }
    CRUCIBLE_TEST_ASSERT(kTest, ones == 24 && pair.storage().size() == 128);
}

// The text of the check that compares the storage before and after a move.
constexpr ::fixy::TextView kMovedStorage{"a door did not hold a fact that its own writes state"};

// A body that gives back a different owner would leave the dependent with a
// borrow of the old one.  The test builds end the process.
void test_other_owner_back_ends_the_process(::fixy::TestRunnerCtx const& test) {
    if constexpr (::foundation::has_test_oracles) {
        ::fixy::check::expect_dies(
            test,
            [] noexcept {
                LoggedPair pair{};
                fill(pair, 3, 1, 2);
                static_cast<void>(pair.with_owner_out([](LoggedRows rows) noexcept {
                    LoggedRows const old = std::move(rows);
                    return Record{sum(old.view()), rows_of(5, 3)};
                }));
            },
            kMovedStorage);
    }
}

// An owner that holds its elements in itself, with a false statement that its
// move keeps them in place.
class[[= keeps_storage_in_move{}]] InlineRows final {
    FixedArray<int, 4> rows_{1, 2, 3, 4};

public:
    [[nodiscard]] View<int const> view() const& noexcept { return rows_.view(); }
    void view() const&& = delete("the rows end with their owner");
};

void test_false_statement_ends_the_process(::fixy::TestRunnerCtx const& test) {
    if constexpr (::foundation::has_test_oracles) {
        ::fixy::check::expect_dies(
            test,
            [] noexcept {
                Paired<InlineRows, View<int const>> pair{};
                pair.replace(InlineRows{}, kNoNumbers, kSameNumber,
                             [](View<int const> rows, auto) noexcept -> View<int const> { return rows; });
            },
            kMovedStorage);
    }
}

// A read of a source past its count ends the process in each build.
void test_source_bounds_its_position(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            Paired<HeapArray<int>, Option<std::size_t>> pair{};
            FixedArray<std::size_t, 2> const plan{2, 4};
            pair.replace(mint_heap_array(allocation(), HeapCount<int>::constant<1>(), 3), plan.view(), kSameNumber,
                         [](View<int const>, auto source) noexcept -> Option<std::size_t> {
                             return some(source.at(source.size()));
                         });
        },
        ::fixy::TextView{"the position is below the count of the source of a build"});
}

// An owner that holds rows, which are its part.
class[[= keeps_storage_in_move{}]] HeldRows final {
    HeapArray<int> rows_{};

public:
    HeldRows() noexcept = default;
    explicit HeldRows(HeapArray<int>&& rows) noexcept : rows_{std::move(rows)} {}
    [[nodiscard]] View<int const> view() const& noexcept { return rows_.view(); }
    void view() const&& = delete("the rows end with their owner");
};

// A pair makes its owner from a part.  The build reads the storage of the part, and
// the dependent then reads the same storage in the owner.
void test_part_of_an_owner() {
    Paired<HeldRows, View<int const>> pair{};
    pair.replace(mint_heap_array(allocation(), HeapCount<int>::constant<3>(), 4), kNoNumbers, kSameNumber,
                 [](View<int const> rows, auto) noexcept -> View<int const> { return rows; });
    CRUCIBLE_TEST_ASSERT(kTest, sum(pair.peek()) == 12 && sum(pair.storage()) == 12);
}

// A dependent that stands before its storage: a number of its caller, and a window of
// the rows that come later.
struct LateTable {
    int number = 0;
    View<int const> window{};
};
using LatePair = Paired<LoggedRows, LateTable>;

// Puts a table with no window into the pair, and no owner.
void place_table(LatePair& pair, int number) noexcept {
    pair.replace(LoggedRows{}, kNoNumbers, kSameNumber,
                 [number](View<int const>, auto) noexcept -> LateTable { return LateTable{.number = number}; });
}

// Gives the pair its rows, whose owner has the number owner, and a window of them.
void adopt_rows(LatePair& pair, int value, std::uint64_t owner) noexcept {
    FixedArray<std::size_t, 2> const plan{2, 4};
    pair.adopt(rows_of(value, owner), plan.view(), kSameNumber,
               [](View<int const> rows, LateTable& table, auto places) noexcept {
                   table.window = rows.window(places.at(0), places.at(1)).expect("the window is in the rows");
               });
}

// adopt gives a pair with no storage its owner.  The table keeps the number of its
// caller and gets a window of the rows, and no owner ends.  The end of the pair then
// ends the owner, and the pair takes a second table and a second owner.
void test_late_owner() {
    static_cast<void>(take_events());
    LatePair pair{};
    for (std::uint64_t round = 1; round < 3; ++round) {
        place_table(pair, 42);
        CRUCIBLE_TEST_ASSERT(kTest, pair.storage().size() == 0 && pair.peek().window.size() == 0);
        adopt_rows(pair, 3, round);
        CRUCIBLE_TEST_ASSERT(kTest, pair.peek().number == 42 && sum(pair.peek().window) == 12);
        CRUCIBLE_TEST_ASSERT(kTest, pair.storage().size() == 8 && take_events() == 0);
        pair.end();
        CRUCIBLE_TEST_ASSERT(kTest, take_events() == round && pair.peek().number == 0);
    }
}

// The dependent of a pair with storage can hold a borrow of it, so an adopt there
// ends the process in each build.
void test_adopt_over_an_owner_ends_the_process(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            LatePair pair{};
            place_table(pair, 42);
            adopt_rows(pair, 3, 0);
            adopt_rows(pair, 5, 0);
        },
        ::fixy::TextView{"fatal invariant failed: storage().size() == 0"});
}

// The owner of a block of a run-time alignment takes a block at each of two alignments,
// and the build gets the writable bytes of the block.
using EitherBlock = ::foundation::AnyAlignedBytes<64>;

template <std::size_t Align>
void check_block_at(Paired<EitherBlock, View<std::uint8_t>>& pair) noexcept {
    pair.replace(EitherBlock{::foundation::mint_aligned_bytes_zeroed(
                     allocation(), ::foundation::alloc::BlockBytes<Align>::template constant<128>())},
                 kNoNumbers, kSameNumber,
                 [](View<std::uint8_t> bytes, auto) noexcept -> View<std::uint8_t> { return bytes; });
    *pair.peek().get(5).expect("the block holds 128 bytes") = 7;
    CRUCIBLE_TEST_ASSERT(kTest, pair.storage().size() == 128);
    CRUCIBLE_TEST_ASSERT(kTest, *pair.storage().get(5).expect("the block holds 128 bytes") == 7);
}

void test_blocks_of_two_alignments() {
    Paired<EitherBlock, View<std::uint8_t>> pair{};
    check_block_at<64>(pair);
    check_block_at<256>(pair);
}

}  // namespace

int main() {
    test_order_of_the_ends();
    test_end_leaves_an_empty_pair();
    test_take_gives_the_owner_with_no_dependent();
    test_refused_build_leaves_no_half_pair();
    test_update_of_the_dependent();
    test_owner_out_and_back();
    test_storage_for_a_write();
    test_windows_of_the_storage();
    test_other_owner_back_ends_the_process(kTest);
    test_false_statement_ends_the_process(kTest);
    test_source_bounds_its_position(kTest);
    test_part_of_an_owner();
    test_late_owner();
    test_adopt_over_an_owner_ends_the_process(kTest);
    test_blocks_of_two_alignments();
    return 0;
}
