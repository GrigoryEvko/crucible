#pragma once

// The data races of one execution of the model checker.
//
// Two accesses of one byte by two threads race when at least one of them writes,
// at least one of them is plain, and neither happens before the other.  The
// table keeps, for each byte, the last access of each thread and of each kind,
// with the count of its thread at that time.  An access of a thread whose clock
// does not hold that count is a race.  So the table finds each race of the
// execution that it reads, and no pair of accesses that is no race.
//
// An address is a number here.  The table never reads the memory of the program.

#include "Knowledge.h"
#include "Runtime.h"

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::model {

enum class Access : std::uint8_t {
    plain_read = 0,
    plain_write = 1,
    atomic_read = 2,
    atomic_write = 3,
};

[[nodiscard]] constexpr bool is_write(Access access) noexcept {
    return access == Access::plain_write || access == Access::atomic_write;
}
[[nodiscard]] constexpr bool is_plain(Access access) noexcept {
    return access == Access::plain_read || access == Access::plain_write;
}
[[nodiscard]] constexpr bool is_race_of(Access first, Access second) noexcept {
    return (is_write(first) || is_write(second)) && (is_plain(first) || is_plain(second));
}

// A race: the earlier access and its thread.
struct Race final {
    Access earlier = Access::plain_read;
    ThreadIndex thread = ::fixy::index<0>();
};

class Races final {
public:
    // Starts an execution with no access.  Complexity: O(1).
    void reset() noexcept {
        ++execution_;
        granule_count_ = 0;
    }

    // Records the access of kind to size bytes at address by thread, whose clock
    // is clock.  Gives the race of the access with an earlier one, or no value.
    // Complexity: linear in the bytes times the threads that used them.
    [[nodiscard]] ::fixy::Option<Race> record(Address address, std::size_t size, Access kind, ThreadIndex thread,
                                              Clock const& clock) noexcept {
        ::fixy::Option<Race> found{};
        std::uint64_t const end = address.raw() + size;
        for (std::uint64_t byte = address.raw(); byte < end;) {
            GranuleIndex const granule = granule_of_(byte / kGranuleBytes);
            std::size_t const first = byte % kGranuleBytes;
            std::size_t const last = ::fixy::min<std::size_t>(kGranuleBytes, first + (end - byte));
            if (found.is_none()) found = race_in_(granule, first, last, kind, thread, clock);
            for (std::size_t place = first; place < last; ++place)
                counts_.set(count_at_(granule, kind, thread, place), clock.counts.at(thread));
            users_.set(granule, users_.at(granule) | bit_of_(thread));
            byte += last - first;
        }
        return found;
    }

    // The race of the free of the size bytes at address by thread with an earlier
    // access.  Complexity: linear in the bytes.
    [[nodiscard]] ::fixy::Option<Race> release(Address address, std::size_t size, ThreadIndex thread,
                                               Clock const& clock) const noexcept {
        std::uint64_t const last = (address.raw() + size + kGranuleBytes - 1) / kGranuleBytes;
        for (std::uint64_t number = address.raw() / kGranuleBytes; number < last; ++number) {
            GranuleIndex const granule = place_of_(number);
            if (executions_.at(granule) != execution_) continue;
            ::fixy::Option<Race> race = race_in_(granule, 0, kGranuleBytes, Access::plain_write, thread, clock);
            if (race.is_some()) return race;
        }
        return ::fixy::none;
    }

private:
    // The table has a row for each eight bytes of memory that an execution used.
    static constexpr std::size_t kGranules = 4096;
    static constexpr std::size_t kGranuleBytes = 8;
    static constexpr std::size_t kKinds = 4;
    static constexpr std::size_t kCountsOfGranule = kKinds * kThreads * kGranuleBytes;
    static constexpr std::size_t kCounts = kGranules * kCountsOfGranule;
    using GranuleIndex = ::fixy::Index<kGranules>;
    using CountIndex = ::fixy::Index<kCounts>;

    [[nodiscard]] static std::uint32_t bit_of_(ThreadIndex thread) noexcept { return 1U << thread.raw(); }

    // The place of the count of the last access of kind and thread to one byte.
    [[nodiscard]] static CountIndex count_at_(GranuleIndex granule, Access kind, ThreadIndex thread,
                                              std::size_t byte) noexcept {
        std::size_t const row = (granule.raw() * kKinds + static_cast<std::size_t>(kind)) * kThreads + thread.raw();
        return CountIndex::check(::fixy::strict_add(row * kGranuleBytes, byte))
            .expect("the table has a count for each byte");
    }

    // The race of an access of kind by thread to the bytes from first to last of
    // granule with an earlier access.
    [[nodiscard]] ::fixy::Option<Race> race_in_(GranuleIndex granule, std::size_t first, std::size_t last, Access kind,
                                                ThreadIndex thread, Clock const& clock) const noexcept {
        std::uint32_t const others = users_.at(granule) & ~bit_of_(thread);
        if (others == 0) return ::fixy::none;
        constexpr ::fixy::FixedArray<Access, kKinds> kEach{Access::plain_read, Access::plain_write, Access::atomic_read,
                                                           Access::atomic_write};
        for (Access const earlier : kEach) {
            if (!is_race_of(earlier, kind)) continue;
            for (ThreadIndex const other : clock.counts.indices()) {
                if ((others & bit_of_(other)) == 0) continue;
                std::uint32_t const known = clock.counts.at(other);
                for (std::size_t byte = first; byte < last; ++byte) {
                    if (counts_.at(count_at_(granule, earlier, other, byte)) > known)
                        return ::fixy::some(Race{.earlier = earlier, .thread = other});
                }
            }
        }
        return ::fixy::none;
    }

    // The place of the granule of number in a table with open addresses, or the free
    // place where it can go.  A quarter of the table stays free, so the walk ends.
    [[nodiscard]] GranuleIndex place_of_(std::uint64_t number) const noexcept {
        std::uint64_t place = ::fixy::wrapping_mul(number, std::uint64_t{0x9E3779B97F4A7C15}) >> 52U;
        for (;; ++place) {
            GranuleIndex const index = GranuleIndex::check(place % kGranules).expect("the remainder is in the table");
            if (executions_.at(index) != execution_ || numbers_.at(index) == number) return index;
        }
    }
    [[nodiscard]] GranuleIndex granule_of_(std::uint64_t number) noexcept {
        GranuleIndex const index = place_of_(number);
        if (executions_.at(index) == execution_) return index;
        if (granule_count_ >= kGranules - kGranules / 4)
            ::fixy::fatal("one execution of a model test touches too much memory for its table");
        ++granule_count_;
        numbers_.set(index, number);
        executions_.set(index, execution_);
        users_.set(index, 0);
        std::size_t const start = index.raw() * kCountsOfGranule;
        for (std::size_t count = start; count < start + kCountsOfGranule; ++count)
            counts_.set(CountIndex::check(count).expect("a count of the row"), 0);
        return index;
    }

    // For each row: the address of its bytes divided by eight, the execution that
    // used it, and one bit for each thread that did.  A row of an earlier execution is
    // free.
    ::fixy::FixedArray<std::uint64_t, kGranules> numbers_{};
    ::fixy::FixedArray<std::uint64_t, kGranules> executions_{};
    ::fixy::FixedArray<std::uint32_t, kGranules> users_{};
    // The counts of the last access of each kind and each thread to each byte.  A zero
    // is no access, because the count of a thread starts at 1.
    ::fixy::FixedArray<std::uint32_t, kCounts> counts_{};
    std::uint64_t execution_ = 1;
    std::size_t granule_count_ = 0;
};

}  // namespace crucible::test::model
