// The compile-time checks of foundation/core/AtomicWord.h.

#include <foundation/core/AtomicWord.h>

#include <cstdint>

namespace foundation::core::detail::atomic_word_checks {

enum class Phase : std::uint8_t {
    idle,
    busy,
};

// A raw word is an integer, an enum or a pointer, not cv-qualified, whose
// atomic operations take no lock.  A float, a class and a const word are no
// raw word.
struct Pair {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
};
static_assert(RawAtomicWord<std::uint8_t> && RawAtomicWord<std::int64_t> && RawAtomicWord<Phase> && RawAtomicWord<int*>
              && RawAtomicWord<void (*)()>);
static_assert(!RawAtomicWord<float> && !RawAtomicWord<double> && !RawAtomicWord<Pair>);
static_assert(!RawAtomicWord<std::uint64_t const> && !RawAtomicWord<std::uint64_t volatile>);

// Each order is the order of its builtin.
static_assert(static_cast<int>(WordOrder::relaxed) == __ATOMIC_RELAXED
              && static_cast<int>(WordOrder::acquire) == __ATOMIC_ACQUIRE
              && static_cast<int>(WordOrder::release) == __ATOMIC_RELEASE
              && static_cast<int>(WordOrder::acq_rel) == __ATOMIC_ACQ_REL
              && static_cast<int>(WordOrder::seq_cst) == __ATOMIC_SEQ_CST);

// A load takes no release order, and a store takes no acquire order.
static_assert(LoadOrder<WordOrder::relaxed> && LoadOrder<WordOrder::acquire> && LoadOrder<WordOrder::seq_cst>);
static_assert(!LoadOrder<WordOrder::release> && !LoadOrder<WordOrder::acq_rel>);
static_assert(StoreOrder<WordOrder::relaxed> && StoreOrder<WordOrder::release> && StoreOrder<WordOrder::seq_cst>);
static_assert(!StoreOrder<WordOrder::acquire> && !StoreOrder<WordOrder::acq_rel>);

// The failure of a compare-and-swap is a load, and it is not stronger than
// the success.
static_assert(CasOrders<WordOrder::acq_rel, WordOrder::acquire> && CasOrders<WordOrder::seq_cst, WordOrder::relaxed>
              && CasOrders<WordOrder::relaxed, WordOrder::relaxed>);
static_assert(!CasOrders<WordOrder::acq_rel, WordOrder::acq_rel> && !CasOrders<WordOrder::relaxed, WordOrder::acquire>
              && !CasOrders<WordOrder::seq_cst, WordOrder::release>);

// A fence takes each order that has an effect.
template <WordOrder Order>
concept FenceOrder = requires { fence_words<Order>(); };
static_assert(FenceOrder<WordOrder::acquire> && FenceOrder<WordOrder::release> && FenceOrder<WordOrder::acq_rel>
              && FenceOrder<WordOrder::seq_cst> && !FenceOrder<WordOrder::relaxed>);

}  // namespace foundation::core::detail::atomic_word_checks
