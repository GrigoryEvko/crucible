// Each keyed door of a band takes only the key of BandDoor.  A class of the
// caller that writes the value of a band in place with a key of its own does
// not compile, so no write changes a value under the tier of its mint.

#include <fixy/Bands.h>

namespace {

struct my_door {
    static void rewrite(fixy::numerical_tier::Bitexact<int>& band) noexcept {
        band.peek_mut(::foundation::algebra::grade_key<my_door>{}) = 7;
    }
};

}  // namespace

int main() {
    auto band = fixy::mint_band<fixy::numerical_tier::Bitexact<int>>(1);
    my_door::rewrite(band);
    return band.peek();
}
