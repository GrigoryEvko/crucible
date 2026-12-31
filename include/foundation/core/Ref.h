#pragma once

// The Ref family: one object and its owner.
//
// Ref<T, Brand> reaches one object of type T and is never null.  The brand
// is the identity of the borrow (foundation/Brand.h).  to(object) is the one
// door from an object: it gives a Ref with a fresh brand, or with the brand
// of an object that has one.  An object that states a scope brand can be a
// local of an inner call.  So it gets a brand that names the scope and is not the
// brand of the scope (ScopedObjectBrand), unless only an arena of that call
// builds the objects of its class.  An object that states the brand of static
// storage can be a local too, so it gets a fresh brand, and only ref_of_static
// gives that brand.  The brand is the last template parameter of
// to(), after a pack that refuses each explicit argument, so a caller cannot
// claim a brand for an object by spelling it.  to() of a temporary is
// deleted, because the Ref dangles at the end of the full expression.
//
// *ref and ref->member reach the object with no test, because a Ref has no
// empty state.  A Ref<T, Brand> converts to a Ref<T const, Brand>, and no
// conversion changes its brand.  erase_brand(ref) is the one door to the
// erased brand DefaultBrand, it refuses a scope brand, and nothing gives the
// brand back.
// same_object(a, b) tells if two Refs reach one object, and same_target(a, b)
// tells if two Options of a Ref are both empty or reach one object.  A Ref
// has no ==, no default value and no conversion from a pointer.  Option<Ref<T, Brand>> has the size of one
// pointer: the null pointer is its empty value, and no Ref holds it.  The
// word of a Ref in an atomic cell is that pointer, so an
// Atomic<Option<Ref<T, Brand>>> holds one pointer.  A Ref owns nothing, so a
// Ref that outlives its object dangles.  address_of(ref) gives the Address
// of the object, which answers is_aligned<N>() and ==, and gives no pointer
// back.
//
// A Ref copies.  A copy of a Ref<T, Brand> of a target that is not const
// reaches the same object and can write it, as a copy of a Link does
// (foundation/core/Link.h).  So one object can have more than one name that
// writes it, on one thread and outside a frame.
//
// mint_address_key(pointer) gives the AddressKey of an address, such as the
// address of a buffer that a foreign allocator gives.  A key answers == and
// hash() for a lookup, and it has no order.  lower_by(bytes) gives the key of
// the address some bytes lower.  AddressKey::of_null() gives the key of the
// null address as a constant, for a table that the compiler builds.  No
// pointer and no integer comes back from a key.
//
// prefetch<Access, Locality>(object) asks the cache for the line of one
// object, and prefetch_byte<Access, Locality, Offset>(object) asks for the
// line of the byte at Offset of one object.  The hint changes no value.
//
// Box<T> owns one object of type T on the heap.  The one door is
// mint_box<T>(alloc, args...): it takes the storage from the storage door of
// foundation/core/Storage.h, builds the object from the arguments, and
// gives the Box.  The first argument is the allocation capability of
// foundation/effects, so each allocation shows at its call site.  The
// destructor destroys the object and gives the storage back to the door
// with the same facts, so a Box never leaks and never frees twice.
//
// A Box is move-only.  A move leaves the source with no object, and the
// use-after-move guard refuses a later use of that source.  The one
// constructor of a Box from arguments takes the key of mint_box, and it
// allocates the storage itself.  So no pointer that a caller holds becomes
// a Box, and the destructor frees only storage that a Box allocated.
//
// operator* and operator-> give a borrow of the object.  The overloads for
// an rvalue are deleted, because a borrow of a temporary Box dangles at the
// end of the full expression.  A Box gives no Ref of its object: a Ref
// outlives the call that gives it, and a later move or end of the Box ends
// the object that the Ref names.  consume() moves the object out of a Box that
// the caller gives up, and frees the storage.  The frame door
// with_mut(std::move(box), body) lends the object to a body while the Box is
// in the frame of the door, so no move or end of the Box can come while the
// body holds the reference (the frame of a Box below).  The read door
// with_view(box, body) lends the object as a const reference in place.  The
// result of the body borrows only from calls, and the body reaches no writer of a Box
// of its type (the read frame of a Box below).
//
// C++ keeps a moved-from object alive, and no type can refuse its use.  The
// use-after-move guard refuses each use that it can see, at compile time.  A
// use that slips past it, through a second name, reads the object at the
// address zero.  An object of at most null_page_bytes bytes lies in the null
// page of foundation/Platform.h, which no process maps, so the read faults,
// and the read doors test no address.  A start-up check proves the page on
// each host.  For an empty class and for an object of more bytes, each access
// tests for the object in each build, and a Box with no object ends the
// process through fatal().  The test is one compare with a branch to a cold
// call.  A loop that reads the object many times runs in the body of
// with_view or of with_mut, which test the Box one time and lend the object
// as a reference with no test.  The doors that give the object away, to a
// Hole or to a word, test it at each size, because they read no byte first.
//
// A Box moves to another thread through a ring of cells as a BoxCell (the
// word of a Box below).  release_to_word gives the object to a linear word
// of an authority, seal gives the word to a cell that a ring copies, open
// gives the cell back as a word, and claim_box gives the object of the word
// to a new Box.  Only a member of the authority builds the key of the doors.
//
// A Hole<Size, Align> is the credit of the family: the heap storage of one
// object with no object in it.  mint_hole<Size, Align>(alloc) takes the
// storage from the allocation door, and mint_hole(std::move(box)) ends the
// object of a Box and keeps its storage.  mint_box<T>(std::move(hole),
// args...) builds a T in the storage of a Hole of the exact size and
// alignment of T, with no call of the door.  consume() gives the storage
// back.  So N steps from a Box to a Hole and back call the door one time.
//
// A Hole is linear, and consume() is its drop door.  The destructor also
// gives the storage back, so a Hole that a path drops does not leak.  A move
// leaves the source empty.  The rule must-consume refuses a second spend at
// compile time.  A consume of an empty Hole gives nothing back, and the
// mint of a Box in an empty Hole ends the process through fatal().  No
// constructor of a Hole takes a pointer: one allocates the storage, and one
// takes the storage of a Box.  The two constructors take the key that only
// HoleDoor builds.
//
// Box and Hole name each other.  Each declaration of the two stands in this
// header with its definition, so a unit that sees one declaration also sees
// the definition, and a second definition is a compile error.  A header that
// declared Box and did not define it would let a unit define a Box of its
// own, which the friend declaration and the mint of a Hole would accept.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Report.h>
#include <foundation/core/Storage.h>
#include <foundation/reflect/Annotation.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <new>
#include <type_traits>
#include <utility>

namespace foundation::core {

// The object of a Ref: an object type that is not an array and not
// volatile.  An abstract class is a valid target, because a Ref builds
// nothing.
template <class T>
concept RefTarget = std::is_object_v<T> && !std::is_array_v<T> && !std::is_volatile_v<T>;

template <RefTarget T, ::foundation::brand::IsBrand Brand = ::foundation::brand::DefaultBrand>
class Ref;

// The brand of a Ref that ref_of_static gives.  That door proves that its object is in
// place from the start of the process, and that nothing ends it, so such a Ref never
// dangles.  Only that door gives the brand.  A class can state it as its brand_type,
// but the statement proves no static storage, because code can build a local object of
// the class (BrandStatement::of_process).
struct StaticStorageBrand final {};

namespace detail {

// The source of the widening constructor of a Ref<T, Brand>.  A Ref<From,
// Brand> converts to a Ref<From const, Brand>: the conversion adds a const
// and keeps the brand.  A Ref of a target with no const widens from nothing,
// so its source is NoWidening, a class that no code builds.  No conversion
// removes a const, and no conversion changes a brand.  erase_brand is the one
// door to the erased brand.  The constructor is not a template, so the walk
// of the doors of the niche statement reads its parameter (the check of the
// statement of foundation/core/Choice.h).
//
// A Ref with the brand of static storage does not widen.  So a const target of
// that brand tells that the object itself is const, and that no thread writes it.
// SendableBeside and SendableOwned of foundation/Transfer.h read that fact.  A Ref
// that widened would name an object that a second Ref can still write.
//
// The two constructors are private and user-provided, and the class has no
// friend.  So std::bit_cast and a lifetime start over bytes build no
// NoWidening either.
class NoWidening final {
    constexpr NoWidening() noexcept {}
    constexpr NoWidening(NoWidening const&) noexcept {}

public:
    NoWidening& operator=(NoWidening const&) = delete("a Ref of a target with no const widens from nothing");
};

// True when a Ref<T, Brand> widens from a Ref with no const.
template <class T, class Brand>
concept Widens = std::is_const_v<T> && (!std::is_same_v<std::remove_cv_t<Brand>, StaticStorageBrand>);

template <class T, class Brand>
using WidenedFrom = std::conditional_t<Widens<T, Brand>, Ref<std::remove_const_t<T>, Brand>, NoWidening>;

// The tag of the null value of a Ref.  Each caller can build the tag, but the
// constructor of a Ref from it is private, and only the niche door of a Ref
// calls it.  The tag stands outside Ref, so the walk of the niche statement
// reads no nested class for each brand of a Ref, which costs a list of
// members for each brand.
struct RefNullTag final {};

// The door of the constructor of a Ref from an object.  Its one member is
// private to the friends that prove each object and each brand.  The
// definition is after Ref.
class RefDoor;

// The key of the constructor of a Ref from an object.  RefDoor is its one
// friend, so each Ref from an object comes through the door.  Both
// constructors are user-provided and private, so std::bit_cast and a
// lifetime start over bytes build no key.
class [[nodiscard]] RefKey final {
    friend class RefDoor;

    constexpr RefKey() noexcept {}
    constexpr RefKey(RefKey const&) noexcept {}

public:
    RefKey& operator=(RefKey const&) = delete("a key of a Ref lives for one construction");

    // The mark of a key of the base (the check of the statement of
    // foundation/core/Choice.h).
    static constexpr niche_statement is_niche_voucher{};
};

}  // namespace detail

// True when a Ref<T, Brand> gives a Ref<T const, Brand>: the Ref of each const target, and
// each Ref that widens (WidenedFrom).  The Ref of an object of the process that is not
// const gives none, because a second Ref can still write the object.
template <class T, class Brand>
concept GivesConstRef = std::is_const_v<T> || detail::Widens<T const, Brand>;

// The door of an arena and of an epoch (foundation/core/BumpArena.h), which
// builds the key of each build.  The epochs of foundation/alloc/EpochArena.h
// reach it through their door to the core of an arena.
class ArenaRefDoor;

// The key of the build of one object of type T in an arena of the tag: a named
// arena tag, or the brand of an epoch.  Only make of the arena builds one
// (ArenaRefDoor), and it gives the key as the first argument of the constructor
// of T.  The key has no copy and no move, so make builds the parameter of the
// constructor in its place, and no code keeps the key, passes it on by value or
// builds a second object of T with it.
//
// A class with a base that takes a key gives the base its own key with for_base.
// for_base takes the key as an rvalue, and the rule use-after-move refuses a
// second call with one key, because no type of C++ counts the calls.  A class
// that is no base of T gets no key from it.  A Ref refuses a key as its target,
// and the quarantine refuses a raw pointer, so no code outside the base keeps a
// borrow of a key past the constructor.
template <class Tag, class T>
class [[nodiscard]] ArenaBuildKey final {
    friend class ArenaRefDoor;
    template <class OtherTag, class Other>
    friend class ArenaBuildKey;

    constexpr ArenaBuildKey() noexcept {}

    // The byte makes the key no empty class.  The rule view-escape reads no borrow
    // of an empty class in the result of a call, so it would not see a closure that
    // captures an empty key by reference and that the object keeps.
    unsigned char held_ = 0;

public:
    ArenaBuildKey(ArenaBuildKey const&) =
        delete("a build key is for one object: the constructor takes it in its place");
    ArenaBuildKey(ArenaBuildKey&&) = delete("a build key is for one object: the constructor takes it in its place");
    ArenaBuildKey& operator=(ArenaBuildKey const&) = delete("a build key is for one object");
    ArenaBuildKey& operator=(ArenaBuildKey&&) = delete("a build key is for one object");
    // User-provided, because GCC counts a class whose copy and move are all
    // deleted as trivially copyable, and a bit_cast could then build a key.
    constexpr ~ArenaBuildKey() noexcept {}

    template <class Base, class... Refused>
        requires(sizeof...(Refused) == 0) && std::is_base_of_v<Base, T> && (!std::is_same_v<Base, T>)
    [[nodiscard]] constexpr ArenaBuildKey<Tag, Base> for_base() && noexcept {
        return ArenaBuildKey<Tag, Base>{};
    }
};

namespace detail {

// True for a build key, with its cv-qualifiers removed.
[[nodiscard]] consteval bool is_build_key_(std::meta::info type) {
    std::meta::info const bare = std::meta::dealias(std::meta::remove_cv(type));
    return std::meta::has_template_arguments(bare) && std::meta::template_of(bare) == ^^ArenaBuildKey;
}

// The kind of a brand that an arena can have.  A Ref of an arena keeps the brand
// of its arena, so a store of the Ref names its arena, and no erased Ref of an
// arena exists.
enum class ArenaBrandKind : unsigned char {
    // No brand of an arena.
    none,
    // A member tag or a family tag (is_arena_tag_ of foundation/core/TypeParts.h).
    named_tag,
    // The brand of the bytes of an epoch of foundation/alloc/EpochArena.h.
    epoch,
    // The scope brand of a call.  The arena of with_bump_arena has it, and so has
    // each other scope, such as a heap scope.
    call,
};

// The one reader of the kinds of the brand of an arena.  Each gate that asks if a
// brand can name an arena asks it here, so no gate forgets a kind.
[[nodiscard]] consteval ArenaBrandKind arena_brand_kind_(std::meta::info brand) {
    std::meta::info const stated = std::meta::dealias(brand);
    if (!std::meta::is_class_type(stated)) return ArenaBrandKind::none;
    if (is_arena_tag_(stated)) return ArenaBrandKind::named_tag;
    if (is_epoch_brand_(stated)) return ArenaBrandKind::epoch;
    return is_scope_brand_(stated) ? ArenaBrandKind::call : ArenaBrandKind::none;
}

// The constructors of one class for the build key of the class and one tag.  A
// constructor is open when it is not deleted and takes no such key by value.  A
// constructor template counts as open, because the read does not see the
// parameters of a template.
struct BuildReading final {
    // The class has an open constructor.
    bool has_open_own = false;
    // The class has an open constructor that a derived class can inherit: one
    // that is no default, copy or move constructor.
    bool has_open_inheritable = false;
    // A base of the class, at each depth, has an open constructor that a derived
    // class can inherit with the key of the base.  A using declaration inherits
    // such a constructor, and no list of the members of the derived class shows
    // it.
    bool inherits_open = false;
};

template <class Class, class Tag>
[[nodiscard]] consteval BuildReading read_builds_();

// The kept reading of one class and one tag, so each unit reads the members of
// a class one time, for to() and for make of each argument list.
template <class Class, class Tag>
inline constexpr BuildReading build_reading_v = read_builds_<Class, Tag>();

// The class that a pointer to a class converts to when the class, or a base of
// it at each depth, has an open constructor that a derived class can inherit,
// and a pointer to no other class.  The read of the kept answer of a base costs
// a conversion test, and no substitute (is_plain_class_ of
// foundation/core/TypeParts.h).
template <class Tag>
struct InheritsOpenBuildTest final {
    template <class Class>
        requires(build_reading_v<Class, Tag>.has_open_inheritable || build_reading_v<Class, Tag>.inherits_open)
    consteval InheritsOpenBuildTest(Class*) noexcept {}
};

// The read of the constructors of a complete class.  The read has no access
// check, because a member function or a friend of the class can call a private
// constructor.  Each base answers from its own kept reading.  Complexity:
// linear in the members of the class, in the parameters of each constructor
// and in the direct bases.
template <class Class, class Tag>
[[nodiscard]] consteval BuildReading read_builds_() {
    namespace refl = ::foundation::reflect;
    std::meta::access_context const each = std::meta::access_context::unchecked();
    std::meta::info const key = std::meta::dealias(^^ArenaBuildKey<Tag, Class>);
    BuildReading reading{};
    for (std::meta::info const member : std::meta::members_of(^^Class, each)) {
        if (std::meta::is_constructor_template(member)) {
            reading.has_open_own = true;
            reading.has_open_inheritable = true;
            break;
        }
        if (!std::meta::is_constructor(member) || std::meta::is_deleted(member)) continue;
        std::meta::info const taken = refl::find_parameter(member, [key](std::meta::info parameter) {
            return std::meta::dealias(std::meta::type_of(parameter)) == key;
        });
        if (taken != std::meta::info{}) continue;
        reading.has_open_own = true;
        bool const is_special = std::meta::is_default_constructor(member) || std::meta::is_copy_constructor(member)
                             || std::meta::is_move_constructor(member);
        if (!is_special) {
            reading.has_open_inheritable = true;
            break;
        }
    }
    for (std::meta::info const base : std::meta::bases_of(^^Class, each)) {
        if (std::meta::is_convertible_type(std::meta::add_pointer(std::meta::type_of(base)),
                                           ^^InheritsOpenBuildTest<Tag>)) {
            reading.inherits_open = true;
            break;
        }
    }
    return reading;
}

// True when only an arena of the tag builds an object of the class: the class is
// complete, it is no aggregate and no union, it has no default, copy or move
// constructor and no bytes form, and each constructor that it has or inherits
// takes the build key of the class and the tag by value.  The class has no cv
// qualifier and is no reference.  Each test is a constant of the template, and
// a reference to a kept variable in a template instantiates the variable on each
// path.  So a class that fails a test instantiates no reading of its members.
template <class Class, class Tag>
[[nodiscard]] consteval bool reads_built_only_by_arena_() {
    if constexpr (!std::is_class_v<Class>) {
        return false;
    } else if constexpr (!std::meta::is_complete_type(^^Class) || std::meta::is_aggregate_type(^^Class)
                         || std::meta::is_trivially_copyable_type(^^Class)) {
        return false;
    } else if constexpr (std::meta::is_default_constructible_type(^^Class)
                         || std::meta::is_copy_constructible_type(^^Class)
                         || std::meta::is_move_constructible_type(^^Class)) {
        return false;
    } else {
        return !build_reading_v<Class, Tag>.has_open_own && !build_reading_v<Class, Tag>.inherits_open;
    }
}

// The kept answer of reads_built_only_by_arena_, which to() and make of each
// argument list read.
template <class Class, class Tag>
inline constexpr bool is_built_only_by_arena_v = reads_built_only_by_arena_<Class, Tag>();

// What the brand_type of a class tells of an object of it.
enum class BrandStatement : unsigned char {
    // The brand of the object: a brand of one instance or of a named owner that
    // is no arena, or the tag of the arena that builds each object of the class.
    of_object,
    // The brand of the objects of an owner of the base, such as a BumpArena.  The
    // owner itself is an object of no arena, so a door gives it a fresh brand.
    of_owner,
    // The scope brand of a call, stated by a class whose objects other code builds
    // too, such as the place of a heap scope.  An object of it can be a local of an
    // inner call, which ends before the call of the brand.  So a door gives the
    // object a ScopedObjectBrand.
    of_call,
    // The brand of static storage.  Code can build a local object of a class that
    // states it, and only ref_of_static proves that an object is static.  So a door
    // gives the object a fresh brand.
    of_process,
    // The tag of an arena, stated by a class whose objects other code builds too.
    unproven,
};

// The class that a pointer to a class converts to when only an arena of the tag
// that the class states as its brand_type builds an object of it, and a pointer
// to no other class.  The conversion test reads the kept answer, so only a class
// that the statement reaches instantiates the read of its constructors.
struct BuiltByStatedArenaTest final {
    template <class Class>
        requires(is_built_only_by_arena_v<Class, ::foundation::brand::brand_of_t<Class>>)
    consteval BuiltByStatedArenaTest(Class*) noexcept {}
};

// The statement of a carrier class with no cv qualifier and no reference, whose
// brand_type is the brand.  The read is a function and no template, so each
// carrier costs the instantiation of brand_statement_v alone.
[[nodiscard]] consteval BrandStatement read_brand_statement_(std::meta::info carrier, std::meta::info brand) {
    ArenaBrandKind const kind = arena_brand_kind_(brand);
    if (kind == ArenaBrandKind::none) {
        return is_process_brand_(brand) ? BrandStatement::of_process : BrandStatement::of_object;
    }
    bool const is_owner = ::foundation::reflect::carries_annotation(carrier, ^^::foundation::brand::branded_arena)
                       && ::foundation::reflect::is_class_of_the_base_(carrier);
    if (is_owner) return BrandStatement::of_owner;
    if (std::meta::is_convertible_type(std::meta::add_pointer(carrier), ^^BuiltByStatedArenaTest)) {
        return BrandStatement::of_object;
    }
    return kind == ArenaBrandKind::call ? BrandStatement::of_call : BrandStatement::unproven;
}

// The kept statement of one carrier class, with no cv qualifier and no
// reference, so each unit reads a class one time for each of its forms.
template <class Carrier>
inline constexpr BrandStatement brand_statement_v =
    read_brand_statement_(^^Carrier, ^^::foundation::brand::brand_of_t<Carrier>);

}  // namespace detail

// The reason of the refused twin of a getter that lends a part of its object, such
// as a View of a member.  A temporary object ends with its full expression, so a name
// that keeps the result reads ended storage.  The borrow check ends such a loan too
// (the temporaries of utils/tools/quarantine/live.cpp).  The deleted twin for a
// temporary object gives the reason at the call.
#define CRUCIBLE_TEMPORARY_LENDER_REFUSAL                                                                              \
    "this getter lends a part of its object, and a temporary object ends at the end of the full expression: name the " \
    "object first"

// The brand of a borrow of an object whose class states the scope brand Scope,
// when no proof tells the place of the object.  The brand names the scope in its
// argument, so the borrow does not leave the scope and has no erasure (LeavesScope
// and ErasableBrand).  It is not the brand of the scope, so no gate takes the
// borrow for a loan of the scope.
template <class Scope>
struct ScopedObjectBrand final {};

// The brand of a borrow of an object whose class states Brand and that code
// outside an arena builds, such as a channel or the state of a pool.  It is
// ScopedObjectBrand for a scope brand, and Brand for each other brand.  A holder
// that keeps such a borrow in a member names its type with this alias, and to()
// gives a Ref of that type (carrier_brand_t).  For the brand of static storage to()
// gives a fresh brand, so a holder on that brand does not compile.
template <class Brand>
using stated_brand_t = std::conditional_t<detail::arena_brand_kind_(^^Brand) == detail::ArenaBrandKind::call,
                                          ScopedObjectBrand<Brand>, Brand>;

// The brand that a door gives for an object of Carrier: the brand that the class
// states, when the statement proves it, and the fresh brand of the call for each
// other class, for an owner of an arena tag and for a class that states the brand of
// static storage.  A class that states an arena tag as its brand_type must have only
// constructors that an arena of the tag calls (ArenaBuildKey), because the tag tells
// that the object lives in an arena.  A class that states a scope brand can have
// other constructors.  Then its brand tells the call of its objects and not the
// place of one, so the door gives a ScopedObjectBrand.
template <class Carrier, class Fresh>
struct carrier_brand {
    using type = Fresh;
};

template <class Carrier, class Fresh>
    requires ::foundation::brand::HasBrand<Carrier>
struct carrier_brand<Carrier, Fresh> {
    static constexpr detail::BrandStatement statement = detail::brand_statement_v<std::remove_cvref_t<Carrier>>;
    static_assert(
        statement != detail::BrandStatement::unproven,
        "a class states an arena tag as its brand_type, and code outside the arena can build an object of it: "
        "give each constructor the parameter ArenaBuildKey<Tag, Class> by value, delete the copy and the move, "
        "hold a byte_seal, and declare no constructor template, no default constructor and no inherited "
        "constructor that takes no such key (foundation/core/Ref.h)");
    using Stated = ::foundation::brand::brand_of_t<Carrier>;
    using type = std::conditional_t<
        statement == detail::BrandStatement::of_object, Stated,
        std::conditional_t<statement == detail::BrandStatement::of_call, stated_brand_t<Stated>, Fresh>>;
};

template <class Carrier, class Fresh>
using carrier_brand_t = typename carrier_brand<Carrier, Fresh>::type;

// The one door from an object.  The brand is the brand of a branded object,
// and the fresh brand of the call for each other object (carrier_brand_t).  The
// pack in front takes each explicit template argument and refuses it, so no
// caller names the brand.
template <class... Refused, RefTarget T, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
    requires(sizeof...(Refused) == 0)
[[nodiscard]] constexpr Ref<T, carrier_brand_t<T, Fresh>> to(T& object) noexcept;

template <class... Refused, class T>
    requires(!std::is_lvalue_reference_v<T>)
void to(T&& object) = delete("a Ref of a temporary dangles at the end of the full expression");

namespace detail {

// The Ref of the word of an atomic cell (the definition below).  RefDoor
// names it as a friend, and the word protocol of Ref calls it, so this
// declaration stands before the class and the door.
template <RefTarget T, ::foundation::brand::IsBrand Brand>
[[nodiscard]] constexpr Ref<T, Brand> ref_of_word_(atomic_word_key<Ref<T, Brand>> const& key, T* word) noexcept;

}  // namespace detail

// A Ref is a reference that a value holds, so it moves between threads as a
// reference to T does (foundation/Transfer.h).  Its brand names the owner of
// its target (names_owner_second of foundation/core/TypeParts.h).  The brand
// changes no part of a Ref (second_brand_changes_no_part of
// foundation/core/TypeWalk.h), so the niche statement keeps one verdict for
// the Ref of each brand of a target.
template <RefTarget T, ::foundation::brand::IsBrand Brand>
class[[= ::foundation::transfer::refers{^^T}]][[= ::foundation::transfer::names_one_object{}]]
     [[= detail::names_owner_second{}]][[= detail::second_brand_changes_no_part{}]] Ref {
    static_assert(!::foundation::linear::is_loan_key_class(^^T),
                  "a Ref of a LoanKey would keep a borrow of the key past the frame that lent it: borrow the key "
                  "with LoanKey<B>& for the call (the dispatch brand of foundation/core/Frame.h)");
    static_assert(!detail::is_build_key_(^^T),
                  "a Ref of a build key would keep a borrow of the key past the constructor that takes it "
                  "(ArenaBuildKey of foundation/core/Ref.h)");

    T* object_ = nullptr;
    // The seal makes the assignment user-provided, so std::bit_cast cannot
    // build a Ref from the bytes of an address.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    // The null value, from the tag of the null value.  Only niche_empty below
    // builds a Ref from it, because Ref has no other friend.  The tag is
    // detail::RefNullTag, outside the class, for the compile cost of the walk
    // of the niche statement.
    constexpr explicit Ref(detail::RefNullTag /*tag*/) noexcept {}

public:
    // The niche of an Option of a Ref (the niche protocol of
    // foundation/core/Choice.h): the null pointer, which no Ref holds.
    // Option<Ref<T, Brand>> then has the size of one pointer.  Each member
    // takes the key that only the storage of an Option builds.
    //
    // No door of Ref builds the null pointer.  RefDoor builds a Ref from a
    // reference, the widening constructor copies the address of a Ref, the
    // seal refuses std::bit_cast and the checked lifetime start, and only the
    // storage of an Option builds the key of niche_empty.  The payload gate
    // checks the statement against the constructors and the members of Ref,
    // and its place in this header, at compile time.  So a loop over a
    // mutable Option of a Ref gets a cursor that writes the Ref, and the
    // storage of a full Option tests no Ref for the null pointer.
    static constexpr niche_statement is_niche_empty_never_built{};
    [[nodiscard]] static constexpr Ref niche_empty(niche_key<Ref> const& /*key*/) noexcept {
        return Ref{detail::RefNullTag{}};
    }
    [[nodiscard]] constexpr bool is_niche_empty(niche_key<Ref> const& /*key*/) const noexcept {
        return object_ == nullptr;
    }

    // The word of a Ref in an atomic cell (the word of a value of
    // foundation/core/Atomic.h): the pointer of its object.  No Ref holds the
    // null pointer, so the null pointer is the empty word, and the cell of an
    // Option of a Ref holds one pointer.  Only a cell makes the key of
    // from_atomic_word, and a cell holds only words that to_atomic_word gave.
    // So from_atomic_word lends the object of the word again, with the brand
    // of the Ref, through detail::ref_of_word_, which takes the key.  The word
    // of a Ref is the address of its object, and only the null Ref of the
    // niche holds the null pointer, so the class states the word of a stated
    // payload of Atomic.h.  The empty word is the zero word, which the class
    // need not name.  The static member names no pointer to T, and
    // from_atomic_word takes the word by a const reference, so the check of
    // the statement reads no part of T and no writable parameter.
    using atomic_word_type = T*;
    static constexpr niche_statement is_atomic_word_of_niche{};
    [[nodiscard]] constexpr atomic_word_type to_atomic_word() const noexcept { return object_; }
    [[nodiscard]] static constexpr Ref from_atomic_word(atomic_word_key<Ref> const& key,
                                                        atomic_word_type const& word) noexcept {
        return detail::ref_of_word_<T, Brand>(key, word);
    }

    // A Ref of an object, with the key that only RefDoor builds.  A reference
    // is never null, so no key makes a null Ref.  The niche of a Ref states
    // that no door builds the null pointer, and the payload gate checks the
    // statement against the constructors and the members of Ref (the check of
    // the statement of foundation/core/Choice.h).  So the storage of a full
    // Option does not test the pointer.  The constructor has no [[assume]]
    // that the pointer is not null.
    // That condition reads a member through this, so GCC makes it an .ASSUME
    // call.  Under -fharden-conditional-branches, that call keeps a branch
    // that the optimizer removes with no assume, such as the null test of the
    // decode of an atomic word.  No build takes that flag
    // (cmake/CodeFlags.cmake).
    constexpr Ref(T& object, detail::RefKey const& /*key*/) noexcept : object_{__builtin_addressof(object)} {}

    // Adds a const to the target, and keeps the brand.  For a target with no
    // const and for the brand of static storage the constraint fails, so
    // members_of lists no such constructor, and NoWidening needs no mark of a key
    // for the check of the statement.
    constexpr Ref(detail::WidenedFrom<T, Brand> other) noexcept
        requires detail::Widens<T, Brand>
        : object_{__builtin_addressof(*other)} {}

    [[nodiscard]] constexpr T& operator*() const noexcept { return *object_; }
    [[nodiscard]] constexpr T* operator->() const noexcept { return object_; }
};

// The type of a Box: an object type that is not an array and not
// cv-qualified.  The type can be one that is only declared, so a Box can be
// a member of a class in a header that does not define the type of its
// object.
template <class T>
concept BoxPayload = std::is_object_v<T> && !std::is_array_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T>;

// The owner of one object in a place of storage (the definition below).  Place is
// the type of the token of its mint (the place of foundation/core/Storage.h), or a
// word that tells when the block of a member ends (the owner of a member there).
// Box<T> is an owner on the heap.  BoxWord names the Box as a friend and BoxState
// names its type, so this declaration stands before them.
template <BoxPayload T, OwnerPlace Place = Alloc>
class Box;

// The cell of a word of a Box (the definition below).  RefDoor names it as a
// friend for borrow_unchecked(), and the word names it as a friend and as the
// result of seal, so this declaration stands before the door.
template <BoxPayload T, class Authority>
    requires std::is_class_v<Authority>
class BoxCell;

// The payload of an Option as a Ref (the definition below).  RefDoor names it
// as a friend, so this declaration stands before the door, and the default
// argument of the brand belongs to it.
template <class... Refused, ChoicePayload T, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
    requires(sizeof...(Refused) == 0) && detail::OwnsNoPayloadStorage<T>
[[nodiscard]] constexpr Option<Ref<T const, ::foundation::brand::undeducible_brand_t<Fresh>>>
as_ref(Option<T> const& option) noexcept;

// A brand that erase_brand drops: a brand of one instance that is not a scope
// brand, names none, and is no brand of an arena.  The rule brand-escape
// refuses each value of a scope brand that outlives its scope, and an erased
// Ref names no brand that the rule could read.  So a scope brand has no
// erasure.  A Ref of an arena keeps the brand of its arena, so a field that
// stores it names the arena that holds its object.
template <class Brand>
concept ErasableBrand =
    ::foundation::brand::IsFreshBrand<Brand> && detail::arena_brand_kind_(^^Brand) == detail::ArenaBrandKind::none;

// The door that drops the brand of a Ref (the definition below).  RefDoor
// names it as a friend, so this declaration stands before the door.
template <RefTarget T, ErasableBrand Brand>
[[nodiscard]] constexpr auto erase_brand(Ref<T, Brand> ref) noexcept;

// The door of an object that lives as long as the process (the definition below).
// Object is the reflection of the object, such as ^^kTable.  RefDoor names the door as
// a friend, so this declaration stands before the door.
template <std::meta::info Object>
    requires(std::meta::is_variable(Object))
[[nodiscard]] constexpr auto ref_of_static() noexcept;

// The key of the door of a holder that never ends its object, such as an Immortal and
// a ProcessLazy.  Only ref_of_static builds it, after its proof that the holder itself
// has static storage.  So a holder in a frame lends no object with the brand of static
// storage.  Both constructors are user-provided and private, so std::bit_cast and a
// lifetime start over bytes build no key.
class [[nodiscard]] StaticHolderKey final {
    template <std::meta::info Object>
        requires(std::meta::is_variable(Object))
    friend constexpr auto ::foundation::core::ref_of_static() noexcept;

    constexpr StaticHolderKey() noexcept {}
    constexpr StaticHolderKey(StaticHolderKey const&) noexcept {}

public:
    StaticHolderKey& operator=(StaticHolderKey const&) = delete("a key of a holder lives for one loan");
};

namespace detail {

// A holder of the base that lends the object inside it to ref_of_static.  A class of the
// program with such a member gets no key, because the member could give the key on to a
// holder in its own frame.
template <class Holder>
concept LendsHeldObject = ::foundation::reflect::is_class_of_the_base_(^^Holder)
                       && requires(Holder& holder, StaticHolderKey const& key) { holder.lend_static(key); };

}  // namespace detail

// Doors of the owners above this header
// An owner in a header above this one makes a Ref of an object that it holds,
// and an invariant of the owner proves the object and the brand, such as an
// element below the count of a run or a slot that holds the value of a key.
// Such an owner reaches the door of a Ref through one plain door class.  This
// header declares the class, and RefDoor names it as a friend.  The header of
// the owner defines it, and the owner is its friend.  The comment of each door
// states the invariant of its owner.  A home owner row of utils/rule-table.txt
// keeps the one definition of each door in that header, so no other file
// defines a second door of the same name.  The door of Region.h also holds the
// body of each get of a run, and the doors of Array.h and List.h reach it.
class RegionRefDoor;
class BrandedRefDoor;
class WalkRefDoor;
class OneOfRefDoor;
class WindowLoanRefDoor;
class SlotMapRefDoor;
class ImmortalRefDoor;
class RecordTableRefDoor;
class KeptRefDoor;
class HeapScopeRefDoor;
class ScopedViewRefDoor;
class ChaseLevDequeRefDoor;
class WorkerPoolRefDoor;
class MergeRingRefDoor;
class SpscSplitRefDoor;
class SchedProofRefDoor;
class LazyRefDoor;
class WriteOnceRefDoor;
class MarkedLinkRefDoor;

namespace detail {

// The door of the constructor of a Ref from an object.  Its one member is
// private, and each friend names the proof of the object and of the brand:
//   - to() gives the brand of a branded object or the fresh brand of its call.
//   - as_ref and erase_brand give the payload of an Option and the object of a
//     Ref, with the fresh brand of their call or with the erased brand.
//   - borrow_unchecked of a BoxCell gives the object of the cell to a member
//     of its authority, with the fresh brand of its call.  It is the hatch of
//     the cell, and an owner row of the rule owners names each file that
//     calls it.
//   - ref_of_word_ takes the key of the word of a cell, and only a cell builds
//     the key, from a word that to_atomic_word gave for a Ref of the brand.
//   - ref_of_static takes the reflection of the object as its template argument,
//     proves that the object lives as long as the process, and gives the one brand
//     of static storage.
//   - The door class of each owner above this header lends the objects of its
//     owner (the doors of the owners above this header).
// So no other code of the base makes a Ref of a brand that it names.  An
// explicit specialization of lend is a member of the door, so it would build
// the key with each brand.  The rule specialization-home refuses such a
// specialization outside this header.  The key holds only the constructor
// from a reference, so a specialization cannot make a null Ref either.
class RefDoor final : ::foundation::NoObject<RefDoor> {
    template <class... Refused, RefTarget T, ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0)
    friend constexpr auto ::foundation::core::to(T& object) noexcept -> Ref<T, carrier_brand_t<T, Fresh>>;
    template <class... Refused, ChoicePayload T, ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0) && detail::OwnsNoPayloadStorage<T>
    friend constexpr auto ::foundation::core::as_ref(Option<T> const& option) noexcept
        -> Option<Ref<T const, ::foundation::brand::undeducible_brand_t<Fresh>>>;
    template <RefTarget T, ErasableBrand Brand>
    friend constexpr auto ::foundation::core::erase_brand(Ref<T, Brand> ref) noexcept;
    template <BoxPayload T, class Authority>
        requires std::is_class_v<Authority>
    friend class ::foundation::core::BoxCell;
    template <RefTarget T, ::foundation::brand::IsBrand Brand>
    friend constexpr auto ref_of_word_(atomic_word_key<Ref<T, Brand>> const& key, T* word) noexcept -> Ref<T, Brand>;
    template <std::meta::info Object>
        requires(std::meta::is_variable(Object))
    friend constexpr auto ::foundation::core::ref_of_static() noexcept;

    friend class ::foundation::core::RegionRefDoor;
    friend class ::foundation::core::BrandedRefDoor;
    friend class ::foundation::core::WalkRefDoor;
    friend class ::foundation::core::OneOfRefDoor;
    friend class ::foundation::core::WindowLoanRefDoor;
    friend class ::foundation::core::SlotMapRefDoor;
    friend class ::foundation::core::ImmortalRefDoor;
    friend class ::foundation::core::RecordTableRefDoor;
    friend class ::foundation::core::ArenaRefDoor;
    friend class ::foundation::core::KeptRefDoor;
    friend class ::foundation::core::HeapScopeRefDoor;
    friend class ::foundation::core::ScopedViewRefDoor;
    friend class ::foundation::core::ChaseLevDequeRefDoor;
    friend class ::foundation::core::WorkerPoolRefDoor;
    friend class ::foundation::core::MergeRingRefDoor;
    friend class ::foundation::core::SpscSplitRefDoor;
    friend class ::foundation::core::SchedProofRefDoor;
    friend class ::foundation::core::LazyRefDoor;
    friend class ::foundation::core::WriteOnceRefDoor;
    friend class ::foundation::core::MarkedLinkRefDoor;

    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] static constexpr Ref<T, Brand> lend(T& object) noexcept {
        return Ref<T, Brand>{object, RefKey{}};
    }
};

}  // namespace detail

// A reference names an object, and the build keeps each test of an address
// for null (-fno-delete-null-pointer-checks), so an assumption states the
// fact, as erase_brand and as_ref do, and an Option of the result takes no
// test of the null pointer.
template <class... Refused, RefTarget T, ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0)
[[nodiscard]] constexpr Ref<T, carrier_brand_t<T, Fresh>> to(T& object) noexcept {
    [[assume(__builtin_addressof(object) != nullptr)]];
    return detail::RefDoor::lend<carrier_brand_t<T, Fresh>>(object);
}

// The payload of an Option as an Option of a Ref of a const T with the
// fresh brand of the call, or no value for an empty Option: one test of the
// state, as get() of a OneOf gives an alternative.  The Option keeps its
// payload, and the Ref reads it.  The loop of the Option gives the payload,
// so the Ref and its brand leave only the body of this function, whose own
// template argument the brand is.  The pack refuses each explicit argument,
// so no caller names the brand.  The function is free and not a member,
// because this header includes Choice.h, so the class Option cannot name a
// Ref.  The addresses of the Option and of its payload are not null, because
// a reference names an object.  The build keeps each test of an address for
// null (-fno-delete-null-pointer-checks), so two assumptions state those
// facts, and the full Option of the Ref takes no test of the null pointer.
//
// Only a niche or a plain Option gives its payload as a Ref, as only they
// have the loop.  An owning Option counts each lend of its payload (the lend
// count of Choice.h), and a Ref outlives each count: a write of the Option
// would then end the object that the Ref names, with no check.
template <class... Refused, ChoicePayload T, ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0) && detail::OwnsNoPayloadStorage<T>
[[nodiscard]] constexpr Option<Ref<T const, ::foundation::brand::undeducible_brand_t<Fresh>>>
as_ref(Option<T> const& option) noexcept {
    [[assume(__builtin_addressof(option) != nullptr)]];
    for (T const& payload : option) {
        [[assume(__builtin_addressof(payload) != nullptr)]];
        return Option<Ref<T const, Fresh>>::some(detail::RefDoor::lend<Fresh>(payload));
    }
    return none;
}

template <class... Refused, OptionPayload T>
    requires(detail::option_form_of<T> == detail::OptionForm::owning)
void as_ref(Option<T> const& option) =
    delete("a Ref of the payload of an owning Option outlives each lend that the Option counts, and a write of the "
           "Option then ends the object that the Ref names: read the payload with match");

// An emptied Option holds an owner, and a Ref of the owner outlives each read
// of its state: a write of the Option then releases the storage of the owner
// that the Ref names.
template <class... Refused, OptionPayload T>
    requires(detail::option_form_of<T> == detail::OptionForm::emptied)
void as_ref(Option<T> const& option) =
    delete("a Ref of the owner of an Option outlives each read of its state, and a write of the Option then releases "
           "the storage of the owner that the Ref names: read the payload with match");

template <class... Refused, class T>
void as_ref(Option<T> const&& option) =
    delete("a Ref into a temporary Option dangles at the end of the full expression: name the Option");

// True when the two Refs reach one object.  The two targets are one type,
// with or without a const, and the two brands can differ.
template <class First, class FirstBrand, class Second, class SecondBrand>
    requires std::same_as<std::remove_const_t<First>, std::remove_const_t<Second>>
[[nodiscard]] constexpr bool same_object(Ref<First, FirstBrand> first, Ref<Second, SecondBrand> second) noexcept {
    return __builtin_addressof(*first) == __builtin_addressof(*second);
}

// True when the two Options hold no Ref, or hold two Refs of one object.  The
// two targets are one type, with or without a const, and the two brands can
// differ.  An empty slot of a table or a mark of a mailbox compares in this
// way.  The cost is the compare of two pointers, because the empty Option is
// the null pointer.
template <class First, class FirstBrand, class Second, class SecondBrand>
    requires std::same_as<std::remove_const_t<First>, std::remove_const_t<Second>>
[[nodiscard]] constexpr bool same_target(Option<Ref<First, FirstBrand>> const& first,
                                         Option<Ref<Second, SecondBrand>> const& second) noexcept {
    for (Ref<First, FirstBrand> const& first_ref : first) {
        for (Ref<Second, SecondBrand> const& second_ref : second) {
            return same_object(first_ref, second_ref);
        }
        return false;
    }
    return second.is_none();
}

// The door that drops the brand of a Ref.  It gives a Ref of the same object
// on the erased identity DefaultBrand, which each erased Ref of the target
// type shares, and nothing gives the brand back.  Call it only where the
// holder cannot name the brand, such as a slot of a table that holds Refs of
// many sites.  A search for this name lists each site that drops one.  The
// result is a Ref<T, DefaultBrand>, and the body names its brand, so the
// erased brand has one spelling in this door.  No Ref holds the null pointer,
// and the build keeps each test of an address for null
// (-fno-delete-null-pointer-checks), so an assumption states the fact, and an
// Option of the result takes no test of the null pointer.
template <RefTarget T, ErasableBrand Brand>
[[nodiscard]] constexpr auto erase_brand(Ref<T, Brand> ref) noexcept {
    T& object = *ref;
    [[assume(__builtin_addressof(object) != nullptr)]];
    return detail::RefDoor::lend<::foundation::brand::DefaultBrand>(object);
}

// The one door of a borrow that lives as long as the process: ref_of_static<^^kTable>()
// gives the Ref of kTable with the brand of static storage.  Each check of a life takes
// such a Ref: it leaves each scope, an arena and a static keep it, and it crosses to a
// thread that nothing joins.
//
// The object stands at namespace scope or is a static data member, and nothing ends it.
// The door reads each fact from the reflection of the object, and each other object is
// a compile error:
//   - An object of thread storage ends with its thread.
//   - A static object of a function starts at the first call of the function, so a
//     borrow could come before its start.
//   - An object with a destructor ends at the exit, while a detached thread can still
//     read it.  An Immortal of foundation/core/Immortal.h and a ProcessLazy of
//     fixy/handle/Once.h never end the object that they hold.  For such a holder the
//     door lends the object inside it, as the get() of the holder does, and it lends the
//     holder itself to nobody.
// A reflection names a whole object and no part of one, because the owner of a part can
// have a destructor of its own.  Take a part through the Ref of its owner.  The object of
// a template argument of a class type has no reflection of its own, so the door gives no
// Ref of it.
//
// The target is const exactly when the declaration of the object is const, and the Ref
// does not widen (WidenedFrom).
//
// Limits:
//   - No query of reflection tells whether an object of namespace scope has a constant
//     initializer.  Declare the object constinit or constexpr, so that it is in place
//     before any code runs.
//   - A const declaration of an object that another unit defines with no const breaks the
//     one-definition rule.  No check sees it, and two threads can then race on the object.
template <std::meta::info Object>
    requires(std::meta::is_variable(Object))
[[nodiscard]] constexpr auto ref_of_static() noexcept {
    using Held = [:std::meta::type_of(Object):];
    static_assert(RefTarget<Held>, "ref_of_static: a Ref names one object that is no reference, no array and not "
                                   "volatile: name the object itself, or hold the elements in a FixedArray");
    static_assert(!std::meta::has_thread_storage_duration(Object),
                  "ref_of_static: an object of thread storage ends with its thread, and the borrow would outlive it: "
                  "keep the object in static storage, or lend it for one call with to()");
    // An object of the language linkage of C has no parent, and it stands at namespace scope.
    static_assert(!std::meta::has_parent(Object) || !std::meta::is_function(std::meta::parent_of(Object)),
                  "ref_of_static: an object of a function is not in place for the whole process: a local one ends "
                  "with its block, and a static one starts at the first call.  Put the object at namespace scope");
    static_assert(std::is_trivially_destructible_v<Held>,
                  "ref_of_static: this object has a destructor, so it ends at the exit of the process, while a "
                  "detached thread can still read it: hold it in an Immortal of foundation/core/Immortal.h or in a "
                  "ProcessLazy of fixy/handle/Once.h, which never end it, and name the holder");
    if constexpr (detail::LendsHeldObject<Held>) {
        return [:Object:].lend_static(StaticHolderKey{});
    } else {
        return detail::RefDoor::lend<StaticStorageBrand>([:Object:]);
    }
}

namespace detail {

// The door of address_of, and the key of the constructor of an Address.
// AddressDoor is the one friend of the key, and only address_of calls the
// door.  The door and the key hold no template, so no explicit
// specialization of a template reaches the key.  The door is in namespace
// detail, and a use of that namespace outside the base is a finding.  Such
// a use can still build an Address from each integer.
struct AddressDoor;

class [[nodiscard]] AddressOfKey final {
    friend struct AddressDoor;

    constexpr AddressOfKey() noexcept {}
    constexpr AddressOfKey(AddressOfKey const&) noexcept {}

public:
    AddressOfKey& operator=(AddressOfKey const&) = delete("a key of an Address lives for one construction");
};

struct AddressDoor {
    [[nodiscard]] static constexpr AddressOfKey key() noexcept { return AddressOfKey{}; }
};

// The door of mint_address_key, and the one friend of AddressKey.  Only the
// mint calls it.  The door holds no
// template, so no explicit specialization of a template reaches the
// constructor of a key.  The door is in namespace detail, and a use of that
// namespace outside the base is a finding.
struct AddressKeyDoor;

// The word of an AddressKey in an atomic cell: the bits of its address.  The
// enum is in namespace detail, and a use of that namespace outside the base is
// a finding, so no integer comes back from a key.
enum class AddressKeyWord : std::uintptr_t {
};

}  // namespace detail

// The address of one object, which address_of(ref) gives.  It answers an
// alignment query and compares with a different address.  An address
// changes from run to run, so it has no hash and no order, and no pointer
// comes back from it.  The seal makes the assignment user-provided, so
// std::bit_cast cannot build an Address from an integer.
class Address {
    std::uintptr_t value_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

public:
    // The address of one object, with the key that only address_of takes.
    constexpr Address(std::uintptr_t value, detail::AddressOfKey const& /*key*/) noexcept : value_{value} {}

    // True when the address is a multiple of Alignment, a power of two.
    template <std::size_t Alignment>
        requires(Alignment != 0 && (Alignment & (Alignment - 1)) == 0)
    [[nodiscard]] constexpr bool is_aligned() const noexcept {
        return (value_ & (Alignment - 1)) == 0;
    }

    [[nodiscard]] friend constexpr bool operator==(Address const& left, Address const& right) noexcept {
        return left.value_ == right.value_;
    }
};

// The address of the object of a Ref.  The address of an object is no
// constant of the compile, so the function runs only at run time.
template <RefTarget T, ::foundation::brand::IsBrand Brand>
[[nodiscard]] Address address_of(Ref<T, Brand> ref) noexcept {
    return Address{__builtin_bit_cast(std::uintptr_t, __builtin_addressof(*ref)), detail::AddressDoor::key()};
}

// The type of the object at an address that a key names: an object type or
// void.  So a key comes from a pointer to an object or from a void pointer,
// and not from a pointer to a function.
template <class T>
concept AddressKeyTarget = std::is_object_v<T> || std::is_void_v<T>;

// An address as the key of a lookup, such as the address of a buffer that a
// foreign allocator gives.  A key compares for equality and gives a hash,
// and it has no order.  An address changes from run to run, and its hash
// changes with it.  So a table that the hash places gives no order to read,
// and a key that outlives the process is a content hash, not an AddressKey.
// No pointer and no integer comes back from a key.  mint_address_key is the
// one door from a pointer, and lower_by gives a key from a key.  The seal
// makes the assignment user-provided, so std::bit_cast cannot build a key
// from an integer or read its integer.
class AddressKey {
    std::uintptr_t value_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    friend struct detail::AddressKeyDoor;

    constexpr explicit AddressKey(std::uintptr_t value) noexcept : value_{value} {}

public:
    // The key of the address zero as a constant: the key that
    // mint_address_key gives for a null pointer.  A table that the compiler
    // builds, such as a constinit cache, holds it in each empty slot.  A key
    // has no default constructor, so each key of a slot names its address on
    // purpose, and the null address has this one name.
    [[nodiscard]] static consteval AddressKey of_null() noexcept { return AddressKey{0}; }

    // The hash of the address.  The multiply by the odd constant
    // 0x9E3779B97F4A7C15, 2^64 divided by the golden ratio, mixes the bits of
    // the address into the high half of the product.  The fold then adds the
    // high half into the low half with an exclusive or.  So the low bits of
    // the hash depend on the high bits of the address too, and a table of a
    // power-of-two size takes them with a mask.  The cost is one multiply,
    // one shift and one exclusive or.
    [[nodiscard]] constexpr std::uint64_t hash() const noexcept {
        std::uint64_t const product = static_cast<std::uint64_t>(value_) * 0x9E3779B97F4A7C15ULL;
        return product ^ (product >> 32);
    }

    // The key of the address bytes below this address, such as the first
    // byte of the storage of a tensor from the address of its first element.
    // A key reads no object, so the address below can name no object of the
    // program.  The subtraction wraps, so each count gives a key.  No pointer
    // and no integer comes back.
    [[nodiscard]] constexpr AddressKey lower_by(std::uint64_t bytes) const noexcept {
        return AddressKey{value_ - static_cast<std::uintptr_t>(bytes)};
    }

    [[nodiscard]] friend constexpr bool operator==(AddressKey const& left, AddressKey const& right) noexcept {
        return left.value_ == right.value_;
    }

    // The word of an AddressKey in an atomic cell (the word of a value of
    // foundation/core/Atomic.h): the bits of its address.  So a table that
    // threads share holds its keys in cells, and a compare of a key that a
    // cell gives is a compare of one word.  Each address is a key, and the
    // key of the null address gives the empty word.  So a cell of an Option
    // of an AddressKey ends the process on a store of that key.  Only a cell
    // makes the key of from_atomic_word, and a cell holds only words that
    // to_atomic_word gave.  The empty word is the zero word.
    using atomic_word_type = detail::AddressKeyWord;
    [[nodiscard]] constexpr atomic_word_type to_atomic_word() const noexcept { return atomic_word_type{value_}; }
    [[nodiscard]] static constexpr AddressKey from_atomic_word(atomic_word_key<AddressKey> const& /*cell*/,
                                                               atomic_word_type word) noexcept {
        return AddressKey{std::to_underlying(word)};
    }
};

namespace detail {

struct AddressKeyDoor {
    // The key of the address that pointer holds.  The parameter takes each
    // pointer to an object, a const one or a volatile one.
    [[nodiscard]] static AddressKey key_of(void const volatile* pointer) noexcept {
        return AddressKey{__builtin_bit_cast(std::uintptr_t, pointer)};
    }
};

}  // namespace detail

// The key of the address that pointer holds.  A null pointer gives the key
// of the address zero, which is equal only to the key of a null pointer.
// The key reads no object, so a pointer whose object has ended still gives
// its key.  The address of an object is no constant of the compile, so the
// mint runs only at run time.
template <AddressKeyTarget T>
[[nodiscard]] AddressKey mint_address_key(T const* pointer) noexcept {
    return detail::AddressKeyDoor::key_of(pointer);
}

// The access that a prefetch prepares.  A write asks for the line in the
// state that lets a store change it with no second request.
enum class PrefetchAccess : unsigned char {
    read = 0,
    write = 1,
};

namespace detail {

// The one instruction of a prefetch.  For a write, GCC emits prefetchw only when
// the target names it (-mprfchw).  For each level from x86-64 to x86-64-v4 it
// emits prefetcht0, which asks for a shared copy, and the store then needs a
// second request.  So the arm of x86-64 writes prefetchw itself.  AMD states the
// instruction for each core with the long mode.  An older Intel core reads it as
// a NOP.  It has no locality operand.
template <PrefetchAccess Access, int Locality>
[[gnu::always_inline]] inline void prefetch_line_(void const* address) noexcept {
#if defined(__x86_64__)
    if constexpr (Access == PrefetchAccess::write) {
        __asm__ __volatile__("prefetchw %a0" : : "p"(address));
        return;
    }
#endif
    __builtin_prefetch(address, static_cast<int>(Access), Locality);
}

}  // namespace detail

// Asks the cache for the line that holds the first byte of one object.
// Locality is the third operand of __builtin_prefetch, from 0 to 3: 0 keeps
// the line for one use, and 3 keeps it in each level of the cache.  A write on
// x86-64 has no such choice (detail::prefetch_line_).  The hint changes no value,
// so the program gives the same result with or without it.  The function always
// inlines, so a call gives one instruction.
template <PrefetchAccess Access, int Locality, RefTarget T>
    requires(Access == PrefetchAccess::read || Access == PrefetchAccess::write) && (Locality >= 0 && Locality <= 3)
[[gnu::always_inline]] inline void prefetch(T const& object) noexcept {
    detail::prefetch_line_<Access, Locality>(__builtin_addressof(object));
}

// A temporary ends at the end of the full expression, so its line has no
// later use.
template <PrefetchAccess Access, int Locality, class T>
    requires(!std::is_lvalue_reference_v<T>)
void prefetch(T&& object) = delete("a prefetch of a temporary asks for a line that the full expression ends: "
                                   "prefetch an object that has a name");

// Asks the cache for the line that holds the byte at Offset of one object,
// such as the second line of an object that is wider than one line.  The
// offset is below the size of the object, so the byte is a byte of the
// object.  The hint changes no value, and a call gives one instruction.
template <PrefetchAccess Access, int Locality, std::size_t Offset, RefTarget T>
    requires(Access == PrefetchAccess::read || Access == PrefetchAccess::write) && (Locality >= 0 && Locality <= 3)
         && (Offset < sizeof(T))
[[gnu::always_inline]] inline void prefetch_byte(T const& object) noexcept {
    detail::prefetch_line_<Access, Locality>(
        static_cast<char const*>(static_cast<void const*>(__builtin_addressof(object))) + Offset);
}

template <PrefetchAccess Access, int Locality, std::size_t Offset, class T>
    requires(!std::is_lvalue_reference_v<T>)
void prefetch_byte(T&& object) = delete("a prefetch of a temporary asks for a line that the full expression ends: "
                                        "prefetch an object that has a name");

namespace detail {

// The Ref of a word that a cell gives back to Ref::from_atomic_word.  The key
// proves the word: only a cell builds the key, and the cell holds only words
// that to_atomic_word gave for a Ref of the brand.  So the word names a live
// object and is not null.  RefDoor names this function as a friend.
template <RefTarget T, ::foundation::brand::IsBrand Brand>
[[nodiscard]] constexpr Ref<T, Brand> ref_of_word_(atomic_word_key<Ref<T, Brand>> const& /*key*/, T* word) noexcept {
    return RefDoor::lend<Brand>(*word);
}

}  // namespace detail

// The object of a Box where a Box makes it or ends it: a payload of a
// complete type that is not abstract, with a destructor that does not throw.
// The mints and the end of the object test it.  The test of the size comes
// first, so the two traits never read a type that is only declared.  So an
// owner of a Box of a declared type defines its destructor where the type is
// complete.
template <class T>
concept CompleteBoxPayload =
    BoxPayload<T> && requires { sizeof(T); } && !std::is_abstract_v<T> && std::is_nothrow_destructible_v<T>;

namespace detail {

// True when each read of a byte of an object of T through the address zero
// lies in the null page of foundation/Platform.h, which no process maps.  A
// read of the object of a Box that holds no object then faults, so the read
// doors of the Box test no address.  An empty class has no byte that a read
// reaches, so a call on it would pass with no fault, and its Box keeps the
// test, as the Box of an object of more bytes than the page does.
template <class T>
inline constexpr bool reads_fault_at_null = !std::is_empty_v<T> && sizeof(T) <= ::foundation::null_page_bytes;

}  // namespace detail

// The size and the alignment of a Hole: the facts of a layout of the two
// constants (foundation/alloc/Layout.h), so a size of at least one byte, an
// alignment that is a power of two, and storage of at most kMaxBlockBytes.
template <std::size_t Size, std::size_t Align>
concept HoleShape = ::foundation::alloc::BytesLayoutShape<Size, Align>;

// Box takes a Hole in a constructor, and this header defines Hole after Box.
template <std::size_t Size, std::size_t Align, StoragePlace Place = Alloc>
    requires HoleShape<Size, Align>
class Hole;

// The gate of the mint of a Box from the arguments of its object.  An object that
// lives only in a frame, such as a CallRef, has no Box (StorableObject of
// foundation/core/Storage.h).
template <class T, class Marker, class... Args>
concept CanMintBox =
    CompleteBoxPayload<T> && StorableObject<T> && StoragePlace<Marker> && std::constructible_from<T, Args&&...>;

// A build of the object of a Box of T: a callable that gives a T as a
// prvalue and does not throw, with the allocation capability.  The build
// holds no linear value by value (ArmsHoldNoLinearValue of
// foundation/core/DoorGates.h): the mint calls it one time and ends it, and a
// call is no consume.  The mint lends the build no borrow, so the build has no
// store gate.
template <class T, class Marker, class Build>
concept CanMintBoxBuilt =
    CompleteBoxPayload<T> && StorableObject<T> && StoragePlace<Marker> && ArmsHoldNoLinearValue<Build>
    && ::foundation::linear::LentNothrowCall<Build&&> && std::same_as<::foundation::linear::lent_result_t<Build&&>, T>;

// True when a Box of T is linear: T is complete where the Box is first
// named, and T is linear.  A Box of a linear payload holds a value that a
// path must consume, so the Box is linear too, as each owner of an element
// is.  A Box that a unit first names where T is only declared is not
// linear, so the end of such a Box stops the build when T is linear.
template <class T>
[[nodiscard]] consteval bool is_linear_box_payload() {
    return std::meta::is_complete_type(^^T) && ::foundation::linear::is_linear_type(^^T);
}

// The one fact of linearity of a Box of T: the answer of
// is_linear_box_payload where a unit first names the Box.  The annotation of
// the Box and its two assignments read this variable, so the three agree, and
// no constraint of a member of the Box walks the payload again.
template <class T>
inline constexpr bool is_linear_box = is_linear_box_payload<T>();

// The object of a Box that a path other than a consume can end: a complete
// payload that is not linear, because the end of a linear object drops it.
// The mint of a Hole ends the object.  A word of a Box is not linear, and the
// authority of a word claims each word that it still holds at its own end,
// so the Box of that claim ends the object (the word of a Box).
template <class T>
concept DroppableBoxPayload = CompleteBoxPayload<T> && !is_linear_box_payload<T>();

namespace detail {

// The door of the two mints of a Hole, and the key of the constructors of a
// Hole.  HoleDoor is the one friend of the key.  The door and the key hold
// no template, so no explicit specialization of a template reaches the key.
// The constructor that takes new storage asks for the allocation token beside
// the key.  So a use of namespace detail outside the base gets only a Hole for
// which it holds the token, or a Hole of the storage of a Box that it gives up.
struct HoleDoor;

class [[nodiscard]] HoleKey final {
    friend struct HoleDoor;

    constexpr HoleKey() noexcept {}
    constexpr HoleKey(HoleKey const&) noexcept {}

public:
    HoleKey& operator=(HoleKey const&) = delete("a key of a Hole lives for one construction");
};

struct HoleDoor {
    [[nodiscard]] static constexpr HoleKey key() noexcept { return HoleKey{}; }
};

// The door of mint_box, and the key of the constructor of a Box.  BoxDoor is
// the one friend of the key, and only mint_box calls the door.  The door and
// the key hold no template, so no explicit specialization of a template
// reaches the key.  The constructor that takes the key allocates the storage
// and builds the object itself, and it asks for the allocation token beside the
// key.  So a use of namespace detail outside the base gets no Box of new storage
// without the capability.
struct BoxDoor;

class [[nodiscard]] BoxKey final {
    friend struct BoxDoor;

    constexpr BoxKey() noexcept {}
    constexpr BoxKey(BoxKey const&) noexcept {}

public:
    BoxKey& operator=(BoxKey const&) = delete("a key of a Box lives for one construction");
};

struct BoxDoor {
    [[nodiscard]] static constexpr BoxKey key() noexcept { return BoxKey{}; }
};

// The form of the constructor of a Box that builds its object from a prvalue
// that a callable gives (the mint_box of an arena of
// foundation/core/BumpArena.h).
struct BoxBuild final {};

namespace owner {

// The field of a Box: its object, or null when it holds none.
template <BoxPayload T, StoragePlace Place>
struct BoxState {
    using owner_state_mark = OwnerStateMark;
    // The storage of a Box: the take of its mints and the give of its end read
    // these facts (the facts of foundation/core/Storage.h).  The end of a Box walks
    // the parts of T.  When T is only declared, the walk finds code, and
    // end_elements refuses the end with its message.
    using facts = OneObject<T, Place>;

    T* object = nullptr;

    [[nodiscard]] static constexpr BoxState emptied(BoxState const& /*state*/) noexcept { return BoxState{}; }

    // The emptied state, and only it, holds no object, because each mint
    // builds the object in storage that it holds (the emptied niche of
    // foundation/core/Owner.h).
    [[nodiscard]] static constexpr bool is_emptied(BoxState const& state) noexcept { return state.object == nullptr; }

    // The block of a Box (the blocks of an owner of foundation/core/Storage.h).
    [[nodiscard]] static constexpr HeldBlock<facts> block_of(BoxState const& state) noexcept {
        return HeldBlock<facts>{state.object};
    }
    [[nodiscard]] static constexpr BoxState with_block(BoxState const& /*state*/, HeldBlock<facts> block) noexcept {
        return BoxState{block.first};
    }

    // Ends the object of a state that holds one.  A unit where T is only
    // declared gets one error here, and no error of the size or the
    // destructor of T.
    CRUCIBLE_INLINE static constexpr void end_elements(BoxState const& state) noexcept {
        if constexpr (CompleteBoxPayload<T>) {
            static_assert(!::foundation::linear::is_linear_type(^^T)
                              || ::foundation::linear::is_marked_linear(^^Box<T, Place>),
                          "a Box of a linear payload is linear only when a unit first names the Box where the payload "
                          "is complete: name the Box first after the definition of the payload");
            state.object->~T();
        } else {
            static_assert(false, "a Box ends its object only where the type of the object is complete: define the "
                                 "destructor of the owner where the type is defined");
        }
    }
};

// The field of a Hole: its storage, or null when it holds none.
template <std::size_t Size, std::size_t Align, StoragePlace Place>
struct HoleState {
    using owner_state_mark = OwnerStateMark;
    // The storage of a Hole: the take of its mint and the give of its end read
    // these facts.  They name bytes with no object, so the end of a Hole runs no
    // code of an element.
    using facts = UntypedBytes<Size, Align, Place>;

    void* storage = nullptr;

    [[nodiscard]] static constexpr HoleState emptied(HoleState const& /*state*/) noexcept { return HoleState{}; }

    // The block of a Hole (the blocks of an owner of foundation/core/Storage.h).
    [[nodiscard]] static constexpr HeldBlock<facts> block_of(HoleState const& state) noexcept {
        return HeldBlock<facts>{state.storage};
    }
    [[nodiscard]] static constexpr HoleState with_block(HoleState const& /*state*/, HeldBlock<facts> block) noexcept {
        return HoleState{block.first};
    }
};

}  // namespace owner

}  // namespace detail

// Word of a Box
//
// A channel moves a Box from one thread to another through a ring of cells,
// and a cell holds only a trivially copyable value, which a Box is not.  So
// the producer gives the object of its Box to a BoxWord, and the Box then
// holds no object.  The word goes into a BoxCell, and the ring carries the
// cell.  The consumer opens the cell as a word and gives the word to
// claim_box, which gives a new Box of the same object.
//
// A word is linear: it has no copy, and a move leaves the source empty.  So
// one word names one object, and no copy of a word reaches a second claim.
// The word names an authority in its type, and each door takes the key of
// that authority.  box_word_key<Authority> has one friend, Authority, so only
// a member of the authority builds a key, and only the authority claims the
// words that it made.
//
// claim_box takes the word that the authority gives up, as an rvalue, and
// leaves the word empty.  A named word goes to the claim through std::move,
// and a deleted twin refuses a named word with no move.  The rules
// use-after-move and must-consume refuse a second claim of one name, and a
// claim of an empty word ends the process.  The rule must-consume also
// refuses a path that drops a word, because a word that no claim takes leaks
// its object.  At its own end the authority claims each word that it still
// holds, so the Box of the claim ends the object.
//
// A ring cell copies its value, and a table of a foreign caller keeps it as
// bits, so the cell of a word is trivially copyable.  seal moves the address
// of a word into a cell and leaves the word empty.  open moves the address of
// a cell back into a word and leaves the cell empty.  Each takes the key of
// the authority.  An open of an empty cell, such as a second open of one
// name, ends the process.
//
// A copy of a cell is a second name of the object that no type reads, so
// open is the one door where two words of one object can come from.  So an
// authority opens only a cell that it took out of its ring or its slot: the
// cell of a pop, of the drain and of a push that a full ring refused, or the
// cell that a withdraw took out of a slot.  The cell has no constructor from
// an address, because a byte image of a cell is a cell too: only the key of
// the open guards the object.
//
// An authority that holds a word reads the object through borrow, which
// takes the key and a body.  borrow lends the object to the body for the time
// of the call, and the word keeps the object.  The result of the body holds
// no borrow, and the body stores no borrow outside the call (FrameGates of
// foundation/core/DoorGates.h).  So no Ref of the object outlives the call,
// and no claim after the call can end an object that a Ref still names.  The
// door calls the body through the arm door call_arm of
// foundation/core/DoorGates.h, so a body that reaches a writer of the word
// that it borrows, such as a claim of the word, does not compile.
//
// A table that keeps the cell of an object in a slot for a long time, such as
// the table of handles of the vessel, reads the object through the hatch
// borrow_unchecked of the cell.  The hatch gives a Ref out of the call and
// opens no word.  The table keeps the cell in its slot while a Ref of it
// lives.  The hatch takes the key of a grant (BoxCellUncheckedBorrowKeyGrant),
// and a home owner row names each header that holds a grant.
//
// The end of an authority claims each word that it still holds, and the Box
// of the claim ends the object with no consume.  So only a Box of a payload
// that is not linear gives a word (DroppableBoxPayload).
//
// The empty word holds no object.  A moved word, a claimed word and a sealed
// word are empty, and a claim or a borrow of an empty word ends the process
// through fatal().  The empty cell holds no object too.  A cell of a ring holds it
// before its first write, an opened cell is empty, and an open or an
// unchecked borrow of an empty cell ends the process.
template <class Authority>
    requires std::is_class_v<Authority>
class [[nodiscard]] box_word_key {
    friend Authority;

    // Both constructors are user-provided, so no byte copy and no lifetime
    // start over a buffer builds a key.
    constexpr box_word_key() noexcept {}
    constexpr box_word_key(box_word_key const&) noexcept {}

public:
    box_word_key& operator=(box_word_key const&) = delete("a key of a box word lives for one call of a door");
};

class BoxCellUncheckedBorrowKey;

// The grant of the key of the hatch borrow_unchecked of a box cell.  No
// definition: each header of a table that keeps the cell of an object in a
// slot while a Ref of it lives holds one specialization with its own grant
// tag, whose private member make_ names the table as its friend.  A home owner
// row of utils/rule-table.txt names the headers that hold a specialization.
template <class Grant>
struct BoxCellUncheckedBorrowKeyGrant;

// The key of the hatch borrow_unchecked of a box cell, beside the key of the
// authority of the cell.  Only a grant makes one.  The key is empty, and the
// hatch inlines, so the key costs no instruction.
class [[nodiscard]] BoxCellUncheckedBorrowKey final {
    template <class Grant>
    friend struct BoxCellUncheckedBorrowKeyGrant;

    // Both constructors are user-provided, so no byte copy and no lifetime
    // start over a buffer builds a key.  The copy constructor is private, so a
    // caller that holds no grant copies no key.
    constexpr BoxCellUncheckedBorrowKey() noexcept {}
    constexpr BoxCellUncheckedBorrowKey(BoxCellUncheckedBorrowKey const&) noexcept {}

public:
    BoxCellUncheckedBorrowKey& operator=(BoxCellUncheckedBorrowKey const&) =
        delete("a key of the unchecked borrow serves one call: make the key in the call of the hatch");
};

// Owner door of a Box
//   borrow_owned(key, box) gives the object of a Box for a read, for the life
//   of the Box, to the class that holds the Box as a private member.  The key
//   box_owner_key<Owner> has one friend, Owner, so only a member of Owner
//   builds a key.  It is no public view of a Box: a caller with no key reads
//   the object only in the frames with_view and with_mut.  The owner gives
//   the object out only through its own view doors, and each such door is
//   bound to the owner (CRUCIBLE_LIFETIMEBOUND, and a deleted twin for an
//   rvalue owner).  So the kind stale-borrow of the rule view-escape refuses
//   a read of a view of the owner after an assignment to the owner, after the
//   end of the owner, and after the end of the destination of a move of the
//   owner.  A move of the owner moves the Box, so the object stays alive in
//   the destination.  The door writes nothing, so a write of the object keeps
//   the frame with_mut.
template <class Owner>
    requires std::is_class_v<Owner>
class [[nodiscard]] box_owner_key {
    friend Owner;

    // Both constructors are user-provided, so no byte copy and no lifetime
    // start over a buffer builds a key.
    constexpr box_owner_key() noexcept {}
    constexpr box_owner_key(box_owner_key const&) noexcept {}

public:
    box_owner_key& operator=(box_owner_key const&) = delete("a key of the owner door of a Box lives for one call");
};

// A callable that takes the object of a word of T as T& with no throw, and
// that gives void or a value that borrows only from calls.
template <class Body, class T>
concept BoxWordCallable =
    ::foundation::linear::LentNothrowCall<Body&&, T&>
    && (std::is_void_v<detail::body_result_t<Body&&, T&>> || BorrowsOnlyFromCalls<detail::body_result_t<Body&&, T&>>);

// The body of the borrow of a word of T: a callable of BoxWordCallable that
// passes the gates of a frame body (FrameGates of foundation/core/DoorGates.h).
template <class Body, class T>
concept BoxWordBody = LentElement<T> && BoxWordCallable<Body, T> && FrameGates<Body>;

// The object of a Box, given to the words of one authority (the word of a
// Box).  Only a Box and the open of a cell build a word that holds an object.
// Only a Box takes the object of a word, and only a member of the authority
// borrows it or seals it into a cell.  The word is linear, so no copy of it
// names the object a second time, and no lifetime start over bytes builds
// one.  A word owns the object behind its pointer, as the Box that made it
// did, so it moves between threads as its payload does.  The authority names
// no object that the word holds, and it can be a class that its own body
// names while it is incomplete, so the mark names only the position of the
// payload (foundation/Transfer.h, rule 6).
template <BoxPayload T, class Authority>
    requires std::is_class_v<Authority>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]]
                   [[= ::foundation::transfer::by_arguments<0>{}]] BoxWord {
    template <BoxPayload U, OwnerPlace Place>
    friend class Box;
    friend class BoxCell<T, Authority>;

    T* object_ = nullptr;

    [[nodiscard]] constexpr explicit BoxWord(T* object) noexcept : object_{object} {}

    // Gives the object to the Box of a claim, and the word is then empty.
    [[nodiscard]][[= ::foundation::linear::detach_door{}]] constexpr T* detach_() && noexcept {
        T* const object = object_;
        object_ = nullptr;
        return object;
    }

public:
    // The empty word.
    [[nodiscard]] constexpr BoxWord() noexcept = default;

    // The move leaves the source empty, so a claim of the moved name ends the
    // process and frees no object a second time.
    [[nodiscard]] constexpr BoxWord(BoxWord&& other) noexcept : object_{other.object_} { other.object_ = nullptr; }

    BoxWord(BoxWord const&) = delete("a word names its object alone: a copy would let two claims free the object");
    BoxWord&
    operator=(BoxWord const&) = delete("a word names its object alone: a copy would let two claims free the object");
    BoxWord& operator=(BoxWord&&) =
        delete("an assignment would drop the object of the target word: claim or seal the target first");
    ~BoxWord() = default;

    // True for the empty word.
    [[nodiscard]] constexpr bool is_empty() const noexcept { return object_ == nullptr; }

    // Lends the object of the word to body as T& for the time of the call,
    // for a member of the authority of the key, and gives the result of body
    // (the word of a Box).  The word keeps the object, so a borrow is no
    // claim, and the authority can borrow one word many times.  The empty
    // word ends the process through fatal().  Complexity: one test of the
    // pointer, and the cost of the body.
    template <class Body>
        requires BoxWordBody<Body, T>
    [[= ::foundation::linear::borrow_match{}]] constexpr auto borrow(box_word_key<Authority> const& /*key*/,
                                                                     Body&& body) const noexcept {
        if (object_ == nullptr) [[unlikely]] {
            fatal("a borrow of the empty box word: no Box gave an object to the word");
        }
        return ::foundation::core::call_arm(*this, static_cast<Body&&>(body), *object_);
    }

    // A borrow with no body would give a Ref out of the call, and a claim of
    // the word after the call would end the object that the Ref names.
    void borrow(box_word_key<Authority> const& key) const = delete(
        "a borrow of a box word gives no Ref out of the call, because a claim of the word after the call ends "
        "the object that the Ref names: lend the object to a body with word.borrow(key, body)");

    // A body whose result holds a borrow that is no loan of a call binds to this
    // overload, so the refusal gives its reason.
    template <class Body>
        requires ::foundation::linear::LentNothrowCall<Body&&, T&> && (!BoxWordCallable<Body, T>) && FrameGates<Body>
    void borrow(box_word_key<Authority> const& key, Body&& body) const = delete(CRUCIBLE_FRAME_RESULT_REFUSAL);

    template <class Body>
        requires LinearBody<Body>
    void borrow(box_word_key<Authority> const& key, Body&& body) const = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    template <class Body>
        requires StoringElementOf<Body, T> && ::foundation::linear::LentCall<Body&&, T&>
    void borrow(box_word_key<Authority> const& key, Body&& body) const = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // Moves the object of the word into a cell, for a member of the authority
    // of the key, and the word is then empty (the word of a Box).  The empty
    // word gives the empty cell.  Complexity: two stores of a pointer.
    [[nodiscard]] constexpr BoxCell<T, Authority> seal(box_word_key<Authority> const& /*key*/) && noexcept {
        BoxCell<T, Authority> cell{};
        cell.object_ = object_;
        object_ = nullptr;
        return cell;
    }

    // A named word stays with the authority after the seal, so a claim of the
    // name and a claim of the open of the cell would free the object two
    // times.
    void seal(box_word_key<Authority> const& key) const& = delete(
        "seal takes the word that the authority gives up and leaves the word empty, so no claim of the name frees "
        "the object again: pass std::move(word)");
};

// The cell of a word of a Box (the word of a Box): the address of the object
// of a word, as a trivially copyable value that a ring cell or the bits of a
// slot hold.  Only seal of a word writes an address into a cell, and only
// open of a cell, with the key of the authority, gives the address back to a
// word.  The cell has no constructor from an address.  A copy of a cell names
// the same object, so the authority opens only a cell that it took out of
// its ring or its slot (the word of a Box).  The mark names only the position
// of the payload, as the mark of the word does (foundation/Transfer.h, rule
// 6).
template <BoxPayload T, class Authority>
    requires std::is_class_v<Authority>
class[[= ::foundation::transfer::by_arguments<0>{}]] BoxCell {
    friend class BoxWord<T, Authority>;

    T* object_ = nullptr;

public:
    // The empty cell.
    constexpr BoxCell() noexcept = default;

    // True for the empty cell.
    [[nodiscard]] constexpr bool is_empty() const noexcept { return object_ == nullptr; }

    // Moves the object of the cell into a word, for a member of the authority
    // of the key, and the cell is then empty.  A copy of the cell still names
    // the object, so the authority opens only a cell that it took out of its
    // ring or its slot: the cell of a pop, of the drain and of a push that a
    // full ring refused, or the cell that a withdraw took out of a slot.  No
    // copy of such a cell stays where a second open can find it.  The empty
    // cell, such as a cell that the authority opened before, ends the process
    // through fatal().  Complexity: one test and two stores of a pointer.
    [[nodiscard]] constexpr BoxWord<T, Authority> open(box_word_key<Authority> const& /*key*/) && noexcept {
        if (object_ == nullptr) [[unlikely]] {
            fatal("an open of the empty box cell: no seal gave a word to the cell, or the authority opened it before");
        }
        T* const object = object_;
        object_ = nullptr;
        return BoxWord<T, Authority>{object};
    }

    // A named cell stays with the authority after the open, so a second open
    // of the name would give a second word of the object.
    void open(box_word_key<Authority> const& key) const& = delete(
        "open takes the cell that the authority gives up and leaves the cell empty, so no second open of the name "
        "gives a second word: pass std::move(cell)");

    // The hatch of the borrow: the object of the cell as a Ref with the fresh
    // brand of the call, for a member of the authority of the key.  The hatch
    // opens no word.  The Ref outlives the call, and no type keeps the cell in
    // its slot while the Ref lives.  So an open and a claim of the cell end the
    // object that the Ref names, and no rule refuses a read after them.  The
    // one caller is the handle table of the vessel
    // (vessel/torch/vigil_handles.h).  The table lends the Vigil to each op of
    // a recording from the cell of its slot.  The slot protocol keeps the cell
    // in the slot while a Ref of it lives, and the table opens only the cell
    // that a withdraw took out of the slot.  The hatch also takes a key that
    // only a grant of BoxCellUncheckedBorrowKeyGrant makes, and the one
    // specialization of the grant is in that header.  The empty cell ends the
    // process through fatal().  The pack refuses each explicit argument, so no
    // caller names the brand.
    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0)
    [[nodiscard]] constexpr Ref<T, ::foundation::brand::undeducible_brand_t<Fresh>>
    borrow_unchecked(box_word_key<Authority> const& /*key*/,
                     BoxCellUncheckedBorrowKey const& /*grant*/) const noexcept {
        if (object_ == nullptr) [[unlikely]] {
            fatal("a borrow of the empty box cell: no seal gave a word to the cell");
        }
        return detail::RefDoor::lend<Fresh>(*object_);
    }

    // The hatch takes the key of the authority, which only a member of the
    // authority builds, and the key of a grant of the hatch.
    void borrow_unchecked() const = delete(
        "the unchecked borrow of a box cell takes the key of the authority of the cell, which only a member of the "
        "authority builds, and the key of a grant of the hatch");
    void borrow_unchecked(box_word_key<Authority> const& key) const = delete(
        "the unchecked borrow of a box cell takes the key of a grant of the hatch beside the key of the authority: "
        "only the header of a table that keeps the cell in its slot while a Ref of it lives holds a grant");
};

// The core of foundation/core/Owner.h gives the moves and the end of a Box.
// A Box of a linear payload is linear, and it has no move assignment,
// because the assignment ends the payload that the target holds.  A Box owns
// its object alone, so it moves between threads as its payload does
// (foundation/Transfer.h).
template <BoxPayload T, OwnerPlace Place>
class [[nodiscard]][[= ::foundation::linear::linear_when<is_linear_box<T>>]][[= ::foundation::transfer::by_arguments{}]]
    Box final : public OwnerCore<detail::owner::BoxState<T, detail::block_place_t<Place>>, Box<T, Place>> {
    static_assert(!::foundation::linear::is_loan_key_class(^^T),
                  "a Box of a LoanKey would carry the key past the frame that lent it (the dispatch brand of "
                  "foundation/core/Frame.h)");

    using BlockPlace = detail::block_place_t<Place>;
    using State = detail::owner::BoxState<T, BlockPlace>;
    using Core = OwnerCore<State, Box>;
    // The proof that the caller of a mint holds the token of the place.
    using Right = detail::PlaceRight<typename State::facts::place>;

    // A moved-from or consumed Box holds no object.  The use-after-move
    // guard refuses a use of it that it can see.  A read that slips past the
    // guard, through a second name, reads the object at the address zero.
    // For an object in the null page (reads_fault_at_null), that read
    // faults, so the door tests no address.  For each other object, each
    // build tests the address here.  The door always inlines, so the cold
    // path of each read calls the fatal exit itself.  A split part of the
    // door that two reads of one unit share would put a call of that part,
    // not of the fatal exit, on the cold path.
    [[nodiscard]] CRUCIBLE_INLINE T* held_() const noexcept {
        if constexpr (!detail::reads_fault_at_null<T>) {
            return given_object_();
        } else {
            return this->state_.object;
        }
    }

    // The object of a Box that a door reads or gives away, with a test of the
    // address in each build and at each size.  A door that gives the address
    // to a Hole or to a word reads no byte of the object before it, so no
    // fault would stop it.
    [[nodiscard]] CRUCIBLE_INLINE T* given_object_() const noexcept {
        if (this->state_.object == nullptr) [[unlikely]] {
            fatal("a borrow of a Box that holds no object: the Box was moved from or consumed");
        }
        return this->state_.object;
    }

    // The mint of a Hole from a Box calls vacate_ through the constructor of
    // the Hole.  Hole is a class template, so no unit outside its home can
    // specialize it.
    template <std::size_t Size, std::size_t Align, StoragePlace HolePlace>
        requires HoleShape<Size, Align>
    friend class Hole;

    // Ends the object and gives the storage to a Hole.  The Box holds no object
    // before the end of the object starts, so code of the object that reaches
    // the Box finds no ended object.  The facts of a Hole name no object, so the
    // storage of an object that holds a secret takes its clear here.
    [[nodiscard]] void* vacate_() noexcept {
        T* const object = given_object_();
        this->state_.object = nullptr;
        object->~T();
        detail::clear_ended_<typename State::facts>(object);
        return static_cast<void*>(object);
    }

    // The object of a word that a claim takes.  The empty word holds none.
    [[nodiscard]] static T* claimed_(T* object) noexcept {
        if (object == nullptr) [[unlikely]] {
            fatal("a claim of the empty box word: no Box gave an object to the word");
        }
        return object;
    }

    // The object of a Box in the frame of its door (the frame of a Box), with
    // the key that only a frame door builds.  A Box with no object ends the
    // process here, because a moved-from Box can still come to the door.
    [[nodiscard]] friend T& frame_object_(detail::FrameKey const& /*key*/, Box& box) noexcept { return *box.held_(); }

    // The owner door reads the object for the owner of the key (the owner
    // door of a Box).
    template <class Owner, BoxPayload U, OwnerPlace End>
        requires std::is_class_v<Owner>
    friend U const& borrow_owned(box_owner_key<Owner> const& key, Box<U, End> const& box) noexcept;

public:
    // Takes the storage of T from the storage door with the right of the caller,
    // and builds the object from the arguments in it.  The constructor is
    // always inline, so the take and the build lie in one function, its mint.
    // Only mint_box holds the key.  An explicit specialization of this
    // constructor is a specialization of Box outside its home, and the rule
    // specialization-home refuses it in each build.
    template <class... Args>
        requires CompleteBoxPayload<T> && std::constructible_from<T, Args&&...>
    [[nodiscard]]
    CRUCIBLE_INLINE explicit Box(detail::BoxKey const& /*key*/, Right const& right, Args&&... args) noexcept
        : Core{State{::new(detail::take_storage_<typename State::facts>(right)) T(static_cast<Args&&>(args)...)}} {}

    // Builds the object from the arguments in the storage of a Hole of the
    // size and the alignment of T, with no call of the allocation door.  The
    // Hole is then empty, and a Hole that holds no storage ends the process
    // through fatal().  Only mint_box holds the key.  The shape of the Hole
    // is a parameter of this template, so a Box of a declared type names no
    // size of T.  The Hole has the place of this Box, so the block goes back to
    // the place that gave it.
    template <std::size_t Size, std::size_t Align, class... Args>
        requires CompleteBoxPayload<T> && (Size == sizeof(T)) && (Align == alignof(T))
              && std::constructible_from<T, Args&&...>
    [[nodiscard]] explicit Box(detail::BoxKey const& /*key*/, Hole<Size, Align, BlockPlace>&& hole,
                               Args&&... args) noexcept
        : Core{State{::new(std::move(hole).detach_()) T(static_cast<Args&&>(args)...)}} {
        static_assert(detail::SameStorage<typename State::facts,
                                          typename detail::owner::HoleState<Size, Align, BlockPlace>::facts>,
                      "a Box gives the block of its Hole back with its own facts, so the two name one layout");
    }

    // Takes the storage of T from the storage door with the right of the caller,
    // and builds in it the T that build gives as a prvalue.  The guaranteed
    // elision builds the object in place, so a T that cannot move and that only a
    // door builds, such as an arena, fits a Box.  Always inline, as the
    // constructor from arguments.  Only a mint holds the key.
    template <class Build>
        requires CompleteBoxPayload<T> && ::foundation::linear::LentNothrowCall<Build&&>
              && std::same_as<::foundation::linear::lent_result_t<Build&&>, T>
    [[nodiscard]] CRUCIBLE_INLINE explicit Box(detail::BoxKey const& /*key*/, Right const& right,
                                               detail::BoxBuild /*form*/, Build&& build) noexcept
        : Core{State{::new(detail::take_storage_<typename State::facts>(right))
                         T(::foundation::linear::call_lent(static_cast<Build&&>(build)))}} {}

    // Builds the T of build, as the constructor above, in the storage that a take
    // with a refusal gave.  Only try_mint_box_built holds the key, and it gives the
    // storage of its take with no path between the two.
    template <class Build>
        requires CompleteBoxPayload<T> && ::foundation::linear::LentNothrowCall<Build&&>
              && std::same_as<::foundation::linear::lent_result_t<Build&&>, T>
    [[nodiscard]] CRUCIBLE_INLINE explicit Box(detail::BoxKey const& /*key*/, detail::BoxBuild /*form*/, T* storage,
                                               Build&& build) noexcept
        : Core{State{::new(storage) T(::foundation::linear::call_lent(static_cast<Build&&>(build)))}} {}

    // A Box of the object of a word of the authority of the key (the word of
    // a Box), and the word then holds no object.  claim_box calls it.  The
    // empty word ends the process through fatal().  An explicit
    // specialization of this constructor is a specialization of Box outside
    // its home, as above.
    template <class Authority>
        requires std::same_as<Place, Alloc>
    [[nodiscard]] explicit Box(BoxWord<T, Authority>&& word, box_word_key<Authority> const& /*key*/) noexcept
        : Core{State{claimed_(std::move(word).detach_())}} {}

    // The empty value of an Option of a Box: no object, with the key that
    // only the storage of an Option builds (the emptied niche of
    // foundation/core/Owner.h).  The Box has no public default constructor,
    // so a caller holds an empty Box only after a move or a consume.
    constexpr explicit Box(emptied_key<Box> const& /*key*/) noexcept {}

    // True when the Box holds no object: the empty value of an Option of a
    // Box, with the key that only the storage of an Option builds.  The test
    // is the statement of the state on the state of this Box.
    [[nodiscard]] constexpr bool is_emptied(emptied_key<Box> const& /*key*/) const noexcept {
        return State::is_emptied(this->state_);
    }

    // Gives the object to a word of the authority of the key, and the Box
    // then holds no object (the word of a Box).  A Box that holds no object
    // ends the process through fatal().  The end of an authority ends the
    // object of each word that it holds with no consume, so a Box of a linear
    // payload gives no word.  A word names no place, and a claim gives a Box on the
    // heap, so only such a Box gives a word.
    template <class Authority>
        requires DroppableBoxPayload<T> && std::same_as<Place, Alloc>
    [[nodiscard]] BoxWord<T, Authority> release_to_word(box_word_key<Authority> const& /*key*/) && noexcept {
        T* const object = given_object_();
        this->state_.object = nullptr;
        return BoxWord<T, Authority>{object};
    }

    // The assignment ends the object that this Box holds after it takes
    // other, so other can live inside that object.  A linear object must not
    // end that way, so a Box of a linear payload has no assignment.  The two
    // assignments read is_linear_box, the one fact of linearity that the Box
    // fixes where a unit first names it, and they walk no payload.  GCC checks
    // the constraints of each member function again when a later read lists
    // the members of a class, so a walk of the payload here could reach a
    // member read of a node that holds this Box, which is still open.  A Box
    // that a unit names early is thus not linear, and the end of its object
    // stops the build when the payload is linear.
    //
    // The moves and the end are always inline, as the mint is.  With no mark, GCC
    // makes each of them a call in a large caller, and the Box then lives in
    // memory.  The end holds a test, the end of the object and the push of its
    // block.  The end of the object has no mark of its own, so the end of a large
    // object is a call.  The end of an Option or of a Result of a Box has no mark
    // either: it is large next to a call.
    [[nodiscard, gnu::always_inline]] Box(Box&&) noexcept
        requires(!StayingPlace<Place>)
    = default;
    [[gnu::always_inline]] ~Box() = default;
    [[gnu::always_inline]] Box& operator=(Box&&) noexcept
        requires(!is_linear_box<T> && !StayingPlace<Place>)
    = default;
    Box& operator=(Box&&)
        requires(is_linear_box<T>)
    = delete("an assignment ends the linear payload that the target Box holds, and a linear value must not be "
             "dropped: consume the target first, or build a new Box");

    Box(Box const&) = delete("a Box owns its object alone: a copy would free the object two times");
    Box& operator=(Box const&) = delete("a Box owns its object alone: a copy would free the object two times");

    CRUCIBLE_OWNER_OF_A_MEMBER(Box, Box<T, End>);

    // A Box of a different place binds to this constructor, so the refusal gives its
    // reason.  An assignment of such a Box converts through it, so it gives the same
    // reason with no operator of its own.  The names of two scope brands read the same
    // in a message of the compiler.
    template <StoragePlace Other>
        requires(!std::same_as<Other, BlockPlace>)
    Box(Box<T, Other>&&) = delete(
        "a Box gives its storage back to the place that gave it, so no Box of a different place goes into this one, and "
        "each heap scope is a place of its own: mint the object in the place of this Box, or move the object out with "
        "consume");

    // False after a move or a consume of this Box.  A door that keeps the Box of its
    // caller tests it, because the read of an object at the address zero gives no text.
    [[nodiscard]] constexpr bool holds_object() const noexcept { return this->state_.object != nullptr; }

    [[nodiscard]] T& operator*() & noexcept { return *held_(); }
    [[nodiscard]] T const& operator*() const& noexcept { return *held_(); }
    [[nodiscard]] T* operator->() & noexcept { return held_(); }
    [[nodiscard]] T const* operator->() const& noexcept { return held_(); }

    // A Box gives no Ref of its object.  A Ref outlives the call that gives
    // it, so a move assignment or the end of the Box would end the object
    // that a kept Ref names.  The frame door with_mut and the read frame
    // with_view lend the object for the time of a call, and their result
    // borrows only from calls.
    template <class... Arguments>
    void view(Arguments&&... arguments) const =
        delete("a Box gives no Ref of its object, because a later move or end of the Box ends the object that the Ref "
               "names: lend the object with with_mut(std::move(box), body) or with_view(box, body)");

    // Moves the object out, destroys the moved-from object, and frees the
    // storage.  The Box holds no object before the move starts, so code of the
    // object that reaches the Box changes no object that moves.  A consume of
    // a Box that holds no object reads the object at the address zero, which
    // faults for an object in the null page (reads_fault_at_null), and each
    // build tests the address of each other object.  The constraint reads T
    // only at a call, because consume is a template.  So an Option of a Box of
    // a declared type can read the members of the Box with no error.
    // A Box that ends with its holder gives no object away (the owner of a member of
    // foundation/core/Storage.h).
    template <class Payload = T>
        requires std::same_as<Payload, T> && std::is_nothrow_move_constructible_v<Payload> && StoragePlace<Place>
    [[nodiscard]] T consume() && noexcept {
        if constexpr (!detail::reads_fault_at_null<T>) {
            if (this->state_.object == nullptr) [[unlikely]] {
                fatal("consume of a Box that holds no object: the Box was moved from or consumed");
            }
        }
        State held = this->take_state_();
        T taken(static_cast<T&&>(*held.object));
        Core::release_held_(held);
        return taken;
    }

    T& operator*() && = delete("a borrow of a temporary Box dangles at the end of the full expression");
    T const& operator*() const&& = delete("a borrow of a temporary Box dangles at the end of the full expression");
    T* operator->() && = delete("a borrow of a temporary Box dangles at the end of the full expression");
    T const* operator->() const&& = delete("a borrow of a temporary Box dangles at the end of the full expression");
};

// The owner door of a Box (the owner door of a Box): the object of box for a
// read, bound to box.  A Box with no object ends the process, as the frames
// do.  Complexity: O(1).
template <class Owner, BoxPayload U, OwnerPlace End>
    requires std::is_class_v<Owner>
[[nodiscard]] U const& borrow_owned(box_owner_key<Owner> const& /*key*/,
                                    Box<U, End> const& box CRUCIBLE_LIFETIMEBOUND) noexcept {
    return *box.held_();
}

// A temporary Box ends its object at the end of the full expression.
template <class Owner, BoxPayload U, OwnerPlace End>
    requires std::is_class_v<Owner>
void borrow_owned(box_owner_key<Owner> const& key, Box<U, End> const&& box) =
    delete("the owner door of a Box gives a borrow of its object, and a temporary Box ends the object at the end of "
           "the full expression: name the Box");

// The storage has the size and the alignment of T, and the destructor of
// the Box gives it back with the same two values.  The door never gives a
// null pointer.  An argument list that does not build a T, and a token that
// names no place, fail the gate at the call.  The Box is an owner in the place of
// its token.  The mint is always inline: the arguments then go into the object
// in registers, and not through the stack of a call.
template <class T, class Marker, class... Args>
    requires CanMintBox<T, Marker, Args...>
[[nodiscard]] CRUCIBLE_INLINE Box<T, Marker> mint_box(Marker allocation, Args&&... args) noexcept {
    return Box<T, Marker>{detail::BoxDoor::key(), static_cast<Marker&&>(allocation), static_cast<Args&&>(args)...};
}

// The Box of the T that build gives as a prvalue.  The guaranteed elision
// builds the object in the storage of the Box, so a T that cannot move and
// that only a mint makes fits a Box: the build calls the mint.  A build that
// gives another type, or that can throw, and a token that names no place, fail
// the gate at the call.
template <class T, class Marker, class Build>
    requires CanMintBoxBuilt<T, Marker, Build>
[[nodiscard]] Box<T, Marker> mint_box_built(Marker allocation, Build&& build) noexcept {
    ::foundation::linear::lend_kept(build);
    return Box<T, Marker>{detail::BoxDoor::key(), static_cast<Marker&&>(allocation), detail::BoxBuild{},
                          static_cast<Build&&>(build)};
}

// The result of a try mint of a Box: the Box, or the reason that the door gave no
// storage.
template <class T, StoragePlace Place = Alloc>
using BoxTake = Result<Box<T, Place>, ::foundation::alloc::AllocError>;

// The try form of mint_box_built, for an object whose caller goes on when the host
// has no memory (the fallible doors of foundation/alloc/Layout.h).  The build runs
// only after the storage came.
template <class T, class Marker, class Build>
    requires CanMintBoxBuilt<T, Marker, Build>
[[nodiscard]] BoxTake<T, Marker> try_mint_box_built(Marker allocation, Build&& build) noexcept {
    ::foundation::linear::lend_kept(build);
    using Facts = typename detail::owner::BoxState<T, Marker>::facts;
    CRUCIBLE_TRY(storage, detail::try_take_storage_<Facts>(static_cast<Marker&&>(allocation)));
    return BoxTake<T, Marker>{
        Box<T, Marker>{detail::BoxDoor::key(), detail::BoxBuild{}, storage, static_cast<Build&&>(build)}};
}

// A build that holds a linear value by value binds to these overloads, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
template <class T, class Marker, class Build>
    requires LinearBody<Build>
void mint_box_built(Marker /*allocation*/, Build&& build) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
template <class T, class Marker, class Build>
    requires LinearBody<Build>
void try_mint_box_built(Marker /*allocation*/, Build&& build) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// The Box of the object of a word that the authority gives up (the word of a
// Box).  The word holds no object after the claim, so a second claim of it
// ends the process.
template <BoxPayload T, class Authority>
[[nodiscard]] Box<T> claim_box(BoxWord<T, Authority>&& word, box_word_key<Authority> const& key) noexcept {
    return Box<T>{std::move(word), key};
}

// A named word stays with the authority after the call, so a second claim of
// the same name would end the object of the first Box again.  This twin
// refuses a named word and a const one, which the claim cannot empty.
template <class Word, class Authority>
    requires(std::is_lvalue_reference_v<Word> || std::is_const_v<std::remove_reference_t<Word>>)
             && ::foundation::reflect::IsInstanceOf<std::remove_cvref_t<Word>, ^^BoxWord>
void claim_box(Word&& word, box_word_key<Authority> const& key) =
    delete("claim_box takes the word that the authority gives up and leaves the word empty, so no second claim of the "
           "name frees the object again: pass std::move(word)");

// Frame of a Box
//   with_mut(std::move(box), body) is the frame door of a Box, in the form of
//   the doors of the owners on the heap (foundation/core/Frame.h).  The Box
//   moves into the frame of the door, body gets the object as T& for the time
//   of the call, and the door gives the Box back: alone for a body that gives
//   void, and after the result in a Record for each other body.  While the
//   body runs, the caller holds no name for the object: the name that it
//   moved from holds no object.  So no code ends the object, moves it, or
//   gives its storage to a Hole while the body holds the reference, also in a
//   function that the body calls.
//
//   The door calls the body through the arm door call_arm of
//   foundation/core/DoorGates.h, so a body that reaches a writer of a Box of
//   the type of the frame, such as the name of the caller, does not compile.
//   The result of the body borrows only from calls (BorrowsOnlyFromCalls of
//   foundation/core/Choice.h), so no reference to the object leaves the frame.  A
//   Box with no object ends the process at the door.  In the Release code, a body
//   that reads the object costs what operator-> costs, and a body that writes it
//   adds one store of the pointer of the Box: the move back.

// A callable that takes the object of a Box of T as T& with no throw, and
// that gives void or a value that borrows only from calls and fits a Record, so the
// value leaves the frame with the Box.
template <class Body, class T>
concept BoxFrameCallable = ::foundation::linear::LentNothrowCall<Body&&, T&>
                        && (std::is_void_v<detail::body_result_t<Body&&, T&>>
                            || (BorrowsOnlyFromCalls<detail::body_result_t<Body&&, T&>>
                                && RecordElement<std::remove_cv_t<detail::body_result_t<Body&&, T&>>>));

// The body of the frame door of a Box of T: a callable of BoxFrameCallable
// that passes the gates of a body (FrameGates of
// foundation/core/DoorGates.h).  It holds no linear value by value, and it
// stores no borrow outside the frame.
template <class Body, class T>
concept BoxFrameBody = LentElement<T> && BoxFrameCallable<Body, T> && FrameGates<Body>;

// The arguments of a frame door of a Box with arguments (the frame of a Box
// with arguments, below): at least one.  Args holds the type that the door
// deduces for each argument, so an lvalue gives a reference type and an
// rvalue gives the type of the value.
template <class... Args>
concept BoxFrameArguments = (sizeof...(Args) > 0);

// A callable that takes the object of a Box of T as T& and then each argument
// with its value category with no throw, and that gives void or a value that
// borrows only from calls and fits a Record.
template <class Body, class T, class... Args>
concept BoxFrameCallableWith =
    ::foundation::linear::LentNothrowCall<Body&&, T&, Args...>
    && (std::is_void_v<::foundation::linear::lent_result_t<Body&&, T&, Args...>>
        || (BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<Body&&, T&, Args...>>
            && RecordElement<std::remove_cv_t<::foundation::linear::lent_result_t<Body&&, T&, Args...>>>));

// An argument of a frame of a Box of T with arguments that gives the body no
// writer of a Box of T and no erased object (GivesNoWriterOf of
// foundation/core/DoorGates.h).  The read frame needs the gate, because its
// Box stays with the caller.  The Box of the write frame moves into the frame
// before the body runs, so no argument names it there.  The write frame states
// the same gate, so each frame door of a Box has one type rule, as the arm
// gate has.
template <class Arg, class T, class Place = Alloc>
concept GivesNoBoxWriter = GivesNoWriterOf<Arg, Box<T, Place>>;

// The body of the frame door of a Box of T with arguments: the gates of
// BoxFrameBody, with the arguments after the object, and the gate of each
// argument (GivesNoBoxWriter).
template <class Body, class T, class Place, class... Args>
concept BoxFrameBodyWith = LentElement<T> && BoxFrameCallableWith<Body, T, Args...> && FrameGates<Body>
                        && (GivesNoBoxWriter<Args, T, Place> && ...);

// The type that the frame door of a Box of T with arguments gives back.
template <class Body, class T, class Place, class... Args>
using box_frame_return_with_t =
    detail::frame_return_t<::foundation::linear::lent_result_t<Body&&, T&, Args...>, Box<T, Place>>;

// A body whose result does not leave the frame: the refused twin of the door
// binds to it.  It holds no linear value by value (ArmsHoldNoLinearValue of
// foundation/core/DoorGates.h), so it is apart from the linear twin.
template <class Body, class T>
concept RefusedBoxFrameBody =
    ::foundation::linear::LentNothrowCall<Body&&, T&> && (!BoxFrameCallable<Body, T>) && ArmsHoldNoLinearValue<Body>;

// A body of a door of a Box of T that takes Object, T& or T const&, and that
// holds a linear value by value (LinearBody of foundation/core/DoorGates.h):
// the linear twin of each door binds to it.
template <class Body, class Object>
concept LinearBoxBody = LinearBody<Body>;

// A body of the frame door of a Box of T whose result leaves the frame, and
// that stores a borrow outside the frame (StoringBody of
// foundation/core/DoorGates.h): the store twin of the door binds to it.  The
// capture facts come before the call.  A body with a refused result binds to the
// result twin alone.
template <class Body, class T>
concept StoringBoxFrameBody = StoringElementOf<Body, T> && BoxFrameCallable<Body, T>;

// The type that the frame door of a Box of T gives back for a body.
template <class Body, class T, class Place>
using box_frame_return_t = detail::frame_return_t<detail::body_result_t<Body&&, T&>, Box<T, Place>>;

// The frame door of a Box (the definition below).  BoxFrameKeyDoor names it
// as a friend, so this declaration stands before the door.
template <BoxPayload T, StoragePlace Place, class Body>
    requires DroppableBoxPayload<T> && BoxFrameBody<Body, T>
[[nodiscard]] box_frame_return_t<Body, T, Place> with_mut(Box<T, Place>&& box, Body&& body) noexcept;

// The frame door of a Box with arguments (the definition below).
template <BoxPayload T, StoragePlace Place, class Body, class... Args>
    requires DroppableBoxPayload<T> && BoxFrameArguments<Args...> && BoxFrameBodyWith<Body, T, Place, Args...>
[[nodiscard]] box_frame_return_with_t<Body, T, Place, Args...> with_mut(Box<T, Place>&& box, Body&& body,
                                                                        Args&&... args) noexcept;

// The door of the frame door of a Box to the key of the frame doors (the
// doors of the owners above foundation/core/Frame.h).  Its one member is
// private, and the two forms of the frame door are its friends.  The
// invariant: the frame door reads the object of the Box that moves into its
// frame, and the Box owns that object alone.  A home owner row of
// utils/rule-table.txt keeps this definition in this header.
class BoxFrameKeyDoor final : ::foundation::NoObject<BoxFrameKeyDoor> {
    template <BoxPayload T, StoragePlace Place, class Body>
        requires DroppableBoxPayload<T> && BoxFrameBody<Body, T>
    friend auto ::foundation::core::with_mut(Box<T, Place>&& box, Body&& body) noexcept
        -> box_frame_return_t<Body, T, Place>;
    template <BoxPayload T, StoragePlace Place, class Body, class... Args>
        requires DroppableBoxPayload<T> && BoxFrameArguments<Args...> && BoxFrameBodyWith<Body, T, Place, Args...>
    friend auto ::foundation::core::with_mut(Box<T, Place>&& box, Body&& body, Args&&... args) noexcept
        -> box_frame_return_with_t<Body, T, Place, Args...>;

    // The key of the frame doors, for the object of a Box in the frame.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }
};

// The frame door of a Box (the frame of a Box).  Complexity: O(1), and the
// cost of the body.
template <BoxPayload T, StoragePlace Place, class Body>
    requires DroppableBoxPayload<T> && BoxFrameBody<Body, T>
[[= ::foundation::linear::borrow_match{}]] [[nodiscard]] box_frame_return_t<Body, T, Place>
    with_mut(Box<T, Place>&& box, Body&& body) noexcept {
    using Given = detail::body_result_t<Body&&, T&>;
    // The test of the object comes before the move, so no fatal path stands
    // between the move in and the move out, and the optimizer can drop the
    // store of the moved-from Box when the body does not read it.
    T& object = frame_object_(BoxFrameKeyDoor::key_(), box);
    Box<T, Place> held{std::move(box)};
    if constexpr (std::is_void_v<Given>) {
        ::foundation::core::call_arm(held, static_cast<Body&&>(body), object);
        return held;
    } else {
        return detail::frame_return_t<Given, Box<T, Place>>{
            ::foundation::core::call_arm(held, static_cast<Body&&>(body), object), std::move(held)};
    }
}

// A body whose result holds a borrow that is no loan of a call binds to this
// overload, so the refusal gives its reason.
template <BoxPayload T, StoragePlace Place, class Body>
    requires DroppableBoxPayload<T> && RefusedBoxFrameBody<Body, T>
void with_mut(Box<T, Place>&& box,
              Body&& body) = delete("the result of a frame door leaves the frame, so it holds no reference and no "
                                    "address: " CRUCIBLE_RESULT_ADVICE);

template <BoxPayload T, StoragePlace Place, class Body>
    requires DroppableBoxPayload<T> && LinearBoxBody<Body, T&>
void with_mut(Box<T, Place>&& box, Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

template <BoxPayload T, StoragePlace Place, class Body>
    requires DroppableBoxPayload<T> && StoringBoxFrameBody<Body, T>
void with_mut(Box<T, Place>&& box, Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// A linear object leaves a Box only through consume.  A body could move it
// out through the reference and leave the Box full of a moved-from value,
// and a later consume would give that value out again.  So a Box of a linear
// payload has no frame door, as an Option of a linear payload has none.
template <BoxPayload T, StoragePlace Place, class Body>
    requires CompleteBoxPayload<T> && (!DroppableBoxPayload<T>)
void with_mut(Box<T, Place>&& box, Body&& body) =
    delete("a Box of a linear payload has no frame door, because the body could move the object out and leave the Box "
           "full: take the object out with consume");

// A named Box stays with the caller while the body runs, so the body could
// end its object beside the reference through a capture.  This twin refuses
// a named Box and a const one, which cannot move into the frame.
template <class Owner, class Body>
    requires(std::is_lvalue_reference_v<Owner> || std::is_const_v<std::remove_reference_t<Owner>>)
             && ::foundation::reflect::IsInstanceOf<std::remove_cvref_t<Owner>, ^^Box>
void with_mut(Owner&& box, Body&& body) = delete(
    "with_mut takes the Box into its frame and gives it back: pass std::move(box), and keep the Box that the call "
    "returns");

// Frame of a Box with arguments
//   with_mut(std::move(box), body, args...) is the frame door of a Box with
//   more arguments for the body: body gets the object as T& and then each
//   argument with its value category, body(object, static_cast<Args&&>(args)
//   ...).  An lvalue argument stays with the caller, and the body gets a
//   reference to it.  An rvalue argument moves through the door to the body,
//   so a body that holds no linear value takes a linear value of the caller,
//   such as a token, as a parameter and consumes it there: the second form
//   that the refusal of a linear body names.  The rule must-consume reads
//   each linear parameter of the body that takes a value, so a body that
//   leaves such a token is a finding.  The basis of the forwarding: each of
//   with_mut and with_view calls the body exactly once on each path, with no
//   return before the call and no second call, so a token that moves into
//   the door always reaches the body.  The body passes the gates of the door
//   with no arguments, and the door gives the Box back in the same way.
//   with_view(box, body, args...) is the same form of the read frame below.
//   build_at of foundation/core/Array.h, the other door of the base with
//   arguments for a function, refuses a linear argument, because its make
//   builds an element and has no place to consume a token.

// The frame door of a Box with arguments.  The door calls the body exactly
// once, and a Box with no object ends the process before the call.
// Complexity: O(1), and the cost of the body.
template <BoxPayload T, StoragePlace Place, class Body, class... Args>
    requires DroppableBoxPayload<T> && BoxFrameArguments<Args...> && BoxFrameBodyWith<Body, T, Place, Args...>
[[= ::foundation::linear::borrow_match{}]] [[nodiscard]] box_frame_return_with_t<Body, T, Place, Args...>
    with_mut(Box<T, Place>&& box, Body&& body, Args&&... args) noexcept {
    using Given = ::foundation::linear::lent_result_t<Body&&, T&, Args...>;
    T& object = frame_object_(BoxFrameKeyDoor::key_(), box);
    Box<T, Place> held{std::move(box)};
    if constexpr (std::is_void_v<Given>) {
        ::foundation::core::call_arm(held, static_cast<Body&&>(body), object, static_cast<Args&&>(args)...);
        return held;
    } else {
        return detail::frame_return_t<Given, Box<T, Place>>{
            ::foundation::core::call_arm(held, static_cast<Body&&>(body), object, static_cast<Args&&>(args)...),
            std::move(held)};
    }
}

// An argument that is a writer of a Box of the type of the frame, or that
// reaches an erased object, binds to this overload, so the refusal gives its
// reason (GivesNoBoxWriter).
template <BoxPayload T, StoragePlace Place, class Body, class... Args>
    requires DroppableBoxPayload<T> && BoxFrameArguments<Args...> && BoxFrameCallableWith<Body, T, Args...>
              && FrameGates<Body> && (!(GivesNoBoxWriter<Args, T, Place> && ...))
void with_mut(Box<T, Place>&& box, Body&& body, Args&&... args) = delete(CRUCIBLE_ARGUMENT_WRITER_REFUSAL);

template <BoxPayload T, StoragePlace Place, class Body, class... Args>
    requires DroppableBoxPayload<T> && BoxFrameArguments<Args...>
              && ::foundation::linear::LentNothrowCall<Body&&, T&, Args...> && (!BoxFrameCallableWith<Body, T, Args...>)
              && ArmsHoldNoLinearValue<Body>
void with_mut(Box<T, Place>&& box, Body&& body,
              Args&&... args) = delete("the result of a frame door leaves the frame, so it holds no reference and no "
                                       "address: " CRUCIBLE_RESULT_ADVICE);

template <BoxPayload T, StoragePlace Place, class Body, class... Args>
    requires DroppableBoxPayload<T> && BoxFrameArguments<Args...> && LinearBody<Body>
void with_mut(Box<T, Place>&& box, Body&& body, Args&&... args) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

template <BoxPayload T, StoragePlace Place, class Body, class... Args>
    requires DroppableBoxPayload<T> && BoxFrameArguments<Args...> && StoringElementOf<Body, T>
              && BoxFrameCallableWith<Body, T, Args...>
void with_mut(Box<T, Place>&& box, Body&& body, Args&&... args) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

template <BoxPayload T, StoragePlace Place, class Body, class... Args>
    requires CompleteBoxPayload<T> && (!DroppableBoxPayload<T>) && BoxFrameArguments<Args...>
void with_mut(Box<T, Place>&& box, Body&& body, Args&&... args) =
    delete("a Box of a linear payload has no frame door, because the body could move the object out and leave the Box "
           "full: take the object out with consume");

// The frame door takes the Box, so a Box that ends with its holder has none.  Write
// through the Box itself.
template <BoxPayload T, StayingPlace Place, class Body, class... Args>
void with_mut(Box<T, Place>&& box, Body&& body, Args&&... args) = delete(CRUCIBLE_BLOCK_STAYS_REFUSAL);

template <class Owner, class Body, class... Args>
    requires(std::is_lvalue_reference_v<Owner> || std::is_const_v<std::remove_reference_t<Owner>>)
             && ::foundation::reflect::IsInstanceOf<std::remove_cvref_t<Owner>, ^^Box> && BoxFrameArguments<Args...>
void with_mut(Owner&& box, Body&& body, Args&&... args) = delete(
    "with_mut takes the Box into its frame and gives it back: pass std::move(box), and keep the Box that the call "
    "returns");

// Read frame of a Box
//   with_view(box, body) lends the object of a Box to body as T const& in
//   place, for the time of the call, and gives the result of body.  The Box
//   stays with the caller, and the door writes no byte of it and adds none to
//   it.  The result of the body borrows only from calls, so no reference to the object
//   outlives the call, and a later move or end of the Box ends no object that
//   a borrow names.  A Box with no object ends the process at the door, as
//   operator* does.  A body cannot move a linear payload out of a const
//   reference, so the door takes a Box of each payload.
//
//   The Box stays with the caller while the body holds the reference, so a
//   writer of the Box in the body could end the object.  Two checks keep such
//   a writer out of the body:
//   - The gate of the captures (ReachesNoBoxWriter): no capture of the body
//     reaches a writer of a Box of T at a depth, also through a closure that
//     the body holds.  No capture reaches an erased object, such as a CallRef,
//     because the walk reads nothing behind it.  Each argument of the form
//     with arguments passes the same gate (GivesNoBoxWriter).  The gate judges
//     by type, so it also refuses a writer of a different Box of T in the same
//     place: give the body such a Box through a const reference.
//   - The annotation borrow_match: the rule borrow-match refuses a body that
//     assigns, moves or consumes the name of the Box, such as a consume or a
//     mint_hole of a static Box that the body names with no capture.
//   A function that the body calls can still reach a Box of static or thread
//   storage, as it can reach an inline owner in the frame of its door (the two
//   forms of an owner of foundation/core/Frame.h).  The frame of a Box has no
//   such gate: its Box moves into the frame, so the name of the caller holds
//   no object while the body runs.

// A callable that takes the object of a Box of T as T const& with no throw,
// and that gives void or a value that borrows only from calls.
template <class Body, class T>
concept BoxReadCallable = ::foundation::linear::LentNothrowCall<Body&&, T const&>
                       && (std::is_void_v<detail::body_result_t<Body&&, T const&>>
                           || BorrowsOnlyFromCalls<detail::body_result_t<Body&&, T const&>>);

// The body of the read frame of a Box of T: a callable of BoxReadCallable
// that passes the gates of a body (FrameGates of
// foundation/core/DoorGates.h).
template <class Body, class T>
concept BoxReadBody = BoxReadCallable<Body, T> && FrameGates<Body>;

// A body of the read frame of a Box of T that reaches, through its captures,
// no writer of a Box of T (ReachesNoWriterOf of foundation/core/TypeWalk.h)
// and no erased object (ReachesNoErasedObject of foundation/core/Frame.h).
template <class Body, class T, class Place = Alloc>
concept ReachesNoBoxWriter = ReachesNoWriterOf<std::remove_cvref_t<Body>, Box<T, Place>> && ReachesNoErasedObject<Body>;

// The read frame of a Box (the read frame of a Box).  The result is no
// reference, so the deduced type of a value is the result of the body.
// Complexity: O(1), and the cost of the body.
template <BoxPayload T, OwnerPlace Place, class Body>
    requires CompleteBoxPayload<T> && BoxReadBody<Body, T> && ReachesNoBoxWriter<Body, T, Place>
[[= ::foundation::linear::borrow_match{}]] auto with_view(Box<T, Place> const& box, Body&& body) noexcept {
    return ::foundation::core::call_arm(box, static_cast<Body&&>(body), *box);
}

// A body that reaches a writer of a Box of T, or an erased object, binds to
// this overload, so the refusal gives its reason.  The test of the reach
// comes first, so the twin reads no call of a body that passes it.
template <BoxPayload T, OwnerPlace Place, class Body>
    requires CompleteBoxPayload<T> && (!ReachesNoBoxWriter<Body, T, Place>) && BoxReadBody<Body, T>
void with_view(Box<T, Place> const& box, Body&& body) = delete(CRUCIBLE_BOX_WRITER_BODY_REFUSAL);

// A body whose result holds a borrow that is no loan of a call binds to this
// overload, so the refusal gives its reason.
template <BoxPayload T, OwnerPlace Place, class Body>
    requires CompleteBoxPayload<T> && ::foundation::linear::LentNothrowCall<Body&&, T const&>
              && (!BoxReadCallable<Body, T>) && ArmsHoldNoLinearValue<Body>
void with_view(Box<T, Place> const& box, Body&& body) =
    delete("the result of the read frame of a Box holds no reference and no address, because a later move or end of "
           "the Box ends the object: " CRUCIBLE_RESULT_ADVICE);

template <BoxPayload T, OwnerPlace Place, class Body>
    requires CompleteBoxPayload<T> && LinearBoxBody<Body, T const&>
void with_view(Box<T, Place> const& box, Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A body whose result leaves the frame, and that stores a borrow outside the
// frame, binds to this overload, so the refusal gives its reason (StoringBody
// of foundation/core/DoorGates.h).  A body with a refused result binds to the
// result twin alone.
template <BoxPayload T, OwnerPlace Place, class Body>
    requires CompleteBoxPayload<T> && StoringBody<Body> && BoxReadCallable<Body, T>
void with_view(Box<T, Place> const& box, Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// A callable that takes the object of a Box of T as T const& and then each
// argument with its value category with no throw, and that gives void or a
// value that borrows only from calls.
template <class Body, class T, class... Args>
concept BoxReadCallableWith = ::foundation::linear::LentNothrowCall<Body&&, T const&, Args...>
                           && (std::is_void_v<::foundation::linear::lent_result_t<Body&&, T const&, Args...>>
                               || BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<Body&&, T const&, Args...>>);

// The body of the read frame of a Box of T with arguments: the gates of
// BoxReadBody, with the arguments after the object.
template <class Body, class T, class... Args>
concept BoxReadBodyWith = BoxReadCallableWith<Body, T, Args...> && FrameGates<Body>;

// The read frame of a Box with arguments (the frame of a Box with arguments,
// above): body gets the object as T const& and then each argument with its
// value category.  The door calls the body exactly once, and a Box with no
// object ends the process before the call.  Complexity: O(1), and the cost
// of the body.
template <class Body, class T, class Place, class... Args>
concept ReachesNoBoxWriterWith = ReachesNoBoxWriter<Body, T, Place> && (GivesNoBoxWriter<Args, T, Place> && ...);

template <BoxPayload T, OwnerPlace Place, class Body, class... Args>
    requires CompleteBoxPayload<T> && BoxFrameArguments<Args...> && BoxReadBodyWith<Body, T, Args...>
          && ReachesNoBoxWriterWith<Body, T, Place, Args...>
[[= ::foundation::linear::borrow_match{}]] auto with_view(Box<T, Place> const& box, Body&& body,
                                                          Args&&... args) noexcept {
    return ::foundation::core::call_arm(box, static_cast<Body&&>(body), *box, static_cast<Args&&>(args)...);
}

template <BoxPayload T, OwnerPlace Place, class Body, class... Args>
    requires CompleteBoxPayload<T> && BoxFrameArguments<Args...> && (!ReachesNoBoxWriterWith<Body, T, Place, Args...>)
              && BoxReadBodyWith<Body, T, Args...>
void with_view(Box<T, Place> const& box, Body&& body, Args&&... args) = delete(CRUCIBLE_BOX_WRITER_BODY_REFUSAL);

template <BoxPayload T, OwnerPlace Place, class Body, class... Args>
    requires CompleteBoxPayload<T> && BoxFrameArguments<Args...>
              && ::foundation::linear::LentNothrowCall<Body&&, T const&, Args...>
              && (!BoxReadCallableWith<Body, T, Args...>) && ArmsHoldNoLinearValue<Body>
void with_view(Box<T, Place> const& box, Body&& body, Args&&... args) =
    delete("the result of the read frame of a Box holds no reference and no address, because a later move or end of "
           "the Box ends the object: " CRUCIBLE_RESULT_ADVICE);

template <BoxPayload T, OwnerPlace Place, class Body, class... Args>
    requires CompleteBoxPayload<T> && BoxFrameArguments<Args...> && LinearBody<Body>
void with_view(Box<T, Place> const& box, Body&& body, Args&&... args) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

template <BoxPayload T, OwnerPlace Place, class Body, class... Args>
    requires CompleteBoxPayload<T> && BoxFrameArguments<Args...> && StoringBody<Body>
              && BoxReadCallableWith<Body, T, Args...>
void with_view(Box<T, Place> const& box, Body&& body, Args&&... args) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// Size bytes of heap storage at the alignment Align, with no object in it.
// The annotation no_start_over_bytes refuses a Hole to the checked lifetime
// start, so no bytes become a Hole that frees storage that it does not own.
template <std::size_t Size, std::size_t Align, StoragePlace Place>
    requires HoleShape<Size, Align>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] Hole final
    : public OwnerCore<detail::owner::HoleState<Size, Align, Place>, Hole<Size, Align, Place>> {
    using State = detail::owner::HoleState<Size, Align, Place>;
    using Core = OwnerCore<State, Hole>;
    // The proof that the caller of the mint holds the token of the place.
    using Right = detail::PlaceRight<typename State::facts::place>;

    template <BoxPayload T, OwnerPlace BoxPlace>
    friend class Box;

    // The storage of a Hole that a Box takes.  A moved-from or spent Hole
    // holds none, and each build tests it here at each size, because the
    // build of an object at a null address does not promise a fault.
    [[nodiscard]] void* held_() const noexcept {
        if (this->state_.storage == nullptr) [[unlikely]] {
            fatal("a spend of a Hole that holds no storage: the Hole was moved from or spent");
        }
        return this->state_.storage;
    }

    // Gives the storage to a Box, which builds its object in it.  The Hole
    // is then empty.
    [[nodiscard]][[= ::foundation::linear::detach_door{}]] void* detach_() && noexcept {
        void* const storage = held_();
        this->state_.storage = nullptr;
        return storage;
    }

public:
    // Takes Size bytes at the alignment Align from the storage door with the
    // right of the caller.  Always inline, as the constructor of a Box.  Only
    // mint_hole holds the key.
    [[nodiscard]] CRUCIBLE_INLINE explicit Hole(detail::HoleKey const& /*key*/, Right const& right) noexcept
        : Core{State{detail::take_storage_<typename State::facts>(right)}} {}

    // Ends the object of a Box of the exact size and alignment, and takes
    // its storage.  The Box is then empty.  Only mint_hole holds the key.
    template <BoxPayload T>
        requires(sizeof(T) == Size && alignof(T) == Align)
    [[nodiscard]] explicit Hole(detail::HoleKey const& /*key*/, Box<T, Place>&& box) noexcept
        : Core{State{box.vacate_()}} {
        static_assert(detail::SameStorage<typename State::facts, typename detail::owner::BoxState<T, Place>::facts>,
                      "a Hole gives the block of its Box back with its own facts, so the two name one layout");
    }

    // The core of foundation/core/Owner.h gives the moves and the end of a
    // Hole.
    [[nodiscard]] Hole(Hole&&) noexcept = default;
    Hole& operator=(Hole&&) noexcept = default;

    Hole(Hole const&) = delete("a Hole owns its storage alone: a copy would free the storage two times");
    Hole& operator=(Hole const&) = delete("a Hole owns its storage alone: a copy would free the storage two times");

    // Gives the storage back to the allocation door.  The Hole is then
    // empty.  The rule must-consume refuses a second spend of a Hole at
    // compile time.  A spend that slips past it, through a second name, finds
    // no storage and gives nothing back, because the release tests the
    // storage, so the door tests nothing.
    [[= ::foundation::linear::drop_door{}]] void consume() && noexcept { this->reset_(); }
};

// The gate of the mint of a Hole from the token of a place.
template <std::size_t Size, std::size_t Align, class Marker>
concept CanMintHole = HoleShape<Size, Align> && StoragePlace<Marker>;

// A Hole of new storage from the place of the token.  The door never gives a
// null pointer.
template <std::size_t Size, std::size_t Align, class Marker>
    requires CanMintHole<Size, Align, Marker>
[[nodiscard]] Hole<Size, Align, Marker> mint_hole(Marker allocation) noexcept {
    return Hole<Size, Align, Marker>{detail::HoleDoor::key(), static_cast<Marker&&>(allocation)};
}

// A Hole of the storage of a Box that the caller gives up.  The object of
// the Box ends, and its storage stays with no call of the door.  A Box that
// holds no object ends the process through fatal().  The end of a linear
// object drops it, so a Box of a linear payload gives no Hole: consume the
// Box, and take a Hole of new storage.  The Hole has the place of the Box.
template <DroppableBoxPayload T, StoragePlace Place>
[[nodiscard]] Hole<sizeof(T), alignof(T), Place> mint_hole(Box<T, Place>&& box) noexcept {
    return Hole<sizeof(T), alignof(T), Place>{detail::HoleDoor::key(), std::move(box)};
}

// The gate of the mint of a Box in a Hole: the Hole has the exact size and
// alignment of T, so the Box gives back the storage that the Hole holds.
template <class T, std::size_t Size, std::size_t Align, class... Args>
concept CanMintBoxInHole = CompleteBoxPayload<T> && StorableObject<T> && Size == sizeof(T) && Align == alignof(T)
                        && std::constructible_from<T, Args&&...>;

// A Box of the object that the arguments build in the storage of a Hole
// that the caller gives up.  The mint calls no allocation door, so it takes
// no token: the mint of the Hole took it.  The Box has the place of the Hole.
template <class T, std::size_t Size, std::size_t Align, StoragePlace Place, class... Args>
    requires CanMintBoxInHole<T, Size, Align, Args...>
[[nodiscard]] Box<T, Place> mint_box(Hole<Size, Align, Place>&& hole, Args&&... args) noexcept {
    return Box<T, Place>{detail::BoxDoor::key(), std::move(hole), static_cast<Args&&>(args)...};
}

}  // namespace foundation::core
