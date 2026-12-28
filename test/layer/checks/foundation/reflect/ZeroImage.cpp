// The compile-time checks of foundation/reflect/ZeroImage.h.

#include <foundation/reflect/ZeroImage.h>

#include <foundation/ByteSeal.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>

#include <cstdint>

namespace foundation::reflect::zero_image_checks {

enum class State : std::uint8_t {
    clean,
    dirty,
};

// Each scalar of T{} is zero: a word, an enumerator of value zero, +0, a
// nested record and the elements of an array.
struct Inner {
    std::uint32_t count = 0;
    State state{State::clean};
};
struct Zeroed {
    std::uint64_t word = 0;
    Inner inner{};
    ::foundation::core::FixedArray<Inner, 2> array{};
    double rate = 0.0;
};
static_assert(ZeroImage<Zeroed> && ZeroImage<Inner>);

// A record that lives at its place: no copy, an atomic, a private member and
// a seal.
class Placed {
    ::foundation::core::Atomic<std::uint64_t> head_{std::uint64_t{0}};
    std::uint64_t tail_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

public:
    constexpr Placed() noexcept = default;
    Placed(Placed const&) = delete("a placed record lives at its place");
};
static_assert(ZeroImage<Placed>);

// An initializer of a value other than zero breaks the image, at each depth.
struct NonzeroWord {
    std::uint64_t word = 1;
};
struct NonzeroState {
    Inner inner{.count = 0, .state = State::dirty};
};
struct NonzeroAtomic {
    ::foundation::core::Atomic<std::uint32_t> count{std::uint32_t{7}};
};
struct NegativeZero {
    double rate = -0.0;
};
static_assert(!ZeroImage<NonzeroWord> && !ZeroImage<NonzeroState>);
static_assert(!ZeroImage<NonzeroAtomic> && !ZeroImage<NegativeZero>);

// The null value of a pointer to a data member has no zero byte.
static_assert(!ZeroImage<::foundation::core::FixedArray<decltype(&Inner::count), 1>>);
static_assert(ZeroImage<::foundation::core::FixedArray<decltype(Inner::count), 1>>);

// A scalar is no record of the gate.
static_assert(!ZeroImage<int> && !ZeroImage<std::uint64_t>);

}  // namespace foundation::reflect::zero_image_checks
