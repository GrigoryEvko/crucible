#pragma once

// The vocabulary of the purge of a chunk source (the purge of
// foundation/alloc/Window.h).
//
//   PurgeCensus              the counts of one step of a purge
//   add_census(total, more)  the sum of two censuses
//   PurgeStep                the census of one step and its progress: the
//                            flip of the epoch, or the rest carried to the
//                            next step
//   RestWords                the epoch and the word of the running step of a
//                            chunk source
//   rest_chunk(entry, chunk, epoch)
//                            the release of a chunk that no heap owns any more
//   try_take_rest(entry, chunk, words, process)
//                            the take of a chunk that its caller popped
//   try_start_purge(entry, chunk, epoch)
//                            the start of the purge of an aged chunk
//   end_purge(entry, chunk, epoch, is_returned)
//                            its end, after the decommit
//   LookWord, SeenLook       the word of the look, and the live word that a heap
//                            saw last
//   read_look(word), has_seen(now, seen)
//                            the present word, and true when no fork and no flip
//                            came since the heap saw one
//   try_begin_repair(word), end_repair(word, epoch)
//                            the repair of the word in a child of a fork
//   try_tell_flip(word, epoch)
//                            the news of a flip for each heap
//   ChunkPurgeWriter<Owner>  the proof of the one purger of a source that
//                            Owner holds
//   SpanPurgeWriter<Owner>   the same proof for a span source
//   HostChunkPurgeDoor       the door of the one purger of the host
//   FlipNews                 who hears of a flip of the host purge
//   HostChunkPurge::step_(news)
//                            one step of the purge of the host: the free spans
//                            and the older dirty generation of the host
//                            source, which only the door reaches (the purge of
//                            the host of foundation/alloc/Root.h)
//
// Chunks at rest
//   Each node has one stack of the chunks that no heap owns, dirty or purged.
//   The purge changes a chunk at its place on the stack, so a take gives the
//   chunk that it would give with no purge: the last released one.  The entry
//   of the chunk in the chunk map (foundation/alloc/OwnerMap.h) decides between
//   a take and the purge.  A dirty entry names the parity of the epoch of its
//   release.  The state of a chunk is its entry and the state word of its record:
//
//     state     entry                        record   place
//     owned     the heap                     owned    its heap
//     dirty     the parity of the epoch      dirty    on the stack
//     aged      the other parity             dirty    on the stack
//     purging   none                         dirty    on the stack
//     purged    none                         purged   on the stack
//     taken     none                         either   with the thread that popped it
//
//     move               who                       how
//     owned to dirty     the owner heap            the edge of the record, a release
//                                                  store of the entry, then the push
//     dirty to aged      the purger                the flip of the epoch, and no write
//                                                  to the chunk
//     aged to purging    the purger                a swap of the entry, acquire and
//                                                  release
//     purging to purged  the purger                the edge of the record, after the
//                                                  decommit
//     purging to dirty   the purger                a release store of the entry, after
//                                                  a refusal or in a back-off
//     dirty to taken     the thread that popped    a swap of the entry, acquire and
//     aged to taken                                release
//     purged to taken    the thread that popped    an acquire load of the record
//     taken to owned     the thread that popped    the two edges of the record, then a
//                                                  release store of the entry
//
//   A swap of a dirty entry has one winner, so a chunk is with a take or with
//   the purge and never with both.  Only the winner writes the record, until it
//   stores the entry or takes the next edge.
//
//   A take that pops a chunk in the state purging does not wait: it gives none,
//   and its caller goes on with a different chunk.
//
//   A fork in the middle of a step leaves a chunk with no entry and a dirty
//   record in the child, and no thread of the child ends that step.  A take tells
//   that chunk from one in a step of its own process by three facts.  No step of
//   the process runs, the entry is none, and the epoch did not change since the
//   first read.  Without the third fact, a chunk whose decommit the kernel refused
//   could be in the next pass already, and the take would write pages that go
//   back.  Within one epoch, a chunk that a step made dirty again is not aged, so
//   no step takes it a second time.
//
// The programs of test/model/test_model_chunks_at_rest.cpp search these four
// functions, and they weaken each order of this file.
//
// Look
//   A heap learns of a fork and of a flip from one word of the root, which it
//   reads on each slow path (the page steps of foundation/alloc/HeapState.h).  The
//   heap keeps the live word that it saw last, so one compare tells both:
//
//     word           who writes it    when
//     wiped          the kernel       in a child of a fork
//     repairing      one thread       from the start to the end of the repair of a
//                                     child
//     live, epoch    that thread      at the end of the repair
//     live, epoch    the purger       after each flip that asks the heaps, and after each
//                                     period that it tells them
//     wiped          the purger       after such news in a child that nobody repaired yet
//
//   A heap that is asked at a flip walks its chunks and gives its free pages back on its own
//   thread.  So a purger that is to cost the program nothing flips the sources alone
//   (FlipNews::sources_only).
//   Such a purger can still learn which threads sleep.  It tells the heaps that a period
//   passed, with no flip (tell_period_ of HostChunkPurge).  A thread then notes at its next
//   slow path that it looked, in some stores, and it gives no page back.
//   The word, the rest of a heap and the gate of a visit read the count of all news
//   (told_epoch), and only the start of a page step reads the one of the asked flips
//   (asked_epoch).  The gate needs the first one: a thread compares this word, so a period
//   that the gate does not count would let a visit meet the thread.
//
//   The purger writes nothing into a heap, and it knows no heap.  So it leaves the
//   repair of a child to the first slow path or claim of the child, and that repair
//   tells the flip.  The epoch in the word has 30 bits, which wrap after 68 years at a
//   decay of 2 s, and earlier when many hits of a limit flip the source.  A heap that
//   makes no slow path for a multiple of 2^30 of the news passes over one look, and its next
//   tick reads the count of the asked flips.  So a wrap makes a give-back late.  It gives back
//   no page that a thread uses: a purge takes a chunk with a swap of its entry and never
//   reads this word.  The thread of such a heap would also pass the gate of a visit, so
//   the purger visits no heap after news whose word that heap saw.
//
// The programs of test/model/test_model_look.cpp search the functions of the
// look beside a flip, a fork, a claim and the end of a thread.
//
// The header reads no type of the heap, so a purger includes it with no
// header of the window or of the root.  This header is in the layer
// F0_primitives of utils/rule-table.txt, and src/foundation/alloc/Root.cpp
// holds the body of HostChunkPurge::step_.

#include <foundation/NoObject.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>

#include <concepts>
#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

// The counts of one step of a purge (the purge): the chunks that went
// purged, the decommits that gave their pages back, the decommits that the
// kernel refused with the chunks that they kept dirty, and the chunks that
// the back-off of an earlier refusal kept dirty with no call.
struct PurgeCensus final {
    ::foundation::core::ElementCount purged_chunks{std::size_t{0}};
    ::foundation::core::ElementCount runs{std::size_t{0}};
    ::foundation::core::ElementCount refused_runs{std::size_t{0}};
    ::foundation::core::ElementCount refused_chunks{std::size_t{0}};
    ::foundation::core::ElementCount deferred_chunks{std::size_t{0}};
    // The free spans with no page left, and the ones whose decommit the kernel
    // refused (the purge of foundation/alloc/Spans.h).
    ::foundation::core::ElementCount purged_spans{std::size_t{0}};
    ::foundation::core::ElementCount refused_spans{std::size_t{0}};
    // The bytes of the chunks, of the spans and of the large blocks that went back, also of
    // a span that keeps a part of its pages.
    ::foundation::core::ByteCount returned_bytes{std::size_t{0}};
    // The free granules of 64 KiB of the large blocks whose frames went back, and the ones
    // that the kernel refused (the purge of foundation/alloc/LargeBlocks.h).
    ::foundation::core::ElementCount purged_granules{std::size_t{0}};
    ::foundation::core::ElementCount refused_granules{std::size_t{0}};
    // The free pages of heaps at rest whose frames the kernel can take now (the visits of
    // foundation/alloc/HeapState.h).
    ::foundation::core::ElementCount offered_pages{std::size_t{0}};
};

// The sum of two censuses, such as of the steps of one generation.  The
// counts of a window stay far below the range of a count, so no sum wraps.
[[nodiscard]] constexpr PurgeCensus add_census(PurgeCensus total, PurgeCensus more) noexcept {
    return PurgeCensus{
        .purged_chunks = ::foundation::core::ElementCount{total.purged_chunks.raw() + more.purged_chunks.raw()},
        .runs = ::foundation::core::ElementCount{total.runs.raw() + more.runs.raw()},
        .refused_runs = ::foundation::core::ElementCount{total.refused_runs.raw() + more.refused_runs.raw()},
        .refused_chunks = ::foundation::core::ElementCount{total.refused_chunks.raw() + more.refused_chunks.raw()},
        .deferred_chunks = ::foundation::core::ElementCount{total.deferred_chunks.raw() + more.deferred_chunks.raw()},
        .purged_spans = ::foundation::core::ElementCount{total.purged_spans.raw() + more.purged_spans.raw()},
        .refused_spans = ::foundation::core::ElementCount{total.refused_spans.raw() + more.refused_spans.raw()},
        .returned_bytes = ::foundation::core::ByteCount{total.returned_bytes.raw() + more.returned_bytes.raw()},
        .purged_granules = ::foundation::core::ElementCount{total.purged_granules.raw() + more.purged_granules.raw()},
        .refused_granules =
            ::foundation::core::ElementCount{total.refused_granules.raw() + more.refused_granules.raw()},
        .offered_pages = ::foundation::core::ElementCount{total.offered_pages.raw() + more.offered_pages.raw()},
    };
}

// The progress of one step of a purge (the purge).
enum class PurgeProgress : std::uint8_t {
    // No chunk of the older generation was left at the end of the step, so the
    // step flipped the epoch.
    flipped,
    // The step spent its bound, and the rest of the older generation waits for
    // the next step.  The epoch did not flip.
    carried,
};

// The census of one step of a purge and its progress (the purge).
struct PurgeStep final {
    PurgeCensus census{};
    PurgeProgress progress{PurgeProgress::carried};
    // True for a step of the host that flipped, when a heap found a page that is due after this flip.  So
    // the purger can expect a full box soon (foundation/alloc/RunBox.h).
    bool has_due_pages = false;
};

// The shortage of memory of the process, in pages of 4 KiB: what the memory helper found at its last look (scarce memory
// of fixy/os/MemoryHelper.h), and what the purge of the host gave since then.  With no shortage, no step of the purge
// visits a heap at rest (the visits of foundation/alloc/HeapState.h): an offer would bring nothing, and the thread that
// uses the page again would pay for it.  The ready pages are no shortage, and a door of their own offers them
// (offer_ready_ of HostChunkPurge).  A process with no helper has no shortage, and the child hook of a fork ends the one
// of the parent.
//
// The pages that the heaps at rest gave before the look count as free only up to the count of the kernel, because the
// kernel can have taken some of them (the offered pages of fixy/os/Cgroup.h).  The pages of free spans and free chunks
// that went back since the look left the use of the process, so each of them is one page less to offer.
class MemoryShortage final {
public:
    constexpr MemoryShortage() noexcept = default;
    MemoryShortage(MemoryShortage const&) = delete("the process has one shortage, which two threads reach in place");
    MemoryShortage& operator=(MemoryShortage const&) = delete("the process has one shortage");

    // The answer of a look: the pages that are missing when each offered page counts as used, and the offered pages
    // that the kernel counts.  Only the memory helper calls it.
    void note_look(std::uint64_t missing, std::uint64_t listed) noexcept {
        listed_.store_release(listed);
        offered_since_look_.store_release(0);
        returned_since_look_.store_release(0);
        left_.store_release(missing);
        missing_.store_release(missing);
    }

    // The purge gave so many bytes of free spans or of free chunks back.  Only the purger calls it.
    void note_returned(::foundation::core::ByteCount bytes) noexcept {
        if (is_over() || bytes.raw() == 0) return;
        std::uint64_t const pages = bytes.raw() / 4096;
        static_cast<void>(returned_since_look_.fetch_add_acq_rel(pages));
        note_left(::foundation::core::saturating_sub(left_.load_acquire(), pages));
    }

    // The purge offered so many pages.  Only the purger calls it.  A look at the same time can lose the count, and then
    // the purge offers these pages of a second heap too.
    void note_offered(std::uint64_t pages) noexcept { static_cast<void>(offered_since_look_.fetch_add_acq_rel(pages)); }

    [[nodiscard]] bool is_over() const noexcept { return missing_.load_acquire() == 0; }

    // The purge visited each heap at rest that it wanted, and so many pages are still missing.  Only the purger calls
    // it.
    void note_left(std::uint64_t pages) noexcept { left_.store_release(pages); }
    // True when the last step of the purge found no page missing.
    [[nodiscard]] bool is_covered() const noexcept { return left_.load_acquire() == 0; }

    // The pages that are still to offer, when the heaps at rest gave so many.
    [[nodiscard]] std::uint64_t pages_to_offer(std::uint64_t given) const noexcept {
        std::uint64_t const later = offered_since_look_.load_acquire();
        std::uint64_t const before =
            ::foundation::core::min(::foundation::core::saturating_sub(given, later), listed_.load_acquire());
        return ::foundation::core::saturating_sub(missing_.load_acquire(),
                                                  before + later + returned_since_look_.load_acquire());
    }

private:
    ::foundation::core::Atomic<std::uint64_t> missing_{std::uint64_t{0}};
    ::foundation::core::Atomic<std::uint64_t> listed_{std::uint64_t{0}};
    ::foundation::core::Atomic<std::uint64_t> offered_since_look_{std::uint64_t{0}};
    ::foundation::core::Atomic<std::uint64_t> returned_since_look_{std::uint64_t{0}};
    ::foundation::core::Atomic<std::uint64_t> left_{std::uint64_t{0}};
};

CRUCIBLE_PROCESS_WIDE inline constinit MemoryShortage process_shortage{};

// What the purger found in the boxes of the heaps (foundation/alloc/RunBox.h).
enum class BoxService : std::uint8_t {
    // No box had a run, and the purger made no call.
    found_none,
    // One call gave the pages of each box back.
    served_each,
    // No box waits any more, and a box of this look came from a page step that goes on.  So the next box of
    // that heap comes soon.
    step_goes_on,
    // One call gave the pages of some boxes back, and the others wait for the next one.
    has_rest,
};

// Who hears of a flip of the host purge (the look).
enum class FlipNews : std::uint8_t {
    // The two sources and each heap.  A heap then gives its free pages back too.
    heaps_too,
    // The sources of the chunks and of the spans.  No thread of the program does more work.
    sources_only,
};

// Which free pages of a heap at rest a visit offers (the visits of foundation/alloc/HeapState.h).
enum class VisitReach : std::uint8_t {
    // Each one, for a program whose memory runs out.
    whole_heap,
    // The ones behind the lower half of its chunks, for the pages that stand ready before a hit of a limit.
    upper_half,
};

// The words of a chunk source that its chunks at rest share (the chunks at
// rest).  Each thread reads them, and only the purger writes them.
class RestWords final {
public:
    constexpr RestWords() noexcept = default;
    RestWords(RestWords const&) = delete("the words are one pair for a source, which many threads reach in place");
    RestWords& operator=(RestWords const&) = delete("the words are one pair for a source");

    // The count of the flips, modulo 2^32.  Its parity names the dirty entries of a
    // release.  Two reads that differ have a flip between them.
    [[nodiscard]] std::uint32_t epoch() const noexcept { return epoch_.load_acquire(); }

    // True while a step of the process runs.  The process is a word that is not zero and
    // that a child of a fork does not share with its parent.
    [[nodiscard]] bool has_step_of(std::uint64_t process) const noexcept { return step_.load_acquire() == process; }

    // Starts a step of the process, or is false when one runs.  A step of a different
    // process is one that a fork stopped, and the new step takes its place.
    [[nodiscard]] bool try_begin_step(std::uint64_t process) noexcept {
        return step_.exchange_acq_rel(process) != process;
    }
    void end_step() noexcept { step_.store_release(0); }

    // Raises the epoch, so each dirty chunk is an aged one (the flip).
    void flip() noexcept { static_cast<void>(epoch_.fetch_add_acq_rel(1)); }

    // The count of the news that the heaps hear of, modulo 2^32: the asked flips and the periods (the look).  A
    // heap reads this count and never the epoch.
    [[nodiscard]] std::uint32_t told_epoch() const noexcept { return told_epoch_.load_acquire(); }
    // Counts one more of the news, which the purger tells the heaps next, and gives the count.  The purger is
    // the one writer.
    [[nodiscard]] std::uint32_t raise_told_epoch() noexcept {
        static_cast<void>(told_epoch_.fetch_add_acq_rel(1));
        return told_epoch();
    }
    // Counts 2^30 of the news at one time, for a test.  The word of the look is the same after them, because it
    // holds the count modulo 2^30 (the look).
    void pass_told_turn() noexcept { static_cast<void>(told_epoch_.fetch_add_acq_rel(std::uint32_t{1} << 30)); }

    // The count of the asked flips, modulo 2^32: the news after which each heap starts a page step.
    [[nodiscard]] std::uint32_t asked_epoch() const noexcept { return asked_epoch_.load_acquire(); }
    // Counts an asked flip, and gives the count.  The purger calls it before raise_told_epoch, so a heap that
    // heard of the flip finds it here.
    [[nodiscard]] std::uint32_t raise_asked_epoch() noexcept {
        static_cast<void>(asked_epoch_.fetch_add_acq_rel(1));
        return asked_epoch();
    }

    // True when the two counts that the heaps read share one cache line, and when neither the epoch nor the word of the
    // step is in it.
    [[nodiscard]] static consteval bool keeps_counts_of_heaps_apart() noexcept {
        constexpr std::size_t line = offsetof(RestWords, told_epoch_) / 64;
        return offsetof(RestWords, asked_epoch_) / 64 == line && offsetof(RestWords, epoch_) / 64 != line
            && offsetof(RestWords, step_) / 64 != line && alignof(RestWords) == 64;
    }

private:
    // The counts that the slow paths of each heap read.  The purger writes the epoch at each flip of the sources and the
    // word of the step two times in each step.  In one line with them, each such write would cost the next slow path of
    // each core a cache miss.
    alignas(64)::foundation::core::Atomic<std::uint32_t> told_epoch_{0};
    ::foundation::core::Atomic<std::uint32_t> asked_epoch_{0};
    std::uint8_t padding_of_counts_[56]{};
    // A release and a take of a chunk read the epoch and not the word of the step.
    ::foundation::core::Atomic<std::uint32_t> epoch_{0};
    std::uint8_t padding_of_epoch_[60]{};
    ::foundation::core::Atomic<std::uint64_t> step_{0};
    std::uint8_t last_padding_[56]{};
};

// The live word of the look that a heap saw last: the count of the flips modulo 2^30 (the
// look).  Each constructor gives a live word.  So a heap cannot keep a wiped word as seen, and
// a child cannot pass over its repair.
class SeenLook final {
public:
    // The word of a source that never flipped.
    constexpr SeenLook() noexcept = default;
    constexpr explicit SeenLook(std::uint32_t epoch) noexcept : word_{(epoch << 2) | kLive} {}
    // A user-provided copy, so no bit_cast makes a seen word from a number.
    constexpr SeenLook(SeenLook const& other) noexcept : word_{other.word_} {}
    constexpr SeenLook& operator=(SeenLook const& other) noexcept {
        word_ = other.word_;
        return *this;
    }

private:
    friend class LookWord;
    static constexpr std::uint32_t kLive = 1;

    std::uint32_t word_ = kLive;
};

// The word of the look.  A child of a fork reads it as wiped, the zero bytes of a page of
// MADV_WIPEONFORK.
class LookWord final {
public:
    // The wiped word.
    constexpr LookWord() noexcept = default;
    constexpr explicit LookWord(SeenLook const& seen) noexcept : word_{seen.word_} {}
    // The word while a thread of the process repairs it.
    [[nodiscard]] static constexpr LookWord repairing() noexcept {
        LookWord word{};
        word.word_ = kRepairing;
        return word;
    }

    // The live word, or none for a wiped word and for a repair in progress.
    [[nodiscard]] constexpr ::foundation::core::Option<SeenLook> live() const noexcept {
        if ((word_ & kPhase) != SeenLook::kLive) return ::foundation::core::none;
        return ::foundation::core::some(SeenLook{word_ >> 2});
    }

    [[nodiscard]] friend constexpr bool operator==(LookWord left, LookWord right) noexcept = default;

private:
    static constexpr std::uint32_t kRepairing = 2;
    static constexpr std::uint32_t kPhase = 3;

    std::uint32_t word_ = 0;
};

// The present word of the look.  A thread that reads a live word sees each write of the repair
// before it.  Complexity: one acquire load.
[[nodiscard]] inline LookWord read_look(::foundation::core::Atomic<LookWord> const& word) noexcept {
    return word.load_acquire();
}

// True when no fork and no flip came between the word that the heap saw last and the present one.
[[nodiscard]] constexpr bool has_seen(LookWord now, SeenLook const& seen) noexcept { return now == LookWord{seen}; }

// Starts the repair of a wiped word, or is false when the word is live or another thread
// repairs it.  The caller of a repair that it started ends it with end_repair.
[[nodiscard]] inline bool try_begin_repair(::foundation::core::Atomic<LookWord>& word) noexcept {
    return word.cas_acq_rel(LookWord{}, LookWord::repairing()).is_ok();
}

// Makes the word live at the epoch of the source.  A thread that then sees the word also sees
// each write of the repair.
inline void end_repair(::foundation::core::Atomic<LookWord>& word, std::uint32_t epoch) noexcept {
    word.store_release(LookWord{SeenLook{epoch}});
}

// Tells the heaps the epoch of a flip that is through, or is false while a thread of the
// process repairs the word.  The purger then waits for the live word and tells the flip again,
// because a repair can give the epoch before the flip.
//
// The purger makes no repair, because the repair keeps the heap of its own thread alone, and
// the purger can have none.  It swaps a wiped word for itself.  The swap that starts the repair
// reads the word of this swap, so the end of the repair gives the epoch of the flip.
// Complexity: one load and one compare-and-swap.
[[nodiscard]] inline bool try_tell_flip(::foundation::core::Atomic<LookWord>& word, std::uint32_t epoch) noexcept {
    LookWord const seen = word.load_acquire();
    if (seen == LookWord::repairing()) return false;
    LookWord const told = seen.live().is_some() ? LookWord{SeenLook{epoch}} : LookWord{};
    return word.cas_acq_rel(seen, told).is_ok();
}

// The steps on the record of one chunk for the functions below (the chunks at rest).
// A chunk source gives its own record, and a model gives a small one.  Each function
// takes the entry of the same chunk beside it.
template <class Chunk>
concept RestingChunk = requires(Chunk const& chunk, std::uint32_t epoch) {
    // The state of the record, each with one acquire load.
    { chunk.is_dirty() } noexcept -> std::same_as<bool>;
    { chunk.is_purged() } noexcept -> std::same_as<bool>;
    // The stamp of the epoch and the edge from owned to dirty.
    { chunk.become_dirty(epoch) } noexcept;
    // The edge from dirty to purged, which is the last access to the record.
    { chunk.become_purged() } noexcept;
    // The stamp of the epoch and one more refusal.
    { chunk.note_refusal(epoch) } noexcept;
    // True while the back-off of an earlier refusal runs.
    { chunk.is_backing_off(epoch) } noexcept -> std::same_as<bool>;
};

// The entry of a chunk that goes dirty in the epoch.  The entry of the next epoch is the
// one of the aged chunks.
[[nodiscard]] constexpr ChunkOwner dirty_entry_of(std::uint32_t epoch) noexcept {
    return (epoch & 1U) == 0 ? ChunkOwner::dirty_even : ChunkOwner::dirty_odd;
}

// Releases a chunk that its owner emptied.  The purge can have it from the store on, so the
// record is whole before it.  The caller pushes the chunk after that.
template <RestingChunk Chunk>
void rest_chunk(::foundation::core::Atomic<ChunkOwner>& entry, Chunk const& chunk, std::uint32_t epoch) noexcept {
    chunk.become_dirty(epoch);
    entry.store_release(dirty_entry_of(epoch));
}

// What a take got: a chunk whose pages can hold old bytes, or a purged one.
enum class RestKind : std::uint8_t {
    dirty,
    purged,
};

// Takes a chunk that the caller popped, or none while a step of the process has it.  The caller
// of a chunk that it got starts its new life.  Complexity: one load and one compare-and-swap
// for a dirty chunk, and some loads for each other one.  A further turn needs a step that
// changed the chunk since the last one.
template <RestingChunk Chunk>
[[nodiscard]] ::foundation::core::Option<RestKind> try_take_rest(::foundation::core::Atomic<ChunkOwner>& entry,
                                                                 Chunk const& chunk, RestWords const& words,
                                                                 std::uint64_t process) noexcept {
    for (;;) {
        // The epoch comes before the first read of the entry.  A read after it could give the epoch
        // of a pass that has the chunk already.
        std::uint32_t const epoch = words.epoch();
        ChunkOwner const seen = entry.load_acquire();
        if (seen != ChunkOwner::none) {
            if (entry.cas_acq_rel(seen, ChunkOwner::none).is_ok()) return ::foundation::core::some(RestKind::dirty);
            continue;
        }
        if (chunk.is_purged()) return ::foundation::core::some(RestKind::purged);
        if (words.has_step_of(process)) return ::foundation::core::none;
        // The chunk left its step since the reads above, or a fork stopped the step.
        if (entry.load_acquire() == ChunkOwner::none && chunk.is_dirty() && words.epoch() == epoch) {
            return ::foundation::core::some(RestKind::dirty);
        }
    }
}

// How the purge of one chunk began.
enum class PurgeStart : std::uint8_t {
    // The chunk is not aged, or a take has it.
    not_aged,
    // The chunk is dirty again, because the back-off of an earlier refusal runs.
    backs_off,
    // The caller has the chunk, and it calls end_purge after the decommit.
    started,
};

template <RestingChunk Chunk>
[[nodiscard]] PurgeStart try_start_purge(::foundation::core::Atomic<ChunkOwner>& entry, Chunk const& chunk,
                                         std::uint32_t epoch) noexcept {
    // The usual entry is not aged, and one load tells it.
    ChunkOwner const aged = dirty_entry_of(epoch + 1);
    if (entry.load_acquire() != aged) return PurgeStart::not_aged;
    if (entry.cas_acq_rel(aged, ChunkOwner::none).is_err()) return PurgeStart::not_aged;
    if (!chunk.is_backing_off(epoch)) return PurgeStart::started;
    entry.store_release(dirty_entry_of(epoch));
    return PurgeStart::backs_off;
}

// Ends the purge of a chunk whose decommit the kernel took or refused.  A take can have the chunk
// from the last step on.
template <RestingChunk Chunk>
void end_purge(::foundation::core::Atomic<ChunkOwner>& entry, Chunk const& chunk, std::uint32_t epoch,
               bool is_returned) noexcept {
    if (is_returned) {
        chunk.become_purged();
        return;
    }
    chunk.note_refusal(epoch);
    entry.store_release(dirty_entry_of(epoch));
}

// The role of the one purger of a chunk source (the purge).
struct ChunkSourcePurge final {};

// The proof of the one purger of a chunk source that Owner holds (the
// purge).  Only Owner makes one, and its own types keep one purger of the
// source: the purger of the host source of fixy/os/ChunkPurger.h holds the
// singleton claim of its tag, and a test makes it for a source of its own.
// A proof does not copy or move, so no holder keeps it past the call that
// the owner made it for (foundation/SoleWriterProof.h).
template <class Owner>
using ChunkPurgeWriter = ::foundation::SoleWriterProof<Owner, ChunkSourcePurge>;

// The role of the one purger of a span source, and its proof, by the same rule
// (the purge of foundation/alloc/Spans.h).
struct SpanSourcePurge final {};
template <class Owner>
using SpanPurgeWriter = ::foundation::SoleWriterProof<Owner, SpanSourcePurge>;

// The door of the one purger of the host to the purge of the host source
// (the purge of the host of foundation/alloc/Root.h).  HostChunkPurge
// befriends it.  Its one definition is in fixy/os/ChunkPurger.h, which the
// home row of utils/rule-table.txt names, and it reaches the purge only for
// the purger of that header, which holds the singleton claim of the purger of
// the process.
class HostChunkPurgeDoor;

namespace detail {

// The testing door of the root (foundation/heap/RootTesting.h).  It takes a
// step only in a process with no ready root, where a step purges nothing, so
// it is no second purger of the host.
class RootTestingDoor;

}  // namespace detail

// The purge of the host source of the root (the purge of the host).  Its one
// member is private.  Of its two friends, only HostChunkPurgeDoor reaches a
// step that purges, so no other code purges the host source: the root gives
// the source out to no caller.  No object of the class exists.
class HostChunkPurge final : ::foundation::NoObject<HostChunkPurge> {
    friend class HostChunkPurgeDoor;
    friend class detail::RootTestingDoor;

    // One step of the purge of the large blocks of the process (purge_old of
    // foundation/alloc/LargeBlocks.h), and then of its free spans (purge_older of
    // foundation/alloc/Spans.h).  When the two have nothing more for this period, the
    // same call takes one step of the purge of the older dirty generation of the
    // host source (purge_step of foundation/alloc/Window.h).  The three flip
    // together.  This class makes the proof of their one purger.  In a process
    // whose root is not ready, the step makes no root: it finds no chunk and no
    // span, and its progress is flipped (src/foundation/alloc/Root.cpp).
    // A flip goes to the ones that news names.
    // Complexity: one step of each purge, so at most kLargePurgeGranules granules of large
    // blocks, kSpanPurgeBytesPerStep bytes of spans and kChunkPurgeBytesPerStep bytes
    // of chunks.
    [[nodiscard]] static PurgeStep step_(FlipNews news) noexcept;

    // Offers so many pages of the upper halves of heaps at rest, which then stand ready for a hit of a limit (the
    // visits of foundation/alloc/HeapState.h).  It takes no chunk and no span, flips nothing and changes no shortage.
    // The progress is carried while another heap can give more.  Complexity: the visits of one step.
    [[nodiscard]] static PurgeStep offer_ready_(::foundation::core::ElementCount pages) noexcept;

    // Tells each heap that a period passed, with no flip and no page step (the look).  The heaps at rest are
    // then the ones whose threads had no slow path for some periods (the visits of
    // foundation/alloc/HeapState.h).  Complexity: one compare-and-swap, and the rest of a repair of a child.
    static void tell_period_() noexcept;

    // Gives the pages of the boxes of some heaps back with one call, and opens the chain of the
    // boxes for the heaps (foundation/alloc/RunBox.h).  A heap waits for a page of its box while the
    // call runs, so the purger does no other work between the start and the end of it.  In a child
    // of a fork that nobody repaired yet, it touches no box.  Complexity: at most kBoxCallPages
    // pages.
    [[nodiscard]] static BoxService serve_boxes_() noexcept;
    // Closes the chain, and leaves each box of it to its heap.  A purger that opened the chain calls
    // it at its end.  Complexity: O(n) for n boxes, and no call of the kernel.
    static void close_boxes_() noexcept;
};

}  // namespace foundation::alloc
