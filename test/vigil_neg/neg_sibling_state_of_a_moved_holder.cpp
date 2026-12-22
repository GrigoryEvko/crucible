// Negative-compile test. This file must fail to compile.
//
// The holder keeps a state and a Ref of it, as a Vigil keeps its table of leases and
// a context that names the table.  The compiler writes a move of this holder.  The
// move takes the Ref into the new object, and the Ref still names the state of the
// old one.  A Vigil deletes its copy and its move.
//
// Expected diagnostic: a copy or a move leaves the borrow with the old object.

#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {

struct State final {
    ::fixy::HeapArray<int> rows{};
};

class MovesWithItsRef final {
public:
    explicit MovesWithItsRef(State state) noexcept
        : state_{std::move(state)}, reader_{::fixy::erase_brand(::fixy::to(static_cast<State const&>(state_)))} {}
    [[nodiscard]] std::size_t count() const noexcept { return reader_->rows.size(); }

private:
    State state_;
    ::fixy::Ref<State const> reader_;
};

[[maybe_unused]] std::size_t use_holder(State state) noexcept {
    MovesWithItsRef const holder{std::move(state)};
    return holder.count();
}

}  // namespace

int main() { return 0; }
