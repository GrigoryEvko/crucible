#pragma once

// The probe of the spins of a program: does a spin end with no new message?
//
// A pause stops a thread until a cell that its turn read has a new message, because one
// more turn with the old messages does the same again (the end of a wait in
// test/model/Runtime.h).  That is false for a spin with a count of its turns: it ends,
// and then the thread does its next work while the other threads go on.  The search has
// no such execution when idle_pauses of the limits is smaller than the count, and it
// would say so to nobody.
//
// So the search runs one more execution for each place of a pause that stopped a thread.
// It goes to the first such pause by the choices before it.  Then the thread of the pause
// goes on alone, and each of its loads reads the message that it knows.
//
//   the spin has no end   the thread comes back to a pause kTurns times.  The search
//                         left nothing out
//   the spin ends         the thread makes an operation that none of its last turns
//                         made, or it ends.  That is a failure, whose reason names the
//                         count of the pauses
//
// The text of a probe is CHOICES!PAUSE.  PAUSE counts the pauses that stop a thread in
// the execution of CHOICES, from 1 on.  So a replay of the text runs the probe again.
//
// The probe looks at the first pause of each place, so a spin whose count depends on the
// values that it read can still have a different end.

#include "Knowledge.h"
#include "Operation.h"
#include "Runtime.h"
#include "Search.h"

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::model {

// A pause that stopped a thread: its place, the choices before it and its number.
struct Wait final {
    Site site{std::uint64_t{0}};
    ChoiceText choices{};
    std::uint32_t pause = 0;
};
inline constexpr std::size_t kWaits = 32;
using Waits = ::fixy::FixedList<Wait, kWaits>;

// The two parts of a replay text (the text of a probe).  pause is zero for an execution
// with no probe.
struct ProbeText final {
    ::fixy::TextView choices{};
    std::uint32_t pause = 0;
};
[[nodiscard]] inline ProbeText split_probe(::fixy::TextView text) noexcept {
    std::size_t size = 0;
    for (char const letter : text) {
        if (letter == '!') break;
        ++size;
    }
    if (size == text.size()) return ProbeText{.choices = text};
    return ProbeText{.choices = text.prefix_up_to(size),
                     .pause = ::fixy::parse<std::uint32_t>(text.suffix_after(size + 1))
                                  .expect("the replay text of a model test holds the number of a pause")};
}
[[nodiscard]] inline ChoiceText text_of_probe(ChoiceText text, std::uint32_t pause) noexcept {
    if (pause == 0) return text;
    ::fixy::FixedText<16> mark{};
    text.append(::fixy::format(mark, "!{}", pause).expect("the mark has room"))
        .expect("the choices of a probe have room for its mark");
    return text;
}

class SpinProbe final {
public:
    // The turns with the old messages after which a spin counts as one with no end.
    static constexpr std::uint32_t kTurns = 256;

    void start_search() noexcept {
        waits_.clear();
        probed_pause_ = 0;
    }
    // The next execution is the probe of pause, or a normal one when pause is zero.
    void aim(std::uint32_t pause) noexcept { probed_pause_ = pause; }
    void start_execution() noexcept {
        pauses_ = 0;
        passed_ = 0;
        is_passing_ = false;
        steps_.clear();
        turns_ = {};
    }

    [[nodiscard]] Waits const& waits() const noexcept { return waits_; }
    [[nodiscard]] std::uint32_t probed_pause() const noexcept { return probed_pause_; }
    // True when the thread that runs goes on with no new message.
    [[nodiscard]] bool is_passing() const noexcept { return is_passing_; }
    [[nodiscard]] std::uint32_t passed() const noexcept { return passed_; }

    // A pause at site stops a thread after the choices of search.  True when it is the
    // pause of the probe, and the thread goes on.
    [[nodiscard]] bool stop_at(Site site, Search const& search) noexcept {
        ++pauses_;
        if (probed_pause_ != 0) {
            is_passing_ = pauses_ == probed_pause_;
            passed_ = is_passing_ ? 1 : 0;
            return is_passing_;
        }
        for (Wait const& known : waits_)
            if (known.site == site) return false;
        if (waits_.append(Wait{.site = site, .choices = search.text(), .pause = pauses_}).is_err())
            ::fixy::fatal("a program of the model checker has too many places with a pause");
        return false;
    }
    // One more turn of the spin that passes.  False when the spin has no end.
    [[nodiscard]] bool pass_turn() noexcept {
        if (passed_ == kTurns) return false;
        ++passed_;
        return true;
    }

    // Keeps the operation of thread at site.  True when one of its last turns made it.
    [[nodiscard]] bool take_step(ThreadIndex thread, Operation const& operation, Site site) noexcept {
        SpinStep const next{.site = site,
                            .location = operation.location,
                            .thread = thread,
                            .turn = turns_.at(thread),
                            .kind = operation.kind};
        std::size_t place = 0;
        for (SpinStep const& step : steps_) {
            if (step.site == site && step.thread == thread && step.kind == next.kind
                && step.location == next.location) {
                bool const is_recent = step.turn + kPausesOfALoop > next.turn;
                steps_.set(::fixy::Index<kSteps>::check(place).expect("the place of a step"), next);
                return is_recent;
            }
            ++place;
        }
        if (steps_.append(next).is_err()) ::fixy::fatal("a probe of the model checker has too many operations");
        return false;
    }
    void end_turn(ThreadIndex thread) noexcept { turns_.set(thread, turns_.at(thread) + 1); }

private:
    // The most pauses of one turn of a loop, such as the ones of two waits in turn.
    static constexpr std::uint32_t kPausesOfALoop = 4;

    // An operation of a thread at one place, with the turn of its last use.
    struct SpinStep final {
        Site site{std::uint64_t{0}};
        LocationIndex location = ::fixy::index<0>();
        ThreadIndex thread = ::fixy::index<0>();
        std::uint32_t turn = 0;
        Kind kind = Kind::load;
    };
    static constexpr std::size_t kSteps = 1024;

    Waits waits_{};
    ::fixy::FixedList<SpinStep, kSteps> steps_{};
    // The pauses of each thread.
    ::fixy::FixedArray<std::uint32_t, kThreads> turns_{};
    std::uint32_t probed_pause_ = 0;
    std::uint32_t pauses_ = 0;
    std::uint32_t passed_ = 0;
    bool is_passing_ = false;
};

}  // namespace crucible::test::model
