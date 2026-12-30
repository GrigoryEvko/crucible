// The compile-time checks of foundation/core/WholeMove.h.

#include <foundation/core/WholeMove.h>

#include <meta>
#include <type_traits>

namespace foundation::core::whole_move_checks {

// An owner that ends with its holder.
class Kept {
public:
    constexpr explicit Kept(int handle) noexcept : handle_{handle} {}
    constexpr Kept(Kept&& from, WholeMove const& = whole_move_at(std::meta::access_context::current())) noexcept
        : handle_{from.handle_} {
        from.handle_ = 0;
    }
    constexpr ~Kept() {}

    [[nodiscard]] constexpr int handle() const noexcept { return handle_; }

private:
    int handle_;
};

// The nothrow trait is false for the owner, and it is true for each holder, because the
// holder reads the noexcept of the constructor alone.  A change of either answer in the
// compiler would open or close each door of the base that asks the trait.
static_assert(!std::is_nothrow_move_constructible_v<Kept>);
static_assert(!std::is_copy_constructible_v<Kept> && !std::is_move_assignable_v<Kept>);

// The concept names the owner, and neither a type with a free move nor an object that
// does not move.
struct DoesNotMove {
    constexpr DoesNotMove() noexcept = default;
    DoesNotMove(DoesNotMove&&) = delete;
};
struct MoveCanThrow {
    MoveCanThrow(MoveCanThrow&&) {}
};
static_assert(MovesWithHolder<Kept>);
static_assert(!MovesWithHolder<int> && !MovesWithHolder<int&> && !MovesWithHolder<int const>);
static_assert(!MovesWithHolder<DoesNotMove> && !MovesWithHolder<MoveCanThrow> && !MovesWithHolder<Kept const>);

// A class that takes the key and breaks a rule of such an owner is none: its move with the
// key can throw, or it has an assignment from its own class.  The key still knows it, so
// no wrapper takes it out.
struct KeyedMoveCanThrow {
    constexpr KeyedMoveCanThrow() noexcept = default;
    constexpr KeyedMoveCanThrow(KeyedMoveCanThrow&&,
                                WholeMove const& = whole_move_at(std::meta::access_context::current())) {}
};
struct AssignedFromItself {
    constexpr AssignedFromItself() noexcept = default;
    constexpr AssignedFromItself(AssignedFromItself&&,
                                 WholeMove const& = whole_move_at(std::meta::access_context::current())) noexcept {}
    constexpr AssignedFromItself& operator=(AssignedFromItself&&) noexcept { return *this; }
};
static_assert(TakesWholeMove<Kept> && TakesWholeMove<KeyedMoveCanThrow> && TakesWholeMove<AssignedFromItself>);
static_assert(!MovesWithHolder<KeyedMoveCanThrow> && !MovesWithHolder<AssignedFromItself>);
static_assert(detail::key_answer_of(^^KeyedMoveCanThrow) == detail::KeyAnswer::broken);
static_assert(detail::key_answer_of(^^AssignedFromItself[2]) == detail::KeyAnswer::broken);
static_assert(detail::key_answer_of(^^Kept) == detail::KeyAnswer::staying);
static_assert(detail::key_answer_of(^^MoveCanThrow) == detail::KeyAnswer::none);

// A constructor that takes any arguments takes no key: it builds an object and moves none.
struct BuildsFromEachArgument {
    BuildsFromEachArgument() noexcept = default;
    template <class... Arguments>
    constexpr explicit BuildsFromEachArgument(Arguments&&... /*arguments*/) noexcept {}
    BuildsFromEachArgument(BuildsFromEachArgument&&) = delete;
};
static_assert(!TakesWholeMove<BuildsFromEachArgument> && !MovesWithHolder<BuildsFromEachArgument>);

// The holders: an implicit move constructor, a second level, a base and a move
// constructor that the class writes.
struct Holder {
    Kept first;
    Kept second;
};
struct Nested {
    Holder holder;
    int count = 0;
};
struct Derived : Kept {
    using Kept::Kept;
};
class Written {
public:
    constexpr explicit Written(int handle) noexcept : kept_{handle} {}
    constexpr Written(Written&& from) noexcept : kept_{static_cast<Kept&&>(from.kept_)} {}
    constexpr ~Written() {}

    [[nodiscard]] constexpr int handle() const noexcept { return kept_.handle(); }

private:
    Kept kept_;
};
static_assert(std::is_nothrow_move_constructible_v<Holder> && std::is_nothrow_move_constructible_v<Nested>);
static_assert(std::is_nothrow_move_constructible_v<Derived> && std::is_nothrow_move_constructible_v<Written>);

// A holder has no move assignment (the move assignment of a holder).
static_assert(!std::is_move_assignable_v<Holder> && !std::is_move_assignable_v<Nested>);

[[nodiscard]] consteval bool moves_with_each_holder() {
    Nested nested{Holder{Kept{1}, Kept{2}}, 3};
    Nested const next{static_cast<Nested&&>(nested)};
    Written written{6};
    Written const next_written{static_cast<Written&&>(written)};
    Derived derived{7};
    Derived const next_derived{static_cast<Derived&&>(derived)};
    return next.holder.first.handle() == 1 && next.holder.second.handle() == 2 && next.count == 3
        && next_written.handle() == 6 && next_derived.handle() == 7;
}
static_assert(moves_with_each_holder());

// A class template that wraps the owner is no holder.  The arguments of the class and of
// each class around it tell a wrapper, also through an array of owners.  A template with
// other arguments, such as a holder with a number, is a holder.
template <class T>
struct Wrapper {
    struct Slot {};
};
template <int Count>
struct NumberedHolder {
    Kept kept;
};
class Incomplete;
template <class Tag>
struct TaggedHolder {
    Kept kept;
};
static_assert(detail::wraps_staying_owner(^^Wrapper<Kept>) && detail::wraps_staying_owner(^^Wrapper<Kept[2]>));
static_assert(detail::wraps_staying_owner(^^Wrapper<Kept>::Slot) && !detail::wraps_staying_owner(^^Wrapper<int>::Slot));
static_assert(detail::wraps_staying_owner(^^Wrapper<KeyedMoveCanThrow>));
static_assert(!detail::wraps_staying_owner(^^Wrapper<Holder>) && !detail::wraps_staying_owner(^^Wrapper<Derived>));
static_assert(!detail::wraps_staying_owner(^^NumberedHolder<2>) && !detail::wraps_staying_owner(^^Holder));
static_assert(!detail::wraps_staying_owner(^^TaggedHolder<Incomplete>));

// A wrapper that asks for the key is such an owner itself, and it moves with its holder.
// It gives its key on to its storage, which gives it to the owner.
template <class T>
struct Storage {
    T value;

    constexpr explicit Storage(int handle) noexcept : value{handle} {}
    constexpr Storage(Storage&& from, WholeMove const& key) noexcept : value{static_cast<T&&>(from.value), key} {}
};
template <class T>
struct KeyedWrapper {
    Storage<T> storage;

    constexpr explicit KeyedWrapper(int handle) noexcept : storage{handle} {}
    constexpr KeyedWrapper(KeyedWrapper&& from,
                           WholeMove const& key = whole_move_at(std::meta::access_context::current())) noexcept
        : storage{static_cast<Storage<T>&&>(from.storage), key} {}
};
struct WrapperHolder {
    KeyedWrapper<Kept> wrapped;
    NumberedHolder<1> numbered;
};
static_assert(MovesWithHolder<KeyedWrapper<Kept>> && std::is_nothrow_move_constructible_v<WrapperHolder>);

[[nodiscard]] consteval bool moves_a_wrapper_with_its_holder() {
    WrapperHolder holder{KeyedWrapper<Kept>{8}, NumberedHolder<1>{Kept{9}}};
    WrapperHolder const next{static_cast<WrapperHolder&&>(holder)};
    return next.wrapped.storage.value.handle() == 8 && next.numbered.kept.handle() == 9;
}
static_assert(moves_a_wrapper_with_its_holder());

// Only whole_move_at builds a key, and nothing copies one.
static_assert(!std::is_default_constructible_v<WholeMove> && !std::is_copy_constructible_v<WholeMove>);
static_assert(!std::is_copy_assignable_v<WholeMove> && std::is_empty_v<WholeMove>);

}  // namespace foundation::core::whole_move_checks
