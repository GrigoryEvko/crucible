#include <crucible/cntp/_wip/Sharp.h>

// The key of a declared plan or dispatch has a private constructor, and its
// one friend is the door of the three mints of SHARP.  A file that writes the
// key at the keyed retag does not compile, so no file declares a dispatch that
// no check of a recipe gave.

int main() {
    namespace shp = crucible::cntp::_wip::sharp;

    shp::DeclaredSharpDispatch const dispatch =
        ::fixy::retag<shp::declared::Sharp>(::fixy::mint_tagged<shp::wip_source::Sharp>(shp::SharpDispatchResult{
                                                .fallback = shp::SharpFallback::None, .participant_count = 8}),
                                            shp::detail::SharpKey{});
    (void)dispatch;
    return 0;
}
