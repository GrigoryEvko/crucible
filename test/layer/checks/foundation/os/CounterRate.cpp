// The compile-time checks of foundation/os/CounterRate.h.

#include <foundation/os/CounterRate.h>

#include <cstdint>

namespace foundation::os {

#if defined(__x86_64__)

// A core that gives the vendor words of Intel, no hypervisor, and the words
// counter in leaf 0x15, its largest leaf.
struct CounterCoreForCheck {
    CpuidWords counter{};

    [[nodiscard]] constexpr CpuidWords words(std::uint32_t leaf, std::uint32_t /*subleaf*/) const noexcept {
        if (leaf == 0) return CpuidWords{.eax = 0x15, .ebx = 0x756E6547U, .ecx = 0x6C65746EU, .edx = 0x49656E69U};
        return leaf == 0x15 ? counter : CpuidWords{};
    }
};

// A crystal of 24 MHz with the ratio 200 / 2 gives 2.4 GHz.
static_assert(decode_counter_rate(CounterCoreForCheck{CpuidWords{.eax = 2, .ebx = 200, .ecx = 24000000, .edx = 0}})
              == tick_rate_of(SpinCounterTicks{std::uint64_t{2400000000}}, WaitNanoseconds{std::uint64_t{1000000000}}));

// Each word of zero gives the rate of zero, and nothing divides by it.
static_assert(decode_counter_rate(CounterCoreForCheck{CpuidWords{.eax = 0, .ebx = 200, .ecx = 24000000, .edx = 0}})
              == TickRate{});
static_assert(decode_counter_rate(CounterCoreForCheck{CpuidWords{.eax = 2, .ebx = 0, .ecx = 24000000, .edx = 0}})
              == TickRate{});
static_assert(decode_counter_rate(CounterCoreForCheck{CpuidWords{.eax = 2, .ebx = 200, .ecx = 0, .edx = 0}})
              == TickRate{});

#endif

}  // namespace foundation::os
