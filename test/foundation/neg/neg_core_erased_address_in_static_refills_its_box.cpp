// The destructor of an element reaches the Box that owns the element through
// an erased address in an object of static storage duration.  The end of the
// Box takes its state out and runs the destructor, and the destructor gives
// the Box a new element, which nothing releases.  An erased address is a
// borrow of its object, so the rule view-escape refuses the static object
// that holds it.  The static object is a static local of kept_box(), and the
// rule refuses it at its declaration, so a store through the reference that
// kept_box() gives opens no route.

#include <foundation/core/CallRef.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace fc = ::foundation::core;

namespace {

[[nodiscard]] ::foundation::effects::Alloc allocation() noexcept {
    return ::foundation::effects::testing::test().alloc;
}

[[nodiscard]] fc::ErasedAddress& kept_box() noexcept {
    static fc::ErasedAddress kept{};
    return kept;
}

struct Element {
    bool is_armed = false;
    explicit Element(bool armed) noexcept : is_armed{armed} {}
    Element(Element const&) = delete("one element");
    Element& operator=(Element const&) = delete("one element");
    ~Element() {
        if (is_armed)
            fc::detail::restore_erased_<fc::Box<Element>>(kept_box()) = fc::mint_box<Element>(allocation(), false);
    }
};

}  // namespace

int main() {
    {
        fc::Box<Element> box = fc::mint_box<Element>(allocation(), true);
        kept_box() = fc::mint_erased_address(box);
    }
    return 0;
}
