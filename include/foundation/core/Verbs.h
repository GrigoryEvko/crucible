#pragma once

// The verb table of the base, the shared verbs of the language, and the check
// of the closed surface of a family type.
//
// Verb table
//
// One kind of operation has one name in each type of foundation and fixy.
// The first column is the kind, the second is the name, and the text is the
// meaning of the name.
//
//   borrow a run          view()          gives a View of each element.  The
//                                         call has no check
//   borrow a part         window(...)     gives a View of a part of the run
//   borrow by a place     get(place)      gives an Option of a Ref.  The
//                                         Option has no value when the place
//                                         holds no element
//                         get_mut(place)  the same, with a Ref that writes
//   borrow by a proof     at(index)       gives the element with no check.
//                                         The type of the index proves that
//                                         the place holds an element
//   borrow in a frame     with_mut(body)  calls body with the ViewMut of the
//                                         elements.  Two forms stay, by the
//                                         fact below
//   copy an element       read(place)     gives a copy of the element at the
//                                         place, and no borrow of the storage
//   write an element      write(place, value)
//                                         puts value at the place in one
//                                         assignment, with no body
//   fatal unwrap         expect(why)     gives the value, or ends the
//                                         process with the reason
//   consume               consume()       ends the object and gives the
//                                         value that it holds
//   consume and convert   into_*()        ends the object and gives a value
//                                         of a different type.  The member
//                                         is && qualified or static
//   fallible form         try_*()         gives an Option or a Result, and
//                                         it does not end the process
//   borrow conversion     as_*()          gives a second form of the same
//                                         object, with no copy of an element
//                                         and no allocation
//   copy that allocates   to_*(alloc)     gives a new object, and takes the
//                                         capability that allocates
//   count                 size()          the number of elements
//                         is_empty()      true when size() is 0, as a bool
//   sum                   match(arms...)  calls one arm for the case that
//                                         the sum holds
//   growth                push, append    add one element, or each element
//                                         of a run
//   iteration             enumerate, reverse, windows, chunks, walk, and
//                         begin and end, the members that `for (x : c)`
//                         calls
//   door                  mint_*()        a free function, and the only door
//                                         to a type that holds an invariant
//
// The integer and byte changes narrow, widen, decode, enum_from and bit_cast
// are free functions of foundation/core/Convert.h.  They keep these names.
// A member type that names the element of an owner is element_type.  A member
// whose place is a masked key adds _masked to the name of its kind, such as
// read_masked(key) and write_masked(key, value).
//
// Two forms of with_mut, by a fact of the storage.  An owner that holds its
// elements inline cannot give its storage to a frame with no copy of an
// element.  It lends the elements in place through a member of a holder of its
// key: holder.with_mut(body), as a holder Keyed of a FixedArray does
// (foundation/core/Keyed.h).  An owner that holds its
// elements on the heap alone moves a pointer and a count.  It moves into the
// free door and comes back from it: with_mut(std::move(owner), body), as
// HeapArray does (foundation/core/Array.h, ArrayFrameOwner).
//
// What the check below enforces of the table: a public member has a name of
// the shared verbs or of the family list, no list admits a retired name, a
// member into_* consumes its object, and CountsByVerbTable states the two
// lines of a count.  The check reads no result type and no parameter of a
// member function, and it does not read a free function.  So no type
// enforces these lines: the result of get, get_mut, at, read, view, window,
// size, expect, try_*, as_* and to_*, the && of consume, the capability of to_*,
// the choice between get and at, the prefix of a mint, the form of a
// with_mut by the storage, and the name element_type.
//
// Shared verbs and closed surface
//
// The verbs of the table that a member can take, and the language protocols,
// are the shared operations of the families.  Each public member of a family
// type is one of these three:
//
//   a shared verb     match, expect, get, get_mut, at, read, write, view,
//                     window, with_mut, size, is_empty, push, append,
//                     consume, the iteration verbs enumerate, reverse,
//                     windows, chunks and walk, and begin and end, the
//                     members that `for (x : c)` calls.
//                     The mints are free functions, so no member takes
//                     their names.  zip is a name of the family list of
//                     Walk (foundation/core/Walk.h)
//   a member of a protocol of the base
//                     the members of the niche protocol of
//                     foundation/core/Choice.h and of the word protocol of
//                     foundation/core/Atomic.h, which a class states in its
//                     own definition, and the mark of a key of the base
//   a language protocol
//                     a constructor, the destructor, an assignment, and the
//                     compare operators == and <=>.  The dereference
//                     (operator* and operator->) and the cursor of a loop
//                     (operator* and operator++) only when the check grants
//                     them, because a type that can be empty has no
//                     dereference
//   a name of the family list
//                     the list that the check file of the family states one
//                     time, as one text of names with one space between two
//                     names.
//
// closed_surface<T, Grants...>(family_list) reads each public member of T,
// and of each public base of T, by reflection.  A public data member, a
// member type, a conversion function and each other operator need a name or
// a kind of the three lists too, so an unknown shape is refused.  A member
// with a retired name is refused also when the family list names it, and so
// is a member function into_* that is not && qualified and not static.  The
// first member that is refused gives a verdict that is not closed, and its
// text names the member and the type.  CRUCIBLE_CLOSED_SURFACE(family_list, T,
// Grants...) asserts the verdict, so such a member fails the build with
// that text.  The type comes after the list, so a comma in its template
// arguments needs no parentheses.
//
//   inline constexpr TextView choice_names{"none NoValue some is_some ..."};
//   CRUCIBLE_CLOSED_SURFACE(choice_names, Option<int>);
//   CRUCIBLE_CLOSED_SURFACE(choice_names, OptionCursor<int>, CursorProtocol);
//
// The walk is a template on the type that it checks, so only a unit that
// calls the check evaluates it.  Its cost is linear in the public members of
// T and its bases, and in the length of the two lists for each member.

#include <foundation/NoObject.h>
#include <foundation/core/Text.h>

#include <cstddef>
#include <meta>
#include <type_traits>

namespace foundation::core {

// The names of the shared verbs that a member can take.
inline constexpr TextView shared_verbs{"match expect get get_mut at read write view window with_mut size is_empty "
                                       "push append consume enumerate reverse windows chunks walk begin end"};

// The names of the members of the protocols of the base that a class states
// in its own definition: the niche protocol of foundation/core/Choice.h, the
// word protocol of foundation/core/Atomic.h, and the mark of a key of the
// base.  A gate of the protocol reads each one, so each one is public.
inline constexpr TextView protocol_members{
    "niche_empty is_niche_empty is_niche_empty_never_built is_niche_voucher atomic_word_type to_atomic_word "
    "from_atomic_word atomic_empty_word is_atomic_word_of_niche"};

// The names that the table retires.  Each one names a borrow, and the table
// gives the borrow a name: a run is view(), and the first element is first()
// of a View.  No family list admits one of them.  A name stands here only
// when each member of the base with that name has the retired meaning.  So
// span, back and carrier are not here: span is also the span of a timing
// sink, back is also the second arm of a fold of the session layer, and
// carrier is also a field of the delegation facts of that layer.
inline constexpr TextView retired_verbs{"cspan raw_ptr front"};

// The prefix of a member that ends its object and gives a value of a
// different type.  Such a member function is && qualified or static.
inline constexpr TextView consume_prefix{"into_"};

// A type that gives the count of its elements: size() of a const object.
template <class T>
concept HasSize = requires(T const& object) { object.size(); };

// A type that answers the question of the count with the name of the table:
// is_empty() of a const object gives a bool.
template <class T>
concept HasIsEmpty = requires(T const& object) { requires std::is_same_v<decltype(object.is_empty()), bool>; };

// A type that answers the question of the count with the retired name:
// empty() of a const object gives a bool.  The empty(key) of a niche takes an
// argument and gives the empty value, so it is not this form.
template <class T>
concept HasRetiredEmpty = requires(T const& object) { requires std::is_same_v<decltype(object.empty()), bool>; };

// The two lines of a count in the table: the type gives size() and
// is_empty(), and it does not give the retired empty().  The check file of an
// owner states it for the owner.
template <class T>
concept CountsByVerbTable = HasSize<T> && HasIsEmpty<T> && !HasRetiredEmpty<T>;

// The grant of the dereference: operator* and operator->.  Only a type with
// no empty state takes it, such as Ref, Box and CacheLine.
struct DereferenceProtocol final {};

// The grant of the cursor of a loop: operator* and operator++.
struct CursorProtocol final {};

// A grant of a language protocol that the check knows.  An unknown grant is
// refused, so a check cannot grant a protocol that the language does not have.
template <class Grant>
concept LanguageProtocolGrant = std::is_same_v<Grant, DereferenceProtocol> || std::is_same_v<Grant, CursorProtocol>;

class SurfaceVerdict;

// The door of a SurfaceVerdict to the raw constructor of a TextView (the
// doors of a text of foundation/core/Text.h).  Its one member is private,
// and SurfaceVerdict is its one friend.  The invariant: the verdict holds
// size_ characters of its own array, and each write of the verdict stops at
// the end of the array.  A home owner row of utils/rule-table.txt keeps this
// definition in this header.
class SurfaceVerdictTextDoor final : ::foundation::NoObject<SurfaceVerdictTextDoor> {
    friend class SurfaceVerdict;

    [[nodiscard]] static constexpr TextView text_(char const* first, std::size_t size) noexcept {
        return TextView{first, size};
    }
};

// The answer of the check.  A closed verdict has an empty text.  Each other
// verdict names the first public member that the check refuses.  data() and
// size() give the text, which static_assert prints as its message, and view()
// gives it as a TextView.
class SurfaceVerdict {
    // The last byte of the buffer stays zero, so a zero follows the text.
    static constexpr std::size_t capacity_ = 512;

    char text_[capacity_]{};
    std::size_t size_ = 0;

    // Appends the characters of text.  A text past the capacity stops one
    // byte before it.
    consteval void append_(TextView text) noexcept {
        char const* const first = detail::text_first_(text);
        for (std::size_t index = 0; index < text.size() && size_ + 1 < capacity_; ++index) {
            text_[size_] = first[index];
            ++size_;
        }
    }

public:
    // The closed verdict.
    consteval SurfaceVerdict() noexcept = default;

    // The verdict that refuses a public member of a checked type, from the
    // texts that name the two and the text of the cause.
    consteval SurfaceVerdict(TextView member, TextView checked, TextView cause) noexcept {
        append_("the public member ");
        append_(member);
        append_(" of ");
        append_(checked);
        append_(cause);
    }

    // The verdict of a member with a name of no list.
    consteval SurfaceVerdict(TextView member, TextView checked) noexcept
        : SurfaceVerdict{member, checked, " is no shared verb, no language protocol and no name of the family list"} {}

    [[nodiscard]] constexpr bool is_closed() const noexcept { return size_ == 0; }
    [[nodiscard]] constexpr char const* data() const noexcept { return text_; }
    [[nodiscard]] constexpr std::size_t size() const noexcept { return size_; }

    // The text.  The view borrows this verdict, so a view of a temporary
    // verdict is refused: it would dangle at the end of the full expression.
    [[nodiscard]] constexpr TextView view() const& noexcept { return SurfaceVerdictTextDoor::text_(text_, size_); }
    TextView view() const&& = delete("a view of a temporary SurfaceVerdict points into an object that the full "
                                     "expression ends");
};

namespace detail {

// True when word is one of the names of list.  One space divides two names
// of list.  Complexity: linear in the length of list.
[[nodiscard]] consteval bool lists_name_(TextView list, TextView word) noexcept {
    char const* const text = text_first_(list);
    std::size_t const size = list.size();
    char const* const wanted = text_first_(word);
    std::size_t start = 0;
    // The two builtins fold in the compiler, so the evaluation takes one
    // step for each name of list and not one step for each character.
    while (start < size) {
        char const* const space = static_cast<char const*>(__builtin_memchr(text + start, ' ', size - start));
        std::size_t const stop = space == nullptr ? size : static_cast<std::size_t>(space - text);
        if (stop - start == word.size() && __builtin_memcmp(text + start, wanted, word.size()) == 0) return true;
        start = stop + 1;
    }
    return false;
}

// True when member is a language protocol: a constructor, the destructor, an
// assignment, == or <=>, or a granted dereference or cursor operator.
[[nodiscard]] consteval bool is_language_protocol_(std::meta::info member, bool grants_dereference,
                                                   bool grants_cursor) {
    if (std::meta::is_constructor(member) || std::meta::is_constructor_template(member)
        || std::meta::is_destructor(member)) {
        return true;
    }
    if (!std::meta::is_operator_function(member) && !std::meta::is_operator_function_template(member)) return false;
    switch (std::meta::operator_of(member)) {
        case std::meta::operators::op_equals:
        case std::meta::operators::op_equals_equals:
        case std::meta::operators::op_spaceship:
            return true;
        case std::meta::operators::op_star:
            return grants_dereference || grants_cursor;
        case std::meta::operators::op_arrow:
            return grants_dereference;
        case std::meta::operators::op_plus_plus:
            return grants_cursor;
        // Each other operator is a verb of the class, which its list names
        // or the surface refuses.
        case std::meta::operators::op_new:
        case std::meta::operators::op_delete:
        case std::meta::operators::op_array_new:
        case std::meta::operators::op_array_delete:
        case std::meta::operators::op_co_await:
        case std::meta::operators::op_parentheses:
        case std::meta::operators::op_square_brackets:
        case std::meta::operators::op_arrow_star:
        case std::meta::operators::op_tilde:
        case std::meta::operators::op_exclamation:
        case std::meta::operators::op_plus:
        case std::meta::operators::op_minus:
        case std::meta::operators::op_slash:
        case std::meta::operators::op_percent:
        case std::meta::operators::op_caret:
        case std::meta::operators::op_ampersand:
        case std::meta::operators::op_pipe:
        case std::meta::operators::op_plus_equals:
        case std::meta::operators::op_minus_equals:
        case std::meta::operators::op_star_equals:
        case std::meta::operators::op_slash_equals:
        case std::meta::operators::op_percent_equals:
        case std::meta::operators::op_caret_equals:
        case std::meta::operators::op_ampersand_equals:
        case std::meta::operators::op_pipe_equals:
        case std::meta::operators::op_exclamation_equals:
        case std::meta::operators::op_less:
        case std::meta::operators::op_greater:
        case std::meta::operators::op_less_equals:
        case std::meta::operators::op_greater_equals:
        case std::meta::operators::op_ampersand_ampersand:
        case std::meta::operators::op_pipe_pipe:
        case std::meta::operators::op_less_less:
        case std::meta::operators::op_greater_greater:
        case std::meta::operators::op_less_less_equals:
        case std::meta::operators::op_greater_greater_equals:
        case std::meta::operators::op_minus_minus:
        case std::meta::operators::op_comma:
        default:
            return false;
    }
}

// True when member has no name of its own that a list can hold: an operator
// that the grants do not give, a conversion function, or an unnamed member.
[[nodiscard]] consteval bool has_no_listed_name_(std::meta::info member) {
    return std::meta::is_operator_function(member) || std::meta::is_operator_function_template(member)
        || std::meta::is_conversion_function(member) || std::meta::is_conversion_function_template(member)
        || !std::meta::has_identifier(member);
}

// True when name starts with prefix.  Complexity: linear in the length of
// prefix.
[[nodiscard]] consteval bool starts_with_(TextView name, TextView prefix) noexcept {
    return name.size() >= prefix.size() && __builtin_memcmp(text_first_(name), text_first_(prefix), prefix.size()) == 0;
}

// True when member is a member function that keeps its object: it is not
// static and not && qualified.  A member template has no type before its
// instance, so the check reads only its name.
[[nodiscard]] consteval bool keeps_its_object_(std::meta::info member) {
    return std::meta::is_function(member) && !std::meta::is_static_member(member)
        && !std::meta::is_rvalue_reference_qualified(member);
}

// A static text of a text that reflection gives, through mint_static_text
// of foundation/core/Text.h.  The static string has a zero after its last
// character and no zero before it, because a reflected name holds no zero.
// Anchor is the checked type, so a call that names it depends on the
// template of the walk, and only a unit that runs the check instantiates
// std::define_static_string.  Complexity: linear in the length of the text.
template <std::meta::info Anchor, class Text>
[[nodiscard]] consteval TextView static_text_(Text const& text) {
    return mint_static_text(std::define_static_string(text));
}

// The verdict of the public members of type, and of its public bases, for
// the checked type.  The context of no class reads only the public members
// and the public bases.  Complexity: linear in the public members of type
// and its bases, and in the length of the lists for each member.
template <std::meta::info Checked>
consteval SurfaceVerdict surface_verdict_(std::meta::info type, TextView family_list, bool grants_dereference,
                                          bool grants_cursor) {
    std::meta::access_context const outside = std::meta::access_context::unprivileged();
    for (std::meta::info const member : std::meta::members_of(type, outside)) {
        if (is_language_protocol_(member, grants_dereference, grants_cursor)) continue;
        if (!has_no_listed_name_(member)) {
            TextView const name = static_text_<Checked>(std::meta::identifier_of(member));
            // No shared verb is a retired name or a name into_*, so only a
            // name that the family list admits takes the two checks of the
            // table.
            if (lists_name_(shared_verbs, name) || lists_name_(protocol_members, name)) continue;
            if (lists_name_(family_list, name)) {
                if (lists_name_(retired_verbs, name)) {
                    return SurfaceVerdict{static_text_<Checked>(std::meta::display_string_of(member)),
                                          static_text_<Checked>(std::meta::display_string_of(Checked)),
                                          " has a name that the verb table retires"};
                }
                if (starts_with_(name, consume_prefix) && keeps_its_object_(member)) {
                    return SurfaceVerdict{static_text_<Checked>(std::meta::display_string_of(member)),
                                          static_text_<Checked>(std::meta::display_string_of(Checked)),
                                          " has the name of a consume and keeps its object: the verb table asks for "
                                          "a member that is && qualified or static"};
                }
                continue;
            }
        }
        return SurfaceVerdict{static_text_<Checked>(std::meta::display_string_of(member)),
                              static_text_<Checked>(std::meta::display_string_of(Checked))};
    }
    for (std::meta::info const base : std::meta::bases_of(type, outside)) {
        SurfaceVerdict const verdict =
            surface_verdict_<Checked>(std::meta::type_of(base), family_list, grants_dereference, grants_cursor);
        if (!verdict.is_closed()) return verdict;
    }
    return SurfaceVerdict{};
}

}  // namespace detail

// The verdict of the public surface of the class T against the shared verbs,
// the language protocols with the grants, and family_list.
template <class T, LanguageProtocolGrant... Grants>
    requires std::is_class_v<T>
[[nodiscard]] consteval SurfaceVerdict closed_surface(TextView family_list) {
    return detail::surface_verdict_<^^T>(^^T, family_list, (std::is_same_v<Grants, DereferenceProtocol> || ...),
                                         (std::is_same_v<Grants, CursorProtocol> || ...));
}

}  // namespace foundation::core

// Asserts that the public surface of a type is closed, and prints the member
// that is not as the message of the failure.  The arguments after the list
// are the type and its grants.
#define CRUCIBLE_CLOSED_SURFACE(family_list, ...)                                           \
    static_assert(::foundation::core::closed_surface<__VA_ARGS__>(family_list).is_closed(), \
                  ::foundation::core::closed_surface<__VA_ARGS__>(family_list))
