#pragma once

// The memory of the search of IterationDetector: the prefix fingerprints of the
// held ops, and the table that maps the fingerprint of a window to the newest
// op where an equal window starts.
//
// Both lie in chunks that never move (ChunkQueue of
// foundation/core/ChunkQueue.h).  So one op makes at most one chunk of the
// history and one bucket of the table, and no op copies the history.
//
// The detect stage of the background pipeline is the one writer of both.

#include <cstddef>
#include <cstdint>

#include <fixy/Core.h>
#include <fixy/Refined.h>
#include <foundation/Platform.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/effects/Effect.h>
#include <foundation/reflect/Mix.h>

namespace crucible {

// The history: for each held op the prefix fingerprints that end with it, and
// the link of the window that starts at it.  A position is an absolute index of
// IterationDetector::check(), and the history holds consecutive ops.
//
// An op takes 20 bytes: a polynomial of the keys, a sum of a mix of the keys,
// and the link.  The history holds no key.  The difference of two sums that
// follow each other is the mix of one key, and the mix is one to one
// (foundation/reflect/Mix.h).  So equal differences are equal keys, with no rate
// of error.
class IterationHistory {
public:
    // The keys of a window.
    static constexpr uint32_t K = 5;

    // The most ops that the detector holds.
    static constexpr uint32_t MAX_OPS = uint32_t{1} << 19;

    // The facts of the history as a part that holds ops (foundation/alloc/PlaceFacts.h).  The
    // detector forgets the oldest op before it adds one to MAX_OPS ops, and the chunks grow with the
    // ops.  A content is the row of an op: its two fingerprints and its link.
    using value_type = ::fixy::Record<uint64_t, uint64_t, uint32_t>;
    static constexpr ::fixy::ElementCount most_rows{size_t{MAX_OPS}};
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return ::foundation::alloc::PlaceFacts{
            .places = most_rows,
            .order = ::foundation::alloc::EndOrder::first_in_first_out,
            .when_full = ::foundation::alloc::FullAnswer::grows,
        };
    }

    // A square of P ops ending at window start s needs the keys of
    // [s - 2P, s + K) and the prefix before s - 2P.
    static constexpr uint32_t MAX_PERIOD = (MAX_OPS - K - 1) / 2;

    // The one door into Period is ::fixy::mint_refined<kPeriodBound>(length).
    static constexpr auto kPeriodBound = ::fixy::in_range<K, MAX_PERIOD>;
    using Period = ::fixy::Refined<kPeriodBound, uint32_t>;

    static constexpr uint64_t POLY_BASE = 0x9E3779B97F4A7C15ULL;
    static constexpr uint64_t SUM_SALT = 0xD6E8FEB86659FD93ULL;

    // Adds the op after the newest one, with no link of its window.
    // Complexity: O(1), and one chunk for each CHUNK_OPS ops.
    CRUCIBLE_INLINE void append(::foundation::effects::Alloc alloc, uint64_t key) noexcept {
        newest_poly_ = newest_poly_ * POLY_BASE + key;
        newest_sum_ += ::foundation::reflect::fmix64(key ^ SUM_SALT);
        ops_.append(alloc, newest_poly_, newest_sum_, uint32_t{0});
    }

    // Drops each op before position.  Complexity: one free for each chunk that
    // ends there.
    void drop_before(uint64_t position) noexcept { ops_.drop_before(position); }

    // Drops each op, and starts the positions and the fingerprints again.
    void clear() noexcept {
        ops_.clear();
        newest_poly_ = 0;
        newest_sum_ = 0;
    }

    [[nodiscard]] uint64_t chunk_count() const noexcept { return ops_.chunk_count(); }

    // The link of the window that starts at position: the start of the newest
    // earlier window of its fingerprint plus one, or zero.  The history keeps the
    // distance between the two starts, which is below MAX_OPS.
    [[nodiscard]] CRUCIBLE_INLINE uint64_t earlier_link(uint64_t position) const noexcept {
        const uint32_t distance = ops_.read<LINK>(position);
        return distance == 0 ? 0 : position - distance + 1;
    }

    // The link of the window that starts at position becomes link.
    CRUCIBLE_INLINE void set_earlier_link(uint64_t position, uint64_t link) noexcept {
        const uint64_t distance = link == 0 ? 0 : position + 1 - link;
        ops_.write<LINK>(position, ::fixy::narrow<uint32_t>(distance).expect("two held windows are near"));
    }

    // The fingerprint of the keys before index, for an index whose op before it
    // the history holds.  The search reads four of them for each candidate, so
    // each read is in line in each unit.
    [[nodiscard]] CRUCIBLE_INLINE uint64_t prefix_poly_before(uint64_t index) const noexcept {
        return index == 0 ? 0 : ops_.read<POLY>(index - 1);
    }

    [[nodiscard]] CRUCIBLE_INLINE uint64_t prefix_sum_before(uint64_t index) const noexcept {
        return index == 0 ? 0 : ops_.read<SUM>(index - 1);
    }

    // The fingerprint of the window that starts at start.
    [[nodiscard]] CRUCIBLE_INLINE uint64_t window_fingerprint(uint64_t start) const noexcept {
        return prefix_poly_before(start + K) - prefix_poly_before(start) * power_of_base_(K);
    }

    // The fingerprint of the keys [begin, begin+length), which does not
    // depend on their place in the history.
    [[nodiscard]] CRUCIBLE_INLINE uint64_t fingerprint_of(uint64_t begin, uint64_t length) const noexcept {
        return prefix_poly_before(begin + length) - prefix_poly_before(begin) * power_of_base_(length);
    }

    [[nodiscard]] CRUCIBLE_INLINE uint64_t window_sum(uint64_t begin, uint64_t end) const noexcept {
        return prefix_sum_before(end) - prefix_sum_before(begin);
    }

    // False when keys [left, left+length) differ from keys [right, right+length), for
    // almost every such pair.  The sums come first, because they need no power of the
    // base, and they reject almost every pair with two different sets of keys.  The
    // fingerprints reject almost every pair with one set of keys in two orders.
    // O(log length).
    [[nodiscard]] CRUCIBLE_INLINE bool can_windows_be_equal(uint64_t left, uint64_t right,
                                                            uint64_t length) const noexcept {
        if (window_sum(left, left + length) != window_sum(right, right + length)) return false;
        const uint64_t power = power_of_base_(length);
        const uint64_t left_poly = prefix_poly_before(left + length) - prefix_poly_before(left) * power;
        const uint64_t right_poly = prefix_poly_before(right + length) - prefix_poly_before(right) * power;
        return left_poly == right_poly;
    }

    // True when keys [left, left+length) equal keys [right, right+length).  The
    // compare of the keys makes the answer exact, and it runs O(length) only on a pair
    // that is almost surely equal.
    [[nodiscard]] CRUCIBLE_INLINE bool windows_equal(uint64_t left, uint64_t right, uint64_t length) const noexcept {
        return can_windows_be_equal(left, right, length) && do_keys_match_(left, right, length);
    }

    // True when the op at index has the key of the op one period before it.  The
    // history holds both.  Two keys with one term in the sum are equal, because the
    // mix of a term has an inverse.
    [[nodiscard]] CRUCIBLE_INLINE bool is_repeated(uint64_t index, uint64_t period) const noexcept {
        return window_sum(index, index + 1) == window_sum(index - period, index - period + 1);
    }

    // The begin of the longest run of ops before begin, not before oldest, where each op
    // has the key of the op one period after it.  Complexity: O(the run).
    [[nodiscard]] CRUCIBLE_NOINLINE uint64_t find_first_repeated(uint64_t begin, uint64_t oldest,
                                                                 uint64_t period) const noexcept {
        constexpr uint64_t BLOCK = 64;
        while (begin >= oldest + BLOCK && do_keys_match_(begin - BLOCK, begin - BLOCK + period, BLOCK))
            begin -= BLOCK;
        while (begin > oldest && is_repeated(begin - 1 + period, period))
            --begin;
        return begin;
    }

    // True when the two halves of [start - 2P, start) have one sum, as two copies of one
    // body have.  O(1).
    [[nodiscard]] CRUCIBLE_INLINE bool has_equal_sums(uint64_t start, uint64_t period) const noexcept {
        return window_sum(start - 2 * period, start - period) == window_sum(start - period, start);
    }

    // False for almost each [start - 2P, start) that is no two copies of one body of
    // length P.  It compares no key.  O(log P).
    [[nodiscard]] CRUCIBLE_INLINE bool can_be_square(uint64_t start, uint64_t period) const noexcept {
        return can_windows_be_equal(start - 2 * period, start - period, period);
    }

    // Is [start - 2P, start) two copies of one body of length P?
    [[nodiscard]] CRUCIBLE_INLINE bool is_square(uint64_t start, uint64_t period) const noexcept {
        return windows_equal(start - 2 * period, start - period, period);
    }

    // The length of the shortest word whose power is the body of the
    // square of period that ends at start: the smallest divisor d of the
    // period at which the body repeats with period d.  A primitive body
    // gives the period.
    //
    // Complexity: O(sqrt(P)) for the scan of the divisors of P, one
    // fingerprint compare for each divisor, and a key compare of O(P)
    // only on a match.  The search runs it only for a found square that
    // is not refuted, and the accept of a period runs it once.  The body is out
    // of line, so the path of each op holds no scan.
    [[nodiscard]] CRUCIBLE_COLD uint32_t root_length(uint64_t start, Period period) const noexcept {
        const uint32_t length = period.value();
        const uint64_t body_begin = start - length;
        // The divisors up to the square root of the length, then the
        // larger divisor of each of them, each scan in increasing order.
        uint32_t divisor = 1;
        for (; divisor * divisor <= length; ++divisor) {
            if (length % divisor == 0 && windows_equal(body_begin, body_begin + divisor, length - divisor))
                return divisor;
        }
        for (uint32_t cofactor = divisor - 1; cofactor > 1; --cofactor) {
            const uint32_t larger = length / cofactor;
            if (length % cofactor == 0 && larger != cofactor
                && windows_equal(body_begin, body_begin + larger, length - larger))
                return larger;
        }
        return length;
    }

    // True when the window at mark occurs in the body [mark - period,
    // mark) only at its start, the copy of the period before it.
    // O(period).
    [[nodiscard]] bool is_window_unique_in_body(uint64_t mark, uint64_t period) const noexcept {
        for (uint64_t start = mark - period + 1; start < mark; ++start) {
            if (windows_equal(start, mark, K)) return false;
        }
        return true;
    }

private:
    // The ops of one chunk, 20 KiB.
    static constexpr size_t CHUNK_OPS = 1024;

    // The columns of an op.
    static constexpr size_t POLY = 0;
    static constexpr size_t SUM = 1;
    static constexpr size_t LINK = 2;

    // True when keys [left, left+length) equal keys [right, right+length): the
    // sums before left + i and before right + i differ by one value for each i.
    // O(length).
    [[nodiscard]] bool do_keys_match_(uint64_t left, uint64_t right, uint64_t length) const noexcept {
        const uint64_t difference = prefix_sum_before(left) - prefix_sum_before(right);
        const auto is_at_difference = [difference](uint64_t left_sum, uint64_t right_sum) noexcept {
            return left_sum - right_sum == difference;
        };
        return ops_.do_rows_match<SUM>(left, right, length, is_at_difference);
    }

    // POLY_BASE to the power exponent, modulo 2^64.  Complexity: O(log
    // exponent).
    [[nodiscard]] static constexpr uint64_t power_of_base_(uint64_t exponent) noexcept {
        uint64_t result = 1;
        uint64_t factor = POLY_BASE;
        while (exponent != 0) {
            if ((exponent & 1) != 0) result *= factor;
            factor *= factor;
            exponent >>= 1;
        }
        return result;
    }

    ::fixy::ChunkQueue<CHUNK_OPS, uint64_t, uint64_t, uint32_t> ops_{};
    // The fingerprints of the newest op.
    uint64_t newest_poly_ = 0;
    uint64_t newest_sum_ = 0;
};

// One slot of the window table, in 4 bytes.  The low 20 bits hold the start of
// the window modulo MAX_OPS plus one, and zero is the empty slot.  The high 12
// bits are a tag, the high bits of the hash of the fingerprint.  The slot holds
// no fingerprint, because the history gives it for the start.
class IterationWindowSlot {
public:
    constexpr IterationWindowSlot() noexcept = default;

    [[nodiscard]] static constexpr IterationWindowSlot of(uint64_t hash, uint64_t start) noexcept {
        const uint32_t place = ::fixy::narrow<uint32_t>(start % IterationHistory::MAX_OPS + 1).expect("20 bits");
        return IterationWindowSlot{place | (tag_of_(hash) << PLACE_BITS)};
    }

    [[nodiscard]] constexpr bool is_empty() const noexcept { return word_ == 0; }
    [[nodiscard]] constexpr bool has_tag_of(uint64_t hash) const noexcept {
        return word_ >> PLACE_BITS == tag_of_(hash);
    }

    // The start of the window of a full slot, for a table whose windows start in
    // the MAX_OPS ops from base.
    [[nodiscard]] constexpr uint64_t start_from(uint64_t base) const noexcept {
        const uint64_t place = (word_ & PLACE_MASK) - 1;
        return base + (place - base) % IterationHistory::MAX_OPS;
    }

    constexpr bool operator==(const IterationWindowSlot&) const noexcept = default;

private:
    static constexpr uint32_t PLACE_BITS = 20;
    static constexpr uint32_t PLACE_MASK = (uint32_t{1} << PLACE_BITS) - 1;

    [[nodiscard]] static constexpr uint32_t tag_of_(uint64_t hash) noexcept {
        return ::fixy::narrow<uint32_t>(hash >> (32 + PLACE_BITS)).expect("12 bits");
    }

    explicit constexpr IterationWindowSlot(uint32_t word) noexcept : word_{word} {}

    uint32_t word_ = 0;
};

// The window table: linear hashing over the hashes of the window fingerprints.
// It holds one slot for each fingerprint of a window of the history, the slot
// of the newest one.
//
// The table is a run of buckets of BUCKET_SLOTS slots, one chunk each.  The low
// bits of a hash name the bucket, and other bits name the first slot of a linear
// probe inside it.  With B buckets and the largest power of two L that is at
// most B, a hash takes the bucket of its bits modulo 2L, or modulo L when that
// bucket does not exist.  So a new bucket B takes slots of bucket B - L alone,
// and the table grows by one bucket at a time (split_).
//
// At most 3 of 8 slots are full.  A bucket that did not split yet holds up to
// two times the average, 6 of 8, so a probe meets an empty slot.  Each probe
// stops after BUCKET_SLOTS slots, so a full bucket ends the process and not the
// progress of the stage.
//
// Each door takes the history and the oldest start of a window in the table.
class IterationWindowTable {
    static constexpr size_t BUCKET_SLOTS = 1024;

public:
    // The facts of the table as a part that holds windows (foundation/alloc/PlaceFacts.h).  It holds at
    // most one window for each op of the history.  A new bucket comes only while 3 of 8 slots are
    // full, and a rebuild makes buckets up to the same share.  So the slots are at most 8/3 of the
    // ops, and one bucket more.
    using value_type = IterationWindowSlot;
    static constexpr ::fixy::ElementCount most_rows{
        ::fixy::strict_add(::fixy::strict_mul(size_t{IterationHistory::MAX_OPS}, size_t{8}) / 3 + 1, BUCKET_SLOTS)};
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return ::foundation::alloc::PlaceFacts{
            .places = most_rows,
            .order = ::foundation::alloc::EndOrder::none,
            .when_full = ::foundation::alloc::FullAnswer::grows,
        };
    }

    // The count of the full slots.
    [[nodiscard]] uint64_t used() const noexcept { return used_; }
    [[nodiscard]] uint64_t bucket_count() const noexcept { return slots_.size() / BUCKET_SLOTS; }

    // Records start as the newest window of its fingerprint, and returns the
    // link to the window that it replaces: the earlier start plus one, or zero.
    // A slot with the tag of the hash can hold a different fingerprint, so the
    // history proves each match.  Complexity: O(1), and the split of one bucket.
    [[nodiscard]] CRUCIBLE_INLINE uint64_t exchange(::foundation::effects::Alloc alloc, IterationHistory const& history,
                                                    uint64_t base, uint64_t start) noexcept {
        if (used_ * 8 >= slots_.size() * 3) [[unlikely]]
            split_(alloc, history, base);
        const uint64_t fingerprint = history.window_fingerprint(start);
        return exchange_hashed_(history, base, start, fingerprint, ::foundation::reflect::fmix64(fingerprint));
    }

    // Empties the table, and records each complete window of the ops from base up to
    // end, in order.  Each window gets its link in the history, as exchange() gives
    // it.  The table starts with the buckets for a new fingerprint of each window, so
    // no bucket splits.
    //
    // The slots of windows that follow each other lie all over the table.  So the walk
    // takes a group of windows.  It hashes each one and asks the cache for its first
    // slot, and then it records the group in order.  The waits for the slots of one
    // group overlap.  Only the second step reads a slot, so two equal windows of one
    // group link to each other too.  Complexity: O(end - base).
    //
    // The body is out of line, so the path of each op holds no loop of it.  It has no
    // mark of a cold function, because such a mark makes the compiler save code and
    // not time, and one run walks the whole history.
    CRUCIBLE_NOINLINE void rebuild(::foundation::effects::Alloc alloc, IterationHistory& history, uint64_t base,
                                   uint64_t end) noexcept {
        CRUCIBLE_PRE(base <= end);
        clear();
        while (slots_.size() * 3 < (end - base) * 8)
            slots_.append_chunk(alloc);
        // Two arrays, and not one of pairs: a store of two words and then a load of the
        // pair would wait for the stores.
        ::fixy::FixedArray<uint64_t, GROUP_WINDOWS> fingerprints{};
        ::fixy::FixedArray<uint64_t, GROUP_WINDOWS> hashes{};
        for (uint64_t first = base; first + IterationHistory::K <= end; first += GROUP_WINDOWS) {
            const uint64_t count = ::fixy::min(uint64_t{GROUP_WINDOWS}, end + 1 - IterationHistory::K - first);
            for (const ::fixy::Index<GROUP_WINDOWS> place : hashes.indices()) {
                if (place.raw() >= count) break;
                const uint64_t fingerprint = history.window_fingerprint(first + place.raw());
                const uint64_t hash = ::foundation::reflect::fmix64(fingerprint);
                fingerprints.set(place, fingerprint);
                hashes.set(place, hash);
                slots_.prefetch_row<0, ::fixy::PrefetchAccess::write>(position_of_(hash, 0));
            }
            for (const ::fixy::Index<GROUP_WINDOWS> place : hashes.indices()) {
                if (place.raw() >= count) break;
                const uint64_t start = first + place.raw();
                history.set_earlier_link(
                    start, exchange_hashed_(history, base, start, fingerprints.at(place), hashes.at(place)));
            }
        }
    }

    // Removes the slot of the window at start when it is the newest window of its
    // fingerprint.  The history still holds the window.
    void remove_newest(IterationHistory const& history, uint64_t base, uint64_t start) noexcept {
        if (used_ == 0) return;
        const uint64_t hash = hash_of_(history, start);
        for (uint64_t probe = 0; probe < BUCKET_SLOTS; ++probe) {
            const uint64_t position = position_of_(hash, probe);
            const IterationWindowSlot slot = slots_.read<0>(position);
            if (slot.is_empty()) return;
            if (slot != IterationWindowSlot::of(hash, start)) continue;
            close_hole_(history, base, position);
            --used_;
            return;
        }
    }

    // Empties the table and frees each bucket.
    void clear() noexcept {
        slots_.clear();
        used_ = 0;
    }

private:
    using Bucket = ::fixy::FixedArray<IterationWindowSlot, BUCKET_SLOTS>;

    // The windows of one group of a rebuild.
    static constexpr size_t GROUP_WINDOWS = 32;

    // Records start as the newest window of its fingerprint, in a table with room for
    // one more, and returns the link to the window that it replaces (exchange).  The
    // hash is the one of the fingerprint.
    [[nodiscard]] CRUCIBLE_INLINE uint64_t exchange_hashed_(IterationHistory const& history, uint64_t base,
                                                            uint64_t start, uint64_t fingerprint,
                                                            uint64_t hash) noexcept {
        for (uint64_t probe = 0; probe < BUCKET_SLOTS; ++probe) {
            const uint64_t position = position_of_(hash, probe);
            const IterationWindowSlot slot = slots_.read<0>(position);
            if (slot.is_empty()) {
                slots_.write<0>(position, IterationWindowSlot::of(hash, start));
                ++used_;
                return 0;
            }
            if (!slot.has_tag_of(hash)) continue;
            const uint64_t earlier = slot.start_from(base);
            if (history.window_fingerprint(earlier) != fingerprint) continue;
            slots_.write<0>(position, IterationWindowSlot::of(hash, start));
            return earlier + 1;
        }
        ::fixy::fatal("a bucket of the window table is full");
    }

    [[nodiscard]] CRUCIBLE_INLINE static uint64_t hash_of_(IterationHistory const& history, uint64_t start) noexcept {
        return ::foundation::reflect::fmix64(history.window_fingerprint(start));
    }

    // The slot of a probe of the hash.
    [[nodiscard]] CRUCIBLE_INLINE uint64_t position_of_(uint64_t hash, uint64_t probe) const noexcept {
        const uint64_t level = ::fixy::bit_floor(bucket_count());
        const uint64_t wide = hash & (2 * level - 1);
        const uint64_t bucket = wide < bucket_count() ? wide : wide - level;
        return bucket * BUCKET_SLOTS + ((hash >> 32) + probe) % BUCKET_SLOTS;
    }

    // Adds one bucket.  The bucket that it splits gives each of its windows its
    // place in the table of the new count.  Complexity: O(BUCKET_SLOTS).
    CRUCIBLE_NOINLINE void split_(::foundation::effects::Alloc alloc, IterationHistory const& history,
                                  uint64_t base) noexcept {
        const uint64_t buckets = bucket_count();
        slots_.append_chunk(alloc);
        if (buckets == 0) return;
        // The new bucket has the number of the split bucket plus the level, so the
        // bit of the level in a hash names the one of the two.
        const uint64_t level = ::fixy::bit_floor(buckets);
        Bucket staying{};
        Bucket leaving{};
        for (const IterationWindowSlot slot : slots_.read_chunk<0>((buckets - level) * BUCKET_SLOTS)) {
            if (slot.is_empty()) continue;
            const uint64_t hash = hash_of_(history, slot.start_from(base));
            put_(((hash & level) == 0 ? staying : leaving), hash, slot);
        }
        slots_.write_chunk<0>((buckets - level) * BUCKET_SLOTS, staying);
        slots_.write_chunk<0>(buckets * BUCKET_SLOTS, leaving);
    }

    // Puts a slot in the first empty place of the probe run of its hash, in a
    // bucket that holds fewer slots than it has places.
    static void put_(Bucket& bucket, uint64_t hash, IterationWindowSlot slot) noexcept {
        const auto place_of = [hash](uint64_t probe) noexcept {
            return ::fixy::Index<BUCKET_SLOTS>::check(((hash >> 32) + probe) % BUCKET_SLOTS)
                .expect("a slot of a bucket");
        };
        uint64_t probe = 0;
        while (!bucket.at(place_of(probe)).is_empty())
            ++probe;
        bucket.set(place_of(probe), slot);
    }

    // Empties the slot at hole.  The slots after it in the probe run move back,
    // so each probe run stays unbroken (Knuth, The Art of Computer Programming,
    // volume 3, 6.4, Algorithm R).
    void close_hole_(IterationHistory const& history, uint64_t base, uint64_t hole) noexcept {
        const uint64_t begin = hole / BUCKET_SLOTS * BUCKET_SLOTS;
        uint64_t next = hole;
        for (uint64_t step = 1; step < BUCKET_SLOTS; ++step) {
            next = begin + (next + 1) % BUCKET_SLOTS;
            const IterationWindowSlot slot = slots_.read<0>(next);
            if (slot.is_empty()) break;
            // The slot at next can move to the hole when its home is not
            // in the cyclic range (hole, next].
            const uint64_t home = position_of_(hash_of_(history, slot.start_from(base)), 0);
            if ((home - hole - 1) % BUCKET_SLOTS < (next - hole) % BUCKET_SLOTS) continue;
            slots_.write<0>(hole, slot);
            hole = next;
        }
        slots_.write<0>(hole, IterationWindowSlot{});
    }

    ::fixy::ChunkQueue<BUCKET_SLOTS, IterationWindowSlot> slots_{};
    uint64_t used_ = 0;
};

}  // namespace crucible
