#pragma once

// A write of the FP control register from outside the base, for the tests of
// foundation/os/FpControl.h and of the mode of a job of a pool.  An op of
// PyTorch or a function of the C library makes such a write, with no scope of
// the base.

#include <foundation/Quarantine.h>

#include <cstdint>

namespace foreign_fp {

// The bits that a foreign write clears in the register of the calling thread,
// and the bits that it sets after that.  Each setting of both targets lies in
// the low 32 bits.
struct ForeignWrite {
    std::uint32_t cleared = 0;
    std::uint32_t set = 0;
};

// The flush of subnormal results, as torch.set_flush_denormal(True) sets it,
// and the write that ends it.
#if defined(__x86_64__)
inline constexpr std::uint32_t kFlushBit = std::uint32_t{1} << 15;
#else
inline constexpr std::uint32_t kFlushBit = std::uint32_t{1} << 24;
#endif
inline constexpr ForeignWrite kSetFlush{.set = kFlushBit};
inline constexpr ForeignWrite kClearFlush{.cleared = kFlushBit};

// The rounding toward zero, as fesetround(FE_TOWARDZERO) sets it.
#if defined(__x86_64__)
inline constexpr ForeignWrite kSetRoundToZero{.set = std::uint32_t{3} << 13};
#else
inline constexpr ForeignWrite kSetRoundToZero{.set = std::uint32_t{3} << 22};
#endif

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[foreign-fp-write]: a write of the FP control register from outside the base, as foreign code makes")

// Writes the register of the calling thread, with no scope of the base.
[[gnu::noipa]] inline void write_from_outside(ForeignWrite write) noexcept {
#if defined(__x86_64__)
    __builtin_ia32_ldmxcsr((__builtin_ia32_stmxcsr() & ~write.cleared) | write.set);
#else
    std::uint64_t value = 0;
    asm volatile("mrs %0, fpcr" : "=r"(value));
    value = (value & ~std::uint64_t{write.cleared}) | write.set;
    asm volatile("msr fpcr, %0" : : "r"(value) : "memory");
#endif
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace foreign_fp
