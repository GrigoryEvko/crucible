// The box of cells of foundation/os/WipeOnForkBox.h.  The parent writes its
// cells and keeps their values, and a child of fork() reads each cell at its
// value of T{}.  The child ends through fatal with a text that names what it
// read, and the parent reads that text (expect_dies).

#include <foundation/os/WipeOnForkBox.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Fatal.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

struct DemandCells {
    core::Atomic<std::uint64_t> demand{};
    core::CacheLine<core::Atomic<std::uint32_t>> parked{};
};

void cells_read_empty_in_a_child(::fixy::TestRunnerCtx const& test) {
    os::WipeOnForkBox<DemandCells> const box =
        os::map_wipe_on_fork_box<DemandCells>(test.cap().alloc).expect("the host maps a box of cells");
    DemandCells& cells = box.cells();
    CRUCIBLE_TEST_ASSERT(test, cells.demand.load_acquire() == 0 && cells.parked->load_acquire() == 0);
    cells.demand.store_release(7);
    cells.parked->store_release(5);
    ::fixy::check::expect_dies(
        test,
        [&box] noexcept {
            DemandCells& seen = box.cells();
            core::fatal("the child reads {} and {}", seen.demand.load_acquire(), seen.parked->load_acquire());
        },
        core::TextView{"the child reads 0 and 0"});
    CRUCIBLE_TEST_ASSERT(test, cells.demand.load_acquire() == 7 && cells.parked->load_acquire() == 5);
    ::fixy::check::pass(test, "the parent keeps the cells of its box, and a child reads each one at its empty value\n");
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    cells_read_empty_in_a_child(test);
    return 0;
}
