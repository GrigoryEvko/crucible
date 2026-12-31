#pragma once

// The names of the test and the fixtures of a shared arena: an arena of kernels, and an arena of
// nodes whose objects own a share of it (foundation/core/ArenaShare.h).

#include <foundation/core/ArenaShare.h>
#include <foundation/core/Array.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/SharedArena.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

struct[[= ::foundation::brand::arena_family_brand{}]] KernelTag final {};
struct[[= ::foundation::brand::arena_family_brand{}]] NodeTag final {};

struct Kernel final {
    ::foundation::core::FixedArray<std::uint64_t, 8> words{};

    [[nodiscard]] static Kernel of(std::uint64_t mark) noexcept {
        Kernel made{};
        made.words.fill(mark);
        return made;
    }
    [[nodiscard]] bool is_of(std::uint64_t mark) const noexcept {
        for (std::uint64_t const word : words)
            if (word != mark) return false;
        return true;
    }
};

using KernelRef = ::foundation::core::Ref<Kernel const, KernelTag>;
using KernelShare = ::foundation::core::ArenaKept<Kernel const, KernelTag>;
using KernelSlot = ::foundation::core::KeptSlot<Kernel const, KernelTag>;

struct Node final {
    explicit Node(::foundation::core::ArenaBuildKey<NodeTag, Node> /*key*/) noexcept
        : compiled{::foundation::core::kept_slot_key<Node, NodeTag>{}, *this} {}
    std::uint64_t id = 0;
    KernelSlot compiled;
};

inline constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// A small block, so the arenas of a test get more than one.
inline constexpr ::foundation::core::ArenaBlockSize kBlock{
    ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{std::size_t{256}}};
