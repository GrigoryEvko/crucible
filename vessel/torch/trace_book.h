#pragma once

// The rows of the traced forwards that the reader of names serves (name_reader.h).
//
// The reader calls CPython between two steps of a trace, and CPython can run other code
// there: a type watcher, the end of an object, or another thread.  That code can start a
// trace, and it can end each one.  So the book gives a trace a name, which is its place and
// its number, and no two traces of a process have one number.  Each step takes the name, and
// it changes nothing when the row of that trace is gone.
//
// The steps of a trace
//   open     takes a free place.  The trace starts: it hears no name, and it can miss none.
//   run      the trace hears each name from now on.
//   close    frees the place.  A trace that starts can be closed too, and its own code then
//            finds that its row is gone.
//
// A walk over the traces of a thread
//   start_tell gives one trace after the other, in the order of their numbers, and marks it.
//   The function of that trace then runs outside of each frame of the book, and end_tell takes
//   the mark away.  While a trace of a thread has the mark, no trace of the thread hears a
//   name, so the reads of the function tell nothing.
//
// The book holds no object, and it calls no code other than the step hold() of its caller.  So
// a body of a GilCell can run each function of it.  Each one is linear in kMaxTraces.

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::vessel::name_reader {

// The most traces at one time.  The pins trace with two tool ids of
// sys.monitoring, so two of their forwards trace at one time.
inline constexpr std::size_t kMaxTraces = 8;
using TracePlace = ::fixy::Index<kMaxTraces>;

// What names a trace for its owner.  No two traces that run have one key.
enum class TraceKey : uint64_t {
};

// A thread of Python, by the number that CPython gives it.
enum class TraceThread : uint64_t {
};

// The number of a trace.  Each trace has a larger one than each trace before it, and no trace
// has the first one.
enum class TraceNumber : uint64_t {
};
inline constexpr TraceNumber kNoTrace{};

// One trace of the process.
struct TraceName {
    TracePlace place = ::fixy::index<0>();
    TraceNumber number = kNoTrace;
};

// A trace whose row the book freed, and whether it heard each name up to then.
struct ClosedTrace {
    TracePlace place = ::fixy::index<0>();
    bool has_heard_each = false;
};

class TraceBook {
public:
    // Takes a free place for a trace of a thread, which starts, or none when each place has a
    // trace.
    [[nodiscard]] constexpr ::fixy::Option<TraceName> open(TraceKey key, TraceThread thread) noexcept {
        for (const TracePlace place : ::fixy::IndexRange<kMaxTraces>{}) {
            if (rows_.at(place).phase != Phase::free) continue;
            const TraceNumber number{++last_number_};
            rows_.set(place, Row{.number = number, .key = key, .thread = thread, .phase = Phase::starts});
            return ::fixy::some(TraceName{.place = place, .number = number});
        }
        return ::fixy::none;
    }

    // True while the trace starts and no code closed its row.
    [[nodiscard]] constexpr bool is_starting(TraceName trace) const noexcept {
        return holds_(trace) && rows_.at(trace.place).phase == Phase::starts;
    }

    // Lets a trace that starts hear each name.  False when its row is gone.
    [[nodiscard]] constexpr bool run(TraceName trace) noexcept {
        if (!is_starting(trace)) return false;
        Row row = rows_.at(trace.place);
        row.phase = Phase::runs;
        rows_.set(trace.place, row);
        return true;
    }

    // Notes a look at the classes: whether each one had the reader.  When one did not, each
    // trace that runs can have missed a name.  Gives has_each_reader back.
    [[nodiscard]] constexpr bool note_look(bool has_each_reader) noexcept {
        for (const TracePlace place : ::fixy::IndexRange<kMaxTraces>{}) {
            Row row = rows_.at(place);
            row.has_missed = row.has_missed || (!has_each_reader && row.phase == Phase::runs);
            rows_.set(place, row);
        }
        return has_each_reader;
    }

    // Gives a class the reader through hold() for a trace that starts, unless it has the
    // reader.  A trace that runs saw no read of such a class.  False when the row of the trace
    // is gone, and no code runs then.
    template <class Hold>
    [[nodiscard]] constexpr bool hold_class(TraceName trace, bool has_reader, Hold&& hold) noexcept {
        if (!is_starting(trace)) return false;
        if (note_look(has_reader)) return true;
        hold();
        return true;
    }

    // Frees the row of a trace, or gives none when it is gone.
    [[nodiscard]] constexpr ::fixy::Option<ClosedTrace> close(TraceName trace) noexcept {
        if (!holds_(trace)) return ::fixy::none;
        return ::fixy::some(close_(trace.place));
    }

    // Frees the row of a trace with the key, or gives none when no trace has it.
    [[nodiscard]] constexpr ::fixy::Option<ClosedTrace> close_key(TraceKey key) noexcept {
        return close_first_([key](Row const& row) noexcept { return row.key == key; });
    }

    // Frees the row of some trace, or gives none when there is none.
    [[nodiscard]] constexpr ::fixy::Option<ClosedTrace> close_some() noexcept {
        return close_first_([](Row const& /*row*/) noexcept { return true; });
    }

    // True when no trace starts or runs.
    [[nodiscard]] constexpr bool is_empty() const noexcept {
        for (Row const& row : rows_) {
            if (row.phase != Phase::free) return false;
        }
        return true;
    }

    // The trace of a thread that hears a name after the one with a number, and marks it.  None
    // after the last one, and while a trace of the thread has the mark.
    [[nodiscard]] constexpr ::fixy::Option<TraceName> start_tell(TraceThread thread, TraceNumber after) noexcept {
        ::fixy::Option<TraceName> next{::fixy::none};
        for (const TracePlace place : ::fixy::IndexRange<kMaxTraces>{}) {
            const Row row = rows_.at(place);
            if (row.phase != Phase::runs || row.thread != thread) continue;
            if (row.is_telling) return ::fixy::none;
            const bool is_earlier =
                !next.is_some_and([&row](TraceName const& found) noexcept { return found.number < row.number; });
            if (row.number > after && is_earlier) next = ::fixy::some(TraceName{.place = place, .number = row.number});
        }
        for (TraceName const& found : next)
            mark_(found.place, true);
        return next;
    }

    // Takes the mark of start_tell away.  False when the row of the trace is gone.
    [[nodiscard]] constexpr bool end_tell(TraceName trace) noexcept {
        if (!holds_(trace)) return false;
        mark_(trace.place, false);
        return true;
    }

private:
    enum class Phase : uint8_t {
        free,
        starts,
        runs,
    };

    struct Row {
        TraceNumber number = kNoTrace;
        TraceKey key{};
        TraceThread thread{};
        Phase phase = Phase::free;
        bool is_telling = false;
        bool has_missed = false;
        ::fixy::FixedArray<uint8_t, 5> pad{};
    };

    [[nodiscard]] constexpr bool holds_(TraceName trace) const noexcept {
        const Row row = rows_.at(trace.place);
        return row.phase != Phase::free && row.number == trace.number;
    }

    // Another thread can note a miss while the function of a trace runs, so this changes one
    // field of the row.
    constexpr void mark_(TracePlace place, bool is_telling) noexcept {
        Row row = rows_.at(place);
        row.is_telling = is_telling;
        rows_.set(place, row);
    }

    constexpr ClosedTrace close_(TracePlace place) noexcept {
        const Row row = rows_.at(place);
        rows_.set(place, Row{});
        return ClosedTrace{.place = place, .has_heard_each = row.phase == Phase::runs && !row.has_missed};
    }

    // Frees the first row with a trace for which is_wanted gives true.
    template <class IsWanted>
    [[nodiscard]] constexpr ::fixy::Option<ClosedTrace> close_first_(IsWanted&& is_wanted) noexcept {
        for (const TracePlace place : ::fixy::IndexRange<kMaxTraces>{}) {
            if (rows_.at(place).phase != Phase::free && is_wanted(rows_.at(place))) return ::fixy::some(close_(place));
        }
        return ::fixy::none;
    }

    ::fixy::FixedArray<Row, kMaxTraces> rows_{};
    uint64_t last_number_ = 0;
};

// Starts a trace through the steps of the reader.  open() takes a row and gives its name or
// none, hold_each(trace) gives each class the reader, and run(trace) lets the trace hear.  When
// one of the last two gives false, drop(trace) ends the row of this trace alone.  True when the
// trace runs.
template <class Open, class HoldEach, class Run, class Drop>
[[nodiscard]] bool start_trace(Open&& open, HoldEach&& hold_each, Run&& run, Drop&& drop) {
    return open().match(
        [&hold_each, &run, &drop](TraceName trace) {
            if (hold_each(trace) && run(trace)) return true;
            static_cast<void>(drop(trace));
            return false;
        },
        [] { return false; });
}

// Tells each trace of a thread a name.  start_tell(after) gives the next trace after a number,
// as an object with the member trace, or none.  tell(told) runs its function, and false ends
// the walk.  end_tell(told) takes the mark away after it.  The object told ends after that, so
// what it owns lives up to the end of both.  True when each tell gave true.
template <class StartTell, class Tell, class EndTell>
[[nodiscard]] bool tell_each(StartTell&& start_tell, Tell&& tell, EndTell&& end_tell) {
    TraceNumber after = kNoTrace;
    while (true) {
        CRUCIBLE_LET_ELSE(told, start_tell(after), true);
        after = told.trace.number;
        const bool is_told = tell(told);
        static_cast<void>(end_tell(told));
        if (!is_told) return false;
    }
}

// What the end of some traces found: whether one ended, and whether the last one heard each
// name.
struct EndedTraces {
    bool has_ended = false;
    bool has_heard_each = false;
};

// Ends each trace that close() gives, as an object with the member trace, up to none.
// release() takes the reader out of the classes after the end of the last trace of the book.
// The object that close() gave ends after that.
template <class Close, class Release>
[[nodiscard]] EndedTraces end_each(Close&& close, Release&& release) {
    EndedTraces ended{};
    while (true) {
        CRUCIBLE_LET_ELSE(closed, close(), ended);
        ended = EndedTraces{.has_ended = true, .has_heard_each = closed.trace.has_heard_each};
        static_cast<void>(release());
    }
}

// Ends traces with end() after a look at the classes, which can find that a trace missed a name.
template <class Look, class End>
[[nodiscard]] EndedTraces end_after(Look&& look, End&& end) {
    static_cast<void>(look());
    return end();
}

}  // namespace crucible::vessel::name_reader
