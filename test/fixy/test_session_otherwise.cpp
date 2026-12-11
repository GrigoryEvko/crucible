// The Otherwise arm of an Offer (fixy/session/Protocol.h), and the refusal
// of branch() on a carrier that leaves its process (fixy/session/Handle.h).
//
// A reader of version 1 knows Grow and Shrink.  A sender of a later version
// can also send Pause.  The reader with an Otherwise arm enters the arm with
// the word of Pause.  The reader with no arm gets an UnknownLabel that gives
// its carrier back.  The digest reads no arm, so the two readers and the
// sender of version 1 find one digest.

#include <fixy/check/Check.h>
#include <fixy/Ctx.h>
#include <fixy/session/Projection.h>
#include <fixy/session/VersionedSession.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace test_session_otherwise_types {

namespace s = ::fixy::session;
namespace tr = ::fixy::session::transition;

struct[[= ::foundation::reflect::stable_number{1}]] Grow {};
struct[[= ::foundation::reflect::stable_number{2}]] Shrink {};
// A label of a later version, which no protocol below names.
inline constexpr std::uint64_t kPauseNumber = 3;

template <class Label>
using Hear = s::Recv<s::Labelled<Label, void>, s::End>;
template <class Label>
using Say = s::Send<s::Labelled<Label, void>, s::End>;

inline constexpr s::Versions kFirst{.oldest = 1, .current = 1};
using Reader = s::Versioned<kFirst, s::Offer<Hear<Grow>, Hear<Shrink>, s::Otherwise<s::End>>>;
using StrictReader = s::Versioned<kFirst, s::Offer<Hear<Grow>, Hear<Shrink>>>;
using Writer = s::Versioned<kFirst, s::Select<Say<Grow>, Say<Shrink>>>;

static_assert(s::is_well_formed_v<Reader>);
static_assert(s::version_digest_v<Reader, 1> == s::version_digest_v<StrictReader, 1>,
              "the digest reads no Otherwise arm");
static_assert(s::version_digest_v<Reader, 1> == s::version_digest_v<Writer, 1>,
              "a reader with the arm and the sender of version 1 find one digest");

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// A carrier that leaves its host, with the word that the peer sent.
struct Socket {
    static constexpr s::SessionReach session_reach = s::SessionReach::Host;
    std::uint64_t word = 0;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};

inline constexpr auto read_word = [](Socket& own) noexcept -> ::fixy::Option<s::LabelWord> {
    return ::fixy::some(s::LabelWord{own.word});
};

[[nodiscard]] constexpr std::uint64_t word_of(std::uint64_t number) noexcept { return number | tr::label_word_bit; }

// What the reader with the arm heard: the index of its branch, and the word.
struct Heard {
    std::size_t branch = 0;
    std::uint64_t word = 0;
};

[[nodiscard]] Heard read_with_the_arm(std::uint64_t word) {
    return s::mint_session<Reader>(kTest, Socket{.word = word})
        .branch_indexed(read_word, [](auto index, auto entered) noexcept -> Heard {
            if constexpr (decltype(index)::value == 2) {
                std::uint64_t const sent = std::to_underlying(entered.word());
                static_cast<void>(std::move(entered).take_handle().close());
                return Heard{.branch = 2, .word = sent};
            } else {
                Socket const end = std::move(entered).close();
                return Heard{.branch = decltype(index)::value, .word = end.word};
            }
        });
}

// A word of a known label enters its branch, and a word of a later label
// enters the arm with that word.
void run_reader_with_the_arm() {
    Heard const shrink = read_with_the_arm(word_of(2));
    CRUCIBLE_TEST_ASSERT(kTest, shrink.branch == 1 && shrink.word == word_of(2));
    Heard const pause = read_with_the_arm(word_of(kPauseNumber));
    CRUCIBLE_TEST_ASSERT(kTest, pause.branch == 2 && pause.word == word_of(kPauseNumber));
}

// On a carrier that leaves its process, the reader with no arm gets a
// Result: the branch of a known word, or the refusal of an unknown word,
// which gives the carrier back.
void run_reader_with_no_arm() {
    auto known =
        s::mint_session<StrictReader>(kTest, Socket{.word = word_of(1)}).branch(read_word, [](auto entered) noexcept {
            return std::move(entered).close().word;
        });
    std::uint64_t const grow = std::move(known).match([](std::uint64_t word) noexcept { return word; },
                                                      [](s::UnknownLabel<Socket> refusal) noexcept -> std::uint64_t {
                                                          static_cast<void>(std::move(refusal).take_resource());
                                                          ::fixy::unreachable();
                                                      });
    CRUCIBLE_TEST_ASSERT(kTest, grow == word_of(1));

    auto unknown = s::mint_session<StrictReader>(kTest, Socket{.word = word_of(kPauseNumber)})
                       .branch(read_word, [](auto entered) noexcept { return std::move(entered).close().word; });
    std::uint64_t const refused =
        std::move(unknown).match([](std::uint64_t) noexcept -> std::uint64_t { ::fixy::unreachable(); },
                                 [](s::UnknownLabel<Socket> refusal) noexcept {
                                     std::uint64_t const word = std::to_underlying(refusal.word());
                                     Socket const carrier = std::move(refusal).take_resource();
                                     CRUCIBLE_TEST_ASSERT(kTest, carrier.word == word);
                                     return word;
                                 });
    CRUCIBLE_TEST_ASSERT(kTest, refused == word_of(kPauseNumber));
}

}  // namespace

}  // namespace test_session_otherwise_types

int main() {
    test_session_otherwise_types::run_reader_with_the_arm();
    test_session_otherwise_types::run_reader_with_no_arm();
    ::fixy::check::pass(::fixy::TestRunnerCtx{::foundation::effects::testing::test()}, "test_session_otherwise: OK\n");
    return 0;
}
