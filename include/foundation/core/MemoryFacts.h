#pragma once

// The facts of a copy or of a fill of a run, which a door gives as a type.
//
//   RunRelation            the two runs of a copy share no byte, or they can
//   relation_v<B, S>       the relation of the runs of two frames, from their
//                          brands
//   StoreClass             the stores of a long copy or fill
//   StoreFact<Class>       a store class as the argument of a door
//   by_start_fact, through_caches, past_caches
//                          the three store facts
//
// A caller names a store fact as the last argument of a door:
//
//     copy(std::move(target), source, past_caches)
//
// The fact is a type, so a call holds no test of it.  A bool or a number is no
// store fact.  A copy with a fact compiles for two runs apart only: a store past
// the caches can go behind a load of the same copy, and the copy of two runs
// that can overlap keeps the class of the start fact.  A fill reads no run, so
// it takes each fact.
//
// The header holds no form and no body, so a header can name a fact without the
// compile time of foundation/core/MemoryForms.h.

#include <cstdint>
#include <type_traits>

namespace foundation::os {

// Two runs of a copy: they share no byte, or they can.
enum class RunRelation : std::uint8_t {
    apart,
    may_overlap,
};

// The stores of a copy of two ranges apart or of a fill, of more than eight
// chunks.  A shorter one stores through the caches in each class.
//
//   by_start_fact   past the caches from the count of the start fact on, and
//                   through the caches below it.  A fill has no such count,
//                   so it stores through the caches
//   through_caches  through the caches at each size, because a core reads the
//                   target soon
//   past_caches     past the caches at each size, because no core reads the
//                   target soon
//
// On aarch64 each class stores through the caches.
enum class StoreClass : std::uint8_t {
    by_start_fact,
    through_caches,
    past_caches,
};

}  // namespace foundation::os

namespace foundation::core {

// The store class of a call of a door of the Region family.
template <::foundation::os::StoreClass Class>
struct StoreFact final {
    static constexpr ::foundation::os::StoreClass value = Class;
};

inline constexpr StoreFact<::foundation::os::StoreClass::by_start_fact> by_start_fact{};
inline constexpr StoreFact<::foundation::os::StoreClass::through_caches> through_caches{};
inline constexpr StoreFact<::foundation::os::StoreClass::past_caches> past_caches{};

// The relation of the runs of two frames.  Two different brands name the frames
// of two owners, and the runs of two owners share no byte (the alias proof of
// foundation/core/Frame.h).  One brand proves no difference.
template <class Brand, class SourceBrand>
inline constexpr ::foundation::os::RunRelation relation_v =
    std::is_same_v<Brand, SourceBrand> ? ::foundation::os::RunRelation::may_overlap
                                       : ::foundation::os::RunRelation::apart;

}  // namespace foundation::core
