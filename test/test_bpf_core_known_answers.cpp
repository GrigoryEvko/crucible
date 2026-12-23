// The CO-RE resolver gives the known answer for each relocation of each perf
// object, against a fixed set of type records.
//
// The records and the answers are in bpf_core_known_records.h.  libbpf gave
// the same answers (test_bpf_core_against_libbpf.cpp), so the test holds the
// resolver to them with no libbpf, no kernel and no rights.  A relocated
// instruction has the opcode and the offset of its answer, and each other bit
// of the instruction of the object.
//
// A program that reads another field, or reads a field with another
// instruction, has no answer and fails the test.  Each answer must be used, so
// no row stays for a field that no object reads.

#include <crucible/perf/detail/BpfObjects.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Bpf.h>
#include <fixy/os/Btf.h>
#include <fixy/os/BtfCore.h>
#include <foundation/effects/Effect.h>

#include "bpf_core_known_records.h"
#include "bpf_core_objects.h"

#include <cstddef>
#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace btf = ::fixy::btf;
namespace bpf = ::fixy::bpf;

using ::crucible::test::is_same_instruction;
using ::crucible::test::kKnownAnswers;
using ::crucible::test::KnownAnswer;

using AnswerIndex = ::fixy::Index<kKnownAnswers.size()>;

// The index of the answer for the instruction of opcode that reads field.  A
// field with no answer ends the test.
[[nodiscard]] AnswerIndex answer_index(::fixy::TextView field, std::uint8_t opcode) noexcept {
    for (AnswerIndex const index : kKnownAnswers.indices()) {
        if (kKnownAnswers.at(index).opcode == opcode && kKnownAnswers.at(index).field == field) return index;
    }
    ::fixy::report(::fixy::Sink::Err, "  {} with the opcode {} has no answer in bpf_core_known_records.h\n", field,
                   opcode);
    ::fixy::fatal("each field that a perf object reads has a known answer");
}

// The instructions of the answer: the ones of the object with the opcode and
// the offset of the answer.
[[nodiscard]] bpf::InstructionPair expected_pair(bpf::InstructionPair original, KnownAnswer const& answer) noexcept {
    original.first.opcode = answer.relocated_opcode;
    if (answer.opcode == ::crucible::test::kImmediate64) {
        original.first.immediate = answer.relocated_offset;
    } else {
        original.first.offset = answer.relocated_offset;
    }
    return original;
}

// Compares each relocation of each object with its answer.
void test_each_relocation_has_its_known_answer() {
    ::crucible::test::BtfBlob const bytes = ::crucible::test::known_record_bytes();
    btf::TypeRecords records =
        btf::TypeRecords::read(kTest.cap().alloc, bytes.view()).expect("the fixed records follow the format");
    btf::TargetRecords const known =
        btf::TargetRecords::order(kTest.cap().alloc, std::move(records)).expect("the fixed records have few names");
    ::fixy::FixedArray<bool, kKnownAnswers.size()> is_used{};
    std::size_t relocations = 0;
    ::crucible::test::for_each_core_object([&](::fixy::TextView name,
                                               ::crucible::perf::detail::ObjectBytes object_bytes) noexcept {
        ::crucible::test::CoreObject const object = ::crucible::test::read_core_object(object_bytes);
        ::crucible::test::for_each_relocation(object, [&](::crucible::test::PlacedRelocation placed) noexcept {
            btf::FieldName const field =
                btf::name_field(object.local, placed.relocation).expect("each relocation names a field");
            AnswerIndex const index = answer_index(field.view(), placed.instructions.first.opcode);
            KnownAnswer const answer = kKnownAnswers.at(index);
            btf::FieldOffset const offset = btf::resolve_field_offset(object.local, placed.relocation, known)
                                                .expect("the fixed records hold each field");
            bpf::InstructionPair const found =
                btf::patch_field_offset(placed.instructions, offset).expect("each instruction takes its offset");
            bpf::InstructionPair const expected = expected_pair(placed.instructions, answer);
            bool const is_known =
                is_same_instruction(found.first, expected.first) && is_same_instruction(found.second, expected.second);
            if (!is_known) {
                ::fixy::report(::fixy::Sink::Err,
                               "  {}: {} gives the opcode {}, the offset {} and the immediate {}, and the answer is "
                               "the opcode {} with {}\n",
                               name, field.view(), found.first.opcode, found.first.offset, found.first.immediate,
                               answer.relocated_opcode, answer.relocated_offset);
                ::fixy::fatal("the resolver gives the known answer");
            }
            is_used.set(index, true);
            ++relocations;
        });
    });
    for (AnswerIndex const index : kKnownAnswers.indices()) {
        if (is_used.at(index)) continue;
        ::fixy::report(::fixy::Sink::Err, "  no object reads {}\n", kKnownAnswers.at(index).field);
        ::fixy::fatal("each known answer covers a relocation");
    }
    ::fixy::check::pass(kTest, "  test_each_relocation_has_its_known_answer: {} relocations, {} answers\n", relocations,
                        kKnownAnswers.size());
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_bpf_core_known_answers:\n");
    test_each_relocation_has_its_known_answer();
    ::fixy::check::pass(kTest, "test_bpf_core_known_answers: all PASSED\n");
    return 0;
}
