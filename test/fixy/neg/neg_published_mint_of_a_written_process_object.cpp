// Negative compile test.  This file must fail to compile.
//
// A Published gives its object only as const, and no code writes the object while the
// Published names it (fixy/handle/Published.h).  A const Ref with the brand of static storage
// tells that no thread writes the object.  Code can write the object below, so the mint
// refuses its Ref, and the refusal tells why.

#include <fixy/handle/Published.h>

#include <foundation/core/Ref.h>

#include "../publish_stage.h"

namespace {

struct Plain {
    int value = 0;
};

using PublishesPlain = ::crucible_test::PublishStage<Plain>;

constinit Plain written_object{.value = 1};

}  // namespace

int main() {
    const auto published =
        ::fixy::handle::mint_published(PublishesPlain::open(), ::foundation::core::ref_of_static<^^written_object>());
    return published.get().value;
}
