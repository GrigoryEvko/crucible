#include <crucible/cntp/_wip/Sharp.h>

// A dispatch under the public source tag is not a declared dispatch.  The tag
// of a declared dispatch is keyed, so only a mint of SHARP gives one, and a
// copy of the old mint_tagged call does not compile.  The dispatch of the copy
// claims no fallback, which only eligibility_check gives after it read the
// laws of the recipe.

int main() {
    namespace shp = crucible::cntp::_wip::sharp;

    shp::DeclaredSharpDispatch const dispatch = ::fixy::mint_tagged<shp::wip_source::Sharp>(
        shp::SharpDispatchResult{.fallback = shp::SharpFallback::None, .participant_count = 8});
    (void)dispatch;
    return 0;
}
