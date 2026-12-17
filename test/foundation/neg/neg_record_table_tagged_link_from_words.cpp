// Negative-compile test.  This file must fail to compile.
//
// The head of a lock-free stack of records holds a link and a tag.  Only a
// move of a head and the atomic cell make one, so each word of a head came
// from a Built.  A head built from two numbers would name a record that no
// build built, so it does not compile.
//
// Expected diagnostic: the private constructor of TaggedLink.

#include <foundation/alloc/Records.h>

#include <cstdint>

namespace {

struct Sample final {
    std::uint64_t value = 0;
};

struct SampleTag final {};

}  // namespace

int main() {
    ::foundation::alloc::TaggedLink<Sample, SampleTag> const head{std::uint32_t{1}, std::uint32_t{4}};
    return head.link().is_none() ? 0 : 1;
}
