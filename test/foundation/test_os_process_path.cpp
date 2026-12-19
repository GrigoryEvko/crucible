// Tests of the door of the paths of the process of
// foundation/os/ProcessPath.h.
//
// Each named file opens for a read, and each open gives a new number past
// the three standard streams.  The open of the pid namespace follows the link
// of the namespace file.  The open of a PTP device of a number with no node
// gives enoent.  The test opens few descriptors, and the end of the process
// closes them, because the base has no close of a bare open number.

#include <foundation/os/ProcessPath.h>

#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

namespace {

namespace os = ::foundation::os;

// The context of the test, whose tags the doors take.
constexpr ::foundation::effects::Test kTest = ::foundation::effects::testing::test();

// The first number past the three standard streams.
constexpr int kFirstOwnNumber = 3;

// The number of the open of file, or -1 for an error.
[[nodiscard]] int number_of_open(os::NamedFile file) noexcept {
    return os::open_named(kTest.io, kTest.block, file)
        .map([](os::OpenNumber opened) noexcept { return opened.raw(); })
        .value_or(-1);
}

// Each named file opens, and two opens of one file give two numbers.
void test_opens_each_named_file() {
    int const pagemap = number_of_open(os::NamedFile::own_pagemap);
    int const space = number_of_open(os::NamedFile::own_pid_namespace);
    int const null_input = number_of_open(os::NamedFile::null_device);
    int const second_null = number_of_open(os::NamedFile::null_device);
    CRUCIBLE_FATAL_INVARIANT(pagemap >= kFirstOwnNumber && space >= kFirstOwnNumber);
    CRUCIBLE_FATAL_INVARIANT(null_input >= kFirstOwnNumber && second_null >= kFirstOwnNumber);
    CRUCIBLE_FATAL_INVARIANT(pagemap != space && space != null_input && null_input != second_null);
}

// The root of each named file.
void test_names_the_root_of_each_file() {
    CRUCIBLE_FATAL_INVARIANT(os::root_of(os::NamedFile::own_pagemap) == os::ProcessRoot::proc);
    CRUCIBLE_FATAL_INVARIANT(os::root_of(os::NamedFile::own_pid_namespace) == os::ProcessRoot::proc);
    CRUCIBLE_FATAL_INVARIANT(os::root_of(os::NamedFile::null_device) == os::ProcessRoot::dev);
}

// The number 255 names no PTP clock on a test host, so its open gives
// enoent.
void test_refuses_a_missing_ptp_device() {
    bool const is_missing = os::open_ptp_device(kTest.io, kTest.block, os::PtpDeviceNumber::constant<255>())
                                .is_err_and([](os::Errno const& error) noexcept { return error == os::Errno::enoent; });
    CRUCIBLE_FATAL_INVARIANT(is_missing);
}

}  // namespace

int main() {
    test_opens_each_named_file();
    test_names_the_root_of_each_file();
    test_refuses_a_missing_ptp_device();
    return 0;
}
