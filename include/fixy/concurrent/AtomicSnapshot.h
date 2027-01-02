#pragma once

// Single-writer many-reader snapshot publisher, a seqlock.  One writer
// publishes T, any number of readers observe a consistent T without
// locking.  A later write overwrites an earlier one, so there is no
// per-write delivery guarantee, which fits traffic where only the
// latest value matters.
//
// The one writer is in the type.  AtomicSnapshot<T, Writer> takes a
// SoleWriterProof<Owner, Role> of foundation/SoleWriterProof.h as its
// writer, as the cell of an owner of foundation/core/Atomic.h does.  Only
// Owner makes the proof, and the proof lives for one call of Owner, so each
// publish comes from the code of Owner.  Owner keeps one writer by its own
// types, such as a linear handle that holds the writer permission and the
// claim of its role, and its comment states how.  So a publish takes no
// locked step, and it makes no run-time test for a second writer.  Several
// writers need a CAS on the sequence counter, and that is a different
// primitive with worse reader latency.
//
// A write brackets its bytes between two increments of the counter, so
// an odd counter means a write is in flight.  A reader samples the
// counter, copies the bytes, and samples again, keeping the copy only
// when the two samples agree.
//
// The payload lives in 64-bit words, and each access to a shared word
// is an atomic operation: a release store in the writer and an acquire
// load in the reader.  A copy that a write overlaps is then a word mix
// of two epochs and no data race, and the retry discards it before the
// caller can see it.  ThreadSanitizer sees the atomic operations, so it
// needs no suppression, and it still reports a race on the value that
// a caller gives to publish.
//
// A reader holds the words of its copy in registers.  After the second
// sample it writes them over the bytes of a new T in the place of the
// result, which is the object of the caller or the storage of an Option.
// A copy of the bytes of one T into another T gives the same value, because
// T is trivially copyable.  No buffer stands between the words and the T:
// a wide copy out of a buffer of narrow stores waits until each store is in
// the cache (foundation/core/ByteWord.h).
//
// The object is pinned because a reader can be holding the address of
// the sequence counter at any moment.
//
// SnapshotValue also requires ImplicitLifetimeThroughout, because a read
// makes a T from bytes, and no read can make a proof or another class that
// refuses a start over bytes.

#include <fixy/Core.h>
#include <fixy/Mutation.h>

#include <foundation/Lifetime.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/ByteWord.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/DozeRight.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/WaitEngine.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

// The claim the snapshot makes that no lattice grades.
// foundation/diag/RowHash.h folds the identity, so the carrier takes a
// cache slot of its own rather than the zero a bare payload has.
namespace fixy::row_discipline {
struct atomic_snapshot;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

// The size cap is a soft one.  A wider payload widens the writer's
// copy, and reader retries climb with it.  A payload past the cap
// belongs in a different primitive, such as a double-buffered pointer
// swap.

template <typename T>
concept SnapshotValue = ::foundation::core::CopyElement<T> && sizeof(T) <= 256 && sizeof(T) > 0
                     && ::foundation::lifetime::ImplicitLifetimeThroughout<T>;

// A payload that a snapshot can give with no publish.  An empty snapshot holds zero
// bytes, so T{} is zero bytes, and these bytes name a value in each part of T: a
// closed enumeration with no enumerator of the value 0 has none.  The concept gives
// no for a payload that is a nested class of the holder of the snapshot, because T{}
// is not known before the holder is complete.  It also gives no for a payload whose
// default constructor is not constexpr.
template <typename T>
concept EmptySnapshotValue =
    ::foundation::lifetime::ValueInitIsZeroBytes<T> && ::foundation::core::detail::names_zero_throughout_at(^^T);

// The reason of the refused twin of each constructor that takes no first value.
#define CRUCIBLE_EMPTY_SNAPSHOT_REFUSAL                                                                             \
    "with no first value, the first reader gets zero bytes, and nothing shows here that they are a value of the "   \
    "payload: T{} can be a different value, or have a constructor that is not constexpr, an enumeration can name "  \
    "no zero, or the payload can be a nested class of a class that is not complete.  Give the constructor a first " \
    "value"

// The writer of a snapshot: the proof of the one writer, which only its owner
// makes (foundation/SoleWriterProof.h).
template <typename Writer>
concept SnapshotWriter = ::fixy::SoleWriterCounter<Writer>;

// A snapshot is a cell of its payload: publish takes a value from the thread
// of the writer, and each load gives a copy of it to the thread of a reader.
// It holds the value in atomic words, with no member of the type of the
// payload, so the class states payload_cell{} of foundation/Transfer.h.  Each
// walk by type then reads the payload type in place of the words, and the
// snapshot holds each property of that header exactly when its payload is
// Sendable.  The const doors (load, try_load and version) only read atomic
// words, so two threads share a snapshot through a reference to const.  The
// one door that writes, publish, is no const member, and it takes the proof
// of the one writer.
template <SnapshotValue T, SnapshotWriter Writer>
class[[= ::foundation::transfer::payload_cell{}]] AtomicSnapshot
    : public ::foundation::Pinned<AtomicSnapshot<T, Writer>> {
public:
    using value_type = T;
    using writer_type = Writer;
    using row_discipline = ::fixy::row_discipline::atomic_snapshot;
    using row_payload = T;

    // An empty snapshot.  A load before the first publish gives its zero bytes as a
    // value (EmptySnapshotValue).
    AtomicSnapshot() noexcept
        requires EmptySnapshotValue<T>
    = default;
    AtomicSnapshot()
        requires(!EmptySnapshotValue<T>)
    = delete("AtomicSnapshot: " CRUCIBLE_EMPTY_SNAPSHOT_REFUSAL);

    // No other thread holds this address while the constructor runs, so the
    // counter starts at the count of one publish, and the write of the words
    // needs no bracket.  The counter never moves back: a snapshot has no
    // reset.
    explicit AtomicSnapshot(const T& initial) noexcept : seq_{std::uint64_t{2}} {
        write_words_(initial, word_indices_{});
    }

    // The publish of the one writer, the holder of the proof.  The writer
    // reads the counter that it stored itself, so the read needs no order,
    // and each store is a plain release store with no locked instruction.
    // The counter goes up by 2 for each publish, so it never wraps at this
    // width.
    //
    // A word must not become visible before the odd counter does, or a
    // reader reads an in-flight word while the counter still reads even.
    // Both of its samples agree, so the retry never fires and the torn
    // read is returned.  Each word store is a release store, so the
    // odd counter before it becomes visible first.  The release pairs with
    // the acquire load of the word in the reader (Boehm, "Can seqlocks get
    // along with programming language memory models?", 2012).  The last
    // store is a release store too, so each word store becomes visible
    // before the even counter.  On x86 a release store and an acquire load
    // are plain moves.
    //
    // A writer that stops between the two counter stores would leave the
    // counter odd, and each reader would spin.  The body calls nothing
    // between them, and a fatal ends the process with its readers.
    void publish(Writer const& proof, const T& value) noexcept {
        const std::uint64_t even = seq_.load_owned(proof);
        seq_.store_release(proof, even + 1);
        write_words_(value, word_indices_{});
        seq_.store_release(proof, even + 2);
    }

    // Waits until it observes a coherent snapshot.
    //
    // The wait has no exit while a write is in flight: a writer that stops
    // inside publish leaves the counter odd, and the reader waits with no
    // end.  A write takes some nanoseconds, so a reader that waits longer than the
    // default spin has a writer that lost its core, and it sleeps between two reads
    // (long back-off of foundation/os/WaitEngine.h).
    // A wait with no exit carries Div (foundation/effects/Effect.h), and the
    // thread posts its outbox before each sleep.  So the load takes the context of
    // the caller, and the context owns Div and Alloc (foundation/effects/DozeRight.h).
    // The context of the hot path owns no atom.  try_load is the read with no
    // wait.
    //
    // The first copy runs in the load.  A first read that finds a write in
    // flight, and a copy that a write tore, go to load_after_a_wait_, a cold
    // function, whose reads of an odd counter back off and count each sign
    // of a lost core (back_off_until of foundation/os/WaitEngine.h).  So a
    // load whose first copy holds reads no counter of the core, and it keeps
    // the frame of a load with no wait.
    //
    // Acquire loads on the counter alone would not be enough.  Acquire
    // is one-way downward, so a plain copy could sink below the second
    // counter load.  The reader would then compare a stale pair while
    // reading fresh and possibly torn words.  Each word load is an
    // acquire load, so the second counter load cannot move before it, and
    // the copy is bracketed on both sides.
    template <::foundation::effects::CtxMayDoze Ctx>
    [[nodiscard]] T load(Ctx const& ctx) const noexcept {
        const std::uint64_t pre = seq_.load_acquire();
        if ((pre & 1u) != 0u) [[unlikely]] {
            return load_after_a_wait_(
                ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx));
        }
        ReadWords const words = read_words_(word_indices_{});
        if (seq_.load_acquire() != pre) [[unlikely]] {
            return load_after_a_wait_(
                ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx));
        }
        return words;
    }

    // Never blocks.  A write in flight and a torn read both give no
    // value, which suits best-effort instrumentation.
    [[nodiscard]] ::fixy::Option<T> try_load() const noexcept {
        const std::uint64_t pre = seq_.load_acquire();
        if ((pre & 1u) != 0u) [[unlikely]] {
            return ::fixy::none;
        }

        // The acquire word loads bracket the copy, as in load.
        ReadWords const words = read_words_(word_indices_{});

        const std::uint64_t post = seq_.load_acquire();
        if (pre != post) [[unlikely]] {
            return ::fixy::none;
        }
        return ::fixy::Option<T>::some(words);
    }

    // Counts completed publishes, and never wraps at this width.  A
    // caller that caches the value can tell whether anything changed
    // since it last looked.
    [[nodiscard]] std::uint64_t version() const noexcept { return seq_.load_acquire() >> 1; }

private:
    static constexpr std::size_t kWordBytes = sizeof(std::uint64_t);
    // The words of the payload.  The last word holds the tail of T, and its other bytes stay zero.
    static constexpr std::size_t kWords = ::fixy::div_ceil(sizeof(T), kWordBytes);

    // One index for each word.  A fold over the indices gives one access for each word with no
    // loop.  A loop of word accesses stays a loop in a Release build, because GCC does not unroll
    // it, and each turn then costs a compare and a branch.
    using word_indices_ = std::make_index_sequence<kWords>;

    // The load after a first read that found a write in flight, or after a
    // copy that a write tore (the load).  The reads of an odd counter back
    // off and count each sign of a lost core for SpinSite::snapshot_read.
    // Each copy is the copy of try_load, so the wait holds no buffer of its
    // own.  A copy that finds a write in flight or that a write tore takes
    // one pause before the next read.  The tag is for the post of the outbox
    // before a sleep.
    [[nodiscard]] CRUCIBLE_COLD T load_after_a_wait_(::foundation::effects::cap::Alloc alloc) const noexcept {
        ::foundation::os::BackOffTurns backoff = ::foundation::os::BackOffTurns::first();
        auto const is_even = [this]() noexcept { return (seq_.load_acquire() & 1u) == 0u; };
        // The progress of the wait: each write changes the sequence.
        auto const sequence = [this]() noexcept { return seq_.load_acquire(); };
        auto const before_sleep = [alloc]() noexcept { return ::foundation::alloc::flush_thread_outbox(alloc); };
        for (;;) {
            ::foundation::os::WaitEngine::back_off_until(::foundation::os::SpinSite::snapshot_read, backoff, is_even,
                                                         sequence, before_sleep);
            ::fixy::Option<T> copy = try_load();
            if (copy.is_some()) return std::move(copy).expect("a copy that try_load gives holds a value");
            CRUCIBLE_SPIN_PAUSE;
        }
    }

    // The bytes of T that one word holds: kWordBytes, or the tail in the last word.
    [[nodiscard]] static constexpr std::size_t bytes_of_word_(std::size_t word_index) noexcept {
        const std::size_t offset = word_index * kWordBytes;
        return sizeof(T) - offset < kWordBytes ? sizeof(T) - offset : kWordBytes;
    }

    // Read one word of a value, and store it with a release store.  The tail of a value whose
    // size is no multiple of a word goes through registers, because a copy into a local word
    // makes the read of that word wait for the stores of the copy (foundation/core/ByteWord.h).
    template <std::size_t WordIndex>
    CRUCIBLE_INLINE void store_word_(const std::byte* source) noexcept {
        constexpr std::size_t bytes = bytes_of_word_(WordIndex);
        std::uint64_t const word = ::foundation::core::detail::load_low_bytes_<bytes>(source + WordIndex * kWordBytes);
        // Each word is an Atomic, so the writer and the readers use it at the same time.
        words_.with_element(
            ::foundation::core::index<WordIndex>(),
            [word](::foundation::core::Atomic<std::uint64_t>& cell) noexcept { cell.store_release(word); });
    }

    // The words of one read of the payload.  Its conversion to T builds the payload in the place of
    // the result, so a return of the words and Option::some of them make no second copy.
    class ReadWords final {
        ::foundation::core::FixedArray<std::uint64_t, kWords> words_{};

        // Store the bytes of T that one word holds.
        template <std::size_t WordIndex>
        CRUCIBLE_INLINE void store_bytes_(std::byte* destination) const noexcept {
            constexpr std::size_t bytes = bytes_of_word_(WordIndex);
            ::foundation::core::detail::store_low_bytes_<bytes>(
                destination + WordIndex * kWordBytes,
                ::fixy::wrapping_narrow<::foundation::core::word_of_bytes_t<bytes>>(
                    words_.at(::foundation::core::index<WordIndex>())));
        }

        template <std::size_t... WordIndex>
        CRUCIBLE_INLINE void store_value_(std::byte* destination, std::index_sequence<WordIndex...>) const noexcept {
            (store_bytes_<WordIndex>(destination), ...);
        }

    public:
        template <std::same_as<std::uint64_t>... Word>
        CRUCIBLE_INLINE explicit ReadWords(Word... word) noexcept : words_{word...} {}

        // The payload that a publish stored.  The value starts as zero bytes, and the words replace
        // each byte of it.
        CRUCIBLE_INLINE operator T() const noexcept {
            T value = __builtin_bit_cast(T, ::foundation::lifetime::detail::ByteImage<sizeof(T)>{});
            store_value_(static_cast<std::byte*>(static_cast<void*>(__builtin_addressof(value))), word_indices_{});
            return value;
        }
    };

    // Store each word of a value with a release store.  The read of the value is a plain read.
    // Complexity: one store for each word, at most 32.
    template <std::size_t... WordIndex>
    CRUCIBLE_INLINE void write_words_(const T& value, std::index_sequence<WordIndex...>) noexcept {
        const auto* const source = static_cast<const std::byte*>(static_cast<const void*>(&value));
        (store_word_<WordIndex>(source), ...);
    }

    // Load each word with an acquire load.  The braces give the loads their order.
    // Complexity: one load for each word, at most 32.
    template <std::size_t... WordIndex>
    [[nodiscard]] CRUCIBLE_INLINE ReadWords read_words_(std::index_sequence<WordIndex...>) const noexcept {
        return ReadWords{words_.at(::foundation::core::index<WordIndex>()).load_acquire()...};
    }

    // Every thread reads the counter, and the writer writes both it and
    // the payload.  Each takes a cache line of its own so a publish
    // does not invalidate the other's line.  The payload words come
    // first, so their address is the address of the snapshot, and the
    // word accesses need no separate address computation.
    alignas(64)::foundation::core::FixedArray<::foundation::core::Atomic<std::uint64_t>, kWords> words_{};

    // The counter of the one writer: the cell of an owner of
    // foundation/core/Atomic.h, which the proof of the writer writes.
    alignas(64)::foundation::core::Atomic<std::uint64_t, Writer> seq_{};
};

}  // namespace fixy::concurrent
