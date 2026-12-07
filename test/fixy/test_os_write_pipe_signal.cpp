// The block of SIGPIPE of the full write of fixy/os/Fs.h is only for a kind
// whose write can raise the signal.
//
// Each case runs in a child process under a seccomp filter that makes each
// rt_sigprocmask give EPERM.  The block of the signal changes the mask with
// rt_sigprocmask, and a failed change of the mask ends the process with a trap
// (the pipe signal of foundation/os/PipeSignal.h).  So a child that writes to a
// regular file and exits with 0 proves that the write took no block.  A child
// that writes to a socket ends with the trap, which proves that the write of a
// socket keeps its block.  A host that refuses the filter skips the cases.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Io.h>
#include <fixy/os/Path.h>
#include <fixy/os/Process.h>
#include <fixy/os/Socket.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// A context of the test source, whose write goes through the write fault of a
// test, and a context of a product thread, whose write does not.
using TestCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
using ProductCtx =
    eff::ExecCtx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

// The exit code of a child whose host refuses the filter.
constexpr std::uint8_t kNoFilter = 4;

constexpr ::fixy::process::WaitLimit kChildLimit{60000};

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE: the test makes each change of the signal mask of a child fail")
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <cerrno>

namespace {

// Makes each rt_sigprocmask of this process give EPERM.  A host that refuses
// the filter ends the process with the code kNoFilter.
void refuse_each_mask_change() noexcept {
    ::sock_filter filter[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(::seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_rt_sigprocmask, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    ::sock_fprog program{.len = 4, .filter = filter};
    if (::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) ::_exit(kNoFilter);
    if (::prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) != 0) ::_exit(kNoFilter);
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// An unnamed regular file of /tmp.
template <class Ctx>
[[nodiscard]] fs::TemporaryFile make_file(Ctx const& ctx) noexcept {
    fs::DirectoryHandle const tmp =
        fs::open_directory(ctx,
                           fixy::sanitize_path(fixy::mint_tagged<fixy::tags::source::External>(fixy::TextView{"/tmp"}))
                               .expect("/tmp passes the sanitizer"))
            .expect("/tmp opens");
    return fs::mint_temporary_file_at(ctx, tmp.ref()).expect("a file of /tmp").consume();
}

// The report of a child that writes one byte with write_full on the handle
// that make_handle gives, under the filter of refuse_each_mask_change.
template <class Ctx, class MakeHandle>
[[nodiscard]] ::fixy::process::ChildReport write_under_the_filter(Ctx const ctx, MakeHandle make_handle) {
    auto const write_one_byte = [ctx, make_handle]() noexcept {
        auto const handle = make_handle(ctx);
        fixy::FixedArray<std::byte, 1> const byte{};
        refuse_each_mask_change();
        static_cast<void>(fs::write_full(ctx, handle.ref(), byte.view()));
    };
    ::fixy::process::Child child =
        ::fixy::process::spawn_child(kTest, write_one_byte).expect("the test starts a child");
    return ::fixy::process::wait_within(std::move(child), kChildLimit).expect("the child ends");
}

// True when the host refuses the filter, after a report of the skip.
[[nodiscard]] bool is_skipped(::fixy::process::ChildReport const& report) noexcept {
    if (!report.is_exit_with(kNoFilter)) return false;
    ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses a filter of the system calls of a child\n");
    return true;
}

template <class Ctx>
void a_write_of_a_file_takes_no_block(Ctx const ctx) {
    ::fixy::process::ChildReport const report =
        write_under_the_filter(ctx, [](Ctx const& own) noexcept { return make_file(own); });
    if (is_skipped(report)) return;
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
}

template <class Ctx>
void a_write_of_a_socket_keeps_its_block(Ctx const ctx) {
    using Tcp = ::fixy::net::socket_kind::TcpStream;
    ::fixy::process::ChildReport const report = write_under_the_filter(ctx, [](Ctx const& own) noexcept {
        return ::fixy::net::mint_socket<Tcp>(own).expect("the test makes a socket").consume();
    });
    if (is_skipped(report)) return;
    CRUCIBLE_TEST_ASSERT(kTest, !report.is_exit_with(0));
}

}  // namespace

int main() {
    a_write_of_a_file_takes_no_block(TestCtx{eff::testing::test()});
    a_write_of_a_file_takes_no_block(ProductCtx{eff::testing::bg()});
    a_write_of_a_socket_keeps_its_block(TestCtx{eff::testing::test()});
    a_write_of_a_socket_keeps_its_block(ProductCtx{eff::testing::bg()});
    return 0;
}
