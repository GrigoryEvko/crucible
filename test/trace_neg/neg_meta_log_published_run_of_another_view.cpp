// Negative-compile test.  This file must fail to compile.
//
// mint_published_run takes the view of the consumer side of a log, whose
// brand only the split of the log gives.  A Ref of the log with another
// brand comes from code that does not hold the consumer side, so it mints no
// run of records.

#include <crucible/MetaLog.h>
#include <fixy/Core.h>

[[nodiscard]] bool mints_from_another_view(::fixy::Ref<::crucible::MetaLog const> log) noexcept;

bool mints_from_another_view(::fixy::Ref<::crucible::MetaLog const> log) noexcept {
    return ::crucible::mint_published_run(log, ::crucible::MetaIndex{0}, ::crucible::MetaIndex{1}).is_some();
}

int main() { return 0; }
