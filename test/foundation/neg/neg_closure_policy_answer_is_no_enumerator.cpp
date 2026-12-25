// Negative-compile test. This file must fail to compile.
//
// The policy of a door holds a number that is no answer of BodyStores.  A door
// with such a policy would check nothing, so check_closure of
// foundation/Closure.h stops the build.

#include <foundation/Closure.h>

#include <cstdint>

namespace {

struct CountsInto {
    int& count;
};

inline constexpr ::foundation::closure::DoorPolicy numbered_policy{
    .crossing = ::foundation::closure::Crossing::ConcurrentThreads,
    .calls = ::foundation::closure::QttGrade::One,
    .stores = __builtin_bit_cast(::foundation::closure::BodyStores, std::uint8_t{7}),
};

}  // namespace

int main() {
    constexpr bool is_admitted =
        ::foundation::closure::check_closure(^^CountsInto, numbered_policy, "run_concurrently").is_admitted();
    return is_admitted ? 0 : 1;
}
