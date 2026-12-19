// The body of a scoped read captures by reference an Option of a View, which
// the caller reads after the door.  The body can keep a view of its buffer
// there, but the door closes the file after the body, and a body that can
// store a borrow outside the call can store one of the reads too.
// with_file_reads refuses a body that can store a borrow outside the call
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h).

#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/FileReads.h>

int main() {
    ::foundation::effects::Test const test = ::foundation::effects::testing::test();
    ::foundation::core::Option<::foundation::core::View<char const>> kept{::foundation::core::none};
    auto body = [&kept](::foundation::os::FileReads& reads) noexcept {
        static_cast<void>(reads);
        static_cast<void>(kept.is_some());
    };
    auto const read = ::foundation::os::with_file_reads(test.io, test.block, "/proc/self/auxv", body);
    return static_cast<int>(read.is_ok());
}
