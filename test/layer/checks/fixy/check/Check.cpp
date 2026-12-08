// The compile-time checks of fixy/check/Check.h.

#include <fixy/check/Check.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/Linear.h>

namespace check_family_checks {

using ::fixy::check::Tally;

// The questions of the checks.  Each one is a concept, so a refused
// expression is a false answer and not an error.
template <class T>
concept CopyBuildable = requires(T const& value) { T{value}; };
template <class T>
concept CopyAssignable = requires(T& target, T const& source) { target = source; };
template <class T>
concept MoveAssignable = requires(T& target, T&& source) { target = static_cast<T&&>(source); };
template <class T>
concept MoveBuildable = requires(T&& source) { T{static_cast<T&&>(source)}; };
template <class T>
concept BuildableFromName = requires(::fixy::TextView name) { T{name}; };
template <class Ctx>
concept CountsChecks = requires(Ctx const& ctx, ::fixy::TextView name) {
    ::fixy::check::run_counted_checks(ctx, name, [](Tally&) noexcept {});
};

// No copy, no move and no assignment, so no failure is counted two times or
// lost, and no Tally leaves the frame of its door.
static_assert(!CopyBuildable<Tally>);
static_assert(!CopyAssignable<Tally>);
static_assert(!MoveAssignable<Tally>);
static_assert(!MoveBuildable<Tally>);

// Only the door builds a Tally, so each Tally ends with a read of its
// failures, and only a context that owns the Test capability calls the door.
static_assert(!BuildableFromName<Tally>);
static_assert(!::foundation::linear::is_linear_v<Tally>);
static_assert(CountsChecks<::fixy::TestRunnerCtx>);
static_assert(!CountsChecks<::fixy::HotFgCtx>);

// A Tally holds the name, the count of the checks and the count of the
// failures, with no padding byte.
static_assert(sizeof(Tally) == sizeof(::fixy::TextView) + 2 * sizeof(unsigned long long));

// The family names the domain proofs of foundation/core/Domain.h.
inline constexpr auto each_byte_holds = [](unsigned char value) noexcept {
    return static_cast<unsigned>(value) + 1U <= 256U;
};
inline constexpr auto each_pair_holds = [](signed char, unsigned char) noexcept { return true; };
static_assert(::fixy::check::for_each_value<unsigned char, each_byte_holds, 2>().holds());
static_assert(requires { ::fixy::check::for_each_pair<signed char, unsigned char, each_pair_holds>(); });

}  // namespace check_family_checks
