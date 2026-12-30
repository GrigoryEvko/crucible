// No call of the purger drops a page that a take gave out, and no heap waits for ever for its box, in
// each execution of some small programs of slices, takes, a purger that ends and a fork.
//
// The programs call the turns and the chain of foundation/alloc/RunBox.h and the look of
// foundation/alloc/Purge.h.  A heap here has two pages, and a page is one plain number.  A take
// writes it, and a call of the purger writes zero to it.  So a call that runs beside a take of the
// same page is a data race, and a call after the take leaves the wrong number.  The runs of a box are
// two plain flags of the heap.  A heap here has one box.  Each box has turns of its own, so two heaps of
// one thread stand for two boxes of one heap.
//
// The heap table and the calls of the kernel are not here, so the programs take these steps
// themselves:
//   Heap::offer, use, run_slice, settle, let_chunk_go  PageStepDoor of src/foundation/alloc/PageStep.cpp
//   Process::serve, close, repair                      RootDoor of src/foundation/alloc/Root.cpp
// A change of one of these functions needs the same change here.  Two parts of the page step are not here,
// because the purger reaches no word and no page of them:
//   - The late answer.  After the turn done, only the owner reaches the box.  The order of the late read with
//     the takes and the walks of the thread is a case of test/foundation/test_alloc_box_marks.cpp.
//   - The own call of a heap whose boxes are full.  It gives back pages that lie in no box.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/RunBox.h>
#include <foundation/core/Atomic.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
using alloc::BoxName;
using alloc::RepairCount;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using model::is_large_run;
using model::is_part_run;

// The rule that a program leaves out.
enum class Missing : std::uint8_t {
    none,
    // A take settles the box before it uses a page.
    settle_before_a_use,
    // The purger reads the link of a box before it starts the call.
    link_before_the_start,
    // A purger that ends leaves each box to its owner.
    leave_each_box,
    // A purger that ends closes the chain.
    close_the_chain,
    // The box of a child has the count of the repairs of its parent.
    count_the_repairs,
    // A purger of a child serves no box before the repair.
    serve_after_the_repair,
    // A thread that waits for a call takes its other boxes back before the wait.
    cancel_the_other_boxes,
    // A slow path that waited for a call offers no box again.
    keep_after_a_wait,
    // A take of the slow path of a tick counts the call and the wait of the tick.
    count_the_call_of_a_tick,
    // The purger marks a box busy only when its next call has room for the runs.
    read_before_the_call,
};

constexpr std::size_t kPages = 2;
constexpr std::size_t kHeaps = 2;
constexpr std::uint32_t kLive = 7;
using Page = core::Index<kPages>;
using HeapRank = core::Index<kHeaps>;

// The name of the box of a heap.
[[nodiscard]] BoxName name_of(HeapRank heap) noexcept {
    return BoxName{alloc::owner_entry_of(heap.raw() == 0 ? alloc::HeapId{1} : alloc::HeapId{2}),
                   alloc::BoxPlace{core::StaticIndex<0>{}}};
}

template <Missing Rule>
class Process;

// One slow path of a thread.  It counts its calls of the kernel and its waits for a call of the purger, and
// it knows from the turns of the boxes that it had one.
struct SlowPath final {
    std::uint32_t calls = 0;
    bool is_call_spent = false;
};

// A heap with its box.  Only the thread of the heap calls its functions.
template <Missing Rule>
class Heap final {
public:
    explicit Heap(HeapRank rank) noexcept : rank_{rank} {}

    // The slice that finds each page due.
    void offer(Process<Rule>& process) noexcept {
        for (Page const page : core::IndexRange<kPages>{})
            boxed_.set(page, true);
        send_(process);
    }

    // The take of a block on the page.
    void use(Process<Rule>& process, Page page) noexcept {
        if (boxed_.at(page) && Rule != Missing::settle_before_a_use) {
            if (take_back_(process, process.repairs()) == alloc::BoxReturn::served) {
                forget_runs_();
            } else {
                boxed_.set(page, false);
                if (has_runs()) send_(process);
            }
        }
        pages_.set(page, kLive);
        used_.set(page, true);
    }

    // The slice that reads the answer of a call, or offers a box again that came back with runs.  When
    // nobody serves the box, the slice makes the call.
    void run_slice(Process<Rule>& process) noexcept {
        if (!has_runs() || turns_.waits_for_purger(process.repairs())) return;
        if (take_back_(process, process.repairs()) == alloc::BoxReturn::served) return forget_runs_();
        send_(process);
    }

    // The take of a block on the page in the slow path, for a thread with one more box.
    void settle(Process<Rule>& process, Heap& other, Page page, SlowPath& path) noexcept {
        if (boxed_.at(page)) {
            RepairCount const now = process.repairs();
            bool const is_in_a_call = is_busy_(process, now);
            if (is_in_a_call && Rule != Missing::cancel_the_other_boxes && other.has_runs())
                static_cast<void>(other.is_busy_(process, now));
            read_answer_(process, now, path);
            if (is_in_a_call) path.is_call_spent = true;
            boxed_.set(page, false);
            bool const is_kept = Rule == Missing::keep_after_a_wait ? false : path.is_call_spent;
            if (has_runs() && !is_kept) send_(process);
            if (Rule == Missing::keep_after_a_wait && other.has_runs()) other.run_slice(process);
        }
        pages_.set(page, kLive);
        used_.set(page, true);
    }

    // The tick of the slow path, which lets the chunk with each page of the box go.
    void let_chunk_go(Process<Rule>& process, Heap& other, SlowPath& path) noexcept {
        RepairCount const now = process.repairs();
        bool const is_in_a_call = is_busy_(process, now);
        bool const is_other_in_a_call = other.is_busy_(process, now);
        read_answer_(process, now, path);
        other.read_answer_(process, now, path);
        path.is_call_spent = is_in_a_call || is_other_in_a_call;
        if (has_runs() && !path.is_call_spent) {
            drop_pages();
            ++path.calls;
            path.is_call_spent = true;
        }
        forget_runs_();
        if constexpr (Rule == Missing::count_the_call_of_a_tick) path.is_call_spent = false;
    }

    [[nodiscard]] bool has_runs() const noexcept { return boxed_.at(core::index<0>()) || boxed_.at(core::index<1>()); }
    // True when each page that a take gave out holds its number.
    [[nodiscard]] bool holds_its_pages() const noexcept {
        for (Page const page : core::IndexRange<kPages>{})
            if (used_.at(page) && pages_.at(page) != kLive) return false;
        return true;
    }

    // The side of the purger.
    [[nodiscard]] alloc::BoxTurns& turns() noexcept { return turns_; }
    // The call of the kernel for the runs of the box.
    void drop_pages() noexcept {
        for (Page const page : core::IndexRange<kPages>{})
            if (boxed_.at(page)) pages_.set(page, 0);
    }

private:
    void send_(Process<Rule>& process) noexcept {
        if (turns_.offer(process.repairs()) == alloc::BoxOffer::is_in_a_chain) return;
        if (process.try_push(turns_, rank_)) return;
        turns_.withdraw();
        drop_pages();
        forget_runs_();
    }
    // The search of the orders names an access by the inlined functions around it.  So each of these two
    // functions holds the whole code of its door, with the swap of the turn.
    [[nodiscard, gnu::noinline, gnu::flatten]] bool is_busy_(Process<Rule>& process, RepairCount now) noexcept {
        auto wait = [&process]() noexcept {
            CRUCIBLE_SPIN_PAUSE;
            return process.repairs();
        };
        return turns_.cancel_or_find_busy(now, wait);
    }
    // Ends the turn of the purger, and counts a wait for its call.
    void read_answer_(Process<Rule>& process, RepairCount now, SlowPath& path) noexcept {
        if (take_back_(process, now) != alloc::BoxReturn::served) return;
        forget_runs_();
        if (has_waited_) ++path.calls;
    }
    [[nodiscard, gnu::noinline, gnu::flatten]] alloc::BoxReturn take_back_(Process<Rule>& process,
                                                                           RepairCount now) noexcept {
        has_waited_ = false;
        auto wait = [this, &process]() noexcept {
            has_waited_ = true;
            CRUCIBLE_SPIN_PAUSE;
            return process.repairs();
        };
        return turns_.take_back(now, wait);
    }
    void forget_runs_() noexcept {
        for (Page const page : core::IndexRange<kPages>{})
            boxed_.set(page, false);
    }

    alloc::BoxTurns turns_{};
    HeapRank const rank_;
    core::FixedArray<std::uint32_t, kPages> pages_{};
    core::FixedArray<bool, kPages> boxed_{};
    core::FixedArray<bool, kPages> used_{};
    // True when the last take_back_ waited.
    bool has_waited_ = false;
};

// The heaps, the chain, and the look of a process.
template <Missing Rule>
class Process final {
public:
    explicit Process(model::Run run) noexcept : run_{run} {}
    Process(Process const&) = delete("the threads of a program name this object");
    Process& operator=(Process const&) = delete("the threads of a program name this object");

    [[nodiscard]] Heap<Rule>& heap(HeapRank rank) noexcept { return rank.raw() == 0 ? first_heap_ : second_heap_; }

    // The count of the repairs, after the repair of this process.
    [[nodiscard]] RepairCount repairs() noexcept {
        repair();
        if constexpr (Rule == Missing::count_the_repairs) return RepairCount{0};
        return RepairCount{repairs_.load_acquire()};
    }
    [[nodiscard]] bool try_push(alloc::BoxTurns& turns, HeapRank rank) noexcept {
        return chain_.try_push(turns, name_of(rank));
    }

    // One call of the purger for at most room boxes.
    void serve(std::size_t room) noexcept {
        if (Rule != Missing::serve_after_the_repair && !is_live_()) return;
        BoxName next = rest_;
        if (next.is_none()) next = chain_.take_and_open();
        core::FixedList<HeapRank, kHeaps> served{};
        while (!next.is_none()) {
            HeapRank const rank = rank_of_(next);
            alloc::BoxTurns& turns = heap(rank).turns();
            BoxName after = turns.next_in_chain();
            if (turns.start_read() == alloc::BoxStart::started) {
                if constexpr (Rule == Missing::read_before_the_call) turns.start_call();
                // The batch counts the pages of the runs before it tells if it has room for them.
                run_.require(heap(rank).has_runs(), "a full box has no runs");
                if (served.size() == room) {
                    turns.put_back();
                    break;
                }
                turns.start_call();
                static_cast<void>(served.append(rank).expect("a chain holds a heap one time"));
            }
            if constexpr (Rule == Missing::link_before_the_start) after = turns.next_in_chain();
            next = after;
        }
        rest_ = next;
        for (HeapRank const rank : served)
            heap(rank).drop_pages();
        for (HeapRank const rank : served)
            heap(rank).turns().end_call();
    }

    // The end of the purger.
    void close() noexcept {
        if (!is_live_()) return;
        leave_(rest_);
        rest_ = BoxName{};
        leave_(Rule == Missing::close_the_chain ? chain_.take_and_open() : chain_.take_and_close());
    }

    // The child of a fork, before each thread of it.
    void fork() noexcept { look_.store_release(alloc::LookWord{}); }
    void repair() noexcept {
        if (is_live_()) return;
        if (!alloc::try_begin_repair(look_)) {
            while (!is_live_())
                CRUCIBLE_SPIN_PAUSE;
            return;
        }
        chain_.clear_after_fork();
        rest_ = BoxName{};
        static_cast<void>(repairs_.fetch_add_acq_rel(1));
        alloc::end_repair(look_, 0);
    }

    // Nobody runs now.  With a purger, two rounds of two calls and a slice empty each box, because the
    // first slice can offer a box again.  With none, one slice does.
    void require_end(bool has_purger) noexcept {
        for (std::size_t round = 0; round < 2; ++round) {
            for (std::size_t turn = 0; has_purger && turn < 2; ++turn)
                serve(kHeaps);
            for (HeapRank const rank : core::IndexRange<kHeaps>{})
                heap(rank).run_slice(*this);
        }
        for (HeapRank const rank : core::IndexRange<kHeaps>{}) {
            run_.require(!heap(rank).has_runs(), "a box waits for a purger that does not come");
            run_.require(heap(rank).holds_its_pages(), "a call drops a page that a take gave out");
        }
    }

private:
    [[nodiscard]] static HeapRank rank_of_(BoxName name) noexcept {
        return name_of(core::index<0>()).heap() == name.heap() ? HeapRank{core::StaticIndex<0>{}}
                                                               : HeapRank{core::StaticIndex<1>{}};
    }
    [[nodiscard]] bool is_live_() const noexcept { return alloc::read_look(look_).live().is_some(); }
    void leave_(BoxName next) noexcept {
        while (!next.is_none()) {
            alloc::BoxTurns& turns = heap(rank_of_(next)).turns();
            next = turns.next_in_chain();
            if constexpr (Rule != Missing::leave_each_box) turns.leave_to_owner();
        }
    }

    model::Run run_;
    Heap<Rule> first_heap_{HeapRank{core::StaticIndex<0>{}}};
    Heap<Rule> second_heap_{HeapRank{core::StaticIndex<1>{}}};
    alloc::BoxChain chain_{};
    BoxName rest_{};
    core::Atomic<alloc::LookWord> look_{alloc::LookWord{alloc::SeenLook{}}};
    core::Atomic<std::uint32_t> repairs_{0};
};

constexpr Page kFirstPage = Page{core::StaticIndex<0>{}};
constexpr Page kSecondPage = Page{core::StaticIndex<1>{}};
constexpr HeapRank kFirst = HeapRank{core::StaticIndex<0>{}};
constexpr HeapRank kSecond = HeapRank{core::StaticIndex<1>{}};

// A slice and Uses takes of a heap beside two calls of the purger.
template <Missing Rule, std::uint32_t Uses>
void run_takes(model::Run run) noexcept {
    Process<Rule> process{run};
    process.serve(kHeaps);
    run.threads(
        [&]() noexcept {
            Heap<Rule>& heap = process.heap(kFirst);
            heap.offer(process);
            heap.use(process, kFirstPage);
            if constexpr (Uses == 2) heap.use(process, kSecondPage);
        },
        [&]() noexcept {
            process.serve(kHeaps);
            process.serve(kHeaps);
        });
    process.require_end(true);
}

// The same beside the end of the purger, after which no purger comes.
template <Missing Rule>
void run_end_of_purger(model::Run run) noexcept {
    Process<Rule> process{run};
    process.serve(kHeaps);
    run.threads(
        [&]() noexcept {
            Heap<Rule>& heap = process.heap(kFirst);
            heap.offer(process);
            heap.use(process, kFirstPage);
            heap.run_slice(process);
        },
        [&]() noexcept {
            process.serve(kHeaps);
            process.close();
        });
    process.require_end(false);
}

// A purger whose call has no room for the box, and which ends then.
template <Missing Rule>
void run_full_call(model::Run run) noexcept {
    Process<Rule> process{run};
    process.serve(kHeaps);
    run.threads(
        [&]() noexcept {
            Heap<Rule>& heap = process.heap(kFirst);
            heap.offer(process);
            heap.use(process, kFirstPage);
        },
        [&]() noexcept {
            process.serve(0);
            process.close();
        });
    process.require_end(false);
}

// A chain of two boxes beside the end of the purger, which finds the second box by the link of the first.
// One thread offers the two boxes, so the program stays small.
template <Missing Rule>
void run_end_of_chain(model::Run run) noexcept {
    Process<Rule> process{run};
    process.serve(kHeaps);
    run.threads(
        [&]() noexcept {
            process.heap(kFirst).offer(process);
            process.heap(kSecond).offer(process);
        },
        [&]() noexcept { process.close(); });
    process.require_end(false);
}

// One slow path takes a page of each of two boxes, beside a purger whose call has room for one box.  The
// thread waits for one call at most, in both orders of the takes.  The small form has fewer executions:
// both boxes are full before the purger starts, and the first take needs the box of the first call.
template <Missing Rule, bool IsSmall = false>
void run_two_boxes(model::Run run) noexcept {
    Process<Rule> process{run};
    process.serve(1);
    bool const is_turned = IsSmall || run.pick(2) == 1;
    auto const offer_both = [&process]() noexcept {
        process.heap(kFirst).offer(process);
        process.heap(kSecond).offer(process);
    };
    if constexpr (IsSmall) offer_both();
    run.threads(
        [&]() noexcept {
            if constexpr (!IsSmall) offer_both();
            Heap<Rule>& first = process.heap(is_turned ? kSecond : kFirst);
            Heap<Rule>& second = process.heap(is_turned ? kFirst : kSecond);
            SlowPath path{};
            first.settle(process, second, kFirstPage, path);
            second.settle(process, first, kFirstPage, path);
            run.require(path.calls <= 1, "a slow path waits for two calls");
        },
        [&]() noexcept {
            process.serve(1);
            process.serve(1);
        });
    process.require_end(true);
}

// A tick lets the chunk of one box go, and two takes of the same slow path then need the two pages of the
// other box.  The thread makes one call of its own or waits for one, whichever box the call has room for.
// Both boxes are full before the purger starts.
template <Missing Rule>
void run_tick(model::Run run) noexcept {
    Process<Rule> process{run};
    process.serve(1);
    bool const is_turned = run.pick(2) == 1;
    process.heap(kFirst).offer(process);
    process.heap(kSecond).offer(process);
    run.threads(
        [&]() noexcept {
            Heap<Rule>& leaving = process.heap(is_turned ? kSecond : kFirst);
            Heap<Rule>& staying = process.heap(is_turned ? kFirst : kSecond);
            SlowPath path{};
            leaving.let_chunk_go(process, staying, path);
            staying.settle(process, leaving, kFirstPage, path);
            staying.settle(process, leaving, kSecondPage, path);
            run.require(path.calls <= 1, "a slow path waits for two calls");
        },
        [&]() noexcept {
            process.serve(1);
            process.serve(1);
        });
    process.require_end(true);
}

// Two heaps beside a purger whose call has room for one box.  Each of them can push first, so a take of one
// heap finds its box at each place of the chain.  With BothTake, the second heap makes a take too.
template <Missing Rule, bool BothTake>
void run_two_heaps(model::Run run) noexcept {
    Process<Rule> process{run};
    process.serve(1);
    run.threads(
        [&]() noexcept {
            process.heap(kFirst).offer(process);
            process.heap(kFirst).use(process, kFirstPage);
        },
        [&]() noexcept {
            process.heap(kSecond).offer(process);
            if constexpr (BothTake) process.heap(kSecond).use(process, kFirstPage);
        },
        [&]() noexcept {
            process.serve(1);
            process.serve(1);
        });
    process.require_end(true);
}

// The claim of the purger moves to a second thread after the first one closed the chain.
template <Missing Rule>
void run_second_purger(model::Run run) noexcept {
    Process<Rule> process{run};
    process.serve(kHeaps);
    core::Atomic<std::uint32_t> is_claim_free{0};
    run.threads(
        [&]() noexcept {
            Heap<Rule>& heap = process.heap(kFirst);
            heap.offer(process);
            heap.use(process, kFirstPage);
        },
        [&]() noexcept {
            process.close();
            is_claim_free.store_release(1);
        },
        [&]() noexcept {
            if (is_claim_free.load_acquire() != 0) process.serve(kHeaps);
        });
    process.require_end(true);
}

// How a fork finds the box of the first heap: at one of its turns, and a full one in the chain or in the
// rest of the purger.
enum class AtFork : std::uint8_t {
    idle,
    full,
    full_in_the_rest,
    cancelled,
    read,
    busy,
    done,
};

// Brings the box of the first heap there, in the parent of a fork.
template <Missing Rule>
void bring_to(Process<Rule>& process, AtFork place) noexcept {
    Heap<Rule>& heap = process.heap(kFirst);
    process.serve(kHeaps);
    if (place == AtFork::idle) return;
    heap.offer(process);
    switch (place) {
        case AtFork::full_in_the_rest:
            process.serve(0);
            break;
        case AtFork::cancelled:
            heap.use(process, kFirstPage);
            heap.use(process, kSecondPage);
            break;
        case AtFork::read:
            static_cast<void>(heap.turns().start_read());
            break;
        case AtFork::busy:
            static_cast<void>(heap.turns().start_read());
            heap.turns().start_call();
            break;
        case AtFork::done:
            process.serve(kHeaps);
            break;
        case AtFork::idle:
        case AtFork::full:
        default:
            break;
    }
}

// A fork finds the box at each place.  The thread that forked goes on beside a purger of the child.  With
// Claims, a third thread of the child makes a claim, so its repair can come first.
template <Missing Rule, bool Claims>
void run_child(model::Run run) noexcept {
    constexpr core::FixedArray<AtFork, 7> kPlaces{AtFork::idle,      AtFork::full, AtFork::full_in_the_rest,
                                                  AtFork::cancelled, AtFork::read, AtFork::busy,
                                                  AtFork::done};
    Process<Rule> process{run};
    bring_to(process, kPlaces.at(core::Index<7>::check(run.pick(7)).expect("a pick is below its count")));
    process.fork();
    auto owner = [&]() noexcept {
        Heap<Rule>& heap = process.heap(kFirst);
        heap.use(process, kFirstPage);
        heap.run_slice(process);
    };
    auto purger = [&]() noexcept {
        process.serve(kHeaps);
        process.serve(kHeaps);
    };
    if constexpr (Claims) {
        run.threads(owner, purger, [&]() noexcept { process.repair(); });
    } else {
        run.threads(owner, purger);
    }
    process.require_end(true);
}

// How the word of the due pages goes from the heaps to the purger.
enum class DueWord : std::uint8_t {
    // The epoch of foundation/alloc/RunBox.h.
    whole,
    // A flag that a heap sets, and that the purger clears after each flip.
    flag,
    // An epoch that each heap writes, also over a later one.
    lowered,
    // Only the epoch of the flip counts, and not the one after it.
    only_the_present_epoch,
};

// Two heaps make their page steps beside two flips of the purger.  Each step finds a page that is due after
// the next flip.  The flip must see each page of the epoch before it that a heap told before the flip.
template <DueWord Form>
void run_due_pages(model::Run run) noexcept {
    alloc::DueEpoch due{};
    core::Atomic<std::uint32_t> other_word{0};
    core::Atomic<std::uint32_t> epoch{1};
    core::FixedArray<core::Atomic<std::uint32_t>, kHeaps> told{};
    auto const tell = [&](HeapRank heap) noexcept {
        std::uint32_t const own = epoch.load_acquire();
        if constexpr (Form == DueWord::flag) {
            other_word.store_release(1);
        } else if constexpr (Form == DueWord::lowered) {
            other_word.store_release(own + 1);
        } else {
            due.tell(own);
        }
        told.with_element(heap, [own](core::Atomic<std::uint32_t>& word) noexcept { word.store_release(own); });
    };
    auto const is_due = [&](std::uint32_t now) noexcept {
        if constexpr (Form == DueWord::flag) return other_word.exchange_acq_rel(0) != 0;
        if constexpr (Form == DueWord::lowered) return other_word.load_acquire() >= now;
        // The epoch after a flip counts as due for the flip before it, so this form asks for one that does not.
        if constexpr (Form == DueWord::only_the_present_epoch) return due.is_due(now) && !due.is_due(now + 1);
        return due.is_due(now);
    };
    run.threads([&]() noexcept { tell(kFirst); }, [&]() noexcept { tell(kSecond); },
                [&]() noexcept {
                    for (std::uint32_t before = 1; before <= 2; ++before) {
                        bool const has_page =
                            told.at(kFirst).load_acquire() == before || told.at(kSecond).load_acquire() == before;
                        static_cast<void>(epoch.fetch_add_acq_rel(1));
                        bool const is_seen = is_due(before + 1);
                        run.require(!has_page || is_seen, "a flip does not see a page that is due");
                    }
                });
}

constexpr Missing kWhole = Missing::none;

void run_each_program(model::Run run) noexcept {
    switch (run.pick(7)) {
        case 0:
            return run_takes<kWhole, 1>(run);
        case 1:
            return run_end_of_purger<kWhole>(run);
        case 2:
            return run_full_call<kWhole>(run);
        case 3:
            return run_end_of_chain<kWhole>(run);
        case 4:
            return run_due_pages<DueWord::whole>(run);
        case 5:
            return run_two_boxes<kWhole, true>(run);
        default:
            return run_child<kWhole, false>(run);
    }
}

// The orders of RunBox.h that these programs do not need, each with its reason:
//
//   offer                 The owner reads nothing that the purger wrote before it gave the box back.
//                         A call that ended gives its answer to the load of take_back.
//   withdraw,             The owner writes the turn for its own next offer, and no chain holds the box
//   cancel_or_find_busy   then.
//   and take_back, the
//   stores
//   waits_for_purger      The owner reads the answer only after take_back.
//   cancel_or_find_busy,  A cancelled box shows no run to the purger.  The load of take_back reads this
//   the swap              swap, and the release of put_back goes on over the swap.  After a swap that
//                         failed, the loop loads the turn again.
//   take_back, the load   The swap or the load of cancel_or_find_busy read the last store of the purger.
//   next_in_chain         The exchange that took the chain read the push of the box, and the link stands
//                         before that push.
//   start_read            The swap that follows reads the runs, and the start itself publishes nothing.
//   end_call              The purger wrote the turn itself, so it reads nothing of the owner there.
//   leave_to_owner        The purger read a run of the box only before put_back, whose release goes on
//                         over the exchange.
//   try_push              The link is for the holder of the chain, which gets it with the swap.  The
//                         owner reads nothing of a different heap.
//   take_and_open,        The purger publishes nothing for an owner that pushes next.
//   take_and_close
//   clear_after_fork      The end of the repair publishes it.
//   tell, is_due          The word names an epoch and publishes nothing.  The purger waits one more
//                         period for a word that it reads too late.
//
// It is a question for a person and no permission.  Two parts of the test share the functions.
constexpr ::fixy::TextView kFirstOfLastOrders{"leave_to_owner"};
constexpr ::fixy::TextView kFirstQuestions{"offer: read-modify-write acq_rel: release\n"
                                           "withdraw: store release: relaxed\n"
                                           "waits_for_purger: load acquire: relaxed\n"
                                           "cancel_or_find_busy: cas acq_rel: acquire, release, relaxed\n"
                                           "cancel_or_find_busy: failed cas acquire: relaxed\n"
                                           "cancel_or_find_busy: store release: relaxed\n"
                                           "take_back: load acquire: relaxed\n"
                                           "take_back: store release: relaxed\n"
                                           "next_in_chain: load acquire: relaxed\n"
                                           "start_read: load acquire: relaxed\n"
                                           "start_read: cas acq_rel: acquire\n"
                                           "start_read: failed cas acquire: relaxed\n"
                                           "end_call: read-modify-write acq_rel: release\n"};
constexpr ::fixy::TextView kLastQuestions{"leave_to_owner: read-modify-write acq_rel: acquire, release, relaxed\n"
                                          "try_push: load acquire: relaxed\n"
                                          "try_push: store release: relaxed\n"
                                          "try_push: cas acq_rel: release\n"
                                          "try_push: failed cas acquire: relaxed\n"
                                          "take_and_open: read-modify-write acq_rel: acquire\n"
                                          "take_and_close: read-modify-write acq_rel: acquire\n"
                                          "clear_after_fork: store release: relaxed\n"
                                          "tell: load acquire: relaxed\n"
                                          "tell: cas acq_rel: acquire, release, relaxed\n"
                                          "tell: failed cas acquire: relaxed\n"
                                          "is_due: load acquire: relaxed\n"};

}  // namespace

int main() {
    // The first turn of a wait comes from the slice, and each later one from the pause before it.
    constexpr model::Limits kEach{.idle_pauses = 1};
    // Three threads have too many executions, so their search has a bound.  A green answer holds for
    // the executions with at most so many preemptions.
    model::Limits const bounded{.preemptions = is_large_run() ? 3U : 2U, .idle_pauses = 1};
    if (is_large_run() || is_part_run("two_heaps"))
        expect_success("two heaps and a call with room for one box", run_two_heaps<kWhole, false>, bounded);
    if (is_large_run()) expect_success("the same with two takes", run_two_heaps<kWhole, true>, bounded);
    if (is_large_run() || is_part_run("claim"))
        expect_success("a child with a claim", run_child<kWhole, true>, bounded);
    if (is_large_run()) expect_success("a second purger", run_second_purger<kWhole>, bounded);
    if (is_part_run("first_orders")) {
        expect_orders("RunBox.h", kFirstQuestions, run_each_program, kEach, {.until = kFirstOfLastOrders});
        return 0;
    }
    if (is_part_run("last_orders")) {
        expect_orders("RunBox.h", kLastQuestions, run_each_program, kEach, {.from = kFirstOfLastOrders});
        return 0;
    }
    if (is_large_run() || is_part_run("two_heaps") || is_part_run("claim")) return 0;
    constexpr ::fixy::TextView kRace{"a data race"};
    constexpr ::fixy::TextView kWaits{"a box waits for a purger that does not come"};
    expect_success("a take beside two calls", run_takes<kWhole, 1>, kEach);
    expect_success("two takes beside two calls", run_takes<kWhole, 2>, kEach);
    expect_success("a take beside the end of the purger", run_end_of_purger<kWhole>, kEach);
    expect_success("a take beside a call with no room", run_full_call<kWhole>, kEach);
    expect_success("two boxes beside the end of the purger", run_end_of_chain<kWhole>, kEach);
    expect_success("a second purger", run_second_purger<kWhole>, bounded);
    expect_success("two boxes of one slow path", run_two_boxes<kWhole>, kEach);
    constexpr ::fixy::TextView kTwice{"a slow path waits for two calls"};
    expect_failure("a wait with the other box in the chain", kTwice, run_two_boxes<Missing::cancel_the_other_boxes>,
                   kEach);
    expect_failure("an offer after a wait", kTwice, run_two_boxes<Missing::keep_after_a_wait>, kEach);
    expect_failure("a box that is busy before the call has room for it", kTwice,
                   run_two_boxes<Missing::read_before_the_call>, kEach);
    expect_success("a tick and two takes of one slow path", run_tick<kWhole>, kEach);
    expect_failure("an offer after the call of a tick", kTwice, run_tick<Missing::count_the_call_of_a_tick>, kEach);
    expect_success("a child of a fork", run_child<kWhole, false>, kEach);
    expect_success("two page steps beside two flips", run_due_pages<DueWord::whole>, kEach);
    constexpr ::fixy::TextView kLost{"a flip does not see a page that is due"};
    expect_failure("a word of the due pages that the purger clears", kLost, run_due_pages<DueWord::flag>, kEach);
    expect_failure("a step of an earlier epoch over a later one", kLost, run_due_pages<DueWord::lowered>, kEach);
    expect_failure("a word of the next epoch that hides the present one", kLost,
                   run_due_pages<DueWord::only_the_present_epoch>, kEach);
    expect_failure("a take with no look at the box", kRace, run_takes<Missing::settle_before_a_use, 1>, kEach);
    expect_failure("a link after the start", kWaits, run_two_heaps<Missing::link_before_the_start, true>, bounded);
    expect_failure("a purger that ends with a full box", kWaits, run_end_of_purger<Missing::leave_each_box>, kEach);
    expect_failure("a purger that ends with an open chain", kWaits, run_end_of_purger<Missing::close_the_chain>, kEach);
    expect_failure("a child with the count of its parent", kWaits, run_child<Missing::count_the_repairs, false>, kEach);
    expect_failure("a purger of a child before the repair", kRace, run_child<Missing::serve_after_the_repair, false>,
                   kEach);
    return 0;
}
