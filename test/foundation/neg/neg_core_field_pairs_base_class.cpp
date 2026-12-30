// Negative compile test.  This file must fail to compile.
//
// The fields of a base class are fields of the class.  The base Node has the field
// parent, and the image has none, so an edit of the base that forgets the image stops
// the build, and the error names the field with its class.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Rule {};

struct Node {
    std::uint64_t hash = 0;
    std::uint32_t parent = 0;
};

struct Op : Node {
    std::uint32_t kernel = 0;
};

struct OpImage {
    std::uint64_t hash = 0;
    std::uint32_t kernel = 0;
};

int main() {
    Op const op{};
    return static_cast<int>(::foundation::core::gather_fields<OpImage, Rule>(op).kernel);
}
