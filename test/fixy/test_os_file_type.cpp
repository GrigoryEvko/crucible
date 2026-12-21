// The type of the file of an opened number (the opened descriptor of
// fixy/os/Fd.h): a Handle of the kind File is a regular file, and a Handle of
// the kind CharacterDevice a character device.
//
// Each file door, in each mode, refuses a path that names a character device,
// a terminal, a link to a device, a FIFO or a directory, and the refusal
// closes the number of the open.  A regular file, a file of procfs, a file of
// an exclusive open and a file with no name open.  The device door opens
// /dev/null and /dev/zero, it makes no file, and it refuses each file that is
// no character device.
//
// The last case opens a terminal in a session of its own.  Neither the refusal
// of the file door nor the open of the device door makes it the controlling
// terminal of the process.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/os/Process.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>
#include <foundation/os/File.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/OpenFlags.h>

#include "../scratch_dir.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[fifo-link-terminal]: a FIFO, a link and a terminal that the base does not make, and the type bits")
#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

// The type bits of foundation/os/OpenFlags.h are the bits of the C library.
using ::foundation::os::FileType;
static_assert(::foundation::os::kFileTypeMask == S_IFMT);
static_assert(std::to_underlying(FileType::fifo) == S_IFIFO && std::to_underlying(FileType::directory) == S_IFDIR);
static_assert(std::to_underlying(FileType::character_device) == S_IFCHR
              && std::to_underlying(FileType::block_device) == S_IFBLK);
static_assert(std::to_underlying(FileType::regular) == S_IFREG && std::to_underlying(FileType::socket) == S_IFSOCK);
static_assert(std::to_underlying(FileType::symbolic_link) == S_IFLNK);

// Makes a FIFO at path and keeps it open for reading and writing, so no open of
// it waits for the other end.  It gives the descriptor, or -1.
[[nodiscard]] int make_open_fifo(::crucible::test::ScratchPath const& path) noexcept {
    char const* const text = ::foundation::core::foreign_c_str(path.c_text().c_text());
    if (::mkfifo(text, 0600) != 0) return -1;
    return ::open(text, O_RDWR | O_CLOEXEC);
}

void close_fifo(int descriptor) noexcept { static_cast<void>(::close(descriptor)); }

// Makes a symbolic link at path to /dev/null.
[[nodiscard]] bool make_device_link(::crucible::test::ScratchPath const& path) noexcept {
    return ::symlink("/dev/null", ::foundation::core::foreign_c_str(path.c_text().c_text())) == 0;
}

// A pair of a terminal: the descriptor of the side that holds it, and the path
// of its device node.
class Terminal final {
public:
    Terminal() noexcept : holder_{::posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC)} {
        is_open_ = holder_ >= 0 && ::grantpt(holder_) == 0 && ::unlockpt(holder_) == 0
                && ::ptsname_r(holder_, path_, sizeof path_) == 0;
        while (is_open_ && path_[length_] != '\0') {
            ++length_;
        }
    }
    Terminal(Terminal const&) = delete("a terminal has one owner");
    Terminal& operator=(Terminal const&) = delete("a terminal has one owner");
    ~Terminal() noexcept {
        if (holder_ >= 0) static_cast<void>(::close(holder_));
    }

    [[nodiscard]] bool is_open() const noexcept { return is_open_; }

    // The path of the device node.  The text borrows the terminal.
    [[nodiscard]] ::fixy::TextView path() const& noexcept {
        return ::fixy::mint_foreign_text(path_, ::fixy::ElementCount{length_}).characters();
    }

private:
    int holder_ = -1;
    bool is_open_ = false;
    char path_[128] = {};
    std::size_t length_ = 0;
};

// Makes the calling process the leader of a new session, which has no
// controlling terminal.
[[nodiscard]] bool start_a_session() noexcept { return ::setsid() >= 0; }

// True when the process has a controlling terminal, which /dev/tty names.
[[nodiscard]] bool has_controlling_terminal() noexcept {
    int const descriptor = ::open("/dev/tty", O_RDWR | O_CLOEXEC | O_NOCTTY);
    if (descriptor < 0) return false;
    static_cast<void>(::close(descriptor));
    return true;
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
namespace src = ::fixy::tags::source;
using ::crucible::test::make_scratch_path;
using ::crucible::test::ScratchPath;
using ::foundation::os::Errno;

using WriteCreate = ::fixy::atom::fs::mode<fs::open_mode::WriteCreate>;
using WriteAppend = ::fixy::atom::fs::mode<fs::open_mode::WriteAppend>;
using WriteTruncate = ::fixy::atom::fs::mode<fs::open_mode::WriteTruncate>;
using ReadWrite = ::fixy::atom::fs::mode<fs::open_mode::ReadWrite>;
using WriteExclusive = ::fixy::atom::fs::mode<fs::open_mode::WriteExclusive>;

// True when the running kernel refuses a file of another type in the open
// (OPENAT2_REGULAR of 7.2).  Such a kernel gives eftype where an older kernel
// gives eloop for a link at the last part.  The modes of the file doors that
// write also make a file, so a directory gives eisdir on each kernel.
[[nodiscard]] bool is_refused_in_the_open() noexcept {
    return foundation::os::judge_flag(foundation::os::KernelFlag::open_regular_only, foundation::os::running_kernel())
        == foundation::os::FlagVerdict::admitted;
}

// The error of the open of a file at a link at the last part of its path.
[[nodiscard]] Errno link_error() noexcept { return is_refused_in_the_open() ? Errno::eftype : Errno::eloop; }

[[nodiscard]] fixy::AbsolutePath sanitized(fixy::TextView text) {
    return fixy::sanitize_absolute_path(fixy::mint_tagged<src::External>(text))
        .expect("each test path passes the sanitizer");
}

// The root directory of the directory part of the absolute path text, and
// the final name under it.
struct RootAndName {
    fs::DirectoryHandle root;
    fs::FinalPath split;
};

[[nodiscard]] RootAndName root_and_name(fixy::TextView text) {
    fs::FinalPath split = fs::split_final_path(sanitized(text)).expect("each test path names a final entry");
    fs::DirectoryHandle root = ::crucible::test::open_planned_root<fs::directory_rights>(kTest, split.parent)
                                   .expect("the directory part opens");
    return RootAndName{.root = std::move(root), .split = std::move(split)};
}

// The open with Atoms of the file at the absolute path text, beneath its
// directory part, which a set of the test plans as a root.
template <class... Atoms>
[[nodiscard]] fixy::Result<fixy::Linear<fs::FileOf<Atoms...>>, Errno> mint_at_path(fixy::TextView text) {
    RootAndName const at = root_and_name(text);
    return fs::mint_file_at<Atoms...>(kTest, at.root.ref(), at.split.name.c_text());
}

// The open with Access of the device at the absolute path text, beneath its
// directory part, which a set of the test plans as a root.
template <fs::DeviceAccess Access>
[[nodiscard]] fixy::Result<fixy::Linear<fs::CharacterDevice<Access>>, Errno> device_at_path(fixy::TextView text) {
    RootAndName const at = root_and_name(text);
    return fs::mint_character_device_at<Access>(kTest, at.root.ref(), at.split.name.c_text());
}

// The error of a mint, or the zero error when it gave a handle, which ends
// here.
template <class Owned>
[[nodiscard]] Errno error_of(fixy::Result<fixy::Linear<Owned>, Errno> minted) {
    return std::move(minted).match(
        [](fixy::Linear<Owned> opened) {
            static_cast<void>(std::move(opened).consume());
            return Errno{};
        },
        [](Errno error) { return error; });
}

// The count of the descriptors of the process.
[[nodiscard]] std::size_t count_descriptors() {
    std::size_t count = 0;
    foundation::os::for_each_entry(kTest.cap().io, kTest.cap().block, kTest.cap().nondet, "/proc/self/fd",
                                   [&count](foundation::os::DirectoryEntry const&) noexcept {
                                       ++count;
                                       return foundation::os::Visit::proceed;
                                   })
        .expect("the list of the descriptors opens");
    return count;
}

// Each mode of mint_file_at refuses the final name of the path beneath its
// directory part, a planned root, and the refusal leaves no open descriptor.
// The read-only mode gives of_reading.  Each mode that can make a file gives
// of_creating, and the exclusive mode gives eexist, because its path names an
// entry.
void expect_each_mode_refuses(fixy::TextView text, Errno of_creating = Errno::eftype,
                              Errno of_reading = Errno::eftype) {
    RootAndName const at = root_and_name(text);
    fs::DirectoryRef<fs::directory_rights> const root = at.root.ref();
    fixy::CText const name = at.split.name.c_text();
    std::size_t const before = count_descriptors();
    CRUCIBLE_TEST_ASSERT(kTest, error_of(fs::mint_file_at<fs::read_only>(kTest, root, name)) == of_reading);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(fs::mint_file_at<WriteCreate>(kTest, root, name)) == of_creating);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(fs::mint_file_at<WriteAppend>(kTest, root, name)) == of_creating);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(fs::mint_file_at<WriteTruncate>(kTest, root, name)) == of_creating);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(fs::mint_file_at<ReadWrite>(kTest, root, name)) == of_creating);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(fs::mint_file_at<WriteExclusive>(kTest, root, name)) == Errno::eexist);
    bool const is_log_refused = fs::mint_durable_log_at(kTest, root, name)
                                    .match(
                                        [](fs::DurableLog log) {
                                            fs::close_log(kTest, std::move(log));
                                            return false;
                                        },
                                        [of_creating](fs::DurableFault fault) {
                                            return fault.step == fs::DurableStep::open && fault.error == of_creating;
                                        });
    CRUCIBLE_TEST_ASSERT(kTest, is_log_refused);
    CRUCIBLE_TEST_ASSERT(kTest, count_descriptors() == before && "a refusal closes the number of its open");
}

// A path of a device, of a terminal, of a link to a device, of a FIFO or of a
// directory names no File.  A link at the last part gives link_error(),
// because the doors under a directory follow none.
void test_no_file_door_opens_another_type() {
    fs::TemporaryDirectory const scratch =
        crucible::test::make_scratch_directory(kTest).expect("the scratch directory opens");
    ScratchPath const fifo_path = make_scratch_path(scratch, "fifo");
    ScratchPath const link_path = make_scratch_path(scratch, "link");
    int const fifo = make_open_fifo(fifo_path);
    CRUCIBLE_TEST_ASSERT(kTest, fifo >= 0 && make_device_link(link_path));
    Terminal const terminal{};
    CRUCIBLE_TEST_ASSERT(kTest, terminal.is_open() && "the host makes a terminal");

    expect_each_mode_refuses("/dev/null");
    expect_each_mode_refuses("/dev/zero");
    expect_each_mode_refuses(terminal.path());
    expect_each_mode_refuses(link_path.c_text().view(), link_error(), link_error());
    expect_each_mode_refuses(fifo_path.c_text().view());
    // The kernel itself refuses an open of a directory that can make a file.
    expect_each_mode_refuses(scratch.path().view(), Errno::eisdir);
    close_fifo(fifo);
    fixy::check::pass(kTest, "  test_no_file_door_opens_another_type: PASSED\n");
}

// The doors beneath a directory refuse the same types.  A link at the last part
// gives link_error(), because these doors follow none.
void test_no_door_beneath_opens_another_type() {
    // An open below has a mode that can make its file, so the root asks for
    // lookup and create, and each open is refused by the type.
    constexpr fixy::os::RightSet kOpenRights = fixy::os::RightSet::lookup | fixy::os::RightSet::create;
    fs::RootHandle<kOpenRights> const devices =
        ::crucible::test::open_planned_root<kOpenRights>(kTest, sanitized("/dev")).expect("/dev opens");
    fs::TemporaryDirectory const scratch =
        crucible::test::make_scratch_directory(kTest).expect("the scratch directory opens");
    CRUCIBLE_TEST_ASSERT(kTest, make_device_link(make_scratch_path(scratch, "link")));
    std::size_t const before = count_descriptors();
    CRUCIBLE_TEST_ASSERT(kTest,
                         error_of(fs::mint_file_at<fs::read_only>(kTest, devices.ref(), "null")) == Errno::eftype);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(fs::mint_file_at<ReadWrite>(kTest, devices.ref(), "null")) == Errno::eftype);
    CRUCIBLE_TEST_ASSERT(kTest,
                         error_of(fs::mint_file_at<fs::read_only>(kTest, scratch.ref(), "link")) == link_error());
    CRUCIBLE_TEST_ASSERT(kTest, error_of(fs::mint_file_at<fs::read_only>(kTest, scratch.ref(), ".")) == Errno::eftype);
    fixy::GrowText text = fixy::mint_grow_text(64);
    CRUCIBLE_TEST_ASSERT(
        kTest, fs::read_whole_at(kTest, kTest.cap().alloc, devices.ref(), "zero", text).err().value_or(Errno{})
                   == Errno::eftype);
    CRUCIBLE_TEST_ASSERT(kTest, count_descriptors() == before && "a refusal closes the number of its open");
    fixy::check::pass(kTest, "  test_no_door_beneath_opens_another_type: PASSED\n");
}

// The text of the end of a child whose open of a FIFO gives eftype.
// The bound of the wait for a child whose open of a FIFO must not wait.
constexpr fixy::process::WaitLimit kOpenLimit{20000};

// Runs open in a child, and expects that open gives true: a refusal of the
// FIFO with no wait.  The parent waits for the child at most kOpenLimit, so
// an open that waits for the peer ends at the limit, and the case fails.
template <class Open>
void expect_refusal_with_no_wait(Open const& open) {
    fixy::process::Child child = fixy::process::spawn_child(kTest, [&open] noexcept {
                                     if (!open()) fixy::fatal("the open of the FIFO gives a result other than eftype");
                                 }).expect("the test starts a child");
    fixy::process::ChildReport const report =
        fixy::process::wait_within(std::move(child), kOpenLimit).expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(kTest, !report.is_ended_at_limit() && "the open of the FIFO does not wait for its peer");
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0) && "the open of the FIFO gives eftype");
}

// On a kernel with OPENAT2_REGULAR, the open of a FIFO with no peer gives
// eftype at once: the read of read_file of foundation/os/File.h, a read open
// with no writer, a write open with no reader, and the mint of a durable log
// at the name of the FIFO.  The FIFO is closed at each end before the cases.
// On an older kernel such an open waits for its peer, so the case reports a
// skip there.
void test_fifo_with_no_peer_is_refused_at_once() {
    if (!is_refused_in_the_open()) {
        fixy::check::pass(kTest, "  test_fifo_with_no_peer_is_refused_at_once: SKIPPED, the kernel is before 7.2\n");
        return;
    }
    fs::TemporaryDirectory const scratch =
        crucible::test::make_scratch_directory(kTest).expect("the scratch directory opens");
    ScratchPath const fifo_path = make_scratch_path(scratch, "fifo");
    int const fifo = make_open_fifo(fifo_path);
    CRUCIBLE_TEST_ASSERT(kTest, fifo >= 0);
    close_fifo(fifo);
    fs::DirectoryRef<fs::directory_rights> const root = scratch.ref();
    expect_refusal_with_no_wait([&fifo_path] {
        fixy::FixedText<8> text{};
        return foundation::os::read_file(kTest.cap().io, kTest.cap().block, fifo_path.c_text(), text)
            .is_err_and([](Errno const& error) noexcept { return error == Errno::eftype; });
    });
    expect_refusal_with_no_wait(
        [root] { return error_of(fs::mint_file_at<fs::read_only>(kTest, root, "fifo")) == Errno::eftype; });
    expect_refusal_with_no_wait(
        [root] { return error_of(fs::mint_file_at<WriteAppend>(kTest, root, "fifo")) == Errno::eftype; });
    expect_refusal_with_no_wait([root] {
        return fs::mint_durable_log_at(kTest, root, "fifo")
            .match(
                [](fs::DurableLog log) {
                    fs::close_log(kTest, std::move(log));
                    return false;
                },
                [](fs::DurableFault fault) {
                    return fault.step == fs::DurableStep::open && fault.error == Errno::eftype;
                });
    });
    fixy::check::pass(kTest, "  test_fifo_with_no_peer_is_refused_at_once: PASSED\n");
}

// A regular file opens in each mode, and so do a file of procfs and a file
// with no name.
void test_regular_files_open() {
    fs::TemporaryDirectory const scratch =
        crucible::test::make_scratch_directory(kTest).expect("the scratch directory opens");
    fs::DirectoryRef<fs::directory_rights> const root = scratch.ref();
    CRUCIBLE_TEST_ASSERT(kTest, error_of(fs::mint_file_at<WriteExclusive>(kTest, root, "file")) == Errno{});
    CRUCIBLE_TEST_ASSERT(kTest, error_of(fs::mint_file_at<fs::read_only>(kTest, root, "file")) == Errno{});
    CRUCIBLE_TEST_ASSERT(kTest, error_of(fs::mint_file_at<WriteCreate>(kTest, root, "file")) == Errno{});
    CRUCIBLE_TEST_ASSERT(kTest, error_of(fs::mint_file_at<WriteAppend>(kTest, root, "file")) == Errno{});
    CRUCIBLE_TEST_ASSERT(kTest, error_of(fs::mint_file_at<WriteTruncate>(kTest, root, "file")) == Errno{});
    CRUCIBLE_TEST_ASSERT(kTest, error_of(fs::mint_file_at<ReadWrite>(kTest, root, "file")) == Errno{});
    CRUCIBLE_TEST_ASSERT(kTest, error_of(fs::mint_temporary_file_at(kTest, root)) == Errno{});
    CRUCIBLE_TEST_ASSERT(kTest, error_of(mint_at_path<fs::read_only>("/proc/self/status")) == Errno{});
    fixy::check::pass(kTest, "  test_regular_files_open: PASSED\n");
}

// The device door opens a device with the rights of its access, and the reads
// and the writes of the device work through it.
void test_device_door_opens_devices() {
    using fs::DeviceAccess;
    fs::CharacterDevice<DeviceAccess::read_write> const null =
        device_at_path<DeviceAccess::read_write>("/dev/null").expect("/dev/null opens").consume();
    CRUCIBLE_TEST_ASSERT(kTest, fs::write_full(kTest, null.ref(), fixy::TextView{"lost bytes"}).is_ok());
    auto const [read_of_null, no_bytes] = fixy::build_fixed_array<std::byte, 8>(
        [&null](auto run) noexcept { return fs::read_full(kTest, null.ref(), std::move(run)).value_or(99); });
    CRUCIBLE_TEST_ASSERT(kTest, read_of_null == 0 && "/dev/null is at its end at once");

    fs::ReadRootHandle const devices =
        ::crucible::test::open_planned_root<fs::read_root_rights>(kTest, sanitized("/dev")).expect("/dev opens");
    fs::CharacterDevice<DeviceAccess::read_only> const zero =
        fs::mint_character_device_at<DeviceAccess::read_only>(kTest, devices.ref(), "zero")
            .expect("/dev/zero opens beneath /dev")
            .consume();
    fixy::HeapArray<std::byte> sevens =
        fixy::mint_heap_array(kTest.cap().alloc, fixy::HeapCount<std::byte>::constant<std::size_t{8}>(), std::byte{7});
    auto [read_of_zero, bytes] = fixy::with_mut(std::move(sevens), [&zero](auto run) noexcept {
        return fs::read_full(kTest, zero.ref(), std::move(run)).value_or(99);
    });
    std::size_t zeros = 0;
    for (std::byte const value : bytes.view()) {
        zeros += value == std::byte{0} ? 1U : 0U;
    }
    CRUCIBLE_TEST_ASSERT(kTest, read_of_zero == 8 && zeros == 8);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(device_at_path<DeviceAccess::write_only>("/dev/null")) == Errno{});
    fixy::check::pass(kTest, "  test_device_door_opens_devices: PASSED\n");
}

// The device door refuses each file that is no character device, and it makes
// no file at a path that names none.
void test_device_door_refuses_another_type() {
    using fs::DeviceAccess;
    fs::TemporaryDirectory const scratch =
        crucible::test::make_scratch_directory(kTest).expect("the scratch directory opens");
    ScratchPath const file_path = make_scratch_path(scratch, "file");
    ScratchPath const fifo_path = make_scratch_path(scratch, "fifo");
    ScratchPath const missing_path = make_scratch_path(scratch, "missing");
    int const fifo = make_open_fifo(fifo_path);
    CRUCIBLE_TEST_ASSERT(kTest, fifo >= 0 && make_device_link(make_scratch_path(scratch, "link")));
    CRUCIBLE_TEST_ASSERT(kTest, error_of(fs::mint_file_at<WriteExclusive>(kTest, scratch.ref(), "file")) == Errno{});

    std::size_t const before = count_descriptors();
    auto const refusal_of = [](fixy::TextView path) { return error_of(device_at_path<DeviceAccess::read_only>(path)); };
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of(file_path.c_text().view()) == Errno::eftype);
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of(fifo_path.c_text().view()) == Errno::eftype);
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of(scratch.path().view()) == Errno::eftype);
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of("/proc/self/status") == Errno::eftype);
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of(missing_path.c_text().view()) == Errno::enoent);
    CRUCIBLE_TEST_ASSERT(kTest, fs::has_entry_at(kTest, scratch.ref(), "missing").value_or(true) == false);
    CRUCIBLE_TEST_ASSERT(kTest,
                         error_of(fs::mint_character_device_at<DeviceAccess::read_only>(kTest, scratch.ref(), "link"))
                             == Errno::eloop);
    CRUCIBLE_TEST_ASSERT(kTest, count_descriptors() == before && "a refusal closes the number of its open");
    fs::DirectoryHandle const empty{};
    CRUCIBLE_TEST_ASSERT(
        kTest, error_of(fs::mint_character_device_at<DeviceAccess::read_only>(kTest, empty.ref(), "/dev/null"))
                   == Errno::ebadf);
    close_fifo(fifo);
    fixy::check::pass(kTest, "  test_device_door_refuses_another_type: PASSED\n");
}

// The body of the child of the terminal case.  The child leads a session with
// no controlling terminal, and neither door gives it one.
void open_terminal_in_a_session() noexcept {
    using fs::DeviceAccess;
    if (!start_a_session() || has_controlling_terminal()) ::fixy::fatal("the child does not start a session");
    Terminal const terminal{};
    if (!terminal.is_open()) ::fixy::fatal("the host makes no terminal");
    if (error_of(mint_at_path<ReadWrite>(terminal.path())) != Errno::eftype) {
        ::fixy::fatal("the file door opened a terminal");
    }
    if (has_controlling_terminal()) ::fixy::fatal("the file door made its terminal the controlling terminal");
    fs::CharacterDevice<DeviceAccess::read_write> const device =
        device_at_path<DeviceAccess::read_write>(terminal.path()).expect("the device door opens a terminal").consume();
    if (has_controlling_terminal()) ::fixy::fatal("the device door made its terminal the controlling terminal");
    if (!device.is_open()) ::fixy::fatal("the device door gave an empty handle");
}

void test_no_open_takes_a_controlling_terminal() {
    auto run_session = [] noexcept { open_terminal_in_a_session(); };
    ::fixy::process::Child child =
        ::fixy::process::spawn_child(kTest, run_session).expect("the test starts the child of the session");
    const ::fixy::process::ChildReport report =
        ::fixy::process::wait(std::move(child)).expect("the test waits for the child of the session");
    if (!report.is_exit_with(0)) fixy::report(fixy::Sink::Err, "{}", report.output());
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
    fixy::check::pass(kTest, "  test_no_open_takes_a_controlling_terminal: PASSED\n");
}

}  // namespace

int main() {
    test_no_file_door_opens_another_type();
    test_no_door_beneath_opens_another_type();
    test_regular_files_open();
    test_device_door_opens_devices();
    test_device_door_refuses_another_type();
    test_no_open_takes_a_controlling_terminal();
    test_fifo_with_no_peer_is_refused_at_once();
    ::fixy::check::pass(kTest, "test_os_file_type: all tests passed\n");
    return 0;
}
