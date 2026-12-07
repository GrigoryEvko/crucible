// Negative-compile test.  This file must fail to compile.
//
// copy_run of the MetaLog reads the records of a PublishedRun, which only
// mint_published_run makes from the head and the tail of the log.  A raw
// start names no proof that the producer published the run or that the
// consumer did not release it, so copy_run takes no MetaIndex alone.
//
// Expected diagnostic: no copy_run takes a MetaIndex.

#include <crucible/MetaLog.h>
#include <fixy/Core.h>

void copy_from_a_raw_start(::crucible::MetaLog const& log, ::fixy::View<::crucible::TensorMeta> dst) noexcept;

void copy_from_a_raw_start(::crucible::MetaLog const& log, ::fixy::View<::crucible::TensorMeta> dst) noexcept {
    log.copy_run(::crucible::MetaIndex{5}, dst);
}

int main() { return 0; }
