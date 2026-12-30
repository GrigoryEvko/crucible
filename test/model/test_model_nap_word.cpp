// The word of a napper, in each execution of some small programs (NapWord of
// foundation/os/WakeWord.h).
//
// A notifier stores an item and its head, and then it notifies the word.  A consumer marks
// the word, reads the head one last time, and naps when it finds nothing.  In a program
// with one nap, a consumer that found nothing and got no wake missed the notifier.
//
// The side of the consumer is exact: with a fence of the notifier too, no nap misses it, and
// the check of the orders shows that the fence of the mark is necessary.  A notifier with no
// fence is the one of the base.  It can miss the mark, and then the time of the nap ends the
// wait.  So each execution ends, and no thread sleeps for ever.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <foundation/core/Atomic.h>
#include <foundation/os/WakeWord.h>

#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace core = ::foundation::core;
namespace os = ::foundation::os;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using model::is_part_run;

// The side of the notifier.
enum class Notifier : std::uint8_t {
    with_a_fence,  // a fence between the store and the load of the word
    with_no_fence,  // the notifier of the base
    before_the_store,  // the wrong form that notifies before it stores the head
};

// What the consumer asks of a nap that no wake ended.
enum class Ask : std::uint8_t {
    no_missed_wake,
    an_end,  // only that the wait ends
};

// One item, one notify and one nap.
template <Notifier Side, Ask Asked>
void run_one_nap(model::Run run) noexcept {
    core::Atomic<std::uint32_t> head{0};
    std::uint32_t item = 0;
    os::NapWord const word{};
    bool has_napped = false;
    run.threads(
        [&]() noexcept {
            item = 7;
            if constexpr (Side == Notifier::before_the_store) {
                word.notify();
                core::fence_seq_cst();
            }
            head.store_release(1);
            if constexpr (Side == Notifier::with_a_fence) core::fence_seq_cst();
            if constexpr (Side != Notifier::before_the_store) word.notify();
        },
        [&]() noexcept {
            word.mark();
            if (head.load_acquire() == 0) {
                has_napped = word.nap(os::Nap::longest()) != os::NapEnd::refused;
                // The notifier took the mark before the nap, and it stored its head before that.
                if constexpr (Side != Notifier::before_the_store) {
                    run.require(has_napped || head.load_acquire() == 1, "a refused nap has no head to read");
                }
            }
            if (head.load_acquire() == 1) run.require(item == 7, "the consumer has the head and not its item");
        });
    // The consumer read no head after its mark.  So the notifier must have read the mark.
    if constexpr (Asked == Ask::no_missed_wake) {
        run.require(!has_napped || word.count_wakes() == 1, "a nap missed its notifier");
    }
    run.require(word.count_wakes() <= word.count_naps(), "a notifier called the kernel for no nap");
}

// Two items, two notifies and two waits, each with one nap at most.  The notifier of the first
// item can come late, and take the state of the second wait.
void run_two_naps(model::Run run) noexcept {
    core::Atomic<std::uint32_t> head{0};
    os::NapWord const word{};
    bool has_napped_last = false;
    run.threads(
        [&]() noexcept {
            for (std::uint32_t number = 1; number <= 2; ++number) {
                head.store_release(number);
                core::fence_seq_cst();
                word.notify();
            }
        },
        [&]() noexcept {
            word.mark();
            if (head.load_acquire() < 1) static_cast<void>(word.nap(os::Nap::longest()));
            word.unmark();
            word.mark();
            if (head.load_acquire() < 2) has_napped_last = word.nap(os::Nap::longest()) != os::NapEnd::refused;
        });
    // The consumer leaves the mark of its last wait to the notifiers.  A nap that still holds it
    // slept beside the second item.
    run.require(!has_napped_last || !word.is_marked(), "the last nap missed its notifier");
    run.require(word.count_wakes() <= word.count_naps(), "a notifier called the kernel for no nap");
}

// Each correct program, for the check of the orders.  The notifier with no fence shows the order
// of its exchange, which the fence of the other one would hide.
void run_each_program(model::Run run) noexcept {
    switch (run.pick(3)) {
        case 0:
            return run_one_nap<Notifier::with_a_fence, Ask::no_missed_wake>(run);
        case 1:
            return run_one_nap<Notifier::with_no_fence, Ask::an_end>(run);
        default:
            return run_two_naps(run);
    }
}

// The orders of WakeWord.h that no program needs, one at a time.  Three orders are necessary.
// With a weaker fence of the mark, a nap misses its notifier.  With a weaker exchange of the
// notifier or a weaker failure of the compare of the nap, a refused nap does not see the head.
//
//   notify        The state carries no data, so the notifier needs no acquire.
//   mark          The fence of the mark follows the store.
//   is_marked, unmark
//                 The consumer reads and writes a word whose data it already has.
//   nap           The step to sleeping gives the notifier no data, and the count of the naps
//                 carries none.
//   take_mark_    The exchange needs its release side only, and the count of the wakes carries
//                 no data.
//   count_wakes, count_naps
//                 The test reads the counts after both threads ended.
constexpr ::fixy::TextView kQuestions{"notify: load acquire: relaxed\n"
                                      "mark: store release: relaxed\n"
                                      "is_marked: load acquire: relaxed\n"
                                      "nap: cas acq_rel: acquire, release, relaxed\n"
                                      "nap: read-modify-write acq_rel: acquire, release, relaxed\n"
                                      "unmark: store release: relaxed\n"
                                      "count_wakes: load acquire: relaxed\n"
                                      "count_naps: load acquire: relaxed\n"
                                      "take_mark_: read-modify-write acq_rel: release\n"
                                      "take_mark_: read-modify-write acq_rel: acquire, release, relaxed\n"};

}  // namespace

int main() {
    if (is_part_run("orders")) {
        expect_orders("WakeWord.h", kQuestions, run_each_program);
        return 0;
    }
    expect_success("a nap and a notifier with a fence", run_one_nap<Notifier::with_a_fence, Ask::no_missed_wake>);
    expect_failure("a notify before the store", "a nap missed its notifier",
                   run_one_nap<Notifier::before_the_store, Ask::no_missed_wake>);
    // The notifier of the base can miss the mark, and the wait ends all the same.
    expect_failure("a notifier with no fence", "a nap missed its notifier",
                   run_one_nap<Notifier::with_no_fence, Ask::no_missed_wake>);
    expect_success("the end of each nap", run_one_nap<Notifier::with_no_fence, Ask::an_end>);
    expect_success("two naps and a late notifier", run_two_naps);
    return 0;
}
