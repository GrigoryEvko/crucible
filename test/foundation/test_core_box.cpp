// Tests of foundation/core/Ref.h: Box and mint_box.  The model of a chain of
// moves runs as a property of fixy/check/Property.h, which shrinks a failure
// to a small input.

#include <foundation/core/Ref.h>

#include <fixy/Ctx.h>
#include <fixy/ScopedView.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include "limited_child.h"
#include "property_main.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::Box;
using ::foundation::core::mint_box;

// The allocation tag of foundation/effects passes the gate, and the other
// capability tags do not.
static_assert(::foundation::core::AllocationCapability<::foundation::effects::Alloc>);
static_assert(!::foundation::core::AllocationCapability<::foundation::effects::IO>);
static_assert(!::foundation::core::AllocationCapability<::foundation::effects::Block>);

// The count of live CountedObject objects.  A Box must destroy each object
// one time and leak none.
int live_objects = 0;

class CountedObject {
public:
    explicit CountedObject(int label) noexcept : label_{label} { ++live_objects; }
    CountedObject(CountedObject const&) = delete;
    CountedObject& operator=(CountedObject const&) = delete;
    ~CountedObject() { --live_objects; }

    [[nodiscard]] int label() const noexcept { return label_; }
    void relabel(int label) noexcept { label_ = label; }

private:
    int label_ = 0;
};

// A CountedObject in a second type, for an argument of a frame of a Box of
// CountedObject that the body ends.  The gate of the arguments refuses a
// writer of a Box of the type of the frame, and a Box of this type is no such
// writer.
class SpareObject {
public:
    explicit SpareObject(int label) noexcept : counted_{label} {}

private:
    CountedObject counted_{0};
};

struct Pair {
    int first = 0;
    int second = 0;
};

// An object of more bytes than the null page of foundation/Platform.h, and an
// object with no byte.  The Box of each tests the address of its object.
struct LargeObject {
    ::foundation::core::FixedArray<std::uint8_t, 2 * ::foundation::null_page_bytes> bytes{};
};
struct EmptyObject {};

// Writes a number that a death test read, so the read stays in the code of
// the child.  A read whose value no code uses can leave the code.
void keep_read(int number) noexcept {
    ::foundation::core::report(::foundation::core::Sink::Err, "the read gave {}\n", number);
}

// The text of the end of a read of a Box that holds no object and tests the
// address of its object.
constexpr ::foundation::core::TextView kEmptyBorrow{
    "foundation: fatal: a borrow of a Box that holds no object: the Box was moved from or consumed"};

// True when a Box of the reference kind gives a Ref of its object.
template <class BoxReference>
concept gives_view = requires(BoxReference&& box) { static_cast<BoxReference&&>(box).view(); };

// The control of gives_view: a class with a member view().
struct ViewControl {
    [[nodiscard]] int view() const noexcept { return 0; }
};
static_assert(gives_view<ViewControl&> && gives_view<ViewControl const&>);

// The address of the object of a Box, read in the read frame of the Box.
template <class T>
[[nodiscard]] ::foundation::core::Address address_in(Box<T> const& box) noexcept {
    return ::foundation::core::with_view(
        box, [](T const& object) noexcept { return ::foundation::core::address_of(::foundation::core::to(object)); });
}

void test_mint_and_access() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    Box<int> number = mint_box<int>(alloc, 41);
    CRUCIBLE_FATAL_INVARIANT(*number == 41);
    *number += 1;
    CRUCIBLE_FATAL_INVARIANT(*number == 42);

    Box<Pair> pair = mint_box<Pair>(alloc, 3, 4);
    CRUCIBLE_FATAL_INVARIANT(pair->first == 3 && pair->second == 4);
    pair->second = 5;
    Box<Pair> const& fixed_pair = pair;
    CRUCIBLE_FATAL_INVARIANT(fixed_pair->second == 5 && (*fixed_pair).first == 3);
    CRUCIBLE_FATAL_INVARIANT(
        ::foundation::core::with_view(fixed_pair, [](Pair const& object) noexcept { return object.second; }) == 5);

    Box<int> zero = mint_box<int>(alloc);
    CRUCIBLE_FATAL_INVARIANT(*zero == 0);

    // The frame door lends the object to a body that writes it, and the write
    // shows through the Box that the door gives back.  A Box gives no Ref of
    // its object.
    static_assert(!gives_view<Box<Pair>&> && !gives_view<Box<Pair> const&> && !gives_view<Box<Pair>>);
    pair = ::foundation::core::with_mut(std::move(pair), [](Pair& object) noexcept { object.first = 8; });
    CRUCIBLE_FATAL_INVARIANT(pair->first == 8 && fixed_pair->first == 8);
}

void test_destruction_counts() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    {
        Box<CountedObject> first = mint_box<CountedObject>(alloc, 1);
        CRUCIBLE_FATAL_INVARIANT(live_objects == 1);
        Box<CountedObject> second{std::move(first)};
        CRUCIBLE_FATAL_INVARIANT(live_objects == 1);
        CRUCIBLE_FATAL_INVARIANT(second->label() == 1);

        Box<CountedObject> third = mint_box<CountedObject>(alloc, 3);
        CRUCIBLE_FATAL_INVARIANT(live_objects == 2);
        // The assignment destroys the object that the target held.
        third = std::move(second);
        CRUCIBLE_FATAL_INVARIANT(live_objects == 1);
        CRUCIBLE_FATAL_INVARIANT(third->label() == 1);
        third->relabel(9);
        CRUCIBLE_FATAL_INVARIANT((*third).label() == 9);
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
}

// A Box of an object that cannot move takes the prvalue of a build in its
// storage: the build runs one time, and the Box destroys the object one time.
void test_mint_built_object_that_cannot_move() {
    static_assert(!std::is_move_constructible_v<CountedObject>);
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    int builds = 0;
    {
        Box<CountedObject> built = ::foundation::core::mint_box_built<CountedObject>(alloc, [&builds]() noexcept {
            ++builds;
            return CountedObject{7};
        });
        CRUCIBLE_FATAL_INVARIANT(builds == 1);
        CRUCIBLE_FATAL_INVARIANT(live_objects == 1);
        CRUCIBLE_FATAL_INVARIANT(built->label() == 7);
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
}

// An object whose storage is two times the margin of a child with a limit.
struct HugeObject {
    ::foundation::core::FixedArray<unsigned char, 2 * ::crucible::test::kChildMargin> bytes{};
};

// The try form gives the Box of a build that ran one time.  When the host has no room, it gives the reason, and the
// build does not run.
void test_try_mint_built_object(::fixy::TestRunnerCtx const& test) {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    {
        auto const built =
            ::foundation::core::try_mint_box_built<CountedObject>(alloc, []() noexcept { return CountedObject{7}; });
        CRUCIBLE_FATAL_INVARIANT(live_objects == 1);
        CRUCIBLE_FATAL_INVARIANT(built.is_ok_and([](Box<CountedObject> const& box) { return box->label() == 7; }));
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
    ::crucible::test::require_clean_exit(
        test, ::crucible::test::run_under_limit(test, [&test, alloc] noexcept {
            bool is_called = false;
            auto const refused =
                ::foundation::core::try_mint_box_built<HugeObject>(alloc, [&is_called]() noexcept -> HugeObject {
                    is_called = true;
                    return HugeObject{};
                });
            CRUCIBLE_TEST_ASSERT(test, refused.is_err_and([](::foundation::alloc::AllocError error) noexcept {
                return error == ::foundation::alloc::AllocError::out_of_memory;
            }));
            CRUCIBLE_TEST_ASSERT(test, !is_called);
        }));
}

// Moves the source into the target through two names.  The kind self-move of
// the rule must-consume refuses a self-move that one function names, so the
// test reaches the self-move of a Box through this function, as an alias of
// two references reaches it in a program.
[[gnu::noinline]] void move_into(Box<CountedObject>& target, Box<CountedObject>& source) noexcept {
    target = std::move(source);
}

void test_self_move_assignment_keeps_the_object() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    {
        Box<CountedObject> held = mint_box<CountedObject>(alloc, 7);
        move_into(held, held);
        CRUCIBLE_FATAL_INVARIANT(live_objects == 1);
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[move-object-itself](moved-use): a move of an object into itself through two names keeps the object")
        CRUCIBLE_FATAL_INVARIANT(held->label() == 7);
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
}

// A payload that counts its live objects and can move.
int live_movables = 0;

class CountedMovable {
public:
    explicit CountedMovable(int label) noexcept : label_{label} { ++live_movables; }
    CountedMovable(CountedMovable&& other) noexcept : label_{other.label_} {
        other.label_ = 0;
        ++live_movables;
    }
    CountedMovable(CountedMovable const&) = delete;
    CountedMovable& operator=(CountedMovable const&) = delete;
    CountedMovable& operator=(CountedMovable&&) = delete;
    ~CountedMovable() { --live_movables; }

    [[nodiscard]] int label() const noexcept { return label_; }

private:
    int label_ = 0;
};

void test_consume() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    {
        Box<CountedMovable> held = mint_box<CountedMovable>(alloc, 13);
        CRUCIBLE_FATAL_INVARIANT(live_movables == 1);
        CountedMovable const taken = std::move(held).consume();
        // The moved-from object in the storage is destroyed, so one object
        // lives: the one that consume() gave back.
        CRUCIBLE_FATAL_INVARIANT(live_movables == 1);
        CRUCIBLE_FATAL_INVARIANT(taken.label() == 13);
    }
    CRUCIBLE_FATAL_INVARIANT(live_movables == 0);
    CRUCIBLE_FATAL_INVARIANT(mint_box<int>(alloc, 17).consume() == 17);
}

// The death test consumes a moved-from Box on purpose: it holds no object.
// The object of a Box of an int lies in the null page, so the move of the
// consume reads the page and faults (expect_null_read_ends of the Check
// family).  The Box of a large object and the Box of an empty object test the
// address, and the process ends through fatal().
void test_consume_of_moved_from_aborts(::fixy::TestRunnerCtx const& test) {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    Box<int> source = mint_box<int>(alloc, 1);
    Box<int> target{std::move(source)};
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[consume-moved-box](moved-use): consume() of a moved-from Box ends the process")
    ::fixy::check::expect_null_read_ends(test, [&source] noexcept { keep_read(std::move(source).consume()); });
    CRUCIBLE_FATAL_INVARIANT(*target == 1);
    constexpr ::foundation::core::TextView empty_consume{
        "foundation: fatal: consume of a Box that holds no object: the Box was moved from or consumed"};
    Box<LargeObject> large = mint_box<LargeObject>(alloc);
    Box<LargeObject> const large_target{std::move(large)};
    ::fixy::check::expect_dies(
        test, [&large] noexcept { static_cast<void>(std::move(large).consume()); }, empty_consume);
    Box<EmptyObject> empty = mint_box<EmptyObject>(alloc);
    Box<EmptyObject> const empty_target{std::move(empty)};
    ::fixy::check::expect_dies(
        test, [&empty] noexcept { static_cast<void>(std::move(empty).consume()); }, empty_consume);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}

// The death test borrows a moved-from Box on purpose.  The object of a Box of
// an int lies in the null page, so each read of a borrow faults.  The Box of
// a large object and the Box of an empty object test for the object in each
// build, so their borrow ends the process and reads no null pointer.  Each
// body moves its own Box, so no body reads a Box that a different body moved.
void test_borrow_of_moved_from_aborts(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_null_read_ends(test, [] noexcept {
        Box<int> source = mint_box<int>(::foundation::effects::testing::test().alloc, 2);
        Box<int> const target{std::move(source)};
        auto [value, back] =
            ::foundation::core::with_mut(std::move(source), [](int& object) noexcept { return object; });
        keep_read(value);
    });
    ::fixy::check::expect_null_read_ends(test, [] noexcept {
        Box<int> source = mint_box<int>(::foundation::effects::testing::test().alloc, 2);
        Box<int> const target{std::move(source)};
        keep_read(*source);
    });
    ::fixy::check::expect_null_read_ends(test, [] noexcept {
        Box<int> source = mint_box<int>(::foundation::effects::testing::test().alloc, 2);
        Box<int> const& fixed_source = source;
        Box<int> const target{std::move(source)};
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[consume-borrow-moved](moved-use): consume() and a borrow of a moved-from Box abort")
        keep_read(::foundation::core::with_view(fixed_source, [](int const& object) noexcept { return object; }));
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    });
    ::fixy::check::expect_null_read_ends(test, [] noexcept {
        Box<int> source = mint_box<int>(::foundation::effects::testing::test().alloc, 2);
        Box<int> const& fixed_source = source;
        Box<int> const target{std::move(source)};
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[borrow-moved-aborts](moved-use): consume() and a borrow of a moved-from Box abort")
        keep_read(*fixed_source);
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    });
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            Box<LargeObject> source = mint_box<LargeObject>(::foundation::effects::testing::test().alloc);
            Box<LargeObject> const target{std::move(source)};
            keep_read(::foundation::core::with_view(source, [](LargeObject const&) noexcept { return 1; }));
        },
        kEmptyBorrow);
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            Box<EmptyObject> source = mint_box<EmptyObject>(::foundation::effects::testing::test().alloc);
            Box<EmptyObject> const target{std::move(source)};
            static_cast<void>(::foundation::core::with_view(source, [](EmptyObject const&) noexcept { return 0; }));
        },
        kEmptyBorrow);
}

// The frame door of a Box lends the object to a body and gives the Box back:
// alone for a body that gives void, and with the result for each other body.
// The test reads the object only through the door, and no frame ends or
// builds an object.
void test_frame_door() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    {
        Box<CountedObject> held = mint_box<CountedObject>(alloc, 5);
        held = ::foundation::core::with_mut(std::move(held), [](CountedObject& object) noexcept { object.relabel(6); });
        CRUCIBLE_FATAL_INVARIANT(live_objects == 1);
        auto [label, back] = ::foundation::core::with_mut(
            std::move(held), [](CountedObject& object) noexcept { return object.label(); });
        CRUCIBLE_FATAL_INVARIANT(label == 6 && live_objects == 1);
        Box<CountedObject> const kept = std::move(back);
        CRUCIBLE_FATAL_INVARIANT(live_objects == 1);
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);

    Box<Pair> pair = mint_box<Pair>(alloc, 3, 4);
    auto [sum, pair_back] = ::foundation::core::with_mut(std::move(pair), [](Pair& object) noexcept {
        object.second = 10;
        return object.first + object.second;
    });
    auto [second, pair_again] =
        ::foundation::core::with_mut(std::move(pair_back), [](Pair& object) noexcept { return object.second; });
    CRUCIBLE_FATAL_INVARIANT(sum == 13 && second == 10);
    static_cast<void>(pair_again);
}

// The frame door of a moved-from Box lends the object at the address zero,
// and the write of the body faults, as each access of a Box of an object in
// the null page does.  The frame of a Box of a large object ends the process
// before the body runs.  The doors run in a child through the Check family.
void test_frame_of_moved_from_aborts(::fixy::TestRunnerCtx const& test) {
    Box<int> source = mint_box<int>(::foundation::effects::testing::test().alloc, 4);
    Box<int> target{std::move(source)};
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[frame-moved-box](moved-use): a frame door of a moved-from Box ends the process")
    ::fixy::check::expect_null_read_ends(test, [&source] noexcept {
        static_cast<void>(::foundation::core::with_mut(std::move(source), [](int& object) noexcept { object = 5; }));
    });
    Box<LargeObject> large = mint_box<LargeObject>(::foundation::effects::testing::test().alloc);
    Box<LargeObject> const large_target{std::move(large)};
    ::fixy::check::expect_dies(
        test,
        [&large] noexcept {
            static_cast<void>(::foundation::core::with_mut(std::move(large), [](LargeObject&) noexcept {}));
        },
        kEmptyBorrow);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    auto [value, target_back] =
        ::foundation::core::with_mut(std::move(target), [](int& object) noexcept { return object; });
    CRUCIBLE_FATAL_INVARIANT(value == 4);
    static_cast<void>(target_back);
}

// The read frame of a Box lends the object as a const reference in place and
// gives the result of the body.  The Box stays with the caller, so a named
// Box, a const Box and a temporary Box each give a read, and the read frame
// builds and ends no object.  A body that gives void runs for its effect on a
// local of the caller.
void test_read_frame() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    {
        Box<CountedObject> const held = mint_box<CountedObject>(alloc, 8);
        int const label =
            ::foundation::core::with_view(held, [](CountedObject const& object) noexcept { return object.label(); });
        CRUCIBLE_FATAL_INVARIANT(label == 8 && live_objects == 1);
        int seen = 0;
        ::foundation::core::with_view(held, [&seen](CountedObject const& object) noexcept { seen = object.label(); });
        CRUCIBLE_FATAL_INVARIANT(seen == 8 && live_objects == 1);
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
    Box<Pair> pair = mint_box<Pair>(alloc, 3, 4);
    int const sum =
        ::foundation::core::with_view(pair, [](Pair const& object) noexcept { return object.first + object.second; });
    int const temporary_first = ::foundation::core::with_view(mint_box<Pair>(alloc, 9, 1),
                                                              [](Pair const& object) noexcept { return object.first; });
    CRUCIBLE_FATAL_INVARIANT(sum == 7 && temporary_first == 9 && pair->second == 4);
    static_assert(sizeof(Box<Pair>) == sizeof(void*));
}

// The read frame of a moved-from Box lends the object at the address zero,
// and the read of the body faults, as operator* does.  The door runs in a
// child through expect_null_read_ends.
void test_read_frame_of_moved_from_aborts(::fixy::TestRunnerCtx const& test) {
    Box<int> source = mint_box<int>(::foundation::effects::testing::test().alloc, 4);
    Box<int> target{std::move(source)};
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[read-frame-moved-box](moved-use): a read frame of a moved-from Box ends the process")
    ::fixy::check::expect_null_read_ends(test, [&source] noexcept {
        keep_read(::foundation::core::with_view(source, [](int const& object) noexcept { return object; }));
    });
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    int const value = ::foundation::core::with_view(target, [](int const& object) noexcept { return object; });
    CRUCIBLE_FATAL_INVARIANT(value == 4);
}

// A body of the read frame reaches no writer of a Box of the type of its
// frame.  So a body that reads a second Box of that type names it through a
// const reference: as a capture of a nested read frame, or as an argument of
// the read frame with arguments.  A writer of a Box of another type passes.
void test_read_frame_of_a_second_box() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    {
        Box<CountedObject> const first = mint_box<CountedObject>(alloc, 2);
        Box<CountedObject> const second = mint_box<CountedObject>(alloc, 5);
        Box<int> count = mint_box<int>(alloc, 0);
        int const nested = ::foundation::core::with_view(first, [&second](CountedObject const& outer) noexcept {
            return ::foundation::core::with_view(
                second, [&outer](CountedObject const& inner) noexcept { return outer.label() * 10 + inner.label(); });
        });
        int const given = ::foundation::core::with_view(
            first,
            [](CountedObject const& outer, Box<CountedObject> const& other) noexcept {
                return ::foundation::core::with_view(
                    other, [&outer](CountedObject const& inner) noexcept { return outer.label() + inner.label(); });
            },
            second);
        int const written = ::foundation::core::with_view(first, [&count](CountedObject const& outer) noexcept {
            count = ::foundation::core::with_mut(std::move(count),
                                                 [&outer](int& value) noexcept { value = outer.label(); });
            return outer.label();
        });
        int const counted = ::foundation::core::with_view(count, [](int const& value) noexcept { return value; });
        CRUCIBLE_FATAL_INVARIANT(nested == 25 && given == 7 && written == 2 && counted == 2 && live_objects == 2);
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
}

// The frame doors with arguments give each argument to the body as an
// lvalue reference after the object.  The body writes one argument and moves
// out of another, and the caller sees each change, because no argument moves
// into the frame.  The Box that the body ends holds a SpareObject, because the
// gate of the arguments refuses a writer of a Box of the type of the frame.
void test_frame_with_arguments() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
    {
        Box<CountedObject> held = mint_box<CountedObject>(alloc, 5);
        Box<SpareObject> spare = mint_box<SpareObject>(alloc, 6);
        int total = 0;
        CRUCIBLE_FATAL_INVARIANT(live_objects == 2);
        auto [label, back] = ::foundation::core::with_mut(
            std::move(held),
            [](CountedObject& object, int& sum, Box<SpareObject>& other) noexcept {
                sum += object.label();
                Box<SpareObject> const ended{std::move(other)};
                return object.label();
            },
            total, spare);
        CRUCIBLE_FATAL_INVARIANT(label == 5 && total == 5 && live_objects == 1);
        held = std::move(back);
        int const read = ::foundation::core::with_view(
            held, [](CountedObject const& object, int const& extra) noexcept { return object.label() + extra; }, total);
        CRUCIBLE_FATAL_INVARIANT(read == 10);
        held = ::foundation::core::with_mut(
            std::move(held), [](CountedObject& /*object*/, int& sum) noexcept { sum = 0; }, total);
        CRUCIBLE_FATAL_INVARIANT(total == 0 && live_objects == 1);
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
}

// The tags of the two tokens of test_frame_consumes_a_forwarded_token.  Each
// is a pure tag.
struct FrameTokenTag {
    using permission_row = ::foundation::effects::Row<>;
};
struct ReadFrameTokenTag {
    using permission_row = ::foundation::effects::Row<>;
};

// An rvalue argument moves through the door to the body, and the body takes
// the token by value and consumes it.  Each door calls the body exactly once,
// so the body consumes each token one time.
void test_frame_consumes_a_forwarded_token() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    Box<CountedObject> held = mint_box<CountedObject>(alloc, 7);
    int calls = 0;
    auto token = ::foundation::permissions::mint_permission_root<FrameTokenTag>();
    held = ::foundation::core::with_mut(
        std::move(held),
        [&calls](CountedObject& object, auto taken) noexcept {
            calls += object.label() == 7 ? 1 : 0;
            ::foundation::linear::drop(std::move(taken));
        },
        std::move(token));
    CRUCIBLE_FATAL_INVARIANT(calls == 1);
    auto read_token = ::foundation::permissions::mint_permission_root<ReadFrameTokenTag>();
    int const label = ::foundation::core::with_view(
        held,
        [&calls](CountedObject const& object, auto taken) noexcept {
            ++calls;
            ::foundation::linear::drop(std::move(taken));
            return object.label();
        },
        std::move(read_token));
    CRUCIBLE_FATAL_INVARIANT(label == 7 && calls == 2);
}

// A class that holds a Box as a private member reads the object of the Box
// through the owner door, with its own key.
class OwnerOfBox {
public:
    explicit OwnerOfBox(Box<CountedObject> held) noexcept : held_{std::move(held)} {}

    [[nodiscard]] int label() const noexcept { return ::foundation::core::borrow_owned(Key{}, held_).label(); }
    [[nodiscard]] ::foundation::core::Address address() const noexcept {
        return ::foundation::core::address_of(::foundation::core::to(::foundation::core::borrow_owned(Key{}, held_)));
    }
    [[nodiscard]] ::foundation::core::Address box_address() const noexcept { return address_in(held_); }

private:
    using Key = ::foundation::core::box_owner_key<OwnerOfBox>;
    Box<CountedObject> held_;
};

// The owner door gives the object of the Box in place: the address of the
// borrow is the address of the object, and the door ends no object.  A
// moved-from holder holds an empty Box, and the read of its object faults, as
// a read of each frame does.  The door runs in a child through
// expect_null_read_ends.
void test_owner_door(::fixy::TestRunnerCtx const& test) {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
    {
        OwnerOfBox owner{mint_box<CountedObject>(alloc, 6)};
        CRUCIBLE_FATAL_INVARIANT(owner.label() == 6 && owner.label() == 6);
        CRUCIBLE_FATAL_INVARIANT(owner.address() == owner.box_address());
        CRUCIBLE_FATAL_INVARIANT(live_objects == 1);
        OwnerOfBox moved{std::move(owner)};
        CRUCIBLE_FATAL_INVARIANT(moved.label() == 6 && live_objects == 1);
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[owner-of-moved-box](moved-use): a read through a moved-from owner of a Box ends the process")
        ::fixy::check::expect_null_read_ends(test, [&owner] noexcept { keep_read(owner.label()); });
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
}

// Each allocator behind the allocation door gives a block at the alignment of
// its type.  Each alignment from 8 to 4096 gives a Box at that alignment, and
// its object holds its value.
template <std::size_t Alignment>
struct alignas(Alignment) AlignedValue {
    std::uint64_t value = 0;
};

template <std::size_t Alignment>
void test_box_at_alignment() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    for (std::uint64_t trial = 0; trial < 8; ++trial) {
        Box<AlignedValue<Alignment>> held = mint_box<AlignedValue<Alignment>>(alloc, AlignedValue<Alignment>{trial});
        CRUCIBLE_FATAL_INVARIANT(address_in(held).template is_aligned<Alignment>());
        CRUCIBLE_FATAL_INVARIANT(held->value == trial);
    }
}

void test_each_alignment() {
    test_box_at_alignment<8>();
    test_box_at_alignment<16>();
    test_box_at_alignment<32>();
    test_box_at_alignment<64>();
    test_box_at_alignment<128>();
    test_box_at_alignment<4096>();
}

// The property: boxes built from random values, moved along a random
// chain, give back the values they were built from.  A plain model holds
// the values.
void test_agrees_with_plain_model(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    property(test, plan, "a Box keeps its value along a chain of moves", RunCount{512}, [](Draw& draw) noexcept {
        ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
        std::uint64_t const model_value = draw.word();
        int const hops = draw.integer<int>(0, 4);
        Box<std::uint64_t> source = mint_box<std::uint64_t>(alloc, model_value);
        Box<std::uint64_t> current{std::move(source)};
        for (int hop = 0; hop < hops; ++hop) {
            Box<std::uint64_t> next{std::move(current)};
            current = std::move(next);
        }
        return ::foundation::core::with_view(
            current, [model_value](std::uint64_t const& value) noexcept { return value == model_value; });
    });
}

// An owner that holds a Box of a type that this point only declares.  The
// owner defines its constructor and its destructor below, where the type is
// complete, as an owner in a header and its source file do.
struct Engine;

class EngineOwner {
public:
    explicit EngineOwner(int level) noexcept;
    EngineOwner(EngineOwner const&) = delete;
    EngineOwner& operator=(EngineOwner const&) = delete;
    ~EngineOwner();

    [[nodiscard]] int power() const noexcept;

private:
    Box<Engine> engine_;
};

// A reflection walk of the owner reads each member of the Box.  The type of
// the object of the Box is not complete at this point.
static_assert(::fixy::no_scoped_view_field_check<EngineOwner>());

struct Engine {
    explicit Engine(int value) noexcept : power{value} { ++live_objects; }
    Engine(Engine const&) = delete;
    Engine& operator=(Engine const&) = delete;
    ~Engine() { --live_objects; }

    int power = 0;
};

EngineOwner::EngineOwner(int level) noexcept
    : engine_{mint_box<Engine>(::foundation::effects::testing::test().alloc, level)} {}

EngineOwner::~EngineOwner() = default;

int EngineOwner::power() const noexcept { return engine_->power; }

// The owner makes the object of the declared type and ends it one time.
void test_box_of_a_declared_type() {
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
    {
        EngineOwner const owner{7};
        CRUCIBLE_FATAL_INVARIANT(owner.power() == 7);
        CRUCIBLE_FATAL_INVARIANT(live_objects == 1);
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
}

// An owner that holds an Option of a Box of a type that this point only
// declares.  The Option reads the members of the Box here, where the type is
// not complete.  The owner defines its special members below, where the type
// is complete.
struct Gear;

class GearOwner {
public:
    GearOwner() noexcept;
    GearOwner(GearOwner const&) = delete;
    GearOwner& operator=(GearOwner const&) = delete;
    ~GearOwner();

    void fit(int teeth) noexcept;
    [[nodiscard]] bool has_gear() const noexcept;
    [[nodiscard]] int take_teeth() noexcept;

private:
    ::foundation::core::Option<Box<Gear>> gear_{};
};

struct Gear {
    explicit Gear(int count) noexcept : teeth{count} { ++live_movables; }
    Gear(Gear&& other) noexcept : teeth{other.teeth} { ++live_movables; }
    Gear(Gear const&) = delete;
    Gear& operator=(Gear const&) = delete;
    Gear& operator=(Gear&&) = delete;
    ~Gear() { --live_movables; }

    int teeth = 0;
};

GearOwner::GearOwner() noexcept = default;

GearOwner::~GearOwner() = default;

void GearOwner::fit(int teeth) noexcept {
    gear_ = ::foundation::core::some(mint_box<Gear>(::foundation::effects::testing::test().alloc, teeth));
}

bool GearOwner::has_gear() const noexcept { return gear_.is_some(); }

int GearOwner::take_teeth() noexcept {
    Gear const taken = std::move(gear_).expect("the owner holds a gear").consume();
    return taken.teeth;
}

// The Option of the owner starts empty.  The owner fills it with a Box and
// consumes the Box, then fills it again.  The destructor of the owner ends
// the last object.
void test_option_of_a_box_of_a_declared_type() {
    CRUCIBLE_FATAL_INVARIANT(live_movables == 0);
    {
        GearOwner owner{};
        CRUCIBLE_FATAL_INVARIANT(!owner.has_gear());
        owner.fit(12);
        CRUCIBLE_FATAL_INVARIANT(owner.has_gear() && live_movables == 1);
        CRUCIBLE_FATAL_INVARIANT(owner.take_teeth() == 12);
        CRUCIBLE_FATAL_INVARIANT(!owner.has_gear() && live_movables == 0);
        owner.fit(5);
        CRUCIBLE_FATAL_INVARIANT(owner.has_gear() && live_movables == 1);
    }
    CRUCIBLE_FATAL_INVARIANT(live_movables == 0);
}

// The authority of the words of the tests below.  Its members build its key.
class WordCourier {
public:
    template <class T>
    [[nodiscard]] static ::foundation::core::BoxWord<T, WordCourier> send(Box<T>&& box) noexcept {
        return std::move(box).release_to_word(::foundation::core::box_word_key<WordCourier>{});
    }

    // The claim of a word that the caller gives up, which leaves the word of
    // the caller empty.
    template <class T>
    [[nodiscard]] static Box<T> receive(::foundation::core::BoxWord<T, WordCourier>&& word) noexcept {
        return ::foundation::core::claim_box(std::move(word), ::foundation::core::box_word_key<WordCourier>{});
    }

    // The seal of a word that the caller gives up into a cell, and the open
    // of a cell that the caller gives up into a word.  Each leaves the value
    // of the caller empty.
    template <class T>
    [[nodiscard]] static ::foundation::core::BoxCell<T, WordCourier>
    seal(::foundation::core::BoxWord<T, WordCourier>&& word) noexcept {
        return std::move(word).seal(::foundation::core::box_word_key<WordCourier>{});
    }
    template <class T>
    [[nodiscard]] static ::foundation::core::BoxWord<T, WordCourier>
    open(::foundation::core::BoxCell<T, WordCourier>&& cell) noexcept {
        return std::move(cell).open(::foundation::core::box_word_key<WordCourier>{});
    }

    // The label of the object of a word that the courier holds, read through
    // a borrow, and the address of the object.  A word has no copy, so each
    // borrow takes the word of the caller by reference.
    [[nodiscard]] static int label_of(::foundation::core::BoxWord<CountedObject, WordCourier> const& word) noexcept {
        return word.borrow(::foundation::core::box_word_key<WordCourier>{},
                           [](CountedObject& object) noexcept { return object.label(); });
    }
    [[nodiscard]] static ::foundation::core::Address
    address_of(::foundation::core::BoxWord<CountedObject, WordCourier> const& word) noexcept {
        return word.borrow(::foundation::core::box_word_key<WordCourier>{}, [](CountedObject& object) noexcept {
            return ::foundation::core::address_of(::foundation::core::to(object));
        });
    }

    // Writes the label of the object of a word through a borrow.
    static void relabel(::foundation::core::BoxWord<CountedObject, WordCourier> const& word, int label) noexcept {
        word.borrow(::foundation::core::box_word_key<WordCourier>{},
                    [label](CountedObject& object) noexcept { object.relabel(label); });
    }

    // The borrow of a word, for the test of the empty word.
    static void borrow_of(::foundation::core::BoxWord<int, WordCourier> const& word) noexcept {
        word.borrow(::foundation::core::box_word_key<WordCourier>{},
                    [](int& object) noexcept { static_cast<void>(object); });
    }
};

// A Box gives its object to a word and holds none after.  The claim of the
// word gives a Box of the same object, and the object ends one time.
void test_word_round_trip(::fixy::TestRunnerCtx const& test) {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
    {
        Box<CountedObject> sent = mint_box<CountedObject>(alloc, 21);
        ::foundation::core::Address const address = address_in(sent);
        ::foundation::core::BoxWord<CountedObject, WordCourier> word = WordCourier::send(std::move(sent));
        CRUCIBLE_FATAL_INVARIANT(!word.is_empty());
        CRUCIBLE_FATAL_INVARIANT(live_objects == 1);
        ::fixy::check::expect_null_read_ends(test, [&sent] noexcept { keep_read(sent->label()); });

        Box<CountedObject> received = WordCourier::receive(std::move(word));
        CRUCIBLE_FATAL_INVARIANT(address_in(received) == address);
        CRUCIBLE_FATAL_INVARIANT(received->label() == 21);
        CRUCIBLE_FATAL_INVARIANT(live_objects == 1);
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
}

// The claim of the empty word ends the process, and so does the open of the
// empty cell.  The seal of the empty word gives the empty cell.  The release
// of an empty Box ends the process too.
void test_word_of_no_object_aborts(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test, [] { static_cast<void>(WordCourier::receive(::foundation::core::BoxWord<int, WordCourier>{})); },
        "a claim of the empty box word");
    ::fixy::check::expect_dies(
        test,
        [] {
            static_cast<void>(WordCourier::receive(WordCourier::open(::foundation::core::BoxCell<int, WordCourier>{})));
        },
        "an open of the empty box cell");
    ::foundation::core::BoxWord<int, WordCourier> empty_word{};
    CRUCIBLE_FATAL_INVARIANT(empty_word.is_empty());
    ::foundation::core::BoxCell<int, WordCourier> const empty_cell = WordCourier::seal(std::move(empty_word));
    CRUCIBLE_FATAL_INVARIANT(empty_cell.is_empty());

    Box<int> source = mint_box<int>(::foundation::effects::testing::test().alloc, 3);
    Box<int> target{std::move(source)};
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[courier-of-moved-box](moved-use): a word of a moved-from Box ends the process")
    ::fixy::check::expect_dies(
        test, [&source] { static_cast<void>(WordCourier::receive(WordCourier::send(std::move(source)))); },
        "a borrow of a Box that holds no object");
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    CRUCIBLE_FATAL_INVARIANT(*target == 3);
}

// A word moves into a cell and back.  A move of a word and the seal of a word
// leave the source empty.  A copy of the cell names the same object, and the
// open leaves the cell that it takes empty, so the authority opens only a
// cell that it took out of its ring or its slot.  The claim of the word of
// the open gives a Box of the same object, and the object ends one time.
void test_cell_round_trip() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
    {
        Box<CountedObject> sent = mint_box<CountedObject>(alloc, 13);
        ::foundation::core::Address const address = address_in(sent);
        ::foundation::core::BoxWord<CountedObject, WordCourier> word = WordCourier::send(std::move(sent));
        ::foundation::core::BoxWord<CountedObject, WordCourier> moved{std::move(word)};
        CRUCIBLE_FATAL_INVARIANT(word.is_empty() && !moved.is_empty());

        ::foundation::core::BoxCell<CountedObject, WordCourier> cell = WordCourier::seal(std::move(moved));
        CRUCIBLE_FATAL_INVARIANT(moved.is_empty() && !cell.is_empty());
        ::foundation::core::BoxCell<CountedObject, WordCourier> const copy = cell;
        ::foundation::core::BoxWord<CountedObject, WordCourier> opened = WordCourier::open(std::move(cell));
        CRUCIBLE_FATAL_INVARIANT(cell.is_empty() && !copy.is_empty() && !opened.is_empty());
        CRUCIBLE_FATAL_INVARIANT(live_objects == 1);

        Box<CountedObject> received = WordCourier::receive(std::move(opened));
        CRUCIBLE_FATAL_INVARIANT(address_in(received) == address);
        CRUCIBLE_FATAL_INVARIANT(received->label() == 13);
        CRUCIBLE_FATAL_INVARIANT(live_objects == 1);
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
}

// An open takes the cell that the authority gives up and leaves it empty.  So
// a second open of the same name ends the process with its own message, and
// gives no second word of the object.
void test_cell_second_open_aborts(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] {
            ::foundation::core::BoxCell<int, WordCourier> cell =
                WordCourier::seal(WordCourier::send(mint_box<int>(::foundation::effects::testing::test().alloc, 6)));
            Box<int> const first = WordCourier::receive(WordCourier::open(std::move(cell)));
            Box<int> const second = WordCourier::receive(WordCourier::open(std::move(cell)));
            static_cast<void>(first);
            static_cast<void>(second);
        },
        "an open of the empty box cell");
}

// A claim takes the word that the authority gives up and leaves it empty.  So
// a second claim of the same name ends the process, and the object of the
// first Box does not end two times.
void test_word_second_claim_aborts(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] {
            ::foundation::core::BoxWord<int, WordCourier> word =
                WordCourier::send(mint_box<int>(::foundation::effects::testing::test().alloc, 4));
            Box<int> const first = WordCourier::receive(std::move(word));
            Box<int> const second = WordCourier::receive(std::move(word));
            static_cast<void>(first);
            static_cast<void>(second);
        },
        "a claim of the empty box word");
}

// The authority borrows the object of a word that it holds, two times, and
// writes it through a borrow.  The word keeps the object: the claim after the
// borrows gives a Box of the same object with the new label, and the object
// ends one time.  The borrow of the empty word ends the process.
void test_word_borrow(::fixy::TestRunnerCtx const& test) {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
    {
        Box<CountedObject> sent = mint_box<CountedObject>(alloc, 5);
        ::foundation::core::Address const address = address_in(sent);
        ::foundation::core::BoxWord<CountedObject, WordCourier> word = WordCourier::send(std::move(sent));
        CRUCIBLE_FATAL_INVARIANT(WordCourier::address_of(word) == address);
        CRUCIBLE_FATAL_INVARIANT(WordCourier::label_of(word) == 5);
        WordCourier::relabel(word, 8);
        CRUCIBLE_FATAL_INVARIANT(WordCourier::label_of(word) == 8);
        CRUCIBLE_FATAL_INVARIANT(live_objects == 1);

        Box<CountedObject> received = WordCourier::receive(std::move(word));
        CRUCIBLE_FATAL_INVARIANT(address_in(received) == address);
        CRUCIBLE_FATAL_INVARIANT(received->label() == 8);
        CRUCIBLE_FATAL_INVARIANT(live_objects == 1);
    }
    CRUCIBLE_FATAL_INVARIANT(live_objects == 0);
    ::fixy::check::expect_dies(
        test,
        [] {
            ::foundation::core::BoxWord<int, WordCourier> empty_word{};
            WordCourier::borrow_of(empty_word);
            static_cast<void>(WordCourier::seal(std::move(empty_word)));
        },
        "a borrow of the empty box word");
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    test_mint_and_access();
    test_destruction_counts();
    test_mint_built_object_that_cannot_move();
    test_try_mint_built_object(test);
    test_self_move_assignment_keeps_the_object();
    test_consume();
    test_consume_of_moved_from_aborts(test);
    test_borrow_of_moved_from_aborts(test);
    test_frame_door();
    test_frame_of_moved_from_aborts(test);
    test_read_frame();
    test_read_frame_of_moved_from_aborts(test);
    test_read_frame_of_a_second_box();
    test_owner_door(test);
    test_frame_with_arguments();
    test_frame_consumes_a_forwarded_token();
    test_each_alignment();
    test_agrees_with_plain_model(test, plan);
    test_box_of_a_declared_type();
    test_option_of_a_box_of_a_declared_type();
    test_word_round_trip(test);
    test_word_of_no_object_aborts(test);
    test_cell_round_trip();
    test_cell_second_open_aborts(test);
    test_word_second_claim_aborts(test);
    test_word_borrow(test);
    return 0;
}
