#pragma once

// The two settings of the system for transparent huge pages (THP): their types
// and the parse of the text of their files, the one owner of each fact.
//
//   ThpMode     which ranges take a huge page
//   ThpDefrag   what a fault does when the kernel has no free huge page
//
// The probe of fixy/os/Topology.h reads the file of the mode under the root of
// its tree, and read_thp_mode of fixy/os/Pages.h reads
// the file of the host.  Both give the mode through parse_thp_mode, so a
// text gives the same mode, or the same refusal, to each reader.  read_thp_defrag
// of fixy/os/Pages.h reads the second setting of the host.
//
// The text
//   The kernel writes each value and puts the active one in brackets, as in
//   "always [madvise] never".  A text with no bracket pair, or with a word in
//   the pair that names no value, gives einval.

#include <fixy/Tagged.h>
#include <fixy/Tags.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::pages {

// The THP mode of the system (THP mode).  always gives a huge page to each
// fault of an aligned range that one fits, madvise only to a range of
// MADV_HUGEPAGE, and never to no range.
enum class ThpMode : std::uint8_t {
    always,
    madvise,
    never,
};

// What a fault that wants a huge page does when no free one stands.  A compaction
// moves other pages until a free one stands, and it can take some hundred
// milliseconds on a host with fragmented memory.
//   always               the thread of each such fault compacts, and it waits
//   defer                the threads of the kernel compact later, and the fault takes
//                        small pages at once
//   defer_and_madvise    as defer, but a fault of a range of MADV_HUGEPAGE compacts and
//                        waits
//   madvise              a fault of a range of MADV_HUGEPAGE compacts and waits, and each
//                        other one takes small pages.  This is the preset of the kernel
//   never                no thread compacts for a fault
enum class ThpDefrag : std::uint8_t {
    always,
    defer,
    defer_and_madvise,
    madvise,
    never,
};

// The text of the file of one of the settings: at most five words and an end of line,
// with room to spare.
inline constexpr std::size_t kThpModeTextBytes = 64;

// The text of the file of one of the settings, as the kernel wrote it: a value from
// outside the process (fixy/Tagged.h).
using ThpModeText = ::fixy::Tagged<::foundation::core::FixedText<kThpModeTextBytes>, ::fixy::tags::source::External>;

// The validator of the text of the THP mode (fixy/Tagged.h): the mode that
// the first bracket pair of the text names, or einval for a text with no pair
// or a word that names no mode (the text).  Complexity: linear in the text.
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

// True for a mode that gives a huge page to some range: always and madvise.
[[nodiscard]] constexpr bool gives_huge_pages(ThpMode mode) noexcept {
    return mode == ThpMode::always || mode == ThpMode::madvise;
}

// The validator of the text of the second setting (fixy/Tagged.h): the value that the
// first bracket pair of the text names, or einval for a text with no pair or a word that
// names no value (the text).  Complexity: linear in the text.
struct ThpDefragOfText {
    using earned_tag = ::fixy::tags::source::Sanitized;
    [[nodiscard]] static ::foundation::core::Result<ThpDefrag, ::foundation::os::Errno>
    check(::foundation::core::FixedText<kThpModeTextBytes>&& text) noexcept;
};

// The setting that the text names, through its validator.
[[nodiscard]] inline ::foundation::core::Result<ThpDefrag, ::foundation::os::Errno>
parse_thp_defrag(ThpModeText&& text) noexcept {
    return ::fixy::validate<ThpDefragOfText>(std::move(text))
        .map([](::fixy::Tagged<ThpDefrag, ::fixy::tags::source::Sanitized> defrag) noexcept { return defrag.value(); });
}

// True when a fault in a range with the advice MADV_HUGEPAGE can wait for a compaction.  A
// thread that must not wait gives no such advice there.
[[nodiscard]] constexpr bool waits_for_compaction_with_advice(ThpDefrag defrag) noexcept {
    return defrag != ThpDefrag::defer && defrag != ThpDefrag::never;
}

}  // namespace fixy::pages
