// Negative-compile test.  This file must fail to compile.
//
// The consumer end of a MetaLog releases records only through release_to,
// which checks the floor against the head.  The step door of the tail
// compares nothing with the head, so it is private, and a holder of the
// consumer end cannot move the tail past the records that the producer
// published.

#include <crucible/MetaLog.h>
#include <fixy/Core.h>

void step_the_tail(::crucible::MetaLog::Consumer& consumer) noexcept;

void step_the_tail(::crucible::MetaLog::Consumer& consumer) noexcept {
    ::crucible::MetaLog::advance_tail_(consumer, ::fixy::WideStep<::crucible::MetaLog::MAX_CAPACITY>::one());
}

int main() { return 0; }
