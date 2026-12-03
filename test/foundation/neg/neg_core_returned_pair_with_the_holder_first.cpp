// A function builds senses and a profiler that keeps a Ref of them, and it
// gives the two back in one aggregate by moves, the profiler first.  The Ref
// still names the local senses of the function, which end with its frame.  The
// kind escaped-borrow of the rule view-escape refuses the return, because the
// trivial move of the profiler carries the borrow of the local senses.  The
// read stays out of line, so an optimized build sees no dangling pointer of its
// own.

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>

#include <utility>

namespace fc = ::foundation::core;

namespace {

struct Senses {
    fc::FixedArray<int, 4> counts{};
};

class Profiler {
public:
    explicit Profiler(fc::Ref<Senses const> senses) noexcept : senses_{senses} {}

    [[nodiscard]] int first() const noexcept { return senses_->counts.at(fc::index<0>()); }

private:
    fc::Ref<Senses const> senses_;
};

[[nodiscard]] Profiler profiler_of(Senses const& senses CRUCIBLE_LIFETIMEBOUND) noexcept {
    return Profiler{fc::erase_brand(fc::to(senses))};
}
Profiler profiler_of(Senses const&& senses) = delete("a profiler of temporary senses reads an ended object");

struct Keeper {
    Profiler profiler;
    Senses senses;
};

[[nodiscard]] Keeper build_keeper() noexcept {
    Senses senses{};
    senses.counts.set(fc::index<0>(), 1);
    Profiler profiler = profiler_of(senses);
    return Keeper{.profiler = std::move(profiler), .senses = std::move(senses)};
}

[[gnu::noipa]] int first_of(Keeper const& keeper) noexcept { return keeper.profiler.first(); }

}  // namespace

int main() {
    Keeper const keeper = build_keeper();
    return first_of(keeper);
}
