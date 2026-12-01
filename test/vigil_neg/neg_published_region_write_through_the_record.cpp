// Negative-compile test.  This file must fail to compile.
//
// The publish stage gives the record of a region to the region callback, and
// the owner hands the record to its foreground through a slot.  No code
// writes a published region, and a reader of the record on another thread
// reads the region at the same time.  So the record names a const region,
// and a write through it does not compile.  Only a publish builds a record,
// so the fixture takes one as a parameter.

#include <crucible/BackgroundThread.h>
#include <crucible/MerkleDag.h>

namespace fixture {

void write_through_the_record(crucible::BackgroundThread::PublishedRegion const& published) noexcept;

void write_through_the_record(crucible::BackgroundThread::PublishedRegion const& published) noexcept {
    published.region->content_hash = crucible::ContentHash{};
}

}  // namespace fixture

int main() { return 0; }
