#pragma once

// The proof of one case: the machine code of a kernel runs in the model of
// x86-64, and each output must hold the number of its stated term.
//
// A case runs for each oracle, and for each oracle two times with other
// numbers (order_terms.h).  The first run writes the trace of its states, and
// the second one compares its states with the trace.  A case is proved when no
// run is refused and each output of each run is the stated expression.

#include "call_rig.h"
#include "float_bits.h"
#include "kernel_call.h"
#include "order_cases.h"
#include "order_terms.h"
#include "x86_code.h"
#include "x86_model.h"
#include "x86_recorder.h"

#include <fixy/Core.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/GuardedRegion.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::order {

enum class CaseVerdict : std::uint8_t {
    Proved,
    // An output holds another expression.
    WrongOrder,
    // The check cannot judge the code (x86_recorder.h).
    Refused,
};

// What the proof of a case finds.
struct CaseProof {
    CaseVerdict verdict = CaseVerdict::Proved;
    std::uint32_t oracle = 0;
    RunSide side = RunSide::First;
    // The offset of the instruction of a refusal.
    std::uint64_t offset = 0;
    // The output of a wrong order: its element, and its bits.
    std::size_t element = 0;
    std::uint64_t found = 0;
    TermId stated{};
    // True when each output took each of its paths in some oracle.
    bool has_each_path = true;
};

// A library of kernels at its place in this process, with the model beside it.
class OrderProver {
    static constexpr std::size_t kStackBytes = std::size_t{256} << 10;
    // The bytes past an end of a buffer whose addresses a loop can compute.
    static constexpr std::uint64_t kAddressSlack = std::uint64_t{16} << 10;

    X86Code code_;
    TermTable terms_{};
    X86Recorder recorder_{terms_};
    ::foundation::os::FencedRegion stack_;
    std::uint64_t stack_address_ = 0;
    std::uint64_t base_ = 0;
    X86Level level_ = X86Level::V3;

    void keep_buffer_addresses(::fixy::View<std::uint64_t const> begins,
                               ::fixy::View<std::uint64_t const> ends) noexcept;
    template <class T>
    void state_ranges(CallRig<T> const& rig) noexcept;
    template <class T>
    [[nodiscard]] bool check_outputs(CallRig<T> const& rig, CaseProof& proof,
                                     ::fixy::HeapArray<std::uint8_t>& paths) noexcept;

public:
    // The table at the path describes the library whose entry stands at
    // entry_address.
    OrderProver(::fixy::CText table_path, CodeEntry entry, std::uint64_t entry_address, X86Level level) noexcept;
    OrderProver(OrderProver const&) = delete("the recorder names the terms of this object");
    OrderProver(OrderProver&&) = delete("the recorder names the terms of this object");
    OrderProver& operator=(OrderProver const&) = delete("the recorder names the terms of this object");
    OrderProver& operator=(OrderProver&&) = delete("the recorder names the terms of this object");
    ~OrderProver() = default;

    // Proves one case of a kernel.  selector is the first argument of the
    // entry: the kernel, or the control.
    template <class T>
    [[nodiscard]] CaseProof prove(CallRig<T>& rig, Case const& test, CodeEntry entry, std::uint8_t selector) noexcept;

    // Writes why a case is not proved to the error stream.
    void report(CaseProof const& proof, Width width) noexcept;
};

template <class T>
inline constexpr Width kWidthOf = sizeof(T) == sizeof(float) ? Width::Single : Width::Double;

// States the memory that the kernel of a placed case can reach, and keeps the
// addresses that it can compute out of the numbers.
template <class T>
void OrderProver::state_ranges(CallRig<T> const& rig) noexcept {
    ::fixy::FixedList<std::uint64_t, kSlots + 3> begins{};
    ::fixy::FixedList<std::uint64_t, kSlots + 3> ends{};
    recorder_.clear_buffers();
    recorder_.add_buffer(stack_address_, stack_address_ + kStackBytes, true);
    rig.for_each_range([this, &begins, &ends](std::uint64_t begin, std::uint64_t end, bool is_writable) noexcept {
        recorder_.add_buffer(begin, end, is_writable);
        static_cast<void>(begins.append(begin).expect("a call names at most its slots and three records"));
        static_cast<void>(ends.append(end).expect("a call names at most its slots and three records"));
    });
    keep_buffer_addresses(begins.view(), ends.view());
}

// Compares each output with its stated term.  An output with no statement
// keeps its value.
template <class T>
bool OrderProver::check_outputs(CallRig<T> const& rig, CaseProof& proof,
                                ::fixy::HeapArray<std::uint8_t>& paths) noexcept {
    ::fixy::View<T const> const output = rig.output();
    ::fixy::FixedArray<bool, kMaxElements> is_named{};
    bool is_right = true;
    auto const compare = [this, &output, &proof, &is_right](std::size_t element, TermId stated) noexcept {
        std::uint64_t const found = word_of(*output.get(element).expect("a statement names an output"));
        if (found == terms_.number(stated) || !is_right) return;
        is_right = false;
        proof.verdict = CaseVerdict::WrongOrder;
        proof.element = element;
        proof.found = found;
        proof.stated = stated;
    };
    TermAlgebra algebra{terms_, kWidthOf<T>};
    state_case(rig.test(), rig.call(), algebra, [&](StatedOutput<TermAlgebra> const& stated) noexcept {
        compare(stated.element, stated.node);
        is_named.set(::fixy::Index<kMaxElements>::check(stated.element).expect("the rig holds the output"), true);
        // The low half holds the taken paths, and the high half the count of
        // the paths of the statement.
        std::uint32_t const seen = *paths.get(stated.element).expect("the rig holds the output");
        std::uint32_t const taken = (seen & 0x0F) | std::uint32_t{1} << stated.path;
        paths.set(stated.element, ::fixy::narrow<std::uint8_t>(taken | std::uint32_t{stated.paths} << 4)
                                      .expect("a statement knows at most four paths"));
    });
    for (std::size_t element = 0; element < output.size(); ++element) {
        if (*is_named.get(element).expect("the rig holds the output")) continue;
        std::uint32_t const place = ::fixy::narrow<std::uint32_t>(element).expect("an element fits 32 bits");
        compare(element, terms_.leaf(Place{BufferKind::Output, 0, place}, kWidthOf<T>));
    }
    return is_right;
}

template <class T>
CaseProof OrderProver::prove(CallRig<T>& rig, Case const& test, CodeEntry entry, std::uint8_t selector) noexcept {
    CaseProof proof{};
    ::fixy::HeapArray<std::uint8_t> paths =
        ::fixy::mint_heap_array(::foundation::effects::testing::test().alloc,
                                ::fixy::HeapCount<std::uint8_t>::template constant<kMaxElements>(), std::uint8_t{0});
    // Each load of a whole register at the end of a buffer then goes past it.
    rig.place_case(test, Placement::AtEnd);
    state_ranges(rig);
    ModelCall const call{.level = level_,
                         .base = base_,
                         .entry = code_.offset_of(entry),
                         .first_argument = selector,
                         .second_argument = rig.call_address(),
                         .stack_begin = stack_address_,
                         .stack_end = stack_address_ + kStackBytes};
    for (std::uint32_t oracle = 0; oracle < kOracles; ++oracle) {
        for (RunSide const side : ::fixy::FixedArray<RunSide, 2>{RunSide::First, RunSide::Second}) {
            terms_.start(TermRun{.numbering = oracle, .oracle = oracle, .side = side});
            rig.fill_case([this](Place const& place) noexcept {
                return float_of<T>(terms_.number(terms_.leaf(place, kWidthOf<T>)));
            });
            recorder_.start_run(side);
            proof.oracle = oracle;
            proof.side = side;
            proof.offset = step_kernel(code_, recorder_, call);
            if (recorder_.is_refused()) {
                proof.verdict = CaseVerdict::Refused;
                return proof;
            }
            if (!check_outputs(rig, proof, paths)) return proof;
        }
    }
    for (std::uint8_t const seen : paths) {
        std::uint32_t const count = seen >> 4;
        if ((seen & 0x0Fu) != (1u << count) - 1) proof.has_each_path = false;
    }
    return proof;
}

}  // namespace crucible::test::order
