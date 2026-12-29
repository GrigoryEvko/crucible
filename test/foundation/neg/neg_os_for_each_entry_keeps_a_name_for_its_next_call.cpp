// The visitor of a listing of a directory is an rvalue that holds a TextView by value,
// and its call is not const.  The listing calls it for each entry, so a call can store
// the name of an entry in the visitor, and the next call reads it after the door wrote its
// buffer again.  for_each_entry refuses it (EntryVisitor of foundation/os/Directory.h).

#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>

int main() {
    ::foundation::effects::Test const test = ::foundation::effects::testing::test();
    auto const listed = ::foundation::os::for_each_entry(
        test.io, test.block, test.nondet, "/proc/self",
        [kept = ::foundation::core::TextView{}](::foundation::os::DirectoryEntry const& entry) mutable noexcept {
            static_cast<void>(entry);
            kept = ::foundation::core::TextView{};
            return ::foundation::os::Visit::proceed;
        });
    return static_cast<int>(listed.is_ok());
}
