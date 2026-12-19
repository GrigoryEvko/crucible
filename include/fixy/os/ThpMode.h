#pragma once

// The THP mode of the system: its type and the parse of the text of its
// file, the one owner of the fact.  The probe of fixy/os/Topology.h reads the
// file under the root of its tree, and read_thp_mode of fixy/os/Pages.h reads
// the file of the host.  Both give the mode through parse_thp_mode, so a
// text gives the same mode, or the same refusal, to each reader.
//
// The text
//   The kernel writes each mode and puts the active one in brackets, as in
//   "always [madvise] never".  A text with no bracket pair, or with a word in
//   the pair that names no mode, gives einval.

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

// The text of the file of the THP mode: three words and an end of line, with
// room to spare.
inline constexpr std::size_t kThpModeTextBytes = 64;

// The text of the file of the THP mode, as the kernel wrote it: a value from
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

}  // namespace fixy::pages
