// A PublishSlot keeps the address of the object of its last publish.
//
// Violation: a closure captures the slot of its caller by a const reference and reads
// that address.  It stores a View of its own array in the object.  The object belongs
// to the caller, which then reads the array after its end.
//
// Expected diagnostic: each object that the address can name belongs to the caller of
// the closure, so the kind stored-borrow of the rule view-escape refuses the store of a
// borrow of the local.

#include <fixy/handle/PublishOnce.h>
#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>

#include <utility>

namespace {

namespace fc = ::foundation::core;

struct Keeper {
    fc::View<int const> note{};
};

}  // namespace

int main() {
    Keeper keeper{};
    ::fixy::handle::PublishSlot<Keeper> slot{};
    slot.publish(fc::to(keeper));
    auto const keep = [&shared = std::as_const(slot)]() noexcept {
        fc::FixedArray<int, 4> const local{7, 7, 7, 7};
        shared.observe()->note = local.view();
    };
    keep();
    for (int const number : keeper.note)
        return number;
    return 0;
}
