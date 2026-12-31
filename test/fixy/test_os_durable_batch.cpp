// Tests of the batch of durable files (fixy/os/DurableBatch.h).
//
//   write_each_size         Files of 0, 1, 4096 and more bytes get their bytes, their names and their entries.
//                           No file has a name before name_at.
//   fill_the_ring           A batch has a file for each entry of its ring, and the ring takes the next batch.
//   keep_an_entry           The keep commit finds an entry at one name.  That file ends with no entry, and each
//                           other file gets its own.
//   cut_a_write             The kernel writes the first 8,192 bytes of one file and gives their count and no
//                           error.  The batch writes the file again and gets the error, so this file is not
//                           Synced.  Each shorter file is.
//   finish_a_cut_write      The same short count, and the plain write after it finds the limit gone.  The file is
//                           whole: the batch does not write the rest at a wrong place.
//   refuse_a_write          The kernel refuses each write.  Each file ends with this error, and the batch writes
//                           no file again.
//   refuse_the_call         The kernel refuses the call that submits.  The plain calls write each file.
//   split_each_call         A signal interrupts each first call, and each second one submits one request of many.
//   fail_one_file_sync      The sync of the first file fails.  Only that file ends with a fault.
//   fail_one_directory_sync The sync of one of two directories fails.  Each file of it ends with the fault, and no
//                           file of the other one does.  A later sync of the first one fails too, and a file that
//                           writes its entry again passes there.
//   write_in_a_child        A child after a fork writes a batch with the ring of its parent.  Its plain calls write
//                           the files, and the ring still works in the parent.
//
// Each case needs a kernel that permits io_uring.  With no such kernel the test states that they did not run.

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/DurableBatch.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Io.h>
#include <fixy/os/Process.h>

#include <foundation/core/Array.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../filtered_call.h"
#include "copy_fork.h"
#include "durable_writes.h"
#include "process_limits.h"
#include "ring_rig.h"

namespace {

namespace fs = ::fixy::fs;
namespace state = ::fixy::fs::durable_state;
using ::crucible::test::CallArgument;
using ::crucible::test::CopyFork;
using ::crucible::test::FilteredSyscall;
using durable_writes::entry_count;
using durable_writes::Keep;
using durable_writes::kCtx;
using durable_writes::make_owner;
using durable_writes::open_proc;
using durable_writes::Rename;
using ::foundation::os::Errno;

constexpr std::uint32_t kMost = 8;
using Ring = ring_rig::RingWith<kMost>;
using Bytes = ::fixy::HeapArray<std::byte>;
using Sizes = ::fixy::FixedList<std::size_t, kMost>;
using Name = ::foundation::os::PathText<16>;

// How a file of a batch ended: its fault, or the errno zero for a commit with no fault.  has_entry tells that
// the commit put the file at its name.  With no fault and no entry, the commit kept the entry of another file.
struct Ended final {
    fs::DurableFault fault{.step = fs::DurableStep::open, .error = Errno{}};
    bool has_entry = false;
};
using AllEnded = ::fixy::FixedList<Ended, kMost>;

[[nodiscard]] constexpr bool is_entry(::fixy::Unit) noexcept { return true; }
[[nodiscard]] constexpr bool is_entry(fs::ReplaceOutcome placed) noexcept {
    return placed == fs::ReplaceOutcome::written;
}

[[nodiscard]] ::fixy::Linear<Ring> make_ring() noexcept {
    return ring_rig::make_ring<kMost>().expect("the kernel gave a ring before");
}

// The byte of a file at an offset.
[[nodiscard]] constexpr std::byte byte_at(std::size_t file, std::size_t offset) noexcept {
    return static_cast<std::byte>((file * 41 + offset * 31 + offset / 256) & 0xFFU);
}

[[nodiscard]] Name name_of(std::size_t file) noexcept {
    return ::foundation::os::join_path<Name::capacity>(::fixy::TextLiteral{"file-"},
                                                       ::fixy::HexText<1>{std::uint64_t{file}});
}

// True when the file has its name and holds its bytes and no other.
[[nodiscard]] bool is_whole(fs::TemporaryDirectory const& owner, std::size_t file, std::size_t size) {
    Name const name = name_of(file);
    return fs::mint_file_at<fs::read_only>(kCtx, owner.ref(), name.c_text())
        .match(
            [file, size](::fixy::Linear<durable_writes::ReadFile> opened) noexcept {
                durable_writes::ReadFile const reader = std::move(opened).consume();
                // One byte more than the file, so a longer file shows.
                auto const [count, held] = ::fixy::with_mut(
                    ::fixy::mint_heap_array(kCtx.cap().alloc,
                                            ::fixy::HeapCount<std::byte>::expect_fits(size + 1, "a file of a case"),
                                            std::byte{0}),
                    [&reader](auto run) noexcept {
                        return fs::read_full(kCtx, reader.ref(), std::move(run)).value_or(0);
                    });
                std::size_t right = 0;
                for (std::byte const byte : held.view().window(0, size).expect("the buffer is longer"))
                    right += byte == byte_at(file, right) ? 1U : 0U;
                return count == size && right == size;
            },
            [](Errno) noexcept { return false; });
}

// True when each file of the batch is whole and ended with no fault.
[[nodiscard]] bool is_each_whole(fs::TemporaryDirectory const& owner, Sizes const& sizes, AllEnded const& ended) {
    std::size_t whole = 0;
    for (Ended const& file : ended) {
        bool const is_right = file.has_entry && file.fault.error == Errno{}
                           && is_whole(owner, whole, *sizes.get(whole).expect("each file has a size"));
        whole += is_right ? 1U : 0U;
    }
    return whole == sizes.size() && ended.size() == sizes.size();
}

// Runs the three steps of a batch of files with these sizes: the bytes, the names and the entries.  Each file
// with an odd number goes into the directory other.
template <class Commit>
[[nodiscard]] ::fixy::Record<AllEnded, ::fixy::Linear<Ring>>
write_batch_in_two(fs::TemporaryDirectory const& owner, fs::TemporaryDirectory const& other, Sizes const& sizes,
                   ::fixy::Linear<Ring> ring) {
    fs::ProcRoot const proc = open_proc();
    ::fixy::FixedList<Bytes, kMost> bytes{};
    fs::OpenFiles<Commit, kMost> files{};
    for (std::size_t const size : sizes) {
        std::size_t const file = bytes.size();
        static_cast<void>(
            files
                .append(fs::mint_durable_file_at<Commit>(kCtx, proc.ref(), file % 2 == 0 ? owner.ref() : other.ref())
                            .expect("the test opens a durable file"))
                .expect("a batch has at most kMost files"));
        static_cast<void>(bytes
                              .append(::fixy::mint_heap_array_with<std::byte>(
                                  kCtx.cap().alloc, ::fixy::HeapCount<std::byte>::expect_fits(size, "a file of a case"),
                                  [file](std::size_t offset) noexcept { return byte_at(file, offset); }))
                              .expect("a batch has at most kMost files"));
    }
    std::size_t const entries_before = entry_count(owner);
    auto [written, ring_back] =
        fs::write_each_synced(kCtx, std::move(ring), std::move(files), [&bytes](std::size_t file) noexcept {
            return ::fixy::View<std::byte const>{bytes.get(file).expect("each file has its bytes")->view()};
        });
    CRUCIBLE_TEST_ASSERT(kCtx, written.size() == sizes.size() && entry_count(owner) == entries_before);

    ::fixy::FixedList<Name, kMost> names{};
    for (std::size_t file = 0; file < sizes.size(); ++file)
        static_cast<void>(names.append(name_of(file)).expect("a batch has at most kMost files"));
    auto named = fs::name_each_at(kCtx, proc.ref(), std::move(written), [&names](std::size_t file) noexcept {
        return names.get(file).expect("each file has its name")->c_text();
    });
    auto [ends, ring_last] = fs::sync_each_entry(kCtx, std::move(ring_back), std::move(named));
    AllEnded ended{};
    for (auto const& end : ends) {
        static_cast<void>(
            ended
                .append(end.match([](auto const& placed) noexcept { return Ended{.has_entry = is_entry(placed)}; },
                                  [](fs::DurableFault fault) noexcept { return Ended{.fault = fault}; }))
                .expect("the list holds each file"));
    }
    return {std::move(ended), std::move(ring_last)};
}

template <class Commit>
[[nodiscard]] ::fixy::Record<AllEnded, ::fixy::Linear<Ring>>
write_batch(fs::TemporaryDirectory const& owner, Sizes const& sizes, ::fixy::Linear<Ring> ring) {
    return write_batch_in_two<Commit>(owner, owner, sizes, std::move(ring));
}

[[nodiscard]] Sizes sizes_of(std::size_t count, std::size_t size) noexcept {
    Sizes sizes{};
    for (std::size_t file = 0; file < count; ++file)
        static_cast<void>(sizes.append(size + file).expect("a batch has at most kMost files"));
    return sizes;
}

void write_each_size() {
    fs::TemporaryDirectory const owner = make_owner();
    Sizes sizes{};
    for (std::size_t const size : ::fixy::FixedArray<std::size_t, 6>{0u, 1u, 4096u, 95837u, 4095u, 1048577u})
        static_cast<void>(sizes.append(size).expect("a batch has at most kMost files"));
    auto [ended, ring] = write_batch<Rename>(owner, sizes, make_ring());
    CRUCIBLE_TEST_ASSERT(kCtx, is_each_whole(owner, sizes, ended) && entry_count(owner) == sizes.size());
    static_cast<void>(std::move(ring).consume());
}

void fill_the_ring() {
    fs::TemporaryDirectory const first = make_owner();
    fs::TemporaryDirectory const second = make_owner();
    Sizes const sizes = sizes_of(kMost, 5000);
    auto [one, ring] = write_batch<Keep>(first, sizes, make_ring());
    CRUCIBLE_TEST_ASSERT(kCtx, is_each_whole(first, sizes, one));
    auto [two, ring_back] = write_batch<Keep>(second, sizes, std::move(ring));
    CRUCIBLE_TEST_ASSERT(kCtx, is_each_whole(second, sizes, two));
    // An empty batch makes no call that waits.
    auto [none, ring_last] = write_batch<Keep>(second, Sizes{}, std::move(ring_back));
    CRUCIBLE_TEST_ASSERT(kCtx, none.size() == 0 && entry_count(second) == kMost);
    static_cast<void>(std::move(ring_last).consume());
}

void keep_an_entry() {
    fs::TemporaryDirectory const owner = make_owner();
    Name const taken = name_of(1);
    auto const older = durable_writes::contents_of(durable_writes::kOldText);
    CRUCIBLE_TEST_ASSERT(kCtx, durable_writes::write_whole<Rename>(owner, taken.c_text(), older.view()).is_ok());
    auto [ended, ring] = write_batch<Keep>(owner, sizes_of(3, 700), make_ring());
    ::fixy::FixedList<bool, kMost> has_entries{};
    for (Ended const& file : ended) {
        CRUCIBLE_TEST_ASSERT(kCtx, file.fault.error == Errno{});
        static_cast<void>(has_entries.append(file.has_entry).expect("three files"));
    }
    CRUCIBLE_TEST_ASSERT(kCtx, *has_entries.get(0).expect("a file") && !*has_entries.get(1).expect("a file")
                                   && *has_entries.get(2).expect("a file"));
    CRUCIBLE_TEST_ASSERT(kCtx, is_whole(owner, 0, 700) && !is_whole(owner, 1, 701) && is_whole(owner, 2, 702));
    static_cast<void>(std::move(ring).consume());
}

// Runs the body in a child, whose limits and filters end with it.
template <class Body>
void run_in_a_child(Body const& body) {
    CRUCIBLE_TEST_ASSERT(kCtx, ring_rig::ends_well_in_a_child(body));
}

[[nodiscard]] bool report_filter(bool has_filter) noexcept {
    if (!has_filter) ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses the filter\n");
    return has_filter;
}

void cut_a_write() {
    run_in_a_child([] noexcept {
        fs::TemporaryDirectory const owner = make_owner();
        constexpr std::size_t kLimit = 8192;
        CRUCIBLE_FATAL_INVARIANT(::crucible::test::limit_file_size(kLimit));
        Sizes sizes{};
        for (std::size_t const size : ::fixy::FixedArray<std::size_t, 3>{100u, 12288u, kLimit})
            static_cast<void>(sizes.append(size).expect("three files"));
        auto [ended, ring] = write_batch<Rename>(owner, sizes, make_ring());
        Ended const& cut = *ended.get(1).expect("the second file");
        CRUCIBLE_TEST_ASSERT(kCtx, cut.fault.step == fs::DurableStep::write && cut.fault.error == Errno::efbig);
        CRUCIBLE_TEST_ASSERT(kCtx, !cut.has_entry && entry_count(owner) == 2);
        CRUCIBLE_TEST_ASSERT(kCtx, is_whole(owner, 0, 100) && is_whole(owner, 2, kLimit));
        static_cast<void>(std::move(ring).consume());
    });
}

void finish_a_cut_write() {
    namespace process = ::fixy::process;
    constexpr std::size_t kLimit = 8192;
    constexpr std::size_t kCutBytes = 12289;
    auto started = process::spawn_traced_child(kCtx, process::TracedMemory::sealed, []() noexcept {
        fs::TemporaryDirectory const owner = make_owner();
        CRUCIBLE_FATAL_INVARIANT(::crucible::test::limit_file_size(kLimit));
        Sizes sizes{};
        for (std::size_t const size : ::fixy::FixedArray<std::size_t, 3>{100u, kCutBytes, kLimit})
            static_cast<void>(sizes.append(size).expect("three files"));
        auto [ended, ring] = write_batch<Rename>(owner, sizes, make_ring());
        CRUCIBLE_TEST_ASSERT(kCtx, is_each_whole(owner, sizes, ended));
        static_cast<void>(std::move(ring).consume());
    });
    if (started.is_err()) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses the trace of a child\n");
        return;
    }
    // The ring writes with no call that the tracer sees.  So the first call with the count of the bytes is the
    // plain write after the short count.
    bool is_lifted = false;
    auto const traced =
        process::trace_within(std::move(started).expect("the child started"), process::WaitLimit{120000},
                              [&is_lifted](process::SyscallStop const& stop) noexcept {
                                  stop.match(
                                      [&is_lifted, &stop](process::SyscallEntry const& entry) noexcept {
                                          if (is_lifted || entry.argument(process::SyscallArgument::third) != kCutBytes)
                                              return;
                                          is_lifted =
                                              ::crucible::test::lift_file_size_limit(std::to_underlying(stop.child()));
                                      },
                                      [](process::SyscallExit const&) noexcept {});
                              });
    CRUCIBLE_TEST_ASSERT(kCtx, is_lifted);
    CRUCIBLE_TEST_ASSERT(kCtx,
                         traced.is_ok_and([](process::ChildReport const& report) { return report.is_exit_with(0); }));
}

void refuse_a_write() {
    run_in_a_child([] noexcept {
        fs::TemporaryDirectory const owner = make_owner();
        auto ring = make_ring();
        CRUCIBLE_FATAL_INVARIANT(::crucible::test::limit_file_size(0));
        // A write that follows the error would end the child here.
        if (!report_filter(::crucible::test::end_process_at({.call = FilteredSyscall::write, .mask = 0}))) {
            static_cast<void>(std::move(ring).consume());
            return;
        }
        auto [ended, ring_back] = write_batch<Rename>(owner, sizes_of(3, 5000), std::move(ring));
        for (Ended const& file : ended) {
            CRUCIBLE_TEST_ASSERT(kCtx, file.fault.step == fs::DurableStep::write && file.fault.error == Errno::efbig
                                           && !file.has_entry);
        }
        CRUCIBLE_TEST_ASSERT(kCtx, ended.size() == 3 && entry_count(owner) == 0);
        static_cast<void>(std::move(ring_back).consume());
    });
}

void refuse_the_call(Errno error) {
    run_in_a_child([error] noexcept {
        fs::TemporaryDirectory const owner = make_owner();
        auto ring = make_ring();
        if (!report_filter(::crucible::test::filter_call(
                {.call = FilteredSyscall::io_uring_enter, .mask = 0, .error = ::fixy::some(error)}))) {
            static_cast<void>(std::move(ring).consume());
            return;
        }
        Sizes const sizes = sizes_of(5, 6000);
        auto [ended, ring_back] = write_batch<Keep>(owner, sizes, std::move(ring));
        CRUCIBLE_TEST_ASSERT(kCtx, is_each_whole(owner, sizes, ended));
        static_cast<void>(std::move(ring_back).consume());
    });
}

void split_each_call() {
    run_in_a_child([] noexcept {
        fs::TemporaryDirectory const owner = make_owner();
        auto ring = make_ring();
        if (!report_filter(::crucible::test::split_ring_calls())) {
            static_cast<void>(std::move(ring).consume());
            return;
        }
        Sizes const sizes = sizes_of(kMost, 9000);
        auto [ended, ring_back] = write_batch<Keep>(owner, sizes, std::move(ring));
        CRUCIBLE_TEST_ASSERT(kCtx, is_each_whole(owner, sizes, ended));
        // Each of the two doors submits each request in a call of its own, and a signal comes before each.  The
        // files have one directory, so the second door has one request.
        CRUCIBLE_TEST_ASSERT(kCtx, ::crucible::test::count_split_calls() >= 2 * (kMost + 1));
        static_cast<void>(std::move(ring_back).consume());
    });
}

void fail_one_file_sync() {
    fs::TemporaryDirectory const owner = make_owner();
    fs::SyncFaultScope const fault = fs::SyncFaultScope::arm(kCtx, fs::SyncCall::file);
    auto [ended, ring] = write_batch<Rename>(owner, sizes_of(3, 300), make_ring());
    std::size_t file = 0;
    for (Ended const& end : ended) {
        bool const is_failed = end.fault.error == Errno::eio && end.fault.step == fs::DurableStep::sync;
        CRUCIBLE_TEST_ASSERT(kCtx,
                             file == 0 ? is_failed : end.fault.error == Errno{} && is_whole(owner, file, 300 + file));
        ++file;
    }
    // A failed sync of the bytes gives no name.
    CRUCIBLE_TEST_ASSERT(kCtx, file == 3 && entry_count(owner) == 2);
    static_cast<void>(std::move(ring).consume());
}

[[nodiscard]] bool syncs(fs::TemporaryDirectory const& owner) {
    return fs::sync<fs::sync_op::FsyncParentDir>(kCtx, owner.ref()).is_ok();
}

void fail_one_directory_sync() {
    fs::TemporaryDirectory const lost = make_owner();
    fs::TemporaryDirectory const sound = make_owner();
    CRUCIBLE_TEST_ASSERT(kCtx, syncs(lost) && !fs::has_failed_sync(kCtx, lost.ref()));
    Sizes const sizes = sizes_of(5, 300);
    fs::SyncFaultScope const fault = fs::SyncFaultScope::arm(kCtx, fs::SyncCall::entry);
    auto [ended, ring] = write_batch_in_two<Rename>(lost, sound, sizes, make_ring());
    std::size_t file = 0;
    for (Ended const& end : ended) {
        bool const is_failed = end.fault.error == Errno::eio && end.fault.step == fs::DurableStep::directory_sync;
        CRUCIBLE_TEST_ASSERT(kCtx, file % 2 == 0 ? is_failed : end.fault.error == Errno{} && end.has_entry);
        ++file;
    }
    // A failed sync of the directory comes after the name, so each entry is there.
    CRUCIBLE_TEST_ASSERT(kCtx, file == 5 && entry_count(lost) == 3 && entry_count(sound) == 2);
    // No later sync proves the entries that the failed one can have lost.
    CRUCIBLE_TEST_ASSERT(kCtx, !syncs(lost) && !syncs(lost) && fs::has_failed_sync(kCtx, lost.ref()));
    CRUCIBLE_TEST_ASSERT(kCtx, syncs(sound) && !fs::has_failed_sync(kCtx, sound.ref()));
    // A file that writes its entry again puts it on the disk.
    auto [written, ring_back] = write_batch<Rename>(lost, sizes, std::move(ring));
    CRUCIBLE_TEST_ASSERT(kCtx, is_each_whole(lost, sizes, written) && !syncs(lost));
    static_cast<void>(std::move(ring_back).consume());
}

void write_in_a_child() {
    fs::TemporaryDirectory const owner = make_owner();
    fs::TemporaryDirectory const other = make_owner();
    Sizes const sizes = sizes_of(4, 2000);
    auto ring = make_ring();
    CopyFork const forked = CopyFork::here();
    if (forked.is_child()) {
        auto [ended, ring_back] = write_batch<Keep>(owner, sizes, std::move(ring));
        CRUCIBLE_FATAL_INVARIANT(is_each_whole(owner, sizes, ended));
        static_cast<void>(std::move(ring_back).consume());
        return CopyFork::end_child<void>();
    }
    CRUCIBLE_TEST_ASSERT(kCtx, forked.has_child_ended_well() && entry_count(owner) == sizes.size());
    auto [ended, ring_back] = write_batch<Keep>(other, sizes, std::move(ring));
    CRUCIBLE_TEST_ASSERT(kCtx, is_each_whole(other, sizes, ended));
    static_cast<void>(std::move(ring_back).consume());
}

}  // namespace

int main() {
    if (!ring_rig::has_rings()) return 0;
    write_each_size();
    fill_the_ring();
    keep_an_entry();
    cut_a_write();
    finish_a_cut_write();
    refuse_a_write();
    refuse_the_call(Errno::eagain);
    refuse_the_call(Errno::eperm);
    split_each_call();
    fail_one_file_sync();
    fail_one_directory_sync();
    write_in_a_child();
    return 0;
}
