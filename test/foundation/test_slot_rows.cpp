// The rows of words of each thread slot of foundation/SlotRows.h.
//
//   - A new row reads zero in each word.
//   - Each of 8 threads writes its own row, and the walk of the rows after
//     their join gives each word of each row, so the sum of each word over
//     the rows is the serial sum.
//   - warm_own_row changes no word.
//   - A thread that takes the slot of an ended thread reads the words that
//     the ended thread left.
//   - A row is a whole count of 4 KiB.

#include <foundation/SlotRows.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/ThreadSlot.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

// The right to read the rows while the test reads them after a join.
constexpr ::foundation::effects::cap::Nondet kNondet = ::foundation::effects::testing::test().nondet;

// The words of a row of the test: more than one page of 4 KiB.
inline constexpr std::size_t kWords = 1000;

using Rows = ::foundation::SlotRows<std::uint64_t, kWords>;

[[nodiscard]] Rows mint_rows() noexcept {
    return ::foundation::mint_slot_rows<std::uint64_t, kWords>().expect("the host reserves the rows of the test");
}

// Runs body with the index of each of count threads beside the calling
// thread, and joins them.
template <class Body>
void on_threads(std::uint32_t count, Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_beside_each(bg, ::fixy::thread::ThreadOptions{},
                                    core::Index<9>::check(count).expect("at most 8 threads"), std::move(body),
                                    [] noexcept {})
        .expect("the host starts the threads of the test");
}

// Runs body on one thread, which the call joins, and gives its result.
template <class Body>
auto on_other_thread(Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto [result] = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body))
                        .expect("the host starts the thread of the test");
    return result;
}

// The sum over the rows of the word at index.
[[nodiscard]] std::uint64_t sum_of_word(Rows const& rows, core::Index<kWords> index) noexcept {
    std::uint64_t sum = 0;
    rows.for_each_word(kNondet, [&sum, index](core::Index<kWords> at, std::uint64_t value) noexcept {
        if (at == index) sum += value;
    });
    return sum;
}

void a_new_row_reads_zero(TestRunnerCtx const& test) {
    Rows const rows = mint_rows();
    CRUCIBLE_TEST_ASSERT(test, rows.load_own(core::index<0>()) == 0);
    CRUCIBLE_TEST_ASSERT(test, rows.load_own(core::index<kWords - 1>()) == 0);
    CRUCIBLE_TEST_ASSERT(test, Rows::row_bytes % 4096 == 0 && Rows::row_bytes >= kWords * sizeof(std::uint64_t));
    pass(test, "  a_new_row_reads_zero: PASSED\n");
}

void each_thread_writes_its_own_row(TestRunnerCtx const& test) {
    Rows const rows = mint_rows();
    on_threads(8, [&rows](::fixy::thread::BesideIndex index) noexcept {
        auto const own = core::Index<kWords>::check(index.raw()).expect("a thread index is below the words");
        rows.store_own(own, rows.load_own(own) + index.raw() + 1);
        rows.store_own(core::index<kWords - 1>(), rows.load_own(core::index<kWords - 1>()) + 2);
    });
    for (std::uint32_t thread = 0; thread < 8; ++thread) {
        auto const word = core::Index<kWords>::check(thread).expect("a thread index is below the words");
        CRUCIBLE_TEST_ASSERT(test, sum_of_word(rows, word) == thread + 1);
    }
    CRUCIBLE_TEST_ASSERT(test, sum_of_word(rows, core::index<kWords - 1>()) == 16);
    pass(test, "  each_thread_writes_its_own_row: PASSED\n");
}

void a_warm_row_keeps_its_words(TestRunnerCtx const& test) {
    Rows const rows = mint_rows();
    rows.store_own(core::index<512>(), 41);
    rows.warm_own_row();
    CRUCIBLE_TEST_ASSERT(test, rows.load_own(core::index<512>()) == 41);
    CRUCIBLE_TEST_ASSERT(test, rows.load_own(core::index<0>()) == 0);
    pass(test, "  a_warm_row_keeps_its_words: PASSED\n");
}

void a_reused_slot_keeps_the_words_of_its_last_owner(TestRunnerCtx const& test) {
    Rows const rows = mint_rows();
    std::uint32_t const first = on_other_thread([&rows] noexcept {
        rows.store_own(core::index<3>(), 5);
        return ::foundation::current_thread_slot().raw();
    });
    struct Seen {
        std::uint32_t slot = 0;
        std::uint64_t value = 0;
    };
    Seen const second = on_other_thread([&rows] noexcept {
        return Seen{.slot = ::foundation::current_thread_slot().raw(), .value = rows.load_own(core::index<3>())};
    });
    CRUCIBLE_TEST_ASSERT(test, first == second.slot && second.value == 5);
    pass(test, "  a_reused_slot_keeps_the_words_of_its_last_owner: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    a_new_row_reads_zero(test);
    each_thread_writes_its_own_row(test);
    a_warm_row_keeps_its_words(test);
    a_reused_slot_keeps_the_words_of_its_last_owner(test);
    pass(test, "test_slot_rows: PASSED\n");
    return 0;
}
