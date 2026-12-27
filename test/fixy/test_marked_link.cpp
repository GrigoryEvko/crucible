// The marked link of a slot and the wait door of one posted link
// (foundation/core/MarkedLink.h).  Each state of the word goes to its own arm
// of match, and each mark word is below the alignment of its target.  A
// compare-and-swap moves the slot from a mark to a link and back.  A reader
// thread takes a posted link, writes the answer through it, clears the slot
// and signals the end, and the door gives Unit.  A refused compare stores
// nothing and calls no wait.  A wait that returns while the slot still names
// the posted object ends the process.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/MarkedLink.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace cc = ::foundation::core;

// A request of the frame of the poster.  The reader holds a const borrow of
// it, so the answer and the end are mutable atomic cells.  A request states
// the brand of each link of a slot.
struct RequestBrand {};
struct Request {
    using brand_type = RequestBrand;
    std::uint64_t question = 0;
    mutable core::Atomic<std::uint64_t> answer{};
    mutable core::Atomic<bool> done{};
};

// The two marks of a slot of the tests.
enum class SlotMark : std::uint8_t {
    closed,
    busy,
};

using Link = cc::MarkedLink<Request, cc::NoMark>;
using MarkedSlotLink = cc::MarkedLink<Request, SlotMark>;

// A target states a brand of its own objects.  The brand of static storage, also with
// a const, and the tag of an arena tell the place of an object, and a link proves no
// place.  to() gives the tag for an object of a class that only an arena of the tag
// builds, but a marked link refuses that class too.
template <class Brand>
struct StatesBrand {
    using brand_type = Brand;
    std::uint64_t question = 0;
};
struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};
class BuiltByArena final {
    std::uint64_t question_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

public:
    using brand_type = Family;
    explicit BuiltByArena(core::ArenaBuildKey<Family, BuiltByArena> /*key*/) noexcept {}
    BuiltByArena(BuiltByArena const&) = delete("the object stays in its arena");
    BuiltByArena(BuiltByArena&&) = delete("the object stays in its arena");
};
static_assert(cc::MarkedLinkTarget<StatesBrand<RequestBrand>, cc::NoMark>);
static_assert(!cc::MarkedLinkTarget<StatesBrand<core::StaticStorageBrand>, cc::NoMark>);
static_assert(!cc::MarkedLinkTarget<StatesBrand<core::StaticStorageBrand const>, cc::NoMark>);
static_assert(std::is_same_v<decltype(core::to(std::declval<BuiltByArena&>())), core::Ref<BuiltByArena, Family>>);
static_assert(!cc::MarkedLinkTarget<BuiltByArena, cc::NoMark>);

// The arm of match that a word takes.
enum class Arm : std::uint8_t {
    empty,
    link,
    closed,
    busy,
};

[[nodiscard]] Arm arm_of(MarkedSlotLink const& word, std::uint64_t& question) noexcept {
    return word.match([] noexcept { return Arm::empty; },
                      [&question](MarkedSlotLink::LinkRef linked) noexcept {
                          question = linked->question;
                          return Arm::link;
                      },
                      [](SlotMark marked) noexcept { return marked == SlotMark::closed ? Arm::closed : Arm::busy; });
}

// Each state of the word goes to its own arm, and the link arm reads the
// object of the link.  The word is the value, so the cell holds one word.  Only
// the door of the post makes a link, so the wait body reads it from the slot.
[[nodiscard]] int each_state_takes_its_arm() {
    static_assert(sizeof(MarkedSlotLink) == sizeof(std::uintptr_t));
    Request const request{.question = 7};
    std::uint64_t question = 0;
    if (arm_of(MarkedSlotLink{}, question) != Arm::empty) return 1;
    if (arm_of(MarkedSlotLink::mark(SlotMark::closed), question) != Arm::closed) return 2;
    if (arm_of(MarkedSlotLink::mark(SlotMark::busy), question) != Arm::busy) return 3;
    if (MarkedSlotLink::mark(SlotMark::closed).names(request)) return 4;
    if (!MarkedSlotLink{}.is_empty() || MarkedSlotLink::mark(SlotMark::closed).is_empty()) return 5;
    core::Atomic<MarkedSlotLink> slot{MarkedSlotLink{}};
    Arm arm = Arm::empty;
    bool is_named = false;
    auto const read_the_slot = [&slot, &request, &arm, &is_named, &question] noexcept {
        MarkedSlotLink const word = slot.load_acquire();
        arm = arm_of(word, question);
        is_named = word.names(request) && !word.is_empty();
        slot.store_release(MarkedSlotLink{});
    };
    if (!cc::post_and_wait(slot, MarkedSlotLink{}, request, read_the_slot).is_ok()) return 6;
    return arm == Arm::link && question == 7 && is_named ? 0 : 7;
}

// A post moves the slot from a mark to a link, a compare-and-swap refuses a stale
// expected word, and another one moves the slot back to the mark.
[[nodiscard]] int cas_moves_between_a_mark_and_a_link() {
    Request const request{.question = 9};
    core::Atomic<MarkedSlotLink> slot{MarkedSlotLink::mark(SlotMark::closed)};
    bool is_stale_refused = false;
    bool is_moved_back = false;
    auto const move_back = [&slot, &is_stale_refused, &is_moved_back] noexcept {
        MarkedSlotLink const closed = MarkedSlotLink::mark(SlotMark::closed);
        is_stale_refused = slot.cas_acq_rel(closed, MarkedSlotLink{}).is_err();
        is_moved_back = slot.cas_acq_rel(slot.load_acquire(), closed).is_ok();
    };
    if (!cc::post_and_wait(slot, MarkedSlotLink::mark(SlotMark::closed), request, move_back).is_ok()) return 1;
    if (!is_stale_refused) return 2;
    if (!is_moved_back) return 3;
    return slot.load_acquire() == MarkedSlotLink::mark(SlotMark::closed) ? 0 : 4;
}

// A reader thread spins until the slot holds a link, writes the answer
// through it, clears the slot, and then signals the end.  The poster gets
// Unit and the answer.
[[nodiscard]] int reader_takes_the_link(::fixy::BgLoadCtx const& ctx) {
    core::Atomic<Link> slot{Link{}};
    core::Atomic<std::uint64_t> answered{};
    auto poster = [&slot, &answered](auto const& /*thread_ctx*/) noexcept {
        Request const request{.question = 41};
        auto const wait_for_done = [&request] noexcept {
            while (!request.done.load_acquire()) {
                CRUCIBLE_SPIN_PAUSE;
            }
        };
        if (cc::post_and_wait(slot, Link{}, request, wait_for_done).is_ok()) {
            answered.store_release(request.answer.load_acquire());
        }
    };
    auto reader = [&slot](auto const& /*thread_ctx*/) noexcept {
        bool is_served = false;
        while (!is_served) {
            is_served = slot.load_acquire().match(
                [] noexcept {
                    CRUCIBLE_SPIN_PAUSE;
                    return false;
                },
                [&slot](Link::LinkRef served) noexcept {
                    served->answer.store_release(served->question + 1);
                    slot.store_release(Link{});
                    served->done.store_release(true);
                    return true;
                },
                [](cc::NoMark /*marked*/) noexcept { return false; });
        }
    };
    if (!::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, std::move(poster), std::move(reader))
             .is_ok()) {
        return 1;
    }
    return answered.load_acquire() == 42 ? 0 : 2;
}

// A slot that holds a different value refuses the compare: the door stores
// nothing, calls no wait, and gives the value that the slot held.
[[nodiscard]] int refused_compare_calls_no_wait() {
    Request const held{.question = 1};
    Request const posted{.question = 2};
    core::Atomic<Link> slot{Link{}};
    core::Atomic<std::uint64_t> waits{};
    bool is_refused = false;
    bool is_kept = false;
    auto const post_a_second = [&slot, &held, &posted, &waits, &is_refused, &is_kept] noexcept {
        auto const count_waits = [&waits] noexcept { static_cast<void>(waits.fetch_add_acq_rel(1)); };
        is_refused = cc::post_and_wait(slot, Link{}, posted, count_waits).is_err();
        is_kept = slot.load_acquire().names(held);
        slot.store_release(Link{});
    };
    if (!cc::post_and_wait(slot, Link{}, held, post_a_second).is_ok()) return 1;
    if (!is_refused) return 2;
    if (waits.load_acquire() != 0) return 3;
    return is_kept ? 0 : 4;
}

// A wait that returns while the slot still names the posted object ends the
// process: no reader cleared the slot.
[[nodiscard]] int wait_with_the_link_held_ends_the_process() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            Request const request{.question = 3};
            core::Atomic<Link> slot{Link{}};
            static_cast<void>(cc::post_and_wait(slot, Link{}, request, [] noexcept {}));
        },
        ::fixy::TextView{"post_and_wait: the slot still names the posted object after the wait"});
    return 0;
}

}  // namespace

int main() {
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    if (const int failed = each_state_takes_its_arm(); failed != 0) return 10 + failed;
    if (const int failed = cas_moves_between_a_mark_and_a_link(); failed != 0) return 20 + failed;
    if (const int failed = reader_takes_the_link(ctx); failed != 0) return 30 + failed;
    if (const int failed = refused_compare_calls_no_wait(); failed != 0) return 40 + failed;
    if (const int failed = wait_with_the_link_held_ends_the_process(); failed != 0) return 50 + failed;
    return 0;
}
