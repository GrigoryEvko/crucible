// Two threads that race on a struct which a call takes or returns by value.
//
// A struct that a call takes by value is read by the call itself, and no
// assignment of the source holds that read.  The write of a struct that a
// call returns is of the same kind.  The patched GCC gives both a check of
// ThreadSanitizer.  In the first run, one thread writes a pair and one thread
// passes it by value.  In the second run, one thread reads the pair and one
// thread writes it with the result of a call.  No order stands between the
// threads of a run, so ThreadSanitizer must report a data race for each run,
// with a read in pass_argument and a write in store_result.
//
// Each body holds the address of the pair as an integer, which a body beside
// the caller can hold, and the accesses run in an opt-out region of the class
// PROBE.  test/fixy/CMakeLists.txt registers the program only in a build with
// ThreadSanitizer, and the test passes only on the text of both reports.

#include <fixy/os/ThreadTasks.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>>;
using Count = ::fixy::thread::BesideCount<2>;

// A struct of two words, which a call takes and returns in registers.
struct Pair {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};

// The two calls through functions that the optimizer cannot read, so each
// struct stays an operand of its call.
[[gnu::noipa]] void take(Pair /*pair*/) noexcept {}
[[gnu::noipa, nodiscard]] Pair give() noexcept { return Pair{.first = 3, .second = 4}; }

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[call-operand-race]: two raw accesses of one struct with no order test the check of a call operand under ThreadSanitizer")

namespace {

[[gnu::noipa]] void pass_argument(Pair const* from) noexcept { take(*from); }
[[gnu::noipa]] void store_result(Pair* to) noexcept { *to = give(); }
[[gnu::noipa]] void write_pair(Pair* to) noexcept { *to = Pair{.first = 1, .second = 2}; }
[[gnu::noipa]] std::uint64_t read_word(Pair const* from) noexcept { return from->second; }

// Runs left and right on pair in two threads with no order between them.
template <class Left, class Right>
void race(Pair& pair, Left left, Right right) {
    std::uintptr_t const place = __builtin_bit_cast(std::uintptr_t, &pair);
    ::fixy::thread::run_beside_each(
        StarterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, Count::check(2).expect("two threads"),
        [place, left, right](::fixy::thread::BesideIndex index) noexcept {
            Pair* const shared = __builtin_bit_cast(Pair*, place);
            if (index.raw() == 0) {
                left(shared);
            } else {
                right(shared);
            }
        },
        []() noexcept {})
        .expect("the door starts the threads");
}

}  // namespace

int main() {
    Pair pair{};
    race(pair, [](Pair* shared) noexcept { write_pair(shared); }, [](Pair* shared) noexcept { pass_argument(shared); });
    race(
        pair, [](Pair* shared) noexcept { static_cast<void>(read_word(shared)); },
        [](Pair* shared) noexcept { store_result(shared); });
    ::foundation::core::report(::foundation::core::Sink::Out, "the two runs end\n");
    return 0;
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
