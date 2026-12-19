#pragma once

// The one parser of a CPU list of the kernel, such as "0-3,5,7-9,15", as
// sysfs and /proc/thread-self/status write it.  The topology of
// fixy/os/Topology.h and the warden of crucible/warden/CpuTopology.h read
// each list through it.
//
// A set of CPUs is an AffinityMask, which names the CPUs below cpu_capacity
// of foundation/algebra/lattices/AffinityLattice.h.  A list that names a CPU
// at or past that cap gives the refusal CpuPastCapacity, and never a cut set.
// Text that is not a CPU list gives the empty set, which each reader treats as
// an unknown answer.
//
// The parsers are pure: an answer reads only the characters of its text, and
// no parser opens a file.  So each one is a constant expression, and the check
// file of this header tests the edges in a constant evaluation.

#include <fixy/Core.h>
#include <foundation/Linear.h>
#include <foundation/algebra/lattices/AffinityLattice.h>

#include <cstddef>
#include <cstdint>

namespace fixy::topology {

// The refusal of a CPU list that names a CPU at or past cpu_capacity, which
// no AffinityMask can hold: cpu is the first such CPU of the list.
struct CpuPastCapacity {
    ::foundation::algebra::lattices::CpuIndex cpu =
        ::foundation::algebra::lattices::CpuIndex{::foundation::algebra::lattices::AffinityMask::kEndCore};

    [[nodiscard]] friend constexpr bool operator==(CpuPastCapacity const&, CpuPastCapacity const&) noexcept = default;
};

// The CPUs of a list, or the refusal of a CPU past the capacity of a mask.
using CpuListRead = Result<::foundation::algebra::lattices::AffinityMask, CpuPastCapacity>;

namespace cpu_list_detail {

// The characters of text with no space or tab at either end.  Complexity:
// linear in the size of text.
[[nodiscard]] constexpr TextView trim_blanks(TextView text) noexcept {
    std::size_t first = text.size();
    std::size_t end = 0;
    std::size_t position = 0;
    for (char const character : text) {
        if (character != ' ' && character != '\t') {
            if (first == text.size()) first = position;
            end = position + 1;
        }
        ++position;
    }
    return text.prefix_up_to(end).suffix_after(first);
}

// The id of a CPU in decimal digits, or no value for text that is not a run of
// decimal digits, and for an id past the range of a CpuIndex.  The parse of
// the Report family also reads a 0x prefix, so the walk of the digits refuses
// each character other than a digit first.
[[nodiscard]] constexpr Option<std::uint32_t> parse_cpu_id(TextView digits) noexcept {
    if (digits.size() == 0) return none;
    for (char const character : digits) {
        if (character < '0' || character > '9') return none;
    }
    return parse<std::uint32_t>(digits).ok();
}

}  // namespace cpu_list_detail

// Walks a CPU list, which names single CPUs and inclusive ranges separated by
// commas.  Spaces and tabs around an entry are skipped.  on_range(first, last)
// takes each entry, with first at most last, and it gives false to stop the
// walk.  False for text that is not such a list: an entry that is not a number
// or a range, an id past the range of a CpuIndex, or a range whose end is
// below its start.  Complexity: linear in the size of text.
template <class OnRange>
[[nodiscard]] constexpr bool walk_cpu_list(TextView text, OnRange&& on_range) noexcept {
    TextView rest = text;
    while (rest.size() != 0) {
        std::size_t const comma = find(rest, ',').value_or(rest.size());
        TextView const entry = cpu_list_detail::trim_blanks(rest.prefix_up_to(comma));
        rest = rest.suffix_after(comma + 1);
        if (entry.size() == 0) continue;

        std::size_t const dash = find(entry, '-').value_or(entry.size());
        CRUCIBLE_LET_ELSE(first, cpu_list_detail::parse_cpu_id(entry.prefix_up_to(dash)), false);
        std::uint32_t last = first;
        if (dash < entry.size()) {
            CRUCIBLE_LET_ELSE(last_id, cpu_list_detail::parse_cpu_id(entry.suffix_after(dash + 1)), false);
            last = last_id;
        }
        if (last < first || !::foundation::linear::call_lent(on_range, first, last)) return false;
    }
    return true;
}

// The set of a CPU list (walk_cpu_list).  Text that is not such a list gives
// the empty set.  A list that names a CPU at or past cpu_capacity gives the
// refusal CpuPastCapacity, with the first such CPU.  Complexity: linear in the
// size of text, plus the CPUs of each range.
[[nodiscard, gnu::pure]] constexpr CpuListRead parse_cpu_list(TextView text) noexcept {
    using ::foundation::algebra::lattices::AffinityLattice;
    using ::foundation::algebra::lattices::AffinityMask;
    constexpr std::uint32_t capacity = ::foundation::algebra::lattices::cpu_capacity;
    AffinityMask named{};
    Option<CpuPastCapacity> refusal{};
    bool const is_list = walk_cpu_list(text, [&named, &refusal](std::uint32_t first, std::uint32_t last) noexcept {
        if (last >= capacity) {
            refusal = some(
                CpuPastCapacity{.cpu = ::foundation::algebra::lattices::CpuIndex{first > capacity ? first : capacity}});
            return false;
        }
        named = AffinityLattice::join(
            named, AffinityMask::range(wrapping_narrow<std::uint16_t>(first), wrapping_narrow<std::uint16_t>(last)));
        return true;
    });
    for (CpuPastCapacity const past : refusal) {
        return err(past);
    }
    if (!is_list) return AffinityMask{};
    return named;
}

// Calls on_run(first, last) for each run of consecutive CPUs of the mask, in
// the order of the CPUs, with first at most last.  The runs are the entries of
// the CPU list of the mask, so parse_cpu_list reads them back as the mask.
// Complexity: linear in the CPUs of the mask.
template <class OnRun>
constexpr void walk_cpu_runs(::foundation::algebra::lattices::AffinityMask const& mask, OnRun&& on_run) noexcept {
    Option<std::uint32_t> first{};
    std::uint32_t last = 0;
    for (::foundation::algebra::lattices::CpuIndex const cpu : mask) {
        bool const is_next = first.is_some() && cpu.raw() == last + 1;
        if (!is_next) {
            for (std::uint32_t const start : first) {
                ::foundation::linear::call_lent(on_run, start, last);
            }
            first = Option<std::uint32_t>::some(cpu.raw());
        }
        last = cpu.raw();
    }
    for (std::uint32_t const start : first) {
        ::foundation::linear::call_lent(on_run, start, last);
    }
}

// Appends the CPU list of the mask to text, such as "0-7,16", in the form that
// parse_cpu_list reads back as the mask.  The empty mask appends nothing.
// Full when the text has no room, and the text then holds the entries that
// fit.  Complexity: linear in the CPUs of the mask.
template <std::size_t Capacity>
[[nodiscard]] constexpr Result<Unit, Full<char>>
append_cpu_list(FixedText<Capacity>& text, ::foundation::algebra::lattices::AffinityMask const& mask) noexcept {
    // The decimal digits of an id, from the highest one down.
    auto const add_id = [](FixedText<24>& entry, std::uint32_t id) noexcept {
        std::uint32_t power = 1;
        while (id / power >= 10) {
            power *= 10;
        }
        bool is_cut = false;
        for (; power != 0; power /= 10) {
            is_cut =
                is_cut || entry.append(TextView{"0123456789"}.suffix_after(id / power % 10).prefix_up_to(1)).is_err();
        }
        return !is_cut;
    };
    bool is_full = false;
    bool is_first = true;
    walk_cpu_runs(mask, [&text, &is_full, &is_first, &add_id](std::uint32_t first, std::uint32_t last) noexcept {
        FixedText<24> entry{};
        bool const is_whole = (is_first || entry.append(TextView{","}).is_ok()) && add_id(entry, first)
                           && (last == first || (entry.append(TextView{"-"}).is_ok() && add_id(entry, last)));
        is_first = false;
        is_full = is_full || !is_whole || text.append(entry.view()).is_err();
    });
    if (is_full) return err(Full<char>{});
    return Unit{};
}

// The CPUs of the line "Cpus_allowed_list:" of the status text of a thread,
// /proc/thread-self/status.  Status text with no such line gives the empty
// set.
[[nodiscard, gnu::pure]] constexpr CpuListRead parse_cpus_allowed_list(TextView status) noexcept {
    constexpr TextView key = "Cpus_allowed_list:";
    TextView rest = status;
    while (rest.size() != 0) {
        std::size_t const line_end = find(rest, '\n').value_or(rest.size());
        TextView const line = rest.prefix_up_to(line_end);
        rest = rest.suffix_after(line_end + 1);
        if (starts_with(line, key)) return parse_cpu_list(line.suffix_after(key.size()));
    }
    return ::foundation::algebra::lattices::AffinityMask{};
}

}  // namespace fixy::topology
