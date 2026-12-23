// The probes of a push of an item that its caller built right before.
//
// test/shape/check_fresh_push.py compiles this unit with its own command of the compile
// database, and it reads the loads and the stores of the frame of each probe.  Each probe
// builds an item member by member in its frame and then pushes it.  The copy of the push
// loads each part with the width of its store (foundation/core/FreshCopy.h), so no load
// waits for the store queue.  store_wide_item copies the same item as the compiler likes.
// It is the control: the check must see its wide load.
//
// Each probe is [[gnu::used]] and [[gnu::noinline]], so the compiler emits it, and it is
// static, so its name stays in this unit.

#include <fixy/concurrent/SpscRing.h>

#include <foundation/SoleWriterProof.h>

#include <cstdint>

namespace crucible::shape {

// The one maker of the proofs of the ring of the probes.
struct FreshOwner final {
    [[nodiscard]] static constexpr ::fixy::SoleWriterProof<FreshOwner, ::fixy::concurrent::SpscProducerRole>
    producer() noexcept {
        return {};
    }
};

// Two items of 32 bytes: one with members of 8 bytes and one with members of 4.
struct WordItem final {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::uint64_t third = 0;
    std::uint64_t fourth = 0;
};
struct HalfItem final {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    std::uint32_t third = 0;
    std::uint32_t fourth = 0;
    std::uint32_t fifth = 0;
    std::uint32_t sixth = 0;
    std::uint32_t seventh = 0;
    std::uint32_t eighth = 0;
};

// Each write below is volatile, so the compiler keeps one store for each member, and it
// reads the item from the frame after them.
[[gnu::always_inline]] inline void build(WordItem volatile& item, std::uint64_t number) noexcept {
    item.first = number;
    item.second = number + 1;
    item.third = number + 2;
    item.fourth = number + 3;
}
[[gnu::always_inline]] inline void build(HalfItem volatile& item, std::uint32_t number) noexcept {
    item.first = number;
    item.second = number + 1;
    item.third = number + 2;
    item.fourth = number + 3;
    item.fifth = number + 4;
    item.sixth = number + 5;
    item.seventh = number + 6;
    item.eighth = number + 7;
}

template <class Item>
using Cells = ::fixy::concurrent::SpscRing<Item, 64, FreshOwner>;

[[gnu::used, gnu::noinline]] static bool
push_words_into_cells(Cells<WordItem>& ring, Cells<WordItem>::ProducerPosition& own, std::uint64_t number) noexcept {
    WordItem item{};
    build(item, number);
    return ring.try_push_proven(FreshOwner::producer(), own, item);
}
[[gnu::used, gnu::noinline]] static bool
push_halves_into_cells(Cells<HalfItem>& ring, Cells<HalfItem>::ProducerPosition& own, std::uint32_t number) noexcept {
    HalfItem item{};
    build(item, number);
    return ring.try_push_proven(FreshOwner::producer(), own, item);
}

// The control: the copy that the compiler picks for an item of 32 bytes.
[[gnu::used, gnu::noinline]] static void store_wide_item(WordItem& target, std::uint64_t number) noexcept {
    WordItem item{};
    build(item, number);
    target = item;
}

}  // namespace crucible::shape
