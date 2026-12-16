// The checked read of a clock image needs a tag that declares its number.
// The axis word of the image reads that number and no name, and a tag with
// no number has no word that survives a rename.  A context that owns IO does
// not help.

#include <foundation/algebra/lattices/HappensBefore.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/ImageRead.h>

namespace neg_happens_before_image_without_number_types {
struct UnnumberedClock {};
}  // namespace neg_happens_before_image_without_number_types

int main() {
    namespace fe = ::foundation::effects;
    namespace fl = ::foundation::algebra::lattices;
    using HB = fl::HappensBeforeLattice<2, neg_happens_before_image_without_number_types::UnnumberedClock>;
    fe::Ctx<fe::Test, fe::Row<fe::Effect::Test, fe::Effect::IO>> const scope{fe::testing::test()};
    HB::image_type const image{};
    auto const read = fe::mint_from_image<HB>(scope, image);
    return read.is_ok() ? 0 : 1;
}
