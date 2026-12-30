#pragma once

// The frames of the pages of one chunk of the host window, for the tests of the allocator.
//
//   ChunkFrames{chunk}.has_frame(page)   true when the page is present or in the swap
//
// It reads the entries of /proc/self/pagemap one time, in its constructor.  An entry has 8 bytes, and its
// bits 63 and 62 say present and in the swap, so both lie in its last byte.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Root.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <foundation/effects/Effect.h>

#include "../scratch_dir.h"

#include <cstddef>
#include <cstdint>
#include <utility>

class ChunkFrames final {
public:
    // The chunk is its number in the window.
    explicit ChunkFrames(std::uint64_t chunk) noexcept {
        namespace alloc = ::foundation::alloc;
        namespace fs = ::fixy::fs;
        ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
        fs::RootHandle<fs::read_root_rights> const proc =
            ::crucible::test::open_planned_root<fs::read_root_rights>(
                test, ::fixy::sanitize_absolute_path(
                          ::fixy::mint_tagged<::fixy::tags::source::External>(::fixy::TextView{"/proc"}))
                          .expect("the path /proc is an absolute path"))
                .expect("the host mounts the proc file system");
        fs::FileOf<fs::read_only> const pagemap = fs::mint_file_at<fs::read_only>(test, proc.ref(), "self/pagemap")
                                                      .expect("a process opens its own page map")
                                                      .consume();
        auto const base = static_cast<std::uint64_t>(alloc::alloc_root_.window(alloc::kHostWindow).base());
        std::uint64_t const first_page = (base + (chunk << alloc::kChunkShift)) >> alloc::kPageShift;
        auto [read, entries] =
            ::fixy::build_fixed_array<std::byte, kBytesOfChunk>([&test, &pagemap, first_page](auto run) noexcept {
                return fs::read_full_at(test, pagemap.ref(), std::move(run),
                                        fs::FileOffset{::fixy::narrow<std::int64_t>(first_page * kEntryBytes)
                                                           .expect("the page map has fewer than 2^63 bytes")});
            });
        CRUCIBLE_TEST_ASSERT(test, std::move(read).value_or(0) == kBytesOfChunk);
        entries_ = entries;
    }

    [[nodiscard]] bool has_frame(::foundation::alloc::ChunkPageIndex page) const noexcept {
        auto const last = EntryByte::check(page.raw() * kEntryBytes + kEntryBytes - 1).expect("a page of the chunk");
        return (static_cast<std::uint8_t>(entries_.at(last)) & 0xC0U) != 0;
    }

private:
    static constexpr std::size_t kEntryBytes = 8;
    static constexpr std::size_t kBytesOfChunk = std::size_t{::foundation::alloc::kPagesPerChunk} * kEntryBytes;
    using EntryByte = ::fixy::Index<kBytesOfChunk>;

    ::fixy::FixedArray<std::byte, kBytesOfChunk> entries_{};
};
