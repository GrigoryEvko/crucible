// Tests of the requests of a ring of io_uring (fixy/concurrent/RingRequests.h).  The cases in which the
// kernel refuses a call, and the fork, stand in test_ring_requests_refused.cpp.
//
//   write_then_read           A write puts a pattern into a file, and a read of the same ring gives it
//                             back.  A read at the end of the file has a short end.
//   ends_of_one_call          Two requests end with one call, and a second call ends the process.
//   end_with_open_requests    The scope ends while a raw thread waits for a request of it.  The thread gets
//                             the end and the bytes, and the next scope of the ring sees no old end.
//   waiter_on_a_thread        A thread waits for the completion while the thread of the ring holds the
//                             request, and the end of the scope wakes it.
//   file_closes_early         The file closes after the queue and before the call.  The request ends
//                             with ebadf, and the kernel writes no byte of the buffer, also when a
//                             different file has the number of the closed one.
//   refuse_the_start          A full ring and a negative offset give the source and the buffer back.
//   fill_each_entry           Each entry of the ring has a request at one time, two times.  Each request
//                             waits for itself alone and gets the bytes of its own offset.
//
// Each case needs a kernel that permits io_uring.  With no such kernel the test states that they did not
// run.

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/RingRequests.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Io.h>

#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../filtered_call.h"
#include "../scratch_dir.h"
#include "ring_rig.h"
#include "slot_rig.h"

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[thread-outlives-its-scope]: a raw thread still waits for a request when the scope of its ring ends")
#include <thread>

namespace {

// A thread that no scope joins.  Each thread door of the base joins its thread inside of the call, so with
// them no completion passes the end of the scope of its ring.
class RawThread final {
    std::thread thread_{};

public:
    template <class Body>
    void start(Body&& body) {
        thread_ = std::thread{std::forward<Body>(body)};
    }
    void join() { thread_.join(); }
};

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

using namespace ring_rig;
using ::crucible::test::FilteredSyscall;
using ::slot_rig::run_two_sides;
using ::slot_rig::WorkerCtx;

void write_then_read(fs::TemporaryDirectory const& scratch, ::fixy::Linear<RingWith<8>> ring) noexcept {
    ReadWriteFile const file = open_file(scratch, "written");
    auto [is_whole, ring_back] = c::mint_ring_requests(kTest, std::move(ring), [&file](auto& requests) noexcept {
        auto [written, pattern] = write_now(requests, file, fs::FileOffset{0}, pattern_bytes(3));
        CRUCIBLE_TEST_ASSERT(kTest, is_whole_end(written, kBytes));
        CRUCIBLE_TEST_ASSERT(kTest, holds_pattern(pattern, 3, 0, kBytes));

        auto [whole, first] = read_now(requests, file, fs::FileOffset{0}, zero_bytes());
        CRUCIBLE_TEST_ASSERT(kTest, is_whole_end(whole, kBytes));
        CRUCIBLE_TEST_ASSERT(kTest, holds_pattern(first, 3, 0, kBytes));

        // The buffer goes to the kernel again, and a read past the middle ends at the end of the file.
        constexpr std::size_t kFrom = 10000;
        auto [part, second] = read_now(requests, file, fs::FileOffset{kFrom}, zero_bytes());
        CRUCIBLE_TEST_ASSERT(kTest, is_short_end(part, kBytes - kFrom));
        CRUCIBLE_TEST_ASSERT(kTest, holds_pattern(second, 3, kFrom, kBytes - kFrom));

        auto [none, third] = read_now(requests, file, fs::FileOffset{kBytes}, zero_bytes());
        CRUCIBLE_TEST_ASSERT(kTest, is_short_end(none, 0));
        CRUCIBLE_TEST_ASSERT(kTest, holds_pattern(third, 3, 0, 0));

        // An empty buffer has no address, and the kernel moves no byte.
        auto [empty_end, empty] = read_now(requests, file, fs::FileOffset{0}, Bytes{});
        return is_whole_end(empty_end, 0) && empty.size() == 0;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_whole);
    CRUCIBLE_TEST_ASSERT(kTest, std::move(ring_back).consume().is_open());
}

void fill_each_entry(fs::TemporaryDirectory const& scratch, ::fixy::Linear<RingWith<8>> ring) noexcept {
    ReadWriteFile const file = pattern_file(scratch, "each-entry", 23);
    auto [is_right, ring_back] = c::mint_ring_requests(kTest, std::move(ring), [&file](auto& requests) noexcept {
        // The second round takes the entries of the first one again.
        bool const is_first_right = read_each<8>(requests, file);
        return read_each<8>(requests, file) && is_first_right;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_right);
    static_cast<void>(std::move(ring_back).consume());
}

void ends_of_one_call(fs::TemporaryDirectory const& scratch) noexcept {
    ReadWriteFile const file = pattern_file(scratch, "one-call", 5);
    CRUCIBLE_TEST_ASSERT(
        kTest, ends_well_in_a_child([&scratch] noexcept {
            // A child opens its own file and its own ring, because each one stays on its thread.
            ReadWriteFile const own_file = open_file(scratch, "one-call");
            auto [is_whole, ring] = c::mint_ring_requests(
                kTest, make_ring<8>().expect("the parent made a ring too"), [&own_file](auto& requests) noexcept {
                    return c::mint_completion<ParkAtOnce, io::TransferEnd>([&](auto& /*cell*/, auto near) noexcept {
                        auto first = requests.read(std::move(near), own_file.ref(), fs::FileOffset{0}, zero_bytes())
                                         .expect("the ring has a free entry");
                        bool const is_second = c::mint_completion<ParkAtOnce, io::TransferEnd>([&](auto& /*cell*/,
                                                                                                   auto far) noexcept {
                            auto second = requests.read(std::move(far), own_file.ref(), fs::FileOffset{1}, zero_bytes())
                                              .expect("the ring has a second entry");
                            requests.wait_for_each(kTest);
                            if (!::crucible::test::end_process_at({.call = FilteredSyscall::io_uring_enter, .mask = 0}))
                                ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses the filter\n");
                            auto [end, bytes] = requests.wait(kTest, std::move(second));
                            return is_short_end(end, kBytes - 1) && holds_pattern(bytes, 5, 1, kBytes - 1);
                        });
                        auto [end, bytes] = requests.wait(kTest, std::move(first));
                        return is_second && is_whole_end(end, kBytes) && holds_pattern(bytes, 5, 0, kBytes);
                    });
                });
            if (!is_whole) ::fixy::fatal("the two ends of one call are wrong");
            static_cast<void>(std::move(ring).consume());
        }));
}

// The scope of the ring ends while its request is open, and the thread that waits gets the end.
void end_with_open_requests(fs::TemporaryDirectory const& scratch, ::fixy::Linear<RingWith<8>> ring,
                            bool starts_it) noexcept {
    ReadWriteFile const file = pattern_file(scratch, "open-end", 9);
    bool const is_whole = c::mint_completion<ParkAtOnce, io::TransferEnd>(
        [&file, starts_it, own_ring = std::move(ring)](auto& /*cell*/, auto source) mutable noexcept {
            RawThread outside{};
            bool has_the_bytes = false;
            auto [_, ring_back] = c::mint_ring_requests(
                kTest, std::move(own_ring),
                [&file, &outside, &has_the_bytes, starts_it,
                 own_source = std::move(source)](auto& requests) mutable noexcept {
                    auto request = requests.read(std::move(own_source), file.ref(), fs::FileOffset{0}, zero_bytes())
                                       .expect("the ring has a free entry");
                    if (starts_it) requests.start_queued(kTest);
                    outside.start([&has_the_bytes, own = std::move(request).leave()]() mutable noexcept {
                        auto [end, bytes] = std::move(own).wait(WorkerCtx{eff::testing::bg()});
                        has_the_bytes = is_whole_end(end, kBytes) && holds_pattern(bytes, 9, 0, kBytes);
                    });
                });

            // The ring has no end of the first scope left.
            auto [part, ring_last] =
                c::mint_ring_requests(kTest, std::move(ring_back), [&file](auto& requests) noexcept {
                    auto [one, buffer] = read_now(requests, file, fs::FileOffset{kBytes - 7}, zero_bytes());
                    return is_short_end(one, 7) && holds_pattern(buffer, 9, kBytes - 7, 7);
                });
            static_cast<void>(std::move(ring_last).consume());
            outside.join();
            return part && has_the_bytes;
        });
    CRUCIBLE_TEST_ASSERT(kTest, is_whole);
}

void waiter_on_a_thread(fs::TemporaryDirectory const& scratch, ::fixy::Linear<RingWith<8>> ring) noexcept {
    ReadWriteFile const file = pattern_file(scratch, "far-waiter", 11);
    WorkerCtx const worker{eff::testing::bg()};
    // Each turn starts a thread, so the runs take the wait before the end and the wait after it.
    constexpr std::uint32_t kThreads = 200;
    auto [_, ring_back] = c::mint_ring_requests(kTest, std::move(ring), [&file, &worker](auto& requests) noexcept {
        for (std::uint32_t turn = 0; turn < kThreads; ++turn) {
            static_cast<void>(
                c::mint_completion<ParkAtOnce, io::TransferEnd>([&](auto& /*cell*/, auto source) noexcept {
                    auto completion = requests.read(std::move(source), file.ref(), fs::FileOffset{0}, zero_bytes())
                                          .expect("the ring has a free entry")
                                          .leave();
                    run_two_sides(
                        worker,
                        [own = std::move(completion)](auto const& own_ctx) mutable noexcept {
                            auto [end, bytes] = std::move(own).wait(own_ctx);
                            CRUCIBLE_FATAL_INVARIANT(is_whole_end(end, kBytes) && holds_pattern(bytes, 11, 0, kBytes));
                        },
                        [&requests]() noexcept { requests.wait_for_each(kTest); });
                }));
        }
    });
    static_cast<void>(std::move(ring_back).consume());
}

void file_closes_early(fs::TemporaryDirectory const& scratch, ::fixy::Linear<RingWith<8>> ring) noexcept {
    ReadWriteFile const other = pattern_file(scratch, "other", 13);
    auto [has_no_byte, ring_back] = c::mint_ring_requests(kTest, std::move(ring), [&scratch](auto& requests) noexcept {
        return c::mint_completion<ParkAtOnce, io::TransferEnd>([&](auto& /*cell*/, auto source) noexcept {
            int closed_number = -1;
            auto const queue_from_a_file_that_closes = [&](auto own_source) noexcept {
                ReadWriteFile const file = open_file(scratch, "closes");
                closed_number = file.ref().abi_descriptor();
                return requests.read(std::move(own_source), file.ref(), fs::FileOffset{0}, zero_bytes())
                    .expect("the ring has a free entry");
            };
            auto request = queue_from_a_file_that_closes(std::move(source));
            ReadWriteFile const later = open_file(scratch, "other");
            CRUCIBLE_TEST_ASSERT(kTest, later.ref().abi_descriptor() == closed_number);
            auto [end, bytes] = requests.wait(kTest, std::move(request));
            return error_of(end) == Errno::ebadf && holds_pattern(bytes, 0, 0, 0);
        });
    });
    CRUCIBLE_TEST_ASSERT(kTest, has_no_byte);
    static_cast<void>(std::move(ring_back).consume());
}

void refuse_the_start(fs::TemporaryDirectory const& scratch, ::fixy::Linear<RingWith<1>> ring) noexcept {
    ReadWriteFile const file = pattern_file(scratch, "full-ring", 17);
    auto [is_whole, ring_back] = c::mint_ring_requests(kTest, std::move(ring), [&file](auto& requests) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest,
                             is_refused(requests, file, fs::FileOffset{-1}, c::StartRefusal::offset_is_negative));
        bool const is_full = c::mint_completion<ParkAtOnce, io::TransferEnd>([&](auto& /*cell*/, auto source) noexcept {
            auto request = requests.read(std::move(source), file.ref(), fs::FileOffset{0}, zero_bytes())
                               .expect("the ring has its one entry");
            bool const refuses_a_second =
                is_refused(requests, file, fs::FileOffset{0}, c::StartRefusal::each_entry_has_a_request);
            auto [end, bytes] = requests.wait(kTest, std::move(request));
            return refuses_a_second && is_whole_end(end, kBytes) && holds_pattern(bytes, 17, 0, kBytes);
        });
        // The entry is free again.
        auto [again, buffer] = read_now(requests, file, fs::FileOffset{0}, zero_bytes());
        return is_full && is_whole_end(again, kBytes) && holds_pattern(buffer, 17, 0, kBytes);
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_whole);
    static_cast<void>(std::move(ring_back).consume());
}

}  // namespace

int main() {
    if (!has_rings()) return 0;
    fs::TemporaryDirectory const scratch =
        ::crucible::test::make_scratch_directory(kTest).expect("the test makes a scratch directory");
    auto const ring = [] noexcept { return make_ring<8>().expect("the kernel gave a ring before"); };
    write_then_read(scratch, ring());
    ends_of_one_call(scratch);
    end_with_open_requests(scratch, ring(), false);
    end_with_open_requests(scratch, ring(), true);
    waiter_on_a_thread(scratch, ring());
    file_closes_early(scratch, ring());
    refuse_the_start(scratch, make_ring<1>().expect("the kernel gives a ring of one entry"));
    fill_each_entry(scratch, ring());
    return 0;
}
