#pragma once

// The Choice family: a value that can be absent, and the result of an
// operation that can fail.
//
// Result<T, E> holds one T or one error E.  A partial operation of the
// base gives a Result, and its caller handles the error with the same
// roads as for an Option: match(), ok(), err(), value_or() and expect().
// CRUCIBLE_TRY takes the value, or returns the error to the caller of the
// function.  map_err(fn) converts the error at a call site, so
// `CRUCIBLE_TRY(fd, open(path).map_err(to_open_error));` returns the error
// of the caller.
// An error is a value: a scoped enum, or a trivially copyable class of at
// most 16 bytes, so an error never allocates.  An error can also be a
// linear class, so a failed operation can give a resource back.  Err<E>
// marks an error, so `return err(Code::full);` and `return value;` both
// convert to the Result.  An Err<F> converts to a Result with the error E
// when F converts to E with no throw.  An Option and a Result do not convert
// to each other: ok() and ok_or() make the crossing.
//
// Option<T> holds one T or no value.  The only roads to the payload are a
// loop of zero or one turns over a niche or a plain Option, the total
// match(), value_or(), ok_or(), the combinators, and expect(), the fatal
// unwrap with a reason.  An owning Option has no loop, because its
// storage counts each lend of its payload and a cursor counts none.  The type has
// no operator* and no operator->, so a read of an empty Option is not
// possible.  The whole type is [[nodiscard]].
//
// A combinator is a match with one arm fixed by the shape of the sum, so
// the caller writes only the arm that does work.  An Option gives map,
// and_then and filter, which consume it, and is_some_and and is_none_or,
// which read it.  A Result gives map, map_err, and_then and or_else, which
// consume it, and is_ok_and and is_err_and, which read it.  A combinator
// is no second road to a result that a chain of the others gives: a
// default after a map is map(fn).value_or(fallback), and a side effect
// belongs in a match.  as_ref(option) of foundation/core/Ref.h gives the
// payload as an Option of a Ref.
//
// The loop and the borrow match read the payload.  The one road that writes
// the payload in place is the frame door option.with_mut(on_some, on_none)
// of foundation/core/Frame.h: on_some gets the RefMut of the payload, and
// the Option keeps it.  A Result gives its value and its error in place
// through the same door, and a OneOf gives its active alternative.
//
// A named Option has three doors that change it and drop no payload.
// take() gives the payload as an Option and leaves the named Option empty.
// fill(value) builds a payload in an empty Option.  replace(value) puts a new
// payload in and gives the old payload back as an Option.  An Option of a
// linear payload has no assignment, but its payload can move through one
// named Option with these doors, as in a loop over a linear session handle.
// expect_none(why) is the fatal end of an empty Option, the twin of expect:
// a full Option ends the process, so no payload drops.  The rule must-consume
// reads the empty state of a named Option through the annotations of
// foundation/Linear.h on these doors, on the two tests and on the two
// constructors of an empty Option.
//
// The storage has four forms, and the payload type selects the form:
//
//   niche    The payload declares an empty value through the members of the
//            niche protocol, which niche<T> reads.  The
//            Option then has the size of the payload, and the empty value
//            is the state "no value".
//   emptied  The payload is an owner on the core of foundation/core/Owner.h
//            whose emptied state is the empty value (the emptied niche of
//            that header), such as a block of bytes or a Box.  The Option
//            holds the owner alone and has its size.  Its move, its
//            assignment and its end are those of the owner, so a move leaves
//            the source empty, and is_some() is one test of the state, such
//            as the null test of a storage word.  A linear owner takes the
//            owning form.
//   plain    A payload with no niche whose copy, move and end are those of
//            its bytes.  The Option holds the payload and a tag, in the
//            layout of a plain Result.  Its copy, move and end are those of
//            its bytes too.  The tag is one byte, or one word of eight bytes
//            after a storage of whole words.  The x86-64 System V ABI then
//            gives it back in registers when it has at most 16 bytes.  The
//            Option is trivially copyable when its payload is.  A sealed
//            payload (foundation/ByteSeal.h) gives the Option an assignment
//            that copies the bytes, so the Option is sealed too.
//   owning   Each other payload.  The Option is move-only.  A move leaves
//            the source empty, and the destructor destroys the payload.
//            The end of a full Option of a linear payload ends the
//            process, because it would drop the payload.
//
// A move of a niche or plain Option is a copy of the bytes, so the source
// keeps its value.  The payload owns nothing in those two forms, so two
// copies of it are safe.  expect(), value_or() and the rvalue match()
// empty the source in each form.  An emptied Option and an owning Option
// own their payload, so they have no loop and give no Ref of the payload.
//
// A linear payload (foundation/Linear.h) takes the owning form, also when
// its bytes are trivially copyable, so a move never leaves a second copy
// of the value.  A sum with a linear alternative carries the linear marker
// itself, so the rule must-consume holds the sum to one consume.  An Option
// or a Result gives a linear payload only through a consumer that takes the
// Option or the Result as an rvalue: expect(), ok(), err(), the rvalue
// match(), and the combinators that transform.  A read through a const
// reference consumes nothing.  A consumer that drops a linear part does not
// exist: value_or() drops its fallback, ok() drops the error, the rvalue
// err() drops the value, and filter() drops a refused payload.  The loop
// gives each payload as const, so no cursor moves a payload out.
//
// An owner that ends with its holder (foundation/core/WholeMove.h) is a
// payload of an Option alone.  It takes the emptied or the owning form, and
// the Option then moves only together with the holder too (the owner that
// stays).  A Result and a OneOf give their payload on, so they refuse it.
//
// The families of foundation/core use only the language, the compiler
// builtins and the headers of the base allowance.  fixy/Core.h puts their
// public names into namespace fixy.  A check of a family does the same
// work in each build and with each contract semantic, and it ends the
// process through fatal() of the Report family.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/ByteMarks.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Frame.h>
#include <foundation/core/LendCount.h>
#include <foundation/core/Life.h>
#include <foundation/core/MustBeGiven.h>
#include <foundation/core/Oracle.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Record.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/core/Side.h>
#include <foundation/core/StatedValues.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/core/WholeMove.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/ConstevalList.h>
#include <foundation/reflect/Instance.h>
#include <foundation/reflect/TypeComponents.h>
#include <foundation/reflect/TypeList.h>

#include <concepts>
#include <cstddef>
#include <meta>
#include <new>
#include <type_traits>

namespace foundation::core {

// The state "no value".  The default constructor is explicit, so a braced
// list with no elements does not convert to it.
struct NoValue final {
    explicit constexpr NoValue() noexcept = default;
};

inline constexpr NoValue none{};

namespace side {

// The file of this header, which anchors the include root of the base in the
// test of the path of a header (the check of the statement).
struct ChoiceHeader final {};

// The class that a walk of holds_class looks for, beside the type that the
// walk reads (the check of the statement).
struct HeldClass final {};

}  // namespace side

class niche_statement;

namespace detail {

// The annotation of the mark Err.  No other class of the family carries it.
struct ErrorMarkKind final {};

// An Err<E>.  An Err marks a return, and it is not a value, so the payload
// gate and the error gate refuse it.  The concept reads only the annotations
// of the class T, so a unit cannot change its answer for a different type.
template <class T>
concept ErrMark = std::is_class_v<T> && ::foundation::reflect::carries_annotation(^^T, ^^ErrorMarkKind);

// The annotation of the primary template of niche.  A specialization does
// not carry it, so its absence tells that a type declares a niche.
struct UndeclaredNiche final {};

enum class OptionForm : unsigned char {
    niche,
    plain,
    owning,
    emptied,
};

// The storage of each Option, and the one reader of the niche of T.
template <class T, OptionForm Form>
class OptionSlot;

template <class T>
class NicheRead;

// The one reader of the emptied niche of an owner (the emptied form).
template <class T>
class EmptiedRead;

template <class T>
class ConsumedNiche;

// True when the file is a header of the two layers of the base.  The anchor
// is the file of this header, and its include root is the anchor with the
// path foundation/core/Choice.h cut off.  A header of the base is the root,
// then foundation/ or fixy/, with no path segment that starts with a dot,
// such as a segment .. that leaves the layers.  So each include root of a
// build, such as a layer root of the check units, gives one answer, and an
// anchor with a different path admits no file.  Complexity: linear in the
// two texts.
consteval bool is_layer_header(Side<side::ChoiceHeader, char const*> const& anchor, char const* file) {
    char const* const anchor_text = anchor.value();
    char const* const own_path = "foundation/core/Choice.h";
    std::size_t anchor_size = 0;
    while (anchor_text[anchor_size] != '\0')
        ++anchor_size;
    std::size_t own_size = 0;
    while (own_path[own_size] != '\0')
        ++own_size;
    if (anchor_size < own_size) return false;
    std::size_t const root_size = anchor_size - own_size;
    for (std::size_t index = 0; index < own_size; ++index) {
        if (anchor_text[root_size + index] != own_path[index]) return false;
    }
    for (std::size_t index = 0; index < root_size; ++index) {
        if (file[index] != anchor_text[index]) return false;
    }
    char const* const inner = file + root_size;
    constexpr char const* layer_heads[] = {"foundation/", "fixy/"};
    bool is_in_layer = false;
    for (char const* const head : layer_heads) {
        std::size_t same = 0;
        while (head[same] != '\0' && inner[same] == head[same])
            ++same;
        is_in_layer = is_in_layer || head[same] == '\0';
    }
    if (!is_in_layer) return false;
    for (char const* cursor = inner; cursor[0] != '\0'; ++cursor) {
        if (cursor[0] == '/' && cursor[1] == '.') return false;
    }
    return true;
}

}  // namespace detail

// The place of a niche statement: true when the declaration that makes the
// statement stands in a header of the base, at the scope of a class or of a
// namespace.  A mark that the body of a function makes or copies, such as
// the element of a container of the base, reads the name of its function,
// so it is no statement.  Only the default argument of the constructor of
// niche_statement builds a place, because the two constructors are private,
// so no caller names a file.  The copy is user-provided, so std::bit_cast and
// a lifetime start over bytes build no place, for the reasons that niche_key
// gives.  __builtin_FILE in the body of the constructor gives the file of
// this header, the anchor, and the build maps each file name in the same way.
class NicheStatementPlace final {
    friend class ::foundation::core::niche_statement;

    consteval explicit NicheStatementPlace(Site const& site) noexcept
        : is_in_base_{detail::is_layer_header(side_as<side::ChoiceHeader>(__builtin_FILE()), detail::site_file_(site))
                      && detail::site_function_(site)[0] == '\0'} {}
    consteval NicheStatementPlace(NicheStatementPlace const& other) noexcept : is_in_base_{other.is_in_base_} {}

    bool is_in_base_ = false;

public:
    NicheStatementPlace& operator=(NicheStatementPlace const&) = delete("a place is the file of one statement");
};

// The statement that no door of a payload builds its empty value (the check
// of the statement).  The default argument of the constructor reads the Site
// where the statement stands, and the payload gate admits only a statement
// of a header of the base at the scope of a class or of a namespace.  A copy
// reads the Site of the copy too, so a declaration of a different file that
// copies a statement of the base states nothing, and so does a mark that the
// body of a function of the base makes or copies.  The copy is user-provided,
// so std::bit_cast builds no mark.
class niche_statement final {
public:
    consteval niche_statement(NicheStatementPlace place = NicheStatementPlace{Site{__builtin_FILE(), __builtin_LINE(),
                                                                                   __builtin_FUNCTION()}}) noexcept
        : is_in_base_{place.is_in_base_} {}
    consteval niche_statement(niche_statement const& other,
                              NicheStatementPlace place = NicheStatementPlace{Site{__builtin_FILE(), __builtin_LINE(),
                                                                                   __builtin_FUNCTION()}}) noexcept
        : is_in_base_{other.is_in_base_ && place.is_in_base_} {}

    niche_statement&
    operator=(niche_statement const&) = delete("a niche statement stands in the file of its declaration");

    // True when the statement stands in a header of the base.
    [[nodiscard]] constexpr bool is_in_base() const noexcept { return is_in_base_; }

private:
    bool is_in_base_ = false;
};

// The builders of a class that states its niche and that builds a value from
// a raw value in a static member (the list of builders).  The class names
// each such member in an own public static member of the list:
//
//   static constexpr niche_builders<^^check, ^^constant> niche_built_by{};
//
// The walk of the statement admits a static member function or a static
// member function template of the class that the list names, with no
// voucher, as a door and as a member (the check of the statement).  The list
// states that each builder refuses the empty value of the niche, and the
// check file of the header of the class proves it for each builder: over
// each raw value of a finite domain, or by the constraint of a template.  A
// name of the list that is no static member of the class admits nothing.
// The list holds no state: the statement beside it stands in the base.
template <std::meta::info... Builders>
class niche_builders final {};

// The key of the niche protocol.  The empty value of a niche is a value that
// no valid T holds, such as a Ref that holds the null pointer, so only the
// storage of an Option reads it.  Each member of the protocol takes the key,
// and only detail::NicheRead<T> builds a niche_key<T>.  A key opens the niche
// of its own payload type only.  So the niche of a type gets a key that
// cannot read the niche of a different type.
//
// The protocol takes the key by reference, so nothing copies one.  Both
// constructors are user-provided and private, so std::bit_cast and a
// lifetime start over bytes build no key, for the reasons that grade_key of
// foundation/algebra/Graded.h gives.
template <class T>
class [[nodiscard]] niche_key final {
    friend class detail::NicheRead<T>;

    constexpr niche_key() noexcept {}
    constexpr niche_key(niche_key const&) noexcept {}

public:
    niche_key& operator=(niche_key const&) = delete("a niche key lives for one call of the niche protocol");

    // The mark of a key of the base (the check of the statement).
    static constexpr niche_statement is_niche_voucher{};
};

// The key of the two doors of the emptied niche of an owner (the emptied
// niche of foundation/core/Owner.h): the constructor of its emptied value and
// the test of its state.  Only detail::EmptiedRead<Owner> builds one, and it
// opens the doors of its own owner only.  The two constructors are
// user-provided and private, so std::bit_cast and a lifetime start over bytes
// build no key, as for niche_key.
template <class Owner>
class [[nodiscard]] emptied_key final {
    friend class detail::EmptiedRead<Owner>;

    constexpr emptied_key() noexcept {}
    constexpr emptied_key(emptied_key const&) noexcept {}

public:
    emptied_key&
    operator=(emptied_key const&) = delete("an emptied key lives for one call of the storage of an Option");
};

// The niche protocol.  A payload class T with an empty value that no valid
// T holds states its niche with two members of its own definition:
//
//   static constexpr T niche_empty(niche_key<T> const&) noexcept;    the empty value
//   constexpr bool is_niche_empty(niche_key<T> const&) const noexcept;
//
// The members must be public.  The key is the proof that the storage of an
// Option calls them, so no other code gets the empty value.  A class with no
// member of the protocol has no niche.  A member stands only in the definition
// of its class, so only the author of T states the niche of T, and the author
// also writes each door that builds a T.  A class that derives from T does
// not take the niche of T: the protocol reads the own members of a class only.
// A niche payload has trivial copy and move constructors and a trivial
// destructor, so the ABI passes the Option in registers.  Its assignment can
// be user-provided, as the assignment of a type that holds a byte seal is.
//
// niche<T> is the one reader of the members.  Only this header specializes
// it (the rule specialization-home refuses each other specialization), so no
// file states the niche of a type of a different file.
//
// The author of a type of the base can also state that no door of T builds
// the empty value, with a third member of T:
//
//   static constexpr niche_statement is_niche_empty_never_built{};
//
// The payload gate checks the statement at compile time (the check of the
// statement below): the constructors and the members of T, and the place of
// the mark of the statement in a header of the base.  So a type outside the base states
// no such fact.  With the statement, the storage of a full Option does not
// test the payload, also after a write of the payload in place through the
// frame door with_mut.  The storage of a full Option tests each payload of each
// other niche, in each build, and a payload equal to the empty value ends the
// process.
template <class T>
struct[[= detail::UndeclaredNiche{}]] niche {};

namespace detail {

// True when niche<T> is the primary template, so T declares no niche.
template <class T>
concept UndeclaredNicheOf = ::foundation::reflect::carries_annotation(^^niche<T>, ^^UndeclaredNiche);

// A type whose copy, move and end are those of its bytes, and whose copy
// assignment does not throw.  The assignment can be user-provided, as the
// assignment of a type that holds a byte seal is, so std::bit_cast builds
// no such value.  A copy then never allocates.  The niche gate and the
// error gate read this one concept, so their two rules stay the same.
template <class T>
concept TrivialCopyShape = std::is_trivially_copy_constructible_v<T> && std::is_trivially_move_constructible_v<T>
                        && std::is_trivially_destructible_v<T> && std::is_nothrow_copy_assignable_v<T>;

}  // namespace detail

// The niche of a class that gives the members of the protocol.  A class
// that gives only one of the two members, or a member of the wrong type,
// declares a niche that is not well formed, and the payload gate refuses it.
// NicheRead reads the statement of the class in the class itself.
template <class T>
    requires detail::NamesMemberNiche<T>
struct niche<T> {
    [[nodiscard]] static constexpr T empty(niche_key<T> const& key) noexcept
        requires requires(niche_key<T> const& held_key) {
            { T::niche_empty(held_key) } noexcept -> std::same_as<T>;
        }
    {
        return T::niche_empty(key);
    }

    [[nodiscard]] static constexpr bool is_empty(niche_key<T> const& key, T const& value) noexcept
        requires requires(niche_key<T> const& held_key, T const& held) {
            { held.is_niche_empty(held_key) } noexcept -> std::same_as<bool>;
        }
    {
        return value.is_niche_empty(key);
    }
};

namespace detail {

// The one reader of the niche of T, and the one class that builds a
// niche_key<T>.  The storage of a niche Option reads the empty value
// through its private members, and ConsumedNiche writes it into the slot of
// a consumed wrapper.  The gate and the lifetime mark read only its two
// facts, which are constants of type bool, and a decode reads only the bool
// of holds_empty.  So no other code gets an empty value or a key.
template <class T>
class NicheRead final {
    friend class OptionSlot<T, OptionForm::niche>;
    friend class ConsumedNiche<T>;

    [[nodiscard]] static constexpr T empty_() noexcept { return niche<T>::empty(niche_key<T>{}); }
    [[nodiscard]] static constexpr bool is_empty_(T const& value) noexcept {
        return niche<T>::is_empty(niche_key<T>{}, value);
    }

    // True when each byte of the empty value is zero.  A constant
    // evaluation reads the bytes.  A payload that is not trivially copyable
    // gives false.
    [[nodiscard]] static consteval bool empty_bytes_are_zero_() noexcept {
        if constexpr (!std::is_trivially_copyable_v<T>) {
            return false;
        } else {
            struct Image {
                unsigned char byte[sizeof(T)]{};
            };
            Image const image = __builtin_bit_cast(Image, empty_());
            for (unsigned char const byte : image.byte) {
                if (byte != 0) return false;
            }
            return true;
        }
    }

public:
    // True when the value holds the empty value of the niche.  This is the
    // validity test for a value that a bit copy made, such as a value that a
    // decode reads from wire bytes.  No constructor of T made such a value,
    // so it can hold the empty value, which no valid T holds.  The test gives
    // only the bool, and no empty value and no key.
    [[nodiscard]] static constexpr bool holds_empty(T const& value) noexcept
        requires(!UndeclaredNicheOf<T>)
    {
        return is_empty_(value);
    }

    // True when is_empty gives true for the empty value.
    [[nodiscard]] static consteval bool holds_its_empty() noexcept { return is_empty_(empty_()); }

    // True when T states in a member of its own that no door of T builds the
    // empty value.  The payload gate holds the type and the place of the
    // statement (the check of the statement).
    [[nodiscard]] static consteval bool is_empty_never_built() noexcept { return declares_own_niche_statement<T>(); }

    // True when the statement of T is a niche_statement, and no reference to
    // one.
    [[nodiscard]] static consteval bool is_statement_well_formed() noexcept {
        if constexpr (is_empty_never_built()) {
            return std::same_as<decltype(T::is_niche_empty_never_built), niche_statement const>;
        } else {
            return true;
        }
    }

    // True when each byte of the empty value is zero, and false when a
    // constant evaluation cannot read the bytes, such as the bytes of a
    // pointer.  So the answer fails closed.
    [[nodiscard]] static consteval bool empty_has_zero_bytes() noexcept {
        if constexpr (requires { typename std::bool_constant<empty_bytes_are_zero_()>; }) {
            return empty_bytes_are_zero_();
        } else {
            return false;
        }
    }
};

// Check of the statement
//   A payload that states that no door builds its empty value gets no test
//   of its payload in the storage of a full Option.  So the payload gate
//   holds three checks of the statement (CheckedStatement).  The two walks
//   judge each member that is not private, because a class outside reaches
//   a protected member through a class that derives from T.
//
//   1. The doors build no empty value (BuildsNoEmptyValue).
//      - T is no aggregate, and it has no public default constructor, so no
//        code builds a T from its members or from nothing.
//      - Each door takes a voucher.  A door is a constructor other than copy
//        and move, and a static member function that gives a value that
//        holds a T, such as a T, an Option of a T or a class with a field of
//        T (holds_class).  A voucher is a key, which is a class with no
//        constructor that a class outside can call and that states the mark
//        of a key of the base, such as RefKey, or a payload whose statement
//        passes the three checks, such as the RunAddress of a DataAddress.  A
//        raw value then comes in only through a door that checks it, or
//        beside a value that is not empty.  A door with no voucher is refused
//        also when it takes no raw value, such as a door from an empty tag.
//        Such a door carries nothing, so its body picks a constant, and the
//        constant can be the empty value, as for a door from nothing.
//      - A static data member that holds a T is a door with no parameter, at
//        each access, because a friend or a nested class can copy a private
//        one.  A member variable template is refused too.
//      - A member function that is not static is no door.  Its object is a
//        valid T, so it is a voucher, and its body has the trust of the body
//        of a constructor that takes a voucher.
//      - T has no constructor template that is not private, because a
//        reflection reads no parameter of a template.  T builds no value
//        from std::nullptr_t, a pointer, an int or an unsigned long long at
//        all.
//      - A static member function or a static member function template that
//        the list of builders of T names is admitted with no voucher.  The
//        check file of the header of T proves that each such builder refuses
//        the empty value (the list of builders).
//   2. No member that is not private writes the payload
//      (WritesNoEmptyValue).  The frame door with_mut gives the payload in
//      place, and a local can change before some(), so a member that writes
//      a T could write the empty value.  T has no base class, no mutable
//      member, no member function that is not const other than a constructor
//      and a special member, and no static member function with a parameter
//      that can write.  A non-static data member that is not private holds
//      no state that a write changes: it is a const scalar, as the number of
//      a structural class is, or an empty class, such as a byte_seal.  GCC
//      16 reflection gives no const qualifier of a member function template,
//      so T has no member function template other than a constructor
//      template and a static builder of its list.
//   3. The statement is of the base (StatedInBase).  The statement is a
//      niche_statement, an own member of T, and its mark
//      stands in a header of include/foundation or include/fixy.  A
//      reflection reads the members of a class and of its nested classes,
//      but it does not see a friend or a body.  So the kind niche-access of
//      the rule proof-routes of the quarantine plugin reads each body outside
//      the class that has its access: a body that writes a field, or calls a
//      constructor or a writing member that is not public, is an error,
//      unless it takes a niche key.  The file of a mark is the file that
//      holds it, because the tree holds no #line directive and no line
//      marker (the quarantine plugin and the rule banned refuse each one).
//   A private constructor, such as the constructor of the empty value, is a
//   member of the class of the author, as the statement is.

// True when a payload states in a member of its own that no door builds its
// empty value.
template <class U>
inline constexpr bool states_empty_never_built = declares_own_niche_statement<U>();

// True when the statement of the type passes the three checks of the check
// of the statement.  The definition is after the three concepts.
consteval bool is_statement_checked(std::meta::info type);

// True when the member is a niche_statement of a header of the base: a
// variable of the type niche_statement const, whose mark stands in the base.
// The null reflection is no such member.
consteval bool is_base_statement(std::meta::info member) {
    if (member == std::meta::info{} || !std::meta::is_variable(member)) return false;
    if (std::meta::type_of(member) != (^^niche_statement const)) return false;
    return std::meta::extract<niche_statement const&>(member).is_in_base();
}

// True when the statement of the type stands in the base (3 of the check of
// the statement).  The class states it in a member of its own, and the
// member is a niche_statement of the base.  A statement that a class takes
// from a base class names no own member, so the check refuses it.  A
// statement is public, because the gate reads it.  Complexity: linear in the
// members of the type.
consteval bool is_stated_in_base(std::meta::info type) {
    std::meta::info const bare = std::meta::dealias(type);
    if (!std::meta::is_class_type(bare)) return false;
    std::meta::info const in_class = ::foundation::reflect::member_named_in(
        bare, std::meta::access_context::unprivileged(), "is_niche_empty_never_built");
    return in_class != std::meta::info{} && std::meta::parent_of(in_class) == bare && is_base_statement(in_class);
}

// True when a class outside can call a constructor of the class: a
// constructor that is not private and not deleted, or a constructor template
// that is not private.  A protected constructor counts, because a class
// outside calls it through a class that derives from the class.  The walks
// of the check of the statement index the lists of a query, as the walks of
// foundation/core/Owner.h do.  Complexity: linear in the members.
consteval bool has_reachable_constructor(std::meta::info type) {
    auto const members = std::meta::members_of(type, std::meta::access_context::unchecked());
    for (std::size_t index = 0; index < members.size(); ++index) {
        std::meta::info const member = members[index];
        if (std::meta::is_private(member)) continue;
        if (std::meta::is_constructor_template(member)) return true;
        if (std::meta::is_function(member) && std::meta::is_constructor(member) && !std::meta::is_deleted(member)) {
            return true;
        }
    }
    return false;
}

// True when the class states the mark of a key of the base: an own public
// member is_niche_voucher, a niche_statement whose mark stands in a header of
// the base, as the statement of a payload does.  A specialization of a
// template of the base in a different file, such as a specialization in a
// PROBE: region, holds no member of its primary template.  Its own mark
// reads its own file, and a class that derives from
// a key holds no own mark.  So a key of a different file states nothing.
// The answer is a variable template, so each unit reads the mark of a key
// one time, and a Ref of each brand takes the answer for RefKey.
template <class Key>
consteval bool states_base_key_mark() {
    if constexpr (requires { Key::is_niche_voucher; }) {
        constexpr std::meta::info mark = ^^Key::is_niche_voucher;
        std::meta::info const own_class = ^^Key;
        return std::meta::parent_of(mark) == own_class && is_base_statement(mark);
    } else {
        return false;
    }
}

template <class Key>
inline constexpr bool is_base_key_v = states_base_key_mark<Key>();

consteval bool is_base_key(std::meta::info type) {
    return std::meta::extract<bool>(std::meta::substitute(^^is_base_key_v, {type}));
}

// True when the type, with no reference and no cv, vouches for the raw
// values beside it: a key, which is a class with no constructor that a class
// outside can call and that states the mark of a key of the base, or a
// payload whose statement passes the check.  So only the doors and the
// friends of an author of the base build a key.  A class with no such mark,
// such as a key that a template argument gives from a different file,
// vouches for nothing, as a statement outside the base states nothing.  So
// does a class with a protected constructor, which a class outside builds
// through a class that derives from it.  An incomplete class, such as the
// target of a Ref, vouches for nothing.
consteval bool is_voucher_type(std::meta::info type) {
    std::meta::info const bare = std::meta::remove_cvref(std::meta::dealias(type));
    if (!std::meta::is_class_type(bare) || !std::meta::is_complete_type(bare)) return false;
    if (!has_reachable_constructor(bare)) return is_base_key(bare);
    return std::meta::extract<bool>(std::meta::substitute(^^states_empty_never_built, {bare}))
        && is_statement_checked(bare);
}

// True when a parameter of the door is a voucher.  Complexity: linear in the
// parameters, and the walks of their types.
consteval bool takes_voucher(std::meta::info door) {
    auto const parameters = std::meta::parameters_of(door);
    for (std::size_t index = 0; index < parameters.size(); ++index) {
        if (is_voucher_type(std::meta::type_of(parameters[index]))) return true;
    }
    return false;
}

// True when the type names the class: the class itself, an array of it, a
// reference or a pointer to it, or a specialization of a class template with
// the class at some depth of its type arguments, such as an Option or a Box
// of the class.  The walk ends, because each step goes into a part of the
// type.  Complexity: linear in the template arguments that the walk reaches.
consteval bool names_class(std::meta::info type, std::meta::info target) {
    std::meta::info const bare = std::meta::remove_all_extents(std::meta::remove_cvref(std::meta::dealias(type)));
    std::meta::info const pointee = std::meta::is_pointer_type(bare) ? std::meta::remove_pointer(bare) : bare;
    std::meta::info const base = std::meta::remove_cv(pointee);
    if (base == target) return true;
    if (!std::meta::has_template_arguments(base)) return false;
    auto const arguments = std::meta::template_arguments_of(base);
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        if (std::meta::is_type(arguments[index]) && names_class(arguments[index], target)) return true;
    }
    return false;
}

// A class that the check of a statement must read, and that is incomplete
// where the payload gate reads the stated type, such as a class that a door
// gives.  The walk cannot read its members, so it fails closed: the instance
// of this class stops the compile, and the diagnostic names the class in its
// template argument.
template <class Checked>
struct IncompleteCheckedClass final {
    static_assert(false,
                  "the check of the statement of a type that states its niche meets an incomplete class, so it "
                  "cannot read the members of the class: define the class before the payload gate reads the type");
    static constexpr bool is_checked = true;
};

template <class Checked>
inline constexpr bool is_incomplete_class_checked = IncompleteCheckedClass<Checked>::is_checked;

// The stop of a walk at the incomplete class: the instance of
// IncompleteCheckedClass ends the compile.  The compile ends before the
// answer is read, so the answer true only types the call.
consteval bool stop_at_incomplete_class(std::meta::info checked) {
    return std::meta::extract<bool>(std::meta::substitute(^^is_incomplete_class_checked, {checked}));
}

// The predicate of holds_class on the walk engine of
// foundation/core/TypeWalk.h: a value of the type holds or reaches a value of
// the class target.  A node that names the class is a hit (names_class).  A
// pointer gives its target, an array its element, and a class or a union each
// base and each member of each access.  A reference member gives its referent.
// A function type and a pointer to member give nothing.  An incomplete class
// stops the build with the message of IncompleteCheckedClass.  A class whose
// state reflection does not show stops the build at the door of the engine,
// because the walk cannot tell what such a class holds.  The walk has no depth:
// it reads each type one time, so a cycle of pointers, such as a node that
// points at the next node, ends, and a class behind each count of steps is
// found by its content.  A root that reaches more types than the bound of the
// engine stops the build.
struct HoldsClass {
    std::meta::info target{};

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        std::meta::info const type = node.type;
        if (names_class(type, target)) return true;
        if (std::meta::is_pointer_type(type)) {
            walk.push_reached(std::meta::remove_pointer(type), node.region);
            return false;
        }
        if (std::meta::is_array_type(type)) {
            walk.push_reached(std::meta::remove_all_extents(type), node.region);
            return false;
        }
        if (!is_class_or_union_(type)) return false;
        if (!node.may_read) return stop_at_incomplete_class(type);
        HeldRun const parts = walk.held_parts(node);
        for (std::size_t index = 0; index < parts.size(); ++index) {
            TypePart const part = parts[index];
            if (part.has(PartFact::was_reference)) {
                walk.push_reached(part.type, node.region);
            } else {
                walk.push_held(part, node.region);
            }
        }
        return false;
    }
};

// True when a value of the type holds or reaches a value of the class
// (HoldsClass): names_class gives it, or the type is a class or a union with a
// base or a field of each access that holds it, or a pointer or a reference to
// such a type, also inside an array.  So a door that gives a plain class with a
// field of the class, or a pointer to one, gives the class.  An incomplete
// class fails closed (IncompleteCheckedClass).  The walk keeps no answer: the
// roots of one stated payload are its own return types and field types, so a
// kept answer would hit at no second call.
consteval bool holds_class(std::meta::info type, Side<side::HeldClass, std::meta::info> const& target) {
    return run_walk_(HoldsClass{target.value()}, type, WalkRegion::first);
}

// True when the member is a class or a union that the scope declares: a
// nested class, of each access.  An alias of a class names a class of a
// different scope, which has no access of the scope.
consteval bool is_nested_class(std::meta::info member, std::meta::info scope) {
    bool const is_record =
        std::meta::is_type(member) && (std::meta::is_class_type(member) || std::meta::is_union_type(member));
    return is_record && !std::meta::is_type_alias(member) && std::meta::parent_of(member) == scope;
}

// True when a parameter of the function is a reference or a pointer to an
// object that is not const and that holds the stated type (holds_class), so
// a member of a nested class can write the type through it.  Complexity:
// linear in the parameters, and the walks of their types.
consteval bool writes_through_parameter(std::meta::info function, Side<side::HeldClass, std::meta::info> const& held) {
    auto const parameters = std::meta::parameters_of(function);
    for (std::size_t index = 0; index < parameters.size(); ++index) {
        std::meta::info const parameter_type = std::meta::type_of(parameters[index]);
        bool const is_pointer = std::meta::is_pointer_type(parameter_type);
        if (!is_pointer && !std::meta::is_reference_type(parameter_type)) continue;
        std::meta::info const target =
            is_pointer ? std::meta::remove_pointer(parameter_type) : std::meta::remove_reference(parameter_type);
        if (!std::meta::is_const_type(target) && holds_class(target, held)) return true;
    }
    return false;
}

// True when a nested class of the stated type, and each class nested in it,
// passes the arms of the own doors and members of the type (1 and 2 of the
// check of the statement).  A nested class has the access of the type, so its
// members build or write the type through a private member, as a door of the
// type does.  A private nested class counts too, because a public member can
// give a value of it, and a caller then names the members through that value.
//   - A function of the nested class that is not private and gives a value
//     that holds the type takes a voucher.  A member function that is not
//     static counts, and so does a conversion function, because the object
//     of a nested class is no value of the type.
//   - A function or a constructor that is not private and takes a writable
//     parameter that holds the type is refused (writes_through_parameter).
//     The copy and the move of the nested class write only the nested class.
//   - A field of each access that holds the type is refused, also a static
//     one, because its initializer or a constructor of the nested class
//     builds the type.  So is a base that holds the type.
//   - A member template is refused, because the walk cannot read its
//     signature before an instance.
//   - An incomplete nested class fails closed (IncompleteCheckedClass).
// One walk reads the two kinds of arms, because each list of members costs a
// query.  The bodies of the members are not read here.  The kind
// niche-access of the rule proof-routes of the quarantine plugin reads them.
// Complexity: linear in the members of the nested classes, and the walks of
// their types.
consteval bool admits_nested_class(std::meta::info nested, Side<side::HeldClass, std::meta::info> const& held) {
    if (!std::meta::is_complete_type(nested)) return !stop_at_incomplete_class(nested);
    std::meta::access_context const each = std::meta::access_context::unchecked();
    auto const bases = std::meta::bases_of(nested, each);
    for (std::size_t index = 0; index < bases.size(); ++index) {
        if (holds_class(std::meta::type_of(bases[index]), held)) return false;
    }
    auto const members = std::meta::members_of(nested, each);
    for (std::size_t index = 0; index < members.size(); ++index) {
        std::meta::info const member = members[index];
        if (std::meta::is_function(member)) {
            if (std::meta::is_private(member) || std::meta::is_deleted(member)) continue;
            bool const is_door = !std::meta::is_constructor(member) && !std::meta::is_special_member_function(member);
            if (is_door && holds_class(std::meta::return_type_of(member), held) && !takes_voucher(member)) return false;
            bool const is_copy_or_move = std::meta::is_copy_constructor(member)
                                      || std::meta::is_move_constructor(member) || std::meta::is_copy_assignment(member)
                                      || std::meta::is_move_assignment(member);
            if (!is_copy_or_move && writes_through_parameter(member, held)) return false;
            continue;
        }
        if (std::meta::is_function_template(member)) {
            if (!std::meta::is_private(member)) return false;
            continue;
        }
        if (std::meta::is_variable_template(member) || std::meta::is_class_template(member)) return false;
        if (is_nested_class(member, nested)) {
            if (!admits_nested_class(member, held)) return false;
            continue;
        }
        bool const is_field = std::meta::is_variable(member) || std::meta::is_nonstatic_data_member(member);
        if (is_field && holds_class(std::meta::type_of(member), held)) return false;
    }
    return true;
}

// True when a parameter of the function is a reference or a pointer to an
// object that is not const, so a static member function can write a T
// through it.  Complexity: linear in the parameters.
consteval bool has_writable_parameter(std::meta::info function) {
    auto const parameters = std::meta::parameters_of(function);
    for (std::size_t index = 0; index < parameters.size(); ++index) {
        std::meta::info const parameter_type = std::meta::type_of(parameters[index]);
        bool const is_indirect =
            std::meta::is_reference_type(parameter_type) || std::meta::is_pointer_type(parameter_type);
        std::meta::info const target = std::meta::is_pointer_type(parameter_type)
                                         ? std::meta::remove_pointer(parameter_type)
                                         : std::meta::remove_reference(parameter_type);
        if (is_indirect && !std::meta::is_const_type(target)) return true;
    }
    return false;
}

// The type of the list of builders of the class, or the null reflection when
// the class lists none (the list of builders).  A list is an own public
// static member niche_built_by of a niche_builders type.  A list of a base
// class, or a member of that name of a different type, lists nothing.
consteval std::meta::info builder_list_of(std::meta::info type) {
    std::meta::info const list =
        ::foundation::reflect::member_named_in(type, std::meta::access_context::unprivileged(), "niche_built_by");
    if (list == std::meta::info{} || !std::meta::is_variable(list)) return std::meta::info{};
    if (std::meta::parent_of(list) != type) return std::meta::info{};
    std::meta::info const list_type = std::meta::remove_cv(std::meta::type_of(list));
    if (!std::meta::has_template_arguments(list_type)) return std::meta::info{};
    if (std::meta::template_of(list_type) != ^^::foundation::core::niche_builders) return std::meta::info{};
    return list_type;
}

// True when the list of builders names the member, a static member of the
// class.  The null reflection is the list of a class that lists none.
// Complexity: linear in the list.
consteval bool lists_builder(std::meta::info list_type, std::meta::info member) {
    if (list_type == std::meta::info{} || !std::meta::is_static_member(member)) return false;
    auto const builders = std::meta::template_arguments_of(list_type);
    for (std::size_t index = 0; index < builders.size(); ++index) {
        if (std::meta::extract<std::meta::info>(builders[index]) == member) return true;
    }
    return false;
}

// True when a non-static data member holds no state that a write changes (2
// of the check of the statement): a const scalar, which no assignment
// writes, or an empty class, such as a byte_seal of foundation/ByteSeal.h.
// So a structural class keeps its public members.
consteval bool holds_no_writable_state(std::meta::info field) {
    std::meta::info const field_type = std::meta::type_of(field);
    if (std::meta::is_const_type(field_type) && std::meta::is_scalar_type(field_type)) return true;
    return std::meta::is_class_type(field_type) && std::meta::is_empty_type(field_type);
}

// The answer of one walk of the check of the statement.
enum class WalkVerdict : unsigned char {
    refused,
    admitted,
};

// The answers of the two walks of the statement of one type.  One walk of
// the member list gives the two, because each list of members costs a query.
// The walks of a Ref of an int, with the walks of the Ref that its widening
// constructor takes, cost about 19 M compile instructions.  A unit keeps them
// one time for each key class (statement_walks_v).
struct StatementWalks final {
    WalkVerdict doors = WalkVerdict::refused;
    WalkVerdict members = WalkVerdict::refused;
};

// The two walks of the statement of the type over one member list:
//   doors (1 of the check of the statement): each door that is not private
//   vouches for what it builds.
//     - Each constructor other than copy and move takes a voucher.
//     - Each static member function that gives a value that holds the type
//       is judged as a constructor, so it takes a voucher.  Such a function
//       is a door over a constructor that need not be public.
//     - A door with no voucher is refused also when it takes no raw value: a
//       door from nothing or from an empty tag carries nothing, so its body
//       picks a constant, and the constant can be the empty value.
//     - A static data member of each access that holds a value of the type
//       is a door with no parameter, because a copy of it is a value that a
//       private constructor built, and a friend or a nested class can copy a
//       private one.  A member variable template and a member class template
//       are refused too, because the walk cannot read them before an
//       instance.
//     - Each nested class of each access passes the same arms, and the arms
//       of the members (admits_nested_class).
//     - A constructor template that is not private is refused, because the
//       walk cannot read its parameters before an instance.  A constructor
//       that a family of the type needs, such as the widening of a Ref, is a
//       constrained constructor that is not a template.
//     - A static builder that the list of builders names is admitted with
//       no voucher, and the walk reads no return type of it, so a builder
//       whose return type a later body deduces stays open.
//     A member function that is not static is no door: its object is a
//     valid value of the type, so it is a voucher, with the trust of a
//     constructor that takes a voucher.
//   members (2 of the check of the statement): no member that is not private
//   writes a value of the type in place.  The type has no base and no
//   mutable field, because a const member function writes a mutable field of
//   each access.  A field that is not private holds no writable state
//   (holds_no_writable_state).  A member function that is not const, and a
//   static member function with a writable parameter, other than a
//   constructor and a special member, are refused.  So is a member function
//   template other than a constructor template and a static builder of the
//   list.
// A deleted function builds and writes nothing.  Complexity: linear in the
// members of the type and of its nested classes, and the parameters of their
// doors, and the walks of their types.
consteval StatementWalks walk_statement(std::meta::info type) {
    Side<side::HeldClass, std::meta::info> const held = side_as<side::HeldClass>(type);
    std::meta::access_context const each = std::meta::access_context::unchecked();
    std::meta::info const builders = builder_list_of(type);
    bool is_door_admitted = true;
    bool is_member_admitted = std::meta::bases_of(type, each).size() == 0;
    auto const members = std::meta::members_of(type, each);
    for (std::size_t index = 0; index < members.size() && (is_door_admitted || is_member_admitted); ++index) {
        std::meta::info const member = members[index];
        if (std::meta::is_nonstatic_data_member(member)) {
            bool const is_unwritable = std::meta::is_private(member) || holds_no_writable_state(member);
            is_member_admitted = is_member_admitted && is_unwritable && !std::meta::is_mutable_member(member);
            continue;
        }
        if (std::meta::is_variable_template(member) || std::meta::is_class_template(member)) {
            is_door_admitted = false;
            continue;
        }
        if (is_nested_class(member, type)) {
            is_door_admitted = is_door_admitted && admits_nested_class(member, held);
            continue;
        }
        if (std::meta::is_variable(member)) {
            is_door_admitted = is_door_admitted && !holds_class(std::meta::type_of(member), held);
            continue;
        }
        if (std::meta::is_private(member)) continue;
        if (std::meta::is_constructor_template(member)) {
            is_door_admitted = false;
            continue;
        }
        if (std::meta::is_function_template(member)) {
            is_member_admitted = is_member_admitted && lists_builder(builders, member);
            continue;
        }
        if (!std::meta::is_function(member) || std::meta::is_deleted(member)) continue;
        if (std::meta::is_constructor(member)) {
            bool const is_judged = !std::meta::is_copy_constructor(member) && !std::meta::is_move_constructor(member);
            is_door_admitted = is_door_admitted && !(is_judged && !takes_voucher(member));
            continue;
        }
        bool const is_special = std::meta::is_special_member_function(member);
        if (std::meta::is_static_member(member)) {
            // A builder of the list needs no voucher, and its return type is
            // not read.  It still writes through no parameter.
            bool const is_listed = lists_builder(builders, member);
            bool const is_door = !is_listed && holds_class(std::meta::return_type_of(member), held);
            is_door_admitted = is_door_admitted && !(is_door && !takes_voucher(member));
            is_member_admitted = is_member_admitted && (is_special || !has_writable_parameter(member));
        } else {
            is_member_admitted = is_member_admitted && (is_special || std::meta::is_const(member));
        }
    }
    return StatementWalks{
        .doors = is_door_admitted ? WalkVerdict::admitted : WalkVerdict::refused,
        .members = is_member_admitted ? WalkVerdict::admitted : WalkVerdict::refused,
    };
}

// The two walks of the statement of a type, from its key class
// (brand_free_type_ of foundation/core/TypeWalk.h).
consteval StatementWalks kept_statement_walks_(std::meta::info type);

// The two walks of the statement of T, one time for each key class.  The walks
// read no brand.  So a Ref of each fresh brand of get() takes the walks of one
// key class, and a unit runs them one time for each target type of a Ref.
template <class T>
inline constexpr StatementWalks statement_walks_v = kept_statement_walks_(^^T);

consteval StatementWalks kept_statement_walks_(std::meta::info type) {
    std::meta::info const key = brand_free_type_(type);
    if (key == type) return walk_statement(type);
    return std::meta::extract<StatementWalks>(std::meta::substitute(^^statement_walks_v, {key}));
}

// The answers of the two walks of the type, from the one instance of
// statement_walks_v of the type.
consteval StatementWalks walks_of(std::meta::info type) {
    return std::meta::extract<StatementWalks>(std::meta::substitute(^^statement_walks_v, {type}));
}

// True when each door of the type that is not private vouches for what it
// builds (1 of the check of the statement, walk_statement).
consteval bool vouches_each_door(std::meta::info type) { return walks_of(type).doors == WalkVerdict::admitted; }

// True when no member of the type that is not private writes a value of the
// type in place (2 of the check of the statement, walk_statement).
consteval bool writes_no_payload(std::meta::info type) { return walks_of(type).members == WalkVerdict::admitted; }

// The constructor check of the statement of T (1 of the check of the
// statement).
template <class T>
concept BuildsNoEmptyValue =
    !std::is_aggregate_v<T> && !std::is_default_constructible_v<T> && !std::is_constructible_v<T, std::nullptr_t>
    && !std::is_constructible_v<T, void*> && !std::is_constructible_v<T, int>
    && !std::is_constructible_v<T, unsigned long long> && vouches_each_door(^^T);

// The member check of the statement of T (2 of the check of the statement).
template <class T>
concept WritesNoEmptyValue = writes_no_payload(^^T);

// The place of the statement of T (3 of the check of the statement).
template <class T>
concept StatedInBase = is_stated_in_base(^^T);

// The three checks of the statement of T, in the order of the check of the
// statement.  The two walks come first, so a refusal names the walk that a
// class of the base fails.
template <class T>
concept CheckedStatement = BuildsNoEmptyValue<T> && WritesNoEmptyValue<T> && StatedInBase<T>;

template <class T>
inline constexpr bool is_statement_checked_v = CheckedStatement<T>;

consteval bool is_statement_checked(std::meta::info type) {
    return std::meta::extract<bool>(std::meta::substitute(^^is_statement_checked_v, {type}));
}

// The second reader of the niche of T: the consume tracker of a Linear of the
// test builds (fixy/Qtt.h).  A tracked wrapper of a payload with a niche keeps
// its consume state in the payload, so it has the size of the payload.  A
// consumed wrapper holds the empty value, which no valid T holds.  mark writes
// the empty value only into the slot of a wrapper whose payload the consume
// took, and no code reads that slot as a T again.  holds gives only the bool.
template <class T>
class ConsumedNiche final {
public:
    static constexpr void mark(T& slot) noexcept
        requires(!UndeclaredNicheOf<T>)
    {
        slot = NicheRead<T>::empty_();
    }

    [[nodiscard]] static constexpr bool holds(T const& slot) noexcept
        requires(!UndeclaredNicheOf<T>)
    {
        return NicheRead<T>::is_empty_(slot);
    }
};

}  // namespace detail

// The type declares no niche, or its niche is well formed.  A type declares
// a niche when niche<T> is a specialization, which the members of the niche
// protocol select.  A well formed niche has the
// trivial copy, move and destructor of the protocol, and its two members
// take the key, have the types of the protocol and do not throw.  Its empty
// value is a constant, and is_empty gives true for it.  A statement that no
// door builds the empty value is a constant of type bool, and it passes the
// three checks of the check of the statement.  A malformed niche
// would give the plain or the owning form with no message, so the payload
// gate refuses it.  This gate is the one gate that reads niche<T>.
template <class T>
concept WellFormedNiche =
    detail::UndeclaredNicheOf<T> || (detail::TrivialCopyShape<T> && requires(T const& value, niche_key<T> const& key) {
        { niche<T>::empty(key) } noexcept -> std::same_as<T>;
        { niche<T>::is_empty(key, value) } noexcept -> std::same_as<bool>;
        typename std::bool_constant<detail::NicheRead<T>::holds_its_empty()>;
    } && detail::NicheRead<T>::holds_its_empty() && detail::NicheRead<T>::is_statement_well_formed() && (!detail::NicheRead<T>::is_empty_never_built() || detail::CheckedStatement<T>));

namespace detail {

// An object type that is not an array, not cv-qualified, not the empty marker
// itself and not the mark of an error.
template <class T>
concept PayloadObject = std::is_object_v<T> && !std::is_array_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T>
                     && !std::same_as<T, NoValue> && !ErrMark<T>;

// The type whose free move the gate of an Option asks for: the payload, or the empty
// marker for an owner that moves with its holder, which needs no free move.  The gate
// then asks the trait alone.  A disjunction of two concepts would name no reason in the
// error, and the trait gives the reason that the author of a deleted move wrote.
template <class T>
using asked_move_t = std::conditional_t<MovesWithHolder<T>, NoValue, T>;

}  // namespace detail

// The payload of each sum: an object whose move and destructor do not throw,
// so a move never leaves a half-moved sum.  A niche that the type declares is
// well formed.
template <class T>
concept ChoicePayload = detail::PayloadObject<T> && std::is_nothrow_move_constructible_v<T>
                     && std::is_nothrow_destructible_v<T> && WellFormedNiche<T>;

// The payload of an Option: a payload of each sum, or an owner that moves only
// together with its holder (foundation/core/WholeMove.h).  Such an owner writes its
// move, and a niche asks for a trivial one, so the owner declares no niche.
template <class T>
concept OptionPayload = detail::PayloadObject<T> && std::is_nothrow_move_constructible_v<detail::asked_move_t<T>>
                     && std::is_nothrow_destructible_v<T> && WellFormedNiche<T>;

// A payload that a member can drop or copy.  A linear payload is not one,
// because its loss or its copy changes what the program can prove.  A
// linear class never copies, also from an lvalue that is not const, so a
// payload that copies is droppable.  A Link or an ArenaRun copies only from
// an lvalue that is not const, and it is droppable too.  The walk of the
// marker runs only for a payload that only moves, and it reads the members
// of the payload.  A payload of a member of its own class, such as the
// Option<ArenaRun> of ArenaRun::window, then needs no walk inside the walk.
template <class T>
concept DroppablePayload =
    std::is_copy_constructible_v<T> || std::is_constructible_v<T, T&> || !::foundation::linear::is_linear_type(^^T);

// A sum with an alternative that is not droppable, so the sum must give it out
// exactly one time.  Option, Result and OneOf then carry the linear marker,
// because the union of their storage cannot move, and the trait reads no
// member of a class that cannot move.  The concept reads DroppablePayload, so
// it walks no payload that copies, such as a payload with a niche.
template <class... Ts>
concept HoldsLinearAlternative = (!DroppablePayload<Ts> || ...);

// A payload whose bytes an Option or a Result can copy.  The union of the
// plain slot declares a destructor, so it has no move, and the slot builds
// its copy and its move from the copy constructor of each payload.  So a
// plain payload has a copy constructor that copies its bytes.  A trivially
// copyable payload with that copy is one.  A payload of the shape
// TrivialCopyShape is one too: its copy, move and end are those of its
// bytes, and its assignment can be user-provided, as the assignment of a
// sealed class is.  A move-only payload takes the owning slot, which moves
// it, also when its bytes are trivially copyable.  A payload that copies is
// droppable, so no plain payload is linear.  The ABI passes the sum of plain
// payloads in registers.
template <class T>
concept PlainPayload =
    std::is_trivially_copy_constructible_v<T> && (std::is_trivially_copyable_v<T> || detail::TrivialCopyShape<T>);

// The two doors of the emptied niche of an owner: the constructor of its
// emptied value from the key, and the test of its state with the key.
template <class T>
concept GivesEmptiedDoors =
    std::is_nothrow_constructible_v<T, emptied_key<T> const&> && requires(T const& owner, emptied_key<T> const& key) {
        { owner.is_emptied(key) } noexcept -> std::same_as<bool>;
    };

// A payload of the emptied form (the emptied niche of foundation/core/Owner.h):
// a bare owner whose state states is_emptied, which gives the two doors of the
// niche, and which a holder can drop.  Each event of the Option is the event
// of the owner.  The move of a bare owner runs no code of a caller.  Its end
// and its assignment run such code, such as the end of the object of a Box,
// only after the core writes the emptied state or the new state.  So such code
// reads the Option as empty or as its new value, and no code of a caller runs
// while the Option is in the middle of an event.
template <class T>
concept EmptiedNichePayload = BareOwner<T> && StatesEmptiedOwner<T> && GivesEmptiedDoors<T> && DroppablePayload<T>;

// The value of a Result of an operation that gives no value.
struct Unit final {
    [[nodiscard]] friend constexpr bool operator==(Unit, Unit) noexcept = default;
};

// The value of the result Given of a body: Unit for a body that gives void,
// and Given with no const and no volatile for each other body.  A door that
// gives the value of its body in an Option, a Result or a Record names this
// type, so a body that gives void has a value there too.
template <class Given>
using body_value_t = std::conditional_t<std::is_void_v<Given>, Unit, std::remove_cv_t<Given>>;

// An error: a scoped enum, a class of at most 16 bytes of the shape
// TrivialCopyShape, or a linear class.  A plain integer is refused, because
// its meaning is not in its type.  A copyable class that owns memory is
// refused, because an error never allocates.  A class with a reference
// member is refused, because the reference cannot be assigned and can
// outlive its object.  A sealed class, such as a Ref, has a user-provided
// assignment, and the Result then keeps its plain form with an assignment
// that copies the bytes.  A linear error gives a resource back to the
// caller of a failed operation.  It moves and ends with no throw, and only a
// consumer of the Result gives it out.  An Err marks a return, so it is not
// an error value itself.
template <class E>
concept ErrorValue = !std::is_const_v<E> && !std::is_volatile_v<E> && !detail::ErrMark<E>
                  && (std::is_scoped_enum_v<E> || (std::is_class_v<E> && detail::TrivialCopyShape<E> && sizeof(E) <= 16)
                      || (::foundation::linear::is_linear_type(^^E)
                          && std::is_nothrow_move_constructible_v<E> && std::is_nothrow_destructible_v<E>));

// An error F that a Result with the error E takes from an Err<F>: a
// different error type, with an implicit conversion to E that does not
// throw.  An explicit conversion is refused, because the return of an Err
// shows no conversion.
template <class F, class E>
concept ErrorConvertsTo = ErrorValue<F> && ErrorValue<E> && !std::same_as<F, E> && std::is_nothrow_convertible_v<F, E>;

// The alternatives of a OneOf (foundation/core/OneOf.h): 2 to 255 payloads,
// with no type two times, so a value selects one alternative.  The value of
// the tag of a OneOf is the index of the active alternative, so it fits in
// one byte.  OccursOnce is a concept, so no unit can change what the gate
// admits.
template <class... Ts>
concept OneOfAlternatives = sizeof...(Ts) >= 2 && sizeof...(Ts) <= 255 && (ChoicePayload<Ts> && ...)
                         && (::foundation::reflect::OccursOnce<Ts, Ts...> && ...);

template <OptionPayload T>
class Option;

template <ChoicePayload T, ErrorValue E>
class Result;

// The door of the sums of this header to the key of the frame doors (the
// doors of the owners above foundation/core/Frame.h).  Its one member is
// private, and Option and Result are its friends.  The invariant: the frame
// door of a sum lends the payload of its active alternative in place, with
// the scope brand of the call of the door, and the sum counts the lend.  A
// home owner row of utils/rule-table.txt keeps this definition in this
// header.
class ChoiceFrameKeyDoor final : ::foundation::NoObject<ChoiceFrameKeyDoor> {
    template <OptionPayload T>
    friend class Option;
    template <ChoicePayload T, ErrorValue E>
    friend class Result;

    // The key of the frame doors, for the payload of a sum.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }
};

namespace detail {

// An Option of a payload.  The concept reads only the reflection of T and
// the template Option, so a unit cannot change its answer.  It forms no
// Option of a deduced payload, so it checks no gate of the payload and
// reads no open template such as niche.  A partial specialization over
// Option<T> would form Option<T> and read the payload gate, which reads
// niche, and the rule home refuses that.  The combinators of Option and
// Result read the two tests, so the tests come before the two classes.
template <class T>
concept IsOption = ::foundation::reflect::IsInstanceOf<T, ^^Option>;

// The payload of an Option, from the reflection of its one template
// argument.  An Atomic cell of an Option takes the word of this payload.
template <IsOption T>
using option_payload_t = [:std::meta::template_arguments_of(std::meta::dealias(std::meta::remove_cvref(^^T)))[0]:];

// A Result of a value and an error.
template <class T>
concept IsResult = ::foundation::reflect::IsInstanceOf<T, ^^Result>;

// The value type of a Result, from the reflection of its first template
// argument.  or_else gives a Result of the same value type.
template <IsResult T>
using result_value_t = [:std::meta::template_arguments_of(std::meta::dealias(std::meta::remove_cvref(^^T)))[0]:];

// The error type of a Result, from the reflection of its second template
// argument.  try_map_list of foundation/core/List.h gives a Result of it.
template <IsResult T>
using result_error_t = [:std::meta::template_arguments_of(std::meta::dealias(std::meta::remove_cvref(^^T)))[1]:];

template <bool IsPlain, class... Ts>
class SumSlotOf;

// The function type of the address of a call: the function of a pointer to a
// member function, and the function of a pointer to a static call operator.
template <class Address>
struct CallFunction final {
    using type = std::remove_pointer_t<Address>;
};

template <class Function, class Owner>
struct CallFunction<Function Owner::*> final {
    using type = Function;
};

// The type of the one parameter of a function type, or the null reflection.
// An explicit object parameter counts, so a call operator with one gives two.
[[nodiscard]] consteval std::meta::info one_parameter_of_(std::meta::info function_type) {
    auto const parameter_types = std::meta::parameters_of(std::meta::dealias(function_type));
    return parameter_types.size() == 1 ? parameter_types[0] : std::meta::info{};
}

// The one call operator of a class, or the null reflection when the class has
// no call operator or more than one.  A call operator template counts.
// Complexity: linear in the members of the class.
template <class Bare>
[[nodiscard]] consteval std::meta::info one_call_operator_of_() {
    std::meta::info call{};
    std::size_t call_count = 0;
    for (std::meta::info const member : std::meta::members_of(^^Bare, std::meta::access_context::current())) {
        bool const is_operator =
            std::meta::is_operator_function(member) || std::meta::is_operator_function_template(member);
        if (!is_operator || std::meta::operator_of(member) != std::meta::operators::op_parentheses) continue;
        call = member;
        ++call_count;
    }
    return call_count == 1 ? call : std::meta::info{};
}

// True when the arm is a class whose one call operator is a template.  The
// address of a call operator that is no template and has no overload exists,
// so such an arm takes no walk of the members.
template <class Arm>
[[nodiscard]] consteval bool calls_through_template_() {
    using Bare = std::remove_cvref_t<Arm>;
    if constexpr (!std::is_class_v<Bare> || requires { &Bare::operator(); }) {
        return false;
    } else {
        std::meta::info const call = detail::one_call_operator_of_<Bare>();
        return call != std::meta::info{} && std::meta::is_function_template(call);
    }
}

// The type of the parameter of the call of an arm with one rvalue of the
// payload, or the null reflection.  A function, and a pointer or a reference
// to one, gives its one parameter.  A class gives the one parameter of its one
// call operator.  The address of a call operator that is no template and has
// no overload gives its type with no walk of the members.  A call operator
// that is a template takes the payload as its one template argument, as a
// deduction from an rvalue of the payload gives it.  Each other shape gives
// the null reflection: no call operator or more than one, a call of more than
// one parameter, an explicit object parameter, and a template that the
// payload does not fit.  The function is a template, so only a unit that
// matches a sum reads an arm.  Complexity: constant for a function and for a
// call operator that is no template, else linear in the members of the arm.
template <class Arm, class Payload>
[[nodiscard]] consteval std::meta::info arm_parameter_of_() {
    using Bare = std::remove_cvref_t<Arm>;
    if constexpr (std::is_function_v<std::remove_pointer_t<Bare>>) {
        return detail::one_parameter_of_(^^std::remove_pointer_t<Bare>);
    } else if constexpr (requires { &Bare::operator(); }) {
        return detail::one_parameter_of_(^^typename CallFunction<decltype(&Bare::operator())>::type);
    } else if constexpr (!std::is_class_v<Bare>) {
        return std::meta::info{};
    } else {
        std::meta::info call = detail::one_call_operator_of_<Bare>();
        if (call == std::meta::info{}) return std::meta::info{};
        if (std::meta::is_function_template(call)) {
            if (!std::meta::can_substitute(call, {^^Payload})) return std::meta::info{};
            call = std::meta::substitute(call, {^^Payload});
        }
        auto const parameters = std::meta::parameters_of(call);
        if (parameters.size() != 1 || std::meta::is_explicit_object_parameter(parameters[0])) return std::meta::info{};
        return std::meta::type_of(parameters[0]);
    }
}

// True when the arm takes the payload by value: the parameter of its call is
// the payload type, with no reference.  An arm whose call reflection cannot
// read fails closed.
template <class Arm, class Payload>
[[nodiscard]] consteval bool takes_payload_by_value_() {
    std::meta::info const parameter = detail::arm_parameter_of_<Arm, Payload>();
    return parameter != std::meta::info{} && !std::meta::is_reference_type(parameter)
        && std::meta::dealias(std::meta::remove_cv(parameter)) == std::meta::dealias(^^Payload);
}

// True when the parameter reads the payload with no conversion: it is the
// payload type, or an lvalue reference to the const payload type.  The null
// reflection gives false.
template <class Payload>
[[nodiscard]] consteval bool reads_payload_exactly_(std::meta::info parameter) {
    if (parameter == std::meta::info{}) return false;
    std::meta::info const payload = std::meta::dealias(^^Payload);
    if (!std::meta::is_reference_type(parameter)) return std::meta::dealias(std::meta::remove_cv(parameter)) == payload;
    if (!std::meta::is_lvalue_reference_type(parameter)) return false;
    std::meta::info const referred = std::meta::dealias(std::meta::remove_reference(parameter));
    return std::meta::is_const_type(referred) && !std::meta::is_volatile_type(referred)
        && std::meta::dealias(std::meta::remove_cv(referred)) == payload;
}

// True when the arm of a borrow match reads the payload with no conversion:
// the parameter of its call is the payload type or a const reference to it.
// An arm whose call reflection cannot read fails closed.
//
// A call operator that is a template passes with no read of its parameter.
// The match gives it a const lvalue of the payload, and a deduction from that
// lvalue gives the payload type, a const reference to it, or a reference to a
// base of it, and never a class that converts.  Reflection reads no parameter
// of a template, and a substitution instantiates the body of the arm.  A
// substitution with the payload would give an arm of the form auto&& an
// rvalue, which the match never gives it, and its body can refuse an rvalue.
// So the gate does not see a template whose payload parameter names no
// template parameter, such as a call with an explicit object parameter.
template <class Arm, class Payload>
[[nodiscard]] consteval bool takes_payload_by_borrow_() {
    if constexpr (detail::calls_through_template_<Arm>()) {
        return true;
    } else {
        return detail::reads_payload_exactly_<Payload>(detail::arm_parameter_of_<Arm, Payload>());
    }
}

// The predicate "a value of the type holds a borrow" on the walk engine of
// foundation/core/TypeWalk.h.  Four gates of the base ask it, each with a
// rule of its own for what a borrow is.  The region of a node is the rule, and
// each part stays in the region of its parent.
//
//   in_result      a value that leaves a call (HoldsNoBorrow)
//   in_bytes       a value whose bytes name no object outside them
//                  (holds_address_)
//   in_arena       an object that an arena keeps (ArenaKeeps of
//                  foundation/core/BumpArena.h)
//   in_outer_call  a value that leaves a call and can hold a loan of an outer
//                  call (BorrowsOnlyFromCalls)
//
// in_outer_call is the rule of in_result with two differences.  A class that
// states a refers mark passes when the brand of its owner (owner_brand of
// foundation/core/TypeParts.h) is the brand of a call (is_call_brand_ of that
// header) or the brand of static storage.  The process encloses each call, so it
// counts as the outermost one.  An own pointer of a class of the base that states
// refers_static{} of foundation/Transfer.h, such as a StaticText, names static
// storage, so it passes too, here and in in_arena.
//
// What each other rule does with a node.  "Its parts" is each base and each
// member.
//
//   Node                              in_result           in_bytes      in_arena
//   Reference member                  hit                 hit           hit
//   Pointer to an object              hit                 hit           hit
//   Pointer to a function             hit                 hit           clear
//   Pointer to member                 hit                 hit           clear
//   Array                             its element         its element   its element
//   Class that states a refers mark   hit                 hit           hit, unless keeper keeps it
//   Class of the base with the brand  its parts           its parts     hit, unless keeper keeps it
//   of a call as its own argument
//   Class with an argument that       its parts           its parts     as each other class, when each
//   names a call at a depth                                             such call outlives keeper, else hit
//   Option, Result and sum slot       its payloads        its payloads  as each other class
//   Owner of the base                 its type arguments  its parts     its type arguments
//   Class with raw storage            its parts           its parts     its type arguments, its parts
//   Stated address of the base        its parts           its parts     clear
//   Plain class                       its parts           its parts     clear, with no read
//   Each other class, and a closure   its parts           its parts     its parts
//   Incomplete class                  build stop          build stop    hit
//   Class with state that reflection  build stop          build stop    build stop
//   does not show
//
// A refers mark is refers{}, refers_unique{} or refers_deep{} of
// foundation/Transfer.h.  A class that states one refers to an object also when
// no member of it is a pointer, such as the borrow of a descriptor of
// fixy/os/Handle.h, which holds the number by value.  The quarantine plugin and
// the transfer walk read the same marks as a borrow.  An Option, a Result and a
// sum slot hold only their payloads and a tag, so the first two rules read
// their arguments and not their slots.  A OneOf holds one sum slot, whose first
// argument is the form of the slot.  OneOf.h defines OneOf, so this header
// names no OneOf.  An owner of the base (is_storage_owner of
// foundation/core/TypeParts.h, the fact that the store check reads too) keeps
// the address of its own storage, which is no borrow, so in_result reads its
// type arguments and no member, and in_bytes reads its members and finds that
// address.  The walk trusts an owner mark only on a class of the base, so it
// reads the members of a marked class outside the base.  A type argument that
// is an incomplete class is a tag, which holds no value, so no rule lists it.
// A closure is a class whose captures are its members.  Raw storage is an array
// of bytes or a union in a member (holds_bytes of foundation/core/TypeParts.h).
// Raw words at a depth (holds_raw_words of that header) can hold a value of a
// type argument with no member that names it.  A class with raw words that
// states no ownership and does not name such an argument stops the build when
// the walk reads its parts, so no gate passes it.  An owner with raw words in
// its own members gives its type arguments in in_bytes too.
// A stated address is is_stated_address_ of that header.  The fact is_plain of
// that header counts a pointer to a function and a pointer to member as plain,
// so only in_arena reads it.
//
// keeper is the brand of the arena in in_arena, or a null reflection.  A borrow
// of the base passes there when the brand of its owner (owner_brand of
// foundation/core/TypeParts.h) outlives keeper (the order of
// foundation/core/Life.h): the brand of the same call or the same epoch, the brand of
// a call that encloses the call of the arena, and the brand of static storage.  A slot of a frame
// (is_frame_slot of foundation/core/TypeParts.h) of the brand keeper passes too,
// whatever the brand is, and the walk reads no part of a slot.  With no keeper no
// borrow and no slot passes, so a clear answer holds for each arena.  A brand of
// with_bump_arena is new at each call, so the kept answer is the answer with no
// keeper, and only a type that is not clear there walks with its keeper
// (holds_loose_borrow_ below).
//
// cut is the element type of an owner, or a null reflection.  The walk reads
// each node of that type as clear, so it judges the owner outside its
// elements (OwnsLentRun of foundation/core/Array.h).  Only a walk with no
// kept answer takes a cut, so each kept answer is the answer with no cut.
//
// A class that the walk cannot read stops the build at the door of the engine.
// in_arena gives a hit for an incomplete class with no read, and only the root
// can be one there.  The walk reads each pair of a type and a region one time,
// so an owner that holds itself through an argument, as a tree node does
// through a Box, ends the walk.
struct HoldsBorrow {
    static constexpr WalkRegion in_result = WalkRegion::first;
    static constexpr WalkRegion in_bytes = WalkRegion::second;
    static constexpr WalkRegion in_arena = WalkRegion::third;
    static constexpr WalkRegion in_outer_call = WalkRegion::fourth;

    std::meta::info keeper{};
    std::meta::info cut{};

    // A plain class holds no borrow that an arena refuses.  A closure has no
    // kept parts, so it takes the read of its captures.
    [[nodiscard]] static consteval bool is_free(WalkNode const& node) {
        return node.region == in_arena && is_class_or_union_(node.type) && node.may_read
            && !is_closure_class_(node.type) && is_plain_class_(node.type);
    }

    // True for an Option, a Result and a sum slot.
    [[nodiscard]] static consteval bool is_sum_(std::meta::info type) {
        if (!std::meta::has_template_arguments(type)) return false;
        std::meta::info const family = std::meta::template_of(type);
        return family == ^^SumSlotOf || family == ^^Option || family == ^^Result;
    }

    // Lists the element of an array.  The element of an array that a class
    // holds by value is complete.
    static consteval void list_element_(TypeWalk& walk, WalkNode const& node) {
        std::meta::info const element = ::foundation::reflect::bare_type(std::meta::remove_all_extents(node.type));
        if (node.may_read) {
            walk.push(WalkNode{element, std::meta::info{}, node.region, true});
        } else {
            walk.push_reached(element, node.region);
        }
    }

    // Lists each payload of a sum.  True when a payload is a reference.  The
    // form of a sum slot is a value argument, which holds no payload.
    [[nodiscard]] static consteval bool lists_payloads_(TypeWalk& walk, WalkNode const& node) {
        namespace refl = ::foundation::reflect;
        for (refl::TypeNode const& payload : refl::argument_components_of(refl::TypeNode{node.type, false})) {
            if (payload.is_value_argument) continue;
            if (payload.was_reference) return true;
            walk.push_reached(payload.type, node.region);
        }
        return false;
    }

    // Lists each type argument of an owner.  True when one is a reference.
    [[nodiscard]] static consteval bool lists_owned_(TypeWalk& walk, TypeParts const& parts, WalkRegion region) {
        PartRun const run = parts.run();
        for (std::size_t index = 0; index < parts.argument_count; ++index) {
            TypePart const argument = run[index];
            if (argument.has(PartFact::was_reference)) return true;
            WalkNode const reached = reached_node_(argument.type, region);
            bool const is_tag = is_class_or_union_(reached.type) && !reached.may_read;
            if (!is_tag) walk.push(reached);
        }
        return false;
    }

    // Lists each base and each member of a class.  True when a member is a
    // reference.
    [[nodiscard]] static consteval bool lists_held_(TypeWalk& walk, WalkNode const& node) {
        HeldRun const held = walk.held_parts(node);
        for (std::size_t index = 0; index < held.size(); ++index) {
            TypePart const part = held[index];
            if (part.has(PartFact::was_reference)) return true;
            walk.push_held(part, node.region);
        }
        return false;
    }

    // Lists each member of a class that states refers_static{} of
    // foundation/Transfer.h, such as a StaticText, without its own pointers.  Each of
    // those pointers names static storage, which the check of the statement proves.
    // True when a member is a reference.
    [[nodiscard]] static consteval bool lists_held_beside_static_(TypeWalk& walk, WalkNode const& node) {
        HeldRun const held = walk.held_parts(node);
        for (std::size_t index = 0; index < held.size(); ++index) {
            TypePart const part = held[index];
            if (part.has(PartFact::was_reference)) return true;
            if (!std::meta::is_pointer_type(part.type)) walk.push_held(part, node.region);
        }
        return false;
    }

    // True for a borrow whose owner has the brand of a call or of static storage.  The
    // process encloses each call, so its loan stays good after each of them.
    [[nodiscard]] static consteval bool is_loan_of_an_open_life_(TypeParts const& parts) {
        if (parts.owner_brand == std::meta::info{}) return false;
        return is_call_brand_(std::meta::dealias(parts.owner_brand)) || is_process_brand_(parts.owner_brand);
    }

    // True for a borrow that an arena of keeper keeps.  Only a store of a frame
    // fills a slot of a frame, with a holder and a target in one arena
    // (foundation/core/ArenaFrame.h).  So a slot of the brand keeper passes.
    [[nodiscard]] consteval bool keeps_borrow_(TypeParts const& parts) const {
        if (keeper == std::meta::info{} || parts.owner_brand == std::meta::info{}) return false;
        if (parts.is_frame_slot && parts.owner_brand == keeper) return true;
        return life_outlives_(parts.owner_brand, keeper);
    }

    // True when each call that the type names in its arguments, at each depth, outlives
    // keeper.  Such a call is open while the arena lives, so a fact that the type proves
    // about it stays true for an object of the arena.  Complexity: linear in the type
    // arguments that name a call.
    [[nodiscard]] consteval bool names_only_longer_calls_(std::meta::info type) const {
        if (keeper == std::meta::info{}) return false;
        for (std::meta::info const argument : ::foundation::reflect::read_template_arguments(type)) {
            if (!std::meta::is_type(argument)) continue;
            std::meta::info const bare = ::foundation::reflect::bare_type(std::meta::dealias(argument));
            if (!is_scope_brand_(bare)) continue;
            bool const is_open = is_call_brand_(bare) ? life_outlives_(bare, keeper) : names_only_longer_calls_(bare);
            if (!is_open) return false;
        }
        return true;
    }

    // The rule of in_arena.
    [[nodiscard]] consteval bool visits_kept_(TypeWalk& walk, WalkNode const& node) const {
        std::meta::info const type = node.type;
        if (std::meta::is_pointer_type(type)) return !std::meta::is_function_type(std::meta::remove_pointer(type));
        if (std::meta::is_array_type(type)) {
            list_element_(walk, node);
            return false;
        }
        if (!is_class_or_union_(type)) return false;
        if (!node.may_read) return true;
        if (is_closure_class_(type)) return lists_held_(walk, node);
        if (is_plain_class_(type)) return false;
        TypeParts const parts = walk.open(node);
        if (parts.is_borrow || parts.is_frame_slot || is_loan_of_frame_(type, parts)) return !keeps_borrow_(parts);
        if (is_stated_address_(parts)) return false;
        // A class that names a call only in an argument, such as an Option of a loan, passes
        // when the call outlives the arena and each part passes.  The parts of such a class
        // hide its members, so the walk reads its held parts.
        if (parts.is_frame_borrow && !names_only_longer_calls_(type)) return true;
        TypeParts const shown =
            parts.is_frame_borrow ? std::meta::extract<TypeParts const&>(kept_held_parts_of(type)) : parts;
        if (shown.holds_bytes || shown.is_storage_owner) {
            PartRun const run = parts.run();
            for (std::size_t index = 0; index < parts.argument_count; ++index) {
                TypePart const argument = run[index];
                WalkNode const reached = reached_node_(argument.type, in_arena);
                if (is_class_or_union_(reached.type) && !reached.may_read) continue;
                if (argument.has(PartFact::was_reference)) return true;
                walk.push(reached);
            }
        }
        if (shown.is_storage_owner) return false;
        PartRun const held = shown.run();
        for (std::size_t index = shown.member_start; index < shown.size; ++index) {
            TypePart const part = held[index];
            if (part.has(PartFact::was_reference)) return true;
            // An own pointer of a class that states refers_static{} names static storage.
            if (parts.refers_static && std::meta::is_pointer_type(part.type)) continue;
            if (!part.has(PartFact::is_plain)) walk.push_held(part, in_arena);
        }
        return false;
    }

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        std::meta::info const type = node.type;
        if (cut != std::meta::info{} && type == cut) return false;
        if (node.region == in_arena) return visits_kept_(walk, node);
        if (std::meta::is_pointer_type(type) || std::meta::is_member_pointer_type(type)) return true;
        if (std::meta::is_array_type(type)) {
            list_element_(walk, node);
            return false;
        }
        if (!is_class_or_union_(type)) return false;
        if (is_sum_(type)) return lists_payloads_(walk, node);
        if (is_closure_class_(type)) return lists_held_(walk, node);
        TypeParts const parts = walk.open(node);
        if (parts.is_borrow) return node.region != in_outer_call || !is_loan_of_an_open_life_(parts);
        if (parts.refers_static && node.region == in_outer_call) return lists_held_beside_static_(walk, node);
        if (node.region != in_bytes && parts.is_storage_owner) return lists_owned_(walk, parts, node.region);
        // An owner that holds its value in its own raw words, such as a Lazy,
        // has no member of the type of the value, so in_bytes reads its type
        // arguments too.
        bool const holds_value_in_words =
            node.region == in_bytes && parts.is_storage_owner && holds_raw_words_in_place_(type);
        if (holds_value_in_words && lists_owned_(walk, parts, in_bytes)) return true;
        return lists_held_(walk, node);
    }
};

// True when a value of the type holds a borrow (HoldsBorrow in in_result),
// from the kept answers of the walk engine.  A reference is a borrow, and the
// walk reads the bare type.  It is a function that is no template, so no unit
// can specialize what a gate admits.  Complexity: one read of a kept answer,
// and one walk of each type in a unit.
[[nodiscard]] consteval bool holds_borrow_(std::meta::info type) {
    return std::meta::is_reference_type(type) || !is_clear_named_root_<HoldsBorrow>(type, HoldsBorrow::in_result);
}

// True when a value of the type names an object outside its own bytes: each
// borrow, and the address of the storage of an owner, such as the object of a
// Box (HoldsBorrow in in_bytes).  The read of the inputs of
// fixy/concurrent/Spawn.h asks it, because a compare of the bytes of an element
// sees no object outside them.
[[nodiscard]] consteval bool holds_address_(std::meta::info type) {
    return std::meta::is_reference_type(type) || !is_clear_named_root_<HoldsBorrow>(type, HoldsBorrow::in_bytes);
}

// True when an object of the type holds a borrow that no brand proves to outlive the
// life of brand: the predicate HoldsBorrow in its region in_arena.  ArenaKeeps of
// foundation/core/BumpArena.h asks it with the brand of an arena, and BorrowsOutlive
// below with each life.  A borrow of the base passes when the brand of its owner
// outlives that life (foundation/core/Life.h), and a slot of a frame when it names the
// brand.  That owner is owner_brand of foundation/core/TypeParts.h: the second type
// argument of a borrow of the base that states names_owner_second, such as a Ref, a
// Link and an ArenaRun.  The store check of an epoch body reads the owner of a borrow
// there too (StoresNoEpochBorrowOutside of foundation/core/CaptureStore.h).  A void* is
// a borrow with no type, unless a class of the base states it as an address that no
// reader follows (is_stated_address_ of foundation/core/TypeParts.h), which that store
// check reads too.  A reference is a leaf here, as an arithmetic type is.
//
// The kept answer of the form with no brand serves each life: a type that is clear
// there holds no borrow at all.  Only a type that is not clear walks one time with the
// brand, and the concept that asks keeps that answer for the pair.  It is a function
// that is no template, so no unit can specialize what it admits.  Complexity: one read
// of a kept answer, one walk of each type in a unit, and one more walk for each pair of
// a type that holds a borrow and a brand.
[[nodiscard]] consteval bool holds_loose_borrow_(std::meta::info type, std::meta::info brand) {
    std::meta::info const held = std::meta::remove_all_extents(std::meta::dealias(type));
    if (is_leaf_(held)) return false;
    if (is_clear_named_root_<HoldsBorrow>(held, HoldsBorrow::in_arena)) return false;
    return run_walk_(HoldsBorrow{brand}, held, HoldsBorrow::in_arena);
}

// The type of an object as a part: the bare type of an element, with no alias,
// no const and no extent.
[[nodiscard]] consteval std::meta::info part_type_(std::meta::info type) {
    namespace refl = ::foundation::reflect;
    return std::meta::dealias(std::meta::remove_cv(std::meta::remove_all_extents(refl::bare_type(type))));
}

// The predicate "a value of the root holds an object of the type part": the
// root, each base, member and element at each depth, each payload of a sum,
// each type argument of an owner or of a cell, and the object behind a pointer
// member of a class that is no borrow and no closure.  A class that states no
// ownership and holds a pointer can own the object behind it, as a container
// of std does, so the walk counts that object as a part, and it fails closed
// there.  A borrow names an object that it does not own, and no capture of a
// closure owns its target.  The walk reads the members of a class by the one
// step of foundation/reflect/TypeComponents.h, so a member of a leaf type is
// a part too.  part is a part type (part_type_).  The engine lists no leaf
// node, so the walk tests each type before it lists it, and the caller tests
// the root.
struct HoldsPart {
    std::meta::info part{};

    // Lists the type of a part in the walk.  True when it is the part.
    [[nodiscard]] consteval bool lists_(TypeWalk& walk, std::meta::info type) const {
        if (part_type_(type) == part) return true;
        walk.push_reached(type, WalkRegion::first);
        return false;
    }

    // Lists each type argument of the class that is no reference: the
    // payloads of a sum, or the objects of an owner or of a cell.  The type of
    // a value argument is no object of the class.
    [[nodiscard]] consteval bool lists_arguments_(TypeWalk& walk, std::meta::info type) const {
        namespace refl = ::foundation::reflect;
        for (refl::TypeNode const& argument : refl::argument_components_of(refl::TypeNode{type, false})) {
            if (argument.is_value_argument || argument.was_reference) continue;
            if (lists_(walk, argument.type)) return true;
        }
        return false;
    }

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        namespace refl = ::foundation::reflect;
        std::meta::info const type = node.type;
        if (part_type_(type) == part) return true;
        if (std::meta::is_array_type(type)) return lists_(walk, std::meta::remove_all_extents(type));
        if (!is_class_or_union_(type) || !node.may_read) return false;
        if (HoldsBorrow::is_sum_(type)) return lists_arguments_(walk, type);
        bool may_own_target = false;
        if (!is_closure_class_(type)) {
            TypeParts const parts = walk.open(node);
            may_own_target = !parts.is_borrow && !parts.is_frame_borrow && !parts.refers_static;
            if ((parts.is_storage_owner || parts.states_cell) && lists_arguments_(walk, type)) return true;
        }
        for (refl::TypeNode const& held : walk.direct_parts(node)) {
            if (held.was_reference) continue;
            if (lists_(walk, held.type)) return true;
            if (!may_own_target || !std::meta::is_pointer_type(held.type)) continue;
            std::meta::info const target = std::meta::remove_pointer(held.type);
            if (!std::meta::is_function_type(target) && lists_(walk, target)) return true;
        }
        return false;
    }
};

// The types whose objects end in a door, such as the payload of an rvalue
// match and its arms (BorrowsNoPart).  The class only names them.
template <class... Ends>
struct EndList;

// The root of the walk of a result: the result itself, or a pointer to the
// referent of a reference, which names the same object.
template <class Given>
using borrow_root_t = std::conditional_t<std::is_reference_v<Given>, std::remove_reference_t<Given>*, Given>;

// The predicate "a value of the root holds a borrow that can name a part of an
// end": an object that a door ends, such as the payload of an rvalue match or
// an arm of it.  ends is an EndList of the end types.  The walk reads the
// bytes of the root as in_result of HoldsBorrow reads them, and it tests the
// object that each borrow names: a sum by its payloads, an owner of the base by
// its type arguments, a closure by its captures, and a borrow by its members and
// by its stated target.  A borrow whose target the walk does not find is a hit.
//
// The object that a borrow names is a hit when its type can name a part of an
// end (names_part_).  The walk does not read on from that object.  A part of an
// end at a second step would sit behind a borrow that an object outside the end
// holds, and only the door or its arm can store such a borrow, and with each
// result.  So a walk of a second step would close no route that the store does
// not leave open, and it would read the whole graph behind a Ref.
struct ReachesPart {
    static constexpr WalkRegion owned = WalkRegion::first;

    std::meta::info ends{};

    // True when an object of the type can be a part of an end: void or a
    // byte, which can name each object, an incomplete class, which the walk
    // cannot read, or a part of an end at a depth (HoldsPart).  A pointer of a
    // type names an object of the type, or a base of an object of a class that
    // derives from it, which is a part of that object too.  A function is no
    // object.  Complexity: one walk of each end.
    [[nodiscard]] consteval bool names_part_(std::meta::info target) const {
        namespace refl = ::foundation::reflect;
        std::meta::info const type = part_type_(target);
        if (std::meta::is_function_type(type)) return false;
        if (std::meta::is_void_type(type) || is_byte_type_(type)) return true;
        if (is_class_or_union_(type) && !std::meta::is_complete_type(type)) return true;
        for (refl::TypeNode const& end : refl::argument_components_of(refl::TypeNode{ends, false})) {
            if (part_type_(end.type) == type || run_walk_(HoldsPart{type}, end.type, WalkRegion::first)) return true;
        }
        return false;
    }

    // Lists each held part of the class of the node, and tests the referent of
    // each reference member.  An own pointer of a class that states
    // refers_static{} names static storage, and no door ends an object there.
    [[nodiscard]] consteval bool names_held_part_(TypeWalk& walk, WalkNode const& node, bool refers_static) const {
        HeldRun const held = walk.held_parts(node);
        for (std::size_t index = 0; index < held.size(); ++index) {
            TypePart const part = held[index];
            if (part.has(PartFact::was_reference)) {
                if (names_part_(part.type)) return true;
            } else if (!refers_static || !std::meta::is_pointer_type(part.type)) {
                walk.push_held(part, node.region);
            }
        }
        return false;
    }

    // Lists each type argument of an owner, and tests the referent of each
    // reference argument.  An incomplete class is a tag, which holds no value.
    [[nodiscard]] consteval bool names_owned_part_(TypeWalk& walk, TypeParts const& parts) const {
        PartRun const run = parts.run();
        for (std::size_t index = 0; index < parts.argument_count; ++index) {
            TypePart const argument = run[index];
            if (argument.has(PartFact::was_reference)) {
                if (names_part_(argument.type)) return true;
                continue;
            }
            WalkNode const reached = reached_node_(argument.type, owned);
            if (!is_class_or_union_(reached.type) || reached.may_read) walk.push(reached);
        }
        return false;
    }

    // Lists each payload of a sum, and tests the referent of each reference
    // payload.
    [[nodiscard]] consteval bool names_payload_part_(TypeWalk& walk, WalkNode const& node) const {
        namespace refl = ::foundation::reflect;
        for (refl::TypeNode const& payload : refl::argument_components_of(refl::TypeNode{node.type, false})) {
            if (payload.is_value_argument) continue;
            if (!payload.was_reference) {
                walk.push_reached(payload.type, node.region);
            } else if (names_part_(payload.type)) {
                return true;
            }
        }
        return false;
    }

    // A plain class holds no borrow.
    [[nodiscard]] static consteval bool is_free(WalkNode const& node) {
        return is_class_or_union_(node.type) && node.may_read && !is_closure_class_(node.type)
            && is_plain_class_(node.type);
    }

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        std::meta::info const type = node.type;
        if (std::meta::is_pointer_type(type)) return names_part_(std::meta::remove_pointer(type));
        if (std::meta::is_member_pointer_type(type)) return false;
        if (std::meta::is_array_type(type)) {
            HoldsBorrow::list_element_(walk, node);
            return false;
        }
        if (!is_class_or_union_(type)) return false;
        if (HoldsBorrow::is_sum_(type)) return names_payload_part_(walk, node);
        if (is_closure_class_(type)) return names_held_part_(walk, node, false);
        TypeParts const parts = walk.open(node);
        if (parts.is_borrow && (parts.borrow_target == std::meta::info{} || names_part_(parts.borrow_target))) {
            return true;
        }
        if (parts.is_storage_owner) return names_owned_part_(walk, parts);
        return names_held_part_(walk, node, parts.refers_static);
    }
};

// The template arguments of a type, by index.  A reader indexes the list, so
// it makes no static list.
[[nodiscard]] consteval std::size_t template_argument_count(std::meta::info type) {
    return std::meta::template_arguments_of(type).size();
}

[[nodiscard]] consteval std::meta::info template_argument_at(std::meta::info type, std::size_t index) {
    return std::meta::template_arguments_of(type)[index];
}

// True when the type is the brand, or names the brand at a depth of its
// template arguments: the walk of the predicate NamesBrand of
// foundation/core/TypeWalk.h from the bare type.  The walk compares bare
// types, so a gate that gives an alias of the brand names the brand.  The walk
// names each type argument and completes no class.  The function is not a
// template, so no unit can specialize it and change what a gate admits.
// Complexity: linear in the distinct type arguments at each depth, at compile
// time only.
[[nodiscard]] consteval bool names_brand(std::meta::info type, std::meta::info brand) {
    WalkNode const root{::foundation::reflect::bare_type(type), std::meta::info{}, WalkRegion::first, false};
    return ::foundation::core::detail::run_walk_from_(NamesBrand{::foundation::reflect::bare_type(brand)}, root);
}

}  // namespace detail

// An arm of an rvalue match that takes its payload by value.  The match ends
// the payload, so a parameter of a reference type would name an object that
// ends.  Reflection reads the call of the arm, and an arm whose call it cannot
// read is refused.
template <class Arm, class Payload>
concept TakesPayloadByValue = detail::takes_payload_by_value_<Arm, Payload>();

// An arm of a borrow match that reads its payload with no conversion: the
// parameter of its call is the payload type or a const reference to it.  An
// implicit constructor of another class would otherwise read the payload as
// that class, and the arms of a OneOf in the wrong order would each read the
// other alternative.  A generic arm passes, because a deduction from the
// payload gives the payload type.  Reflection reads the call of the arm, and
// an arm whose call it cannot read is refused.
template <class Arm, class Payload>
concept TakesPayloadByBorrow = detail::takes_payload_by_borrow_<Arm, Payload>();

// An arm of a door that lends it a part of a sum, such as the borrow match,
// is_some_and or is_ok_and, that stores no borrow of the part outside the
// door.  An arm that takes the part by value gets a copy, so the door lends
// it nothing.  Each other arm passes the store check of its captures
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h), so it writes no
// borrow of the part into an object that the caller reads after the door.  A
// door gives no part to an arm of the empty case, so that arm takes no gate.
// The test of a generic arm substitutes the part into its call operator, so
// the body of an arm of the form auto&& with a deduced result is instantiated
// for an rvalue of the part, and a body that refuses an rvalue stops the build
// with its own error.
template <class Arm, class Payload>
concept LentArmStoresNoBorrow = TakesPayloadByValue<Arm, Payload> || StoresNoBorrowOutside<Arm>;

// A value that holds no borrow, such as the result of a body that a door
// gives a borrow of an object that ends.  A reference or an address in the
// value could name that object.  The concept refuses each reference and each
// address, also an address of an object that ends with no door, and
// BorrowsNoPart below admits a borrow of an object that the door does not
// end.  An arithmetic value, an enumerator and void pass with no reflection.
template <class Given>
concept HoldsNoBorrow =
    std::is_arithmetic_v<Given> || std::is_enum_v<Given> || std::is_void_v<Given> || !detail::holds_borrow_(^^Given);

// A value whose each borrow is a loan of a call or of the process: a Ref, a Link or an
// ArenaRun whose owner has the brand of a call or of static storage, and a StaticText
// (HoldsBorrow in in_outer_call).  The process is the outermost call.  A value
// with no borrow passes with no second walk.  A reference, an address, a View and
// a Ref with the erased brand or with the fresh brand of an object are no such
// loan.  A Ref whose brand only names a call in an argument, such as
// ScopedObjectBrand and BrandedElement, is none either.  A value that holds one of
// them does not pass.
//
// The concept reads no order of the calls, because of one rule: no value that
// names a call leaves the door of that call.  So each call that a value names is
// still open while a program holds the value.  At the end of a call, LeavesScope
// of foundation/core/ScopeMint.h refuses a value that names that call.  Each
// other call that the value names is still open, so it encloses the call that
// ends, and its loan stays good.  The check file of foundation/core/Frame.h lists
// each place that holds the rule.
template <class Given>
concept BorrowsOnlyFromCalls =
    HoldsNoBorrow<Given>
    || (!std::is_reference_v<Given>
        && detail::is_clear_named_root_<detail::HoldsBorrow>(^^Given, detail::HoldsBorrow::in_outer_call));

// A value whose each borrow outlives the life of Span: the scope brand of a call, the tag
// of an arena, the brand of an epoch, or StaticStorageBrand for the whole process.  A
// value with no borrow passes for each life.  A reference, an address, a View and a Ref
// with a fresh or an erased brand prove no life, so they do not pass.
template <class Value, class Span>
concept BorrowsOutlive = Life<Span> && (!std::is_reference_v<Value>) && !detail::holds_loose_borrow_(^^Value, ^^Span);

// A result of a door that borrows no part of an object that the door ends,
// such as the payload of an rvalue match and its arms (the ends).  A borrow of
// such a part would dangle.  A result that holds no borrow passes with no
// walk.  For each other result, the walk ReachesPart tests the object that each
// borrow of the result names, and a reference names its referent.  A borrow
// whose object can be a part of an end is refused: the object is of the type
// of a part, of a base of one, or of void or a byte, or the walk cannot read
// it.  The test is by type, so a borrow of another object of such a type is
// refused too.  An arm is an end, because a door gets it as a temporary of the
// full expression of the call, and its captures end with that expression.
// Complexity: one kept walk of the result, and one walk of each end for each
// borrow of the result, at compile time only.
template <class Given, class... Ends>
concept BorrowsNoPart = HoldsNoBorrow<Given>
                     || detail::is_clear_named_root_<detail::ReachesPart, detail::EndList<Ends...>>(
                            ^^detail::borrow_root_t<Given>, detail::ReachesPart::owned);

// A result of a door with arguments that borrows no part of an rvalue argument.  The
// body owns such an argument (LentArgument of foundation/core/CaptureStore.h), so the
// argument ends with the call.  An lvalue argument stays with the caller, and it is no
// end.  Arguments are the types that the door deduces.  The test is by type, so it also
// refuses a class that owns ints and holds a View of ints, when the class moves in and
// comes back as the result: give the body the class by a const reference, or keep the
// View beside it in the caller.  A call with no rvalue argument walks no type.
template <class Given, class... Arguments>
concept BorrowsNoRvalueArgument = (std::is_lvalue_reference_v<Arguments> && ...)
                               || ((std::is_lvalue_reference_v<Arguments> || BorrowsNoPart<Given, Arguments>) && ...);

// The reason of the twin of a door whose result can borrow such a part.
#define CRUCIBLE_RVALUE_ARGUMENT_RESULT_REFUSAL                                                                      \
    "the result of the body can borrow a part of an argument that the caller gives as an rvalue, and that argument " \
    "ends with the call: name the argument and give it as an lvalue, or give a result with no borrow of it"

namespace detail {

// Pushes the start node of one capture of a body for the walk of
// stores_borrow_of_part_: a capture by reference in the region of its
// target, and each other one owned, as stores_borrow_in_ reads it.  A capture
// that holds no borrow slot in any region pushes nothing.
consteval void push_capture_(StoreWalk& walk, std::meta::info declared) {
    std::meta::info const type = ::foundation::reflect::bare_type(declared);
    if (is_leaf_(type)) return;
    if (is_class_or_union_(type) && std::meta::is_complete_type(type) && is_plain_class_(type)) return;
    StoreRegion region = StoreRegion::owned;
    if (std::meta::is_reference_type(declared)) {
        bool const is_const = std::meta::is_const_type(std::meta::remove_reference(declared));
        region = is_const ? StoreRegion::read_only : StoreRegion::writable;
    }
    walk.push(indirect_node_(type, region));
}

// True when a capture of the body reaches a borrow slot in the writable
// region whose target can be a part of an end (StoresNoBorrowOfPart).  ends
// is an EndList of the end types.  The store walk lists the target of each
// such slot, and the test of ReachesPart reads each target: void, a byte, an
// incomplete class, a slot with no target that the walk reads, and a type of
// a part of an end, at a depth, are hits.  The walk reads a class of a body
// that the caller names in the region of region_of_body_, and each capture of
// a closure as stores_borrow_outside_ reads it.  A class that shows no state
// and is not empty is a hit, because the walk cannot read its captures.
// Complexity: one store walk of the captures with each slot listed, and one
// walk of each end for each listed target, at compile time only.
[[nodiscard]] consteval bool stores_borrow_of_part_(std::meta::info body, BodyForm form, std::meta::info ends) {
    std::meta::info const root = ::foundation::reflect::bare_type(body);
    if (!is_class_or_union_(root)) return false;
    StoreWalk walk;
    StoreRegion const region = region_of_body_(body, form);
    if (region != StoreRegion::owned) {
        walk.push(indirect_node_(root, region));
    } else {
        std::meta::access_context const unchecked = std::meta::access_context::unchecked();
        std::vector<std::meta::info> const bases = std::meta::bases_of(root, unchecked);
        std::vector<std::meta::info> const members = std::meta::nonstatic_data_members_of(root, unchecked);
        std::size_t const base_count = bases.size();
        std::size_t const member_count = members.size();
        if (base_count == 0 && member_count == 0 && !std::meta::has_template_arguments(root)
            && !std::meta::is_empty_type(root)) {
            return true;
        }
        for (std::size_t index = 0; index < base_count; ++index) {
            push_capture_(walk, std::meta::type_of(bases[index]));
        }
        for (std::size_t index = 0; index < member_count; ++index) {
            push_capture_(walk, std::meta::type_of(members[index]));
        }
    }
    ::foundation::reflect::TypeNodeList targets;
    if (!drain_slots_(walk, SlotPlan{.read = SlotRead::each}, targets)) return false;
    ReachesPart const reaches{ends};
    for (::foundation::reflect::TypeNode const& target : targets) {
        if (target.type == std::meta::info{} || reaches.names_part_(target.type)) return true;
    }
    return false;
}

}  // namespace detail

// A body of a door that lends it a value of each end type stores no borrow of
// such a value, or of a part of it, outside the call.  Each borrow slot that a
// capture reaches in the writable region names a target that can be no part
// of an end (stores_borrow_of_part_).  So the body can write a borrow of an
// object outside the ends into the value, such as a link into an arena that
// the value holds through a pointer, and into a capture.  But no write puts a
// reference to the value, or to a part of it, into an object that the caller
// reads after the call.  StoresNoBorrowOutside refuses each borrow slot in the
// writable region, and this concept refuses only the slots whose target can be
// a part of an end.  It does not count a CallRef (calls_erased of
// foundation/core/TypeParts.h), so a callable behind one can keep a part that the
// body gives it.  Body is the type that the door deduces for its forwarding
// parameter, so an lvalue reference names a body that the caller holds.
template <class Body, class... Ends>
concept StoresNoBorrowOfPart = !detail::stores_borrow_of_part_(
    ^^std::remove_reference_t<Body>,
    std::is_lvalue_reference_v<Body> ? detail::BodyForm::named : detail::BodyForm::unnamed, ^^detail::EndList<Ends...>);

// A result of the body of a frame door (foundation/core/Frame.h): void, or a
// value that borrows only from calls (BorrowsOnlyFromCalls), holds no value of
// the brand of the frame (LeavesScope of foundation/core/ScopeMint.h) and fits a
// Record.  The door gives the value and the owner back in one Record, so the
// value leaves the frame.  A unique borrow or a Ref of the frame in it would
// outlive the frame, and so would a brand that proves something about the frame.
// A loan of an outer call stays good, because no value that names a call leaves
// the door of that call.  A const value goes into the Record with no const.
template <class Given, class Brand>
concept FrameResult =
    std::is_void_v<Given>
    || (BorrowsOnlyFromCalls<Given> && LeavesScope<Given, Brand> && RecordElement<std::remove_cv_t<Given>>);

namespace detail {

// The type that a frame door gives back: the owner alone for a body that
// gives void, and a Record of the result and the owner for each other body.
template <class Given, class Owner>
struct FrameReturn {
    using type = Record<std::remove_cv_t<Given>, Owner>;
};

template <class Owner>
struct FrameReturn<void, Owner> {
    using type = Owner;
};

template <class Given, class Owner>
using frame_return_t = typename FrameReturn<Given, Owner>::type;

}  // namespace detail

// The mark of an error, so that an error and a value of the same type
// never meet in one conversion.  Only a Result reads the error of the mark.
template <ErrorValue E>
class[[= detail::ErrorMarkKind{}]] Err final {
    E error_;

    template <ChoicePayload T, ErrorValue F>
    friend class Result;

public:
    constexpr explicit Err(E error) noexcept : error_{static_cast<E&&>(error)} {}
};

[[nodiscard]] constexpr auto err(ErrorValue auto error) noexcept {
    return Err<decltype(error)>{static_cast<decltype(error)&&>(error)};
}

// The mark closed_tag of a class whose bytes hold the tag of a sum is in
// foundation/ByteSeal.h, so the checked lifetime start reads it too.

namespace detail {

struct NoPayload final {};

// Lend count
//     A borrow match gives an arm a reference into the payload.  The arm gate
//     (call_arm of foundation/core/DoorGates.h) refuses an arm that reaches a
//     writer of the sum, and the rule borrow-match refuses a write of a static
//     sum in the arm.  A write from a function that the arm calls escapes
//     them.  The
//     owning storage counts the borrow matches that lend its payload in a
//     LendCount of one byte (SumLends), in each build, also one without the
//     plugin.  A write that ends the payload while the count is not zero ends
//     the process, in each build.  The count is mutable, because a match takes
//     a const reference.  Its steps are plain (LendCountStep::plain), because
//     one thread at a time matches an owning sum:
//       - The sum is not Shareable, because of the mutable count, so no
//         second thread reads it through a reference to const.
//       - A class that states synchronized{} holds no such count in a plain
//         private part, other than a cell whose doors take the one proof of
//         its owner thread, such as ProofCell of fixy/handle/ProofCell.h, or
//         a cell that hands a Sendable value across (the plain state of a
//         synchronized class of foundation/Transfer.h).
//       - An object that CRUCIBLE_PROCESS_WIDE marks holds no owning sum by
//         value (the process-wide objects).
//     It holds 255 lends, and one more ends the process.  A plain or a niche
//     sum has no destructor, so its match counts no lend (NoLendCount).

[[noreturn]] CRUCIBLE_COLD inline void report_lent_write_() noexcept {
    fatal("a write ends the payload of a sum while a borrow match lends that payload to an arm, or while the code of "
          "the payload runs");
}

// The lend count of an owning sum, in one byte of its slot.
using SumLends = LendCount<unsigned char, LendCountStep::plain>;

// The process-wide objects
//   CRUCIBLE_PROCESS_WIDE of foundation/Platform.h marks an object of static
//   storage that each thread of the process can reach: an inline variable, a
//   static data member, or an inline function that gives a reference to a
//   static local.  A borrow match of an owning sum counts its lend with plain
//   steps, so two threads that match a sum of such an object race on the
//   count.  So a marked object holds no owning sum by value.  The check walks
//   the type of each marked object by value: its bases, its members and the
//   type arguments that it owns (by_arguments of foundation/Transfer.h).  It
//   stops at a reference and at a pointer.  A class that keeps its object in
//   raw words and names it through a pointer, such as an Immortal, states
//   object_in_raw_words{}, and the walk enters that object.  The walk also
//   stops at a class that states synchronized{}, payload_cell{} or
//   handoff_cell{}, which answers for its own state.  A class that the walk
//   cannot read counts as a hit, so the check fails closed.  A thread_local
//   object is one object for each thread, so the check reads none.  The check
//   file of foundation/Platform.h runs it over each header, and it states the
//   gaps of the check.

// The mark of a class that keeps an object of its first type argument in raw
// words, and that names the object only through a pointer.  The walk of the
// process-wide objects reads it, and so does the kind static-borrow of the rule
// view-escape, which finds a borrow in the object.  It states no ownership to
// the gates of a borrow, which read the pointer.
struct object_in_raw_words final {};

// The depth of the walk of a marked object.  A walk deeper than it counts as
// a hit, so the check fails closed.
inline constexpr int process_wide_walk_depth = 24;

// True when a write through an object of the type reaches the lend count of
// an owning sum by value (the process-wide objects).  The walk enters each
// class one time.  Complexity: linear in the distinct parts of the type, to
// depth levels.
[[nodiscard]] consteval bool reaches_sum_lends_(std::meta::info type, int depth,
                                                ::foundation::transfer::detail::GoalList& entered) {
    namespace refl = ::foundation::reflect;
    namespace tr = ::foundation::transfer;
    if (std::meta::is_reference_type(type) || std::meta::is_pointer_type(type)) return false;
    std::meta::info const bare = refl::bare_type(std::meta::remove_all_extents(type));
    if (!std::meta::is_class_type(bare) && !std::meta::is_union_type(bare)) return false;
    if (std::meta::is_same_type(bare, ^^SumLends)) return true;
    tr::detail::Goal const goal{bare, tr::Property::Share};
    if (entered.holds(goal)) return false;
    entered.push(goal);
    tr::detail::StatedMarks const marks{bare};
    if (marks.has(^^tr::synchronized) || marks.has(^^tr::payload_cell) || marks.has(^^tr::handoff_cell)) return false;
    if (depth <= 0 || !std::meta::is_complete_type(bare)) return true;
    if (marks.has(^^object_in_raw_words)
        && reaches_sum_lends_(std::meta::template_arguments_of(bare)[0], depth - 1, entered)) {
        return true;
    }
    for (refl::TypeNode const& part : refl::member_components_of(refl::TypeNode{bare, true})) {
        if (part.member != std::meta::info{} && !part.is_held_by_value) continue;
        if (reaches_sum_lends_(part.type, depth - 1, entered)) return true;
    }
    if (std::meta::has_template_arguments(bare)) {
        for (refl::TypeNode const& owned : tr::detail::owned_argument_nodes(bare, marks.owned())) {
            if (reaches_sum_lends_(owned.type, depth - 1, entered)) return true;
        }
    }
    return false;
}

// The object of a marked entity: the type of a variable that is not
// thread_local, the type that a function gives a reference to, or a null
// reflection for each other entity.
[[nodiscard]] consteval std::meta::info process_wide_object_type_(std::meta::info entity) {
    if (std::meta::is_variable(entity)) {
        return std::meta::has_thread_storage_duration(entity) ? std::meta::info{} : std::meta::type_of(entity);
    }
    if (std::meta::is_function(entity)) return std::meta::remove_reference(std::meta::return_type_of(entity));
    return std::meta::info{};
}

// The first entity of the scope, of its namespaces or of its classes that
// CRUCIBLE_PROCESS_WIDE marks and whose object holds an owning sum by value,
// or a null reflection (the process-wide objects).  A template and its
// instances are no members of a scope, and the marker has no effect on them.
// Complexity: linear in the members of the scope and of its namespaces and
// classes, to depth levels, times the walk of each marked object.
[[nodiscard]] consteval std::meta::info first_process_wide_owning_sum_(std::meta::info scope, int depth = 16) {
    namespace refl = ::foundation::reflect;
    if (depth <= 0) return std::meta::info{};
    std::meta::info found{};
    auto const visit = [&found, depth](std::meta::info member) {
        bool const is_scope = (std::meta::is_namespace(member) && !std::meta::is_namespace_alias(member))
                           || (std::meta::is_type(member) && !std::meta::is_type_alias(member)
                               && std::meta::is_class_type(member) && std::meta::is_complete_type(member));
        if (is_scope) {
            found = first_process_wide_owning_sum_(member, depth - 1);
            return found != std::meta::info{};
        }
        if (!std::meta::is_variable(member) && !std::meta::is_function(member)) return false;
        if (!::foundation::reflect::carries_annotation(member, ^^::foundation::process_wide)) return false;
        std::meta::info const object = process_wide_object_type_(member);
        if (object == std::meta::info{}) return false;
        ::foundation::transfer::detail::GoalList entered;
        if (!reaches_sum_lends_(object, process_wide_walk_depth, entered)) return false;
        found = member;
        return true;
    };
    static_cast<void>(refl::find_member(scope, std::meta::access_context::unchecked(), visit));
    return found;
}

[[noreturn]] CRUCIBLE_COLD inline void report_full_fill_() noexcept {
    fatal("Option::fill got a full Option, and a fill would drop the payload that it holds");
}

[[noreturn]] CRUCIBLE_COLD inline void report_full_linear_end_() noexcept {
    fatal("an Option of a linear payload ended with its payload: consume it with take, or end it with a named door");
}

// End of a linear alternative
//   A Result and a OneOf have no empty state, so a consumer leaves the
//   moved-from alternative in place, and the end of the sum ends it.  A test
//   build (has_test_oracles of foundation/Platform.h) keeps one mark beside
//   an owning sum with a linear alternative, in an OracleCell of
//   foundation/core/Oracle.h.  A consumer sets the mark, and so does the move
//   of the sum, for its source.  The end of a sum whose active alternative is
//   linear and whose mark is clear ends the process through report_oracle.
//   The rule must-consume refuses such an end at compile time where it sees
//   it, so the mark is a test oracle of the rule.  A Release build and a sum
//   with no linear alternative keep an empty cell, so their layout and their
//   code do not change.

// Oracle of the tag
//   Each door of a slot writes the index of an alternative (the doors of the
//   tag), and the compile refuses each byte route into a sum.  So the read
//   of the tag of a slot states that the tag is below the count, with no
//   test, and the optimizer folds each check that the tag makes true.  A test
//   build (has_test_oracles, as for the end of a linear alternative) keeps
//   one compare of the tag with the count in the read (CRUCIBLE_ORACLE of
//   foundation/core/Oracle.h), and a tag that names no alternative ends the
//   process.  The compare is a test oracle of the doors and of the rule
//   forged-tag: a test that forges a tag in a region of the class PROBE
//   reaches it, and so does a route that no rule refuses in a test or a
//   bench, such as a reinterpret_cast to a different class, in each build
//   with a sanitizer (the test builds and the build of the benches and the
//   fuzz harnesses).  A Release build reads the tag with no compare, so a tag
//   that names no alternative is undefined there.  The read of the tag is in
//   index_ of each slot, and no template of a namespace holds it, so no unit
//   can specialize the read.

// The dispatch tag of the constructor that builds a full Option.
struct SomeTag final {
    explicit constexpr SomeTag() noexcept = default;
};

// The dispatch tag of the constructor of the alternative at an index.  The
// index is a template argument, so each constructor of a sum writes a tag
// that the program text fixes.
template <std::size_t Index>
struct AlternativeAt final {
    explicit constexpr AlternativeAt() noexcept = default;
};

// A payload that declares a niche takes the niche form.  The payload gate
// holds WellFormedNiche<T>, so its niche is well formed.  A niche payload
// copies, so it is never linear.  A linear payload takes the owning form
// also when its bytes are trivially copyable.  Each branch that the form
// does not take stays out of the instantiation, so a payload with a niche
// is never walked: a member of such a payload can name its Option, which is
// not complete while its form is chosen.  An owner whose state states
// is_emptied takes the emptied form, and the test of the statement lists no
// member (StatesEmptiedOwner), so only such an owner pays for the walks of the
// payload concept.  A linear owner, such as a Box of a linear payload, takes
// the owning form, whose flag ends the process at the end of a full Option.
// Each other owner that states it and fails the concept is an error, and does
// not fall back to the owning form.
template <class T>
consteval OptionForm option_form_for() noexcept {
    if constexpr (!UndeclaredNicheOf<T>) {
        return OptionForm::niche;
    } else if constexpr (PlainPayload<T>) {
        return OptionForm::plain;
    } else if constexpr (StatesEmptiedOwner<T> && DroppablePayload<T>) {
        static_assert(EmptiedNichePayload<T>,
                      "an owner whose state states is_emptied takes the emptied form of its Option, so it is a bare "
                      "owner, and it gives the constructor and the test of its emptied value with an emptied_key "
                      "(the emptied niche of foundation/core/Owner.h)");
        return OptionForm::emptied;
    } else {
        return OptionForm::owning;
    }
}

template <class T>
inline constexpr OptionForm option_form_of = option_form_for<T>();

// True when the payload of an Option owns no storage: the niche form and the
// plain form.  Only such an Option has the loop and gives its payload as a
// Ref (as_ref of foundation/core/Ref.h).
template <class T>
concept OwnsNoPayloadStorage = option_form_of<T> == OptionForm::niche || option_form_of<T> == OptionForm::plain;

// The mark of a niche Option against a lifetime start over bytes.  Zero
// bytes are the empty value of a niche whose empty value has zero bytes.
// For each other niche, zero bytes are a full Option with a value that no
// constructor made, so the mark carries the annotation no_start_over_bytes,
// and the checked lifetime start of foundation/Lifetime.h refuses the
// Option.  The mark is an empty base of the slot, and not a member, so the
// Option keeps the size of its payload.  GCC 16 gives no unique object
// representations to a class with an empty member, and an empty base keeps
// them, so an Atomic cell can hold an Option of a niche payload.
template <bool IsZeroBytes>
struct NicheLifetime;

template <>
struct NicheLifetime<true> {};

template <>
struct[[= ::foundation::lifetime::no_start_over_bytes{}]] NicheLifetime<false> {};

// The storage of each Option.  Each slot keeps its parts private, and only
// the Option that holds the slot reads them.
template <class T, OptionForm Form = option_form_of<T>>
class OptionSlot;

template <class T>
class OptionSlot<T, OptionForm::niche> : NicheLifetime<NicheRead<T>::empty_has_zero_bytes()> {
    T value_ = NicheRead<T>::empty_();

    template <OptionPayload U>
    friend class ::foundation::core::Option;

    [[nodiscard]] constexpr bool holds_() const noexcept { return !NicheRead<T>::is_empty_(value_); }
    [[nodiscard]] constexpr NoLendCount::Lend lend_() const noexcept { return NoLendCount::lend(); }
    constexpr void expect_value_(Fmt<> why) const noexcept {
        if (!holds_()) [[unlikely]] {
            fatal(why);
        }
    }
    [[nodiscard]] constexpr bool same_state_(OptionSlot const& other) const noexcept {
        return holds_() == other.holds_();
    }
    // True when the two slots hold the same bytes.  The basis: each door that
    // ends or empties a slot writes the bytes of NicheRead<T>::empty_() (the
    // default member, end_take_, and the copy and the assignment of an empty
    // slot), and no door starts a slot over other bytes.  So an empty slot
    // holds exactly those bytes, also when is_empty takes more than one
    // pattern, and a full slot never holds a value that is_empty takes.  For
    // a payload whose equal is the identity of its bytes (EqualsByBytes), two
    // slots then hold equal Options exactly when their bytes are equal.  For
    // a payload of one word, that is one compare.  O(sizeof(T)).
    [[nodiscard]] bool same_bytes_(OptionSlot const& other) const noexcept {
        return __builtin_memcmp(__builtin_addressof(value_), __builtin_addressof(other.value_), sizeof(T)) == 0;
    }
    // A storage door: the payload is a member of the slot, which its Option owns.
    [[= ::foundation::linear::moves_own_storage{}]] [[nodiscard]] constexpr T& payload_() noexcept { return value_; }
    [[nodiscard]] constexpr T const& payload_() const noexcept { return value_; }
    constexpr void require_empty_() const noexcept {
        if (holds_()) [[unlikely]] {
            detail::report_full_fill_();
        }
    }
    // The payload of a full slot for the one move out of it, which the caller
    // makes before it calls end_take_.
    // A storage door: the payload is a member of the slot, which its Option owns.
    [[= ::foundation::linear::moves_own_storage{}]] [[nodiscard]] constexpr T&& begin_take_() noexcept {
        return static_cast<T&&>(value_);
    }
    constexpr void end_take_() noexcept { value_ = NicheRead<T>::empty_(); }

    // True when the slot tests each payload: the niche does not state that
    // no door of T builds the empty value.  The payload gate checks a
    // statement against the constructors and the members of T, and only a
    // type of the base states one (the check of the statement), so a payload
    // of a stated niche is never the empty value.
    static constexpr bool is_payload_tested_ = !NicheRead<T>::is_empty_never_built();

    // Builds the payload of an empty slot.  The test of the constructor runs
    // first, so the slot never holds the empty value as a payload.
    template <class U>
    constexpr void fill_(U&& value) noexcept(std::is_nothrow_constructible_v<T, U&&>) {
        T const built(static_cast<U&&>(value));
        if constexpr (is_payload_tested_) {
            if (NicheRead<T>::is_empty_(built)) [[unlikely]] {
                fatal("Option::fill got the empty value of the niche of its payload");
            }
        }
        value_ = built;
    }

public:
    constexpr OptionSlot() noexcept = default;

    template <class U>
    constexpr OptionSlot(SomeTag, U&& value) noexcept(std::is_nothrow_constructible_v<T, U&&>)
        : value_(static_cast<U&&>(value)) {
        // A payload equal to the empty value would read as no value, so the
        // slot of each niche with no statement tests it in each build.
        if constexpr (is_payload_tested_) {
            if (NicheRead<T>::is_empty_(value_)) [[unlikely]] {
                fatal("Option::some got the empty value of the niche of its payload");
            }
        }
    }
};

// The one reader of the emptied niche of an owner T (foundation/core/Owner.h),
// and the one class that builds an emptied_key<T>.  The storage of an emptied
// Option builds its empty value and tests the state of its owner through the
// private members, so no other code gets an emptied owner or a test of its
// state from the key.
template <class T>
class EmptiedRead final {
    friend class OptionSlot<T, OptionForm::emptied>;

    [[nodiscard]] static constexpr T empty_() noexcept { return T{emptied_key<T>{}}; }
    [[nodiscard]] static constexpr bool is_empty_(T const& owner) noexcept {
        return owner.is_emptied(emptied_key<T>{});
    }
};

// An emptied Option holds its owner alone (the emptied niche of
// foundation/core/Owner.h).  The emptied state of the owner is the empty
// value, so the slot has no tag, no lend count and the size of the owner.
// The move, the move assignment and the end of the slot are those of the
// owner: a move leaves the emptied state in the source, which reads as empty,
// and the assignment releases the old state after it takes the new one, as
// the core orders it.  The move of the owner runs no code of a caller, and
// its end and its assignment run such code only after the core writes the
// emptied state or the new state (EmptiedNichePayload), so no such code
// reaches the slot in the middle of a change.  The slot counts no lend, as
// the owner alone counts none: the arm gate of a borrow match (call_arm of
// foundation/core/DoorGates.h) refuses an arm that reaches a writer of an
// Option of this type, and a static Option is outside that gate, as a static
// owner is.  So the emptied form has no loop and no Ref of its payload,
// which pass no arm gate.
//
// The slot tests no payload.  Each owner that a caller holds came from a mint
// or a move, because the owner gives no public default constructor, so some()
// of a minted owner gives a full Option.  some() of a moved-from owner gives
// an empty Option.  That is a surprise of logic and no memory fault: the empty
// value owns nothing, and each read of the Option tests the state first.
template <class T>
class OptionSlot<T, OptionForm::emptied> {
    T value_ = EmptiedRead<T>::empty_();

    template <OptionPayload U>
    friend class ::foundation::core::Option;

    // One test of the state of the owner, such as the null test of the
    // storage word of a block.
    [[nodiscard]] constexpr bool holds_() const noexcept { return !EmptiedRead<T>::is_empty_(value_); }
    [[nodiscard]] constexpr NoLendCount::Lend lend_() const noexcept { return NoLendCount::lend(); }
    constexpr void expect_value_(Fmt<> why) const noexcept {
        if (!holds_()) [[unlikely]] {
            fatal(why);
        }
    }
    [[nodiscard]] constexpr bool same_state_(OptionSlot const& other) const noexcept {
        return holds_() == other.holds_();
    }
    // A storage door: the payload is a member of the slot, which its Option owns.
    [[= ::foundation::linear::moves_own_storage{}]] [[nodiscard]] constexpr T& payload_() noexcept { return value_; }
    [[nodiscard]] constexpr T const& payload_() const noexcept { return value_; }
    constexpr void require_empty_() const noexcept {
        if (holds_()) [[unlikely]] {
            detail::report_full_fill_();
        }
    }
    // The payload of a full slot for the one move out of it, which the caller
    // makes before it calls end_take_.
    // A storage door: the payload is a member of the slot, which its Option owns.
    [[= ::foundation::linear::moves_own_storage{}]] [[nodiscard]] constexpr T&& begin_take_() noexcept {
        return static_cast<T&&>(value_);
    }
    // The move out of the payload left the emptied state, which is the empty
    // value, so the end of a take writes nothing.
    constexpr void end_take_() noexcept {}

    // Puts the payload into an empty slot.  The move assignment of the owner
    // releases the emptied state, which owns nothing.  An owner that stays with its
    // holder has no such assignment, so it starts in the place of the emptied one,
    // whose end releases nothing.  No code of a caller runs between the two steps
    // (FillsWithNoConversion).
    template <class U>
    constexpr void fill_(U&& value) noexcept(std::is_nothrow_constructible_v<T, U&&>) {
        if constexpr (MovesWithHolder<T>) {
            value_.~T();
            ::new(static_cast<void*>(&value_)) T(static_cast<U&&>(value));
        } else if constexpr (std::same_as<std::remove_cvref_t<U>, T>) {
            value_ = static_cast<U&&>(value);
        } else {
            value_ = T(static_cast<U&&>(value));
        }
    }

public:
    // The type of the code of the three events of the slot, which are those of the owner
    // (runs_code_of of foundation/core/Owner.h).  The slot of an owner that stays has no
    // move of its own, and the walk reads the move of the owner here.
    using runs_code_of = T;

    constexpr OptionSlot() noexcept = default;

    // A key goes on to an owner that stays with its holder (the owner that stays).
    template <class U, class... Key>
    constexpr OptionSlot(SomeTag, U&& value,
                         Key const&... key) noexcept(std::is_nothrow_constructible_v<T, U&&, Key const&...>)
        : value_(static_cast<U&&>(value), key...) {}

    // The slot of an owner that stays has no free move (the owner that stays).
    constexpr OptionSlot(OptionSlot const&) = default;
    constexpr OptionSlot(OptionSlot&&)
        requires(!MovesWithHolder<T>)
    = default;
    constexpr OptionSlot& operator=(OptionSlot const&) = default;
    constexpr OptionSlot& operator=(OptionSlot&&) = default;
};

// The one layout rule of the plain forms of the family: the storage, and
// then the tag, as in std::expected and std::variant.  The x86-64 System V
// ABI gives a class of at most 16 bytes back in two registers.  For a
// storage of four bytes, the storage is the low word of the first register,
// so a value goes in and out with no shift, and a test of a tag of one byte
// at bit 32 takes one shift.  A storage that fills whole words of eight
// bytes puts the tag in a register of its own, and the tag is then a word
// of eight bytes.  The cells then hold no padding byte, so a copy of the
// cells carries no byte that -ftrivial-auto-var-init made zero, and an
// inlined function gives its sum back in registers with no store to the
// stack.  The plain Option, and the sums whose alternatives are all plain,
// use this rule.  Only the slot of a plain sum reads the two cells.  The tag
// names one alternative, so the cells carry the mark closed_tag.
//
// The one constructor takes the index of the alternative as a template
// argument, builds the alternative at that index in the storage, and writes
// the index as the tag.  The storage has a constructor only for an index of
// an alternative, so no constructor writes a tag that names no alternative,
// and the tag names the active member of the storage.  A copy of the cells
// copies a tag that a constructor wrote (the doors of the tag).
template <class Storage, class Tag>
class[[= ::foundation::core::closed_tag{}]] TaggedCells {
    static_assert(std::is_unsigned_v<Tag> && alignof(Tag) == sizeof(Tag) && sizeof(Tag) <= alignof(Storage),
                  "the tag of the cells is one unsigned word, at most as wide as the alignment of the storage");

    Storage storage_;
    Tag tag_;

    template <bool IsPlain, class... Ts>
    friend class SumSlotOf;

public:
    template <std::size_t Index, class... Args>
        requires std::is_constructible_v<Storage, AlternativeAt<Index>, Args&&...>
    constexpr explicit TaggedCells(AlternativeAt<Index> at, Args&&... args) noexcept(
        std::is_nothrow_constructible_v<Storage, AlternativeAt<Index>, Args&&...>)
        : storage_(at, static_cast<Args&&>(args)...), tag_{static_cast<Tag>(Index)} {}
};

}  // namespace detail

// An owner T that ends with its holder and that takes the storage of the owner
// From, which moves.  An owner T of the emptied form takes the state of From with no
// test of it, so From has that form too.
template <class T, class From>
concept SettlesFrom = MovesWithHolder<T> && ChoicePayload<From> && std::is_nothrow_constructible_v<T, From&&>
                   && (detail::option_form_of<T> != detail::OptionForm::emptied
                       || detail::option_form_of<From> == detail::OptionForm::emptied);

// A fill of an Option of T from a value of U runs no conversion between the end of the
// empty value and the start of the payload.  Each other payload is built first.  An owner
// of the emptied form that ends with its holder starts in the place of the empty value, so
// a conversion there could fill the Option first, and that owner would never end.  Such a
// fill takes only an owner on the core, whose move is a door of the base.  Convert each
// other value before the fill, or build a full Option with some(value).
template <class T, class U>
concept FillsWithNoConversion =
    detail::option_form_of<T> != detail::OptionForm::emptied || !MovesWithHolder<T> || BareOwner<U>;

// Such an owner that also takes the storage of From in the place of its own.  The
// assignment ends what the owner holds, so an owner of a linear part takes none.
template <class T, class From>
concept ReplacedBy = SettlesFrom<T, From> && std::is_nothrow_assignable_v<T&, From&&> && DroppablePayload<T>;

// The position of a loop over an Option.  It points at the payload, or it
// is null at the end, so a loop has zero turns or one turn.  The seal
// refuses std::bit_cast and a lifetime start over bytes, so a cursor comes
// only from begin() and end().
template <class Element>
class OptionCursor {
    Element* at_ = nullptr;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    template <OptionPayload T>
    friend class Option;

    constexpr explicit OptionCursor(Element* at) noexcept : at_{at} {}

public:
    // A loop reads the cursor only after a compare with the end, so the
    // optimizer removes this check there.
    [[nodiscard]] CRUCIBLE_INLINE constexpr Element& operator*() const noexcept {
        if (at_ == nullptr) [[unlikely]] {
            fatal("a read through the end cursor of an Option");
        }
        return *at_;
    }

    // The annotation empties_holder says that the cursor names no element after
    // the step, so the quarantine plugin reads the body of a loop one time.
    [[= ::foundation::linear::empties_holder{}]] constexpr OptionCursor& operator++() noexcept {
        at_ = nullptr;
        return *this;
    }

    [[nodiscard]] friend constexpr bool operator==(OptionCursor const& left, OptionCursor const& right) noexcept {
        return left.at_ == right.at_;
    }
};

namespace detail {

// An owner of the emptied form that gives a frame part: the object of a Box,
// which the friend frame_object_ of the owner gives with the key of the frame
// doors.  The frame door of its Option lends the part in place of the owner.
// An arm then writes the part and cannot move or reset the owner, so the
// state of the Option holds while the arm runs.
template <class T>
concept GivesFramePart =
    option_form_of<T> == OptionForm::emptied && requires(FrameKey const& key, T& owner) { frame_object_(key, owner); };

// The type that the frame door of an Option of T lends: the frame part of an
// owner that gives one, and T for each other payload.
template <class T>
struct OptionFramePart {
    using type = T;
};
template <GivesFramePart T>
struct OptionFramePart<T> {
    using type = std::remove_reference_t<decltype(frame_object_(std::declval<FrameKey const&>(), std::declval<T&>()))>;
};
template <class T>
using option_frame_part_t = typename OptionFramePart<T>::type;

}  // namespace detail

// The callables of the frame door of an Option: on_some takes the RefMut of
// the payload, or of the frame part of an emptied owner that gives one,
// on_none takes nothing, each with no throw, and the two give one type.  A
// linear payload has no frame door, because an arm could move the payload out
// through the RefMut and leave the Option full.  The door reads the niche of
// the payload in its body (Option::with_mut).
template <class T, class OnSome, class OnNone, class Brand>
concept OptionFrameCallables =
    DroppablePayload<T>
    && ::foundation::linear::LentNothrowCall<OnSome&&, RefMut<detail::option_frame_part_t<T>, Brand>>
    && ::foundation::linear::LentNothrowCall<OnNone&&>
    && std::same_as<::foundation::linear::lent_result_t<OnSome&&, RefMut<detail::option_frame_part_t<T>, Brand>>,
                    ::foundation::linear::lent_result_t<OnNone&&>>;

// The gates of the arms of a frame door of a sum, which read the captures of
// each arm and no call of it: no arm holds a linear value by value
// (ArmsHoldNoLinearValue), and no arm stores a borrow outside the frame
// (ArmsStoreNoBorrowOutside).
template <class... Arms>
concept ArmsFrameGates = ArmsHoldNoLinearValue<Arms...> && ArmsStoreNoBorrowOutside<Arms...>;

// The gates of the frame door of an Option: a payload that is droppable, and
// arms that pass the gates (ArmsFrameGates).  They read no call of an arm.
template <class T, class OnSome, class OnNone>
concept OptionFrameGates = DroppablePayload<T> && ArmsFrameGates<OnSome, OnNone>;

// The arms of the frame door of an Option: arms that pass the gates, are
// callables of OptionFrameCallables, and give a result that leaves the frame
// (FrameResult).  The gates come first, so the refused twin of the gates
// alone reads no call of an arm, and the door wins over that twin by its
// constraints.
template <class T, class OnSome, class OnNone, class Brand>
concept OptionFrameArms = OptionFrameGates<T, OnSome, OnNone> && LentElement<detail::option_frame_part_t<T>>
                       && OptionFrameCallables<T, OnSome, OnNone, Brand>
                       && FrameResult<::foundation::linear::lent_result_t<OnNone&&>, Brand>;

// The callables of the frame door of a Result: on_ok takes the RefMut of the
// value and on_err the RefMut of the error, each with no throw, and the two
// give one type.  A linear value or error has no frame door, for the reason
// of OptionFrameCallables.
template <class T, class E, class OnOk, class OnErr, class Brand>
concept ResultFrameCallables =
    DroppablePayload<T> && DroppablePayload<E> && ::foundation::linear::LentNothrowCall<OnOk&&, RefMut<T, Brand>>
    && ::foundation::linear::LentNothrowCall<OnErr&&, RefMut<E, Brand>>
    && std::same_as<::foundation::linear::lent_result_t<OnOk&&, RefMut<T, Brand>>,
                    ::foundation::linear::lent_result_t<OnErr&&, RefMut<E, Brand>>>;

// The gates of the frame door of a Result: a value and an error that are
// droppable, and arms that pass the gates (ArmsFrameGates).  They read no
// call of an arm.
template <class T, class E, class OnOk, class OnErr>
concept ResultFrameGates = DroppablePayload<T> && DroppablePayload<E> && ArmsFrameGates<OnOk, OnErr>;

// The arms of the frame door of a Result: arms that pass the gates, are
// callables of ResultFrameCallables, and give a result that leaves the frame
// (FrameResult).  The gates come first, as in OptionFrameArms.
template <class T, class E, class OnOk, class OnErr, class Brand>
concept ResultFrameArms = ResultFrameGates<T, E, OnOk, OnErr> && LentElement<T> && LentElement<E>
                       && ResultFrameCallables<T, E, OnOk, OnErr, Brand>
                       && FrameResult<::foundation::linear::lent_result_t<OnErr&&, RefMut<E, Brand>>, Brand>;

template <OptionPayload T>
class [[nodiscard]][[= equal_parts{}]][[= ::foundation::linear::linear_when<HoldsLinearAlternative<T>>]]
                   [[= ::foundation::linear::sum{}]] Option {
    detail::OptionSlot<T> slot_;

    template <OptionPayload U>
    friend class Option;

    template <class U>
    [[nodiscard]] constexpr Option(detail::SomeTag tag, U&& value) noexcept(std::is_nothrow_constructible_v<T, U&&>)
        : slot_{tag, static_cast<U&&>(value)} {}

    // The slot with the owner of from, or an empty one, and from is empty after it (the
    // owner that stays).  An owner of the emptied form carries its state along, so the
    // move tests nothing.  Each other owner starts in the new slot, and then its old place
    // ends.  The key is there when from holds an owner that stays.
    template <class From, class... Key>
    [[nodiscard]] static constexpr detail::OptionSlot<T> settled_(Option<From>& from, Key const&... key) noexcept {
        if constexpr (detail::option_form_of<T> == detail::OptionForm::emptied) {
            return detail::OptionSlot<T>{detail::SomeTag{}, static_cast<From&&>(from.slot_.value_), key...};
        } else {
            struct TakeEnd {
                detail::OptionSlot<From>& slot;
                constexpr ~TakeEnd() { slot.end_take_(); }
            };
            if (!from.slot_.holds_()) {
                // The clear of an empty slot only refuses a lend, as the free move does.
                if constexpr (detail::option_form_of<From> == detail::OptionForm::owning) from.slot_.clear_();
                return detail::OptionSlot<T>{};
            }
            TakeEnd const end{from.slot_};
            return detail::OptionSlot<T>{detail::SomeTag{}, from.slot_.begin_take_(), key...};
        }
    }

public:
    // The two constructors of an empty Option carry the annotation empties,
    // so the rule must-consume reads an Option that they build as empty.
    // Each constructor is [[nodiscard]], so a discarded temporary of an
    // Option, also Option<T>{}, is a compile error.
    [[= ::foundation::linear::empties{}]] [[nodiscard]] constexpr Option() noexcept = default;
    [[= ::foundation::linear::empties{}]] [[nodiscard]] constexpr Option(NoValue) noexcept {}

    // Owner that stays
    //   An owner that ends with its holder moves only together with it
    //   (foundation/core/WholeMove.h).  An Option of such an owner is a part of the
    //   holder too, so its own move asks for the key: the Option moves with its
    //   holder, and no code moves it out.  The Option builds the owner in place
    //   from an owner that moves (SettlesFrom): with some(owner), with fill(owner),
    //   or from an Option of that owner.  An assignment from such an Option ends the
    //   old owner, and it needs an owner with an assignment of its own
    //   (ReplacedBy).  The doors that give the payload out, such as expect() and
    //   take(), move it, so they do not compile for such an owner.  The reads and
    //   the frame door are those of each Option.
    //
    //   The move with the key is a constructor template, which is never a move
    //   constructor for the language.  So an Option declares no special member, and
    //   each other payload costs what it costs with no such door.  The slot of an
    //   owner that stays has no free move, so the implicit move constructor of its
    //   Option is deleted.  Overload resolution ignores a deleted implicit move, and
    //   it takes this template, also for the implicit move of a holder.
    template <std::same_as<T> Same>
        requires MovesWithHolder<Same>
    constexpr Option(Option<Same>&& from,
                     WholeMove const& key = whole_move_at(std::meta::access_context::current())) noexcept
        : slot_{settled_(from, key)} {}

    template <class From>
        requires SettlesFrom<T, From>
    [[nodiscard]] constexpr Option(Option<From>&& from) noexcept : slot_{settled_(from)} {}

    template <class From>
        requires ReplacedBy<T, From>
    constexpr Option& operator=(Option<From>&& from) noexcept {
        if constexpr (detail::option_form_of<T> == detail::OptionForm::emptied) {
            slot_.value_ = static_cast<From&&>(from.slot_.value_);
        } else if (from.slot_.holds_()) {
            // The source can live inside the old payload, so its owner moves first.
            From taken(from.slot_.begin_take_());
            from.slot_.end_take_();
            slot_.clear_();
            slot_.fill_(static_cast<From&&>(taken));
        } else {
            slot_.clear_();
        }
        return *this;
    }

    template <class From>
        requires(SettlesFrom<T, From> && !ReplacedBy<T, From>)
    Option& operator=(Option<From>&& from) =
        delete("the payload ends with its holder, so no other owner takes its place: hold an owner that a new one can "
               "replace and that has no linear part, which an assignment would drop, or fill an Option that is empty");

    template <class F>
    Option(Err<F>) = delete("a Result carries an error that an Option drops: write std::move(result).ok()");

    // A full Option.  The annotation fills tells the rule must-consume that
    // the Option that some builds is full.
    template <class U>
        requires std::constructible_from<T, U&&>
    [[= ::foundation::linear::fills{}]] [[nodiscard]] static constexpr Option
        some(U&& value) noexcept(std::is_nothrow_constructible_v<T, U&&>) {
        return Option{detail::SomeTag{}, static_cast<U&&>(value)};
    }

    // The two tests of the state.  The rule must-consume reads a test of a
    // named Option in the condition of an if statement, so an Option that
    // the test finds empty can end with no consume.
    [[= ::foundation::linear::tests_full{}]] [[nodiscard]] constexpr bool is_some() const noexcept {
        return slot_.holds_();
    }
    [[= ::foundation::linear::tests_empty{}]] [[nodiscard]] constexpr bool is_none() const noexcept {
        return !slot_.holds_();
    }

    // The fatal unwrap at a boundary.  The reason tells why the Option
    // holds a value there.  An empty Option gives the reason and the place
    // of the call to fatal(), and the process ends.  The Option is empty
    // after the call.  A passing expect() costs one branch.  The rule
    // must-consume refuses expect() on an Option that it shows empty
    // (needs_full), so the branch stays only where the state is not known.
    // The value is the value that the Option holds (gives_part).
    [[= ::foundation::linear::needs_full{}]][[= ::foundation::transfer::gives_part{}]] [[nodiscard]] constexpr T
        expect(Fmt<> why) && noexcept {
        slot_.expect_value_(why);
        T taken(slot_.begin_take_());
        slot_.end_take_();
        return taken;
    }

    // The fatal end of an empty Option.  The reason tells why the Option
    // holds no value there.  A full Option gives the reason and the place of
    // the call to fatal(), and the process ends, so no payload drops.  The
    // door takes the Option as an rvalue, so the rule must-consume counts it
    // as a consume, also of a temporary, such as a refused upgrade.  A
    // passing expect_none() costs one branch.  The rule must-consume refuses
    // expect_none() on an Option that it shows full (needs_empty).
    [[= ::foundation::linear::needs_empty{}]] constexpr void expect_none(Fmt<> why) && noexcept {
        if (slot_.holds_()) [[unlikely]] {
            fatal(why);
        }
    }

    // The payload, or fallback when the Option is empty.  The Option is
    // empty after the call.  A full Option drops the fallback, so a linear
    // payload has no value_or().
    [[nodiscard]] constexpr T value_or(T fallback) && noexcept
        requires DroppablePayload<T>
    {
        if (!slot_.holds_()) return fallback;
        T taken(slot_.begin_take_());
        slot_.end_take_();
        return taken;
    }

    // The payload as a Result, or the error when the Option is empty.  The
    // Option is empty after the call.  A full Option drops the error, so a
    // linear error has no ok_or().  The call costs one branch.
    template <class E>
        requires ErrorValue<E> && DroppablePayload<E>
    [[nodiscard]] constexpr Result<T, E> ok_or(E error) && noexcept {
        if (!slot_.holds_()) return Result<T, E>{Err<E>{static_cast<E&&>(error)}};
        T taken(slot_.begin_take_());
        slot_.end_take_();
        return Result<T, E>{static_cast<T&&>(taken)};
    }

    // Doors of a named Option
    //   take, fill and replace change an Option that the caller names, and no
    //   one of them drops a payload, so each one is legal for a linear
    //   payload.  A loop over a linear session handle keeps the handle in one
    //   Option: each turn takes the handle, steps it, and fills the Option
    //   with the next handle.  take and replace give the old payload back as
    //   an Option, which is [[nodiscard]], and an Option of a linear payload
    //   is linear, so the rule must-consume holds it to one consume.  An
    //   owning Option ends its old payload through its clear, so a borrow
    //   match that lends the payload ends the process (the lend count).

    // The payload as a full Option, or an empty Option.  This Option is
    // empty after the call.  The cost is the one branch of expect.
    [[= ::foundation::linear::empties{}]] [[nodiscard]] constexpr Option take() & noexcept {
        if (!slot_.holds_()) return Option{none};
        Option taken{detail::SomeTag{}, slot_.begin_take_()};
        slot_.end_take_();
        return taken;
    }

    void take() && = delete("a take of a temporary Option empties an object that the full expression ends: use "
                            "expect(), the rvalue match or a combinator");
    void take() const&& = delete("a take of a temporary Option empties an object that the full expression ends: use "
                                 "expect(), the rvalue match or a combinator");

    // Builds the payload from value in this empty Option, in place.  A full
    // Option would drop its payload, so it ends the process.  The check is a
    // check of the family and not a contract, so it holds in each build and
    // with each contract semantic, and this header needs no contracts header.
    // The cost is one test of the state and the construction of the payload.
    // The rule must-consume refuses fill() on an Option that it shows full
    // (needs_empty), so the test stays only where the state is not known.
    template <class U>
        requires std::constructible_from<T, U&&> && FillsWithNoConversion<T, U>
    [[= ::foundation::linear::fills{}]][[= ::foundation::linear::needs_empty{}]] constexpr void
        fill(U&& value) & noexcept(std::is_nothrow_constructible_v<T, U&&>) {
        slot_.require_empty_();
        slot_.fill_(static_cast<U&&>(value));
    }

    template <class U>
    void fill(U&& value) && = delete("a fill of a temporary Option builds a payload that the full expression ends: "
                                     "name the Option, or build a full Option with some(value)");

    // Puts the payload built from value into this Option, and gives the old
    // payload back as an Option, which is empty when this Option was empty.
    // The new payload is built first, because value can live inside the old
    // payload.  The cost is the branch of take and three moves of a payload,
    // which the optimizer merges for a payload whose move copies its bytes.
    template <class U>
        requires std::constructible_from<T, U&&>
    [[= ::foundation::linear::fills{}]] [[nodiscard]] constexpr Option
        replace(U&& value) & noexcept(std::is_nothrow_constructible_v<T, U&&>) {
        T fresh(static_cast<U&&>(value));
        Option old = take();
        slot_.fill_(static_cast<T&&>(fresh));
        return old;
    }

    template <class U>
    void replace(U&& value) && = delete("a replace of a temporary Option puts a payload into an object that the full "
                                        "expression ends: name the Option, or build a full Option with some(value)");

    // Combinators
    //   A combinator is the rvalue match with the empty arm fixed by the
    //   shape of the sum: the absence passes through, so the caller writes
    //   only the arm of the payload.  map, and_then and filter consume the
    //   Option through && and leave it empty, as the rvalue match does.  fn
    //   takes the payload by value, and its result borrows no part of the
    //   payload or of fn, the two ends of the call, by the gates of the rvalue
    //   match (BorrowsNoPart).  A linear payload moves into fn, so map and
    //   and_then consume it one time.  filter drops a refused payload, so a
    //   linear payload has no filter.  is_some_and and is_none_or only read,
    //   so they take a const reference and consume nothing.  Each body tests
    //   the absence first, as the match does, and costs the one branch of the
    //   match.  fn, keep and holds hold no linear value by value, as the arms
    //   of a match do (ArmsHoldNoLinearValue), and each combinator has a
    //   deleted twin that refuses such a function.

    // The result of fn on the payload, as a full Option, or an empty Option.
    template <class Fn>
        requires ::foundation::linear::LentCall<Fn, T&&> && ArmsHoldNoLinearValue<Fn> && TakesPayloadByValue<Fn, T>
              && ChoicePayload<::foundation::linear::lent_result_t<Fn, T&&>>
              && BorrowsNoPart<::foundation::linear::lent_result_t<Fn, T&&>, T, Fn>
    [[nodiscard]] constexpr Option<::foundation::linear::lent_result_t<Fn, T&&>>
    map(Fn&& fn) && noexcept(::foundation::linear::LentNothrowCall<Fn, T&&>) {
        using Mapped = Option<::foundation::linear::lent_result_t<Fn, T&&>>;
        if (!slot_.holds_()) return Mapped{none};
        T taken(slot_.begin_take_());
        slot_.end_take_();
        return Mapped::some(::foundation::linear::call_lent(static_cast<Fn&&>(fn), static_cast<T&&>(taken)));
    }

    // An fn of map that takes its payload by reference binds to this
    // overload, so the refusal gives its reason.
    template <class Fn>
        requires ArmsHoldNoLinearValue<Fn> && ::foundation::linear::LentCall<Fn, T&&> && (!TakesPayloadByValue<Fn, T>)
    void map(Fn&& fn) && = delete(
        "the function of map takes the payload by value, so it names no object that map ends: write the parameter as "
        "a value, or name the Option and match its borrow");

    // An fn that holds a linear value by value binds to this overload, and to
    // the same twin of each other combinator, so the refusal gives its reason
    // (ArmsHoldNoLinearValue).  Each such twin tests no call, as the twin of
    // call_lent does.
    template <class Fn>
        requires(!ArmsHoldNoLinearValue<Fn>)
    void map(Fn&& fn) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // The Option that fn gives for the payload, or an empty Option.
    template <class Fn>
        requires ::foundation::linear::LentCall<Fn, T&&> && ArmsHoldNoLinearValue<Fn> && TakesPayloadByValue<Fn, T>
              && detail::IsOption<::foundation::linear::lent_result_t<Fn, T&&>>
              && BorrowsNoPart<::foundation::linear::lent_result_t<Fn, T&&>, T, Fn>
    [[nodiscard]] constexpr ::foundation::linear::lent_result_t<Fn, T&&>
    and_then(Fn&& fn) && noexcept(::foundation::linear::LentNothrowCall<Fn, T&&>) {
        if (!slot_.holds_()) return none;
        T taken(slot_.begin_take_());
        slot_.end_take_();
        return ::foundation::linear::call_lent(static_cast<Fn&&>(fn), static_cast<T&&>(taken));
    }

    // An fn of and_then that takes its payload by reference binds to this
    // overload, so the refusal gives its reason.
    template <class Fn>
        requires ArmsHoldNoLinearValue<Fn> && ::foundation::linear::LentCall<Fn, T&&> && (!TakesPayloadByValue<Fn, T>)
    void and_then(Fn&& fn) && = delete(
        "the function of and_then takes the payload by value, so it names no object that and_then ends: write the "
        "parameter as a value, or name the Option and match its borrow");

    template <class Fn>
        requires(!ArmsHoldNoLinearValue<Fn>)
    void and_then(Fn&& fn) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // The Option when keep accepts its payload, else an empty Option.  The
    // payload moves out first, so keep reads a local through a const
    // reference, and no write through keep reaches the Option.
    template <class Keep>
        requires DroppablePayload<T> && ::foundation::linear::LentCall<Keep&, T const&> && ArmsHoldNoLinearValue<Keep>
              && std::same_as<::foundation::linear::lent_result_t<Keep&, T const&>, bool>
    [[nodiscard]] constexpr Option
    filter(Keep&& keep) && noexcept(::foundation::linear::LentNothrowCall<Keep&, T const&>) {
        if (!slot_.holds_()) return Option{none};
        T taken(slot_.begin_take_());
        slot_.end_take_();
        if (!::foundation::linear::call_lent(keep, static_cast<T const&>(taken))) return Option{none};
        return Option{detail::SomeTag{}, static_cast<T&&>(taken)};
    }

    template <class Keep>
        requires(!ArmsHoldNoLinearValue<Keep>) && DroppablePayload<T>
    void filter(Keep&& keep) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // True when the Option holds a payload that holds accepts.  holds reads
    // the payload through a const reference, the Option keeps it, and an
    // owning Option counts the lend (the lend count).  holds stores no
    // borrow of the payload outside the call (LentArmStoresNoBorrow).
    template <class Holds>
        requires ::foundation::linear::LentCall<Holds&, T const&> && ArmsHoldNoLinearValue<Holds>
              && std::same_as<::foundation::linear::lent_result_t<Holds&, T const&>, bool>
              && LentArmStoresNoBorrow<Holds, T>
    [[= ::foundation::linear::borrow_match{}]] [[nodiscard]] constexpr bool is_some_and(Holds&& holds) const
        noexcept(::foundation::linear::LentNothrowCall<Holds&, T const&>) {
        if (!slot_.holds_()) return false;
        [[maybe_unused]] auto const lend = slot_.lend_();
        return ::foundation::core::call_arm(*this, holds, slot_.payload_());
    }

    template <class Holds>
        requires(!ArmsHoldNoLinearValue<Holds>)
    void is_some_and(Holds&& holds) const = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // A holds that stores a borrow of the payload outside the call binds to
    // this overload, and to the same twin of each other door that lends a
    // part, so the refusal gives its reason (LentArmStoresNoBorrow).
    template <class Holds>
        requires ArmsHoldNoLinearValue<Holds> && ::foundation::linear::LentCall<Holds&, T const&>
                  && std::same_as<::foundation::linear::lent_result_t<Holds&, T const&>, bool>
                  && (!LentArmStoresNoBorrow<Holds, T>)
    void is_some_and(Holds&& holds) const = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // True when the Option is empty, or when holds accepts its payload.  The
    // read is that of is_some_and.
    template <class Holds>
        requires ::foundation::linear::LentCall<Holds&, T const&> && ArmsHoldNoLinearValue<Holds>
              && std::same_as<::foundation::linear::lent_result_t<Holds&, T const&>, bool>
              && LentArmStoresNoBorrow<Holds, T>
    [[= ::foundation::linear::borrow_match{}]] [[nodiscard]] constexpr bool is_none_or(Holds&& holds) const
        noexcept(::foundation::linear::LentNothrowCall<Holds&, T const&>) {
        if (!slot_.holds_()) return true;
        [[maybe_unused]] auto const lend = slot_.lend_();
        return ::foundation::core::call_arm(*this, holds, slot_.payload_());
    }

    template <class Holds>
        requires(!ArmsHoldNoLinearValue<Holds>)
    void is_none_or(Holds&& holds) const = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    template <class Holds>
        requires ArmsHoldNoLinearValue<Holds> && ::foundation::linear::LentCall<Holds&, T const&>
                  && std::same_as<::foundation::linear::lent_result_t<Holds&, T const&>, bool>
                  && (!LentArmStoresNoBorrow<Holds, T>)
    void is_none_or(Holds&& holds) const = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // The total match.  on_some gets the payload, or on_none runs, and
    // the two arms give the same type.  A call with one arm does not
    // compile, so no caller forgets the empty case.  The rvalue form moves
    // the payload out first, so the Option is empty when on_some runs.  The
    // payload then ends in the match, so on_some takes it by value.  The
    // payload and the two arms end in the match or in its full expression, so
    // the result borrows no part of them: such a borrow would dangle
    // (BorrowsNoPart).  A borrow of another object passes.
    template <class OnSome, class OnNone>
        requires ::foundation::linear::LentCall<OnSome, T&&> && ::foundation::linear::LentCall<OnNone>
              && ArmsHoldNoLinearValue<OnSome, OnNone>
              && std::same_as<::foundation::linear::lent_result_t<OnSome, T&&>,
                              ::foundation::linear::lent_result_t<OnNone>>
              && TakesPayloadByValue<OnSome, T>
              && BorrowsNoPart<::foundation::linear::lent_result_t<OnNone>, T, OnSome, OnNone>
    constexpr ::foundation::linear::lent_result_t<OnNone>
    match(OnSome&& on_some, OnNone&& on_none) && noexcept(::foundation::linear::LentNothrowCall<OnSome, T&&>
                                                          && ::foundation::linear::LentNothrowCall<OnNone>) {
        if (!slot_.holds_()) return ::foundation::linear::call_lent(static_cast<OnNone&&>(on_none));
        T taken(slot_.begin_take_());
        slot_.end_take_();
        return ::foundation::linear::call_lent(static_cast<OnSome&&>(on_some), static_cast<T&&>(taken));
    }

    // An arm of the rvalue match that takes its payload by reference binds
    // to this overload, so the refusal gives its reason.
    template <class OnSome, class OnNone>
        requires ArmsHoldNoLinearValue<OnSome, OnNone> && ::foundation::linear::LentCall<OnSome, T&&>
                  && ::foundation::linear::LentCall<OnNone>
                  && std::same_as<::foundation::linear::lent_result_t<OnSome, T&&>,
                                  ::foundation::linear::lent_result_t<OnNone>>
                  && (!TakesPayloadByValue<OnSome, T>)
    void match(OnSome&& on_some, OnNone&& on_none) && = delete(
        "an arm of the rvalue match takes its payload by value, so it names no object that the match ends: write the "
        "parameter as a value, or name the Option and match its borrow");

    // A result of the rvalue match that can borrow a part of the payload or
    // of an arm binds to this overload, so the refusal gives its reason.
    template <class OnSome, class OnNone>
        requires ArmsHoldNoLinearValue<OnSome, OnNone> && ::foundation::linear::LentCall<OnSome, T&&>
                  && ::foundation::linear::LentCall<OnNone>
                  && std::same_as<::foundation::linear::lent_result_t<OnSome, T&&>,
                                  ::foundation::linear::lent_result_t<OnNone>>
                  && TakesPayloadByValue<OnSome, T>
                  && (!BorrowsNoPart<::foundation::linear::lent_result_t<OnNone>, T, OnSome, OnNone>)
    void match(OnSome&& on_some, OnNone&& on_none) && = delete(
        "the result of the rvalue match borrows no part of the payload, because the payload ends in the match: give "
        "a value with no borrow of the payload or of a capture of an arm, or name the Option and match its borrow");

    // Arms of the rvalue match that hold a linear value by value bind to this
    // overload, so the refusal gives its reason (ArmsHoldNoLinearValue).
    template <class OnSome, class OnNone>
        requires(!ArmsHoldNoLinearValue<OnSome, OnNone>)
    void match(OnSome&& on_some, OnNone&& on_none) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // The total match of a borrow: on_some gets the payload as a const
    // reference, and the Option keeps it.  The parameter of on_some is T or
    // T const&, so no conversion reads the payload as another type.  The arm
    // gate (call_arm of foundation/core/DoorGates.h) refuses an arm that
    // reaches a writer of an Option of this type, and an owning Option counts
    // the lend (the lend count).  on_some stores no borrow of the payload outside the match
    // (LentArmStoresNoBorrow).
    template <class OnSome, class OnNone>
        requires ::foundation::linear::LentCall<OnSome, T const&> && ::foundation::linear::LentCall<OnNone>
              && ArmsHoldNoLinearValue<OnSome, OnNone>
              && std::same_as<::foundation::linear::lent_result_t<OnSome, T const&>,
                              ::foundation::linear::lent_result_t<OnNone>>
              && TakesPayloadByBorrow<OnSome, T> && LentArmStoresNoBorrow<OnSome, T>
    [[= ::foundation::linear::borrow_match{}]] constexpr ::foundation::linear::lent_result_t<OnNone>
        match(OnSome&& on_some,
              OnNone&& on_none) const& noexcept(::foundation::linear::LentNothrowCall<OnSome, T const&>
                                                && ::foundation::linear::LentNothrowCall<OnNone>) {
        if (!slot_.holds_()) return ::foundation::linear::call_lent(static_cast<OnNone&&>(on_none));
        [[maybe_unused]] auto const lend = slot_.lend_();
        return ::foundation::core::call_arm(*this, static_cast<OnSome&&>(on_some), slot_.payload_());
    }

    // An arm of the borrow match that takes another type binds to this
    // overload, so the refusal gives its reason.
    template <class OnSome, class OnNone>
        requires ArmsHoldNoLinearValue<OnSome, OnNone> && ::foundation::linear::LentCall<OnSome, T const&>
                  && ::foundation::linear::LentCall<OnNone>
                  && std::same_as<::foundation::linear::lent_result_t<OnSome, T const&>,
                                  ::foundation::linear::lent_result_t<OnNone>>
                  && (!TakesPayloadByBorrow<OnSome, T>)
    void match(OnSome&& on_some, OnNone&& on_none) const& = delete(
        "an arm of the borrow match takes the payload type, as a value or a const reference, so no conversion reads "
        "the payload as another type: write the parameter as the payload type");

    // An on_some that stores a borrow of the payload outside the match binds
    // to this overload, so the refusal gives its reason
    // (LentArmStoresNoBorrow).
    template <class OnSome, class OnNone>
        requires ArmsHoldNoLinearValue<OnSome, OnNone> && ::foundation::linear::LentCall<OnSome, T const&>
                  && ::foundation::linear::LentCall<OnNone>
                  && std::same_as<::foundation::linear::lent_result_t<OnSome, T const&>,
                                  ::foundation::linear::lent_result_t<OnNone>>
                  && TakesPayloadByBorrow<OnSome, T> && (!LentArmStoresNoBorrow<OnSome, T>)
    void match(OnSome&& on_some, OnNone&& on_none) const& = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // Arms of the borrow match that hold a linear value by value bind to this
    // overload, so the refusal gives its reason (ArmsHoldNoLinearValue).  A
    // const rvalue binds to it too.
    template <class OnSome, class OnNone>
        requires(!ArmsHoldNoLinearValue<OnSome, OnNone>)
    void match(OnSome&& on_some, OnNone&& on_none) const& = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // A const rvalue of an Option that the borrow match would take binds to
    // this overload, so an arm cannot give a reference into an object that the
    // full expression ends.  An rvalue that is not const binds to the rvalue
    // match.  The constraint is that of the borrow match, so a call with the
    // wrong arms gets the refusal of its arms.
    template <class OnSome, class OnNone>
        requires ArmsHoldNoLinearValue<OnSome, OnNone> && ::foundation::linear::LentCall<OnSome, T const&>
                  && ::foundation::linear::LentCall<OnNone>
                  && std::same_as<::foundation::linear::lent_result_t<OnSome, T const&>,
                                  ::foundation::linear::lent_result_t<OnNone>>
                  && TakesPayloadByBorrow<OnSome, T>
    void match(OnSome&& on_some, OnNone&& on_none) const&& = delete(
        "a borrow match of a temporary Option gives a reference into an object that the full expression ends: match "
        "the rvalue, or name the Option");

    // The frame door of the payload (foundation/core/Frame.h): on_some gets
    // the RefMut of the payload in place, or on_none runs for an empty
    // Option, and the door gives the result of the arm.  The Option keeps
    // the payload, and the door writes no byte of the Option.  The arm gate
    // (call_arm of foundation/core/DoorGates.h) refuses an arm that reaches a
    // writer of an Option of this type, and an owning Option counts the lend
    // (the lend count), so no
    // arm ends the payload while it holds the RefMut.  A write through the
    // RefMut bypasses the test of Option::some, so a niche payload takes the
    // door only when its niche states that no door of T builds the empty
    // value.  The body reads the niche, as the choice of a cursor did, so no
    // constraint reads the open template niche.  An emptied Option of an
    // owner that gives a frame part, such as a Box, lends the part: on_some
    // gets the RefMut of the object, so it writes the object, and it cannot
    // move or reset the Box (detail::GivesFramePart).  The brand comes after
    // the deduced arms and a pack, so no caller names it.  One branch.
    template <class OnSome, class OnNone, class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires NamesNoArgument<Refused...> && OptionFrameArms<T, OnSome, OnNone, Fresh>
    [[= ::foundation::linear::borrow_match{}]] constexpr scope_result_t<Fresh,
                                                                        ::foundation::linear::lent_result_t<OnNone&&>>
        with_mut(OnSome&& on_some, OnNone&& on_none) & noexcept {
        static_assert(detail::UndeclaredNicheOf<T> || detail::NicheRead<T>::is_empty_never_built(),
                      "Option::with_mut: a write through the RefMut can write the empty value of the niche of the "
                      "payload, and a full Option would then read as empty.  State is_niche_empty_never_built in the "
                      "payload, or match the Option and build a new one");
        static_assert(detail::option_form_of<T> != detail::OptionForm::emptied
                          || detail::GivesFramePart<T> || TakesWholeMove<T>,
                      "Option::with_mut: a move or a reset of the owner through the RefMut writes its emptied state, "
                      "and a full Option would then read as empty.  Take the owner with take(), change it, and fill "
                      "the Option again");
        static_assert(detail::option_form_of<T> != detail::OptionForm::emptied
                          || detail::GivesFramePart<T> || !TakesWholeMove<T>,
                      "Option::with_mut: this owner ends with its holder and lends no part of itself, so no code "
                      "writes it in an Option.  Put the owner into a class, and hold an Option of a Box of that "
                      "class: the frame then lends the class, and the owner in it takes each write");
        if (!slot_.holds_()) return ::foundation::linear::call_lent(static_cast<OnNone&&>(on_none));
        [[maybe_unused]] auto const lend = slot_.lend_();
        if constexpr (detail::GivesFramePart<T>) {
            return ::foundation::core::call_arm(
                *this, static_cast<OnSome&&>(on_some),
                RefMut<detail::option_frame_part_t<T>, Fresh>{
                    ChoiceFrameKeyDoor::key_(), frame_object_(ChoiceFrameKeyDoor::key_(), slot_.payload_())});
        } else {
            return ::foundation::core::call_arm(*this, static_cast<OnSome&&>(on_some),
                                                RefMut<T, Fresh>{ChoiceFrameKeyDoor::key_(), slot_.payload_()});
        }
    }

    // Arms that pass the gates and are no arms of the door bind to this
    // overload, so the refusal gives its reason: an arm that does not take
    // the RefMut, an arm that can throw, arms of two result types, and a
    // result that does not leave the frame.  The twin states the gates alone
    // (OptionFrameGates), so it reads no call of an arm, and the door wins
    // over it by its constraints for correct arms (FrameBody of
    // foundation/core/Region.h).
    template <class OnSome, class OnNone, class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires NamesNoArgument<Refused...> && OptionFrameGates<T, OnSome, OnNone>
    void with_mut(OnSome&& on_some, OnNone&& on_none) & = delete(CRUCIBLE_SUM_FRAME_ARM_REFUSAL);

    // Arms that hold a linear value by value, and arms that store a borrow
    // outside the frame, bind to these overloads, so each refusal gives its
    // reason (ArmsHoldNoLinearValue, ArmsStoreNoBorrowOutside).  Each states
    // its negated gate first, so it reads no call of an arm.
    template <class OnSome, class OnNone, class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires NamesNoArgument<Refused...> && (!ArmsHoldNoLinearValue<OnSome, OnNone>) && DroppablePayload<T>
    void with_mut(OnSome&& on_some, OnNone&& on_none) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class OnSome, class OnNone, class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires NamesNoArgument<Refused...> && (!ArmsStoreNoBorrowOutside<OnSome, OnNone>)
                  && ArmsHoldNoLinearValue<OnSome, OnNone> && DroppablePayload<T>
    void with_mut(OnSome&& on_some, OnNone&& on_none) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    template <class OnSome, class OnNone>
    void with_mut(OnSome&& on_some, OnNone&& on_none) && =
        delete("a frame door of a temporary Option writes a payload that the full expression ends: name the Option");

    // The loop `for (T const& value : option)` makes one turn when the
    // Option holds a value, and no turn when it is empty.  The loop reads
    // the payload, also of an Option that is not const.  The frame door
    // with_mut writes the payload in place (foundation/core/Frame.h).  A
    // cursor of a temporary Option would point into an object that the full
    // expression ends, so the overloads for an rvalue are deleted.  A loop
    // over a temporary binds it to a reference first, and calls these
    // overloads on that lvalue.
    //
    // The door begin() carries the annotation borrow_match, so the rule
    // borrow-match reads the body of the loop as an arm, and it refuses a
    // write of this Option in the body (the loop of the rule).  A cursor
    // counts no lend, so only a niche or a plain Option has the loop.  Those
    // two forms own nothing, and their borrow match counts no lend either.
    [[= ::foundation::linear::borrow_match{}]] [[nodiscard]] constexpr OptionCursor<T const> begin() const& noexcept
        requires detail::OwnsNoPayloadStorage<T>
    {
        return OptionCursor<T const>{slot_.holds_() ? &slot_.payload_() : nullptr};
    }
    [[nodiscard]] constexpr OptionCursor<T const> end() const& noexcept
        requires detail::OwnsNoPayloadStorage<T>
    {
        return OptionCursor<T const>{nullptr};
    }

    // An emptied Option holds an owner, and a cursor names it past each read
    // of the state.  A write that releases the storage of the owner in the
    // body would then go unseen by the cursor, so an emptied Option has no
    // loop either, and its payload reads through the match.
    void begin() const&
        requires(detail::option_form_of<T> == detail::OptionForm::emptied)
    = delete("a loop over an Option of an owner names the owner past each read of its state, and a write that "
             "releases its storage in the body goes unseen: read the payload with match, is_some_and or is_none_or");
    void end() const&
        requires(detail::option_form_of<T> == detail::OptionForm::emptied)
    = delete("a loop over an Option of an owner names the owner past each read of its state, and a write that "
             "releases its storage in the body goes unseen: read the payload with match, is_some_and or is_none_or");

    // An owning Option counts each lend of its payload (the lend count), and
    // a cursor counts none.  A loop would then lend the payload while a write
    // in a callee of the body ends it, with no check in any build.  So an
    // owning Option has no loop: the borrow match, is_some_and, is_none_or
    // and with_mut read its payload and count the lend.
    void begin() const&
        requires(detail::option_form_of<T> == detail::OptionForm::owning)
    = delete("a loop over an owning Option counts no lend of its payload, and a write that ends the payload in the "
             "body goes unseen: read the payload with match, is_some_and or is_none_or");
    void end() const&
        requires(detail::option_form_of<T> == detail::OptionForm::owning)
    = delete("a loop over an owning Option counts no lend of its payload, and a write that ends the payload in the "
             "body goes unseen: read the payload with match, is_some_and or is_none_or");

    void begin() && = delete("a cursor of a temporary Option points into an object that the full expression ends");
    void end() && = delete("a cursor of a temporary Option points into an object that the full expression ends");
    void begin() const&& = delete("a cursor of a temporary Option points into an object that the full expression ends");
    void end() const&& = delete("a cursor of a temporary Option points into an object that the full expression ends");

    // Two Options of one type are equal when both are empty, or when both
    // hold equal payloads.  A payload is read only when both hold one, and
    // equal of the Protocol family compares the payloads.  The cost is one
    // test of each state and one compare of the payloads.  The niche form of
    // a payload whose equal is the identity of its bytes compares the bytes
    // of the two slots, outside a constant evaluation (same_bytes_ of the
    // niche slot gives the basis), so an Option of a word is one compare.
    [[nodiscard]] friend constexpr bool operator==(Option const& left, Option const& right) noexcept
        requires Equatable<T>
    {
        if constexpr (detail::option_form_of<T> == detail::OptionForm::niche && EqualsByBytes<T>) {
            if !consteval {
                return left.slot_.same_bytes_(right.slot_);
            }
        }
        return left.slot_.same_state_(right.slot_)
            && (!left.slot_.holds_() || ::foundation::core::equal(left.slot_.payload_(), right.slot_.payload_()));
    }

    // Each other operand, such as none, a payload, or an Option of a
    // different payload type, binds to this overload, so no implicit
    // constructor makes a compare of two types.
    template <class Other>
        requires(!std::same_as<Other, Option>)
    friend bool operator==(Option const&, Other const&) =
        delete("an Option compares only with an Option of its own payload type: test is_some() or is_none(), or match");
};

// A full Option of the type of the value, with no conversion:
// `return some(slot);` gives an Option<SlotId> for a SlotId.
template <class V>
    requires ChoicePayload<std::remove_cvref_t<V>> && std::constructible_from<std::remove_cvref_t<V>, V&&>
[[nodiscard]] constexpr Option<std::remove_cvref_t<V>>
some(V&& value) noexcept(std::is_nothrow_constructible_v<std::remove_cvref_t<V>, V&&>) {
    return Option<std::remove_cvref_t<V>>::some(static_cast<V&&>(value));
}

namespace detail {

// The dispatch tag of the constructor that moves the active alternative of
// a different storage.
struct MoveActive final {
    explicit constexpr MoveActive() noexcept = default;
};

// The dispatch tag of the constructor that builds no alternative.  The slot
// that holds the storage builds one alternative in place in the body of its
// own constructor.
struct NoAlternativeYet final {
    explicit constexpr NoAlternativeYet() noexcept = default;
};

// The storage of a sum: one alternative alive at a time.  The union nests
// the alternatives after the first one, so each alternative is a direct
// member of the union at its depth, and a constant evaluation can follow the
// active member.  The destructor is trivial when each alternative is
// trivially destructible.  Else it does nothing, and the slot destroys the
// active alternative.  Complexity: the depth of the nest, and each walk of
// an index, are linear in the number of alternatives.  The alternatives are
// private, and only alternative_of_ reads one.  The tag of the slot names the
// active member, so the union carries the mark closed_tag, and the quarantine
// plugin reads a member of it as no copy of bytes.  The constructor of the
// alternative at an index exists only for an index below the count of the
// alternatives (the doors of the tag).
template <class... Ts>
union Alternatives;

// The alternative at an index of a storage.
template <std::size_t Index, class Storage>
[[nodiscard]] constexpr auto& alternative_of_(Storage& storage) noexcept;

template <class Last>
union[[= ::foundation::core::closed_tag{}]] Alternatives<Last> {
private:
    Last head_;

    template <std::size_t Index, class Storage>
    friend constexpr auto& alternative_of_(Storage& storage) noexcept;

public:
    // The key of a whole move goes on to an owner that ends with its holder
    // (foundation/core/WholeMove.h).
    template <class U, class... Key>
    constexpr Alternatives(AlternativeAt<0>, U&& value,
                           Key const&... key) noexcept(std::is_nothrow_constructible_v<Last, U&&, Key const&...>)
        : head_(static_cast<U&&>(value), key...) {}

    // No member is active until the body builds the alternative of the
    // index, so the active member of the source tells which member to build.
    constexpr Alternatives(MoveActive, std::size_t index, Alternatives& source) noexcept { move_in_(index, source); }

    constexpr explicit Alternatives(NoAlternativeYet) noexcept {}

    constexpr ~Alternatives()
        requires std::is_trivially_destructible_v<Last>
    = default;
    constexpr ~Alternatives() {}

    constexpr void destroy_(std::size_t) noexcept { head_.~Last(); }

    // Build the alternative of the index from the same alternative of the
    // source.  No member is active before the call: the constructor calls it
    // first, and an assignment calls it after destroy_.  A body that moves
    // storage: the move of the sum that owns the source gives it up.
    [[= ::foundation::linear::moves_own_storage{}]] constexpr void move_in_(std::size_t,
                                                                            Alternatives& source) noexcept {
        ::new(static_cast<void*>(&head_)) Last(static_cast<Last&&>(source.head_));
    }
};

template <class Head, class Next, class... Rest>
union[[= ::foundation::core::closed_tag{}]] Alternatives<Head, Next, Rest...> {
private:
    Head head_;
    Alternatives<Next, Rest...> tail_;

    template <std::size_t Index, class Storage>
    friend constexpr auto& alternative_of_(Storage& storage) noexcept;

public:
    // Each of the two gives a key on, as the constructor of the last union.
    template <class U, class... Key>
    constexpr Alternatives(AlternativeAt<0>, U&& value,
                           Key const&... key) noexcept(std::is_nothrow_constructible_v<Head, U&&, Key const&...>)
        : head_(static_cast<U&&>(value), key...) {}

    template <std::size_t Index, class U, class... Key>
        requires(Index > 0 && Index < 2 + sizeof...(Rest))
    constexpr Alternatives(AlternativeAt<Index>, U&& value, Key const&... key) noexcept(
        std::is_nothrow_constructible_v<Alternatives<Next, Rest...>, AlternativeAt<Index - 1>, U&&, Key const&...>)
        : tail_(AlternativeAt<Index - 1>{}, static_cast<U&&>(value), key...) {}

    constexpr Alternatives(MoveActive, std::size_t index, Alternatives& source) noexcept { move_in_(index, source); }

    constexpr explicit Alternatives(NoAlternativeYet) noexcept {}

    constexpr ~Alternatives()
        requires(std::is_trivially_destructible_v<Head>
                 && std::is_trivially_destructible_v<Alternatives<Next, Rest...>>)
    = default;
    constexpr ~Alternatives() {}

    constexpr void destroy_(std::size_t index) noexcept {
        if (index == 0) {
            head_.~Head();
        } else {
            tail_.destroy_(index - 1);
        }
    }

    // Build the alternative of the index from the same alternative of the
    // source.  The tail is a union of its own, so a new tail starts its
    // lifetime, and its constructor builds the alternative inside it.  A body
    // that moves storage: the move of the sum that owns the source gives it up.
    [[= ::foundation::linear::moves_own_storage{}]] constexpr void move_in_(std::size_t index,
                                                                            Alternatives& source) noexcept {
        if (index == 0) {
            ::new(static_cast<void*>(&head_)) Head(static_cast<Head&&>(source.head_));
        } else {
            ::new(static_cast<void*>(&tail_)) Alternatives<Next, Rest...>(MoveActive{}, index - 1, source.tail_);
        }
    }
};

template <std::size_t Index, class Storage>
[[nodiscard]] constexpr auto& alternative_of_(Storage& storage) noexcept {
    if constexpr (Index == 0) {
        return storage.head_;
    } else {
        return detail::alternative_of_<Index - 1>(storage.tail_);
    }
}

// A sum is plain when each alternative is plain.  A linear alternative takes
// the owning slot, also when its bytes are trivially copyable, so a move
// never leaves a second copy of it.
template <class... Ts>
inline constexpr bool is_plain_sum_v = (PlainPayload<Ts> && ...);

// The unsigned word of a width in bytes.
template <std::size_t Width>
struct WordOf;

template <>
struct WordOf<1> {
    using type = unsigned char;
};

template <>
struct WordOf<2> {
    using type = unsigned short;
};

template <>
struct WordOf<4> {
    using type = unsigned int;
};

template <>
struct WordOf<8> {
    using type = unsigned long long;
};

// Count zero words.  The words are members and not an array, because
// -fstack-protector-strong puts a canary on each frame that holds an array,
// and a sum with a canary stays in memory and not in registers.  The words
// make a balanced tree of two halves, so the depth of the instantiation is
// the binary logarithm of Count, and a large storage stays below the
// template depth limit of the compiler.  Complexity: at most two
// instantiations for each level of the tree, O(log Count).  The words name the
// bytes after a shorter alternative (fills_union).
template <class Word, std::size_t Count>
struct[[= ::foundation::core::fills_union{}]] ZeroWords {
    ZeroWords<Word, Count / 2> low_{};
    ZeroWords<Word, Count - Count / 2> high_{};
};

template <class Word>
struct[[= ::foundation::core::fills_union{}]] ZeroWords<Word, 1> {
    Word first_ = 0;
};

// Tail of a tag
//   An owning slot puts its tag (the flag of an owning Option) and its lend
//   count after the storage.  The alignment of the storage then leaves bytes
//   up to the end of the slot, the tail of the tag.  Each slot names these
//   bytes, and each constructor writes them as zero.  So the slot holds no
//   padding byte, and a sum of a payload with no padding byte has none (the
//   rule padded-list counts a padding byte of each element of a long list).
//   The owning Option names them as TailBytes, its last member.  The owning
//   sum puts its parts over zero words (SumSlotOf), because its move copies
//   the tag, and GCC folds zero words under a copied byte into one store but
//   not a zero tail after it.
//
//   TailBytes holds bytes, so its alignment is one, and it starts right after
//   the lend count.  A count below eight is one class of bytes, and a larger
//   count is a tree of two halves, as ZeroWords is.  GCC merges the zero
//   bytes into wide stores.  The parts are private, so TailBytes is no
//   aggregate, and a slot builds it with its default constructor and no
//   braced list.  A braced list of an aggregate in the default constructor of
//   an owning Option made the rule must-consume read a default Option of a
//   linear payload as one that can be full.
template <std::size_t Count>
class TailBytes {
    TailBytes<Count / 2> low_{};
    TailBytes<Count - Count / 2> high_{};
};

template <>
class TailBytes<0> {};

template <>
class TailBytes<1> {
    unsigned char first_ = 0;
};

template <>
class TailBytes<2> {
    unsigned char first_ = 0;
    unsigned char second_ = 0;
};

template <>
class TailBytes<3> {
    unsigned char first_ = 0;
    unsigned char second_ = 0;
    unsigned char third_ = 0;
};

template <>
class TailBytes<4> {
    unsigned char first_ = 0;
    unsigned char second_ = 0;
    unsigned char third_ = 0;
    unsigned char fourth_ = 0;
};

template <>
class TailBytes<5> {
    unsigned char first_ = 0;
    unsigned char second_ = 0;
    unsigned char third_ = 0;
    unsigned char fourth_ = 0;
    unsigned char fifth_ = 0;
};

template <>
class TailBytes<6> {
    unsigned char first_ = 0;
    unsigned char second_ = 0;
    unsigned char third_ = 0;
    unsigned char fourth_ = 0;
    unsigned char fifth_ = 0;
    unsigned char sixth_ = 0;
};

template <>
class TailBytes<7> {
    unsigned char first_ = 0;
    unsigned char second_ = 0;
    unsigned char third_ = 0;
    unsigned char fourth_ = 0;
    unsigned char fifth_ = 0;
    unsigned char sixth_ = 0;
    unsigned char seventh_ = 0;
};

// The count of the tail bytes after Head bytes in a slot of the alignment
// Align: the bytes up to the next multiple of Align.
[[nodiscard]] consteval std::size_t tail_count_of_(std::size_t head, std::size_t align) noexcept {
    return (align - head % align) % align;
}

// How an alternative of a plain sum fills the bytes of the storage that its
// value does not hold (SumSlotOf tells which).
enum class ZeroFill : unsigned char {
    // The alternative writes no byte after its value.
    none,
    // An empty alternative writes zero words over the full storage.
    storage,
    // An alternative that is smaller than the storage writes zero words over
    // the full storage, and then starts its value over the first bytes.
    under,
};

// An alternative of a plain sum.  An empty alternative, such as the empty
// marker of an Option or the Unit of a Result, has no value bytes.  Fill
// tells how the alternative writes the storage bytes that its value does not
// hold, so a copy of the sum reads no byte that no constructor wrote
// (SumSlotOf tells when).  Width is the alignment of the storage, at most eight bytes.
// Only the slot of a plain sum reads the value.  The slot of an owning sum
// holds its tag in the same form (the tail of a tag).
template <class T, std::size_t Size, std::size_t Width, ZeroFill Fill>
class PlainAlternative {
    T value_;

    template <bool IsPlain, class... Ts>
    friend class SumSlotOf;

public:
    template <class U>
    constexpr explicit PlainAlternative(U&& from) noexcept(std::is_nothrow_constructible_v<T, U&&>)
        : value_(static_cast<U&&>(from)) {}
};

template <class T, std::size_t Size, std::size_t Width>
class PlainAlternative<T, Size, Width, ZeroFill::storage> {
    [[no_unique_address]] T value_;
    ZeroWords<typename WordOf<Width>::type, Size / Width> zero_{};

    template <bool IsPlain, class... Ts>
    friend class SumSlotOf;

public:
    template <class U>
    constexpr explicit PlainAlternative(U&& from) noexcept(std::is_nothrow_constructible_v<T, U&&>)
        : value_(static_cast<U&&>(from)) {}
};

// The zero words and the value share the bytes of the alternative.  The
// constructor writes the zero words over the full storage first, and then
// starts the value over the first bytes.  The value is the active member, and
// the bytes after it keep the zero words.  So a copy of the sum reads a
// written byte at each offset.  A member after the value would make GCC cut
// the storage into two scalars, and each other alternative would then split
// and rebuild its word.  With the zero words under the value, the storage
// stays one scalar, and GCC folds the zero words into the move of the value.
// No code writes the zero words after the constructor, so the union names its
// active member as the tag of a sum does, and it carries the mark closed_tag.
template <class T, std::size_t Size, std::size_t Width>
class PlainAlternative<T, Size, Width, ZeroFill::under> {
    static_assert(sizeof(T) < Size, "a value under zero words is smaller than the storage");

    union[[= ::foundation::core::closed_tag{}]] {
        ZeroWords<typename WordOf<Width>::type, Size / Width> zero_;
        T value_;
    };

    template <bool IsPlain, class... Ts>
    friend class SumSlotOf;

public:
    template <class U>
    constexpr explicit PlainAlternative(U&& from) noexcept(std::is_nothrow_constructible_v<T, U&&>) : zero_{} {
        ::new(static_cast<void*>(&value_)) T(static_cast<U&&>(from));
    }
};

// The fill of an alternative in a storage of Size bytes.  Only a sum of at
// most 16 bytes fills (SumSlotOf tells why).
template <class T, std::size_t Size, bool IsRegisterPair>
[[nodiscard]] consteval ZeroFill zero_fill_of_() noexcept {
    if constexpr (!IsRegisterPair) {
        return ZeroFill::none;
    } else if constexpr (std::is_empty_v<T>) {
        return ZeroFill::storage;
    } else if constexpr (sizeof(T) == Size) {
        return ZeroFill::none;
    } else {
        return ZeroFill::under;
    }
}

template <class T, class E>
class ResultSlot;

// The door of each reader of a sum slot, and the key of the reads of the
// slot: the tag and an alternative.  SumDoor is the one friend of the key,
// and the storage of Option, Result and OneOf calls the door.  OneOf.h
// defines OneOf, so no friend of the slot names it, and a unit that defines
// a different OneOf gets no read of a slot.  The door and the key hold no
// template, so no explicit specialization of a template reaches the key.
struct SumDoor;

class [[nodiscard]] SumKey final {
    friend struct SumDoor;

    constexpr SumKey() noexcept {}
    constexpr SumKey(SumKey const&) noexcept {}

public:
    SumKey& operator=(SumKey const&) = delete("a key of a sum slot lives for one read");
};

struct SumDoor {
    [[nodiscard]] static constexpr SumKey key() noexcept { return SumKey{}; }
};

// The slot of a plain sum: the storage and the tag of TaggedCells.  The tag
// is the index of the active alternative.  The storage keeps the size and
// the alignment of the union of the bare alternatives.
//
// The copy, the move and the end of the slot are those of its bytes, because
// each alternative has that shape.  So the ABI passes a slot of at most 16
// bytes in registers.  When each alternative assigns its bytes, the slot
// keeps the trivial assignment, and the slot is trivially copyable.  A sealed
// alternative has a user-provided assignment, and the union then has none.
// So the slot builds its cells again from a copy of the source, which is a
// copy of the bytes.  The slot is then not trivially copyable, and
// std::bit_cast builds no sum that holds a sealed alternative.
//
// The ABI of x86_64 and of aarch64 gives a sum of at most 16 bytes back in
// two registers.  GCC can then read each byte of the storage into a register,
// also when the active alternative is empty or smaller than the storage.
// -Wmaybe-uninitialized then reports a byte that no constructor wrote, for
// example the bytes after the error of two bytes in a Result of a value of
// eight bytes.  So each alternative of such a sum writes zero words over the
// storage bytes that its value does not hold (PlainAlternative).  In a
// register, such a zero is usually the zero extension of the move of the
// value.  A larger sum goes through memory, and GCC gives no such report for
// it.  Its alternatives write no byte after the value, so a clear of an
// Option of a large payload writes only its tag, as the reset of
// std::optional does.
template <class... Ts>
class SumSlotOf<true, Ts...> {
    static constexpr std::size_t storage_size_ = sizeof(Alternatives<Ts...>);
    static constexpr std::size_t word_width_ = alignof(Alternatives<Ts...>) < 8 ? alignof(Alternatives<Ts...>) : 8;
    using TagWord = std::conditional_t<word_width_ == 8, unsigned long long, unsigned char>;
    static constexpr bool is_register_pair_ = sizeof(TaggedCells<Alternatives<Ts...>, TagWord>) <= 16;
    using Storage = Alternatives<
        PlainAlternative<Ts, storage_size_, word_width_, zero_fill_of_<Ts, storage_size_, is_register_pair_>()>...>;
    static_assert(sizeof(Storage) == storage_size_ && alignof(Storage) == alignof(Alternatives<Ts...>),
                  "the zero words of an empty alternative do not change the storage");

    TaggedCells<Storage, TagWord> cells_;

public:
    // The tag and the alternative at Index, with the key that only SumDoor
    // builds.  The key is empty and comes by value, so a read keeps no key on
    // the stack.  The tag names an alternative (the oracle of the tag).
    [[nodiscard]] constexpr std::size_t index_(SumKey /*key*/) const noexcept {
        std::size_t const tag = cells_.tag_;
        CRUCIBLE_ORACLE(OracleKind::forged_tag, tag < sizeof...(Ts));
        [[assume(tag < sizeof...(Ts))]];
        return tag;
    }
    [[nodiscard]] constexpr NoLendCount::Lend lend_(SumKey /*key*/) const noexcept { return NoLendCount::lend(); }
    // A plain sum holds no linear alternative (the end of a linear
    // alternative).
    constexpr void spend_(SumKey /*key*/) noexcept {}
    template <std::size_t Index>
    [[nodiscard]] constexpr auto& alternative_(SumKey /*key*/) noexcept {
        return detail::alternative_of_<Index>(cells_.storage_).value_;
    }
    template <std::size_t Index>
    [[nodiscard]] constexpr auto const& alternative_(SumKey /*key*/) const noexcept {
        return detail::alternative_of_<Index>(cells_.storage_).value_;
    }

    template <std::size_t Index, class U>
        requires std::is_constructible_v<Storage, AlternativeAt<Index>, U&&>
    constexpr SumSlotOf(AlternativeAt<Index> at,
                        U&& value) noexcept(std::is_nothrow_constructible_v<Storage, AlternativeAt<Index>, U&&>)
        : cells_{at, static_cast<U&&>(value)} {}

    constexpr SumSlotOf(SumSlotOf const&) noexcept = default;
    constexpr SumSlotOf(SumSlotOf&&) noexcept = default;
    constexpr SumSlotOf& operator=(SumSlotOf const&) noexcept
        requires(std::is_trivially_copy_assignable_v<Ts> && ...)
    = default;
    constexpr SumSlotOf& operator=(SumSlotOf&&) noexcept
        requires(std::is_trivially_move_assignable_v<Ts> && ...)
    = default;

    // The assignment of a slot with a sealed alternative.  The copy of the
    // source comes first, so a self assignment reads no cell that the new
    // cells replace.  An rvalue binds here too, because a move of the bytes
    // is their copy.  The walk of AssignRunsCode (foundation/core/Owner.h)
    // reads this written assignment as code, although it runs no code of a
    // caller.  So a sum of a sealed alternative keeps the guard of an assign
    // event, such as the compare of the count of a FixedList: a cost, and no
    // wrong verdict.  A statement for this slot would be one more mark that
    // the walk trusts.
    constexpr SumSlotOf& operator=(SumSlotOf const& other) noexcept
        requires(!(std::is_trivially_copy_assignable_v<Ts> && ...) && (std::is_nothrow_copy_assignable_v<Ts> && ...)
                 && (std::is_trivially_copy_constructible_v<Ts> && ...))
    {
        TaggedCells<Storage, TagWord> const copied{other.cells_};
        ::new(static_cast<void*>(&cells_)) TaggedCells<Storage, TagWord>(copied);
        return *this;
    }

    ~SumSlotOf() = default;
};

// The parts of an owning sum after its storage: the tag, the lend count, and
// the spent mark, which holds a byte only in a test build.  The parts hold
// the tag, so they carry the mark closed_tag.  One class serves each sum of
// one spent mark, so a sum adds no class of its own.
template <class SpentMark>
struct[[= ::foundation::core::closed_tag{}]] OwningTagParts {
    unsigned char tag_ = must_be_given<SpentMark, unsigned char>();
    mutable SumLends lends_{};
    [[no_unique_address]] SpentMark is_spent_{false};
};

// The slot of a sum with an alternative that owns something.  The slot is
// move-only.  A move builds the active alternative from the active
// alternative of the source, and the source keeps its moved-from
// alternative, which its destructor ends.  A borrow of the source then
// stays a borrow of a live object.  A move assignment drops the alternative
// that the slot holds, so a sum with a linear alternative has none.  The tag
// names one alternative, so the slot carries the mark closed_tag.  The slot
// counts its lends (the lend count), and a moved slot starts with none.
//
// The end of a sum ends its alternative.  The tag names one alternative in each
// state, so no state tells that it ended.  The end of the sum is the end of its
// scope, and the kind stale-borrow of the rule view-escape refuses a later use by
// name.  Only the code of the alternative can come in between (the code of an
// element of foundation/core/Owner.h), and a read of the sum by it through a second
// name reads an alternative that ends.  An Option of the sum is empty there.
template <class... Ts>
class[[= ::foundation::core::closed_tag{}]] SumSlotOf<false, Ts...> {
    static constexpr bool has_linear_alternative_ = (!DroppablePayload<Ts> || ...);

    // True when the alternative at index is linear.  Complexity: linear in
    // the alternatives, at compile time for a constant index.
    [[nodiscard]] static constexpr bool is_linear_at_(std::size_t index) noexcept {
        std::size_t position = 0;
        bool is_linear = false;
        ((is_linear = is_linear || (position == index && !DroppablePayload<Ts>), ++position), ...);
        return is_linear;
    }

    using SpentMark = OracleCell<bool, has_linear_alternative_>;

    using TagParts = OwningTagParts<SpentMark>;
    static_assert(alignof(TagParts) == 1, "the parts after the storage of an owning sum are bytes");

    // The row of the tag: the parts, and the bytes after them up to the end
    // of the alignment of the storage (the tail of a tag).
    static constexpr std::size_t row_width_ = alignof(Alternatives<Ts...>) < 8 ? alignof(Alternatives<Ts...>) : 8;
    static constexpr std::size_t row_size_ =
        sizeof(TagParts) + tail_count_of_(sizeof(TagParts), alignof(Alternatives<Ts...>));
    // The row holds the parts as an alternative under zero words
    // (PlainAlternative): each constructor writes the zero words over the row
    // first, and then starts the parts over the first bytes.  The parts are
    // the active member, and the bytes after them keep the zero words.  GCC
    // then folds the zero words into the store of the tag, also for a tag that
    // a move copies.  A row with no tail holds the parts alone.
    using Row = PlainAlternative<TagParts, row_size_, row_width_, zero_fill_of_<TagParts, row_size_, true>()>;

    Alternatives<Ts...> storage_;
    Row row_;

    // Ends the alternative, and moves the alternative of other into its place.
    constexpr void replace_(SumSlotOf& other) noexcept {
        storage_.destroy_(row_.value_.tag_);
        storage_.move_in_(other.row_.value_.tag_, other.storage_);
        row_.value_.tag_ = other.row_.value_.tag_;
    }

public:
    // The tag and the alternative at Index, with the key that only SumDoor
    // builds.  The key is empty and comes by value, so a read keeps no key on
    // the stack.  The tag names an alternative (the oracle of the tag).
    [[nodiscard]] constexpr std::size_t index_(SumKey /*key*/) const noexcept {
        std::size_t const tag = row_.value_.tag_;
        CRUCIBLE_ORACLE(OracleKind::forged_tag, tag < sizeof...(Ts));
        [[assume(tag < sizeof...(Ts))]];
        return tag;
    }
    [[nodiscard]] constexpr SumLends::Lend lend_(SumKey /*key*/) const noexcept { return row_.value_.lends_.lend(); }
    // A consumer takes the sum (the end of a linear alternative).
    constexpr void spend_(SumKey /*key*/) noexcept {
        row_.value_.is_spent_.write([](bool& is_spent) noexcept { is_spent = true; });
    }
    template <std::size_t Index>
    [[nodiscard]] constexpr auto& alternative_(SumKey /*key*/) noexcept {
        return detail::alternative_of_<Index>(storage_);
    }
    template <std::size_t Index>
    [[nodiscard]] constexpr auto const& alternative_(SumKey /*key*/) const noexcept {
        return detail::alternative_of_<Index>(storage_);
    }

    template <std::size_t Index, class U>
        requires std::is_constructible_v<Alternatives<Ts...>, AlternativeAt<Index>, U&&>
    constexpr SumSlotOf(AlternativeAt<Index> at, U&& value) noexcept(
        std::is_nothrow_constructible_v<Alternatives<Ts...>, AlternativeAt<Index>, U&&>)
        : storage_(at, static_cast<U&&>(value)), row_(static_cast<unsigned char>(Index)) {}

    // The source keeps its moved-from alternative, which owes nothing.  The
    // parts of the row come as a value, so the read of the tag of the source
    // comes before the store of the zero words, and the two stores fold.
    constexpr SumSlotOf(SumSlotOf&& other) noexcept
        : storage_(MoveActive{}, other.row_.value_.tag_, other.storage_), row_(TagParts{other.row_.value_.tag_}) {
        other.row_.value_.is_spent_.write([](bool& is_spent) noexcept { is_spent = true; });
    }

    // The source moves to a local first, because it can live inside the
    // alternative that this slot holds, and the end of that alternative
    // would end the source.  A self assignment then moves the alternative
    // out and back, with no test of the address.  The cost is two moves and
    // two ends of an alternative.
    //
    // A sum has no state in which it names no alternative, so no code of a
    // caller runs between the end of the old alternative and the start of the
    // new one (the code of an element of foundation/core/Owner.h).  An
    // alternative of an assigned sum moves with no such code (MoveRunsCode).
    // The old alternative moves to a local too, and its end, which can run such
    // code (EndRunsCode), comes after the last step of the assignment.
    constexpr SumSlotOf& operator=(SumSlotOf&& other) noexcept
        requires(DroppablePayload<Ts> && ...) && (!MoveRunsCode<Ts> && ...)
    {
        SumSlotOf taken(static_cast<SumSlotOf&&>(other));
        row_.value_.lends_.template refuse_while_lent<detail::report_lent_write_>();
        if constexpr ((EndRunsCode<Ts> || ...)) {
            SumSlotOf const held(static_cast<SumSlotOf&&>(*this));
            replace_(taken);
        } else {
            replace_(taken);
        }
        return *this;
    }

    SumSlotOf& operator=(SumSlotOf&&)
        requires(DroppablePayload<Ts> && ...) && (MoveRunsCode<Ts> || ...)
    = delete(
        "an assignment of a sum ends the old alternative before the new one starts, and the move of an alternative "
        "can run code that reads the sum between the two: build a new sum, or hold the sum in an Option, whose "
        "assignment leaves it empty between the two");

    SumSlotOf& operator=(SumSlotOf&&)
        requires(!(DroppablePayload<Ts> && ...))
    = delete("an assignment drops the alternative that the sum holds, and a linear alternative must not be dropped: "
             "build a new sum instead");

    SumSlotOf(SumSlotOf const&) = delete("an owning sum is move-only: a copy would duplicate what an alternative owns");
    SumSlotOf& operator=(SumSlotOf const&) = delete("an owning sum is move-only");

    constexpr ~SumSlotOf() {
        static_assert(sizeof(SumSlotOf) == sizeof(Alternatives<Ts...>) + row_size_,
                      "the row of the tag of an owning sum fills the slot up to its end");
        row_.value_.lends_.template refuse_while_lent<detail::report_lent_write_>();
        static constexpr Site here{};
        row_.value_.is_spent_.require(
            [this](bool is_spent) noexcept { return is_spent || !is_linear_at_(row_.value_.tag_); },
            OracleKind::owed_alternative_end, here);
        storage_.destroy_(row_.value_.tag_);
    }
};

// The one slot of the sums of the family.
template <class... Ts>
using SumSlot = SumSlotOf<is_plain_sum_v<Ts...>, Ts...>;

// Doors of the tag
//   The tag of a sum names an alternative in each state, and the doors of
//   its slot hold that fact.  A constructor of a slot takes the index of an
//   alternative as a template argument and writes that index, and the storage
//   has a constructor only for the index of an alternative.  A copy, a move
//   and an assignment of a slot copy a tag that a constructor wrote.  No
//   other member of a slot writes the tag.  So each tag names an alternative,
//   and it names the active member of the storage.  The check file of this
//   header counts the doors of each slot through reflection, and it runs each
//   door of Option, Result and OneOf in a constant evaluation, which refuses
//   a read of a member that is not active.
//
//   Only a copy of bytes can write a different tag, and each byte route into
//   a sum is refused at compile time: the rule forged-tag of the quarantine
//   plugin refuses a bit copy, a copy of bytes, a view of bytes and a union
//   member, the Scalar family refuses a decode and a bit_cast into a sum, and
//   the checked lifetime start of foundation/Lifetime.h refuses a sum over
//   bytes.  Bytes from outside the program become a sum only through a decode
//   of its parts and a constructor of the sum.  So a read of the tag tests
//   nothing in a Release build (the oracle of the tag).

// A plain Option is the plain sum of the empty marker and the payload.  The
// tag is 0 for no value and 1 for a value, as the tag of a Result is.  The
// special members are implicit and trivial.  The tag is the state (the doors
// of the tag), so a read of the state is one test of the tag.
template <class T>
class OptionSlot<T, OptionForm::plain> {
    SumSlot<NoPayload, T> sum_{AlternativeAt<0>{}, NoPayload{}};

    template <OptionPayload U>
    friend class ::foundation::core::Option;

    [[nodiscard]] constexpr bool holds_() const noexcept { return sum_.index_(SumDoor::key()) != 0; }
    [[nodiscard]] constexpr NoLendCount::Lend lend_() const noexcept { return NoLendCount::lend(); }
    constexpr void expect_value_(Fmt<> why) const noexcept {
        if (!holds_()) [[unlikely]] {
            fatal(why);
        }
    }
    // The tag is the state, so one compare of the two tags tests the two
    // states, and no bool of a state is built for the compare.
    [[nodiscard]] constexpr bool same_state_(OptionSlot const& other) const noexcept {
        return sum_.index_(SumDoor::key()) == other.sum_.index_(SumDoor::key());
    }
    // A storage door: the payload is an alternative of the sum of the slot, which its Option owns.
    [[= ::foundation::linear::moves_own_storage{}]] [[nodiscard]] constexpr T& payload_() noexcept {
        return sum_.template alternative_<1>(SumDoor::key());
    }
    [[nodiscard]] constexpr T const& payload_() const noexcept { return sum_.template alternative_<1>(SumDoor::key()); }

    // A payload with no assignment, such as a closure or a class with a const
    // member, gives a slot with no assignment.  The empty marker or the next
    // payload then starts in place over the slot: each part of a plain sum
    // ends with no action, so the old slot holds nothing to end.
    static constexpr bool assigns_slot_ = std::is_move_assignable_v<SumSlot<NoPayload, T>>;

    constexpr void require_empty_() const noexcept {
        if (holds_()) [[unlikely]] {
            detail::report_full_fill_();
        }
    }
    // The payload of a full slot for the one move out of it, which the caller
    // makes before it calls end_take_.
    // A storage door: the payload is an alternative of the sum of the slot, which its Option owns.
    [[= ::foundation::linear::moves_own_storage{}]] [[nodiscard]] constexpr T&& begin_take_() noexcept {
        return static_cast<T&&>(payload_());
    }
    constexpr void end_take_() noexcept {
        if constexpr (assigns_slot_) {
            sum_ = SumSlot<NoPayload, T>{AlternativeAt<0>{}, NoPayload{}};
        } else {
            ::new(static_cast<void*>(&sum_)) SumSlot<NoPayload, T>{AlternativeAt<0>{}, NoPayload{}};
        }
    }

    // Builds the payload of an empty slot: the cells of the payload and the
    // tag 1, as the constructor of a full slot writes them.
    template <class U>
    constexpr void fill_(U&& value) noexcept(std::is_nothrow_constructible_v<T, U&&>) {
        if constexpr (assigns_slot_) {
            sum_ = SumSlot<NoPayload, T>{AlternativeAt<1>{}, static_cast<U&&>(value)};
        } else {
            ::new(static_cast<void*>(&sum_)) SumSlot<NoPayload, T>{AlternativeAt<1>{}, static_cast<U&&>(value)};
        }
    }

public:
    constexpr OptionSlot() noexcept = default;

    template <class U>
    constexpr OptionSlot(SomeTag, U&& value) noexcept(std::is_nothrow_constructible_v<T, U&&>)
        : sum_{AlternativeAt<1>{}, static_cast<U&&>(value)} {}
};

// An owning Option holds the alternatives of the empty marker and the
// payload, a flag, its lend count, and the bytes after them (the tail of a
// tag).  A move builds the payload in the new slot, and the
// source becomes empty.  A move assignment drops the payload that the slot
// holds, so a linear payload has none.  The destructor is not trivial, so no
// lifetime start over bytes builds the slot.  The annotation states that
// fact to the checked lifetime start of foundation/Lifetime.h, which reads an
// annotation and not a destructor.  The slot counts its lends (the lend count), and a moved slot
// starts with none.
//
// Zero words of an empty slot
//   The destructor of the slot reads the payload only when the flag is set.
//   Where GCC does not fold the flag, the destructor keeps a branch that reads
//   the payload.  -Wmaybe-uninitialized does no test of the flag for a read of
//   memory, so it reports that read when no store wrote those bytes.  GCC 16
//   gave that report at -O2 and -O3 in these cases:
//     - The end of an Option of a lanes producer handle of 24 bytes, after
//       expect
//     - The end of an escaped Option of a region of 104 bytes, after expect
//       and a fence
//     - The move of a payload of 112 bytes that holds an empty owning Option.
//   The late uninit pass walks past a fence or an atomic load, but value
//   numbering does not fold the flag of an escaped Option across it.
//
//   Only a destructor that is not trivial reads the bytes of a payload.  So
//   each empty state of a slot of such a payload holds a third alternative of
//   zero words: the default slot, the move of an empty source, and the slot
//   after a clear.  The empty state then has one fixed value, as the empty
//   alternative of a small plain sum has (SumSlotOf).  The slot tells its
//   state by its flag, so the third alternative is one more empty state.  A
//   payload with a trivial destructor, such as the reservation of the trace
//   ring, keeps the empty marker, which writes no byte.
//
// Code of a payload
//   The move and the end of a payload can be code of a caller, and such code can
//   reach its Option through a static, a Ref or a guard that takes itself out of a
//   registry (the code of an element of foundation/core/Owner.h).  So the slot is
//   empty, and it holds the code lend of its count (foundation/core/LendCount.h),
//   while such code works on the payload.  A match
//   lends a full slot only, so no other door gives that state.  A read and a take
//   then find no payload.  A fill, an assignment, a move and the end of the Option
//   end the process, because the outer door works on the storage.  A payload whose
//   move and end run no code of a caller (MoveRunsCode and EndRunsCode) takes no
//   such lend.  The move of the slot runs the move of the payload and the end of
//   the moved-from payload, and the end of the slot runs the end of a live payload.
//   The move assignment runs the move and the end of the payload, and assigns no
//   payload.  So the slot states T as the type of its code (runs_code_of), and the
//   walks of MoveRunsCode, EndRunsCode and AssignRunsCode (foundation/core/Owner.h)
//   read the slot as its payload in the three events.
template <class T>
class[[= ::foundation::lifetime::no_start_over_bytes{}]] OptionSlot<T, OptionForm::owning> {
    static constexpr std::size_t word_width_ = alignof(T) < 8 ? alignof(T) : 8;
    using EndedWords = ZeroWords<typename WordOf<word_width_>::type, sizeof(T) / word_width_>;
    using Storage = Alternatives<NoPayload, T, EndedWords>;
    // The alternative of an empty slot (the zero words of an empty slot).
    static constexpr bool writes_zero_words_ = !std::is_trivially_destructible_v<T>;
    static constexpr std::size_t empty_index_ = writes_zero_words_ ? 2 : 0;
    using EmptyAlternative = std::conditional_t<writes_zero_words_, EndedWords, NoPayload>;

    // The parts before the tail: the storage, the flag and the lend count.
    static constexpr std::size_t head_size_ = sizeof(Storage) + sizeof(bool) + sizeof(SumLends);
    static constexpr std::size_t tail_count_ = tail_count_of_(head_size_, alignof(Storage));

    Storage storage_{AlternativeAt<empty_index_>{}, EmptyAlternative{}};
    bool is_engaged_ = false;
    mutable SumLends lends_{};
    // The tail of the tag.
    [[no_unique_address]] TailBytes<tail_count_> tail_{};

    // True when the move or the end of a payload can be code of a caller (the code
    // of a payload).
    static constexpr bool runs_code_ = MoveRunsCode<T> || EndRunsCode<T>;

    template <OptionPayload U>
    friend class ::foundation::core::Option;

    [[nodiscard]] constexpr bool holds_() const noexcept { return is_engaged_; }
    [[nodiscard]] constexpr SumLends::Lend lend_() const noexcept { return lends_.lend(); }
    constexpr void expect_value_(Fmt<> why) const noexcept {
        if (!is_engaged_) [[unlikely]] {
            fatal(why);
        }
    }
    constexpr void require_empty_() const noexcept {
        if (is_engaged_) [[unlikely]] {
            detail::report_full_fill_();
        }
    }
    [[nodiscard]] constexpr bool same_state_(OptionSlot const& other) const noexcept {
        return is_engaged_ == other.is_engaged_;
    }
    // A storage door: the payload is in the storage of the slot, which its Option owns.
    [[= ::foundation::linear::moves_own_storage{}]] [[nodiscard]] constexpr T& payload_() noexcept {
        return detail::alternative_of_<1>(storage_);
    }
    [[nodiscard]] constexpr T const& payload_() const noexcept { return detail::alternative_of_<1>(storage_); }
    // Builds the alternative of an empty slot in place.  The storage holds no
    // live payload, so no end is due.
    constexpr void build_empty_() noexcept {
        ::new(static_cast<void*>(&storage_)) Storage(AlternativeAt<empty_index_>{}, EmptyAlternative{});
    }

    // Starts a change of the payload of a slot that no match lends: the slot is
    // empty from here, and it holds the code lend of its count until
    // end_change_ (the code of a payload).
    constexpr void begin_change_() noexcept {
        if constexpr (runs_code_) {
            is_engaged_ = false;
            lends_.open_code_lend();
        }
    }
    // Ends the change, with the slot full or empty.
    constexpr void end_change_(bool is_full) noexcept {
        is_engaged_ = is_full;
        if constexpr (runs_code_) {
            lends_.close_code_lend();
        }
    }

    // Ends the payload object of a slot in a change, and leaves the slot empty.
    constexpr void end_payload_() noexcept {
        storage_.destroy_(1);
        build_empty_();
        end_change_(false);
    }

    constexpr void clear_() noexcept {
        lends_.refuse_while_lent<detail::report_lent_write_>();
        if (is_engaged_) {
            begin_change_();
            end_payload_();
        }
    }

    // The payload of a full slot for the one move out of it, which the caller
    // makes before it calls end_take_.
    // A storage door: the payload is in the storage of the slot, which its Option owns.
    [[= ::foundation::linear::moves_own_storage{}]] [[nodiscard]] constexpr T&& begin_take_() noexcept {
        lends_.refuse_while_lent<detail::report_lent_write_>();
        begin_change_();
        return static_cast<T&&>(payload_());
    }
    constexpr void end_take_() noexcept { end_payload_(); }

    // Builds the payload of an empty slot in place.  The storage of an empty
    // slot holds the empty marker or the zero words, and no one of them needs
    // an end.  So a new storage of the payload starts over it, as the storage
    // of the constructor of a full slot.
    template <class U>
    constexpr void fill_(U&& value) noexcept(std::is_nothrow_constructible_v<T, U&&>) {
        if constexpr (runs_code_) {
            lends_.refuse_while_lent<detail::report_lent_write_>();
        }
        begin_change_();
        ::new(static_cast<void*>(&storage_)) Storage(AlternativeAt<1>{}, static_cast<U&&>(value));
        end_change_(true);
    }

public:
    // The type of the code of the move, of the end and of the assignment of the
    // slot (the code of a payload).  The assignment moves and ends a payload and
    // assigns none.
    using runs_code_of = T;

    constexpr OptionSlot() noexcept = default;

    // A key goes on to an owner that stays with its holder (the owner that stays).
    template <class U, class... Key>
    constexpr OptionSlot(SomeTag, U&& value,
                         Key const&... key) noexcept(std::is_nothrow_constructible_v<T, U&&, Key const&...>)
        : storage_(AlternativeAt<1>{}, static_cast<U&&>(value), key...), is_engaged_{true} {}

    // The move builds one alternative in place: the payload of a full source,
    // or a new empty alternative.  Only the flag of a source tells that it is
    // empty, so the move reads no alternative of an empty source.  The slot of an
    // owner that stays has no free move (the owner that stays).
    constexpr OptionSlot(OptionSlot&& other) noexcept
        requires(!MovesWithHolder<T>)
        : storage_(NoAlternativeYet{}) {
        if (other.is_engaged_) {
            ::new(static_cast<void*>(&storage_)) Storage(AlternativeAt<1>{}, other.begin_take_());
            other.end_take_();
            is_engaged_ = true;
        } else {
            other.lends_.refuse_while_lent<detail::report_lent_write_>();
            build_empty_();
        }
    }

    // A full source moves to a local first, because it can live inside the
    // payload of this slot, and the end of that payload would end the
    // source.  A self assignment then moves the payload out and back, with
    // no test of the address.  The source is empty after the call.
    constexpr OptionSlot& operator=(OptionSlot&& other) noexcept
        requires(DroppablePayload<T> && !MovesWithHolder<T>)
    {
        if (!other.is_engaged_) {
            clear_();
            return *this;
        }
        OptionSlot taken(static_cast<OptionSlot&&>(other));
        clear_();
        begin_change_();
        storage_.move_in_(1, taken.storage_);
        end_change_(true);
        return *this;
    }

    OptionSlot& operator=(OptionSlot&&)
        requires(!DroppablePayload<T>)
    = delete("an assignment drops the payload that the Option holds, and a linear payload must not be dropped: "
             "take the payload out with take() or replace(value), or build it in an empty Option with fill(value)");

    OptionSlot(OptionSlot const&) =
        delete("an owning Option is move-only: a copy would duplicate what the payload owns");
    OptionSlot& operator=(OptionSlot const&) = delete("an owning Option is move-only");

    // End of a linear payload
    //   A linear payload leaves only through a consumer, so a full Option of
    //   a linear payload at its end would drop a value that each path must
    //   use one time.  The rule must-consume refuses such an end of a named
    //   Option, of a temporary, and of an Option that a data member, a static
    //   object or a capture holds, at compile time.  An end in the body of a
    //   door has no proof of a refusal.  So the end of a full Option of a
    //   linear payload ends the process, in each build.  An empty one holds no payload to
    //   end.  A droppable payload keeps the end of its payload.
    //
    // Place of the end
    //   The end has no mark that puts it into its caller, and it stays so, as the
    //   end of an owning sum does.  It holds the test of the lends, the test of the
    //   flag and the whole end of the payload.  For a payload such as a Box of a large
    //   object that is some hundred bytes at each place where an Option ends, and one
    //   call is the better choice.
    constexpr ~OptionSlot() {
        static_assert(sizeof(OptionSlot) == head_size_ + tail_count_,
                      "the tail of the flag of an owning Option fills the slot up to its end");
        lends_.refuse_while_lent<detail::report_lent_write_>();
        if constexpr (DroppablePayload<T>) {
            if (is_engaged_) {
                begin_change_();
                storage_.destroy_(1);
            }
        } else {
            if (is_engaged_) [[unlikely]] {
                detail::report_full_linear_end_();
            }
        }
    }
};

// The slot of a Result: SumSlot<E, T>, with the error at index 0 and the
// value at index 1.  A tag that is not zero then tells that a value is
// there, as the tag of a plain Option does, so a full Option and a Result
// of a value have one tag, and a test of the tag reads the same in each.
// The special members follow the sum, and a read of the state is one test of
// the tag, as in the plain Option (the doors of the tag).
template <class T, class E>
class ResultSlot {
    SumSlot<E, T> sum_;

    template <ChoicePayload U, ErrorValue F>
    friend class ::foundation::core::Result;

    [[nodiscard]] constexpr bool holds_() const noexcept { return sum_.index_(SumDoor::key()) != 0; }
    [[nodiscard]] constexpr auto lend_() const noexcept { return sum_.lend_(SumDoor::key()); }
    constexpr void expect_value_(Fmt<> why) const noexcept {
        if (!holds_()) [[unlikely]] {
            fatal(why);
        }
    }
    [[nodiscard]] constexpr bool same_state_(ResultSlot const& other) const noexcept {
        return sum_.index_(SumDoor::key()) == other.sum_.index_(SumDoor::key());
    }
    [[nodiscard]] constexpr T& value_() noexcept { return sum_.template alternative_<1>(SumDoor::key()); }
    [[nodiscard]] constexpr T const& value_() const noexcept { return sum_.template alternative_<1>(SumDoor::key()); }
    [[nodiscard]] constexpr E& error_() noexcept { return sum_.template alternative_<0>(SumDoor::key()); }
    [[nodiscard]] constexpr E const& error_() const noexcept { return sum_.template alternative_<0>(SumDoor::key()); }
    // The value and the error for a consumer, which takes the Result.  The
    // end of the slot then reads no linear alternative as owed (the end of
    // a linear alternative).
    // A storage door: the value is an alternative of the sum of the slot, which its Result owns.
    [[= ::foundation::linear::moves_own_storage{}]] [[nodiscard]] constexpr T&& take_value_() noexcept {
        sum_.spend_(SumDoor::key());
        return static_cast<T&&>(value_());
    }
    // A storage door: the error is an alternative of the sum of the slot, which its Result owns.
    [[= ::foundation::linear::moves_own_storage{}]] [[nodiscard]] constexpr E&& take_error_() noexcept {
        sum_.spend_(SumDoor::key());
        return static_cast<E&&>(error_());
    }

public:
    template <std::size_t Index, class U>
    constexpr ResultSlot(AlternativeAt<Index> at,
                         U&& part) noexcept(std::is_nothrow_constructible_v<SumSlot<E, T>, AlternativeAt<Index>, U&&>)
        : sum_{at, static_cast<U&&>(part)} {}
};

}  // namespace detail

// One value or one error.  The constructors take a value or an Err, so
// `return value;` and `return err(code);` give a Result.  A Result of a
// value that owns something gives the value out once: after expect(),
// value_or(), ok() or the rvalue match(), the Result holds the moved-from
// value, and the use-after-move guard refuses a second use.  The payload
// gate refuses each Err, so a value and an Err never meet in one
// conversion.  Zero bytes are a value or an error that no constructor made,
// so the annotation no_start_over_bytes refuses a lifetime start over bytes.
template <ChoicePayload T, ErrorValue E>
class [[nodiscard]][[= equal_parts{}]][[= ::foundation::linear::linear_when<HoldsLinearAlternative<T, E>>]]
                   [[= ::foundation::linear::sum{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] Result {
    detail::ResultSlot<T, E> slot_;

    // The return is a copy-initialization, so only an implicit conversion
    // builds the error.
    template <class F>
    [[nodiscard]] static constexpr E converted_error_(F&& error) noexcept {
        return static_cast<F&&>(error);
    }

public:
    // Each constructor is [[nodiscard]], so a discarded temporary of a Result
    // is a compile error.
    [[nodiscard]] constexpr Result(T value) noexcept : slot_{detail::AlternativeAt<1>{}, static_cast<T&&>(value)} {}
    [[nodiscard]] constexpr Result(Err<E> error) noexcept
        : slot_{detail::AlternativeAt<0>{}, static_cast<E&&>(error.error_)} {}

    // The error of a callee converts to the error of the caller, so
    // `return err(net_error);` and a propagated error need no match.  The
    // conversion is implicit and does not throw.
    template <ErrorValue F>
        requires ErrorConvertsTo<F, E>
    [[nodiscard]] constexpr Result(Err<F> error) noexcept
        : slot_{detail::AlternativeAt<0>{}, converted_error_<F>(static_cast<F&&>(error.error_))} {}

    template <class F>
    Result(Err<F>) = delete(
        "the error type does not convert to the error type of this Result: give E a noexcept implicit constructor "
        "from F, or convert the error with map_err");

    Result(NoValue) = delete("an empty Option has no error for a Result: write std::move(option).ok_or(error)");

    [[nodiscard]] constexpr bool is_ok() const noexcept { return slot_.holds_(); }
    [[nodiscard]] constexpr bool is_err() const noexcept { return !slot_.holds_(); }

    // The value as an Option, which is empty for an error.  The call drops
    // the error, so a linear error has no ok().
    [[nodiscard]] constexpr Option<T> ok() && noexcept
        requires DroppablePayload<E>
    {
        if (!slot_.holds_()) return Option<T>{none};
        return Option<T>::some(slot_.take_value_());
    }

    // The error as an Option, which is empty for a value.  A copy of the
    // error is the Option of a droppable error.
    [[nodiscard]] constexpr Option<E> err() const& noexcept
        requires DroppablePayload<E>
    {
        if (slot_.holds_()) return Option<E>{none};
        return Option<E>::some(E{slot_.error_()});
    }

    // A linear error moves into the Option, so the caller gets the
    // resource back once.  The call drops a value, so a linear value has
    // no err() of a linear error: match takes both.
    [[nodiscard]] constexpr Option<E> err() && noexcept
        requires(!DroppablePayload<E> && DroppablePayload<T>)
    {
        if (slot_.holds_()) return Option<E>{none};
        return Option<E>::some(slot_.take_error_());
    }

    // The value, or fallback for an error.  The call drops the fallback or
    // the error, so a linear value or error has no value_or().
    [[nodiscard]] constexpr T value_or(T fallback) && noexcept
        requires(DroppablePayload<T> && DroppablePayload<E>)
    {
        if (!slot_.holds_()) return fallback;
        return slot_.take_value_();
    }

    // The fatal unwrap at a boundary.  The reason tells why the operation
    // cannot fail there.  An error gives the reason and the place of the
    // call to fatal(), and the process ends.  A Result of Unit gives no
    // value, so its expect() gives void and the caller discards nothing.
    // The value is the value that the Result holds (gives_part).
    [[= ::foundation::transfer::gives_part{}]] [[nodiscard]] constexpr T expect(Fmt<> why) && noexcept
        requires(!std::same_as<T, Unit>)
    {
        slot_.expect_value_(why);
        return slot_.take_value_();
    }

    constexpr void expect(Fmt<> why) && noexcept
        requires std::same_as<T, Unit>
    {
        slot_.expect_value_(why);
    }

    // Combinators
    //   A combinator is the rvalue match with one arm fixed by the shape of
    //   the sum.  map and and_then pass the error through, and map_err and
    //   or_else pass the value through.  Each consumes the Result through &&,
    //   fn takes its part by value, and the result of fn borrows no part of
    //   that part or of fn, the two ends of the call, by the gates of the
    //   rvalue match (BorrowsNoPart).  A linear part moves into fn or into the
    //   new Result, so no combinator drops a part.  is_ok_and and is_err_and
    //   only read, through a const reference.  Each body tests the error
    //   first, as the match does, and costs the one branch of the match.  fn
    //   and holds hold no linear value by value, as the arms of a match do
    //   (ArmsHoldNoLinearValue), and each combinator has a deleted twin that
    //   refuses such a function.

    // The result of fn on the value, with the same error, or the error.
    template <class Fn>
        requires ::foundation::linear::LentCall<Fn, T&&> && ArmsHoldNoLinearValue<Fn> && TakesPayloadByValue<Fn, T>
              && ChoicePayload<::foundation::linear::lent_result_t<Fn, T&&>>
              && BorrowsNoPart<::foundation::linear::lent_result_t<Fn, T&&>, T, Fn>
    [[nodiscard]] constexpr Result<::foundation::linear::lent_result_t<Fn, T&&>, E>
    map(Fn&& fn) && noexcept(::foundation::linear::LentNothrowCall<Fn, T&&>) {
        using Mapped = Result<::foundation::linear::lent_result_t<Fn, T&&>, E>;
        if (!slot_.holds_()) return Mapped{Err<E>{slot_.take_error_()}};
        return Mapped{::foundation::linear::call_lent(static_cast<Fn&&>(fn), slot_.take_value_())};
    }

    // An fn of map that takes its value by reference binds to this overload,
    // so the refusal gives its reason.
    template <class Fn>
        requires ArmsHoldNoLinearValue<Fn> && ::foundation::linear::LentCall<Fn, T&&> && (!TakesPayloadByValue<Fn, T>)
    void map(Fn&& fn) && = delete(
        "the function of map takes the value by value, so it names no object that map ends: write the parameter as a "
        "value, or name the Result and match its borrow");

    // An fn that holds a linear value by value binds to this overload, and to
    // the same twin of each other combinator, so the refusal gives its reason
    // (ArmsHoldNoLinearValue).  Each such twin tests no call, as the twin of
    // call_lent does.
    template <class Fn>
        requires(!ArmsHoldNoLinearValue<Fn>)
    void map(Fn&& fn) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // The value, or the result of fn on the error.  The new error is an
    // ErrorValue, so a plain integer is refused, as for each Result.
    template <class Fn>
        requires ::foundation::linear::LentCall<Fn, E&&> && ArmsHoldNoLinearValue<Fn> && TakesPayloadByValue<Fn, E>
              && BorrowsNoPart<::foundation::linear::lent_result_t<Fn, E&&>, E, Fn>
              && ErrorValue<::foundation::linear::lent_result_t<Fn, E&&>>
    [[nodiscard]] constexpr Result<T, ::foundation::linear::lent_result_t<Fn, E&&>>
    map_err(Fn&& fn) && noexcept(::foundation::linear::LentNothrowCall<Fn, E&&>) {
        using Failed = ::foundation::linear::lent_result_t<Fn, E&&>;
        using Mapped = Result<T, Failed>;
        if (!slot_.holds_())
            return Mapped{Err<Failed>{::foundation::linear::call_lent(static_cast<Fn&&>(fn), slot_.take_error_())}};
        return Mapped{slot_.take_value_()};
    }

    // An fn of map_err that takes its error by reference binds to this
    // overload, so the refusal gives its reason.
    template <class Fn>
        requires ArmsHoldNoLinearValue<Fn> && ::foundation::linear::LentCall<Fn, E&&> && (!TakesPayloadByValue<Fn, E>)
    void map_err(Fn&& fn) && =
        delete("the function of map_err takes the error by value, so it names no object that map_err ends: write the "
               "parameter as a value, or name the Result and match its borrow");

    template <class Fn>
        requires(!ArmsHoldNoLinearValue<Fn>)
    void map_err(Fn&& fn) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // The Result that fn gives for the value, or the error.  The error
    // converts to the error of that Result as CRUCIBLE_TRY converts it.
    template <class Fn>
        requires ::foundation::linear::LentCall<Fn, T&&> && ArmsHoldNoLinearValue<Fn> && TakesPayloadByValue<Fn, T>
              && detail::IsResult<::foundation::linear::lent_result_t<Fn, T&&>>
              && BorrowsNoPart<::foundation::linear::lent_result_t<Fn, T&&>, T, Fn>
              && std::is_nothrow_constructible_v<::foundation::linear::lent_result_t<Fn, T&&>, Err<E>>
    [[nodiscard]] constexpr ::foundation::linear::lent_result_t<Fn, T&&>
    and_then(Fn&& fn) && noexcept(::foundation::linear::LentNothrowCall<Fn, T&&>) {
        if (!slot_.holds_()) return Err<E>{slot_.take_error_()};
        return ::foundation::linear::call_lent(static_cast<Fn&&>(fn), slot_.take_value_());
    }

    // An fn of and_then that takes its value by reference binds to this
    // overload, so the refusal gives its reason.
    template <class Fn>
        requires ArmsHoldNoLinearValue<Fn> && ::foundation::linear::LentCall<Fn, T&&> && (!TakesPayloadByValue<Fn, T>)
    void and_then(Fn&& fn) && =
        delete("the function of and_then takes the value by value, so it names no object that and_then ends: write the "
               "parameter as a value, or name the Result and match its borrow");

    template <class Fn>
        requires(!ArmsHoldNoLinearValue<Fn>)
    void and_then(Fn&& fn) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // The value, or the Result that fn gives for the error: a recovery.  fn
    // gives a Result of the same value type, so the value passes with no
    // conversion.
    template <class Fn>
        requires ::foundation::linear::LentCall<Fn, E&&> && ArmsHoldNoLinearValue<Fn> && TakesPayloadByValue<Fn, E>
              && detail::IsResult<::foundation::linear::lent_result_t<Fn, E&&>>
              && BorrowsNoPart<::foundation::linear::lent_result_t<Fn, E&&>, E, Fn>
              && std::same_as<detail::result_value_t<::foundation::linear::lent_result_t<Fn, E&&>>, T>
    [[nodiscard]] constexpr ::foundation::linear::lent_result_t<Fn, E&&>
    or_else(Fn&& fn) && noexcept(::foundation::linear::LentNothrowCall<Fn, E&&>) {
        using Recovered = ::foundation::linear::lent_result_t<Fn, E&&>;
        if (!slot_.holds_()) return ::foundation::linear::call_lent(static_cast<Fn&&>(fn), slot_.take_error_());
        return Recovered{slot_.take_value_()};
    }

    // An fn of or_else that takes its error by reference binds to this
    // overload, so the refusal gives its reason.
    template <class Fn>
        requires ArmsHoldNoLinearValue<Fn> && ::foundation::linear::LentCall<Fn, E&&> && (!TakesPayloadByValue<Fn, E>)
    void or_else(Fn&& fn) && =
        delete("the function of or_else takes the error by value, so it names no object that or_else ends: write the "
               "parameter as a value, or name the Result and match its borrow");

    template <class Fn>
        requires(!ArmsHoldNoLinearValue<Fn>)
    void or_else(Fn&& fn) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // True when the Result holds a value that holds accepts.  holds reads the
    // value through a const reference, the Result keeps it, and an owning
    // Result counts the lend (the lend count), as the borrow match does.
    // holds stores no borrow of the value outside the call
    // (LentArmStoresNoBorrow).
    template <class Holds>
        requires ::foundation::linear::LentCall<Holds&, T const&> && ArmsHoldNoLinearValue<Holds>
              && std::same_as<::foundation::linear::lent_result_t<Holds&, T const&>, bool>
              && LentArmStoresNoBorrow<Holds, T>
    [[= ::foundation::linear::borrow_match{}]] [[nodiscard]] constexpr bool is_ok_and(Holds&& holds) const
        noexcept(::foundation::linear::LentNothrowCall<Holds&, T const&>) {
        [[maybe_unused]] auto const lend = slot_.lend_();
        if (!slot_.holds_()) return false;
        return ::foundation::core::call_arm(*this, holds, slot_.value_());
    }

    template <class Holds>
        requires(!ArmsHoldNoLinearValue<Holds>)
    void is_ok_and(Holds&& holds) const = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    template <class Holds>
        requires ArmsHoldNoLinearValue<Holds> && ::foundation::linear::LentCall<Holds&, T const&>
                  && std::same_as<::foundation::linear::lent_result_t<Holds&, T const&>, bool>
                  && (!LentArmStoresNoBorrow<Holds, T>)
    void is_ok_and(Holds&& holds) const = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // True when the Result holds an error that holds accepts.  The read is
    // that of is_ok_and.
    template <class Holds>
        requires ::foundation::linear::LentCall<Holds&, E const&> && ArmsHoldNoLinearValue<Holds>
              && std::same_as<::foundation::linear::lent_result_t<Holds&, E const&>, bool>
              && LentArmStoresNoBorrow<Holds, E>
    [[= ::foundation::linear::borrow_match{}]] [[nodiscard]] constexpr bool is_err_and(Holds&& holds) const
        noexcept(::foundation::linear::LentNothrowCall<Holds&, E const&>) {
        [[maybe_unused]] auto const lend = slot_.lend_();
        if (slot_.holds_()) return false;
        return ::foundation::core::call_arm(*this, holds, slot_.error_());
    }

    template <class Holds>
        requires(!ArmsHoldNoLinearValue<Holds>)
    void is_err_and(Holds&& holds) const = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    template <class Holds>
        requires ArmsHoldNoLinearValue<Holds> && ::foundation::linear::LentCall<Holds&, E const&>
                  && std::same_as<::foundation::linear::lent_result_t<Holds&, E const&>, bool>
                  && (!LentArmStoresNoBorrow<Holds, E>)
    void is_err_and(Holds&& holds) const = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // The total match: on_ok gets the value, or on_err gets the error, and
    // the two arms give the same type.  A call with one arm does not
    // compile, so no caller forgets the error.  The rvalue form gives up
    // the Result, which is often a temporary, so each arm takes its part by
    // value.  The value, the error and the two arms end in the match or in its
    // full expression, so the result borrows no part of them: such a borrow
    // would dangle (BorrowsNoPart).  A borrow of another object passes.  A
    // linear part moves into its arm.
    template <class OnOk, class OnErr>
        requires ::foundation::linear::LentCall<OnOk, T&&> && ::foundation::linear::LentCall<OnErr, E>
              && ArmsHoldNoLinearValue<OnOk, OnErr>
              && std::same_as<::foundation::linear::lent_result_t<OnOk, T&&>,
                              ::foundation::linear::lent_result_t<OnErr, E>>
              && TakesPayloadByValue<OnOk, T> && TakesPayloadByValue<OnErr, E>
              && BorrowsNoPart<::foundation::linear::lent_result_t<OnErr, E>, T, E, OnOk, OnErr>
    constexpr ::foundation::linear::lent_result_t<OnErr, E>
    match(OnOk&& on_ok, OnErr&& on_err) && noexcept(::foundation::linear::LentNothrowCall<OnOk, T&&>
                                                    && ::foundation::linear::LentNothrowCall<OnErr, E>) {
        if (!slot_.holds_()) return ::foundation::linear::call_lent(static_cast<OnErr&&>(on_err), slot_.take_error_());
        return ::foundation::linear::call_lent(static_cast<OnOk&&>(on_ok), slot_.take_value_());
    }

    // An arm of the rvalue match that takes its part by reference binds to
    // this overload, so the refusal gives its reason.
    template <class OnOk, class OnErr>
        requires ArmsHoldNoLinearValue<OnOk, OnErr> && ::foundation::linear::LentCall<OnOk, T&&>
                  && ::foundation::linear::LentCall<OnErr, E>
                  && std::same_as<::foundation::linear::lent_result_t<OnOk, T&&>,
                                  ::foundation::linear::lent_result_t<OnErr, E>>
                  && (!(TakesPayloadByValue<OnOk, T> && TakesPayloadByValue<OnErr, E>))
    void match(OnOk&& on_ok, OnErr&& on_err) && = delete(
        "an arm of the rvalue match takes its part by value, so it names no object that the match ends: write the "
        "parameter as a value, or name the Result and match its borrow");

    // A result of the rvalue match that can borrow a part of the value, of the
    // error or of an arm binds to this overload, so the refusal gives its
    // reason.
    template <class OnOk, class OnErr>
        requires ArmsHoldNoLinearValue<OnOk, OnErr> && ::foundation::linear::LentCall<OnOk, T&&>
                  && ::foundation::linear::LentCall<OnErr, E>
                  && std::same_as<::foundation::linear::lent_result_t<OnOk, T&&>,
                                  ::foundation::linear::lent_result_t<OnErr, E>>
                  && TakesPayloadByValue<OnOk, T> && TakesPayloadByValue<OnErr, E>
                  && (!BorrowsNoPart<::foundation::linear::lent_result_t<OnErr, E>, T, E, OnOk, OnErr>)
    void match(OnOk&& on_ok, OnErr&& on_err) && = delete(
        "the result of the rvalue match borrows no part of the payload, because each part ends in its arm: give a "
        "value with no borrow of a part or of a capture of an arm, or name the Result and match its borrow");

    // Arms of the rvalue match that hold a linear value by value bind to this
    // overload, so the refusal gives its reason (ArmsHoldNoLinearValue).
    template <class OnOk, class OnErr>
        requires(!ArmsHoldNoLinearValue<OnOk, OnErr>)
    void match(OnOk&& on_ok, OnErr&& on_err) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // The total match of a borrow: on_ok gets the value and on_err gets the
    // error, each as a const reference, and the Result keeps them.  The
    // parameter of each arm is its part type or a const reference to it, so
    // no conversion reads a part as another type.  The arm gate (call_arm of
    // foundation/core/DoorGates.h) refuses an arm that reaches a writer of a
    // Result of this type, and an owning Result counts the lend (the lend
    // count).  Each arm stores
    // no borrow of its part outside the match (LentArmStoresNoBorrow).
    template <class OnOk, class OnErr>
        requires ::foundation::linear::LentCall<OnOk, T const&> && ::foundation::linear::LentCall<OnErr, E const&>
              && ArmsHoldNoLinearValue<OnOk, OnErr>
              && std::same_as<::foundation::linear::lent_result_t<OnOk, T const&>,
                              ::foundation::linear::lent_result_t<OnErr, E const&>>
              && TakesPayloadByBorrow<OnOk, T> && TakesPayloadByBorrow<OnErr, E> && LentArmStoresNoBorrow<OnOk, T>
              && LentArmStoresNoBorrow<OnErr, E>
    [[= ::foundation::linear::borrow_match{}]] constexpr ::foundation::linear::lent_result_t<OnErr, E const&>
        match(OnOk&& on_ok, OnErr&& on_err) const& noexcept(::foundation::linear::LentNothrowCall<OnOk, T const&>
                                                            && ::foundation::linear::LentNothrowCall<OnErr, E const&>) {
        [[maybe_unused]] auto const lend = slot_.lend_();
        if (!slot_.holds_()) return ::foundation::core::call_arm(*this, static_cast<OnErr&&>(on_err), slot_.error_());
        return ::foundation::core::call_arm(*this, static_cast<OnOk&&>(on_ok), slot_.value_());
    }

    // An arm of the borrow match that takes another type binds to this
    // overload, so the refusal gives its reason.
    template <class OnOk, class OnErr>
        requires ArmsHoldNoLinearValue<OnOk, OnErr> && ::foundation::linear::LentCall<OnOk, T const&>
                  && ::foundation::linear::LentCall<OnErr, E const&>
                  && std::same_as<::foundation::linear::lent_result_t<OnOk, T const&>,
                                  ::foundation::linear::lent_result_t<OnErr, E const&>>
                  && (!(TakesPayloadByBorrow<OnOk, T> && TakesPayloadByBorrow<OnErr, E>))
    void match(OnOk&& on_ok, OnErr&& on_err) const& = delete(
        "an arm of the borrow match takes its part type, as a value or a const reference, so no conversion reads a "
        "part as another type: write the parameter as the part type");

    // An arm that stores a borrow of its part outside the match binds to this
    // overload, so the refusal gives its reason (LentArmStoresNoBorrow).
    template <class OnOk, class OnErr>
        requires ArmsHoldNoLinearValue<OnOk, OnErr> && ::foundation::linear::LentCall<OnOk, T const&>
                  && ::foundation::linear::LentCall<OnErr, E const&>
                  && std::same_as<::foundation::linear::lent_result_t<OnOk, T const&>,
                                  ::foundation::linear::lent_result_t<OnErr, E const&>>
                  && TakesPayloadByBorrow<OnOk, T> && TakesPayloadByBorrow<OnErr, E>
                  && (!(LentArmStoresNoBorrow<OnOk, T> && LentArmStoresNoBorrow<OnErr, E>))
    void match(OnOk&& on_ok, OnErr&& on_err) const& = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // Arms of the borrow match that hold a linear value by value bind to this
    // overload, so the refusal gives its reason (ArmsHoldNoLinearValue).  A
    // const rvalue binds to it too.
    template <class OnOk, class OnErr>
        requires(!ArmsHoldNoLinearValue<OnOk, OnErr>)
    void match(OnOk&& on_ok, OnErr&& on_err) const& = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // A const rvalue of a Result that the borrow match would take binds to
    // this overload, so an arm cannot give a reference into an object that the
    // full expression ends.  An rvalue that is not const binds to the rvalue
    // match.  The constraint is that of the borrow match, so a call with the
    // wrong arms gets the refusal of its arms.
    template <class OnOk, class OnErr>
        requires ArmsHoldNoLinearValue<OnOk, OnErr> && ::foundation::linear::LentCall<OnOk, T const&>
                  && ::foundation::linear::LentCall<OnErr, E const&>
                  && std::same_as<::foundation::linear::lent_result_t<OnOk, T const&>,
                                  ::foundation::linear::lent_result_t<OnErr, E const&>>
                  && TakesPayloadByBorrow<OnOk, T> && TakesPayloadByBorrow<OnErr, E>
    void match(OnOk&& on_ok, OnErr&& on_err) const&& = delete(
        "a borrow match of a temporary Result gives a reference into an object that the full expression ends: match "
        "the rvalue, or name the Result");

    // The frame door of the value and the error (foundation/core/Frame.h):
    // on_ok gets the RefMut of the value in place, or on_err the RefMut of
    // the error, and the door gives the result of the arm.  The Result keeps
    // its part, and the door writes no byte of the Result.  The arm gate
    // (call_arm of foundation/core/DoorGates.h) refuses an arm that reaches a
    // writer of a Result of this type, and an owning Result counts the lend
    // (the lend count).  One branch.
    template <class OnOk, class OnErr, class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires NamesNoArgument<Refused...> && ResultFrameArms<T, E, OnOk, OnErr, Fresh>
    [[= ::foundation::linear::borrow_match{}]] constexpr scope_result_t<
        Fresh, ::foundation::linear::lent_result_t<OnErr&&, RefMut<E, Fresh>>>
        with_mut(OnOk&& on_ok, OnErr&& on_err) & noexcept {
        [[maybe_unused]] auto const lend = slot_.lend_();
        if (!slot_.holds_())
            return ::foundation::core::call_arm(*this, static_cast<OnErr&&>(on_err),
                                                RefMut<E, Fresh>{ChoiceFrameKeyDoor::key_(), slot_.error_()});
        return ::foundation::core::call_arm(*this, static_cast<OnOk&&>(on_ok),
                                            RefMut<T, Fresh>{ChoiceFrameKeyDoor::key_(), slot_.value_()});
    }

    // Arms that pass the gates and are no arms of the door bind to this
    // overload, so the refusal gives its reason, as for the twin of the gates
    // of Option::with_mut.  The twin states the gates alone
    // (ResultFrameGates), so it reads no call of an arm.
    template <class OnOk, class OnErr, class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires NamesNoArgument<Refused...> && ResultFrameGates<T, E, OnOk, OnErr>
    void with_mut(OnOk&& on_ok, OnErr&& on_err) & = delete(CRUCIBLE_SUM_FRAME_ARM_REFUSAL);

    // Arms that hold a linear value by value, and arms that store a borrow
    // outside the frame, bind to these overloads, so each refusal gives its
    // reason (ArmsHoldNoLinearValue, ArmsStoreNoBorrowOutside).  Each states
    // its negated gate first, so it reads no call of an arm.
    template <class OnOk, class OnErr, class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires NamesNoArgument<Refused...> && (!ArmsHoldNoLinearValue<OnOk, OnErr>)
                  && DroppablePayload<T> && DroppablePayload<E>
    void with_mut(OnOk&& on_ok, OnErr&& on_err) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class OnOk, class OnErr, class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires NamesNoArgument<Refused...> && (!ArmsStoreNoBorrowOutside<OnOk, OnErr>)
                  && ArmsHoldNoLinearValue<OnOk, OnErr> && DroppablePayload<T> && DroppablePayload<E>
    void with_mut(OnOk&& on_ok, OnErr&& on_err) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    template <class OnOk, class OnErr>
    void with_mut(OnOk&& on_ok, OnErr&& on_err) && =
        delete("a frame door of a temporary Result writes a part that the full expression ends: name the Result");

    // Two Results of one type are equal when both hold equal values, or
    // when both hold equal errors.  equal of the Protocol family compares
    // the active parts.  The cost is one test of each state and one compare
    // of the active parts.
    [[nodiscard]] friend constexpr bool operator==(Result const& left, Result const& right) noexcept
        requires Equatable<T> && Equatable<E>
    {
        if (!left.slot_.same_state_(right.slot_)) return false;
        if (left.slot_.holds_()) return ::foundation::core::equal(left.slot_.value_(), right.slot_.value_());
        return ::foundation::core::equal(left.slot_.error_(), right.slot_.error_());
    }

    // Each other operand, such as a value, an Err, or a Result of different
    // types, binds to this overload, so no implicit constructor makes a
    // compare of two types.
    template <class Other>
        requires(!std::same_as<Other, Result>)
    friend bool operator==(Result const&, Other const&) = delete(
        "a Result compares only with a Result of its own value and error types: test is_ok() or is_err(), or match");
};

namespace detail {

// The operand of CRUCIBLE_TRY: an rvalue of an Option or a Result that is
// not const, so the macro can consume it.
template <class Hold>
concept TryOperand = std::is_rvalue_reference_v<Hold> && !std::is_const_v<std::remove_reference_t<Hold>>
                  && (IsOption<std::remove_cvref_t<Hold>> || IsResult<std::remove_cvref_t<Hold>>);

// The value of a helper of CRUCIBLE_TRY when the macro refuses its operand.
// The static_assert of the macro stops the compile.  This value converts to
// each type, so the rest of the macro gives no second error.  No run gets
// to the conversion.
struct TryRefused final {
    template <class U>
    [[noreturn]] operator U() const noexcept {
        unreachable();
    }
};

// True when the operand holds no value or holds an error.
template <class Hold>
[[nodiscard]] constexpr bool try_failed_(Hold const& hold) noexcept {
    if constexpr (IsOption<std::remove_cvref_t<Hold>>) {
        return hold.is_none();
    } else if constexpr (IsResult<std::remove_cvref_t<Hold>>) {
        return hold.is_err();
    } else {
        return false;
    }
}

// The Err of the error of a failed Result.  A droppable value goes through
// err(), which drops the value that the Result does not hold.  A linear value
// has no such err(), so the rvalue match gives the error.  The arm of the
// value ends the process, because the operand holds an error.
template <class T, class E>
[[nodiscard]] constexpr Err<E> try_error_(Result<T, E>&& failed) noexcept {
    if constexpr (DroppablePayload<T>) {
        return ::foundation::core::err(
            static_cast<Result<T, E>&&>(failed).err().expect("CRUCIBLE_TRY tested the error"));
    } else {
        return static_cast<Result<T, E>&&>(failed).match(
            [](T) noexcept -> Err<E> { unreachable(); },
            [](E error) noexcept -> Err<E> { return Err<E>{static_cast<E&&>(error)}; });
    }
}

// The return of a failed operand: none for an Option, and the Err of the
// error for a Result.  The return statement of the macro converts it.  A
// failed Option holds no value, and a linear Option ends at expect_none,
// because the rule must-consume does not read the test of try_failed_.
template <class Hold>
[[nodiscard]] constexpr auto try_propagate_(Hold&& hold) noexcept {
    using Choice = std::remove_cvref_t<Hold>;
    if constexpr (!TryOperand<Hold&&>) {
        return TryRefused{};
    } else if constexpr (IsOption<Choice>) {
        if constexpr (::foundation::linear::is_linear_type(^^Choice)) {
            static_cast<Choice&&>(hold).expect_none("CRUCIBLE_TRY tested that the Option holds no value");
        } else {
            static_cast<void>(hold);
        }
        return none;
    } else {
        return detail::try_error_(static_cast<Choice&&>(hold));
    }
}

// The value of an operand that holds one, and Unit for a Result of Unit,
// whose expect() gives void.
template <class Hold>
[[nodiscard]] constexpr auto try_take_(Hold&& hold) noexcept {
    using Choice = std::remove_cvref_t<Hold>;
    if constexpr (!TryOperand<Hold&&>) {
        return TryRefused{};
    } else if constexpr (std::is_void_v<decltype(static_cast<Choice&&>(hold).expect("a Unit"))>) {
        static_cast<Choice&&>(hold).expect("CRUCIBLE_TRY tested the value");
        return Unit{};
    } else {
        return static_cast<Choice&&>(hold).expect("CRUCIBLE_TRY tested the value");
    }
}

// The operand of CRUCIBLE_LET_ELSE: an operand of CRUCIBLE_TRY whose failure
// the macro can drop.  An empty Option holds nothing.  A failed Result holds
// its error, and the macro drops it, so a linear error is refused: a linear
// error goes up through CRUCIBLE_TRY or a match.
template <class Hold>
concept LetElseOperand = TryOperand<Hold>
                      && (IsOption<std::remove_cvref_t<Hold>>
                          || !::foundation::linear::is_linear_type(std::meta::template_arguments_of(
                              std::meta::dealias(std::meta::remove_cvref(^^Hold)))[1]));

// The end of a failed operand of CRUCIBLE_LET_ELSE: the failure leaves
// through the propagate of CRUCIBLE_TRY, which consumes a linear Option and
// a Result of a linear value, and the macro drops what it gives.
template <class Hold>
constexpr void let_else_drop_(Hold&& hold) noexcept {
    if constexpr (LetElseOperand<Hold&&>) {
        static_cast<void>(detail::try_propagate_(static_cast<Hold&&>(hold)));
    }
}

}  // namespace detail

}  // namespace foundation::core

// CRUCIBLE_TRY(name, operand) gives the value of an Option or a Result to a
// new local `name`.  When the operand holds no value, the function returns
// none.  When it holds an error, the function returns the Err of the error,
// and the return converts it to the error of the function.  The operand is
// a temporary or std::move(local), and the macro evaluates it one time.
//
//   CRUCIBLE_TRY(slot, find_slot(key));
//   CRUCIBLE_TRY(_, close_door());        a value of Unit, discarded
//
// The macro is a sequence of statements, so it cannot be the body of an if
// with no braces, and one line holds one CRUCIBLE_TRY.  In a lambda, the
// return leaves the lambda.  The second test of the value is a test that
// the optimizer removes, because no code writes the operand between the
// two tests.
#define CRUCIBLE_TRY_JOIN_(left, right) left##right
#define CRUCIBLE_TRY_HOLD_(line) CRUCIBLE_TRY_JOIN_(crucible_try_hold_, line)
#define CRUCIBLE_TRY(name, ...)                                                                           \
    auto&& CRUCIBLE_TRY_HOLD_(__LINE__) = (__VA_ARGS__);                                                  \
    static_assert(::foundation::core::detail::TryOperand<decltype(CRUCIBLE_TRY_HOLD_(__LINE__))>,         \
                  "CRUCIBLE_TRY consumes a Result or an Option: give it a temporary or std::move(name)"); \
    if (::foundation::core::detail::try_failed_(CRUCIBLE_TRY_HOLD_(__LINE__)))                            \
        return ::foundation::core::detail::try_propagate_(                                                \
            static_cast<decltype(CRUCIBLE_TRY_HOLD_(__LINE__))>(CRUCIBLE_TRY_HOLD_(__LINE__)));           \
    auto name = ::foundation::core::detail::try_take_(                                                    \
        static_cast<decltype(CRUCIBLE_TRY_HOLD_(__LINE__))>(CRUCIBLE_TRY_HOLD_(__LINE__)))

// CRUCIBLE_LET_ELSE(name, operand, early_value) gives the value of an Option
// or a Result to a new local `name`, as CRUCIBLE_TRY does.  When the operand
// holds no value or holds an error, the function returns early_value, which
// can be a value of each type that the function returns, or nothing in a
// function that returns void.  So the else arm leaves the function, and it
// cannot fall through.  The macro drops the error of a Result, so a linear
// error is refused.  Use CRUCIBLE_TRY when the error goes up.
//
//   CRUCIBLE_LET_ELSE(first, parse_cpu_id(text), AffinityMask{});
//   CRUCIBLE_LET_ELSE(page, std::move(pages).pop(), false);
//
// The operand is a temporary or std::move(local), and the macro evaluates it
// one time.  An operand with a comma outside parentheses, such as a template
// argument list, goes in a pair of parentheses.  The name is declared after
// the else arm, so early_value cannot read it.  The macro is a sequence of
// statements, as CRUCIBLE_TRY is, and one line holds one of the two macros.
#define CRUCIBLE_LET_ELSE(name, operand, ...)                                                                  \
    auto&& CRUCIBLE_TRY_HOLD_(__LINE__) = (operand);                                                           \
    static_assert(::foundation::core::detail::LetElseOperand<decltype(CRUCIBLE_TRY_HOLD_(__LINE__))>,          \
                  "CRUCIBLE_LET_ELSE consumes a Result or an Option and drops a failure: give it a temporary " \
                  "or std::move(name), and give a Result with a linear error to CRUCIBLE_TRY");                \
    if (::foundation::core::detail::try_failed_(CRUCIBLE_TRY_HOLD_(__LINE__))) {                               \
        ::foundation::core::detail::let_else_drop_(                                                            \
            static_cast<decltype(CRUCIBLE_TRY_HOLD_(__LINE__))>(CRUCIBLE_TRY_HOLD_(__LINE__)));                \
        return __VA_ARGS__;                                                                                    \
    }                                                                                                          \
    auto name = ::foundation::core::detail::try_take_(                                                         \
        static_cast<decltype(CRUCIBLE_TRY_HOLD_(__LINE__))>(CRUCIBLE_TRY_HOLD_(__LINE__)))
