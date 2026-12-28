// The probes of the vector loops over a type that states a bound.
//
// check_bound_loops.py compiles this unit with its own command of the compile
// database, and it reads the vector loop of each probe.  The runs of the sums
// have a fixed extent, so no sum has code for a short run or for a rest of one.

#include <foundation/core/Branded.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Index.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>

namespace crucible::shape {

namespace {

namespace core = ::foundation::core;

constexpr std::size_t kWords = 1024;
using Word = core::Ranged<0, 1000000>;
using Place = core::Index<1000001>;

// The brand of the frame that lends the written run.  A probe is compiled and
// never called, so its brand is a named empty class.
struct FrameOfProbe final {};
using WrittenRun = core::ViewMut<std::uint32_t, FrameOfProbe>;

// A word whose read states its bound with a plain comparison.
struct ComparedWord final {
    std::uint32_t value = 0;

    [[nodiscard]] std::uint32_t raw() const noexcept {
        std::uint32_t const read = value;
        [[assume(read <= 1000000)]];
        return read;
    }
};

}  // namespace

// The sum of plain words: the loop that each other sum must equal.
[[gnu::used, gnu::noinline]] static std::uint32_t plain_sum(core::View<std::uint32_t const, kWords> run) noexcept {
    std::uint32_t sum = 0;
    for (std::uint32_t const& element : run)
        sum += element;
    return sum;
}

// The sum of the words of a run of Ranged.
[[gnu::used, gnu::noinline]] static std::uint32_t ranged_sum(core::View<Word const, kWords> run) noexcept {
    std::uint32_t sum = 0;
    for (Word const& element : run)
        sum += element.raw();
    return sum;
}

// The sum of the words that get() of a View gives.  The bound of the loop folds
// the test of each position, and the door proves each element an object.
[[gnu::used, gnu::noinline]] static std::uint32_t gotten_sum(core::View<std::uint32_t const, kWords> run) noexcept {
    std::uint32_t sum = 0;
    for (std::size_t position = 0; position < kWords; ++position)
        sum += *run.get(position).expect("the position is below the count");
    return sum;
}

// The sum of the live counts of a run of cyclic indexes.
[[gnu::used, gnu::noinline]] static std::uint32_t
live_count_sum(core::View<core::CyclicIndex<64> const, kWords> run) noexcept {
    std::uint32_t sum = 0;
    for (core::CyclicIndex<64> const& turn : run)
        sum += core::wrapping_narrow<std::uint32_t>(turn.live());
    return sum;
}

// The sum of the first live words of a run.  The count of the live positions is
// at most the extent of the run, so no step tests its position.
[[gnu::used, gnu::noinline]] static std::uint32_t live_run_sum(core::CyclicIndex<kWords> const& turn,
                                                               core::View<std::uint32_t const, kWords> run) noexcept {
    std::uint32_t sum = 0;
    for (std::size_t position = 0; position < turn.live(); ++position)
        sum += *run.get(position).expect("a live position is below the count of the run");
    return sum;
}

// The control: the assume of a plain comparison keeps a branch in the loop.
[[gnu::used, gnu::noinline]] static std::uint32_t compared_sum(core::View<ComparedWord const, kWords> run) noexcept {
    std::uint32_t sum = 0;
    for (ComparedWord const& element : run)
        sum += element.raw();
    return sum;
}

// The sum of the numbers of a run of stored indexes.  raw() of an Index states
// its bound with a plain comparison, so the loop keeps the branch.  GCC 16 removes
// a check of a narrow copy of the number only with that form, and the doors of a
// BitSet read such a copy.
[[gnu::used, gnu::noinline]] static std::uint32_t index_sum(core::View<Place const, kWords> run) noexcept {
    std::uint32_t sum = 0;
    for (Place const& element : run)
        sum += core::wrapping_narrow<std::uint32_t>(element.raw());
    return sum;
}

// The sum of plain words through the indexes of the run.
[[gnu::used, gnu::noinline]] static std::uint32_t place_sum(core::View<std::uint32_t const, kWords> run) noexcept {
    std::uint32_t sum = 0;
    for (auto const index : run.indices())
        sum += run.at(index);
    return sum;
}

// The products of two runs of a fixed extent: the loop that scope_dot must equal.
// Its count is a constant, so GCC knows each bound of it with no statement.
[[gnu::used, gnu::noinline]] static std::uint32_t plain_dot(core::View<std::uint32_t const, kWords> first,
                                                            core::View<std::uint32_t const, kWords> second) noexcept {
    std::uint32_t sum = 0;
    for (auto const index : first.indices())
        sum += first.at(index) * second.at(index);
    return sum;
}

// A write of such a run from a second one: the loop that scope_step must equal.
[[gnu::used, gnu::noinline]] static void plain_step(core::View<std::uint32_t, kWords> target,
                                                    core::View<std::uint32_t const, kWords> source) noexcept {
    for (auto const index : target.indices())
        target.at(index) = source.at(index) + 7;
}

// The products of two runs of one branded scope.
[[gnu::used, gnu::noinline]] static std::uint32_t scope_dot(core::View<std::uint32_t const> first,
                                                            core::View<std::uint32_t const> second) noexcept {
    return core::mint_branded_scope(first, [second](auto run) noexcept {
        auto const other = run.parallel(second).expect("the two runs have one count");
        std::uint32_t sum = 0;
        for (auto const index : run.indices())
            sum += run.at(index) * other.at(index);
        return sum;
    });
}

// The write of plain_step through the writer of a branded scope.
[[gnu::used, gnu::noinline]] static std::size_t scope_step(WrittenRun& target,
                                                           core::View<std::uint32_t const> source) noexcept {
    return core::mint_branded_scope(static_cast<WrittenRun&&>(target), [source](auto& writer) noexcept {
        auto const other = writer.view().parallel(source).expect("the two runs have one count");
        for (auto const index : writer.indices())
            writer.set(index, other.at(index) + 7);
        return writer.size();
    });
}

}  // namespace crucible::shape
