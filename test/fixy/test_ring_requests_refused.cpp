// Tests of the requests of a ring of io_uring (fixy/concurrent/RingRequests.h) when the kernel refuses a
// call or does a part of it, and when a child after a fork uses the ring of its parent.
//
//   refuse_the_setup        The kernel refuses the setup.  The mint gives the error, and the caller reads
//                           the file with the plain call.
//   refuse_the_call         The kernel refuses the call that submits.  Each queued request ends with the
//                           error and gives its buffer back.
//   refuse_the_wait         The kernel refuses the wait while it has a buffer, and the process ends.
//   split_each_call         A signal interrupts each first call, and each second one submits one request of
//                           many.  Each request gets the bytes of its own offset.
//   write_to_a_limit        A write reaches the limit of the size of a file.  The kernel gives no error,
//                           and the end is short.
//   child_uses_the_ring     A child uses its copy of the ring and ends it, while the parent has a request
//                           that is queued or runs.  The child gets no start, its copy of the request ends
//                           with ecanceled, and a ring of its own works.  The request of the parent gets
//                           each byte.
//   child_finds_an_end      An end of the parent stands in the queue while a child waits for its copy of the
//                           request.  The parent then gets this end with no call.
//
// Each case but the first one needs a kernel that permits io_uring.  With no such kernel the test states
// that they did not run.

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/RingRequests.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Io.h>
#include <fixy/os/Process.h>

#include <foundation/Quarantine.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../filtered_call.h"
#include "../scratch_dir.h"
#include "copy_fork.h"
#include "ring_rig.h"

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[limit-the-size-of-a-file]: a limit of the process makes the kernel write a part of a buffer and give no error")
#include <sys/resource.h>

namespace {

// Limits the size of each file that the process writes, for the rest of its life.
[[nodiscard]] bool limit_file_size(std::uint64_t bytes) noexcept {
    ::rlimit const limit{.rlim_cur = bytes, .rlim_max = bytes};
    return ::setrlimit(RLIMIT_FSIZE, &limit) == 0;
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

using namespace ring_rig;
using ::crucible::test::CallArgument;
using ::crucible::test::CopyFork;
using ::crucible::test::FilteredSyscall;

// States that a case did not run, and gives has_filter back.
[[nodiscard]] bool report_filter(bool has_filter) noexcept {
    if (!has_filter) ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses the filter\n");
    return has_filter;
}

void refuse_the_setup(fs::TemporaryDirectory const& scratch, Errno error) noexcept {
    ReadWriteFile const file = pattern_file(scratch, "plain-calls", 19);
    CRUCIBLE_TEST_ASSERT(
        kTest, ends_well_in_a_child([&scratch, error] noexcept {
            if (!report_filter(::crucible::test::filter_call(
                    {.call = FilteredSyscall::io_uring_setup, .mask = 0, .error = ::fixy::some(error)})))
                return;
            ReadWriteFile const own_file = open_file(scratch, "plain-calls");
            bool const is_whole = make_ring<8>().match(
                [](::fixy::Linear<RingWith<8>> ring) noexcept {
                    static_cast<void>(std::move(ring).consume());
                    return false;
                },
                [&own_file, error](Errno refused) noexcept {
                    auto [moved, bytes] = ::fixy::build_fixed_array<std::byte, kBytes>([&own_file](auto run) noexcept {
                        return fs::read_full_at(kTest, own_file.ref(), std::move(run), fs::FileOffset{0}).value_or(0);
                    });
                    std::size_t right = 0;
                    for (std::byte const held : bytes)
                        right += held == byte_of(19, right) ? 1U : 0U;
                    return refused == error && moved == kBytes && right == kBytes;
                });
            if (!is_whole) ::fixy::fatal("the plain read after a refused setup is wrong");
        }));
}

// The kernel refuses a call that submits two requests, and it takes a call with one.  The third and the fourth
// request go alone, so neither one must bring a refused one with it: the file keeps its pattern, because no write of
// a refused request runs.  The third one gets the entry of the first one, so only the fourth one shows an entry of the
// second one that stayed in the queue.
void refuse_the_call(fs::TemporaryDirectory const& scratch, Errno error) noexcept {
    ReadWriteFile const whole_file = pattern_file(scratch, "refused-call", 31);
    CRUCIBLE_TEST_ASSERT(
        kTest, ends_well_in_a_child([&scratch, error] noexcept {
            ReadWriteFile const file = open_file(scratch, "refused-call");
            auto [has_errors, ring] = c::mint_ring_requests(
                kTest, make_ring<8>().expect("the parent made a ring too"), [&file, error](auto& requests) noexcept {
                    if (!report_filter(::crucible::test::filter_call({.call = FilteredSyscall::io_uring_enter,
                                                                      .argument = CallArgument::second,
                                                                      .value = 2,
                                                                      .error = ::fixy::some(error)})))
                        return true;
                    return c::mint_completion<ParkAtOnce, io::TransferEnd>([&](auto& /*cell*/, auto near) noexcept {
                        auto first = requests.write(std::move(near), file.ref(), fs::FileOffset{0}, pattern_bytes(2))
                                         .expect("the ring has a free entry");
                        auto [second_end, second_bytes] = read_now(requests, file, fs::FileOffset{0}, zero_bytes());
                        auto [first_end, first_bytes] = requests.wait(kTest, std::move(first));
                        auto [third_end, third_bytes] = read_now(requests, file, fs::FileOffset{0}, zero_bytes());
                        auto [fourth_end, fourth_bytes] = read_now(requests, file, fs::FileOffset{9}, zero_bytes());
                        if (!is_short_end(fourth_end, kBytes - 9) || !holds_pattern(fourth_bytes, 31, 9, kBytes - 9))
                            return false;
                        return error_of(first_end) == error && error_of(second_end) == error
                            && holds_pattern(first_bytes, 2, 0, kBytes) && holds_pattern(second_bytes, 0, 0, 0)
                            && is_whole_end(third_end, kBytes) && holds_pattern(third_bytes, 31, 0, kBytes);
                    });
                });
            if (!has_errors) ::fixy::fatal("a refused call did not end each queued request with its error");
            static_cast<void>(std::move(ring).consume());
        }));
}

// The kernel refuses the wait after it took the request.  A file system whose reads wait gives the end later, as
// tmpfs does through a thread of the kernel, and the process must end then.  A file system with the bytes at hand
// gives the end with the first call, and the wait makes no call.
void refuse_the_wait(fs::TemporaryDirectory const& scratch) noexcept {
    ReadWriteFile const file = pattern_file(scratch, "refused-wait", 29);
    auto const wait_with_no_call = [&scratch] noexcept {
        ReadWriteFile const own_file = open_file(scratch, "refused-wait");
        auto [is_whole, ring] = c::mint_ring_requests(
            kTest, make_ring<8>().expect("the parent made a ring too"), [&own_file](auto& requests) noexcept {
                return c::mint_completion<ParkAtOnce, io::TransferEnd>([&](auto& /*cell*/, auto source) noexcept {
                    auto request = requests.read(std::move(source), own_file.ref(), fs::FileOffset{0}, zero_bytes())
                                       .expect("the ring has a free entry");
                    requests.start_queued(kTest);
                    static_cast<void>(report_filter(::crucible::test::filter_call(
                        {.call = FilteredSyscall::io_uring_enter, .mask = 0, .error = ::fixy::some(Errno::eperm)})));
                    auto [end, bytes] = requests.wait(kTest, std::move(request));
                    return is_whole_end(end, kBytes) && holds_pattern(bytes, 29, 0, kBytes);
                });
            });
        if (!is_whole) ::fixy::fatal("the wait gave an end that is not the end of the read");
        static_cast<void>(std::move(ring).consume());
    };
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(::fixy::process::spawn_child(kTest, wait_with_no_call).expect("the test starts a child"))
            .expect("the test waits for its child");
    bool const is_ended_by_the_refusal =
        report.is_signaled_by(::foundation::os::kAbortSignal)
        && ::foundation::core::find(report.output(), "the kernel refused the wait for a request of a ring").is_some();
    CRUCIBLE_TEST_ASSERT(kTest, is_ended_by_the_refusal || report.is_exit_with(0));
}

// Eight reads need at least eight calls that submit one of them, and a signal interrupts a call before each one.
void split_each_call(fs::TemporaryDirectory const& scratch) noexcept {
    ReadWriteFile const whole_file = pattern_file(scratch, "split-calls", 23);
    CRUCIBLE_TEST_ASSERT(kTest, ends_well_in_a_child([&scratch] noexcept {
                             ReadWriteFile const file = open_file(scratch, "split-calls");
                             auto [is_right, ring] = c::mint_ring_requests(
                                 kTest, make_ring<8>().expect("the parent made a ring too"),
                                 [&file](auto& requests) noexcept {
                                     if (!report_filter(::crucible::test::split_ring_calls())) return true;
                                     return read_each<8>(requests, file) && ::crucible::test::count_split_calls() >= 16;
                                 });
                             if (!is_right) ::fixy::fatal("a call that the kernel split lost a request");
                             static_cast<void>(std::move(ring).consume());
                         }));
}

// The file can hold 8,192 bytes, so the kernel writes a part of the buffer and gives no error.
void write_to_a_limit(fs::TemporaryDirectory const& scratch) noexcept {
    CRUCIBLE_TEST_ASSERT(
        kTest, ends_well_in_a_child([&scratch] noexcept {
            constexpr std::size_t kLimit = 8192;
            ReadWriteFile const file = open_file(scratch, "limited");
            auto [is_right, ring] = c::mint_ring_requests(
                kTest, make_ring<8>().expect("the parent made a ring too"), [&file](auto& requests) noexcept {
                    CRUCIBLE_FATAL_INVARIANT(limit_file_size(kLimit));
                    auto [part, source] = write_now(requests, file, fs::FileOffset{0}, pattern_bytes(47));
                    auto [read_part, target] = read_now(requests, file, fs::FileOffset{0}, zero_bytes());
                    return is_short_end(part, kLimit) && holds_pattern(source, 47, 0, kBytes)
                        && is_short_end(read_part, kLimit) && holds_pattern(target, 47, 0, kLimit);
                });
            if (!is_right) ::fixy::fatal("a write that reached the limit of a file has the wrong end");
            static_cast<void>(std::move(ring).consume());
        }));
}

// The state of the request of the parent at the fork.
enum class AtTheFork : std::uint8_t {
    // The submission queue holds it.
    is_queued,
    // The kernel has it.
    is_running,
};

// The first use that the child makes of its copy of the request.
enum class FirstUse : std::uint8_t {
    start_queued,
    wait_for_each,
    wait,
};

// The parent waits for the end of the child before its next step.  So the whole life of the child, with the end of its
// ring, stands between two steps of the parent.
void child_uses_the_ring(fs::TemporaryDirectory const& scratch, ::fixy::Linear<RingWith<8>> ring, AtTheFork state,
                         FirstUse use) noexcept {
    ReadWriteFile const file = pattern_file(scratch, "fork", 37);
    bool is_child = false;
    auto [is_right, ring_back] =
        c::mint_ring_requests(kTest, std::move(ring), [&file, &is_child, state, use](auto& requests) noexcept {
            return c::mint_completion<ParkAtOnce, io::TransferEnd>([&](auto& /*cell*/, auto source) noexcept {
                auto request = requests.read(std::move(source), file.ref(), fs::FileOffset{0}, zero_bytes())
                                   .expect("the ring has a free entry");
                if (state == AtTheFork::is_running) requests.start_queued(kTest);
                CopyFork const forked = CopyFork::here();
                is_child = forked.is_child();
                if (!is_child) {
                    bool const is_child_right = forked.has_child_ended_well();
                    auto [end, bytes] = requests.wait(kTest, std::move(request));
                    auto [next_end, next] = read_now(requests, file, fs::FileOffset{0}, zero_bytes());
                    return is_child_right && is_whole_end(end, kBytes) && holds_pattern(bytes, 37, 0, kBytes)
                        && is_whole_end(next_end, kBytes) && holds_pattern(next, 37, 0, kBytes);
                }
                bool const has_no_start =
                    is_refused(requests, file, fs::FileOffset{0}, c::StartRefusal::ring_is_of_the_parent);
                if (use == FirstUse::start_queued) requests.start_queued(kTest);
                if (use == FirstUse::wait_for_each) requests.wait_for_each(kTest);
                auto [end, bytes] = requests.wait(kTest, std::move(request));
                // The kernel can write the bytes of a request that runs before the fork copies them.
                bool const has_no_byte = state == AtTheFork::is_running || holds_pattern(bytes, 37, 0, 0);
                return has_no_start && error_of(end) == Errno::ecanceled && has_no_byte;
            });
        });
    CRUCIBLE_TEST_ASSERT(kTest, is_right);
    static_cast<void>(std::move(ring_back).consume());
    if (!is_child) return;
    // The child sets up a ring of its own and reads the file with it.
    auto [is_own_right, own_ring] = c::mint_ring_requests(
        kTest, make_ring<8>().expect("the parent made a ring too"), [&file](auto& requests) noexcept {
            auto [end, bytes] = read_now(requests, file, fs::FileOffset{0}, zero_bytes());
            return is_whole_end(end, kBytes) && holds_pattern(bytes, 37, 0, kBytes);
        });
    CRUCIBLE_TEST_ASSERT(kTest, is_own_right);
    static_cast<void>(std::move(own_ring).consume());
    return CopyFork::end_child<void>();
}

// A request of a closed file ends inside of the call that submits it, so its end stands in the completion queue at the
// fork.  The filter then ends the parent at each call that enters a ring.
void child_finds_an_end(fs::TemporaryDirectory const& scratch) noexcept {
    ReadWriteFile const whole_file = pattern_file(scratch, "closes-first", 41);
    CRUCIBLE_TEST_ASSERT(
        kTest, ends_well_in_a_child([&scratch] noexcept {
            auto [is_right, ring] = c::mint_ring_requests(
                kTest, make_ring<8>().expect("the parent made a ring too"), [&scratch](auto& requests) noexcept {
                    return c::mint_completion<ParkAtOnce, io::TransferEnd>([&](auto& /*cell*/, auto source) noexcept {
                        auto const queue_from_a_file_that_closes = [&](auto own_source) noexcept {
                            ReadWriteFile const file = open_file(scratch, "closes-first");
                            return requests.read(std::move(own_source), file.ref(), fs::FileOffset{0}, zero_bytes())
                                .expect("the ring has a free entry");
                        };
                        auto request = queue_from_a_file_that_closes(std::move(source));
                        requests.start_queued(kTest);
                        CopyFork const forked = CopyFork::here();
                        if (forked.is_child()) {
                            auto [end, bytes] = requests.wait(kTest, std::move(request));
                            CRUCIBLE_FATAL_INVARIANT(error_of(end) == Errno::ecanceled && bytes.size() == kBytes);
                            return CopyFork::end_child<bool>();
                        }
                        bool const is_child_right = forked.has_child_ended_well();
                        static_cast<void>(report_filter(
                            ::crucible::test::end_process_at({.call = FilteredSyscall::io_uring_enter, .mask = 0})));
                        auto [end, bytes] = requests.wait(kTest, std::move(request));
                        return is_child_right && error_of(end) == Errno::ebadf && holds_pattern(bytes, 41, 0, 0);
                    });
                });
            if (!is_right) ::fixy::fatal("a child took the end of a request of its parent");
            static_cast<void>(std::move(ring).consume());
        }));
}

}  // namespace

int main() {
    fs::TemporaryDirectory const scratch =
        ::crucible::test::make_scratch_directory(kTest).expect("the test makes a scratch directory");
    refuse_the_setup(scratch, Errno::enosys);
    refuse_the_setup(scratch, Errno::eperm);
    refuse_the_setup(scratch, Errno::einval);
    if (!has_rings()) return 0;

    refuse_the_call(scratch, Errno::eagain);
    refuse_the_call(scratch, Errno::eperm);
    refuse_the_wait(scratch);
    split_each_call(scratch);
    write_to_a_limit(scratch);
    auto const ring = [] noexcept { return make_ring<8>().expect("the kernel gave a ring before"); };
    child_uses_the_ring(scratch, ring(), AtTheFork::is_queued, FirstUse::start_queued);
    child_uses_the_ring(scratch, ring(), AtTheFork::is_queued, FirstUse::wait_for_each);
    child_uses_the_ring(scratch, ring(), AtTheFork::is_running, FirstUse::wait_for_each);
    child_uses_the_ring(scratch, ring(), AtTheFork::is_running, FirstUse::wait);
    child_finds_an_end(scratch);
    return 0;
}
