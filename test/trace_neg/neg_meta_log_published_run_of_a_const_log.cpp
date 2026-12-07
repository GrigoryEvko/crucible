// Negative-compile test.  This file must fail to compile.
//
// mint_published_run takes the view of the consumer side of a log.  A
// with_owner frame gives the log as a plain const reference to each side and
// each thread, so such a reference mints no run of records.

#include <crucible/MetaLog.h>
#include <fixy/Core.h>

[[nodiscard]] bool mints_from_a_const_log(::crucible::MetaLog const& log) noexcept;

bool mints_from_a_const_log(::crucible::MetaLog const& log) noexcept {
    return ::crucible::mint_published_run(log, ::crucible::MetaIndex{0}, ::crucible::MetaIndex{1}).is_some();
}

int main() { return 0; }
