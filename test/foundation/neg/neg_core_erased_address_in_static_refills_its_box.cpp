// The destructor of an element reaches the Box that owns the element through
// an erased address in an object of static storage duration.  The end of the
// Box takes its state out and runs the destructor, and the destructor gives
// the Box a new element, which nothing releases.  An erased address is a
// borrow of its object, so the rule view-escape refuses the static object
// that holds it.

#include <foundation/core/CallRef.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace fc = ::foundation::core;

namespace {

[[nodiscard]] ::foundation::effects::Alloc allocation() noexcept {
    return ::foundation::effects::testing::test().alloc;
}

fc::ErasedAddress kept_box{};

struct Element {
    bool is_armed = false;
    explicit Element(bool armed) noexcept : is_armed{armed} {}
    Element(Element const&) = delete("one element");
    Element& operator=(Element const&) = delete("one element");
    ~Element() {
        if (is_armed) kept_box.restore<fc::Box<Element>>() = fc::mint_box<Element>(allocation(), false);
    }
};

}  // namespace

int main() {
    {
        fc::Box<Element> box = fc::mint_box<Element>(allocation(), true);
        kept_box = fc::mint_erased_address(box);
    }
    return 0;
}
