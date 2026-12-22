#pragma once

// One call of a form on a stack of its own, for the tests that read what the
// call leaves behind or which instructions it runs.
//
//   call_isolated(frame, stack)   runs the form of the frame on the stack.  Each
//                                 register that the form can read holds a value
//                                 that does not change between two calls, and
//                                 the frame holds the call-used registers after
//                                 the return
//   step_isolated(frame, stack)   the same call with the trap flag set, so the
//                                 processor raises SIGTRAP after each instruction
//   frame_of<Form>(state)         the frame of a form void(State&)
//
// The registers of the frame are the call-used registers of the System V ABI
// of x86-64: nine general registers, the vector registers and, with
// AVX-512BW, the mask registers.  The unit that includes the header reads the
// vector registers at its own width, so it has the level of the form.  The
// frame holds no x87 register and no flag.
//
// A form is a function that GCC does not inline into the call, and its one
// argument is the address of its state.

#include <fixy/Core.h>
#include <foundation/Quarantine.h>

#include <cstddef>
#include <cstdint>

namespace ct_call {

// The admission of an mTLS key moves a block of 4 KiB through its frame some
// times, so the stack holds many such blocks.
inline constexpr std::size_t kStackBytes = std::size_t{128} * 1024;
inline constexpr std::size_t kStackWords = kStackBytes / sizeof(std::uint64_t);
inline constexpr std::size_t kGeneralWords = 9;
inline constexpr std::size_t kVectorWords = 32 * 8;
inline constexpr std::size_t kMaskWords = 8;

// The stack of a form, as words.
struct alignas(64) IsolatedStack {
    ::fixy::FixedArray<std::uint64_t, kStackWords> words{};
};

// The words that the call reads and writes at fixed offsets.  top_of asserts
// the offsets of the assembly.
struct alignas(64) CallFrame {
    std::uint64_t function = 0;
    std::uint64_t state = 0;
    std::uint64_t stack_top = 0;
    std::uint64_t saved_stack = 0;
    std::uint64_t saved_base = 0;
    ::fixy::FixedArray<std::uint64_t, 3> reserved{};
    ::fixy::FixedArray<std::uint64_t, kGeneralWords> general{};
    ::fixy::FixedArray<std::uint64_t, 7> reserved_general{};
    ::fixy::FixedArray<std::uint64_t, kVectorWords> vectors{};
    ::fixy::FixedArray<std::uint64_t, kMaskWords> masks{};
};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[isolated-call]: the call puts a form on a stack of its own and reads the registers after it, which only assembly over raw addresses can do")

// The clear of the vector registers before the call, and the copy of them
// into the frame after it, at the level of the unit.  rbx holds the address
// of the frame.
#define CRUCIBLE_CT_EACH_VECTOR_(row)                                                                             \
    row(0) row(1) row(2) row(3) row(4) row(5) row(6) row(7) row(8) row(9) row(10) row(11) row(12) row(13) row(14) \
        row(15)
#define CRUCIBLE_CT_EACH_HIGH_VECTOR_(row)                                                                          \
    row(16) row(17) row(18) row(19) row(20) row(21) row(22) row(23) row(24) row(25) row(26) row(27) row(28) row(29) \
        row(30) row(31)
#define CRUCIBLE_CT_EACH_MASK_(row) row(0) row(1) row(2) row(3) row(4) row(5) row(6) row(7)
#if defined(__AVX512F__) && defined(__AVX512BW__)
#define CRUCIBLE_CT_CLEAR_(n) "vpxorq %%zmm" #n ", %%zmm" #n ", %%zmm" #n "\n"
#define CRUCIBLE_CT_CLEAR_MASK_(n) "kxorq %%k" #n ", %%k" #n ", %%k" #n "\n"
#define CRUCIBLE_CT_KEEP_(n) "vmovdqu64 %%zmm" #n ", 192+64*" #n "(%%rbx)\n"
#define CRUCIBLE_CT_KEEP_MASK_(n) "kmovq %%k" #n ", 2240+8*" #n "(%%rbx)\n"
#define CRUCIBLE_CT_CLEAR_VECTORS_               \
    CRUCIBLE_CT_EACH_VECTOR_(CRUCIBLE_CT_CLEAR_) \
    CRUCIBLE_CT_EACH_HIGH_VECTOR_(CRUCIBLE_CT_CLEAR_) CRUCIBLE_CT_EACH_MASK_(CRUCIBLE_CT_CLEAR_MASK_)
#define CRUCIBLE_CT_KEEP_VECTORS_               \
    CRUCIBLE_CT_EACH_VECTOR_(CRUCIBLE_CT_KEEP_) \
    CRUCIBLE_CT_EACH_HIGH_VECTOR_(CRUCIBLE_CT_KEEP_) CRUCIBLE_CT_EACH_MASK_(CRUCIBLE_CT_KEEP_MASK_) "vzeroupper\n"
#define CRUCIBLE_CT_VECTOR_CLOBBERS_                                                                                \
    "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12",      \
        "xmm13", "xmm14", "xmm15", "xmm16", "xmm17", "xmm18", "xmm19", "xmm20", "xmm21", "xmm22", "xmm23", "xmm24", \
        "xmm25", "xmm26", "xmm27", "xmm28", "xmm29", "xmm30", "xmm31", "k0", "k1", "k2", "k3", "k4", "k5", "k6", "k7"
#else
#if defined(__AVX__)
#define CRUCIBLE_CT_CLEAR_VECTORS_ "vzeroall\n"
#define CRUCIBLE_CT_KEEP_(n) "vmovdqu %%ymm" #n ", 192+64*" #n "(%%rbx)\n"
#define CRUCIBLE_CT_KEEP_VECTORS_ CRUCIBLE_CT_EACH_VECTOR_(CRUCIBLE_CT_KEEP_) "vzeroupper\n"
#else
#define CRUCIBLE_CT_CLEAR_(n) "pxor %%xmm" #n ", %%xmm" #n "\n"
#define CRUCIBLE_CT_CLEAR_VECTORS_ CRUCIBLE_CT_EACH_VECTOR_(CRUCIBLE_CT_CLEAR_)
#define CRUCIBLE_CT_KEEP_(n) "movdqu %%xmm" #n ", 192+64*" #n "(%%rbx)\n"
#define CRUCIBLE_CT_KEEP_VECTORS_ CRUCIBLE_CT_EACH_VECTOR_(CRUCIBLE_CT_KEEP_)
#endif
#define CRUCIBLE_CT_VECTOR_CLOBBERS_                                                                           \
    "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", \
        "xmm13", "xmm14", "xmm15"
#endif

// The step to the stack of the frame, with a fixed value in each register
// that the form can push or read, and the step back.  rbx keeps the address
// of the frame across the call, because the callee keeps it.
#define CRUCIBLE_CT_ENTER_                                                                           \
    "mov %%rsp, 24(%%rbx)\n"                                                                         \
    "mov %%rbp, 32(%%rbx)\n"                                                                         \
    "mov 16(%%rbx), %%rsp\n" CRUCIBLE_CT_CLEAR_VECTORS_ "mov 8(%%rbx), %%rdi\n"                      \
    "mov (%%rbx), %%rax\n"                                                                           \
    "xor %%ecx, %%ecx\n xor %%edx, %%edx\n xor %%esi, %%esi\n xor %%ebp, %%ebp\n xor %%r8d, %%r8d\n" \
    "xor %%r9d, %%r9d\n xor %%r10d, %%r10d\n xor %%r11d, %%r11d\n xor %%r12d, %%r12d\n"              \
    "xor %%r13d, %%r13d\n xor %%r14d, %%r14d\n xor %%r15d, %%r15d\n"
#define CRUCIBLE_CT_LEAVE_                                                                         \
    "mov %%rax, 64(%%rbx)\n mov %%rcx, 72(%%rbx)\n mov %%rdx, 80(%%rbx)\n mov %%rsi, 88(%%rbx)\n"  \
    "mov %%rdi, 96(%%rbx)\n mov %%r8, 104(%%rbx)\n mov %%r9, 112(%%rbx)\n mov %%r10, 120(%%rbx)\n" \
    "mov %%r11, 128(%%rbx)\n" CRUCIBLE_CT_KEEP_VECTORS_ "mov 24(%%rbx), %%rsp\n"                   \
    "mov 32(%%rbx), %%rbp\n"
#define CRUCIBLE_CT_CLOBBERS_                                                                                \
    "rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15", "cc", "memory", \
        CRUCIBLE_CT_VECTOR_CLOBBERS_

// The whole statement: the step to the stack, the call in middle, and the
// step back.  The parse kit reads no macro in a list of clobbers, so the
// statement is a macro too.
#define CRUCIBLE_CT_RUN_(frame_address, middle) \
    asm volatile(CRUCIBLE_CT_ENTER_ middle CRUCIBLE_CT_LEAVE_ : : "b"(frame_address) : CRUCIBLE_CT_CLOBBERS_)

// The frame of the form Form over its state.
template <auto Form, class State>
[[nodiscard]] CallFrame frame_of(State& state) noexcept {
    return CallFrame{.function = __builtin_bit_cast(std::uint64_t, Form),
                     .state = __builtin_bit_cast(std::uint64_t, &state)};
}

// The first word above the stack, less the space of one line.
[[nodiscard]] inline std::uint64_t top_of(IsolatedStack& stack) noexcept {
    static_assert(__builtin_offsetof(CallFrame, general) == 64 && __builtin_offsetof(CallFrame, vectors) == 192
                      && __builtin_offsetof(CallFrame, masks) == 2240,
                  "the assembly of the call names the offsets of the frame");
    return __builtin_bit_cast(std::uint64_t, &stack) + kStackBytes - 64;
}

// The two calls have one body each.  A second copy of the assembly has other
// addresses, so the return address on the stack and the steps outside the form
// would change between two rounds.
[[gnu::noinline, gnu::noclone]] inline void call_isolated(CallFrame& frame, IsolatedStack& stack) noexcept {
    frame.stack_top = top_of(stack);
    CRUCIBLE_CT_RUN_(&frame, "call *%%rax\n");
}

// The trap flag is bit 8 of the flags.  The processor raises the first trap
// after the instruction that follows popfq, and the last one after the popfq
// that clears the flag.
[[gnu::noinline, gnu::noclone]] inline void step_isolated(CallFrame& frame, IsolatedStack& stack) noexcept {
    frame.stack_top = top_of(stack);
    CRUCIBLE_CT_RUN_(&frame, "pushfq\n orq $0x100, (%%rsp)\n popfq\n"
                             "call *%%rax\n"
                             "pushfq\n andq $~0x100, (%%rsp)\n popfq\n");
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace ct_call
