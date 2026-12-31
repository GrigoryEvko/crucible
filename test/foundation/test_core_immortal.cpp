// The holder of foundation/core/Immortal.h.
//
//   - A fill builds the payload in the storage and gives the Ref of it, and
//     get() reads it through a Ref, also from a const holder.
//   - The proof read of a holder with a proof class gives the same object.
//   - ref_of_static of a holder of static storage gives the object inside it.
//   - The end of a holder runs no destructor of its payload.
//   - A thread that reads the holder beside the fill sees the whole payload,
//     and ThreadSanitizer sees no race.
//   - A second fill and a read before the fill each end the child process
//     with the text of the fatal exit.

#include <foundation/core/Immortal.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;
using ::fixy::check::pass;

// The count of the destructors of Counted that ran.
constinit std::uint32_t ended = 0;

// A payload whose destructor counts its runs.
struct Counted final {
    std::uint64_t word = 0;

    explicit Counted(std::uint64_t value) noexcept : word{value} {}
    Counted(Counted const&) = delete("a payload of the test lives in its holder");
    Counted& operator=(Counted const&) = delete("a payload of the test lives in its holder");
    ~Counted() { ++ended; }
};

void fill_then_read(TestRunnerCtx const& test) {
    core::Immortal<Counted> holder{};
    CRUCIBLE_TEST_ASSERT(test, !holder.is_filled());
    holder.fill(std::uint64_t{0x1234});
    CRUCIBLE_TEST_ASSERT(test, holder.is_filled());
    CRUCIBLE_TEST_ASSERT(test, holder.get()->word == 0x1234);
    holder.get()->word = 0x5678;
    core::Immortal<Counted> const& reader = holder;
    CRUCIBLE_TEST_ASSERT(test, reader.get()->word == 0x5678);
    pass(test, "  fill_then_read: PASSED\n");
}

// The brand of a payload that states its brand, so a Ref of it can be a
// member.
struct BrandedBrand final {};

struct Branded final {
    using brand_type = BrandedBrand;

    std::uint64_t word = 0;
};

// The Ref that fill gives names the object that the fill built, the object
// that get reads.  A payload that states a brand_type gives the Ref its
// brand, so a holder of the Ref can name its type.
void fill_gives_the_object(TestRunnerCtx const& test) {
    core::Immortal<Counted> holder{};
    auto const built = holder.fill(std::uint64_t{0x42});
    CRUCIBLE_TEST_ASSERT(test, built->word == 0x42);
    built->word = 0x43;
    CRUCIBLE_TEST_ASSERT(test, holder.get()->word == 0x43);

    core::Immortal<Branded> branded{};
    core::Ref<Branded, BrandedBrand> const kept = branded.fill(Branded{.word = 9});
    CRUCIBLE_TEST_ASSERT(test, kept->word == 9 && branded.is_filled());
    pass(test, "  fill_gives_the_object: PASSED\n");
}

// The proof class of a holder of the test: an object of it exists only after
// the fill in the test below.
struct FillProof final {};

// The proof read gives the object that the fill built, as get() does.
void proof_read_gives_the_object(TestRunnerCtx const& test) {
    core::Immortal<Counted, FillProof> holder{};
    holder.fill(std::uint64_t{0x77});
    FillProof const proof{};
    CRUCIBLE_TEST_ASSERT(test, holder.get(proof)->word == 0x77);
    holder.get(proof)->word = 0x78;
    CRUCIBLE_TEST_ASSERT(test, holder.get()->word == 0x78);
    pass(test, "  proof_read_gives_the_object: PASSED\n");
}

// A holder of static storage, for an object with a destructor.
constinit core::Immortal<Counted> process_holder{};

// ref_of_static of a holder gives the object inside it, with the brand of static storage.
// An empty holder ends the process, as for get().
void process_holder_lends_its_object(TestRunnerCtx const& test) {
    expect_dies(
        test, [] noexcept { static_cast<void>(core::ref_of_static<^^process_holder>()->word); },
        core::TextView{"a read of an Immortal came before its fill"});
    process_holder.fill(std::uint64_t{0x99});
    core::Ref<Counted, core::StaticStorageBrand> const lent = core::ref_of_static<^^process_holder>();
    CRUCIBLE_TEST_ASSERT(test, lent->word == 0x99);
    lent->word = 0x9A;
    CRUCIBLE_TEST_ASSERT(test, process_holder.get()->word == 0x9A);
    pass(test, "  process_holder_lends_its_object: PASSED\n");
}

void end_runs_no_destructor(TestRunnerCtx const& test) {
    std::uint32_t const before = ended;
    {
        core::Immortal<Counted> holder{};
        holder.fill(std::uint64_t{7});
    }
    CRUCIBLE_TEST_ASSERT(test, ended == before);
    pass(test, "  end_runs_no_destructor: PASSED\n");
}

// The holder that one thread fills beside its reader.
constinit core::Immortal<Counted> filled_beside_a_reader{};

// The reader waits on is_filled() alone, so only the order of the holder makes
// the payload whole for it.  It reads through the loan of the process too.
void reader_beside_the_fill_sees_the_payload(TestRunnerCtx const& test) {
    auto read = [] noexcept {
        while (!filled_beside_a_reader.is_filled())
            CRUCIBLE_SPIN_PAUSE;
        std::uint64_t const lent = core::ref_of_static<^^filled_beside_a_reader>()->word;
        return lent == filled_beside_a_reader.get()->word ? lent : 0;
    };
    auto fill = [] noexcept { filled_beside_a_reader.fill(std::uint64_t{0x99}); };
    auto const results = ::fixy::thread::run_joined(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                                    ::fixy::thread::ThreadOptions{}, std::move(read), std::move(fill))
                             .expect("the host starts the two threads of the test");
    CRUCIBLE_TEST_ASSERT(test, results.at(core::index<0>()) == 0x99);
    pass(test, "  reader_beside_the_fill_sees_the_payload: PASSED\n");
}

void second_fill_dies(TestRunnerCtx const& test) {
    expect_dies(
        test,
        [] noexcept {
            core::Immortal<Counted> holder{};
            holder.fill(std::uint64_t{1});
            holder.fill(std::uint64_t{2});
        },
        core::TextView{"a second fill would build another one over it"});
    pass(test, "  second_fill_dies: PASSED\n");
}

void read_before_fill_dies(TestRunnerCtx const& test) {
    expect_dies(
        test,
        [] noexcept {
            core::Immortal<Counted> holder{};
            static_cast<void>(holder.get()->word);
        },
        core::TextView{"a read of an Immortal came before its fill"});
    pass(test, "  read_before_fill_dies: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    fill_then_read(test);
    fill_gives_the_object(test);
    proof_read_gives_the_object(test);
    process_holder_lends_its_object(test);
    end_runs_no_destructor(test);
    reader_beside_the_fill_sees_the_payload(test);
    second_fill_dies(test);
    read_before_fill_dies(test);
    pass(test, "test_core_immortal: PASSED\n");
    return 0;
}
