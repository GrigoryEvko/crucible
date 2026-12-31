// A writer of a cell that a move emptied authorizes nothing.
//
// A move hands the authority of a token to the target, and C++ leaves the
// source a valid object.  The rule must-consume refuses a second use of a
// linear token at compile time.  A SoleWriter also gives its run-time id to the
// target and keeps 0, because its cell compares the id for a different reason:
// two runs of one mint site give two writers of one type.  So each use of a
// moved-from writer ends the process too.  Each case below moves a writer and
// then uses it one more time, in a child through expect_dies of the Check
// family, which reads that the use ended the child.
//
// A Permission and a Capability are empty classes.  They hold no record of a
// move, and the rule must-consume is their check.

#include <foundation/Linear.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Platform.h>

#include <cstdint>
#include <utility>

namespace {

namespace fe = ::foundation::effects;
using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;

// The reports of a use of a moved-from writer: a writer of a different run of
// the mint site, and a moved-from writer that builds a cell.
constexpr ::foundation::core::TextView kOtherWriter{
    "foundation: fatal: Atomic<T, SoleWriter<Role, Brand>>: a writer of a different run of the mint site used the "
    "cell"};
constexpr ::foundation::core::TextView kMovedFromBuilder{
    "foundation: fatal: Atomic<T, SoleWriter<Role, Brand>>: a moved-from writer built the cell"};

// The token that a call gives back by reference.  The rule use-after-move
// does not read through it.
template <class Token>
[[nodiscard]] Token& held(Token& token) noexcept {
    return token;
}

// The role of the cell of the writer cases.
struct RingHead {};

// A moved-from writer authorizes no store, no load of the writer and no
// build of a cell.  The target of the move authorizes each of them.  A
// writer is linear, so each body of a death test takes a Ref of a const writer
// by value, which consumes nothing.  No closure captures a writer, and each
// writer ends at the drop door.
void moved_from_writer_aborts(TestRunnerCtx const& test) noexcept {
    auto source = ::foundation::core::mint_sole_writer<RingHead>();
    using Writer = decltype(source);
    using Cell = ::foundation::core::Atomic<std::uint64_t, Writer>;
    Cell cell{source, 5};
    Writer target{std::move(held(source))};
    cell.store_release(target, 6);
    auto const spent = ::foundation::core::to(static_cast<Writer const&>(source));
    cell.store_release(target, 7);
    expect_dies(test, [&cell, spent] noexcept { cell.store_release(*spent, 8); }, kOtherWriter);
    expect_dies(test, [&cell, spent] noexcept { static_cast<void>(cell.load_owned(*spent)); }, kOtherWriter);
    expect_dies(
        test,
        [spent] noexcept {
            Cell const second{*spent, 1};
            static_cast<void>(second.load_acquire());
        },
        kMovedFromBuilder);
    CRUCIBLE_FATAL_INVARIANT(cell.load_owned(target) == 7);
    ::foundation::linear::drop(std::move(source));
    ::foundation::linear::drop(std::move(target));
}

// A move assignment spends its source too.  The target ends at the drop door
// first, so the assignment drops no live writer.
void assigned_from_writer_aborts(TestRunnerCtx const& test) noexcept {
    auto source = ::foundation::core::mint_sole_writer<RingHead>();
    using Writer = decltype(source);
    ::foundation::core::Atomic<std::uint64_t, Writer> cell{source, 5};
    Writer target{std::move(held(source))};
    Writer moved{std::move(held(target))};
    ::foundation::linear::drop(std::move(target));
    target = std::move(held(moved));
    auto const spent = ::foundation::core::to(static_cast<Writer const&>(moved));
    expect_dies(test, [&cell, spent] noexcept { cell.store_release(*spent, 9); }, kOtherWriter);
    CRUCIBLE_FATAL_INVARIANT(cell.load_owned(target) == 5);
    ::foundation::linear::drop(std::move(source));
    ::foundation::linear::drop(std::move(target));
    ::foundation::linear::drop(std::move(moved));
}

}  // namespace

int main() {
    TestRunnerCtx const test{fe::testing::test()};
    moved_from_writer_aborts(test);
    assigned_from_writer_aborts(test);
    return 0;
}
