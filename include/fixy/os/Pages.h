#pragma once

// Page doors
//   The lock, the unlock, the fault in and the huge page advice of the pages
//   of a range of memory, and the setting of transparent huge pages (THP) of
//   the process.
//   Each call takes its range as a PageRange, and storage_of gives the range
//   of an object or of a run of elements.  The door file
//   src/fixy/os/Pages.cpp issues each call with the raw primitive of
//   foundation/os/Syscall.h, and gives the error of the kernel in a Result.
//   A function that issues one system call name out of line has the name
//   name_sys (the affinity door of fixy/os/CpuPinned.h).  Each helper and
//   each door takes the grant key of each call that it issues
//   (fixy/os/GrantKey.h), and a helper issues the call of its key.
//
// Page range
//   A PageRange holds the address of the first byte of a range as a word, and
//   the count of its bytes.  It gives out no pointer, no View and no Ref, so
//   no code reads or writes memory through it.  Only the system calls of the
//   page doors read it: they change the residency, the lock and the page size
//   of the pages, and no byte of them.  So a PageRange is no borrow, and it can
//   outlive the owner of its memory.  A stale range then causes no fault: the
//   kernel refuses a range with no mapping (enomem), and a range that a later
//   owner maps again gets a change of residency, which changes no byte of
//   that owner.  Only storage_of makes a range, from an object or a run that
//   the caller holds, so no range comes from a raw address.
//
//   The kernel keeps one lock bit for each page, and not one lock for each
//   call.  An unlock of a range unlocks each page of the range, also a page
//   that a lock of a different range holds.
//
//   The gate of the page calls is the row of the memory mapping family of
//   the syscall catalog, IO and Block: a lock can fault in each page of its
//   range.  The THP setting is a state of the whole process, so its gate
//   also needs Init.
//
// THP mode
//   The THP mode of the system is the word in brackets of the file
//   /sys/kernel/mm/transparent_hugepage/enabled, such as "always [madvise]
//   never".  read_thp_mode reads the file as a text from outside the process
//   (a Tagged External text), and parse_thp_mode admits it into ThpMode.  The
//   read is one read of a small file, so its gate is IO and Block.
//
// Slot of a page range
//   A PageRangeSlot<Label> holds one page range and a label of one byte, and
//   many threads read it with no lock, while one writer at a time fills it:
//
//     slot.try_fill(range, label)   the live generation of the range, or no
//                                   value when the slot is not free
//     slot.try_empty(generation)    true when the slot held the range of the
//                                   generation, which it then drops
//     slot.try_empty_range(range)   true when the slot held a range with the
//                                   start and the length of range, which it
//                                   then drops
//     slot.read()                   the range and the label of a live slot, or
//                                   no value
//
//   The state word holds the generation of the slot in bits 0-31
//   (foundation/core/Generation.h): even while the slot is free, odd while it
//   holds a range.  Bit 32 is the mark of the one writer that fills the slot.
//   A fill takes a free slot with no mark by one compare-and-swap that sets
//   the mark, so one writer at a time writes the words of the slot.  Each
//   word store is a release store, so a reader that loads a word of the fill
//   also sees the mark at its second load of the state.  The release store of
//   the live generation with no mark publishes the words.  A read loads the
//   state, loads each word with acquire order, and loads the state again.
//   Each word load is an acquire load, so the second load of the state comes
//   after each of them.  The read gives a range only when the two loads give
//   one live generation with no mark.  So it gives the words of one fill, and
//   a mix of the words of two fills gives no value (Boehm, "Can seqlocks get
//   along with programming language memory models?", 2012).  An empty is one
//   compare-and-swap from the live generation of its caller to the next
//   generation of the slot.  It writes no word, and a stale generation
//   changes nothing.
//
//   A read never waits and writes nothing, so readers on many threads share
//   the lines of the slot.  No word reaches a caller apart from a range that a
//   read checked, so each range still comes from storage_of.  Each part is an
//   atomic cell, so two threads can fill, empty and read one slot at the same
//   time.  So each door is const, and the cells are mutable, as the take of an
//   IdDomain of foundation/IdBatch.h is: a table of slots lends a slot through
//   a reference to const.  A slot takes 2^31 - 1 ranges.  The end of the last
//   one retires the slot, and a retired slot takes no range again.

#include <fixy/Tagged.h>
#include <fixy/Tags.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/os/GrantKey.h>
#include <foundation/ByteSeal.h>
#include <foundation/Pinned.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Generation.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Lift.h>
#include <foundation/effects/Row.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/Errno.h>
#include <foundation/os/File.h>
#include <foundation/os/MapWords.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::pages {

namespace eff = ::foundation::effects;
namespace sc = ::fixy::atom::syscall;

// The THP setting of the process: the word of PR_GET_THP_DISABLE.  Zero lets
// the kernel give huge pages to the process.  Bit 0 refuses them, and the
// bits above bit 0 are the flags of the refusal.  A word with flags is a
// value of the enumeration too.
enum class ThpSetting : std::uint32_t {
    allowed = 0,
    refused = 1,
};

// The THP mode of the system (THP mode).  always gives a huge page to each
// fault of an aligned range that one fits, madvise only to a range of
// MADV_HUGEPAGE, and never to no range.
enum class ThpMode : std::uint8_t {
    always,
    madvise,
    never,
};

// The text of the file of the THP mode: three words and an end of line, with
// room to spare.
inline constexpr std::size_t kThpModeTextBytes = 64;

// The text of the file of the THP mode, as the kernel wrote it: a value from
// outside the process (fixy/Tagged.h).
using ThpModeText = ::fixy::Tagged<::foundation::core::FixedText<kThpModeTextBytes>, ::fixy::tags::source::External>;

// The validator of the text of the THP mode (fixy/Tagged.h): the mode that
// the first bracket pair of the text names, or einval for a text with no pair
// or a word that names no mode.  Complexity: linear in the text.
struct ThpModeOfText {
    using earned_tag = ::fixy::tags::source::Sanitized;
    [[nodiscard]] static ::foundation::core::Result<ThpMode, ::foundation::os::Errno>
    check(::foundation::core::FixedText<kThpModeTextBytes>&& text) noexcept;
};

// The THP mode that the text names, through its validator (THP mode).
[[nodiscard]] inline ::foundation::core::Result<ThpMode, ::foundation::os::Errno>
parse_thp_mode(ThpModeText&& text) noexcept {
    return ::fixy::validate<ThpModeOfText>(std::move(text))
        .map([](::fixy::Tagged<ThpMode, ::fixy::tags::source::Sanitized> mode) noexcept { return mode.value(); });
}

// A context that reads the THP mode: one that owns IO and Block (THP mode).
template <typename Ctx>
concept CtxReadsThpMode =
    eff::CtxOwnsCapability<Ctx, eff::Effect::IO> && eff::CtxOwnsCapability<Ctx, eff::Effect::Block>;

// The row of the page calls of this header: mlock, mlock2, munlock and
// madvise.  Each is a call of the mapping family, so each lifts IO and
// Block.  The family atom of the mappings also names each call of the
// families below it on the chain, a read of the clock among them, and it
// lifts their Nondet, which no page call has.
using page_call_row_t = eff::row_union_t<
    eff::row_union_t<eff::lift_row_t<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::mlock>>,
                     eff::lift_row_t<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::mlock2>>>,
    eff::row_union_t<eff::lift_row_t<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::munlock>>,
                     eff::lift_row_t<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::madvise>>>>;

template <typename Ctx>
concept CtxFitsPageCall = eff::IsCtx<Ctx> && eff::CtxAdmits<Ctx, page_call_row_t>;

using thp_call_row_t = eff::lift_row_t<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::prctl>>;

template <typename Ctx>
concept CtxFitsThpCall =
    eff::IsCtx<Ctx> && eff::CtxAdmits<Ctx, thp_call_row_t> && eff::CtxOwnsCapability<Ctx, eff::Effect::Init>;

// The bits of the address of the first byte of a page range.  The word names
// memory of an owner, and no object of this process: only the system calls
// of the page doors read it (page range).
enum class PageWord : std::uintptr_t {
};

// The label that a slot of a page range holds beside its range (slot of a
// page range): an enumeration of one byte.
template <class Label>
concept PageRangeLabel = std::is_enum_v<Label> && sizeof(Label) == 1;

template <class Label>
    requires PageRangeLabel<Label>
class PageRangeSlot;

class PageRange;

namespace detail {

// Locks each page that holds a byte of range, and faults in each page that is
// not in memory.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
mlock_sys(::fixy::GrantKey<sc::SyscallId::mlock> key, PageRange range) noexcept;

// Locks each page that holds a byte of range, with the flags of mlock2.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
mlock2_sys(::fixy::GrantKey<sc::SyscallId::mlock2> key, PageRange range, unsigned flags) noexcept;

// Unlocks each page that holds a byte of range.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
munlock_sys(::fixy::GrantKey<sc::SyscallId::munlock> key, PageRange range) noexcept;

// Gives the given advice for each whole huge page of range, and gives the
// count of the bytes of those huge pages.  The range is rounded inward to
// ::foundation::core::kHugePageBytes, because the kernel refuses an address that is not aligned
// to a huge page.  A range with no whole huge page gives zero and makes no
// system call.
[[nodiscard]] ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
madvise_sys(::fixy::GrantKey<sc::SyscallId::madvise> key, PageRange range, int advice) noexcept;

// Gives the advice for each page that holds a byte of range, with pages of
// page_bytes.  The kernel refuses a start that is not aligned to a page, so
// the start goes down to the first byte of its page, and the length runs to
// the end of the range.  The caller gives a range with a byte and a page size
// that is not zero.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
madvise_sys(::fixy::GrantKey<sc::SyscallId::madvise> key, PageRange range, ::foundation::core::ByteCount page_bytes,
            int advice) noexcept;

// True when the page that holds the first byte of range has a frame, with
// pages of page_bytes.  The caller gives a range with a byte and a page size
// that is not zero.
[[nodiscard]] ::foundation::core::Result<bool, ::foundation::os::Errno>
mincore_sys(::fixy::GrantKey<sc::SyscallId::mincore> key, PageRange range,
            ::foundation::core::ByteCount page_bytes) noexcept;

// Reads the THP setting of the process, then sets it to next, and gives the
// setting of the read.  A refused set gives its error and changes nothing.
[[nodiscard]] ::foundation::core::Result<ThpSetting, ::foundation::os::Errno>
prctl_sys(::fixy::GrantKey<sc::SyscallId::prctl> key, ThpSetting next) noexcept;

}  // namespace detail

template <class T>
    requires(std::is_object_v<T> && !std::is_array_v<T>)
[[nodiscard]] PageRange storage_of(T const& object) noexcept;

template <class T, std::size_t Extent>
[[nodiscard]] PageRange storage_of(::foundation::core::View<T, Extent> run) noexcept;

// The address word of the first byte of a range of the memory of an owner,
// and the count of its bytes (page range).  A range copies, and its copy
// names the same pages.  The empty range starts at no byte.
class [[nodiscard]] PageRange final {
public:
    // The empty range, which makes no system call at a page door.
    constexpr PageRange() noexcept = default;

    // The count of the bytes of the range.
    [[nodiscard]] constexpr std::size_t size() const noexcept { return bytes_; }

    // True when the two ranges start at one byte.  An empty range starts at no
    // byte.  The two ranges can swap with no change of the answer.
    [[nodiscard]] constexpr bool has_same_start(PageRange const& other) const noexcept {
        return bytes_ != 0 && other.bytes_ != 0 && first_ == other.first_;
    }

private:
    template <class T>
        requires(std::is_object_v<T> && !std::is_array_v<T>)
    friend PageRange storage_of(T const& object) noexcept;
    template <class T, std::size_t Extent>
    friend PageRange storage_of(::foundation::core::View<T, Extent> run) noexcept;

    friend auto detail::mlock_sys(::fixy::GrantKey<sc::SyscallId::mlock> key, PageRange range) noexcept
        -> ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>;
    friend auto detail::mlock2_sys(::fixy::GrantKey<sc::SyscallId::mlock2> key, PageRange range,
                                   unsigned flags) noexcept
        -> ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>;
    friend auto detail::munlock_sys(::fixy::GrantKey<sc::SyscallId::munlock> key, PageRange range) noexcept
        -> ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>;
    friend auto detail::madvise_sys(::fixy::GrantKey<sc::SyscallId::madvise> key, PageRange range, int advice) noexcept
        -> ::foundation::core::Result<std::size_t, ::foundation::os::Errno>;
    friend auto detail::madvise_sys(::fixy::GrantKey<sc::SyscallId::madvise> key, PageRange range,
                                    ::foundation::core::ByteCount page_bytes, int advice) noexcept
        -> ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>;
    friend auto detail::mincore_sys(::fixy::GrantKey<sc::SyscallId::mincore> key, PageRange range,
                                    ::foundation::core::ByteCount page_bytes) noexcept
        -> ::foundation::core::Result<bool, ::foundation::os::Errno>;

    // A slot of a range keeps the two words of a range in atomic cells, and it
    // builds the range again only from the words of one fill that a read
    // checked (slot of a page range).  So each range still comes from
    // storage_of.
    template <class Label>
        requires PageRangeLabel<Label>
    friend class PageRangeSlot;

    // The range of the words of a range that a slot of a range held.  It is a
    // function and no constructor, so no list of an address word and a count
    // names a constructor of a range.
    [[nodiscard]] static constexpr PageRange of_slot_words_(PageWord first, std::size_t bytes) noexcept {
        PageRange range{};
        range.first_ = first;
        range.bytes_ = bytes;
        return range;
    }

    // The range of the bytes of the storage of an object or a run, which only
    // storage_of gives.
    explicit PageRange(::foundation::core::View<std::byte const> bytes) noexcept
        : first_{static_cast<PageWord>(
              __builtin_bit_cast(std::uintptr_t, first_of_(::foundation::core::detail::BaseLayerRead{}, bytes)))},
          bytes_{bytes.size()} {}

    PageWord first_{};
    std::size_t bytes_ = 0;
    // A copy of bytes builds no range, so each range comes from storage_of
    // (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The range of the storage of object: the sizeof(T) bytes that hold it.  An
// owner gives the pages of an object to a lock or a fault in.  The range of a
// temporary is refused, because its storage ends at the end of the full
// expression.  A hash or a wire takes bytes() of foundation/core/Algorithms.h,
// which reads the bytes, and no range.  Complexity: O(1).
template <class T>
    requires(std::is_object_v<T> && !std::is_array_v<T>)
[[nodiscard]] PageRange storage_of(T const& object) noexcept {
    return PageRange{::foundation::core::View<std::byte const>{::foundation::core::detail::storage_of_object_(object)}};
}

template <class T>
    requires(std::is_object_v<T> && !std::is_array_v<T>)
void storage_of(T const&&) = delete("the storage of a temporary object ends at the end of the full expression");

// The range of the storage of the elements of run: size() * sizeof(T) bytes.
// A View holds at most __PTRDIFF_MAX__ bytes, so the count of bytes does not
// wrap.  Complexity: O(1).
template <class T, std::size_t Extent>
[[nodiscard]] PageRange storage_of(::foundation::core::View<T, Extent> run) noexcept {
    return PageRange{::foundation::core::detail::storage_of_run_(run)};
}

// The range and the label of one fill of a slot of a page range.  pad holds
// the seven bytes after the label, so a reading has no padding byte.
template <class Label>
    requires PageRangeLabel<Label>
struct PageRangeReading {
    PageRange range{};
    Label label{};
    ::foundation::core::FixedArray<std::uint8_t, 7> pad{};
};

// The slot of a page range (slot of a page range).
template <class Label>
    requires PageRangeLabel<Label>
class PageRangeSlot : ::foundation::Pinned<PageRangeSlot<Label>> {
public:
    using generation_type = ::foundation::core::LiveGeneration<std::uint32_t>;

    constexpr PageRangeSlot() noexcept = default;

    // Fills a free slot with range and label, and gives the live generation
    // of the fill.  A slot that holds a range, a slot that another writer
    // fills and a retired slot give no value, and so does a fill that loses
    // the race for the slot.  Complexity: two loads, one compare-and-swap and
    // four stores.
    [[nodiscard]] ::foundation::core::Option<generation_type> try_fill(PageRange range, Label label) const noexcept {
        std::uint64_t const word = state_.load_acquire();
        if ((word & kWriterMark) != 0) return ::foundation::core::none;
        ::foundation::core::Option<::foundation::core::FreeGeneration<std::uint32_t>> const free =
            ::foundation::core::SlotGeneration<std::uint32_t>::of_own_word(generation_of_(word)).try_free();
        for (::foundation::core::FreeGeneration<std::uint32_t> const generation : free) {
            if (state_.cas_acq_rel(word, word | kWriterMark).is_err()) return ::foundation::core::none;
            first_.store_release(range.first_);
            bytes_.store_release(range.bytes_);
            label_.store_release(label);
            generation_type const live = generation.started();
            state_.store_release(std::uint64_t{live.raw()});
            return ::foundation::core::Option<generation_type>::some(live);
        }
        return ::foundation::core::none;
    }

    // Drops the range of the live generation, and gives true.  A slot that
    // holds no range of the generation changes nothing and gives false: its
    // range ended before, or the generation is of an earlier range.
    // Complexity: one compare-and-swap.
    [[nodiscard]] bool try_empty(generation_type generation) const noexcept {
        return state_.cas_acq_rel(std::uint64_t{generation.raw()}, std::uint64_t{generation.ended().raw()}).is_ok();
    }

    // Drops the range of the slot when it holds a range with the first byte
    // and the length of range, and gives true.  It serves an owner that keeps
    // no generation.  The compare-and-swap starts from the state of the read
    // of the words, so it drops only the fill whose words matched.  Each other
    // slot changes nothing and gives false.  Complexity: three loads and one
    // compare-and-swap.
    [[nodiscard]] bool try_empty_range(PageRange range) const noexcept {
        std::uint64_t const before = state_.load_acquire();
        bool const is_live = (before & 1U) != 0;
        if (!is_live || (before & kWriterMark) != 0) return false;
        bool const is_same_range = first_.load_acquire() == range.first_ && bytes_.load_acquire() == range.bytes_;
        if (!is_same_range) return false;
        generation_type const live =
            ::foundation::core::SlotGeneration<std::uint32_t>::of_own_word(generation_of_(before)).live_of_own_slot();
        return state_.cas_acq_rel(before, std::uint64_t{live.ended().raw()}).is_ok();
    }

    // The range and the label of the slot, or no value when the slot holds no
    // range, when a writer fills it, or when a fill or an empty ran during the
    // read.  Complexity: five loads.
    [[nodiscard]] ::foundation::core::Option<PageRangeReading<Label>> read() const noexcept {
        std::uint64_t const before = state_.load_acquire();
        bool const is_live = (before & 1U) != 0;
        if (!is_live || (before & kWriterMark) != 0) return ::foundation::core::none;
        PageWord const first = first_.load_acquire();
        std::size_t const bytes = bytes_.load_acquire();
        Label const label = label_.load_acquire();
        if (state_.load_acquire() != before) return ::foundation::core::none;
        return ::foundation::core::Option<PageRangeReading<Label>>::some(
            PageRangeReading<Label>{.range = PageRange::of_slot_words_(first, bytes), .label = label});
    }

    // The live generation of the slot at the call, or no value when the slot
    // holds no range or a writer fills it.  The answer can change at once.
    [[nodiscard]] ::foundation::core::Option<generation_type> live_generation() const noexcept {
        std::uint64_t const word = state_.load_acquire();
        if ((word & kWriterMark) != 0) return ::foundation::core::none;
        return ::foundation::core::SlotGeneration<std::uint32_t>::of_own_word(generation_of_(word)).try_live();
    }

private:
    static constexpr std::uint64_t kWriterMark = std::uint64_t{1} << 32;

    // The generation of a state word with no mark: its low 32 bits.  Each
    // word of the state is a raw() of a generation, with the mark or without
    // it.
    [[nodiscard]] static constexpr std::uint32_t generation_of_(std::uint64_t word) noexcept {
        return static_cast<std::uint32_t>(word & (kWriterMark - 1));
    }

    mutable ::foundation::core::Atomic<std::uint64_t> state_{0};
    mutable ::foundation::core::Atomic<PageWord> first_{PageWord{}};
    mutable ::foundation::core::Atomic<std::size_t> bytes_{0};
    mutable ::foundation::core::Atomic<Label> label_{Label{}};
    // The seven bytes after the label, so a slot has no padding byte and a
    // table of slots needs no store for each hole.  No door writes them, so
    // they are const.
    ::foundation::core::FixedArray<std::uint8_t, 7> const pad_{};
};

// Locks the pages of range in memory, and faults in each page that is not in
// memory.  The limit RLIMIT_MEMLOCK of an unprivileged process gives enomem
// for a range past it.
template <eff::IsCtx Ctx>
    requires CtxFitsPageCall<Ctx>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
lock_pages(Ctx const&, ::fixy::GrantKey<sc::SyscallId::mlock> key, PageRange range) noexcept {
    return detail::mlock_sys(key, range);
}

// Locks the pages of range in memory when each page faults in, and faults in
// no page at the call (mlock2 with MLOCK_ONFAULT).  An older kernel than 4.4
// gives enosys.
template <eff::IsCtx Ctx>
    requires CtxFitsPageCall<Ctx>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
lock_pages_on_fault(Ctx const&, ::fixy::GrantKey<sc::SyscallId::mlock2> key, PageRange range) noexcept {
    return detail::mlock2_sys(key, range, ::foundation::os::kLockOnFault);
}

// Unlocks the pages of range.  A page that no lock holds stays as it is.
template <eff::IsCtx Ctx>
    requires CtxFitsPageCall<Ctx>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
unlock_pages(Ctx const&, ::fixy::GrantKey<sc::SyscallId::munlock> key, PageRange range) noexcept {
    return detail::munlock_sys(key, range);
}

// Faults in each page that holds a byte of range, as a write does, and
// writes no byte (MADV_POPULATE_WRITE).  Each page then has its own frame and
// a page table entry that permits a write, so the first write of the owner
// takes no fault.  A thread that writes the range at the same time loses no
// write, because the kernel changes no byte.  A range that the process cannot
// write gives einval or efault, by the release of the kernel.  An older kernel
// than 5.14 gives einval.  A kernel that takes the advice and faults in no
// page, as qemu user mode does, gives eopnotsupp, so the door claims no
// populate that did not occur.  The range goes out to whole pages, with the
// size of a page from the auxiliary vector, because an aarch64 kernel can use
// pages of 16 KiB or 64 KiB.  A vector that the door cannot read gives einval,
// as the census of fixy/os/NumaPlacement.h does.  An empty range makes no
// system call.  The door takes the key of each of its two system calls.
template <eff::IsCtx Ctx>
    requires CtxFitsPageCall<Ctx>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
populate_pages(Ctx const&, ::fixy::GrantKey<sc::SyscallId::madvise> advise_key,
               ::fixy::GrantKey<sc::SyscallId::mincore> residency_key, PageRange range) noexcept {
    if (range.size() == 0) {
        return ::foundation::core::Unit{};
    }
    std::uint64_t const page_size =
        ::foundation::os::read_auxiliary(::foundation::os::AuxiliaryEntry::page_size).value_or(std::uint64_t{0});
    if (page_size == 0) {
        return ::foundation::core::err(::foundation::os::Errno::einval);
    }
    ::foundation::core::ByteCount const page_bytes{page_size};
    ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> const advised =
        detail::madvise_sys(advise_key, range, page_bytes, ::foundation::os::kAdvisePopulateWrite);
    if (advised.is_err()) {
        return advised;
    }
    // A kernel that takes the advice faults in each page before it returns.
    // qemu user mode takes the advice and faults in no page, so the door reads
    // the residency of the first page and gives eopnotsupp when the page has
    // no frame.
    CRUCIBLE_TRY(is_resident, detail::mincore_sys(residency_key, range, page_bytes));
    if (!is_resident) {
        return ::foundation::core::err(::foundation::os::Errno::eopnotsupp);
    }
    return ::foundation::core::Unit{};
}

// Asks the kernel for huge pages in each whole huge page of range
// (MADV_HUGEPAGE), and gives the count of the advised bytes.  The advice
// changes no byte of the range.
template <eff::IsCtx Ctx>
    requires CtxFitsPageCall<Ctx>
[[nodiscard]] ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
advise_huge_pages(Ctx const&, ::fixy::GrantKey<sc::SyscallId::madvise> key, PageRange range) noexcept {
    return detail::madvise_sys(key, range, ::foundation::os::kAdviseHugePage);
}

// Makes huge pages of each whole huge page of range before the call returns
// (MADV_COLLAPSE), and gives the count of the collapsed bytes.  An older
// kernel than 6.1 gives einval.  The collapse changes no byte of the range.
template <eff::IsCtx Ctx>
    requires CtxFitsPageCall<Ctx>
[[nodiscard]] ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
collapse_huge_pages(Ctx const&, ::fixy::GrantKey<sc::SyscallId::madvise> key, PageRange range) noexcept {
    return detail::madvise_sys(key, range, ::foundation::os::kAdviseCollapse);
}

// Sets the THP setting of the process to next, and gives the setting before
// the call.  A second call with the given setting puts the process back.  A
// child process takes the setting of its parent.  The read and the set are
// two calls, so two threads that change the setting at the same time can
// lose a change.
template <eff::IsCtx Ctx>
    requires CtxFitsThpCall<Ctx>
[[nodiscard]] ::foundation::core::Result<ThpSetting, ::foundation::os::Errno>
exchange_thp_setting(Ctx const&, ::fixy::GrantKey<sc::SyscallId::prctl> key, ThpSetting next) noexcept {
    return detail::prctl_sys(key, next);
}

// The file of the THP mode of the system.
inline constexpr ::foundation::os::AbsoluteCText kThpModePath{"/sys/kernel/mm/transparent_hugepage/enabled"};

// Reads the THP mode of the system (THP mode).  A read that fails gives its
// error, such as enoent on a kernel with no THP.  A text that names no mode
// gives einval.  Complexity: one read of a small file.
template <typename Ctx>
    requires CtxReadsThpMode<Ctx>
[[nodiscard]] ::foundation::core::Result<ThpMode, ::foundation::os::Errno> read_thp_mode(Ctx const& ctx) noexcept {
    ::foundation::core::FixedText<kThpModeTextBytes> text{};
    CRUCIBLE_TRY(read,
                 ::foundation::os::read_file(eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
                                             eff::extract_bare_from_ctx<eff::Effect::Block>(ctx), kThpModePath, text));
    static_cast<void>(read);
    return parse_thp_mode(::fixy::mint_tagged<::fixy::tags::source::External>(std::move(text)));
}

}  // namespace fixy::pages
