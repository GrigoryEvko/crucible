#pragma once

// A CPU list from sysfs or from /proc/thread-self/status, such as "0-3,8,10-11".
// The parsers must survive any text, and a parsed set stays small: a range
// such as "0-4294967295" that expands to billions of entries would take the
// memory of the host.  A set names only CPUs below cpu_capacity, and its
// walk gives each CPU one time, in ascending order.  A list that names a CPU
// at or past cpu_capacity gives the refusal CpuPastCapacity, never a cut set,
// and the refusal names the first such CPU of the list.

#include "../harness.h"

#include <fixy/os/CpuList.h>
#include <fixy/os/CpuPinned.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>

namespace crucible::fuzz::boundary {

[[nodiscard]] inline SeedList seeds_cpu_list() noexcept {
    SeedList seeds = empty_seed_list();
    add_seed(seeds, text_seed("0-3,8,10-11\n"));
    add_seed(seeds, text_seed("Cpus_allowed_list:\t0-5,7\n"));
    add_seed(seeds, text_seed("0-1023\n"));
    // The refusal: a CPU at the capacity, a range across it, and a list
    // whose CPU past the capacity comes after a good entry.
    add_seed(seeds, text_seed("1024\n"));
    add_seed(seeds, text_seed("0-8191\n"));
    add_seed(seeds, text_seed("Cpus_allowed_list:\t0-3,4096\n"));
    // Regressions.  A range that expanded to millions of ids, one that
    // wrapped the loop counter, a number past the range of int, and a
    // list that ends in a digit, which the parser read past its end.
    add_seed(seeds, text_seed("0-8191911\n"));
    add_seed(seeds, text_seed("0-2147483647"));
    add_seed(seeds, text_seed("99999999999999999999"));
    add_seed(seeds, text_seed("12"));
    return seeds;
}

inline void run_cpu_list(::fixy::View<std::byte const> bytes) noexcept {
    constexpr std::uint32_t capacity = ::foundation::algebra::lattices::cpu_capacity;
    // A TextView comes only from an owner of the base, so the bytes go into
    // a path text.  A path text refuses a zero byte, so the harness drops
    // each one, and a byte past the capacity ends the text.
    ::foundation::os::PathText<4096> text{};
    for (const std::byte byte : bytes) {
        if (byte == std::byte{0}) continue;
        if (text.append(static_cast<char>(byte)).is_err()) break;
    }
    const auto claim_set = [](const ::fixy::AffinityMask& cpus) noexcept {
        std::uint32_t count = 0;
        ::fixy::Option<::fixy::CpuIndex> previous{};
        for (const ::fixy::CpuIndex cpu : cpus) {
            CRUCIBLE_FUZZ_CLAIM("cpu_list", previous.is_none_or([cpu](::fixy::CpuIndex before) noexcept {
                return before.raw() < cpu.raw();
            }));
            CRUCIBLE_FUZZ_CLAIM("cpu_list", cpu.raw() < capacity);
            previous = ::fixy::some(cpu);
            ++count;
        }
        CRUCIBLE_FUZZ_CLAIM("cpu_list", count == cpus.popcount());
    };
    const auto claim_refusal = [](const ::fixy::topology::CpuPastCapacity& refusal) noexcept {
        CRUCIBLE_FUZZ_CLAIM("cpu_list", refusal.cpu.raw() >= capacity);
    };
    const auto claim_read = [&claim_set, &claim_refusal](::fixy::topology::CpuListRead read) noexcept {
        for (const ::fixy::topology::CpuPastCapacity& refusal : read.err()) {
            claim_refusal(refusal);
        }
        for (const ::fixy::AffinityMask& cpus : std::move(read).ok()) {
            claim_set(cpus);
        }
    };

    // The walk names the first entry that reaches past the capacity, before
    // each malformed entry, and the parse refuses the list at that entry.
    const ::fixy::TextView list = text.c_text().view();
    ::fixy::Option<::fixy::CpuIndex> first_past{};
    static_cast<void>(
        ::fixy::topology::walk_cpu_list(list, [&first_past](std::uint32_t first, std::uint32_t last) noexcept {
            if (last < capacity) return true;
            first_past = ::fixy::some(::fixy::CpuIndex{first > capacity ? first : capacity});
            return false;
        }));
    ::fixy::topology::CpuListRead parsed = ::fixy::topology::parse_cpu_list(list);
    CRUCIBLE_FUZZ_CLAIM("cpu_list", parsed.is_err() == first_past.is_some());
    for (const ::fixy::CpuIndex past : first_past) {
        CRUCIBLE_FUZZ_CLAIM("cpu_list",
                            parsed.is_err_and([past](const ::fixy::topology::CpuPastCapacity& refusal) noexcept {
                                return refusal.cpu == past;
                            }));
    }
    claim_read(std::move(parsed));
    claim_read(::fixy::topology::parse_cpus_allowed_list(list));
}

}  // namespace crucible::fuzz::boundary
