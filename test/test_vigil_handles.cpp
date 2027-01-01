// The table of the handles of the Vigils of the vessel (vessel/torch/vigil_handles.h).
//
//   full       a table of two slots takes two Vigils, and a third gives full
//   stale      a zero, a forged and an old word give stale, and an op of such a
//              word finds no Vigil
//   generation the end of a Vigil ends the generation of its slot, so the old
//              word stays stale after a new Vigil takes the slot.  The next
//              Vigil has the generation plus 2, and a forged word of the
//              generation plus 1 or plus 2 is stale before it
//   retired    a slot retires at the end of its largest live generation: no
//              create takes it again, no word of it names a Vigil, and a
//              table whose slots all retired is full for each create
//   thread     another thread gets wrong_thread while this thread holds the
//              slot, and it holds the slot after a release
//   busy       an open nest of the Vigil refuses the end and the release
//   lend       a body that the table lends the Vigil to ends it with no open
//              nest.  The word is then stale, and no door reads the ended Vigil
//   brand      a create on a second thread while this thread holds a live
//              Vigil gives wrong_thread, and the Vigil of the create ends
//   op claim   the first op of a free slot claims it, and another thread then
//              finds no Vigil
//   recorder   the read of the recorder claims nothing.  It gives the recorder of
//              the live Vigil to the thread that holds the slot.  It gives no
//              value to another thread, for a free slot, after the end of the
//              Vigil, and for the old word while a new Vigil has the slot
//   race      one thread ends the Vigil while a second thread claims it,
//              reads it and releases it in a loop.  ThreadSanitizer runs the
//              case too
//
// Each Vigil comes from mint_box, as crucible_create makes it.

#include "../vessel/torch/vigil_handles.h"

#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

using crucible::Vigil;
using crucible::VigilRecorder;
using crucible::vessel::HandleRefusal;
using crucible::vessel::VigilHandle;
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

// A table of two slots, so that a test reaches full with two Vigils.
using Table = crucible::vessel::VigilHandleTable<2>;

// The word of the slot and the generation.
[[nodiscard]] constexpr VigilHandle word_of(std::uint32_t slot, std::uint32_t generation) noexcept {
    return VigilHandle{(std::uint64_t{generation} << crucible::vessel::kGenerationShift) | slot};
}

// The word of a handle holds the live generation of its Vigil, and word_of
// builds the same word from numbers.  The first Vigil of a slot has the
// generation 1.
static_assert(crucible::vessel::handle_of(crucible::vessel::VigilSlotIndex::check(1).expect("slot 1"),
                                          crucible::vessel::FreeVigilGeneration{}.started())
              == word_of(1, 1));

// The result of the record of an op names no part of a Vigil, at each depth of a pointer.
static_assert(crucible::vessel::names_vigil(^^crucible::Vigil&) && crucible::vessel::names_vigil(^^crucible::Vigil*)
              && crucible::vessel::names_vigil(^^crucible::Vigil const* const*)
              && crucible::vessel::names_vigil(^^::fixy::Option<::fixy::Ref<crucible::VigilRecorder>>)
              && !crucible::vessel::names_vigil(^^unsigned long**));

// A new Vigil on the heap.
[[nodiscard]] ::fixy::Box<Vigil> make_vigil() noexcept {
    return ::fixy::mint_box_built<Vigil>(::foundation::effects::testing::test().alloc, []() noexcept {
        return crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, Vigil::Config{});
    });
}

// The handle of a new Vigil that the table admits.
[[nodiscard]] VigilHandle admit(Table& table) noexcept {
    return table.admit(make_vigil()).expect("the table has a free slot and the thread holds no other Vigil");
}

// True when a create on the table gives full.  The Vigil of the create ends.
[[nodiscard]] bool is_table_full(Table& table) noexcept {
    return table.admit(make_vigil())
        .match([](VigilHandle) noexcept { return false; },
               [](HandleRefusal refused) noexcept { return refused == HandleRefusal::full; });
}

// The refusal of a lend of the Vigil of the handle, or no value when the table
// lends it.
[[nodiscard]] ::fixy::Option<HandleRefusal> refusal_of_hold(Table& table, VigilHandle handle) noexcept {
    return table.with_held_vigil(
        handle, [](Vigil&) noexcept { return ::fixy::Option<HandleRefusal>{::fixy::none}; },
        [](HandleRefusal refused) noexcept { return ::fixy::Option<HandleRefusal>::some(refused); });
}

// True when an op of the calling thread gets the recorder of the Vigil of the handle.
[[nodiscard]] bool is_recording(Table& table, VigilHandle handle) noexcept {
    return table.with_recorder(handle, [](VigilRecorder&) noexcept { return true; }, [] noexcept { return false; });
}

// True when a hold of the handle gives the refusal.
[[nodiscard]] bool is_refused_as(Table& table, VigilHandle handle, HandleRefusal expected) noexcept {
    return refusal_of_hold(table, handle)
        .match([expected](HandleRefusal refused) noexcept { return refused == expected; },
               [] noexcept { return false; });
}

// True when the calling thread holds the Vigil of the handle.
[[nodiscard]] bool is_held(Table& table, VigilHandle handle) noexcept {
    return refusal_of_hold(table, handle).is_none();
}

// The compiled bit of the Vigil of the handle, or no value when the table does
// not lend the Vigil to the calling thread.
[[nodiscard]] ::fixy::Option<bool> compiled_of(Table& table, VigilHandle handle) noexcept {
    return table.with_held_vigil(
        handle, [](Vigil& vigil) noexcept { return ::fixy::Option<bool>::some(vigil.is_compiled()); },
        [](HandleRefusal) noexcept { return ::fixy::Option<bool>{::fixy::none}; });
}

// The refusal of the end of the Vigil of the handle, or no value when the
// Vigil ended.
[[nodiscard]] ::fixy::Option<HandleRefusal> refusal_of_end(Table& table, VigilHandle handle) noexcept {
    return table.withdraw(handle).match(
        [](::fixy::Box<Vigil> ended) noexcept {
            static_cast<void>(ended);
            return ::fixy::Option<HandleRefusal>{::fixy::none};
        },
        [](HandleRefusal refused) noexcept { return ::fixy::Option<HandleRefusal>::some(refused); });
}

// Ends the Vigil of the handle, which the calling thread can hold.
void end_vigil(Table& table, VigilHandle handle) noexcept {
    CRUCIBLE_FATAL_INVARIANT(refusal_of_end(table, handle).is_none());
}

// The refusal of a release of the handle, or no value when the thread gave
// the handle up.
[[nodiscard]] ::fixy::Option<HandleRefusal> refusal_of_release(Table& table, VigilHandle handle) noexcept {
    return table.release(handle).match(
        [](::fixy::Unit) noexcept { return ::fixy::Option<HandleRefusal>{::fixy::none}; },
        [](HandleRefusal refused) noexcept { return ::fixy::Option<HandleRefusal>::some(refused); });
}

// The value of body, which runs on a second thread that the call joins.
template <class Body>
[[nodiscard]] auto on_other_thread(Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body))
                            .expect("the host starts the thread of the test");
    return values.at(::fixy::index<0>());
}

void test_full(TestRunnerCtx const& test) {
    Table table{};
    CRUCIBLE_FATAL_INVARIANT(table.has_free_slot());
    const VigilHandle first = admit(table);
    const VigilHandle second = admit(table);
    CRUCIBLE_FATAL_INVARIANT(first == word_of(0, 1));
    CRUCIBLE_FATAL_INVARIANT(second == word_of(1, 1));
    CRUCIBLE_FATAL_INVARIANT(!table.has_free_slot());
    CRUCIBLE_FATAL_INVARIANT(is_table_full(table));
    CRUCIBLE_FATAL_INVARIANT(is_held(table, first) && is_held(table, second));
    end_vigil(table, first);
    end_vigil(table, second);
    pass(test, "  test_full: PASSED\n");
}

void test_stale_and_forged_words(TestRunnerCtx const& test) {
    Table table{};
    const VigilHandle live = admit(table);
    // The word 0, the generation plus 1, the next live generation, a bit
    // between the index and the generation, a slot past the table, a free
    // slot, generation 0 of slot 1, and each bit.
    const ::fixy::FixedArray<VigilHandle, 8> forged{
        VigilHandle{0},
        word_of(0, 2),
        word_of(0, 3),
        word_of(5, 1),
        VigilHandle{live.raw() | (std::uint64_t{1} << 8)},
        word_of(1, 1),
        VigilHandle{1},
        VigilHandle{~std::uint64_t{0}},
    };
    for (const VigilHandle word : forged) {
        CRUCIBLE_FATAL_INVARIANT(is_refused_as(table, word, HandleRefusal::stale));
        CRUCIBLE_FATAL_INVARIANT(!is_recording(table, word));
        CRUCIBLE_FATAL_INVARIANT(refusal_of_end(table, word).is_some());
    }
    CRUCIBLE_FATAL_INVARIANT(is_held(table, live));
    CRUCIBLE_FATAL_INVARIANT(is_recording(table, live));
    end_vigil(table, live);
    pass(test, "  test_stale_and_forged_words: PASSED\n");
}

void test_generation(TestRunnerCtx const& test) {
    Table table{};
    const VigilHandle old_word = admit(table);
    end_vigil(table, old_word);
    CRUCIBLE_FATAL_INVARIANT(is_refused_as(table, old_word, HandleRefusal::stale));
    const bool is_second_end_stale =
        refusal_of_end(table, old_word)
            .match([](HandleRefusal refused) noexcept { return refused == HandleRefusal::stale; },
                   [] noexcept { return false; });
    CRUCIBLE_FATAL_INVARIANT(is_second_end_stale);
    // The slot is free with the generation 2, the old generation plus 1.  A
    // forged word of that generation is stale, and so is a forged word of
    // the generation 3, which the next Vigil of the slot gets: the slot holds
    // no Vigil, and only the word of a live Vigil names one.
    CRUCIBLE_FATAL_INVARIANT(is_refused_as(table, word_of(0, 2), HandleRefusal::stale));
    CRUCIBLE_FATAL_INVARIANT(is_refused_as(table, word_of(0, 3), HandleRefusal::stale));
    CRUCIBLE_FATAL_INVARIANT(!is_recording(table, word_of(0, 2)));
    const VigilHandle new_word = admit(table);
    CRUCIBLE_FATAL_INVARIANT(new_word == word_of(0, 3));
    CRUCIBLE_FATAL_INVARIANT(is_refused_as(table, old_word, HandleRefusal::stale));
    CRUCIBLE_FATAL_INVARIANT(is_refused_as(table, word_of(0, 2), HandleRefusal::stale));
    CRUCIBLE_FATAL_INVARIANT(!is_recording(table, old_word));
    CRUCIBLE_FATAL_INVARIANT(is_held(table, new_word));
    end_vigil(table, new_word);
    pass(test, "  test_generation: PASSED\n");
}

// The last generations of a slot.  The slots of the table start at the free
// generation 0xFFFFFFFA, so each slot takes two Vigils, with the generations
// 0xFFFFFFFB and 0xFFFFFFFD, and then it retires.  No create takes a retired
// slot, and no word of it names a Vigil: not an old word, not the retired
// generation, not the largest word, and not the generation 1, which a wrap of
// the generation gave to the next Vigil.  A table whose slots all retired is
// full for each create.
void test_retired_slots(TestRunnerCtx const& test) {
    Table table{crucible::vessel::VigilSlotGeneration::of_own_word(0xFFFFFFFAU)
                    .try_free()
                    .expect("an even word below the retired word is a free generation")};
    const VigilHandle early = admit(table);
    CRUCIBLE_FATAL_INVARIANT(early == word_of(0, 0xFFFFFFFBU));
    end_vigil(table, early);
    const VigilHandle last = admit(table);
    CRUCIBLE_FATAL_INVARIANT(last == word_of(0, 0xFFFFFFFDU) && is_held(table, last));
    CRUCIBLE_FATAL_INVARIANT(is_refused_as(table, early, HandleRefusal::stale));
    end_vigil(table, last);

    const ::fixy::FixedArray<VigilHandle, 6> words_of_retired_slot{
        early, last, word_of(0, 0xFFFFFFFEU), word_of(0, 0xFFFFFFFFU), word_of(0, 1), VigilHandle{0},
    };
    for (const VigilHandle word : words_of_retired_slot) {
        CRUCIBLE_FATAL_INVARIANT(is_refused_as(table, word, HandleRefusal::stale));
        CRUCIBLE_FATAL_INVARIANT(!is_recording(table, word));
    }

    // The next Vigil takes the second slot, and the table is then full: the
    // first slot retired, and the second one holds a Vigil.
    CRUCIBLE_FATAL_INVARIANT(table.has_free_slot());
    const VigilHandle other = admit(table);
    CRUCIBLE_FATAL_INVARIANT(other == word_of(1, 0xFFFFFFFBU));
    CRUCIBLE_FATAL_INVARIANT(!table.has_free_slot() && is_table_full(table));
    end_vigil(table, other);
    const VigilHandle other_last = admit(table);
    CRUCIBLE_FATAL_INVARIANT(other_last == word_of(1, 0xFFFFFFFDU));
    end_vigil(table, other_last);

    // Each slot retired, so each later create gives full.
    for (int turn = 0; turn < 3; ++turn) {
        CRUCIBLE_FATAL_INVARIANT(!table.has_free_slot() && is_table_full(table));
    }
    for (const VigilHandle word : words_of_retired_slot) {
        CRUCIBLE_FATAL_INVARIANT(is_refused_as(table, word, HandleRefusal::stale));
    }
    pass(test, "  test_retired_slots: PASSED\n");
}

void test_wrong_thread_and_release(TestRunnerCtx const& test) {
    Table table{};
    const VigilHandle handle = admit(table);
    const bool is_refused_beside = on_other_thread([&table, handle] noexcept {
        return is_refused_as(table, handle, HandleRefusal::wrong_thread) && !is_recording(table, handle)
            && refusal_of_end(table, handle).is_some() && refusal_of_release(table, handle).is_some();
    });
    CRUCIBLE_FATAL_INVARIANT(is_refused_beside);
    CRUCIBLE_FATAL_INVARIANT(is_held(table, handle));
    // Only the op of the other thread counts: no op of the holder and no refused entry.
    CRUCIBLE_FATAL_INVARIANT(is_recording(table, handle) && table.foreign_ops(handle) == 1);

    CRUCIBLE_FATAL_INVARIANT(refusal_of_release(table, handle).is_none());
    const bool is_taken_beside = on_other_thread([&table, handle] noexcept {
        const bool is_taken = is_held(table, handle) && compiled_of(table, handle).is_some();
        return is_taken && refusal_of_release(table, handle).is_none();
    });
    CRUCIBLE_FATAL_INVARIANT(is_taken_beside);
    CRUCIBLE_FATAL_INVARIANT(is_held(table, handle));
    end_vigil(table, handle);
    // The next Vigil of the slot starts its own count.
    const VigilHandle next = admit(table);
    CRUCIBLE_FATAL_INVARIANT(table.foreign_ops(next) == 0 && table.foreign_ops(VigilHandle{~std::uint64_t{0}}) == 0);
    end_vigil(table, next);
    pass(test, "  test_wrong_thread_and_release: PASSED\n");
}

// A foreign thread that read the handle of a Vigil counts after the next Vigil took the slot.  The late op
// counts for neither, and the count of the next Vigil goes on.
void test_a_late_foreign_op_counts_for_no_later_vigil(TestRunnerCtx const& test) {
    const VigilHandle first = word_of(1, 1);
    const VigilHandle next = word_of(1, 3);
    crucible::vessel::ForeignOpCount count{};
    count.add(first);
    count.add(first);
    CRUCIBLE_FATAL_INVARIANT(count.count_of(first) == 2 && count.count_of(next) == 0);
    count.add(next);
    count.add(first);
    CRUCIBLE_FATAL_INVARIANT(count.count_of(next) == 1 && count.count_of(first) == 0);
    count.add(next);
    CRUCIBLE_FATAL_INVARIANT(count.count_of(next) == 2);
    pass(test, "  test_a_late_foreign_op_counts_for_no_later_vigil: PASSED\n");
}

void test_busy(TestRunnerCtx const& test) {
    Table table{};
    const VigilHandle handle = admit(table);
    const auto is_busy = [](::fixy::Option<HandleRefusal> refused) noexcept {
        return refused.match([](HandleRefusal reason) noexcept { return reason == HandleRefusal::busy; },
                             [] noexcept { return false; });
    };
    const bool has_recorder = table.with_recorder(
        handle,
        [&table, handle, is_busy](VigilRecorder& recorder) noexcept {
            recorder.with_op_nest([&table, handle, is_busy](crucible::VigilOpNest const&) noexcept {
                CRUCIBLE_FATAL_INVARIANT(is_busy(refusal_of_end(table, handle)));
                CRUCIBLE_FATAL_INVARIANT(is_busy(refusal_of_release(table, handle)));
                CRUCIBLE_FATAL_INVARIANT(is_held(table, handle));
            });
            return true;
        },
        [] noexcept { return false; });
    CRUCIBLE_FATAL_INVARIANT(has_recorder);
    end_vigil(table, handle);
    pass(test, "  test_busy: PASSED\n");
}

// A body ends the Vigil that the table lends to it, as code of Python does when it ends its
// session inside of a replay.  The body reads the Vigil before the end and not after it, and
// neither door reads it after the body.  AddressSanitizer sees a read of the ended Vigil.
void test_end_inside_of_a_lend(TestRunnerCtx const& test) {
    Table table{};
    const VigilHandle first = admit(table);
    const bool is_ended_by_entry = table.with_held_vigil(
        first,
        [&table, first](Vigil& vigil) noexcept {
            return !vigil.is_compiled() && refusal_of_end(table, first).is_none();
        },
        [](HandleRefusal) noexcept { return false; });
    CRUCIBLE_FATAL_INVARIANT(is_ended_by_entry && is_refused_as(table, first, HandleRefusal::stale));

    const VigilHandle second = admit(table);
    CRUCIBLE_FATAL_INVARIANT(second == word_of(0, 3));
    const bool is_ended_by_op = table.with_recorder(
        second, [&table, second](VigilRecorder&) noexcept { return refusal_of_end(table, second).is_none(); },
        [] noexcept { return false; });
    CRUCIBLE_FATAL_INVARIANT(is_ended_by_op && is_refused_as(table, second, HandleRefusal::stale));
    CRUCIBLE_FATAL_INVARIANT(table.has_free_slot());
    pass(test, "  test_end_inside_of_a_lend: PASSED\n");
}

void test_brand_of_another_thread(TestRunnerCtx const& test) {
    Table table{};
    const VigilHandle handle = admit(table);
    const bool is_create_refused = on_other_thread([&table] noexcept {
        return table.admit(make_vigil())
            .match([](VigilHandle) noexcept { return false; },
                   [](HandleRefusal refused) noexcept { return refused == HandleRefusal::wrong_thread; });
    });
    CRUCIBLE_FATAL_INVARIANT(is_create_refused);
    CRUCIBLE_FATAL_INVARIANT(table.has_free_slot());

    // After the release, no thread holds a live claim of the brand, so the
    // other thread makes a Vigil, and it ends it.
    CRUCIBLE_FATAL_INVARIANT(refusal_of_release(table, handle).is_none());
    const bool is_create_taken = on_other_thread([&table] noexcept {
        return table.admit(make_vigil())
            .match([&table](VigilHandle made) noexcept { return refusal_of_end(table, made).is_none(); },
                   [](HandleRefusal) noexcept { return false; });
    });
    CRUCIBLE_FATAL_INVARIANT(is_create_taken);
    end_vigil(table, handle);
    pass(test, "  test_brand_of_another_thread: PASSED\n");
}

void test_op_claims_a_free_slot(TestRunnerCtx const& test) {
    Table table{};
    const VigilHandle handle = admit(table);
    CRUCIBLE_FATAL_INVARIANT(refusal_of_release(table, handle).is_none());
    CRUCIBLE_FATAL_INVARIANT(is_recording(table, handle));
    const bool is_refused_beside = on_other_thread([&table, handle] noexcept {
        return !is_recording(table, handle) && is_refused_as(table, handle, HandleRefusal::wrong_thread);
    });
    CRUCIBLE_FATAL_INVARIANT(is_refused_beside);
    end_vigil(table, handle);
    pass(test, "  test_op_claims_a_free_slot: PASSED\n");
}

// True when the table gives the calling thread a recorder for the handle, with no
// claim of the slot.
[[nodiscard]] bool has_held_recorder(Table const& table, VigilHandle handle) noexcept {
    return table.has_held_recorder(handle);
}

// True when a nest is open on the Vigil that a C entry gets for the handle.
[[nodiscard]] bool has_open_nest(Table& table, VigilHandle handle) noexcept {
    return table.with_held_vigil(
        handle, [](Vigil& vigil) noexcept { return crucible::vessel::is_busy(vigil); },
        [](HandleRefusal) noexcept { return false; });
}

// True when the recorder that an op gets is the recorder of the Vigil that a C
// entry gets for the same handle: a nest of the recorder is open on that Vigil.
[[nodiscard]] bool is_recorder_of_own_vigil(Table& table, VigilHandle handle) noexcept {
    if (!has_held_recorder(table, handle) || has_open_nest(table, handle)) return false;
    return table.with_recorder(
        handle,
        [&table, handle](VigilRecorder& recorder) noexcept {
            return recorder.with_op_nest(
                [&table, handle](crucible::VigilOpNest const&) noexcept { return has_open_nest(table, handle); });
        },
        [] noexcept { return false; });
}

void test_held_recorder(TestRunnerCtx const& test) {
    Table table{};
    const VigilHandle first = admit(table);
    const VigilHandle beside = admit(table);
    CRUCIBLE_FATAL_INVARIANT(is_recorder_of_own_vigil(table, first) && is_recorder_of_own_vigil(table, beside));
    const ::fixy::FixedArray<VigilHandle, 4> forged{VigilHandle{0}, word_of(0, 2), word_of(0, 3), word_of(5, 1)};
    for (const VigilHandle word : forged) {
        CRUCIBLE_FATAL_INVARIANT(!has_held_recorder(table, word));
    }

    // A second thread gets no recorder while this thread holds the slot.  After
    // the release no thread gets one, because the read claims nothing, and the
    // claim of the second thread gives it the recorder.  That claim needs the
    // release of each Vigil of this thread, because one thread at a time holds the
    // producer role.
    CRUCIBLE_FATAL_INVARIANT(on_other_thread([&table, first] noexcept { return !has_held_recorder(table, first); }));
    CRUCIBLE_FATAL_INVARIANT(refusal_of_release(table, first).is_none());
    CRUCIBLE_FATAL_INVARIANT(!has_held_recorder(table, first) && has_held_recorder(table, beside));
    CRUCIBLE_FATAL_INVARIANT(refusal_of_release(table, beside).is_none());
    CRUCIBLE_FATAL_INVARIANT(on_other_thread([&table, first] noexcept {
        return !has_held_recorder(table, first) && is_held(table, first) && has_held_recorder(table, first)
            && refusal_of_release(table, first).is_none();
    }));

    // The end of the Vigil ends the read of its recorder, on the thread that held
    // the slot.  A new Vigil takes the slot, and only its own word gives it.
    CRUCIBLE_FATAL_INVARIANT(is_held(table, beside) && is_held(table, first) && has_held_recorder(table, first));
    end_vigil(table, first);
    CRUCIBLE_FATAL_INVARIANT(!has_held_recorder(table, first));
    const VigilHandle next = admit(table);
    CRUCIBLE_FATAL_INVARIANT(next == word_of(0, 3));
    CRUCIBLE_FATAL_INVARIANT(!has_held_recorder(table, first) && is_recorder_of_own_vigil(table, next));
    CRUCIBLE_FATAL_INVARIANT(is_recorder_of_own_vigil(table, beside));
    end_vigil(table, next);
    end_vigil(table, beside);
    pass(test, "  test_held_recorder: PASSED\n");
}

// The counts of the second thread of the race: the claims that read the
// Vigil, and the claims that another thread refused.
struct RaceCounts {
    std::uint32_t reads = 0;
    std::uint32_t refusals = 0;
};

// The iterations of the race.  Each one makes a Vigil and ends it.
constexpr std::uint32_t kRaceIterations = 32;

// The reads of the second thread before the first thread tries the end, so
// that the end comes while the second thread claims and reads in its loop.
constexpr std::uint32_t kReadsBeforeEnd = 16;

// The loop of the second thread of the race: a claim of the Vigil, a read of
// it and a release, until the handle is stale.  Each read counts in
// reads_seen, which the first thread waits on.
[[nodiscard]] RaceCounts read_until_stale(Table& table, ::fixy::Atomic<std::uint32_t>& reads_seen,
                                          VigilHandle handle) noexcept {
    RaceCounts counts{};
    for (;;) {
        const bool is_stale = table.with_held_vigil(
            handle,
            [&counts](Vigil const& vigil) noexcept {
                if (!vigil.is_compiled() && vigil.diverged_count() == 0) ++counts.reads;
                return false;
            },
            [&counts](HandleRefusal refused) noexcept {
                if (refused == HandleRefusal::wrong_thread) ++counts.refusals;
                return refused == HandleRefusal::stale;
            });
        if (is_stale) return counts;
        static_cast<void>(reads_seen.fetch_add_acq_rel(1U));
        static_cast<void>(refusal_of_release(table, handle));
        CRUCIBLE_SPIN_PAUSE;
    }
}

// The loop of the first thread of the race: after kReadsBeforeEnd reads of
// the second thread, the end of the Vigil, until a claim of the slot ends it.
// Gives the refusals of the end.
[[nodiscard]] std::uint32_t end_after_reads(Table& table, ::fixy::Atomic<std::uint32_t> const& reads_seen,
                                            VigilHandle handle) noexcept {
    std::uint32_t refusals = 0;
    while (reads_seen.load_acquire() < kReadsBeforeEnd)
        CRUCIBLE_SPIN_PAUSE;
    for (;;) {
        if (refusal_of_end(table, handle).is_none()) return refusals;
        ++refusals;
        CRUCIBLE_SPIN_PAUSE;
    }
}

void test_end_against_queries(TestRunnerCtx const& test) {
    Table table{};
    RaceCounts total{};
    std::uint32_t end_refusals = 0;
    for (std::uint32_t iteration = 0; iteration < kRaceIterations; ++iteration) {
        const VigilHandle handle = admit(table);
        CRUCIBLE_FATAL_INVARIANT(refusal_of_release(table, handle).is_none());
        ::fixy::Atomic<std::uint32_t> reads_seen{0U};
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto results =
            ::fixy::thread::run_beside(
                bg, ::fixy::thread::ThreadOptions{},
                [&table, &reads_seen, handle] noexcept { return read_until_stale(table, reads_seen, handle); },
                [&table, &reads_seen, handle] noexcept { return end_after_reads(table, reads_seen, handle); })
                .expect("the host starts the thread of the test");
        const RaceCounts counts = results.at(::fixy::index<0>());
        total.reads += counts.reads;
        total.refusals += counts.refusals;
        end_refusals += results.at(::fixy::index<1>());
        CRUCIBLE_FATAL_INVARIANT(counts.reads >= kReadsBeforeEnd);
        CRUCIBLE_FATAL_INVARIANT(is_refused_as(table, handle, HandleRefusal::stale));
    }
    ::fixy::report(::fixy::Sink::Out,
                   "  test_end_against_queries: {} reads and {} refusals of the reader, {} refusals of the end, in {} "
                   "iterations\n",
                   total.reads, total.refusals, end_refusals, kRaceIterations);
    pass(test, "  test_end_against_queries: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_full(test);
    test_stale_and_forged_words(test);
    test_generation(test);
    test_retired_slots(test);
    test_wrong_thread_and_release(test);
    test_a_late_foreign_op_counts_for_no_later_vigil(test);
    test_busy(test);
    test_end_inside_of_a_lend(test);
    test_brand_of_another_thread(test);
    test_op_claims_a_free_slot(test);
    test_held_recorder(test);
    test_end_against_queries(test);
    return 0;
}
