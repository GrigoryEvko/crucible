// No heap passes over a flip of the purge, and no slow path of a child runs before the repair of
// that child, in each execution of some small programs of looks, flips, a fork, a claim and the
// end of a thread.
//
// The programs call the functions of the look of foundation/alloc/Purge.h.  A heap here is the
// word that it saw last and the epoch of its last page step, two plain fields that only its user
// writes.  So a claim that does not see the writes of the last user is a data race.  The repair
// of a child writes one plain field, as the seal of the root does, and each slow path reads it.
//
// The repair of a child also keeps the heap of one thread.  In each program of a child where only
// the thread that forked has a heap, that heap is the kept one.
//
// The steps of a look are the ones of HeapState::has_news_ and look_at_news_, and of the start of the
// slice that the event of the slow path or the task boundary runs after them.  The steps of a
// repair and of a flip are RootDoor::repair, tell_flip and purge_host of
// src/foundation/alloc/Root.cpp, and the ones of the end of a thread are RootDoor::detach.  A
// change of one of these functions needs the same change here.  The stack of the orphans is one
// word, because the stacks of foundation/alloc/Orphans.h need a table in mapped memory.  Its push
// and its pop have the orders of NodeStacks.
//
// The rule at the end of each program: after one more look, the last page step of the heap began
// in the epoch of the source.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/alloc/Purge.h>
#include <foundation/core/Atomic.h>

#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
using alloc::LookWord;
using alloc::RestWords;
using alloc::SeenLook;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using model::is_large_run;

// The rule that a program leaves out.
enum class Missing : std::uint8_t {
    none,
    // The purger flips the source before it tells the flip.
    flip_first,
    // A look keeps the word before it reads the epoch.
    word_first,
    // The purger tells the flip again after a repair.
    tell_again,
    // The purger leaves a wiped word to the repair.
    leave_a_wiped_word,
    // The purger swaps a wiped word for itself.
    swap_a_wiped_word,
    // The purger makes no repair.
    repair_on_a_heap,
    // An orphan keeps the word that its last thread saw.
    keep_the_seen_word,
    // A thread makes its last step before it gives its heap up.
    step_before_the_end,
};

struct Heap final {
    SeenLook seen{};
    std::uint32_t stepped = 0;
};

// The heap of the thread that a fork left.  It saw the last flip of the parent, so the word that
// the repair of the child writes is the one that the heap keeps already.
constexpr std::uint32_t kEpochOfFork = 1;
[[nodiscard]] Heap heap_of_fork() noexcept { return Heap{.seen = SeenLook{kEpochOfFork}, .stepped = kEpochOfFork}; }

// The thread that makes the repair of a child.  The repair keeps the heap of its thread alone, and it
// seals each other one.
enum class Repairer : std::uint8_t {
    // The thread that forked, which holds the heap of the fork.
    heap_of_fork,
    // A thread of the child with no heap.
    no_heap,
};

template <Missing Rule>
class Root final {
public:
    // A child of a fork starts with a wiped word, and with a source that its parent flipped.
    Root(model::Run run, bool is_child) noexcept : run_{run}, is_child_{is_child} {
        if (!is_child) return;
        for (std::uint32_t epoch = 0; epoch < kEpochOfFork; ++epoch)
            source_.flip();
        word_.store_release(LookWord{});
    }

    // The look of a slow path.
    void look(Heap& heap) noexcept {
        if (!alloc::has_seen(alloc::read_look(word_), heap.seen)) {
            repair_(Repairer::heap_of_fork);
            if constexpr (Rule == Missing::word_first) {
                heap.stepped = source_.epoch();
                heap.seen = live_();
            } else {
                heap.seen = live_();
                heap.stepped = source_.epoch();
            }
        }
        run_.require(!is_child_ || is_sealed_, "a slow path of a child runs with no repair");
    }

    // The end of a pass of the purger.
    void flip() noexcept {
        if constexpr (Rule == Missing::flip_first) {
            static_cast<void>(alloc::try_tell_flip(word_, source_.epoch() + 1));
            return source_.flip();
        }
        source_.flip();
        std::uint32_t const epoch = source_.epoch();
        if constexpr (Rule == Missing::leave_a_wiped_word) return word_.store_release(LookWord{SeenLook{epoch}});
        if constexpr (Rule == Missing::swap_a_wiped_word) {
            if (word_.load_acquire() == LookWord{}) return;
        }
        if constexpr (Rule == Missing::repair_on_a_heap) repair_(Repairer::no_heap);
        while (!alloc::try_tell_flip(word_, epoch)) {
            wait_for_live_();
            if constexpr (Rule == Missing::tell_again) return;
        }
    }

    // The claim of a fresh slot, which no other thread knows.
    [[nodiscard]] Heap claim_fresh() noexcept {
        repair_(Repairer::no_heap);
        return Heap{.seen = live_(), .stepped = source_.epoch()};
    }

    // The thread of the heap ends: its last step, and then the stack of the orphans.
    void end_thread(Heap& heap) noexcept {
        if constexpr (Rule != Missing::step_before_the_end) heap.stepped = source_.epoch();
        orphans_.store_release(1);
        if constexpr (Rule == Missing::step_before_the_end) heap.stepped = source_.epoch();
    }

    // The claim of the orphan, or false when no thread ended.
    [[nodiscard]] bool try_adopt(Heap& heap) noexcept {
        repair_(Repairer::no_heap);
        if (orphans_.load_acquire() == 0 || orphans_.cas_acq_rel(1, 0).is_err()) return false;
        if constexpr (Rule == Missing::keep_the_seen_word) heap.seen = live_();
        return true;
    }

    // Nobody runs now.
    void require_step_of_last_flip(Heap& heap) noexcept {
        look(heap);
        run_.require(heap.stepped == source_.epoch(), "a heap passes over a flip");
    }

    // The same at the end of a program of a child in which only the thread that forked has a heap.
    void require_kept_heap() const noexcept {
        run_.require(repairer_ == Repairer::heap_of_fork, "the repair of a child seals the heap of its thread");
    }

private:
    [[nodiscard]] bool is_live_() const noexcept { return alloc::read_look(word_).live().is_some(); }

    [[nodiscard]] SeenLook live_() const noexcept {
        return alloc::read_look(word_).live().expect("a process that made its repair has a live word");
    }

    void wait_for_live_() const noexcept {
        while (!is_live_())
            CRUCIBLE_SPIN_PAUSE;
    }

    void repair_(Repairer repairer) noexcept {
        if (is_live_()) return;
        if (!alloc::try_begin_repair(word_)) return wait_for_live_();
        run_.require(is_child_ && !is_sealed_, "a process makes a second repair");
        is_sealed_ = true;
        repairer_ = repairer;
        alloc::end_repair(word_, source_.epoch());
    }

    model::Run run_;
    core::Atomic<LookWord> word_{LookWord{SeenLook{}}};
    RestWords source_{};
    core::Atomic<std::uint32_t> orphans_{0};
    bool const is_child_;
    // The seal of the repair, and the thread that made it (the repair after a fork of
    // foundation/alloc/Root.h).
    bool is_sealed_ = false;
    Repairer repairer_ = Repairer::no_heap;
};

// The looks of a heap beside some flips.
template <Missing Rule, std::uint32_t Flips>
void run_flips(model::Run run) noexcept {
    Root<Rule> root{run, false};
    Heap heap{};
    run.threads(
        [&]() noexcept {
            root.look(heap);
            root.look(heap);
        },
        [&]() noexcept {
            for (std::uint32_t flip = 0; flip < Flips; ++flip)
                root.flip();
        });
    root.require_step_of_last_flip(heap);
}

// The first slow path of the thread that a fork left, beside a flip of the purger of the child.
template <Missing Rule>
void run_child(model::Run run) noexcept {
    Root<Rule> root{run, true};
    Heap heap = heap_of_fork();
    run.threads([&]() noexcept { root.look(heap); }, [&]() noexcept { root.flip(); });
    root.require_step_of_last_flip(heap);
    root.require_kept_heap();
}

// The first slow path of the thread that a fork left, beside two purgers of the child.  The second one
// gets the claim of the purger after the end of the first one.
template <Missing Rule>
void run_child_with_two_purgers(model::Run run) noexcept {
    Root<Rule> root{run, true};
    Heap heap = heap_of_fork();
    core::Atomic<std::uint32_t> is_claim_free{0};
    run.threads([&]() noexcept { root.look(heap); },
                [&]() noexcept {
                    root.flip();
                    is_claim_free.store_release(1);
                },
                [&]() noexcept {
                    if (is_claim_free.load_acquire() != 0) root.flip();
                });
    root.require_step_of_last_flip(heap);
    root.require_kept_heap();
}

// The purger of the child flips before the first slow path of the child.
template <Missing Rule>
void run_child_after_flip(model::Run run) noexcept {
    Root<Rule> root{run, true};
    Heap heap = heap_of_fork();
    root.flip();
    root.require_step_of_last_flip(heap);
    root.require_kept_heap();
}

// The first program of a child, beside a third thread that claims a fresh heap.  That thread has no heap
// at its repair.  When it comes first, its repair seals the heap of the fork, so this program does not
// hold the rule of the kept heap.
template <Missing Rule>
void run_child_with_claim(model::Run run) noexcept {
    Root<Rule> root{run, true};
    Heap heap = heap_of_fork();
    run.threads([&]() noexcept { root.look(heap); }, [&]() noexcept { root.flip(); },
                [&]() noexcept {
                    Heap fresh = root.claim_fresh();
                    root.look(fresh);
                });
    root.require_step_of_last_flip(heap);
}

// The end of a thread and the claim of its heap, beside a flip.
template <Missing Rule>
void run_end_and_claim(model::Run run) noexcept {
    Root<Rule> root{run, false};
    Heap heap{};
    run.threads(
        [&]() noexcept {
            root.look(heap);
            root.end_thread(heap);
        },
        [&]() noexcept {
            if (root.try_adopt(heap)) root.look(heap);
        },
        [&]() noexcept { root.flip(); });
    root.require_step_of_last_flip(heap);
}

constexpr Missing kWhole = Missing::none;

void run_each_program(model::Run run) noexcept {
    switch (run.pick(3)) {
        case 0:
            return run_flips<kWhole, 2>(run);
        case 1:
            return run_child_with_claim<kWhole>(run);
        default:
            return run_end_and_claim<kWhole>(run);
    }
}

// The orders of the look that these programs do not need, each with its reason:
//
//   try_begin_repair      The swap publishes nothing, because end_repair publishes the repair.  Its
//                         acquire reads the flip of a purger that swapped the wiped word for itself.
//                         A thread whose swap failed waits with an acquire load of its own.
//   try_tell_flip,        The purger reads nothing that a repair wrote, and the swap compares the
//   the acquires          word that the load gave.  After a failed swap, it waits for the live word
//                         and tells the flip again.
//
// It is a question for a person and no permission.
constexpr ::fixy::TextView kQuestions{"try_begin_repair: cas acq_rel: acquire\n"
                                      "try_begin_repair: failed cas acquire: relaxed\n"
                                      "try_tell_flip: load acquire: relaxed\n"
                                      "try_tell_flip: cas acq_rel: release\n"
                                      "try_tell_flip: failed cas acquire: relaxed\n"};

// The sizes for a person.  The command is
//
//   test_model_look large
void check_large_programs() noexcept { expect_success("two looks beside four flips", run_flips<kWhole, 4>); }

}  // namespace

int main() {
    if (is_large_run()) {
        check_large_programs();
        return 0;
    }
    constexpr ::fixy::TextView kPassedOver{"a heap passes over a flip"};
    expect_success("two looks beside a flip", run_flips<kWhole, 1>);
    expect_success("two looks beside two flips", run_flips<kWhole, 2>);
    expect_success("a look of a child after a flip", run_child_after_flip<kWhole>);
    expect_success("a look of a child beside a flip", run_child<kWhole>);
    expect_success("a look of a child beside two purgers", run_child_with_two_purgers<kWhole>);
    expect_failure("two purgers that only read a wiped word", kPassedOver,
                   run_child_with_two_purgers<Missing::swap_a_wiped_word>);
    expect_success("a look and a claim of a child beside a flip", run_child_with_claim<kWhole>);
    expect_success("the end of a thread and a claim beside a flip", run_end_and_claim<kWhole>);
    expect_failure("a purger that tells the flip first", kPassedOver, run_flips<Missing::flip_first, 1>);
    // The first flip makes the look, and the second one comes between its two reads.
    expect_failure("a look that reads the epoch first", kPassedOver, run_flips<Missing::word_first, 2>);
    expect_failure("a purger that tells a flip one time", kPassedOver, run_child<Missing::tell_again>);
    expect_failure("a purger that writes over a wiped word", "a slow path of a child",
                   run_child_after_flip<Missing::leave_a_wiped_word>);
    expect_failure("a purger that only reads a wiped word", kPassedOver, run_child<Missing::swap_a_wiped_word>);
    expect_failure("a purger that repairs a child", "the repair of a child seals the heap",
                   run_child_after_flip<Missing::repair_on_a_heap>);
    expect_failure("a claim that takes the word as seen", kPassedOver, run_end_and_claim<Missing::keep_the_seen_word>);
    expect_failure("a thread that steps after its end", "a data race", run_end_and_claim<Missing::step_before_the_end>);
    // The functions after the look do not run here, so the range needs no end.
    expect_orders("Purge.h", kQuestions, run_each_program, {}, {.from = "read_look"});
    return 0;
}
