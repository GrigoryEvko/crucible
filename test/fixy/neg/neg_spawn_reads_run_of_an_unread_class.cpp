// An input of a parallel loop is a run of a class that holds only an unnamed
// bit-field (reads() of fixy/concurrent/Spawn.h).  The class is not empty, and
// reflection shows no base and no member of it, so the walk cannot tell if an
// element names an object past its own bytes (holds_address_ of
// foundation/core/Choice.h).  The walk gives no answer for such a class: it
// stops the build and names the class.

#include <fixy/Core.h>
#include <fixy/concurrent/Spawn.h>

namespace unshown_element {

struct[[= ::foundation::transfer::shareable{}]] Unshown {
    unsigned : 8;
};

}  // namespace unshown_element

int main() {
    ::fixy::FixedArray<unshown_element::Unshown, 2> const items{};
    ::fixy::View<unshown_element::Unshown const, 2> const run = items.view();
    [[maybe_unused]] auto inputs = ::fixy::spawn::reads(run);
    return 0;
}
