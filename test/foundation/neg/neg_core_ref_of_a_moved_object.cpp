// A call whose parameter CRUCIBLE_LIFETIMEBOUND marks gives a profiler that
// keeps a Ref of its senses.  The senses hold their counts in their own bytes,
// so a move of the senses into a second local copies the counts, and the Ref
// still names the moved-from source.  The kind stale-borrow of the rule
// view-escape refuses a read of the profiler after the move.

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

}  // namespace

int main() {
    Senses senses{};
    senses.counts.set(fc::index<0>(), 1);
    Profiler const profiler = profiler_of(senses);
    Senses moved{std::move(senses)};
    moved.counts.set(fc::index<0>(), 9);
    return profiler.first() + moved.counts.at(fc::index<0>());
}
