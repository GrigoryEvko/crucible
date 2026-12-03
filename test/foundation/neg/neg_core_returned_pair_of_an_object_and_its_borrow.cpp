// A function builds senses and a profiler that keeps a Ref of them, and it
// gives the two back in one aggregate by moves.  The Ref still names the local
// senses of the function, which end with its frame.  The rule view-escape
// refuses the shape two times: the kind stale-borrow refuses the move of the
// profiler after the move of the senses, because the move leaves the Ref on the
// moved-from local, and the kind escaped-borrow refuses the return of a borrow
// of the local senses.  The read stays out of line, so an optimized build sees
// no dangling pointer of its own.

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
    Senses senses;
    Profiler profiler;
};

[[nodiscard]] Keeper build_keeper() noexcept {
    Senses senses{};
    senses.counts.set(fc::index<0>(), 1);
    Profiler profiler = profiler_of(senses);
    return Keeper{.senses = std::move(senses), .profiler = std::move(profiler)};
}

[[gnu::noipa]] int first_of(Keeper const& keeper) noexcept { return keeper.profiler.first(); }

}  // namespace

int main() {
    Keeper const keeper = build_keeper();
    return first_of(keeper);
}
