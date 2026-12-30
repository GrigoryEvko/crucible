// A text with the word UntilReplaced takes a text of a function.  The text of a
// different holder ends with that holder, so an assignment of it does not compile.

#include <foundation/core/Grow.h>
#include <foundation/core/Storage.h>

#include <utility>

namespace core = ::foundation::core;

struct Holder {
    core::HeapTextOf<core::UntilReplaced> part;
};

int main() {
    Holder first{core::freeze(core::mint_grow_text(4))};
    Holder second{core::freeze(core::mint_grow_text(4))};
    first.part = std::move(second.part);
    return static_cast<int>(first.part.size());
}
