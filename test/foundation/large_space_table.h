#pragma once

// One space of the large blocks (foundation/alloc/LargeSpace.h) with its table and no granules, for the tests of its rules.

#include <foundation/alloc/LargeSpace.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/PageSource.h>

#include <cstdint>

namespace crucible::test {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;

// The table of one space: the words, and the records behind them.
class SpaceTableMemory final {
public:
    [[nodiscard]] alloc::SpaceTable place() const noexcept {
        return alloc::SpaceTable{.middle = memory_.address_of(memory_.whole()) + kWordBytes};
    }

private:
    static constexpr std::uint64_t kRecordBytes =
        std::uint64_t{2 * (alloc::kSpaceGranules / alloc::kFewestGranules) + 4} * sizeof(alloc::RunRecord);
    static constexpr std::uint64_t kWordBytes =
        alloc::kSpaceGranules / alloc::kGranulesOfWord * sizeof(alloc::GranuleWord);

    os::Reservation memory_ =
        os::reserve_read_write(core::ByteCount{kWordBytes + kRecordBytes}, os::ReserveAlignment::huge_page)
            .expect("the host maps the table of a space");
};

// The place of a block as the large blocks of the process pick it, with the frames of its granules.
[[nodiscard]] inline alloc::GranuleRun take_granules(alloc::LargeSpace& space, std::uint32_t count) noexcept {
    alloc::FreePlace place = space.take(count);
    if (place.is_empty()) {
        alloc::TopPlace const top = space.find_top(count);
        if (top.is_empty()) return alloc::GranuleRun{};
        place = space.take_top(top);
    }
    alloc::NoOldRuns old{};
    return space.note_frames(static_cast<alloc::FreePlace&&>(place), old).run;
}

}  // namespace crucible::test
