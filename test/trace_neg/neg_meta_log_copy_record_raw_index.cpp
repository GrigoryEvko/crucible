// Negative-compile test.  This file must fail to compile.
//
// copy_record of the MetaLog reads a record of a PublishedRun, which only
// mint_published_run makes from the head and the tail of the log.  A raw
// index past the head of an empty log gave a record, with no refusal, so
// copy_record takes no MetaIndex alone.
//
// Expected diagnostic: no copy_record takes a MetaIndex alone.

#include <crucible/MetaLog.h>
#include <fixy/Core.h>

[[nodiscard]] ::crucible::TensorMeta copy_past_the_head(::crucible::MetaLog const& log) noexcept;

::crucible::TensorMeta copy_past_the_head(::crucible::MetaLog const& log) noexcept {
    return log.copy_record(::crucible::MetaIndex{4096});
}

int main() { return 0; }
