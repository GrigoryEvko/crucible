// No heap has two users at one time, no heap gets lost, and no idle heap keeps its memory
// while no thread watches, in each execution of some small programs.
//
// The programs call the seat of a heap and the word of the watcher of
// foundation/alloc/HeapSeat.h.  A heap here is a seat, a plain word that stands for its
// memory, and an inbox.  Each user of a heap writes the plain word, so two users at one time
// are a data race, and so is a user that does not see the writes of the last one.
//
// The stack of the orphans is one word with a bit for each heap, because the stacks of
// foundation/alloc/Orphans.h need a table in mapped memory.  Its push and its pop have the
// orders of NodeStacks.  A thread that sleeps for good ends here, and the test holds the
// proof of its parked heap.  The steps of a watcher follow each other with no timer.
//
// Two rules hold a green answer.  When each thread sleeps and no thread watches, no idle
// heap holds memory.  And a watcher that finds an idle heap with memory sleeps only when a
// different thread takes the duty.  The second rule is necessary, because a later sleeper
// can hide the defect from the first one.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <foundation/Linear.h>
#include <foundation/alloc/HeapSeat.h>
#include <foundation/core/Atomic.h>

#include <cstdint>
#include <utility>

namespace {

namespace model = crucible::test::model;
namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
using alloc::HeapSeat;
using alloc::OrphanedHeap;
using alloc::ParkedHeap;
using alloc::PurgingHeap;
using alloc::SeatEpoch;
using alloc::SeatRest;
using alloc::SeatReturn;
using alloc::SilentWatch;
using alloc::StepEnd;
using alloc::WatchDuty;
using alloc::WatcherWord;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using model::is_large_run;
using model::is_part_run;

// The rule that a program leaves out.
enum class Missing : std::uint8_t {
    none,
    // A thread that lost its heap in its sleep leaves it.
    leave_a_lost_heap,
    // A claim leaves an orphan that a step has.
    leave_a_purged_orphan,
    // A step pushes the heap of a thread that came back during the step.
    push_after_a_step,
    // A step tells the seat that it emptied the heap.
    settle,
    // A watcher reads each seat one more time after it gave its duty up.
    second_read,
    // A watcher takes the duty back when it finds an idle heap with memory.
    take_back,
    // A thread that ends asks for a watcher.
    ask_at_the_end,
    // A thread that stepped while it was awake goes silent as a watcher does.
    go_silent_awake,
    // A thread that keeps the duty over a sleep steps after it.
    step_after_a_sleep,
    // The cell of a thread that ends names the sentinel before the thread gives its heap up.
    leave_the_cell_first,
};

constexpr std::uint32_t kHeaps = 2;
// The heap of the first thread, and the heap of the first watcher.
constexpr std::uint32_t kHeap = 0;
constexpr std::uint32_t kHeapOfWatcher = 1;

// What a thread that sleeps for good keeps: the proof of its heap, and the duty while it is
// the first watcher.  Only that thread reaches it.  A sleeper that is left at the end of the
// program wakes.
struct[[= ::foundation::linear::scope_end_door{}]] Sleeper final {
    Sleeper() noexcept = default;
    Sleeper(Sleeper const&) = delete("a thread sleeps in one place");
    Sleeper& operator=(Sleeper const&) = delete("a thread sleeps in one place");
    ~Sleeper() {
        parked.take().match([](ParkedHeap held) noexcept { static_cast<void>(std::move(held).wake()); },
                            []() noexcept {});
        std::move(duty).expect_none("the first watcher takes its duty before the program ends");
    }

    ::fixy::Option<ParkedHeap> parked{};
    ::fixy::Option<WatchDuty> duty{};
};

struct Heap final {
    HeapSeat seat{};
    // The blocks that other threads freed.
    core::Atomic<std::uint32_t> inbox{0};
    // The memory of the heap, which only its user reaches.
    std::uint32_t memory = 0;
    Sleeper sleeper{};
};

template <Missing Rule>
class Hall final {
public:
    explicit Hall(model::Run run) noexcept : run_{run} {
        for (std::uint32_t index = 0; index < kHeaps; ++index)
            heap_(index).seat.hold_fresh();
    }

    // A thread uses its heap, sleeps and wakes, as many times as sleeps tells.  At the end it
    // uses the heap that it has then.
    void sleep_and_wake(std::uint32_t sleeps) noexcept {
        for (std::uint32_t sleep = 0; sleep < sleeps; ++sleep) {
            use_(kHeap);
            ParkedHeap parked = heap_(kHeap).seat.park(read_epoch_());
            if (std::move(parked).wake() == SeatReturn::lost && Rule != Missing::leave_a_lost_heap)
                return static_cast<void>(claim());
        }
        use_(kHeap);
    }

    // A thread claims a heap and uses it.  With no orphan it has a fresh heap, which no
    // other thread knows, and the claim gives none.
    [[nodiscard]] ::fixy::Option<std::uint32_t> claim() noexcept {
        for (std::uint32_t mask = orphans_.load_acquire(); mask != 0; mask = orphans_.load_acquire()) {
            std::uint32_t const index = (mask & 1) != 0 ? 0 : 1;
            if (orphans_.cas_acq_rel(mask, mask & (mask - 1)).is_err()) continue;
            if (!heap_(index).seat.try_adopt() && Rule != Missing::leave_a_purged_orphan) continue;
            use_(index);
            return ::fixy::some(index);
        }
        return ::fixy::none;
    }

    // A thread uses its heap and ends, in the order of detach of src/foundation/alloc/Root.cpp:
    // the cell, the seat, the stack.  So a change of that function needs the same change here.
    // The thread then makes one more access through its cell, as a handler of a signal can.
    void end_thread() noexcept {
        use_(kHeap);
        bool const does_cell_name_heap = Rule == Missing::leave_the_cell_first;
        OrphanedHeap ended = heap_(kHeap).seat.retire(read_epoch_());
        if (does_cell_name_heap) use_(kHeap);
        push_(kHeap);
        if constexpr (Rule == Missing::ask_at_the_end) {
            WatcherWord nobody{};
            nobody.ask_for_watcher(std::move(ended));
        } else {
            watcher_.ask_for_watcher(std::move(ended));
        }
    }

    // One step of the watcher over each heap, in the epoch after its flip.  True when a heap
    // gave memory back.
    bool purge(WatchDuty const& duty) noexcept {
        SeatEpoch const now{epoch_.fetch_add_acq_rel(1) + 1};
        bool has_found = false;
        for (std::uint32_t index = 0; index < kHeaps; ++index)
            has_found = purge_one_(duty, index, now) || has_found;
        return has_found;
    }

    // Some steps, for a program that examines the places of the heaps only.
    void step(std::uint32_t steps) noexcept {
        WatchDuty duty = watcher_.try_watch_awake().expect("no other thread of the program watches");
        for (std::uint32_t number = 0; number < steps; ++number)
            static_cast<void>(purge(duty));
        watcher_.release(std::move(duty));
    }

    // A thread that is awake steps until a step finds nothing.  When a different thread
    // watches, that one finds the memory.
    void step_awake() noexcept {
        can_another_watch_.store_release(1);
        ::fixy::Option<WatchDuty> taken = watcher_.try_watch_awake();
        if (taken.is_none()) return;
        WatchDuty duty = std::move(taken).expect("the test above found the duty");
        if constexpr (Rule != Missing::go_silent_awake) return watch(std::move(duty));
        while (purge(duty)) {}
        watcher_.release(std::move(duty));
    }

    // A stage with a clock takes the duty while it is awake, and it keeps the duty over its
    // sleeps.  It parks its heap before each sleep and steps after it.  No other thread
    // steps, so the heap is there when the stage wakes.  At the end the stage sleeps for
    // good.  When a different thread watches, the stage sleeps as each other thread.
    void run_stage(std::uint32_t sleeps) noexcept {
        can_another_watch_.store_release(1);
        ::fixy::Option<WatchDuty> taken = watcher_.try_watch_awake();
        if (taken.is_none()) return sleep_for_good(kHeapOfWatcher);
        WatchDuty duty = std::move(taken).expect("the test above found the duty");
        Heap& heap = heap_(kHeapOfWatcher);
        for (std::uint32_t sleep = 0; sleep < sleeps; ++sleep) {
            use_(kHeapOfWatcher);
            ParkedHeap parked = heap.seat.park(read_epoch_());
            static_cast<void>(purge(duty));
            run_.require(std::move(parked).wake() == SeatReturn::kept, "a thread with the duty lost its heap");
        }
        use_(kHeapOfWatcher);
        heap.sleeper.parked.fill(heap.seat.park(read_epoch_()));
        if constexpr (Rule == Missing::step_after_a_sleep) {
            heap.sleeper.duty.fill(std::move(duty));
        } else {
            watch(std::move(duty));
        }
    }

    // A thread uses its heap and sleeps for good.
    void sleep_for_good(std::uint32_t index) noexcept {
        use_(index);
        ParkedHeap parked = heap_(index).seat.park(read_epoch_());
        can_another_watch_.store_release(1);
        ::fixy::Option<WatchDuty> duty = watcher_.try_watch(parked);
        heap_(index).sleeper.parked.fill(std::move(parked));
        std::move(duty).match([this](WatchDuty held) noexcept { watch(std::move(held)); }, []() noexcept {});
    }

    // A thread with no heap sleeps for good.
    void sleep_with_no_heap() noexcept {
        can_another_watch_.store_release(1);
        watcher_.try_watch_if_wanted().match([this](WatchDuty held) noexcept { watch(std::move(held)); },
                                             []() noexcept {});
    }

    // The watcher gets work, does it with the heap that it has then, and sleeps for good.
    void work_and_sleep(WatchDuty duty) noexcept {
        watcher_.release(std::move(duty));
        ParkedHeap parked = heap_(kHeapOfWatcher).sleeper.parked.take().expect("a parked watcher");
        if (std::move(parked).wake() == SeatReturn::kept) return sleep_for_good(kHeapOfWatcher);
        sleep_with_no_heap();
    }

    // A block of the heap of a thread that sleeps gets free.
    void free_into(std::uint32_t index) noexcept { static_cast<void>(heap_(index).inbox.fetch_add_acq_rel(1)); }

    // The first watcher of a program: it has the duty, its heap is parked, and a step
    // emptied the heap.
    void begin_to_watch() noexcept {
        ParkedHeap parked = heap_(kHeapOfWatcher).seat.park(read_epoch_());
        WatchDuty duty = watcher_.try_watch(parked).expect("no thread watches at the start");
        static_cast<void>(purge(duty));
        heap_(kHeapOfWatcher).sleeper.parked.fill(std::move(parked));
        heap_(kHeapOfWatcher).sleeper.duty.fill(std::move(duty));
    }
    // The duty of the first watcher, for its thread.
    [[nodiscard]] WatchDuty take_duty() noexcept {
        return heap_(kHeapOfWatcher).sleeper.duty.take().expect("the first watcher has the duty");
    }

    // A watcher steps until a step finds nothing, and then it goes silent.
    void watch(WatchDuty duty) noexcept {
        while (purge(duty)) {}
        watch_the_last_step(std::move(duty));
    }

    // A watcher after its last step.
    void watch_the_last_step(WatchDuty duty) noexcept {
        SilentWatch silent = watcher_.go_silent(std::move(duty));
        if (Rule == Missing::second_read || !has_unsettled_(silent)) return std::move(silent).sleep_with_no_duty();
        if constexpr (Rule == Missing::take_back) return std::move(silent).sleep_with_no_duty();
        watcher_.try_take_back(std::move(silent))
            .match([this](WatchDuty again) noexcept { watch(std::move(again)); },
                   [this]() noexcept {
                       run_.require(can_another_watch_.load_acquire() != 0,
                                    "a watcher leaves a heap with memory, and no thread takes the duty");
                   });
    }

    // Each heap has one place: a thread holds it, or it is on the stack.
    void require_one_place() noexcept {
        for (std::uint32_t index = 0; index < kHeaps; ++index) {
            bool const is_on_stack = (orphans_.load_acquire() & bit_(index)) != 0;
            run_.require(heap_(index).seat.is_held() != is_on_stack, "a heap is lost");
        }
    }

    // Each thread sleeps or ended, so no idle heap holds memory.  No step runs, so each
    // sleeper that wakes now gets its heap back.
    void require_rest() noexcept {
        for (std::uint32_t index = 0; index < kHeaps; ++index) {
            Heap& heap = heap_(index);
            run_.require(heap.memory == 0 && heap.inbox.load_acquire() == 0,
                         "an idle heap keeps its memory, and no thread watches");
            heap.sleeper.parked.take().match(
                [this](ParkedHeap parked) noexcept {
                    run_.require(std::move(parked).wake() == SeatReturn::kept, "a step has a heap with no watcher");
                },
                []() noexcept {});
            heap.sleeper.duty.take().match([this](WatchDuty held) noexcept { watcher_.release(std::move(held)); },
                                           []() noexcept {});
        }
    }

private:
    [[nodiscard]] static constexpr std::uint32_t bit_(std::uint32_t index) noexcept {
        return std::uint32_t{1} << index;
    }
    [[nodiscard]] Heap& heap_(std::uint32_t index) noexcept { return index == kHeap ? first_ : second_; }
    [[nodiscard]] SeatEpoch read_epoch_() const noexcept { return SeatEpoch{epoch_.load_acquire()}; }

    // The user of a heap reads and writes its memory.
    void use_(std::uint32_t index) noexcept { heap_(index).memory += 1; }

    void push_(std::uint32_t index) noexcept {
        std::uint32_t const before = orphans_.fetch_or_acq_rel(bit_(index));
        run_.require((before & bit_(index)) == 0, "a heap is on the stack two times");
    }

    [[nodiscard]] bool purge_one_(WatchDuty const& duty, std::uint32_t index, SeatEpoch now) noexcept {
        return heap_(index).seat.try_purge(duty, now).match(
            [this, &duty, index, now](PurgingHeap purging) noexcept {
                Heap& heap = heap_(index);
                bool const has_memory = heap.inbox.exchange_acq_rel(0) != 0 || heap.memory != 0;
                heap.memory = 0;
                SeatRest const rest = Rule == Missing::settle ? SeatRest::some : SeatRest::none;
                bool const is_orphaned = std::move(purging).finish(duty, now, rest) == StepEnd::push_orphan;
                if (is_orphaned && Rule != Missing::push_after_a_step) push_(index);
                return has_memory;
            },
            []() noexcept { return false; });
    }

    [[nodiscard]] bool has_unsettled_(SilentWatch const& silent) noexcept {
        bool has_found = false;
        for (std::uint32_t index = 0; index < kHeaps; ++index)
            has_found = heap_(index).seat.is_unsettled(silent) || has_found;
        return has_found;
    }

    model::Run run_;
    Heap first_{};
    Heap second_{};
    WatcherWord watcher_{};
    core::Atomic<std::uint32_t> epoch_{1};
    // A bit for each heap on the stack of the orphans.
    core::Atomic<std::uint32_t> orphans_{0};
    // One from the time when a thread other than the first watcher can take the duty.
    core::Atomic<std::uint32_t> can_another_watch_{0};
};

// The sleeps and the wakes of a thread beside steps.  Two sleeps in one epoch write the same
// word, so a step can read the word of the first one and take the heap of the second one.
template <Missing Rule, std::uint32_t Sleeps, std::uint32_t Steps>
void run_wake(model::Run run) noexcept {
    Hall<Rule> hall{run};
    run.threads([&]() noexcept { hall.sleep_and_wake(Sleeps); }, [&]() noexcept { hall.step(Steps); });
    hall.require_one_place();
}

// A claim of an orphan beside a step.
template <Missing Rule>
void run_claim(model::Run run) noexcept {
    Hall<Rule> hall{run};
    hall.end_thread();
    run.threads([&]() noexcept { static_cast<void>(hall.claim()); }, [&]() noexcept { hall.step(1); });
    hall.require_one_place();
}

// Two claims of one orphan beside a step.
void run_two_claims(model::Run run) noexcept {
    Hall<Missing::none> hall{run};
    hall.end_thread();
    auto claim = [&]() noexcept { static_cast<void>(hall.claim()); };
    run.threads(claim, claim, [&]() noexcept { hall.step(1); });
    hall.require_one_place();
}

// The end of a thread and a claim beside a step.
void run_end_and_claim(model::Run run) noexcept {
    Hall<Missing::none> hall{run};
    run.threads([&]() noexcept { hall.end_thread(); }, [&]() noexcept { static_cast<void>(hall.claim()); },
                [&]() noexcept { hall.step(1); });
    hall.require_one_place();
}

// What the first watcher of a program does.
enum class First : std::uint8_t {
    // It steps, and it goes silent when a step finds nothing.
    whole,
    // It is after its last step.
    last_step,
    // It gets work, and then it sleeps as each other thread.
    gets_work,
};
// What the second thread does.
enum class Second : std::uint8_t {
    sleep,
    // A block of the heap of the watcher gets free, and then the thread sleeps.
    free_and_sleep,
    // The thread ends.  Its joiner is awake after that, has no heap, and sleeps.
    end_and_join,
};

// A watcher beside a thread that sleeps for good or ends.
template <Missing Rule, First Watcher, Second Other>
void run_silence(model::Run run) noexcept {
    Hall<Rule> hall{run};
    hall.begin_to_watch();
    run.threads(
        [&]() noexcept {
            WatchDuty held = hall.take_duty();
            if constexpr (Watcher == First::whole) return hall.watch(std::move(held));
            if constexpr (Watcher == First::last_step) return hall.watch_the_last_step(std::move(held));
            if constexpr (Watcher == First::gets_work) hall.work_and_sleep(std::move(held));
        },
        [&]() noexcept {
            if constexpr (Other == Second::free_and_sleep) hall.free_into(kHeapOfWatcher);
            if constexpr (Other != Second::end_and_join) return hall.sleep_for_good(kHeap);
            hall.end_thread();
            hall.sleep_with_no_heap();
        });
    hall.require_rest();
}

// A stage that keeps the duty over its sleeps beside a thread that sleeps for good or ends.
// The word of the watcher is free at the start, so either thread can take the duty.
template <Missing Rule, std::uint32_t Sleeps, Second Other>
void run_stage(model::Run run) noexcept {
    Hall<Rule> hall{run};
    run.threads([&]() noexcept { hall.run_stage(Sleeps); },
                [&]() noexcept {
                    if constexpr (Other == Second::free_and_sleep) hall.free_into(kHeapOfWatcher);
                    if constexpr (Other != Second::end_and_join) return hall.sleep_for_good(kHeap);
                    hall.end_thread();
                    hall.sleep_with_no_heap();
                });
    hall.require_rest();
}

// A thread ends, and a second one claims a heap and sleeps, beside a whole watcher.  Its
// joiner has no heap.
void run_silence_with_a_claim(model::Run run) noexcept {
    Hall<Missing::none> hall{run};
    hall.begin_to_watch();
    run.threads([&]() noexcept { hall.watch(hall.take_duty()); },
                [&]() noexcept {
                    hall.end_thread();
                    hall.sleep_with_no_heap();
                },
                [&]() noexcept {
                    ::fixy::Option<std::uint32_t> const claimed = hall.claim();
                    if (claimed.is_none()) return hall.sleep_with_no_heap();
                    for (std::uint32_t const index : claimed)
                        hall.sleep_for_good(index);
                });
    hall.require_rest();
}

// A thread that is awake steps, such as a stage with a clock, beside a thread that frees a
// block and then sleeps.  The first watcher is silent.
template <Missing Rule>
void run_awake_steps(model::Run run) noexcept {
    Hall<Rule> hall{run};
    hall.begin_to_watch();
    hall.watch_the_last_step(hall.take_duty());
    run.threads([&]() noexcept { hall.step_awake(); },
                [&]() noexcept {
                    hall.free_into(kHeapOfWatcher);
                    hall.sleep_for_good(kHeap);
                });
    hall.require_rest();
}

constexpr Missing kWhole = Missing::none;

void run_each_small_program(model::Run run) noexcept {
    switch (run.pick(5)) {
        case 0:
            return run_wake<kWhole, 2, 1>(run);
        case 1:
            return run_two_claims(run);
        case 2:
            return run_end_and_claim(run);
        case 3:
            return run_silence<kWhole, First::whole, Second::free_and_sleep>(run);
        default:
            return run_silence<kWhole, First::last_step, Second::end_and_join>(run);
    }
}

void run_each_program(model::Run run) noexcept {
    switch (run.pick(7)) {
        case 0:
            return run_each_small_program(run);
        case 1:
            return run_wake<kWhole, 2, 2>(run);
        case 2:
            return run_silence<kWhole, First::whole, Second::end_and_join>(run);
        case 3:
            return run_awake_steps<kWhole>(run);
        case 4:
            return run_silence<kWhole, First::gets_work, Second::sleep>(run);
        case 5:
            return run_stage<kWhole, 1, Second::free_and_sleep>(run);
        default:
            return run_silence<kWhole, First::gets_work, Second::end_and_join>(run);
    }
}

// The orders of HeapSeat.h that no program needs, one at a time.  Both fences are necessary
// in their seq_cst form.  So are the release order of a thread that gives its heap up, of a
// step that puts a heap back and of a watcher that ends its duty, and the acquire order of
// each swap that takes a heap or the duty.
//
//   hold_fresh, is_held   No other thread reaches a heap before its first claim, and only
//                         the thread of a heap asks if it is held.
//   try_purge             The swap after the load reads the word again with acquire order.
//   the failed swaps      A thread whose swap fails reads nothing of the heap.  In put_back_
//                         nobody wrote the heap after the word left.
//   the release order of a swap to purging, left or taken
//                         These words publish nothing.  The thread that stores one did not
//                         write the heap before it.
//   try_come_back_        No thread reads the heap through the word held.
//   put_back_, the store  The push after it publishes the heap for a claim, and the end of
//                         the duty publishes it for the next watcher.
//   is_unsettled          It reads no data of the heap.
//   try_watch_if_wanted   The swap after the load reads the word again.
//   ask_for_watcher       The request names no heap.  The fences of retire and of go_silent
//                         give the order to the seats.
//
// It is a question for a person and no permission.
//
// The check of all orders takes too long for one test.  So one test takes the functions of
// the header before kFirstOfLastOrders, and a second one takes the rest.
constexpr ::fixy::TextView kFirstOfLastOrders{"is_unsettled"};
constexpr ::fixy::TextView kFirstQuestions{"hold_fresh: load acquire: relaxed\n"
                                           "hold_fresh: store release: relaxed\n"
                                           "is_held: load acquire: relaxed\n"
                                           "try_purge: load acquire: relaxed\n"
                                           "try_purge: cas acq_rel: acquire\n"
                                           "try_purge: failed cas acquire: relaxed\n"};
constexpr ::fixy::TextView kLastQuestions{"is_unsettled: load acquire: relaxed\n"
                                          "try_come_back_: read-modify-write acq_rel: acquire\n"
                                          "try_come_back_: store release: relaxed\n"
                                          "put_back_: cas acq_rel: release\n"
                                          "put_back_: failed cas acquire: relaxed\n"
                                          "put_back_: store release: relaxed\n"
                                          "try_watch_if_wanted: load acquire: relaxed\n"
                                          "try_watch_if_wanted: cas acq_rel: release\n"
                                          "try_watch_if_wanted: failed cas acquire: relaxed\n"
                                          "ask_for_watcher: load acquire: relaxed\n"
                                          "ask_for_watcher: cas acq_rel: acquire, release, relaxed\n"
                                          "ask_for_watcher: failed cas acquire: relaxed\n"
                                          "try_take_: cas acq_rel: release\n"};

template <class Body>
void expect_first_orders(Body const& body) noexcept {
    expect_orders("HeapSeat.h", kFirstQuestions, body, {}, {.until = kFirstOfLastOrders});
}

template <class Body>
void expect_last_orders(Body const& body) noexcept {
    expect_orders("HeapSeat.h", kLastQuestions, body, {}, {.from = kFirstOfLastOrders});
}

// The sizes for a person.  The command is
//
//   test_model_heap_seat large
//
// It does the check of the orders for each program with two threads, and it takes a bound
// of 2 preemptions for the three threads.  Its result of 2026-12-22: no failure, and the
// same list of orders.
//   a sleep beside a watcher with work       5117 executions
//   an end beside a watcher with work        7221 executions
//   an end beside a stage                    4609 executions
//   a free beside a stage with two sleeps    4644 executions
//   an end and a claim beside a watcher      502054 executions
void check_large_programs() noexcept {
    expect_success("a sleep beside a watcher with work", run_silence<kWhole, First::gets_work, Second::sleep>);
    expect_success("an end beside a watcher with work", run_silence<kWhole, First::gets_work, Second::end_and_join>);
    expect_success("an end beside a stage", run_stage<kWhole, 1, Second::end_and_join>);
    expect_success("a free beside a stage with two sleeps", run_stage<kWhole, 2, Second::free_and_sleep>);
    expect_first_orders(run_each_program);
    expect_last_orders(run_each_program);
    expect_success("an end and a claim beside a watcher", run_silence_with_a_claim,
                   {.executions = 1000000000, .preemptions = 2});
}

}  // namespace

int main() {
    if (is_large_run()) {
        check_large_programs();
        return 0;
    }
    if (is_part_run("first_orders")) {
        expect_first_orders(run_each_small_program);
        return 0;
    }
    if (is_part_run("last_orders")) {
        expect_last_orders(run_each_small_program);
        return 0;
    }
    constexpr ::fixy::TextView kRace{"a data race"};
    constexpr ::fixy::TextView kLost{"a heap is lost"};
    constexpr ::fixy::TextView kKept{"an idle heap keeps its memory"};
    expect_success("a wake beside a step", run_wake<kWhole, 1, 1>);
    expect_success("two wakes beside a step", run_wake<kWhole, 2, 1>);
    expect_success("two wakes beside two steps", run_wake<kWhole, 2, 2>);
    expect_success("a claim beside a step", run_claim<kWhole>);
    expect_success("two claims beside a step", run_two_claims);
    expect_success("an end and a claim beside a step", run_end_and_claim);
    expect_success("a sleep beside a last step", run_silence<kWhole, First::last_step, Second::sleep>);
    expect_success("an end beside a last step", run_silence<kWhole, First::last_step, Second::end_and_join>);
    expect_success("a sleep beside a watcher", run_silence<kWhole, First::whole, Second::sleep>);
    expect_success("a free beside a watcher", run_silence<kWhole, First::whole, Second::free_and_sleep>);
    expect_success("an end beside a watcher", run_silence<kWhole, First::whole, Second::end_and_join>);
    expect_success("steps of an awake thread", run_awake_steps<kWhole>);
    expect_success("a stage that keeps the duty", run_stage<kWhole, 1, Second::free_and_sleep>);
    // Three threads have too many executions, so this search has a bound.  A green answer
    // holds for the executions with at most one preemption.
    expect_success("an end and a claim beside a watcher", run_silence_with_a_claim, {.preemptions = 1});
    expect_failure("a wake that uses a lost heap", kRace, run_wake<Missing::leave_a_lost_heap, 1, 1>);
    expect_failure("a step that pushes no heap", kLost, run_wake<Missing::push_after_a_step, 1, 1>);
    expect_failure("a claim that uses the heap of a step", kRace, run_claim<Missing::leave_a_purged_orphan>);
    expect_failure("a watcher with no second read", kKept,
                   run_silence<Missing::second_read, First::last_step, Second::sleep>);
    expect_failure("a watcher that takes nothing back", kKept,
                   run_silence<Missing::take_back, First::last_step, Second::sleep>);
    expect_failure("an end that leaves the cell last", kRace,
                   run_silence<Missing::leave_the_cell_first, First::last_step, Second::end_and_join>);
    expect_failure("an end that asks nobody", kKept,
                   run_silence<Missing::ask_at_the_end, First::last_step, Second::end_and_join>);
    expect_failure("an awake thread that only ends its duty", kKept, run_awake_steps<Missing::go_silent_awake>);
    expect_failure("a stage that sleeps with the duty and does not step", kKept,
                   run_stage<Missing::step_after_a_sleep, 1, Second::free_and_sleep>);
    // The watcher finds the same heap for ever.
    expect_failure("a step that settles nothing", "an execution has too many",
                   run_silence<Missing::settle, First::last_step, Second::sleep>);
    return 0;
}
