#pragma once

// The end of a range of maps that a door of the base made: an unmap that ends no
// process at the most mappings of the process.
//
//   end_range(key, first, bytes, backing, owner)
//                         unmaps the range, or keeps it for a later end
//   unmap_range(key, first, bytes)
//                         unmaps the range or gives the refusal, for an owner
//                         that can keep its range
//   range_end_counts()    the ranges that wait, the ranges that the process lost
//                         and the ranges whose frames the kernel did not take
//
// Refused unmap
//   The kernel joins neighbor maps of one kind into one mapping.  An unmap inside
//   one mapping leaves two, so the kernel refuses it with enomem while the process
//   has its most mappings (vm.max_map_count).  The map then stays whole.  An owner
//   that ends has no way to keep its range, so the door keeps it.  The range is a
//   part of a larger mapping, so it costs no mapping.  Each other refusal names an
//   address or a count that no map of a door has, and it ends the process.
//
// Range that waits
//   The door gives the frames of the range back, and puts the range into the table
//   of the process, which has kWaitingRanges places.  An end whose unmap worked
//   then tries at most kTriesOfOneEnd ranges of the table again, and it stops at the
//   first refusal.  So the table empties over the next ends.  While the table is
//   empty, an end makes one system call and one load.
//   With a full table, the range stays mapped for the life of the process, and
//   range_end_counts() tells it.  So does a range of more bytes than a place can
//   name (WaitingRange).
//
// One range, one unmap
//   A place of the table is one word: the first page of a range and its count of
//   pages.  The count is at least one, so the word of a range is never zero, and
//   zero is the empty place.
//   Each range of the table is mapped, and no owner has it.  The kernel gives a new
//   map only addresses that no map holds.  So no later map gets a part of a range
//   while its word is in the table, and no word names a range of somebody else.
//   Only a map at a fixed address that replaces other maps (MAP_FIXED) could break
//   this.  No door of the base makes one over a range that it does not own, and
//   foreign code that does so breaks each live map in the same way.
//   A thread takes a word out of its place with one exchange before it unmaps the
//   range.  Two threads can read one word, but one exchange gets it, so one thread
//   has the range in its hand.  From the unmap on, a different map can get the
//   addresses, and no place names them any more.  After a refusal, the range is
//   mapped as before, so the thread can put the word back.
//
// Late access
//   On Linux 6.13 or later, the door puts guard marks on the first kMarkedBytes of
//   the range (MADV_GUARD_INSTALL).  The marks split no mapping.  So a late access
//   through a pointer into the ended owner faults there, as after an unmap.  Past
//   these bytes, and on an older kernel, a late read gives zero and a late write
//   gets a fresh page, when the range had access.
//   The marks take 8 bytes of page table for each page of 4 KiB, so at most 2 MiB
//   for each range.  A lost range keeps them for the life of the process, which is
//   the reason for the bound.
//
// Range of a file
//   A range that waits or that the process lost keeps its file open.  The space of
//   a removed file stays on its disk, and the writes of a shared range still go to
//   the file.  So a range that can hold a file gets one of the first kFilePlaces
//   places, and an end tries these places first.
//
// Fork
//   A child has its own maps and its own copy of the table, so an unmap of its
//   parent does not reach a range of the child.  Each place is one word, so the
//   child finds each range whole or not at all.  A range that another thread of the
//   parent had in its hand at the fork stays mapped in the child.  When such a
//   thread was in the middle of its tries, the ranges of the table wait in the child
//   until its next refused unmap.  A child inherits the guard marks, but it reads
//   zero in a range with MADV_WIPEONFORK.
//
// The programs of test/model/test_model_range_table.cpp search the table, and they
// weaken each order of this file.  This header is in the layer F0_doors of
// utils/rule-table.txt.  The door file is src/foundation/os/RangeEnd.cpp.

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/PackedWord.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Syscall.h>

#include <concepts>
#include <cstddef>
#include <cstdint>

namespace foundation::os {

// The places of the table, and the first ones, which hold only ranges that can
// have a file.
inline constexpr std::size_t kWaitingRanges = 64;
inline constexpr std::size_t kFilePlaces = 8;

// The most ranges that one end tries again.
inline constexpr std::uint32_t kTriesOfOneEnd = 4;

// The bytes at the start of a range that waits which get guard marks (the late
// access).
inline constexpr core::ByteCount kMarkedBytes{std::size_t{1} << 30};

// The unit of a range in a place: the smallest page of the two architectures.
inline constexpr std::uint64_t kWaitingPageBytes = 4096;

// The fields of the word of a range: the count of pages in the low bits, and the
// first page above them.  A user address of the two architectures has at most 48
// bits when a map gives no hint above them.
struct RangePagesField final {};
struct RangeFirstPageField final {};
using WaitingRangeWord =
    core::PackedWord<std::uint64_t, core::BitField<RangePagesField, 28>, core::BitField<RangeFirstPageField, 36>>;

// A range that waits for its unmap, or none: the word of zero bits (one range, one
// unmap).
class WaitingRange final {
public:
    // The word none.
    constexpr WaitingRange() noexcept = default;

    // The word of the bytes at first, rounded up to whole pages, or none when a field
    // cannot hold its part: a range of 1 TiB or more, or an address past 2^48.
    [[nodiscard]] static constexpr WaitingRange of(std::uint64_t first, std::uint64_t bytes) noexcept {
        std::uint64_t const pages = bytes / kWaitingPageBytes + std::uint64_t{bytes % kWaitingPageBytes != 0};
        CRUCIBLE_LET_ELSE(count, core::narrow<std::uint32_t>(pages), WaitingRange{});
        CRUCIBLE_LET_ELSE(counted, WaitingRangeWord{}.with<RangePagesField>(count), WaitingRange{});
        CRUCIBLE_LET_ELSE(whole, counted.template with<RangeFirstPageField>(first / kWaitingPageBytes), WaitingRange{});
        return count == 0 ? WaitingRange{} : WaitingRange{whole};
    }

    [[nodiscard]] constexpr bool is_none() const noexcept { return word_.bits() == 0; }
    [[nodiscard]] constexpr std::uint64_t first() const noexcept {
        return word_.template get<RangeFirstPageField>() * kWaitingPageBytes;
    }
    [[nodiscard]] constexpr std::uint64_t bytes() const noexcept {
        return std::uint64_t{word_.template get<RangePagesField>()} * kWaitingPageBytes;
    }

    [[nodiscard]] friend constexpr bool operator==(WaitingRange left, WaitingRange right) noexcept {
        return left.word_ == right.word_;
    }

private:
    constexpr explicit WaitingRange(WaitingRangeWord word) noexcept : word_{word} {}

    WaitingRangeWord word_{};
};

// What a range can hold.
enum class RangeBacking : std::uint8_t {
    // Private memory with no file.
    memory,
    // A file, or an owner that does not know it.
    may_be_file,
};

// The table of the ranges that wait (the range that waits).  The first FilePlaces of
// its Places hold only ranges that can have a file.  Each thread can call each
// function.
template <std::size_t Places, std::size_t FilePlaces>
    requires(FilePlaces < Places)
class RangeTable final {
public:
    constexpr RangeTable() noexcept = default;
    RangeTable(RangeTable const&) = delete("the table is one object for the process");
    RangeTable& operator=(RangeTable const&) = delete("the table is one object for the process");

    // False when no range waits, and in the time of the tries of another thread.  One
    // load, which each end makes.
    [[nodiscard]] bool has_range() const noexcept { return has_range_.load_acquire() != 0; }

    // Puts a mapped range with no owner into an empty place of its backing.  Without
    // one, the range is lost and counted.  Complexity: linear in the places.
    void keep(WaitingRange range, RangeBacking backing) noexcept {
        bool const is_file = backing == RangeBacking::may_be_file;
        std::size_t const end = is_file ? FilePlaces : Places;
        for (std::size_t place = is_file ? 0 : FilePlaces; place < end; ++place) {
            if (!places_[place].load_acquire().is_none()) continue;
            if (places_[place].cas_acq_rel(WaitingRange{}, range).is_err()) continue;
            // The flag comes after the word, so the thread that takes the flag down sees the word.
            raise_flag_();
            return;
        }
        count_lost();
    }

    // Tries the unmap of at most kTriesOfOneEnd ranges, first the ones of the file
    // places, and stops at the first refusal.  unmap gets a range that only this
    // thread has, and gives false when the kernel refused it.  Complexity: linear in the
    // places, and the calls of unmap.
    template <class Unmap>
        requires requires(Unmap& unmap, WaitingRange range) {
            { unmap(range) } noexcept -> std::same_as<bool>;
        }
    void try_again(Unmap&& unmap) noexcept {
        // The flag goes down before the walk.  So a range that comes in behind the walk sets
        // it again, and no range stays with the flag down.
        static_cast<void>(has_range_.exchange_acq_rel(0));
        std::size_t const start = next_.load_acquire();
        std::uint32_t tries = 0;
        for (std::size_t step = 0; step < Places; ++step) {
            std::size_t const place = place_of_(step, start);
            if (places_[place].load_acquire().is_none()) continue;
            if (tries == kTriesOfOneEnd) {
                raise_flag_();
                return;
            }
            WaitingRange const range = places_[place].exchange_acq_rel(WaitingRange{});
            if (range.is_none()) continue;
            ++tries;
            // The next walk starts behind this place, so a neighbor that stays does not hold
            // the other ranges back.
            if (place >= FilePlaces) next_.store_release(place - FilePlaces + 1);
            if (::foundation::linear::call_lent(unmap, range)) continue;
            keep(range, place < FilePlaces ? RangeBacking::may_be_file : RangeBacking::memory);
            // A full table keeps no range here, and its other ranges still wait.
            raise_flag_();
            return;
        }
    }

    // Counts a range that stays mapped for the life of the process.
    void count_lost() noexcept { static_cast<void>(lost_.fetch_add_acq_rel(std::uint32_t{1})); }
    [[nodiscard]] std::uint32_t lost() const noexcept { return lost_.load_acquire(); }

    // The ranges in the places.  Complexity: linear in the places.
    [[nodiscard]] std::uint32_t count_waiting() const noexcept {
        std::uint32_t waiting = 0;
        for (core::Atomic<WaitingRange> const& place : places_)
            waiting += std::uint32_t{!place.load_acquire().is_none()};
        return waiting;
    }

private:
    static constexpr std::size_t kMemoryPlaces = Places - FilePlaces;

    // Says that a range waits.  Two threads can raise the flag one after the other, and the
    // thread that takes it down reads only the second write.  An exchange carries what the
    // first thread wrote before its own raise.  A plain store would hide it, and that range
    // would wait with the flag down.
    void raise_flag_() noexcept { static_cast<void>(has_range_.exchange_acq_rel(1)); }

    // The place of a step of a walk: the file places first, and then the other ones from
    // start on, in a ring.
    [[nodiscard]] static constexpr std::size_t place_of_(std::size_t step, std::size_t start) noexcept {
        if (step < FilePlaces) return step;
        return FilePlaces + (start + step - FilePlaces) % kMemoryPlaces;
    }

    core::Atomic<std::uint32_t> has_range_{std::uint32_t{0}};
    core::Atomic<std::uint32_t> lost_{std::uint32_t{0}};
    core::Atomic<std::size_t> next_{std::size_t{0}};
    core::Atomic<WaitingRange> places_[Places]{};
};

// The counts of the refused unmaps of the process.
struct RangeEndCounts final {
    // The ranges that wait for a later end.
    std::uint32_t waiting = 0;
    // The ranges that stay mapped for the life of the process.
    std::uint32_t lost = 0;
    // The ranges whose frames the kernel refused to take back.
    std::uint32_t kept_frames = 0;
};

// Ends the maps of the bytes at first, which the caller owns whole, with the key of the
// caller to munmap.  No access of the caller reaches the range after the call.  An enomem
// of the kernel keeps the range (the range that waits), and each other refusal ends the
// process with the name of the owner.  Complexity: one unmap and one load, and at most
// kTriesOfOneEnd more unmaps while ranges wait.
void end_range(SyscallKey<Syscall::munmap> key, void* first, core::ByteCount bytes, RangeBacking backing,
               core::TextView owner) noexcept;

// Unmaps the bytes at first, or gives the refusal of the kernel.  The map then is as it
// was, and the caller keeps it.  An unmap that works tries the ranges that wait, as
// end_range does.
[[nodiscard]] core::Result<core::Unit, Errno> unmap_range(SyscallKey<Syscall::munmap> key, void* first,
                                                          core::ByteCount bytes) noexcept;

// The counts of the refused unmaps, for a test and for a report.
[[nodiscard]] RangeEndCounts range_end_counts() noexcept;

}  // namespace foundation::os
