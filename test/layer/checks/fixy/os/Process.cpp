// The compile-time checks of fixy/os/Process.h.

#include <fixy/os/Process.h>
#include <foundation/Lifetime.h>
#include <foundation/Linear.h>

#include <cstdint>
#include <type_traits>

namespace fixy::process::detail::process_invariants {

// The key of ptrace is an empty class, so each holder of the key keeps the
// size of its other members: a stop is its words, and a run is its state.
// The two clock keys hold two seals, and each seal of a class needs its own
// byte.  So a Child and a ProgramChild are the hold of their process: its id,
// its descriptor and the process that started it.  A TracedChild adds one
// aligned word for the clock keys after the seal of its key of ptrace.
static_assert(std::is_empty_v<PtraceKey>);
static_assert(sizeof(::fixy::time::ClockWaitKeys) == 2);
static_assert(sizeof(ChildHold) == sizeof(ChildParts) + sizeof(::foundation::os::OwnerProcess));
static_assert(sizeof(Child) == sizeof(ChildHold) && sizeof(ProgramChild) == sizeof(ChildHold));
static_assert(sizeof(TracedChild) == sizeof(ChildHold) + alignof(ChildHold));
static_assert(sizeof(SyscallStop) == 72);
// A stop holds the entry or the exit of its call, and only the arm of its
// match reads either one.
static_assert(!std::is_default_constructible_v<SyscallEntry> && !std::is_default_constructible_v<SyscallExit>);
static_assert(!std::is_constructible_v<SyscallExit, std::int64_t>);
static_assert(sizeof(TraceRun) == 32);

// A Child and a TracedChild come only from their spawn door or from a move, so
// each one holds the keys of a mint.  A stop and a run have no default either.
static_assert(!std::is_default_constructible_v<Child>);
static_assert(!std::is_default_constructible_v<TracedChild>);
static_assert(!std::is_default_constructible_v<SyscallStop>);
static_assert(!std::is_default_constructible_v<TraceRun>);

// A linear token of the checks.
struct[[= ::foundation::linear::linear{}]] ChildToken final {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    ChildToken() noexcept = default;
    ChildToken(ChildToken&&) noexcept = default;
    ChildToken& operator=(ChildToken&&) noexcept { return *this; }
    ChildToken(ChildToken const&) = delete("a linear token of the checks does not copy");
};

// Bodies of the child door that hold a linear token by value.  The caller
// gives such a body up, and the once door consumes it, so the child door takes
// it.  A body that the caller keeps would run in place with no consume, so the
// door refuses it.
struct BodyHoldsAToken final {
    ChildToken token{};
    void operator()() noexcept {}
};
struct ProofBodyHoldsAToken final {
    ChildToken token{};
    void operator()(ForkedChild const& /*child*/) noexcept {}
};
static_assert(ChildBodyTakesNothing<BodyHoldsAToken> && ChildBody<BodyHoldsAToken>);
static_assert(!ChildBody<BodyHoldsAToken&>);
static_assert(ChildBodyTakesProof<ProofBodyHoldsAToken> && !ChildBodyTakesNothing<ProofBodyHoldsAToken>);
static_assert(!ChildBody<ProofBodyHoldsAToken&>);

}  // namespace fixy::process::detail::process_invariants
