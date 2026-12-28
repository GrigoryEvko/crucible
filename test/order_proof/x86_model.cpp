// The model of x86-64 with the recorder behind its float operations and its
// memory (x86_model.h).
//
// The library of the model holds a weak definition of each extern function of
// the class x86::Model.  The definitions in this unit take their place in the
// link.  The model calls them on itself, and each object of the class that
// this unit makes is a RecordingModel.

#include "x86_model.h"

#include "host_memory.h"
#include "x86_code.h"
#include "x86_recorder.h"

#include <fixy/Core.h>
#include <foundation/Quarantine.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::order {

namespace {

using GeneralWords = ::fixy::FixedArray<std::uint64_t, 16>;

// The address that a call returns to.  No code of the library has it, so a
// return to it is the end of the call.
constexpr std::uint64_t kReturnAddress = 0xDEAD0000;

// Clears the stack of a call, writes the return address on it, and gives the
// general registers at the entry: the stack pointer, 8 below a multiple of
// 16, and the two arguments.
[[nodiscard]] GeneralWords enter_call(ModelCall const& call) noexcept {
    write_at<std::byte>(call.stack_begin, call.stack_end - call.stack_begin,
                        [](auto run) noexcept { ::fixy::fill(std::move(run), std::byte{0}); });
    std::uint64_t const top = (call.stack_end & ~std::uint64_t{63}) - 64 - 8;
    store_word(top, sizeof kReturnAddress, kReturnAddress);
    GeneralWords registers{};
    registers.set(::fixy::index<4>(), top);
    registers.set(::fixy::index<6>(), call.second_argument);
    registers.set(::fixy::index<7>(), call.first_argument);
    return registers;
}

// Writes the general registers to the address of the registers of a model.
void write_registers(std::uint64_t address, GeneralWords const& registers) noexcept {
    write_at<std::uint64_t>(address, registers.size(), [&registers](auto run) noexcept {
        ::fixy::copy(std::move(run), registers.view()).expect("the model has sixteen general registers");
    });
}

// A copy of the words of a view, with zero after them.
template <std::size_t N>
[[nodiscard]] ::fixy::FixedArray<std::uint64_t, N> copy_words(::fixy::View<std::uint64_t const> words) noexcept {
    ::fixy::FixedArray<std::uint64_t, N> copy{};
    copy.copy_window(0, words.prefix_up_to(N)).expect("the copy has room for each word");
    return copy;
}

// The vector registers, whose limbs limbs_of(number) gives.  A register with
// no bit above a limb has no limb there.
template <class LimbsOf>
[[nodiscard]] ::fixy::FixedArray<VectorWords, 32> copy_vectors(LimbsOf const& limbs_of) noexcept {
    ::fixy::FixedArray<VectorWords, 32> vectors{};
    for (std::size_t number = 0; number < vectors.size(); ++number) {
        vectors.set(::fixy::Index<32>::check(number).expect("the number is below the count"),
                    ::fixy::bit_cast<VectorWords>(copy_words<8>(limbs_of(number))));
    }
    return vectors;
}

// Steps the model from the entry of the call to its return, or to the first
// refusal, and gives the offset of the last instruction.  read_state() gives
// the state of the model, and step() runs one instruction.
template <class ReadState, class Step>
[[nodiscard]] std::uint64_t run_to_return(X86Code const& code, X86Recorder& recorder, ModelCall const& call,
                                          ReadState const& read_state, Step const& step) noexcept {
    MachineState state = read_state();
    std::uint64_t offset = call.entry;
    while (!recorder.is_refused() && state.next != kReturnAddress) {
        offset = state.next - call.base;
        if (!code.has_instruction(offset)) {
            recorder.refuse("a jump out of the code of the library", offset);
            break;
        }
        Instruction const instruction = code.instruction_at(offset);
        recorder.begin_step(instruction, state);
        if (recorder.is_refused()) break;
        step();
        state = read_state();
        recorder.end_step(instruction, state);
    }
    recorder.end_run();
    return offset;
}

}  // namespace

}  // namespace crucible::test::order

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[sail-x86-model](downcast): the class of the generated model and its C runtime")

#include <sail_x86_model.h>
#include <x86-helpers.h>

namespace {

namespace order = ::crucible::test::order;
using order::Relation;
using order::TermKind;
using order::Width;

// The model with the recorder of its run.
struct RecordingModel final : x86::Model {
    order::X86Recorder& recorder;
};

[[nodiscard]] order::X86Recorder& recorder_of(x86::Model* model) noexcept {
    return static_cast<RecordingModel*>(model)->recorder;
}

[[nodiscard]] x86::zFPCompareResult result_of(Relation relation) noexcept {
    return relation == Relation::Less    ? x86::zFP_LT
         : relation == Relation::Greater ? x86::zFP_GT
         : relation == Relation::Equal   ? x86::zFP_EQ
                                         : x86::zFP_UNORDERED;
}

[[nodiscard]] std::uint64_t refuse_estimate(x86::Model* model) noexcept {
    return recorder_of(model).refuse_operation("the result is an estimate that differs between processors");
}

}  // namespace

namespace x86 {

// The float operations.
#define CRUCIBLE_ORDER_BINARY(name, kind)                                     \
    uint64_t Model::z__f32_##name(uint64_t a, uint64_t b) {                   \
        return recorder_of(this).record(TermKind::kind, Width::Single, a, b); \
    }                                                                         \
    uint64_t Model::z__f64_##name(uint64_t a, uint64_t b) {                   \
        return recorder_of(this).record(TermKind::kind, Width::Double, a, b); \
    }
CRUCIBLE_ORDER_BINARY(add, Add)
CRUCIBLE_ORDER_BINARY(sub, Subtract)
CRUCIBLE_ORDER_BINARY(mul, Multiply)
CRUCIBLE_ORDER_BINARY(div, Divide)
#undef CRUCIBLE_ORDER_BINARY

#define CRUCIBLE_ORDER_FUSED(name, kind)                                         \
    uint64_t Model::z__f32_##name(uint64_t a, uint64_t b, uint64_t c) {          \
        return recorder_of(this).record(TermKind::kind, Width::Single, a, b, c); \
    }                                                                            \
    uint64_t Model::z__f64_##name(uint64_t a, uint64_t b, uint64_t c) {          \
        return recorder_of(this).record(TermKind::kind, Width::Double, a, b, c); \
    }
CRUCIBLE_ORDER_FUSED(fmadd, Fuse)
CRUCIBLE_ORDER_FUSED(fmsub, FuseSubtract)
CRUCIBLE_ORDER_FUSED(fnmadd, NegatedFuse)
CRUCIBLE_ORDER_FUSED(fnmsub, NegatedFuseSubtract)
#undef CRUCIBLE_ORDER_FUSED

uint64_t Model::z__f32_sqrt(uint64_t a) { return recorder_of(this).record(TermKind::SquareRoot, Width::Single, a); }
uint64_t Model::z__f64_sqrt(uint64_t a) { return recorder_of(this).record(TermKind::SquareRoot, Width::Double, a); }
uint64_t Model::z__f32_to_f64(uint64_t a) { return recorder_of(this).record(TermKind::Widen, Width::Double, a); }
uint64_t Model::z__f64_to_f32(uint64_t a) { return recorder_of(this).record(TermKind::Narrow, Width::Single, a); }

// MINPS and MAXPS give the second operand for an unordered pair and for an
// equal one.
uint64_t Model::z__f32_min(uint64_t a, uint64_t b) {
    return recorder_of(this).compare(Width::Single, a, b) == Relation::Less ? a : b;
}
uint64_t Model::z__f32_max(uint64_t a, uint64_t b) {
    return recorder_of(this).compare(Width::Single, a, b) == Relation::Greater ? a : b;
}
uint64_t Model::z__f64_min(uint64_t a, uint64_t b) {
    return recorder_of(this).compare(Width::Double, a, b) == Relation::Less ? a : b;
}
uint64_t Model::z__f64_max(uint64_t a, uint64_t b) {
    return recorder_of(this).compare(Width::Double, a, b) == Relation::Greater ? a : b;
}
zFPCompareResult Model::z__f32_compare(uint64_t a, uint64_t b) {
    return result_of(recorder_of(this).compare(Width::Single, a, b));
}
zFPCompareResult Model::z__f64_compare(uint64_t a, uint64_t b) {
    return result_of(recorder_of(this).compare(Width::Double, a, b));
}

// The instructions whose result the instruction set leaves open.
uint64_t Model::z__f32_rcp(uint64_t) { return refuse_estimate(this); }
uint64_t Model::z__f32_rsqrt(uint64_t) { return refuse_estimate(this); }
uint64_t Model::z__f32_rcp14(uint64_t) { return refuse_estimate(this); }
uint64_t Model::z__f64_rcp14(uint64_t) { return refuse_estimate(this); }
uint64_t Model::z__f32_rsqrt14(uint64_t) { return refuse_estimate(this); }
uint64_t Model::z__f64_rsqrt14(uint64_t) { return refuse_estimate(this); }
uint64_t Model::z__vdpbf16ps_elem(uint64_t, uint64_t, uint64_t) {
    return recorder_of(this).refuse_operation("VDPBF16PS is one function of the model, so its order is not visible");
}

// The memory.  The recorder does each access, and a refused run ends after its
// instruction.
void Model::z__read_mem(lbits* out, uint64_t address, sail_int bits) {
    order::AccessWords const words = recorder_of(this).read_memory(address, mpz_get_ui(bits) / 8);
    mpz_import(*out->bits, words.size(), -1, sizeof(mp_limb_t), 0, 0, ::foundation::core::foreign_first(words.view()));
    out->len = mpz_get_ui(bits);
}

unit Model::z__write_mem(uint64_t address, sail_int bits, lbits data) {
    recorder_of(this).write_memory(address, mpz_get_ui(bits) / 8,
                                   order::copy_words<order::AccessWords{}.size()>(::fixy::mint_foreign_view(
                                       mpz_limbs_read(*data.bits), ::fixy::ElementCount{mpz_size(*data.bits)})));
    return UNIT;
}

void Model::z__mem_read_crossing(lbits* out, uint64_t address, sail_int bits, zPTAccess) {
    z__read_mem(out, address, bits);
}
unit Model::z__mem_write_crossing(uint64_t address, sail_int bits, lbits data) {
    return z__write_mem(address, bits, data);
}

}  // namespace x86

namespace {

unit enable_level(x86::Model& model, order::X86Level level) noexcept {
    return level == order::X86Level::V2 ? model.zenable_features_v2(UNIT)
         : level == order::X86Level::V3 ? model.zenable_features_v3(UNIT)
                                        : model.zenable_features_v4(UNIT);
}

// Starts the model in the long mode of a user program, with the write
// protection and the access to the FS base that Linux sets.
void start_model(x86::Model& model, order::ModelCall const& call) noexcept {
    model.model_init();
    model.zinitializze_registers(UNIT);
    model.zx87_init(UNIT);
    enable_level(model, call.level);
    model.zcur_mode = x86::zLongMode;
    model.zcur_cpl = 3;
    model.zSegCache.data[x86::SEG_CS].zseg_l = 1;
    model.zEFER = 0xD01;
    model.zCR0 |= std::uint64_t{1} << 5;
    model.zCR4 |= std::uint64_t{1} << 16;
    model.zSegCache.data[x86::SEG_FS].zseg_base = order::thread_block_address();
    order::write_registers(__builtin_bit_cast(std::uint64_t, &model.zGPR.data[0]), order::enter_call(call));
    model.zRIP = call.base + call.entry;
}

// The state that a user program sees.
[[nodiscard]] order::MachineState state_of(x86::Model const& model) noexcept {
    return order::MachineState{
        .general = order::copy_words<16>(::fixy::mint_foreign_view(&model.zGPR.data[0], ::fixy::ElementCount{16})),
        .masks = order::copy_words<8>(::fixy::mint_foreign_view(&model.zKREG.data[0], ::fixy::ElementCount{8})),
        .vectors = order::copy_vectors([&model](std::size_t number) noexcept {
            return ::fixy::mint_foreign_view(mpz_limbs_read(*model.zZMM.data[number].bits),
                                             ::fixy::ElementCount{mpz_size(*model.zZMM.data[number].bits)});
        }),
        .next = model.zRIP,
        .float_control = model.mxcsr_state.mxcsr,
        .has_left_user_code = model.zfault_pending || model.zsystem_state != x86::zSysRunning};
}

}  // namespace

namespace crucible::test::order {

std::uint64_t thread_block_address() noexcept { return __builtin_bit_cast(std::uint64_t, __builtin_thread_pointer()); }

std::uint64_t step_kernel(X86Code const& code, X86Recorder& recorder, ModelCall const& call) noexcept {
    RecordingModel recording{{}, recorder};
    x86::Model& model = recording;
    start_model(model, call);
    std::uint64_t const offset = run_to_return(
        code, recorder, call, [&model] noexcept { return state_of(model); }, [&model] noexcept { model.zstep(UNIT); });
    model.model_fini();
    return offset;
}

}  // namespace crucible::test::order

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
