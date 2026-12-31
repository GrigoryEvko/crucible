#pragma once

// The commit of many durable files (fixy/os/Fs.h), whose slow steps go to the kernel for all files at once:
//
//   auto [ends, ring_back] = commit_each_at(ctx, proc, std::move(ring), std::move(files), bytes_of, name_of);
//
//   files          a FixedList of DurableFile<Open, Commit>, each with no byte yet
//   bytes_of(i)    the View of the bytes of the file i
//   name_of(i)     the CText of its name under the directory of its mint
//   ends           for each file the result of a commit_at of it alone, in the order of the files
//
// A writer of one file sleeps for the disk two times: for its bytes and for its entry.  A writer that takes
// many files one after the other sleeps two times for each of them.  Here the requests of all files sleep at
// the same time, so the disk takes them together.
//
// Steps
//   commit_each_at runs three doors, which a caller can also call alone:
//     write_each_synced    the bytes of each file, in one wait for all
//     name_each_at         the name of each file, one after the other, with no wait for the disk
//     sync_each_entry      the directory of each file, in one wait for all
//   Each door gives one result for each file, and a file that a step ended keeps its fault in the later
//   steps.  Each result is the next state of its file, so the order holds by type, as for one file: only a
//   Synced file gets a name, and only a Named file gives a durable entry.
//
// One request for the bytes and their sync
//   The write has the flag RWF_DSYNC: it ends after its own bytes are on the disk.  A new file has no other
//   bytes, so this is the sync of its data.  The batch links no write with an fdatasync (IOSQE_IO_LINK).  The
//   kernel can take only a part of a submission, and that part can end between the two halves of a pair.
//   The sync then goes in a later call with no order to its write, and its success would prove nothing.  One
//   request has one end and no such state.
//
// Count of the bytes
//   Only a count of all bytes gives a Synced file at once.  A shorter count comes for example from a full
//   disk, and the kernel gives no error with it.  It can hide one: the kernel tries the rest again in the
//   same request, and an error of that try gives the count of the first part.  So the plain write then puts
//   the whole file there again from its first byte, and the plain sync covers each page of it.
//   An error of the request ends its file with the step write, because the kernel does not tell if the
//   write or its sync failed.  No step runs again on such a file: Linux marks the pages of a failed
//   writeback clean, so a second sync would report a success that is none.
//
// One sync for each directory
//   The files of one directory share one request and its error.  With a request for each file, the kernel
//   tells the error of a failed writeback to one of them, and the other ones pass, although their entries
//   were in the same writeback.  A failed sync goes into the set of the process too (the failed sync of a
//   directory of fixy/os/Fs.h).
//
// Files that the kernel does not take
//   The kernel can refuse the call that submits, for example with eagain when it has no memory.  It can also
//   take a request and cancel it before it runs, when the user has no thread left for a worker.  Each file
//   of such a request goes through the plain calls, one after the other.  So does each file in a
//   child after a fork, which must not touch the queues of its parent (fixy/os/Io.h), and a file with no
//   byte.  A caller sees no difference but the time.
//
// Wait
//   Each door returns after each of its requests ended, also after an error of one of them.  So no request
//   uses the bytes or a file after the call, and the batch needs no completion.
//
// Complexity: linear in the files.  Two calls of the kernel wait, when no signal comes.

#include <fixy/os/Fs.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/Handle.h>
#include <fixy/os/Io.h>

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/algebra/Graded.h>
#include <foundation/core/Array.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Record.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::fs {

// A context that can write and sync files.  The call of the ring lifts Nondet too, because its ends come in
// the order of the schedule.  The batch gives each end at the place of its file, after all of them, so no
// caller sees that order, and the context needs no Nondet (of_ordered_ends of fixy/os/GrantKey.h).
template <class Ctx>
concept CtxFitsDurableBatch =
    CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::write, ::fixy::atom::syscall::SyscallId::fdatasync,
                    ::fixy::atom::syscall::SyscallId::fsync, ::fixy::atom::syscall::SyscallId::fstat>;

// A ring that takes a batch of at most Most files: its thread collects the ends, and each file has an entry.
template <::fixy::io::RingShape Shape, std::size_t Most>
concept RingHoldsBatch = ::fixy::io::CollectsOnItsThread<Shape> && (Most > 0) && (Most <= Shape.sq_entries);

// The bytes of the file at a place of the batch.  They stay in their place until the door returns.
template <class BytesOf>
concept BytesOfEachFile =
    std::is_nothrow_invocable_r_v<::foundation::core::View<std::byte const>, BytesOf const&, std::size_t>;

// The name of the file at a place of the batch.
template <class NameOf>
concept NameOfEachFile = std::is_nothrow_invocable_r_v<::foundation::core::CText, NameOf const&, std::size_t>;

// The files of a batch after each step: the file in its next state, or the fault that ended it.  A file with
// no value in NamedFiles met an entry that the commit RenameAt2NoReplace kept.
template <ReplaceCommit Commit, std::size_t Most>
using OpenFiles = ::foundation::core::FixedList<DurableFile<durable_state::Open, Commit>, Most>;
template <ReplaceCommit Commit, std::size_t Most>
using SyncedFiles =
    ::foundation::core::FixedList<::foundation::core::Result<DurableFile<durable_state::Synced, Commit>, DurableFault>,
                                  Most>;
template <ReplaceCommit Commit, std::size_t Most>
using NamedFiles = ::foundation::core::FixedList<
    ::foundation::core::Result<::foundation::core::Option<DurableFile<durable_state::Named, Commit>>, DurableFault>,
    Most>;
template <ReplaceCommit Commit, std::size_t Most>
using CommittedFiles =
    ::foundation::core::FixedList<::foundation::core::Result<DurableCommitted<Commit>, DurableFault>, Most>;

namespace detail {

// The one batch of a call.  No object of it exists.  Its class makes the keys of the queues of a ring and of
// the steps of a durable file, and it counts the requests that the kernel has.  Its doors admit a context for
// each call that a request of the batch stands for.
class DurableBatch final : ::foundation::NoObject<DurableBatch> {
    using Door = ::fixy::io::RingQueueDoor;
    using Key = ::foundation::algebra::grade_key<DurableBatch>;
    using Count = ::fixy::io::RingEntryCount;
    using Errno = ::foundation::os::Errno;
    using Transfer = ::fixy::io::detail::RingTransfer;
    using Bytes = ::foundation::core::View<std::byte const>;

    template <::fixy::io::RingShape Shape>
    using Place = ::foundation::core::Index<Shape.sq_entries>;

    // The requests of one door: a stamp for each file that has one, and the end of each request.
    template <::fixy::io::RingShape Shape>
    class Requests final {
    public:
        // Asks for a request on the file of the stamp, at the place of the file.
        void want(std::size_t place, DescriptorStamp stamp) noexcept {
            files_.set(place_of_<Shape>(place), stamp);
            wanted_.set(place_of_<Shape>(place));
        }

        // The lowest place whose request is wanted, which is then no more wanted, or none.
        [[nodiscard]] ::foundation::core::Option<Place<Shape>> take_wanted() noexcept { return wanted_.take_lowest(); }

        // The stamps of the files, each at the place of its file.
        [[nodiscard]] ::foundation::core::View<DescriptorStamp const, Shape.sq_entries> stamps() const& noexcept {
            return files_.view();
        }

        // Puts the end of the request at its place.
        void put_end(std::size_t place, RequestEnd end) noexcept { ends_.set(place_of_<Shape>(place), std::move(end)); }

        // The end of the request at a place, or none for a place with no request.
        [[nodiscard]] RequestEnd end_at(std::size_t place) const noexcept { return ends_.at(place_of_<Shape>(place)); }

    private:
        ::foundation::core::FixedArray<DescriptorStamp, Shape.sq_entries> files_{};
        ::foundation::core::BitSet<Shape.sq_entries> wanted_{};
        ::foundation::core::FixedArray<RequestEnd, Shape.sq_entries> ends_{};
    };

    // The syncs of the directories of a batch.  The files of one directory share one sync and its error,
    // because the kernel tells the error of a failed writeback to one sync alone.
    template <::fixy::io::RingShape Shape>
    class SharedSyncs final {
    public:
        // Puts the file at a place into its directory, and gives the place of the first file there.  A file
        // whose directory gives no identity is the first one of its own.  Complexity: linear in the places
        // before it.
        [[nodiscard]] std::size_t join(std::size_t place,
                                       ::foundation::core::Result<FileIdentity, Errno> directory) noexcept {
            Member member{.first = place};
            for (FileIdentity const& identity : std::move(directory).ok()) {
                for (std::size_t before = 0; before < place; ++before) {
                    Member const& other = members_.at(place_of_<Shape>(before));
                    if (other.is_known != 0 && other.directory == identity) {
                        member.first = before;
                        break;
                    }
                }
                member.directory = identity;
                member.is_known = 1;
            }
            members_.set(place_of_<Shape>(place), member);
            return member.first;
        }

        // The place of the first file in the directory of the file at a place.
        [[nodiscard]] std::size_t first_of(std::size_t place) const noexcept {
            return members_.at(place_of_<Shape>(place)).first;
        }

        // Keeps the errno of the one sync of the directory of its first file.
        void settle(std::size_t first, Errno error) noexcept {
            Member member = members_.at(place_of_<Shape>(first));
            member.error = error;
            members_.set(place_of_<Shape>(first), member);
        }

        [[nodiscard]] Errno error_of(std::size_t first) const noexcept {
            return members_.at(place_of_<Shape>(first)).error;
        }

    private:
        // Each byte of a member has a name, so a list of them needs no clear of its holes.
        struct Member final {
            FileIdentity directory{};
            std::uint64_t first = 0;
            // One when directory holds the identity of the directory.
            std::uint32_t is_known = 0;
            Errno error = kStepPassed;
            std::uint16_t pad_to_end = 0;
        };

        ::foundation::core::FixedArray<Member, Shape.sq_entries> members_{};
    };

    template <::fixy::io::RingShape Shape>
    [[nodiscard]] static Place<Shape> place_of_(std::size_t place) noexcept {
        return Place<Shape>::check(place).expect("a batch has at most one file for each entry of its ring");
    }

    // Gives each wanted request to the kernel, and waits for the end of each one.  A request that the kernel
    // did not take has no end.
    template <::fixy::io::RingShape Shape, class BytesOf>
    static void run_(::fixy::io::IoUringRing<Shape>& ring, Transfer transfer, BytesOf const& bytes_of,
                     Requests<Shape>& requests) noexcept {
        // The queues of the ring of a parent are the memory of the parent.
        if (!ring.is_of_this_process()) [[unlikely]]
            return;
        std::uint32_t queued = 0;
        for (::foundation::core::Option<Place<Shape>> next = requests.take_wanted(); next.is_some();
             next = requests.take_wanted()) {
            Place<Shape> const place = std::move(next).expect("the loop ends at no place");
            Door::queue(Key{}, ring, transfer, place, ::foundation::linear::call_lent(bytes_of, place.raw()),
                        FileOffset{0});
            ++queued;
        }
        std::uint32_t open = queued;
        while (open != 0) {
            ::foundation::core::Result<Count, Errno> const entered =
                Door::enter(Key{}, ::fixy::io::RingEnterKey::of_ordered_ends(Key{}), ring, requests.stamps(),
                            Count{queued}, Count{open});
            Errno const refusal = failure_of_(entered);
            if (refusal == kStepPassed) {
                queued -= ::foundation::core::Result<Count, Errno>{entered}.value_or(Count{0}).raw();
            } else if (refusal != Errno::eintr) {
                open -= queued;
                take_back_(ring, queued);
                queued = 0;
            }
            open -= take_ends_(ring, requests);
        }
    }

    // Takes the count requests that the kernel refused out of the queue.  A refusal with no such request is
    // one of the wait, and the process must end, because the kernel still uses the bytes.
    template <::fixy::io::RingShape Shape>
    CRUCIBLE_COLD static void take_back_(::fixy::io::IoUringRing<Shape>& ring, std::uint32_t count) noexcept {
        if (count == 0)
            ::foundation::core::fatal("the kernel refused the wait for a batch of files that it still writes");
        for (std::uint32_t left = count; left != 0; --left)
            static_cast<void>(Door::unqueue(Key{}, ring));
    }

    // Puts each end that the completion queue holds at its place, and gives their count.  The kernel cancels
    // a request when it can start no worker for it, as at the limit of the threads of the user.  Such a request
    // never ran, so it has no end, as one that the kernel did not take.
    template <::fixy::io::RingShape Shape>
    [[nodiscard]] static std::uint32_t take_ends_(::fixy::io::IoUringRing<Shape>& ring,
                                                  Requests<Shape>& requests) noexcept {
        for (std::uint32_t taken = 0;; ++taken) {
            ::foundation::core::Option<::fixy::io::detail::RingReport> report = Door::take_end(Key{}, ring);
            if (report.is_none()) return taken;
            ::fixy::io::detail::RingReport const ended = std::move(report).expect("the test for no report returned");
            if (failure_of_(ended.moved) != Errno::ecanceled)
                requests.put_end(ended.request, ::foundation::core::some(ended.moved));
        }
    }

public:
    // Gives each file of a list and its place to step, in order, and gives the results in the same order.  A
    // list of a linear element gives its elements away from its end, so the files go through a second list
    // in the reverse order first.  Complexity: linear, with two moves for each file.
    template <class File, std::size_t Most, class Step>
    [[nodiscard]] static ::foundation::core::FixedList<std::invoke_result_t<Step const&, std::size_t, File>, Most>
    step_each(::foundation::core::FixedList<File, Most>&& files, Step const& step) noexcept {
        ::foundation::core::FixedList<File, Most> reversed{};
        while (files.size() != 0) {
            static_cast<void>(reversed.append(files.take_last().expect("the list holds a file"))
                                  .expect("the two lists have one capacity"));
        }
        std::move(files).expect_empty("each file moved to the second list");
        ::foundation::core::FixedList<std::invoke_result_t<Step const&, std::size_t, File>, Most> stepped{};
        while (reversed.size() != 0) {
            static_cast<void>(stepped
                                  .append(::foundation::linear::call_lent(
                                      step, stepped.size(), reversed.take_last().expect("the list holds a file")))
                                  .expect("the two lists have one capacity"));
        }
        std::move(reversed).expect_empty("each file went to its step");
        return stepped;
    }

    // The body of write_each_synced.
    template <::fixy::io::RingShape Shape, ReplaceCommit Commit, std::size_t Most, class BytesOf, class Ctx>
    [[nodiscard]] static SyncedFiles<Commit, Most> write_each(Ctx const& ctx, ::fixy::io::IoUringRing<Shape>& ring,
                                                              OpenFiles<Commit, Most>&& files,
                                                              BytesOf const& bytes_of) noexcept {
        Requests<Shape> requests{};
        std::size_t next = 0;
        for (DurableFile<durable_state::Open, Commit> const& file : files) {
            std::size_t const place = next++;
            if (Bytes{::foundation::linear::call_lent(bytes_of, place)}.size() != 0)
                requests.want(place, DurableFileDoor::stamp_of_file_(Key{}, file));
        }
        run_(ring, Transfer::write_file_synced, bytes_of, requests);
        return step_each(std::move(files), [&ctx, &bytes_of,
                                            &requests](std::size_t place,
                                                       DurableFile<durable_state::Open, Commit> file) noexcept {
            return DurableFileDoor::settle_write_(
                Key{}, ctx, std::move(file), ::foundation::linear::call_lent(bytes_of, place), requests.end_at(place));
        });
    }

    // The body of sync_each_entry.
    template <::fixy::io::RingShape Shape, ReplaceCommit Commit, std::size_t Most, class Ctx>
    [[nodiscard]] static CommittedFiles<Commit, Most> sync_each(Ctx const& ctx, ::fixy::io::IoUringRing<Shape>& ring,
                                                                NamedFiles<Commit, Most>&& files) noexcept {
        using Named = DurableFile<durable_state::Named, Commit>;
        using MaybeNamed = ::foundation::core::Option<Named>;
        using Committed = ::foundation::core::Result<DurableCommitted<Commit>, DurableFault>;
        Requests<Shape> requests{};
        SharedSyncs<Shape> syncs{};
        std::size_t next = 0;
        for (::foundation::core::Result<MaybeNamed, DurableFault> const& file : files) {
            std::size_t const place = next++;
            file.match(
                [&ctx, &requests, &syncs, place](MaybeNamed const& maybe) noexcept {
                    maybe.match(
                        [&ctx, &requests, &syncs, place](Named const& named) noexcept {
                            if (syncs.join(place, DurableFileDoor::identity_of_directory_(Key{}, ctx, named)) == place)
                                requests.want(place, DurableFileDoor::stamp_of_directory_(Key{}, named));
                        },
                        []() noexcept {});
                },
                [](DurableFault const&) noexcept {});
        }
        run_(ring, Transfer::sync_directory, [](std::size_t) noexcept { return Bytes{}; }, requests);
        return step_each(
            std::move(files),
            [&ctx, &requests, &syncs](std::size_t place,
                                      ::foundation::core::Result<MaybeNamed, DurableFault> file) noexcept -> Committed {
                return std::move(file).and_then([&ctx, &requests, &syncs,
                                                 place](MaybeNamed maybe) noexcept -> Committed {
                    return DurableFileDoor::outcome_of_<Commit>(std::move(maybe), [&ctx, &requests, &syncs,
                                                                                   place](Named named) noexcept {
                        // The first file of a directory comes before the other ones of it.
                        if (syncs.first_of(place) == place) {
                            syncs.settle(place,
                                         DurableFileDoor::settle_directory_(Key{}, ctx, named, requests.end_at(place)));
                        }
                        return DurableFileDoor::settle_entry_(Key{}, std::move(named),
                                                              syncs.error_of(syncs.first_of(place)));
                    });
                });
            });
    }
};

}  // namespace detail

// Writes the bytes of each file of the batch and puts them on the disk (the steps).
template <::fixy::io::RingShape Shape, ReplaceCommit Commit, std::size_t Most, class BytesOf, eff::IsCtx Ctx>
    requires CtxFitsDurableBatch<Ctx> && RingHoldsBatch<Shape, Most> && BytesOfEachFile<BytesOf>
[[nodiscard]] ::foundation::core::Record<SyncedFiles<Commit, Most>, Linear<::fixy::io::IoUringRing<Shape>>>
write_each_synced(Ctx const& ctx, Linear<::fixy::io::IoUringRing<Shape>> ring,
                  ::foundation::core::FixedList<DurableFile<durable_state::Open, Commit>, Most> files,
                  BytesOf const& bytes_of) noexcept {
    ::fixy::io::IoUringRing<Shape> owned = std::move(ring).consume();
    SyncedFiles<Commit, Most> written = detail::DurableBatch::write_each(ctx, owned, std::move(files), bytes_of);
    return {std::move(written), mint_linear<::fixy::io::IoUringRing<Shape>>(std::move(owned))};
}

// Puts each Synced file of the batch at its name, with no sync of a directory (the steps).
template <ReplaceCommit Commit, std::size_t Most, class NameOf, eff::IsCtx Ctx>
    requires CtxFitsDurableCommit<Ctx, Commit> && NameOfEachFile<NameOf>
[[nodiscard]] NamedFiles<Commit, Most> name_each_at(
    Ctx const& ctx, ProcRootRef proc,
    ::foundation::core::FixedList<::foundation::core::Result<DurableFile<durable_state::Synced, Commit>, DurableFault>,
                                  Most>
        files,
    NameOf const& name_of) noexcept {
    return detail::DurableBatch::step_each(
        std::move(files),
        [&ctx, proc,
         &name_of](std::size_t place,
                   ::foundation::core::Result<DurableFile<durable_state::Synced, Commit>, DurableFault> file) noexcept {
            return std::move(file).and_then(
                [&ctx, proc, &name_of, place](DurableFile<durable_state::Synced, Commit> synced) noexcept {
                    return name_at(ctx, proc, std::move(synced), ::foundation::linear::call_lent(name_of, place));
                });
        });
}

// Puts the entry of each Named file of the batch on the disk, and ends the files (the steps).
template <::fixy::io::RingShape Shape, ReplaceCommit Commit, std::size_t Most, eff::IsCtx Ctx>
    requires CtxFitsDurableBatch<Ctx> && RingHoldsBatch<Shape, Most>
[[nodiscard]] ::foundation::core::Record<CommittedFiles<Commit, Most>, Linear<::fixy::io::IoUringRing<Shape>>>
sync_each_entry(
    Ctx const& ctx, Linear<::fixy::io::IoUringRing<Shape>> ring,
    ::foundation::core::FixedList<
        ::foundation::core::Result<::foundation::core::Option<DurableFile<durable_state::Named, Commit>>, DurableFault>,
        Most>
        files) noexcept {
    ::fixy::io::IoUringRing<Shape> owned = std::move(ring).consume();
    CommittedFiles<Commit, Most> ends = detail::DurableBatch::sync_each<Shape, Commit>(ctx, owned, std::move(files));
    return {std::move(ends), mint_linear<::fixy::io::IoUringRing<Shape>>(std::move(owned))};
}

// Commits each file of the batch with its bytes at its name (the steps).  Each file gets the result that
// write_full, sync and commit_at of it alone would give.
template <::fixy::io::RingShape Shape, ReplaceCommit Commit, std::size_t Most, class BytesOf, class NameOf,
          eff::IsCtx Ctx>
    requires CtxFitsDurableBatch<Ctx> && CtxFitsDurableCommit<Ctx, Commit> && RingHoldsBatch<Shape, Most>
          && BytesOfEachFile<BytesOf> && NameOfEachFile<NameOf>
[[nodiscard]] ::foundation::core::Record<CommittedFiles<Commit, Most>, Linear<::fixy::io::IoUringRing<Shape>>>
commit_each_at(Ctx const& ctx, ProcRootRef proc, Linear<::fixy::io::IoUringRing<Shape>> ring,
               ::foundation::core::FixedList<DurableFile<durable_state::Open, Commit>, Most> files,
               BytesOf const& bytes_of, NameOf const& name_of) noexcept {
    auto [written, ring_back] = write_each_synced(ctx, std::move(ring), std::move(files), bytes_of);
    return sync_each_entry(ctx, std::move(ring_back), name_each_at(ctx, proc, std::move(written), name_of));
}

}  // namespace fixy::fs
