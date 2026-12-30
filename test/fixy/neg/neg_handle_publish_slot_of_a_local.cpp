// A PublishSlot keeps the address of the object of its last publish.
//
// Violation: the function publishes an object of its own frame in the slot of
// its caller.  The caller then reads the object after its end.
//
// Expected diagnostic: the mark on the parameter of publish tells that the slot
// keeps the borrow, so the kind stored-borrow of the rule view-escape refuses
// the store of a borrow of the local.

#include <fixy/handle/PublishOnce.h>
#include <foundation/core/Ref.h>

namespace {

namespace h = ::fixy::handle;

struct Payload {
    int value = 5;
};

void publish_local(h::PublishSlot<Payload const>& slot) noexcept {
    Payload const payload{};
    slot.publish(::foundation::core::to(payload));
}

}  // namespace

int main() {
    h::PublishSlot<Payload const> slot{};
    publish_local(slot);
    return slot.observe()->value;
}
