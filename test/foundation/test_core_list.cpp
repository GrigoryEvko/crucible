// Tests of the FixedList of the Region family: append, take_last, clear, get,
// the value doors insert, set, exchange, update, remove and drain, the copy and
// the move, the end of each element, and the Full of a linear element.  Each
// property compares a list with a model: a FixedArray and a count.  The
// properties run on fixy/check/Property.h, which shrinks a failure to a short
// sequence of steps.

#include <foundation/core/List.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <foundation/ByteSeal.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include "property_main.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::FixedArray;
using ::foundation::core::FixedList;
using ::foundation::core::Index;
using ::foundation::core::View;

// An element that counts its ends through a Ref to a counter.  The brand of
// the Ref is a template argument, so no fresh brand leaves its scope.  A
// moved-from element is not live, so only a live element counts.
template <class CounterRef>
struct Counted final {
    CounterRef ends;
    bool is_live = true;
    explicit Counted(CounterRef counter) noexcept : ends{counter} {}
    Counted(Counted&& other) noexcept : ends{other.ends} { other.is_live = false; }
    Counted(Counted const& other) noexcept : ends{other.ends}, is_live{other.is_live} {}
    Counted& operator=(Counted&&) = delete;
    Counted& operator=(Counted const&) = delete;
    ~Counted() {
        if (is_live) {
            ++*ends;
        }
    }
};

// A linear element.  The seal makes its assignment user-provided, so it is
// not trivially copyable, and it refuses a lifetime start over bytes.
struct[[= ::foundation::linear::linear{}]] Token final {
    int id = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    explicit Token(int from) noexcept : id{from} {}
    Token(Token&& other) noexcept : id{other.id} {}
    Token& operator=(Token&& other) noexcept {
        id = other.id;
        return *this;
    }
    Token(Token const&) = delete;
};

void test_append_until_full() {
    FixedList<int, 4> list;
    for (int value = 1; value <= 4; ++value) {
        Index<4> const index = list.append(value).expect("the list has room");
        CRUCIBLE_TEST_ASSERT(kTest, *list.get(index.raw()).expect("the list holds the element") == value);
        list.update(index, [](int& element) noexcept { element *= 10; });
    }
    CRUCIBLE_TEST_ASSERT(kTest, list.size() == 4);
    CRUCIBLE_FATAL_INVARIANT(list.append(5).is_err());
    CRUCIBLE_TEST_ASSERT(kTest, list.size() == 4);
    int expected = 10;
    for (int const element : list) {
        CRUCIBLE_TEST_ASSERT(kTest, element == expected);
        expected += 10;
    }
    CRUCIBLE_TEST_ASSERT(kTest, list.get(3).is_some() && list.get(4).is_none());
}

void test_take_last_and_clear() {
    FixedList<int, 3> list;
    CRUCIBLE_TEST_ASSERT(kTest, list.take_last().is_none());
    static_cast<void>(list.append(1).expect("the list has room"));
    static_cast<void>(list.append(2).expect("the list has room"));
    static_cast<void>(list.append(3).expect("the list has room"));
    CRUCIBLE_TEST_ASSERT(kTest, list.take_last().expect("the list holds three elements") == 3);
    CRUCIBLE_TEST_ASSERT(kTest, list.take_last().expect("the list holds two elements") == 2);
    CRUCIBLE_TEST_ASSERT(kTest, list.size() == 1);
    list.clear();
    CRUCIBLE_TEST_ASSERT(kTest, list.size() == 0 && list.view().size() == 0 && list.take_last().is_none());
    static_cast<void>(list.append(7).expect("a cleared list has room"));
    CRUCIBLE_TEST_ASSERT(kTest, *list.get(0).expect("0 is below the count") == 7);
}

// clear() carries the annotation empties_holder: it ends each element, so a
// list that held a View of a source holds no borrow of it after the call.
// The kind stale-borrow of the rule view-escape trusts the annotation, so a
// use of the list after the end of the source compiles when a clear comes
// before that end.
void test_clear_ends_the_borrows_of_the_list() {
    FixedList<View<int const>, 2> views;
    {
        FixedList<int, 2> source;
        static_cast<void>(source.append(4).expect("the list has room"));
        views.insert(Index<2>::check(0).expect("0 is below the capacity"), std::as_const(source).view())
            .expect("the list has room");
        views.clear();
    }
    CRUCIBLE_TEST_ASSERT(kTest, views.size() == 0 && views.take_last().is_none());
}

// append() stores the View into the list, and a clear in each round before the
// end of the source of that round leaves the list with no borrow of an ended
// source, so the next round and the read after the loop compile.
void test_clear_in_each_round_ends_the_borrows_of_the_list() {
    FixedList<View<int const>, 2> views;
    std::size_t total = 0;
    for (int round = 0; round != 2; ++round) {
        FixedList<int, 2> source;
        static_cast<void>(source.append(round).expect("the list has room"));
        static_cast<void>(views.append(std::as_const(source).view()).expect("the list has room"));
        total += views.size();
        views.clear();
    }
    CRUCIBLE_TEST_ASSERT(kTest, total == 2 && views.size() == 0);
}

// expect_empty ends an empty list, and a list that still holds an element
// ends the process with the reason.
void test_expect_empty() {
    FixedList<int, 2> empty;
    std::move(empty).expect_empty("the list holds no element");
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            FixedList<int, 2> held;
            static_cast<void>(held.append(5).expect("the list has room"));
            std::move(held).expect_empty("the list still holds one element");
        },
        ::foundation::core::TextView{"foundation: fatal: the list still holds one element"});
}

// Each element ends exactly one time: at a take, at a clear, or at the end of
// the list.  A copy of the list copies each element.
void test_each_element_ends_once() {
    int ends = 0;
    auto const counter = ::foundation::core::to(ends);
    using CounterRef = std::remove_const_t<decltype(counter)>;
    using Element = Counted<CounterRef>;
    {
        FixedList<Element, 4> list;
        for (int turn = 0; turn < 3; ++turn) {
            static_cast<void>(list.append(Element{counter}).expect("the list has room"));
        }
        CRUCIBLE_TEST_ASSERT(kTest, ends == 0);
        {
            Element const last = list.take_last().expect("the list holds three elements");
            CRUCIBLE_TEST_ASSERT(kTest, last.is_live && ::foundation::core::same_object(last.ends, counter));
        }
        CRUCIBLE_TEST_ASSERT(kTest, ends == 1);
        FixedList<Element, 4> const copied{list};
        CRUCIBLE_TEST_ASSERT(kTest, copied.size() == 2 && ends == 1);
        FixedList<Element, 4> moved{std::move(list)};
        CRUCIBLE_TEST_ASSERT(kTest, moved.size() == 2 && ends == 1);
        moved.clear();
        CRUCIBLE_TEST_ASSERT(kTest, ends == 3);
    }
    CRUCIBLE_TEST_ASSERT(kTest, ends == 5);
}

// An append into a full list of a linear element gives the value back in its
// Full, and the caller consumes each value.
void test_full_gives_a_linear_value_back() {
    FixedList<Token, 1> list;
    static_cast<void>(list.append(Token{1}).expect("the list has room"));
    auto refused = list.append(Token{2});
    CRUCIBLE_TEST_ASSERT(kTest, refused.is_err());
    Token back = std::move(refused).err().expect("the list is full").take();
    CRUCIBLE_TEST_ASSERT(kTest, back.id == 2);
    ::foundation::linear::drop(std::move(back));
    Token first = list.take_last().expect("the list holds the first token");
    CRUCIBLE_TEST_ASSERT(kTest, first.id == 1);
    ::foundation::linear::drop(std::move(first));
    CRUCIBLE_TEST_ASSERT(kTest, list.size() == 0);
    std::move(list).expect_empty("the test took each token out of the list");
}

// A list holds a sum, also one with a linear value: each door gives the
// alternative that the append put there.
enum class TokenFault : std::uint8_t {
    early,
    late
};
void test_list_of_sums() {
    using Ended = ::fixy::Result<Token, TokenFault>;
    FixedList<Ended, 3> list{};
    static_cast<void>(list.append(Ended{Token{7}}).expect("the list has room"));
    static_cast<void>(list.append(::fixy::err(TokenFault::late)).expect("the list has room"));
    static_cast<void>(list.append(Ended{Token{9}}).expect("the list has room"));
    Ended middle = list.remove(::fixy::index<1>()).expect("the list has three elements");
    CRUCIBLE_TEST_ASSERT(kTest, std::move(middle).match(
                                    [](Token token) noexcept {
                                        ::foundation::linear::drop(std::move(token));
                                        return false;
                                    },
                                    [](TokenFault fault) noexcept { return fault == TokenFault::late; }));
    int ids = 0;
    while (list.size() != 0) {
        Token token = list.take_last().expect("the list holds an element").expect("each error left the list");
        ids = ids * 10 + token.id;
        ::foundation::linear::drop(std::move(token));
    }
    CRUCIBLE_TEST_ASSERT(kTest, ids == 97);
    std::move(list).expect_empty("the test took each element out of the list");
}

// One step of the property of appends and takes: a take when the door is 0,
// in one step of three, and else an append of the value.
struct AppendStep {
    std::uint64_t value = 0;
    std::uint64_t door = 0;
};

// The most steps of one run, and the count of the runs: about 4096 steps, at
// 32 steps in a run on average.
inline constexpr std::size_t kMaxAppendSteps = 64;
inline constexpr std::uint64_t kAppendRuns = 128;

// The property: for random appends and takes, the list holds the elements of
// the model, in order, and refuses an append exactly when the model is full.
// A run draws its steps first, so a failure shrinks to a short sequence.
void test_list_agrees_with_the_model(PropertyPlan const& plan) {
    property(
        kTest, plan, "a FixedList agrees with its model under appends and takes", RunCount{kAppendRuns},
        [](Draw& draw) noexcept {
            constexpr std::size_t capacity = 16;
            FixedList<AppendStep, kMaxAppendSteps> const steps = draw.list<kMaxAppendSteps>([](Draw& inner) noexcept {
                std::uint64_t const value = inner.word();
                std::uint64_t const door = inner.integer<std::uint64_t>(0, 2);
                return AppendStep{.value = value, .door = door};
            });
            FixedList<std::uint64_t, capacity> list{};
            FixedArray<std::uint64_t, capacity> model{};
            std::size_t count = 0;
            for (AppendStep const& step : steps) {
                if (step.door != 0) {
                    bool const is_appended = list.append(step.value).is_ok();
                    if (is_appended != (count < capacity)) return false;
                    if (is_appended) {
                        model.set(Index<capacity>::check(count).expect("the count is below the capacity"), step.value);
                        ++count;
                    }
                } else {
                    bool const is_taken = list.take_last().is_some();
                    if (is_taken != (count != 0)) return false;
                    if (is_taken) {
                        --count;
                    }
                }
                View<std::uint64_t const> const expected = model.view().window(0, count).expect("the count fits");
                if (list.size() != count || !::foundation::core::equal(list.view(), expected)) return false;
            }
            return true;
        });
}

// One step of a property of the value doors: a value, a raw position that
// the step reads modulo the count of the positions, and the door.
struct DoorStep {
    std::uint64_t value = 0;
    std::uint32_t position = 0;
    std::uint32_t door = 0;
};

// The most steps of one run, and the count of the runs: about 8192 steps, at
// 64 steps in a run on average.
inline constexpr std::size_t kMaxDoorSteps = 128;
inline constexpr std::uint64_t kDoorRuns = 128;

// The property of the value doors: for random inserts, removes, sets,
// exchanges and updates, the list holds the elements of the model, in order,
// and a full list refuses an insert.  A door below 4 is an insert, and the
// doors 4 to 7 are a set, an exchange, an update and a remove.
void test_value_doors_agree_with_the_model(PropertyPlan const& plan) {
    property(kTest, plan, "the value doors of a FixedList agree with its model", RunCount{kDoorRuns},
             [](Draw& draw) noexcept {
                 constexpr std::size_t capacity = 8;
                 using Slot = Index<capacity>;
                 FixedList<DoorStep, kMaxDoorSteps> const steps = draw.list<kMaxDoorSteps>([](Draw& inner) noexcept {
                     std::uint64_t const value = inner.word();
                     std::uint32_t const position = inner.integer<std::uint32_t>(0, capacity);
                     std::uint32_t const door = inner.integer<std::uint32_t>(0, 7);
                     return DoorStep{.value = value, .position = position, .door = door};
                 });
                 FixedList<std::uint64_t, capacity> list{};
                 FixedArray<std::uint64_t, capacity> model{};
                 std::size_t count = 0;
                 auto const slot_of = [](std::size_t position) noexcept {
                     return Slot::check(position).expect("the position is below the capacity");
                 };
                 for (DoorStep const& step : steps) {
                     std::uint64_t const value = step.value;
                     if (step.door < 4) {
                         if (count == capacity) {
                             if (list.insert(slot_of(0), value).is_ok()) return false;
                             continue;
                         }
                         std::size_t const position = step.position % (count + 1);
                         list.insert(slot_of(position), value).expect("the list has room");
                         for (std::size_t later = count; later != position; --later)
                             model.set(slot_of(later), model.at(slot_of(later - 1)));
                         model.set(slot_of(position), value);
                         ++count;
                     } else if (count != 0) {
                         Slot const slot = slot_of(step.position % count);
                         switch (step.door) {
                             case 4:
                                 list.set(slot, value);
                                 model.set(slot, value);
                                 break;
                             case 5:
                                 if (list.exchange(slot, value) != model.exchange(slot, value)) return false;
                                 break;
                             case 6: {
                                 auto const add = [value](std::uint64_t& element) noexcept {
                                     element += value;
                                     return element;
                                 };
                                 if (list.update(slot, add) != model.update(slot, add)) return false;
                                 break;
                             }
                             default: {
                                 std::uint64_t const removed = list.remove(slot).expect("the list holds the element");
                                 if (removed != model.at(slot)) return false;
                                 --count;
                                 for (std::size_t later = slot.raw(); later != count; ++later)
                                     model.set(slot_of(later), model.at(slot_of(later + 1)));
                                 break;
                             }
                         }
                     }
                     View<std::uint64_t const> const expected = model.view().window(0, count).expect("the count fits");
                     if (list.size() != count || !::foundation::core::equal(list.view(), expected)) return false;
                 }
                 return true;
             });
}

// The value doors end each element one time, also an element with no
// assignment, and drain gives each element in order and ends the list.
void test_value_doors_end_each_element_once() {
    int ends = 0;
    auto const counter = ::foundation::core::to(ends);
    using Element = Counted<std::remove_const_t<decltype(counter)>>;
    FixedList<Element, 4> list;
    for (int turn = 0; turn < 3; ++turn) {
        list.insert(::foundation::core::index<0>(), Element{counter}).expect("the list has room");
    }
    CRUCIBLE_TEST_ASSERT(kTest, ends == 0);
    list.set(::foundation::core::index<1>(), Element{counter});
    CRUCIBLE_TEST_ASSERT(kTest, ends == 1);
    {
        Element const old = list.exchange(::foundation::core::index<2>(), Element{counter});
        CRUCIBLE_TEST_ASSERT(kTest, old.is_live && ends == 1);
    }
    CRUCIBLE_TEST_ASSERT(kTest, ends == 2);
    static_cast<void>(list.remove(::foundation::core::index<0>()).expect("the list holds three elements"));
    CRUCIBLE_TEST_ASSERT(kTest, ends == 3 && list.size() == 2);
    int given = 0;
    std::move(list).drain([&given](Element element) noexcept { given += element.is_live ? 1 : 0; });
    CRUCIBLE_TEST_ASSERT(kTest, given == 2 && ends == 5);
}

// The list that a call gives back by reference.  The rule use-after-move does not read
// through it, so a test reads the state that a drain leaves in a named list.
[[nodiscard]] FixedList<int, 4>& through(FixedList<int, 4>& list) noexcept { return list; }

// The count of a list, and the digits that its drain gives.
struct DrainCase final {
    int count = 0;
    int digits = 0;
};

// drain gives each element of a list that is not full and of a full one, in order,
// and leaves the list empty.  A body that gives a value does not end the drain.
void test_drain_from_the_slots() {
    constexpr FixedArray<DrainCase, 4> cases{DrainCase{0, 0}, DrainCase{1, 1}, DrainCase{3, 123}, DrainCase{4, 1234}};
    for (DrainCase const& expected : cases) {
        FixedList<int, 4> list;
        for (int value = 1; value <= expected.count; ++value) {
            static_cast<void>(list.append(value).expect("the list has room"));
        }
        int digits = 0;
        std::move(through(list)).drain([&digits](int value) noexcept {
            digits = digits * 10 + value;
            return false;
        });
        CRUCIBLE_TEST_ASSERT(kTest, digits == expected.digits && list.size() == 0);
    }
}

// An element whose end gives storage back ends one time: in the body that takes it,
// or in the door for a body that reads it.  A build with a sanitizer reports a block
// that ends two times and a block that no end gives back.
void test_drain_of_owners_ends_each_one() {
    using ::foundation::core::Box;
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto const make_list = [alloc]() noexcept {
        FixedList<Box<int>, 4> list;
        for (int value = 1; value <= 3; ++value) {
            static_cast<void>(list.append(::foundation::core::mint_box<int>(alloc, value)).is_ok());
        }
        return list;
    };
    int taken = 0;
    make_list().drain([&taken](Box<int> box) noexcept { taken = taken * 10 + *box; });
    int read = 0;
    make_list().drain([&read](Box<int> const& box) noexcept { read = read * 10 + *box; });
    CRUCIBLE_TEST_ASSERT(kTest, taken == 123 && read == 123);
}

// A body that holds the list by reference finds it empty and can append to it: the
// drained elements are in the frame of the door.
void test_drain_with_a_body_that_writes_the_list() {
    FixedList<int, 4> list;
    for (int value = 1; value <= 4; ++value) {
        static_cast<void>(list.append(value).expect("the list has room"));
    }
    int digits = 0;
    std::move(through(list)).drain([&list, &digits](int value) noexcept {
        digits = digits * 10 + value;
        if (value % 2 == 0) static_cast<void>(list.append(value * 10).expect("the list has room"));
    });
    CRUCIBLE_TEST_ASSERT(kTest, digits == 1234 && list.size() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, *list.get(0).expect("the first") == 20 && *list.get(1).expect("the second") == 40);
}

// The type of a body does not show a list in static storage, so a body that changes
// the list that the door drains ends the process.
constinit FixedList<int, 4> drained_list{};
void append_to_drained_list(int value) noexcept { static_cast<void>(drained_list.append(value).is_ok()); }
void test_drain_of_a_static_list_that_its_body_changes() {
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            static_cast<void>(drained_list.append(1).expect("the list has room"));
            static_cast<void>(drained_list.append(2).expect("the list has room"));
            std::move(drained_list).drain([](int value) noexcept { append_to_drained_list(value); });
        },
        ::foundation::core::TextView{
            "foundation: fatal: the body of drain or the end of an element changed the FixedList that the door drains"});
}

// An element that counts its ends goes to the body from its slot, and it ends there
// one time, before the next element goes to the body.
void test_drain_ends_an_element_before_the_next_one() {
    int ends = 0;
    auto const counter = ::foundation::core::to(ends);
    using Element = Counted<std::remove_const_t<decltype(counter)>>;
    FixedList<Element, 4> list;
    for (int turn = 0; turn < 3; ++turn) {
        static_cast<void>(list.append(Element{counter}).is_ok());
    }
    CRUCIBLE_TEST_ASSERT(kTest, ends == 0);
    int calls = 0;
    bool is_in_order = true;
    std::move(list).drain([&calls, &is_in_order, &ends](Element const& element) noexcept {
        is_in_order = is_in_order && element.is_live && ends == calls;
        ++calls;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_in_order && calls == 3 && ends == 3);
}

// A linear element goes through exchange, remove and insert, and a full list
// gives the value of an insert back.
void test_value_doors_of_a_linear_list() {
    FixedList<Token, 2> list;
    list.insert(::foundation::core::index<0>(), Token{2}).expect("the list has room");
    list.insert(::foundation::core::index<0>(), Token{1}).expect("the list has room");
    Token refused = list.insert(::foundation::core::index<0>(), Token{3}).err().expect("the list is full").take();
    CRUCIBLE_TEST_ASSERT(kTest, refused.id == 3);
    Token second = list.exchange(::foundation::core::index<1>(), std::move(refused));
    CRUCIBLE_TEST_ASSERT(kTest, second.id == 2);
    ::foundation::linear::drop(std::move(second));
    Token first = list.remove(::foundation::core::index<0>()).expect("the list holds two tokens");
    Token last = list.remove(::foundation::core::index<0>()).expect("the list holds one token");
    CRUCIBLE_TEST_ASSERT(kTest, first.id == 1 && last.id == 3);
    list.remove(::foundation::core::index<0>()).expect_none("an empty list has no element to remove");
    ::foundation::linear::drop(std::move(first));
    ::foundation::linear::drop(std::move(last));
    std::move(list).expect_empty("the test took each token out of the list");
}

// The identities that ended, and what a destructor found in the list.
constexpr std::size_t kIdentities = 64;
constinit FixedArray<bool, kIdentities> ended_identities{};
constinit std::size_t next_identity = 0;
constinit bool is_ended_element_seen = false;
constinit std::size_t reads_of_the_list = 0;

// The identity of an element.  Its end marks the identity as ended.  A moved
// identity has none.
class Identity final {
public:
    Identity() noexcept : place_{next_identity} { ++next_identity; }
    Identity(Identity&& other) noexcept : place_{other.place_} { other.place_ = kIdentities; }
    Identity& operator=(Identity&& other) noexcept {
        end_();
        place_ = other.place_;
        other.place_ = kIdentities;
        return *this;
    }
    Identity(Identity const&) = delete("an identity ends one time");
    Identity& operator=(Identity const&) = delete("an identity ends one time");
    ~Identity() { end_(); }

    [[nodiscard]] bool is_ended() const noexcept {
        return Index<kIdentities>::check(place_).is_some_and(
            [](Index<kIdentities> const& place) noexcept { return ended_identities.at(place); });
    }

private:
    void end_() noexcept {
        Index<kIdentities>::check(place_).match(
            [](Index<kIdentities> place) noexcept { ended_identities.set(place, true); }, []() noexcept {});
    }

    std::size_t place_ = kIdentities;
};

template <bool IsAssignable>
struct Watched;

template <bool IsAssignable>
using WatchedList = FixedList<Watched<IsAssignable>, 4>;

// The list that the destructor of an element reads, and whether it reads it.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[watched-list](loan-key-static): an oracle of the order of an owner: its element reaches it through a static")
template <bool IsAssignable>
constinit WatchedList<IsAssignable> watched_list{};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
constinit bool is_watching = false;

// Reads each element of the watched list.
template <bool IsAssignable>
void read_watched_list() noexcept {
    if (!is_watching) return;
    ++reads_of_the_list;
    for (Watched<IsAssignable> const& element : watched_list<IsAssignable>) {
        is_ended_element_seen = is_ended_element_seen || element.identity.is_ended();
    }
}

// Reads the list at its end.
template <bool IsAssignable>
struct ReaderAtEnd final {
    ReaderAtEnd() noexcept = default;
    ReaderAtEnd(ReaderAtEnd&&) noexcept = default;
    ReaderAtEnd& operator=(ReaderAtEnd&&) noexcept = default;
    ReaderAtEnd(ReaderAtEnd const&) = delete("a reader ends one time");
    ReaderAtEnd& operator=(ReaderAtEnd const&) = delete("a reader ends one time");
    ~ReaderAtEnd() { read_watched_list<IsAssignable>(); }
};

// An element whose identity ends before the reader that looks at the list.
template <bool IsAssignable>
struct Watched final {
    ReaderAtEnd<IsAssignable> reader{};
    Identity identity{};

    Watched() noexcept = default;
    Watched(Watched&&) noexcept = default;
    Watched& operator=(Watched&&) noexcept
        requires IsAssignable
    = default;
    Watched(Watched const&) = delete("a watched element does not copy");
};

// Runs door on the watched list of three elements, and tests that no
// destructor found an element that ended while the list counted it.
template <bool IsAssignable, class Door>
void check_list_is_whole(Door const& door) {
    WatchedList<IsAssignable>& list = watched_list<IsAssignable>;
    list.clear();
    ended_identities = {};
    next_identity = 0;
    is_ended_element_seen = false;
    reads_of_the_list = 0;
    for (int turn = 0; turn < 3; ++turn) {
        static_cast<void>(list.append(Watched<IsAssignable>{}).expect("the list has room"));
    }
    is_watching = true;
    door(list);
    is_watching = false;
    list.clear();
    CRUCIBLE_TEST_ASSERT(kTest, reads_of_the_list != 0 && !is_ended_element_seen);
}

// A destructor of an element that reaches the list finds an element in each
// slot that the list counts, in each door that ends an element.
template <bool IsAssignable>
void test_a_destructor_finds_a_whole_list() {
    using Element = Watched<IsAssignable>;
    using List = WatchedList<IsAssignable>;
    constexpr Index<4> first = ::foundation::core::index<0>();
    constexpr Index<4> middle = ::foundation::core::index<1>();
    check_list_is_whole<IsAssignable>([](List& list) noexcept { list.set(middle, Element{}); });
    check_list_is_whole<IsAssignable>([](List& list) noexcept { static_cast<void>(list.exchange(middle, Element{})); });
    check_list_is_whole<IsAssignable>([](List& list) noexcept {
        Element const kept = list.exchange(middle, Element{});
        static_cast<void>(kept);
    });
    check_list_is_whole<IsAssignable>(
        [](List& list) noexcept { list.insert(first, Element{}).expect("the list has room"); });
    check_list_is_whole<IsAssignable>([](List& list) noexcept { static_cast<void>(list.remove(first).is_some()); });
    check_list_is_whole<IsAssignable>([](List& list) noexcept { static_cast<void>(list.take_last().is_some()); });
    check_list_is_whole<IsAssignable>([](List& list) noexcept { list.clear(); });
    check_list_is_whole<IsAssignable>([](List& list) noexcept { list = List{}; });
}

// An element with no assignment.  Its destructor clears the list that the
// door writes.
struct Clearing final {
    Clearing() noexcept = default;
    Clearing(Clearing&&) noexcept {}
    Clearing& operator=(Clearing&&) = delete("the test needs an element with no assignment");
    Clearing(Clearing const&) = delete("the test needs an element that moves only");
    ~Clearing();
};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[cleared-list](loan-key-static): an oracle of the order of an owner: its element reaches it through a static")
constinit FixedList<Clearing, 4> cleared_list{};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
constinit bool is_clear_at_end = false;

Clearing::~Clearing() {
    if (!is_clear_at_end) return;
    is_clear_at_end = false;
    cleared_list.clear();
}

constexpr ::foundation::core::TextView list_changed_report{
    "foundation: fatal: the code of an element changed a FixedList while a door of the list moved or ended its "
    "elements"};

// A list whose element has no assignment ends the process when the code of an
// element changes it in a door that frees a slot.
void test_a_destructor_that_changes_the_list_ends_the_process() {
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            static_cast<void>(cleared_list.append(Clearing{}).expect("the list has room"));
            static_cast<void>(cleared_list.append(Clearing{}).expect("the list has room"));
            is_clear_at_end = true;
            cleared_list.set(::foundation::core::index<1>(), Clearing{});
        },
        list_changed_report);
}

// An element whose destructor appends to the list that ends it.  The slot that
// it would take is the slot whose destructor still runs.
struct Growing final {
    Growing() noexcept = default;
    Growing(Growing&&) noexcept {}
    Growing& operator=(Growing&&) noexcept { return *this; }
    Growing(Growing const&) = delete("the test needs an element that moves only");
    Growing& operator=(Growing const&) = delete("the test needs an element that moves only");
    ~Growing();
};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[growing-list](loan-key-static): an oracle of the order of an owner: its element reaches it through a static")
constinit FixedList<Growing, 4> growing_list{};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
constinit bool is_append_at_end = false;

Growing::~Growing() {
    if (!is_append_at_end) return;
    is_append_at_end = false;
    static_cast<void>(growing_list.append(Growing{}).is_ok());
}

// Puts two elements into the growing list, and lets the next destructor append.
void arm_growing_list() noexcept {
    static_cast<void>(growing_list.append(Growing{}).expect("the list has room"));
    static_cast<void>(growing_list.append(Growing{}).expect("the list has room"));
    is_append_at_end = true;
}

// A destructor that appends to the list while a door of the list ends the
// element ends the process.  The doors that end an element are clear,
// take_last, remove and the assignment.
void test_an_append_from_a_destructor_ends_the_process() {
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            arm_growing_list();
            growing_list.clear();
        },
        list_changed_report);
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            arm_growing_list();
            static_cast<void>(growing_list.take_last().is_some());
        },
        list_changed_report);
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            arm_growing_list();
            static_cast<void>(growing_list.remove(::foundation::core::index<0>()).is_some());
        },
        list_changed_report);
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            arm_growing_list();
            growing_list = FixedList<Growing, 4>{};
        },
        list_changed_report);
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            arm_growing_list();
            std::move(growing_list).drain([](Growing const&) noexcept {});
        },
        ::foundation::core::TextView{
            "foundation: fatal: the body of drain or the end of an element changed the FixedList that the door drains"});
}

// An element whose move and end are trivial and whose move assignment is
// written.  The assignment clears the list that a door writes.
struct Assigning final {
    int label = 0;
    Assigning() noexcept = default;
    Assigning(Assigning&&) noexcept = default;
    Assigning& operator=(Assigning&& other) noexcept;
    Assigning(Assigning const&) = delete("the test needs an element that moves only");
    Assigning& operator=(Assigning const&) = delete("the test needs an element that moves only");
};

constinit FixedList<Assigning, 4> assigned_list{};
constinit bool is_clear_at_assignment = false;

Assigning& Assigning::operator=(Assigning&& other) noexcept {
    label = other.label;
    if (is_clear_at_assignment) {
        is_clear_at_assignment = false;
        assigned_list.clear();
    }
    return *this;
}

// The move and the end of the element run no code, and its assignment is code
// of the caller (AssignRunsCode of foundation/core/Owner.h).  So a value door
// keeps its check of the count, and an assignment that changes the list ends
// the process.
void test_an_assignment_that_changes_the_list_ends_the_process() {
    static_assert(std::is_trivially_move_constructible_v<Assigning> && std::is_trivially_destructible_v<Assigning>);
    static_assert(!::foundation::core::MoveRunsCode<Assigning> && !::foundation::core::EndRunsCode<Assigning>);
    static_assert(::foundation::core::AssignRunsCode<Assigning>);
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            static_cast<void>(assigned_list.append(Assigning{}).expect("the list has room"));
            static_cast<void>(assigned_list.append(Assigning{}).expect("the list has room"));
            is_clear_at_assignment = true;
            assigned_list.set(::foundation::core::index<1>(), Assigning{});
        },
        list_changed_report);
}

// A sealed element: its assignment is the written assignment of the byte seal,
// which does nothing.
struct Stamp final {
    std::uint64_t word = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The elements of the test below: how to make one from a number, and how to
// read its number.
struct StampElements final {
    using Element = Stamp;
    [[nodiscard]] static Element make(std::uint64_t value) noexcept { return Stamp{.word = value}; }
    [[nodiscard]] static std::uint64_t read(Element const& element) noexcept { return element.word; }
};
struct BoxElements final {
    using Element = ::foundation::core::Box<std::uint64_t>;
    [[nodiscard]] static Element make(std::uint64_t value) noexcept {
        return ::foundation::core::mint_box<std::uint64_t>(::foundation::effects::testing::test().alloc, value);
    }
    [[nodiscard]] static std::uint64_t read(Element const& element) noexcept {
        return ::foundation::core::with_view(element, [](std::uint64_t const& value) noexcept { return value; });
    }
};

// An element with no assignment whose move and end are trivial: a const member.
// A value door ends and starts such an element in its slot, and assigns none.
struct ConstWord final {
    std::uint64_t const word = 0;
};
struct ConstWordElements final {
    using Element = ConstWord;
    [[nodiscard]] static Element make(std::uint64_t value) noexcept { return ConstWord{.word = value}; }
    [[nodiscard]] static std::uint64_t read(Element const& element) noexcept { return element.word; }
};

// The property of the value doors for an element whose move, end and assignment
// run no code of a caller: a sealed class, an owner on the core, whose move and
// end are not trivial, and an element with no assignment, which a door ends and
// starts in its slot.  A list has no check of the count for such an element.
// For random inserts, sets, exchanges, removes and takes, the list holds the
// elements of the model, in order, and the object of each Box ends one time,
// which the sanitizer checks.  A door below 2 is an insert, and the doors 2
// to 5 are a set, an exchange, a remove and a take.  Each run ends with a
// move of the list and a clear.
template <class Elements>
void test_value_doors_of_an_element_that_runs_no_code(PropertyPlan const& plan, ::foundation::core::TextView name) {
    using Element = typename Elements::Element;
    static_assert(!::foundation::core::MoveRunsCode<Element> && !::foundation::core::EndRunsCode<Element>);
    static_assert(!std::is_nothrow_move_assignable_v<Element> || !::foundation::core::AssignRunsCode<Element>);
    static_assert(!std::is_trivially_move_assignable_v<Element>);
    property(kTest, plan, name, RunCount{kDoorRuns / 2}, [](Draw& draw) noexcept {
        constexpr std::size_t capacity = 8;
        using Slot = Index<capacity>;
        FixedList<DoorStep, kMaxDoorSteps> const steps = draw.list<kMaxDoorSteps>([](Draw& inner) noexcept {
            std::uint64_t const value = inner.word();
            std::uint32_t const position = inner.integer<std::uint32_t>(0, capacity);
            std::uint32_t const door = inner.integer<std::uint32_t>(0, 5);
            return DoorStep{.value = value, .position = position, .door = door};
        });
        FixedList<Element, capacity> list{};
        FixedArray<std::uint64_t, capacity> model{};
        std::size_t count = 0;
        auto const slot_of = [](std::size_t position) noexcept {
            return Slot::check(position).expect("the position is below the capacity");
        };
        for (DoorStep const& step : steps) {
            std::uint64_t const value = step.value;
            if (step.door < 2) {
                if (count == capacity) {
                    if (list.insert(slot_of(0), Elements::make(value)).is_ok()) return false;
                    continue;
                }
                std::size_t const position = step.position % (count + 1);
                list.insert(slot_of(position), Elements::make(value)).expect("the list has room");
                for (std::size_t later = count; later != position; --later)
                    model.set(slot_of(later), model.at(slot_of(later - 1)));
                model.set(slot_of(position), value);
                ++count;
            } else if (count != 0) {
                Slot const slot = slot_of(step.position % count);
                if (step.door == 2) {
                    list.set(slot, Elements::make(value));
                    model.set(slot, value);
                } else if (step.door == 3) {
                    Element const held = list.exchange(slot, Elements::make(value));
                    if (Elements::read(held) != model.exchange(slot, value)) return false;
                } else if (step.door == 4) {
                    Element const taken = list.remove(slot).expect("the list holds the element");
                    if (Elements::read(taken) != model.at(slot)) return false;
                    --count;
                    for (std::size_t later = slot.raw(); later != count; ++later)
                        model.set(slot_of(later), model.at(slot_of(later + 1)));
                } else {
                    Element const taken = list.take_last().expect("the list holds an element");
                    --count;
                    if (Elements::read(taken) != model.at(slot_of(count))) return false;
                }
            }
            if (list.size() != count) return false;
            std::size_t position = 0;
            for (Element const& element : list) {
                if (Elements::read(element) != model.at(slot_of(position))) return false;
                ++position;
            }
        }
        FixedList<Element, capacity> moved{std::move(list)};
        if (moved.size() != count) return false;
        moved.clear();
        return moved.size() == 0;
    });
}

constinit FixedList<int, 4> updated_list{};

// Clears the updated list.  It is a second name of the list for the body.
void clear_updated_list() noexcept { updated_list.clear(); }

// update names the list and no slot, so a body that ends the element through a
// second name ends the process at the index.
void test_a_body_of_update_that_ends_the_element_ends_the_process() {
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            static_cast<void>(updated_list.append(1).expect("the list has room"));
            updated_list.update(::foundation::core::index<0>(), [](int&) noexcept { clear_updated_list(); });
        },
        ::foundation::core::TextView{"foundation: fatal: a write at the index 0 of a FixedList of 0 elements"});
}

// An index with no element ends the process at each door that writes it.
void test_an_index_past_the_count_ends_the_process() {
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            FixedList<int, 4> list;
            static_cast<void>(list.append(1).expect("the list has room"));
            list.set(::foundation::core::index<1>(), 2);
        },
        ::foundation::core::TextView{"foundation: fatal: a write at the index 1 of a FixedList of 1 elements"});
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            FixedList<int, 4> list;
            static_cast<void>(list.exchange(::foundation::core::index<0>(), 2));
        },
        ::foundation::core::TextView{"foundation: fatal: a write at the index 0 of a FixedList of 0 elements"});
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            FixedList<int, 4> list;
            list.update(::foundation::core::index<3>(), [](int& element) noexcept { element = 1; });
        },
        ::foundation::core::TextView{"foundation: fatal: a write at the index 3 of a FixedList of 0 elements"});
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            FixedList<int, 4> list;
            list.insert(::foundation::core::index<1>(), 2).expect("the list has room");
        },
        ::foundation::core::TextView{"foundation: fatal: a write at the index 1 of a FixedList of 0 elements"});
}

void test_iteration_verbs_of_a_list() {
    FixedList<int, 5> list;
    for (int value = 1; value <= 5; ++value) {
        static_cast<void>(list.append(value).expect("the list has room"));
    }
    int expected = 5;
    for (int const element : list.reverse()) {
        CRUCIBLE_TEST_ASSERT(kTest, element == expected);
        --expected;
    }
    int windows = 0;
    for (View<int const, 2> const run : list.windows<2>()) {
        CRUCIBLE_TEST_ASSERT(kTest,
                             run.at(::foundation::core::index<1>()) == run.at(::foundation::core::index<0>()) + 1);
        ++windows;
    }
    CRUCIBLE_TEST_ASSERT(kTest, windows == 4);
    CRUCIBLE_TEST_ASSERT(kTest, list.chunks<2>().rest().size() == 1);
}

// The digits of the elements of a list, in order, as one number.
[[nodiscard]] int digits_of(FixedList<int, 6> const& list) noexcept {
    int digits = 0;
    for (int const element : list) {
        digits = digits * 10 + element;
    }
    return digits;
}

// move_to_back_if moves the first element that the predicate takes behind
// each other element, and the other elements keep their order.  It gives the
// moved element in its new place, and no value when the predicate takes no
// element, for an empty list too.  The first match moves, and a later equal
// element stays.
void test_move_to_back_if() {
    FixedList<int, 6> list;
    FixedArray<int, 5> const values{4, 7, 9, 7, 1};
    for (int const value : values) {
        static_cast<void>(list.append(value).expect("the list has room"));
    }
    auto const is_seven = [](int const& element) noexcept { return element == 7; };
    int const moved = list.move_to_back_if(is_seven).match([](auto element) noexcept { return *element; },
                                                           [] noexcept { return -1; });
    CRUCIBLE_TEST_ASSERT(kTest, moved == 7 && digits_of(list) == 49717);
    int const again = list.move_to_back_if(is_seven).match([](auto element) noexcept { return *element; },
                                                           [] noexcept { return -1; });
    CRUCIBLE_TEST_ASSERT(kTest, again == 7 && digits_of(list) == 49177);
    auto const is_four = [](int const& element) noexcept { return element == 4; };
    CRUCIBLE_TEST_ASSERT(kTest, list.move_to_back_if(is_four).is_some() && digits_of(list) == 91774);
    auto const is_last = [](int const& element) noexcept { return element == 4; };
    CRUCIBLE_TEST_ASSERT(kTest, list.move_to_back_if(is_last).is_some() && digits_of(list) == 91774);
    auto const is_eight = [](int const& element) noexcept { return element == 8; };
    CRUCIBLE_TEST_ASSERT(kTest, list.move_to_back_if(is_eight).is_none() && digits_of(list) == 91774);
    FixedList<int, 6> empty;
    CRUCIBLE_TEST_ASSERT(kTest, empty.move_to_back_if(is_eight).is_none() && empty.size() == 0);
}

// move_to_back_if moves an element with a user-provided move and end: each
// element ends one time, and no element ends at the move.
void test_move_to_back_ends_each_element_once() {
    int ends = 0;
    {
        auto const counter = ::foundation::core::to(ends);
        using Element = Counted<decltype(counter)>;
        FixedList<Element, 4> list;
        for (int turn = 0; turn < 3; ++turn) {
            static_cast<void>(list.append(Element{counter}).expect("the list has room"));
        }
        CRUCIBLE_TEST_ASSERT(kTest, ends == 0);
        bool const is_moved = list.move_to_back_if([](Element const&) noexcept { return true; }).is_some();
        CRUCIBLE_TEST_ASSERT(kTest, is_moved && ends == 0 && list.size() == 3);
    }
    CRUCIBLE_TEST_ASSERT(kTest, ends == 3);
}

// A predicate that changes the list through a different name ends the
// process, because the scan reads slots of the count that it read first.
void test_a_predicate_that_changes_the_list_ends_the_process() {
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            FixedList<int, 4> list;
            static_cast<void>(list.append(1).expect("the list has room"));
            static_cast<void>(list.append(2).expect("the list has room"));
            auto const alias = ::foundation::core::to(list);
            static_cast<void>(list.move_to_back_if([alias](int const&) noexcept {
                static_cast<void>((*alias).take_last());
                return false;
            }));
        },
        ::foundation::core::TextView{
            "foundation: fatal: the predicate of move_to_back_if changed the FixedList that the door scans"});
}

// map_list_copies gives a list of the same count, a copy of each element through the
// function, in order.  The named list keeps its elements, also at its full count.
void test_map_list_copies() {
    FixedList<int, 6> numbers;
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::map_list_copies(numbers, [](int value) noexcept { return value; }).size() == 0);
    for (int value = 1; value <= 6; ++value) {
        static_cast<void>(numbers.append(value).expect("the list has room"));
        FixedList<std::int64_t, 6> const squares =
            ::fixy::map_list_copies(numbers, [](int number) noexcept { return std::int64_t{number} * number; });
        std::int64_t total = 0;
        for (std::int64_t const square : squares) {
            total += square;
        }
        CRUCIBLE_TEST_ASSERT(kTest, squares.size() == numbers.size());
        CRUCIBLE_TEST_ASSERT(kTest, total == std::int64_t{value} * (value + 1) * (2 * value + 1) / 6);
    }
    CRUCIBLE_TEST_ASSERT(kTest, digits_of(numbers) == 123456);
}

// map_list gives a list of the same count, each element through the function,
// in order.  The list moves into the door, and each of its elements ends one
// time.  try_map_list gives the mapped list, or the first error of the
// function, and each element of the list ends one time also after an error.
enum class MapRefusal : std::uint8_t {
    odd,
};

void test_map_list_and_try_map_list() {
    FixedList<int, 6> numbers;
    for (int value = 1; value <= 4; ++value) {
        static_cast<void>(numbers.append(value).expect("the list has room"));
    }
    FixedList<std::uint64_t, 6> const squares = ::fixy::map_list(FixedList<int, 6>{numbers}, [](int value) noexcept {
        return static_cast<std::uint64_t>(value) * static_cast<std::uint64_t>(value);
    });
    std::uint64_t total = 0;
    for (std::uint64_t const square : squares) {
        total = total * 100 + square;
    }
    CRUCIBLE_TEST_ASSERT(kTest, squares.size() == 4 && total == 1040916);
    auto const halve = [](int value) noexcept -> ::fixy::Result<int, MapRefusal> {
        if (value % 2 != 0) return ::fixy::err(MapRefusal::odd);
        return value / 2;
    };
    bool const is_refused = ::fixy::try_map_list(FixedList<int, 6>{numbers}, halve)
                                .match([](FixedList<int, 6>) noexcept { return false; },
                                       [](MapRefusal refusal) noexcept { return refusal == MapRefusal::odd; });
    CRUCIBLE_TEST_ASSERT(kTest, is_refused);
    FixedList<int, 6> evens;
    static_cast<void>(evens.append(4).expect("the list has room"));
    static_cast<void>(evens.append(8).expect("the list has room"));
    int const halves = ::fixy::try_map_list(std::move(evens), halve)
                           .match([](FixedList<int, 6> list) noexcept { return digits_of(list); },
                                  [](MapRefusal) noexcept { return -1; });
    CRUCIBLE_TEST_ASSERT(kTest, halves == 24);

    int ends = 0;
    {
        auto const counter = ::foundation::core::to(ends);
        using Element = Counted<decltype(counter)>;
        FixedList<Element, 4> list;
        for (int turn = 0; turn < 3; ++turn) {
            static_cast<void>(list.append(Element{counter}).expect("the list has room"));
        }
        FixedList<int, 4> const ones = ::fixy::map_list(std::move(list), [](Element) noexcept { return 1; });
        CRUCIBLE_TEST_ASSERT(kTest, ones.size() == 3 && ends == 3);
        FixedList<Element, 4> second;
        for (int turn = 0; turn < 3; ++turn) {
            static_cast<void>(second.append(Element{counter}).expect("the list has room"));
        }
        bool const is_stopped =
            ::fixy::try_map_list(std::move(second), [](Element) noexcept -> ::fixy::Result<int, MapRefusal> {
                return ::fixy::err(MapRefusal::odd);
            }).is_err();
        CRUCIBLE_TEST_ASSERT(kTest, is_stopped && ends == 6);
    }
    CRUCIBLE_TEST_ASSERT(kTest, ends == 6);
}

// widen_list gives the elements of a list, in order, in a list of a capacity
// that is at least the capacity of the list, with the same count.  A full list
// widens too, and the new list takes more elements.  The list moves into the
// door, and each of its elements ends one time, at the end of the new list.
void test_widen_list() {
    FixedList<int, 3> full{};
    for (int value = 1; value <= 3; ++value) {
        static_cast<void>(full.append(value).expect("the list has room"));
    }
    FixedList<int, 6> wide = ::fixy::widen_list<6>(std::move(full));
    CRUCIBLE_TEST_ASSERT(kTest, wide.size() == 3 && digits_of(wide) == 123);
    static_cast<void>(wide.append(4).expect("the wide list has room"));
    CRUCIBLE_TEST_ASSERT(kTest, digits_of(wide) == 1234);
    FixedList<int, 6> const empty = ::fixy::widen_list<6>(FixedList<int, 6>{});
    CRUCIBLE_TEST_ASSERT(kTest, empty.size() == 0);

    int ends = 0;
    {
        auto const counter = ::foundation::core::to(ends);
        using Element = Counted<decltype(counter)>;
        FixedList<Element, 2> list{};
        for (int turn = 0; turn < 2; ++turn) {
            static_cast<void>(list.append(Element{counter}).expect("the list has room"));
        }
        FixedList<Element, 4> const widened = ::fixy::widen_list<4>(std::move(list));
        CRUCIBLE_TEST_ASSERT(kTest, widened.size() == 2 && ends == 0);
    }
    CRUCIBLE_TEST_ASSERT(kTest, ends == 2);
}

// fill_list gives the value of each position whose Option holds one, in the
// order of the positions, in a list of the capacity of the positions.  A
// function that gives a value for each position fills the list, and a
// function that gives none leaves it empty.  The door starts each slot as
// map_list and widen_list do, and their tests count the end of each element.
void test_fill_list() {
    FixedList<int, 6> const odd = ::fixy::fill_list<6>([](Index<6> position) noexcept {
        return position.raw() % 2 == 1 ? ::fixy::Option<int>::some(static_cast<int>(position.raw()))
                                       : ::fixy::Option<int>{::fixy::none};
    });
    CRUCIBLE_TEST_ASSERT(kTest, odd.size() == 3 && digits_of(odd) == 135);
    FixedList<int, 6> const full = ::fixy::fill_list<6>(
        [](Index<6> position) noexcept { return ::fixy::Option<int>::some(static_cast<int>(position.raw()) + 1); });
    CRUCIBLE_TEST_ASSERT(kTest, full.size() == 6 && digits_of(full) == 123456);
    FixedList<int, 6> const empty =
        ::fixy::fill_list<6>([](Index<6>) noexcept { return ::fixy::Option<int>{::fixy::none}; });
    CRUCIBLE_TEST_ASSERT(kTest, empty.size() == 0);
}

// A list of the first count numbers from 1, for a constant evaluation.
constexpr FixedList<int, 4> list_of(int count) noexcept {
    FixedList<int, 4> list;
    for (int value = 1; value <= count; ++value) {
        static_cast<void>(list.append(value).expect("the list has room"));
    }
    return list;
}

constexpr int sum_of(FixedList<int, 4> const& list) noexcept {
    int sum = 0;
    for (int const element : list) {
        sum += element;
    }
    return sum;
}

// The View of a FixedList comes from a reference to the array of its slots,
// with no compare with a null pointer.  The build sets
// -fno-delete-null-pointer-checks, and with it GCC 16 does not fold the
// compare of the address of a block-scope static object with a null pointer
// in a constant evaluation.  A loop over a static FixedList is then a
// constant expression only when the View has no such compare.
void test_view_of_a_static_list_is_constant() {
    static constexpr FixedList<int, 4> three = list_of(3);
    static constexpr FixedList<int, 4> none = list_of(0);
    static constexpr int sum = sum_of(three);
    static constexpr int empty_sum = sum_of(none);
    static_assert(sum == 6 && empty_sum == 0);
    CRUCIBLE_TEST_ASSERT(kTest, sum_of(three) == 6 && sum_of(none) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, none.view().size() == 0);
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& /*test*/, PropertyPlan const& plan) {
    test_append_until_full();
    test_take_last_and_clear();
    test_clear_ends_the_borrows_of_the_list();
    test_clear_in_each_round_ends_the_borrows_of_the_list();
    test_expect_empty();
    test_each_element_ends_once();
    test_full_gives_a_linear_value_back();
    test_list_of_sums();
    test_list_agrees_with_the_model(plan);
    test_value_doors_agree_with_the_model(plan);
    test_value_doors_end_each_element_once();
    test_drain_from_the_slots();
    test_drain_of_owners_ends_each_one();
    test_drain_with_a_body_that_writes_the_list();
    test_drain_of_a_static_list_that_its_body_changes();
    test_drain_ends_an_element_before_the_next_one();
    test_value_doors_of_a_linear_list();
    test_a_destructor_finds_a_whole_list<true>();
    test_a_destructor_finds_a_whole_list<false>();
    test_a_destructor_that_changes_the_list_ends_the_process();
    test_an_append_from_a_destructor_ends_the_process();
    test_an_assignment_that_changes_the_list_ends_the_process();
    test_value_doors_of_an_element_that_runs_no_code<StampElements>(
        plan, "the value doors of a FixedList of a sealed element agree with its model");
    test_value_doors_of_an_element_that_runs_no_code<BoxElements>(
        plan, "the value doors of a FixedList of a Box agree with its model");
    test_value_doors_of_an_element_that_runs_no_code<ConstWordElements>(
        plan, "the value doors of a FixedList of an element with no assignment agree with its model");
    test_a_body_of_update_that_ends_the_element_ends_the_process();
    test_an_index_past_the_count_ends_the_process();
    test_iteration_verbs_of_a_list();
    test_move_to_back_if();
    test_move_to_back_ends_each_element_once();
    test_a_predicate_that_changes_the_list_ends_the_process();
    test_map_list_copies();
    test_map_list_and_try_map_list();
    test_widen_list();
    test_fill_list();
    test_view_of_a_static_list_is_constant();
    ::fixy::check::pass(kTest, "test_core_list: all tests passed\n");
    return 0;
}
