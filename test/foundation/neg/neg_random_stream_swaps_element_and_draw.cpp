// Negative-compile test. This file must fail to compile.
//
// The element and the draw of a block are two types, because both are counts from
// zero.  With the two swapped, the draw 1 of the element 0 would be the draw 0 of the
// element 1, so two elements would get equal values.
//
// Expected diagnostic: no conversion from RandomDraw to RandomElement.

#include <foundation/core/RandomStream.h>

int main() {
    ::foundation::core::RandomStream const stream = ::foundation::core::mint_random_stream(
        ::foundation::core::RandomSeed{1}, ::foundation::core::RandomRegion{2}, ::foundation::core::RandomOp{3});
    auto const block = stream.block(::foundation::core::RandomDraw{1}, ::foundation::core::RandomElement{0});
    static_cast<void>(block);
    return 0;
}
