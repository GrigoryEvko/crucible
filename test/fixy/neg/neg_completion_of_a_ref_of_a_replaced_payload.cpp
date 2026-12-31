// Negative-compile test.  This file must fail to compile.
//
// The end of a request can be the Ref of an object of the process, which ref_of_static
// proves, and the waiter can read it after the thread of the filler ended.  The Option
// below is such an object, but its payload is not: the next replace of the Option ends the
// payload while the waiter reads it.  as_ref gives that Ref a fresh brand, so the mint
// refuses the value (CompletionValue of fixy/concurrent/Completion.h).
//
// Expected diagnostic: the value is not SendableOwned.

#include <fixy/Core.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

namespace {

constinit ::fixy::Option<int> current_limit{};

}  // namespace

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    using ReplacedLimit = decltype(::foundation::core::as_ref(current_limit));
    return cc::mint_completion<ParkAtOnce, ReplacedLimit>([](auto& /*cell*/, auto /*source*/) noexcept { return 0; });
}
