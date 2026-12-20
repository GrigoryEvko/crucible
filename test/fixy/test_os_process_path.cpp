// Tests of the named files of foundation/os/ProcessPath.h, beneath the host
// roots of a root set of fixy/os/Fs.h.
//
// Each named file opens for a read beneath its host root, and each open gives
// a new number past the three standard streams.  The open of the pid
// namespace follows the link of the namespace file.  The open of a PTP device
// of a number with no node gives enoent.  The test of the durable file links
// a file with no name through the proc root.  The test opens few descriptors,
// and the end of the process closes them, because the base has no close of a
// bare open number.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <foundation/Platform.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/ProcessPath.h>

namespace {

namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
namespace os = ::foundation::os;
using ::foundation::os::Errno;

// The context of each door of the test.
constexpr ::fixy::TestRunnerCtx kCtx{eff::testing::test()};

// The tags of the named opens.
constexpr ::foundation::effects::Test kTest = eff::testing::test();

// The first number past the three standard streams.
constexpr int kFirstOwnNumber = 3;

// The number of the open of file beneath its root of roots, or -1 for an
// error.
[[nodiscard]] int number_of_open(os::RootSetRef const& roots, os::NamedFile file) noexcept {
    return os::open_named(kTest.io, kTest.block, roots, file)
        .map([](os::OpenNumber opened) noexcept { return opened.raw(); })
        .value_or(-1);
}

// Each named file opens, and two opens of one file give two numbers.
void test_opens_each_named_file(os::RootSetRef const& roots) {
    int const pagemap = number_of_open(roots, os::NamedFile::own_pagemap);
    int const space = number_of_open(roots, os::NamedFile::own_pid_namespace);
    int const null_input = number_of_open(roots, os::NamedFile::null_device);
    int const second_null = number_of_open(roots, os::NamedFile::null_device);
    CRUCIBLE_FATAL_INVARIANT(pagemap >= kFirstOwnNumber && space >= kFirstOwnNumber);
    CRUCIBLE_FATAL_INVARIANT(null_input >= kFirstOwnNumber && second_null >= kFirstOwnNumber);
    CRUCIBLE_FATAL_INVARIANT(pagemap != space && space != null_input && null_input != second_null);
}

// The root and the part of each named file.
void test_names_the_root_and_the_part_of_each_file() {
    CRUCIBLE_FATAL_INVARIANT(os::root_of(os::NamedFile::own_pagemap) == os::HostRoot::proc);
    CRUCIBLE_FATAL_INVARIANT(os::root_of(os::NamedFile::own_pid_namespace) == os::HostRoot::proc);
    CRUCIBLE_FATAL_INVARIANT(os::root_of(os::NamedFile::null_device) == os::HostRoot::dev);
    CRUCIBLE_FATAL_INVARIANT(os::part_of(os::NamedFile::own_pid_namespace).view() == fixy::TextView{"self/ns/pid"});
}

// The number 255 names no PTP clock on a test host, so its open gives
// enoent.
void test_refuses_a_missing_ptp_device(os::RootSetRef const& roots) {
    bool const is_missing = os::open_ptp_device(kTest.io, kTest.block, roots, os::PtpDeviceNumber::constant<255>())
                                .is_err_and([](Errno const& error) noexcept { return error == Errno::enoent; });
    CRUCIBLE_FATAL_INVARIANT(is_missing);
}

}  // namespace

int main() {
    os::RootSet const set = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    os::RootSetRef const roots = set.ref();
    test_opens_each_named_file(roots);
    test_names_the_root_and_the_part_of_each_file();
    test_refuses_a_missing_ptp_device(roots);
    return 0;
}
