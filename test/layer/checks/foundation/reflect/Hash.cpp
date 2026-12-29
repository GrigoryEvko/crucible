// The compile-time checks of foundation/reflect/Hash.h.

#include <foundation/reflect/Hash.h>

#include <foundation/Quarantine.h>
#include <foundation/core/Text.h>

namespace foundation::reflect {

namespace detail::stable_name_self_test {

// True when the text ends with the characters of wanted.
[[nodiscard]] consteval bool ends_with(ConstevalList<char> const& text, ::foundation::core::TextView wanted) {
    if (text.size() < wanted.size()) return false;
    std::size_t index = text.size() - wanted.size();
    for (char const letter : wanted) {
        if (text.begin()[index] != letter) return false;
        ++index;
    }
    return true;
}

static_assert(!stable_name(^^int).is_empty());
static_assert(!stable_name(^^float).is_empty());
static_assert(!stable_name(^^void).is_empty());
static_assert(ends_with(stable_name(^^int), "int"));
static_assert(ends_with(stable_name(^^float), "float"));

static_assert(stable_type_id(^^int) != stable_type_id(^^float));
static_assert(stable_type_id(^^int) != stable_type_id(^^double));
static_assert(stable_type_id(^^float) != stable_type_id(^^double));
static_assert(stable_type_id(^^int) != stable_type_id(^^unsigned int));
static_assert(stable_type_id(^^int) != stable_type_id(^^long));
static_assert(stable_type_id(^^void) != stable_type_id(^^int));
static_assert(stable_type_id(^^char) != stable_type_id(^^unsigned char));
static_assert(stable_type_id(^^short) != stable_type_id(^^int));

static_assert(stable_type_id(^^int) != 0);
static_assert(stable_type_id(^^float) != 0);
static_assert(stable_type_id(^^void) != 0);

static_assert(stable_type_id(^^int) == stable_type_id(^^int));

// An alias reads as the type that it names.
using AliasOfInt = int;
static_assert(stable_type_id(^^AliasOfInt) == stable_type_id(^^int));

// These literals pin the ids the current toolchain produces. A shift in
// how a name is printed moves every downstream hash silently, so one of
// these fails first and names the type that moved. Treat a failure as a
// decision, not a bug: confirm the shift breaks nobody who reads a shared
// cache, then refresh the pins deliberately. A compiler major-version
// roll is expected to fail them.

static_assert(stable_type_id(^^int) == 0x038bf5d93760ba14ULL);
static_assert(stable_type_id(^^unsigned int) == 0x3e40352bf14d5e8cULL);
static_assert(stable_type_id(^^float) == 0xaac94173610ce8ebULL);
static_assert(stable_type_id(^^double) == 0x5a427827acb3b7f4ULL);
static_assert(stable_type_id(^^void) == 0x7095b61429cf52a0ULL);
static_assert(stable_type_id(^^char) == 0x24810aa534fd4e53ULL);
static_assert(stable_type_id(^^unsigned char) == 0xeb532a1cd85a3221ULL);
static_assert(stable_type_id(^^signed char) == 0xe668b88a72723d2eULL);
static_assert(stable_type_id(^^short) == 0x76a26fe7af41346dULL);
static_assert(stable_type_id(^^long) == 0xb398537731c4a05dULL);
static_assert(stable_type_id(^^long long) == 0x8e73a318de406be0ULL);
static_assert(stable_type_id(^^unsigned long long) == 0xcb9dc82adf69491aULL);
static_assert(stable_type_id(^^bool) == 0xc7dfd75159543180ULL);

static_assert(std::is_same_v<canonicalize_pack_t<>, std::tuple<>>);

static_assert(std::is_same_v<canonicalize_pack_t<int>, std::tuple<int>>);

// Which name sorts first depends on how reflection prints it. The
// canonical order is the same for every permutation of one pack, which
// is the only property callers rely on.
static_assert(std::is_same_v<canonicalize_pack_t<int, float>, canonicalize_pack_t<float, int>>);

static_assert(std::is_same_v<canonicalize_pack_t<int, float, double>, canonicalize_pack_t<float, double, int>>);

static_assert(std::is_same_v<canonicalize_pack_t<int, float, double>, canonicalize_pack_t<double, int, float>>);

static_assert(std::is_same_v<canonicalize_pack_t<char, short, int, long>, canonicalize_pack_t<long, int, short, char>>);

static_assert(std::is_same_v<canonicalize_pack_t<int, int>, std::tuple<int, int>>);

// The order reads each character of a name as an unsigned byte, so a character
// with the high bit stands after each ASCII character, also where a char has a
// sign.  A name stands before each longer name that starts with it, and no name
// stands before itself.
[[nodiscard]] consteval bool stands_before(::foundation::core::TextView left, ::foundation::core::TextView right) {
    ConstevalList<char> left_name;
    ConstevalList<char> right_name;
    for (char const letter : left)
        left_name.push(letter);
    for (char const letter : right)
        right_name.push(letter);
    return detail::is_before_(left_name, right_name);
}
static_assert(stands_before("Cafe", "Caf\xC3\xA9") && !stands_before("Caf\xC3\xA9", "Cafe"));
static_assert(stands_before("Caf\xC3\xA8", "Caf\xC3\xA9") && !stands_before("Caf\xC3\xA9", "Caf\xC3\xA8"));
static_assert(stands_before("Caf", "Cafe") && !stands_before("Cafe", "Caf"));
static_assert(!stands_before("Cafe", "Cafe"));

namespace fn_test {
inline void f0() noexcept {}
inline void f1(int) noexcept {}
inline void f2(float) noexcept {}
inline int f3(int) noexcept { return 0; }
inline void f4(int, int) noexcept {}
inline void f5(int, float) noexcept {}
inline void f1_twin(int) noexcept {}
}  // namespace fn_test

// Two functions of one signature share the type id and differ by name.
static_assert(stable_function_id(^^function_key<&fn_test::f1>)
              == stable_function_id(^^function_key<&fn_test::f1_twin>));
static_assert(stable_function_name_id(^^function_key<&fn_test::f1>)
              != stable_function_name_id(^^function_key<&fn_test::f1_twin>));
static_assert(stable_function_name_id(^^function_key<&fn_test::f1>)
              == stable_function_name_id(^^function_key<&fn_test::f1>));
static_assert(stable_function_name_id(^^function_key<&fn_test::f0>) != 0);

static_assert(stable_function_id(^^function_key<&fn_test::f0>) != stable_function_id(^^function_key<&fn_test::f1>));
static_assert(stable_function_id(^^function_key<&fn_test::f1>) != stable_function_id(^^function_key<&fn_test::f2>));
static_assert(stable_function_id(^^function_key<&fn_test::f1>) != stable_function_id(^^function_key<&fn_test::f3>));
static_assert(stable_function_id(^^function_key<&fn_test::f1>) != stable_function_id(^^function_key<&fn_test::f4>));
static_assert(stable_function_id(^^function_key<&fn_test::f4>) != stable_function_id(^^function_key<&fn_test::f5>));

static_assert(stable_function_id(^^function_key<&fn_test::f0>) != 0);

// The function id is the id of the type of the function.
static_assert(stable_function_id(^^function_key<&fn_test::f1>) == stable_type_id(^^void(int) noexcept));

// The search of a part in a printed name: at the start, in the middle, at the
// end, the whole name, a part that is longer than the name, and a part that the
// name holds only in the start.
template <typename T>
struct SearchedHolder {};
static_assert(detail::holds_part(detail::read_display_chars(^^int*), "int")
              && detail::holds_part(detail::read_display_chars(^^int*), "*"));
static_assert(detail::holds_part(detail::read_display_chars(^^SearchedHolder<int>), "er<i")
              && detail::holds_part(detail::read_display_chars(^^int), "int"));
static_assert(!detail::holds_part(detail::read_display_chars(^^int), "int*")
              && !detail::holds_part(detail::read_display_chars(^^int*), "in*"));
static_assert(!detail::holds_part(detail::read_display_chars(^^int), "float"));

// The empty string consumes no bytes, so the digest is the offset basis.
static_assert(detail::fnv1a_64({"", 0}) == detail::FNV1A_OFFSET_BASIS);

constexpr std::uint64_t expected_fnv_a = (detail::FNV1A_OFFSET_BASIS ^ 0x61ULL) * detail::FNV1A_PRIME;
static_assert(detail::fnv1a_64({"a", 1}) == expected_fnv_a);

constexpr std::uint64_t expected_fnv_ab = []() consteval {
    std::uint64_t h = detail::FNV1A_OFFSET_BASIS;
    h = (h ^ 0x61ULL) * detail::FNV1A_PRIME;
    h = (h ^ 0x62ULL) * detail::FNV1A_PRIME;
    return h;
}();
static_assert(detail::fnv1a_64({"ab", 2}) == expected_fnv_ab);

// The digest reads a character with the high bit as its unsigned byte.
static_assert(detail::fnv1a_64({"\xC3", 1}) == (detail::FNV1A_OFFSET_BASIS ^ 0xC3ULL) * detail::FNV1A_PRIME);

// Swapping the two stages produces different digests, so the order of
// composition is pinned here.  The digest of a name and its suffix is the
// digest of the joined text.
static_assert(detail::hash_name({"test", 4}) == fmix64(detail::fnv1a_64({"test", 4})));
static_assert(detail::hash_name({"te", 2}, {"st", 2}) == detail::hash_name({"test", 4}));
static_assert(detail::hash_name({"te", 2}, {"st", 2}) != detail::hash_name({"st", 2}, {"te", 2}));

// The id of a type is the hash of its stable name, for a name with a suffix and
// for a name with none.
[[nodiscard]] consteval bool hashes_the_stable_name(std::meta::info type) {
    ConstevalList<char> const name = stable_name(type);
    return stable_type_id(type) == detail::hash_name({name.begin(), name.size()});
}
template <auto Value>
struct WithValue {};
static_assert(hashes_the_stable_name(^^int) && hashes_the_stable_name(^^WithValue<7>));
static_assert(!detail::stable_suffix_of(^^WithValue<7>).is_empty() && detail::stable_suffix_of(^^int).is_empty());

static_assert(combine_ids(1, 2) != combine_ids(2, 1));

// Each shape the identity walk opens, one positive and one negative.
namespace identity_test {
struct Named {};
template <typename T>
struct Box {};
template <auto V>
struct Holds {};
template <template <typename> typename Tmpl>
struct HoldsTemplate {};
enum class Colour : std::uint8_t {
    red
};
inline constexpr auto closure = [](auto value) { return value; };
inline constexpr auto plain_closure = [](int value) { return value; };
inline constexpr int (*closure_invoker)(int) = +[](int value) { return value; };
inline int named_function(int value) { return value; }
inline auto local_of_named() {
    struct Local {};
    return Local{};
}
// Two classes of one name in two blocks of one function print one name.
inline auto shadowed_local() {
    {
        struct Local {};
    }
    struct Local {};
    return Local{};
}
struct NestsInLocal {
    template <class T>
    static auto nested() {
        struct Local {
            struct Inner {};
        };
        return typename Local::Inner{};
    }
};
template <typename T>
inline int templated_function(int value) {
    return value;
}
static int internal_variable = 0;
inline int external_variable = 0;
template <int& Reference>
struct HoldsReference {};
struct Address {
    int const* const pointer;
};
struct Bound {
    int const limit;
};
union Either {
    int first;
    int second;
};
struct HoldsEither {
    Either either;
};
inline constexpr Bound named_bound{4};
template <Bound const& Reference>
struct HoldsBoundReference {};
inline constexpr auto local_of_closure = [] {
    struct Local {};
    return Local{};
};
inline auto unnamed_class_of_named() {
    struct {
        int field = 0;
    } value{};
    return value;
}
enum {
    unnamed_enumerator
};
namespace {
struct Internal {};
template <typename T>
struct InternalBox {};
inline int internal_function(int value) { return value; }
}  // namespace
}  // namespace identity_test

static_assert(HasStableIdentity<int>);
static_assert(HasStableIdentity<identity_test::Named>);
static_assert(HasStableIdentity<identity_test::Named const volatile* const&>);
static_assert(HasStableIdentity<identity_test::Named[3][4]>);
static_assert(HasStableIdentity<identity_test::Box<identity_test::Box<int>>>);
static_assert(HasStableIdentity<identity_test::Colour>);
static_assert(HasStableIdentity<identity_test::Named (*)(identity_test::Colour, int&)>);
static_assert(HasStableIdentity<int identity_test::Named::*>);
static_assert(HasStableIdentity<identity_test::Holds<&identity_test::named_function>>);
static_assert(HasStableIdentity<identity_test::Holds<identity_test::Colour::red>>);
static_assert(HasStableIdentity<identity_test::HoldsTemplate<identity_test::Box>>);
static_assert(HasStableIdentity<decltype(^^int)>);

static_assert(!HasStableIdentity<decltype(identity_test::closure)>);
static_assert(!HasStableIdentity<decltype(identity_test::plain_closure)>);
static_assert(!HasStableIdentity<identity_test::Box<decltype(identity_test::closure)>>);
static_assert(!HasStableIdentity<identity_test::Holds<identity_test::closure>>);
static_assert(!HasStableIdentity<identity_test::Holds<identity_test::closure_invoker>>);
static_assert(!HasStableIdentity<decltype(identity_test::unnamed_class_of_named())>);
static_assert(!HasStableIdentity<decltype(identity_test::unnamed_enumerator)>);
static_assert(!HasStableIdentity<decltype(identity_test::local_of_closure())>);
static_assert(!HasStableIdentity<identity_test::Internal>);
static_assert(!HasStableIdentity<identity_test::Box<identity_test::Internal>>);
static_assert(!HasStableIdentity<identity_test::HoldsTemplate<identity_test::InternalBox>>);
static_assert(!HasStableIdentity<identity_test::Holds<&identity_test::internal_function>>);
static_assert(!HasStableIdentity<int (*)(decltype(identity_test::plain_closure))>);
static_assert(!HasStableIdentity<int decltype(identity_test::plain_closure)::*>);

// An object named by address or by reference, and a class value that
// holds an address, cannot be read back to a variable, whatever its
// linkage.  A reflection is read to the entity it names.
static_assert(!HasStableIdentity<identity_test::Holds<&identity_test::internal_variable>>);
static_assert(!HasStableIdentity<identity_test::Holds<&identity_test::external_variable>>);
static_assert(!HasStableIdentity<identity_test::HoldsReference<identity_test::internal_variable>>);
static_assert(!HasStableIdentity<identity_test::Holds<identity_test::Address{&identity_test::external_variable}>>);
static_assert(!HasStableIdentity<identity_test::Holds<^^identity_test::internal_variable>>);
static_assert(!HasStableIdentity<identity_test::Holds<^^identity_test::internal_function>>);
static_assert(!HasStableIdentity<identity_test::Holds<^^identity_test::Internal>>);
static_assert(HasStableIdentity<identity_test::Holds<^^identity_test::external_variable>>);
static_assert(HasStableIdentity<identity_test::Holds<^^identity_test::named_function>>);
static_assert(HasStableIdentity<identity_test::Holds<^^identity_test::Named>>);
static_assert(HasStableIdentity<identity_test::Holds<^^identity_test>>);

// A class value arrives as a template parameter object and is read as a
// value.  A reference to a constexpr variable of the same type prints the
// variable, so it is refused like every other reference.
static_assert(HasStableIdentity<identity_test::Holds<identity_test::Bound{3}>>);
static_assert(HasStableIdentity<identity_test::Holds<identity_test::Named{}>>);
static_assert(HasStableIdentity<identity_test::Holds<identity_test::named_bound>>);
static_assert(!HasStableIdentity<identity_test::Holds<identity_test::Internal{}>>);
static_assert(!HasStableIdentity<identity_test::HoldsBoundReference<identity_test::named_bound>>);

// A number prints without its type, so the stable name appends it.  A
// NaN and a union value print a text that a different value also prints.
static_assert(stable_type_id(^^identity_test::Holds<1>) != stable_type_id(^^identity_test::Holds<1L>));
static_assert(stable_type_id(^^identity_test::Holds<65>) != stable_type_id(^^identity_test::Holds<u8'A'>));
static_assert(stable_type_id(^^identity_test::Holds<1.5>) != stable_type_id(^^identity_test::Holds<1.5L>));
static_assert(stable_type_id(^^identity_test::Holds<-1>)
              != stable_type_id(^^identity_test::Holds<static_cast<int identity_test::Bound::*>(nullptr)>));
static_assert(!HasStableIdentity<identity_test::Holds<__builtin_nan("")>>);
static_assert(!HasStableIdentity<identity_test::Holds<identity_test::Either{.first = 1}>>);
static_assert(!HasStableIdentity<identity_test::Holds<identity_test::HoldsEither{identity_test::Either{.second = 1}}>>);

// An entity that a function body declares has no identity: a local
// class, a class nested in one, and a reflection of a local variable.  A
// function template specialization is read with its arguments.
consteval std::meta::info reflect_a_local_variable() {
    int local = 0;
    (void)local;
    return ^^local;
}
static_assert(!HasStableIdentity<decltype(identity_test::local_of_named())>);
static_assert(!HasStableIdentity<decltype(identity_test::shadowed_local())>);
static_assert(!HasStableIdentity<decltype(identity_test::NestsInLocal::nested<int>())>);
static_assert(!HasStableIdentity<identity_test::Holds<reflect_a_local_variable()>>);
static_assert(!HasStableIdentity<identity_test::Holds<^^identity_test::templated_function<identity_test::Internal>>>);
static_assert(identity_of_type(^^decltype(identity_test::local_of_named())).fault == identity_fault::function_local);
static_assert(identity_of_type(^^decltype(identity_test::local_of_named())).culprit
              == std::meta::dealias(^^decltype(identity_test::local_of_named())));

static_assert(HasStableFunctionIdentity<&identity_test::named_function>);
static_assert(!HasStableFunctionIdentity<identity_test::closure_invoker>);
static_assert(!HasStableFunctionIdentity<&identity_test::internal_function>);
static_assert(!HasStableFunctionIdentity<0>, "a value that is not a pointer to a function names no function");
static_assert(has_stable_function_identity(^^identity_test::named_function));
static_assert(!has_stable_function_identity(^^identity_test::internal_function));
static_assert(has_stable_identity(^^identity_test::Named) && !has_stable_identity(^^identity_test::Internal));

// The verdict names the part that has no identity, not the whole type,
// and the kind of fault that part has.
static_assert(identity_of_type(^^identity_test::Box<identity_test::Box<identity_test::Internal>>).culprit
              == ^^identity_test::Internal);
static_assert(identity_of_type(^^identity_test::Internal).fault == identity_fault::internal_linkage);
static_assert(identity_of_type(^^identity_test::Box<identity_test::Box<decltype(identity_test::plain_closure)>>).culprit
              == std::meta::dealias(std::meta::remove_cv(^^decltype(identity_test::plain_closure))));
static_assert(identity_of_type(^^decltype(identity_test::plain_closure)).fault == identity_fault::no_declared_name);

// ── The layout digest ────────────────────────────────────────────────
//
// Each member of Shapes is an unnamed struct, which has no stable identity,
// so its digest folds its layout and the names of its members only.  Two
// such structs that differ in one fact of one member give two digests, and
// two with the same members give one digest.
namespace layout_test {

struct Inner {
    std::uint32_t low = 0;
    std::uint32_t high = 0;
};
struct InnerSigned {
    std::int32_t low = 0;
    std::uint32_t high = 0;
};

struct Shapes {
    struct {
        std::uint32_t low = 0;
        std::uint32_t high = 0;
    } base;
    struct {
        std::uint32_t low = 0;
        std::uint32_t high = 0;
    } same;
    struct {
        std::uint32_t first = 0;
        std::uint32_t high = 0;
    } renamed;
    struct {
        std::int32_t low = 0;
        std::uint32_t high = 0;
    } retyped;
    struct {
        std::uint32_t low = 0;
        std::uint64_t high = 0;
    } moved;
    struct {
        Inner inner;
    } holds_inner;
    struct {
        InnerSigned inner;
    } holds_changed_inner;
    struct {
        std::uint32_t low : 3 = 0;
        std::uint32_t high : 5 = 0;
    } narrow_bits;
    struct {
        std::uint32_t low : 4 = 0;
        std::uint32_t high : 4 = 0;
    } other_bits;
};

// The shapes that hold a raw pointer or a C array, and two entries with C
// linkage: the digest reads the layout of each of them.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[layout-digest-reads]: the layout digest reads a raw pointer, a C array and an entry with C linkage")
struct RawShapes {
    struct {
        Inner* link = nullptr;
    } points_to_inner;
    struct {
        InnerSigned* link = nullptr;
    } points_to_changed_inner;
    struct {
        std::uint8_t bytes[3]{};
    } three_bytes;
    struct {
        std::uint8_t bytes[4]{};
    } four_bytes;
};

extern "C" int layout_test_entry_first(int value) noexcept;
extern "C" int layout_test_entry_second(double value) noexcept;
extern "C" int layout_test_thrower_entry(int value);
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

[[nodiscard]] consteval std::uint64_t digest_of_member(std::meta::info member) {
    return layout_digest(std::meta::type_of(member));
}

}  // namespace layout_test

static_assert(layout_digest(^^layout_test::Inner) == layout_digest(^^layout_test::Inner));
static_assert(layout_test::digest_of_member(^^layout_test::Shapes::base)
              == layout_test::digest_of_member(^^layout_test::Shapes::same));
// The name, the type and the offset of one member.
static_assert(layout_test::digest_of_member(^^layout_test::Shapes::base)
              != layout_test::digest_of_member(^^layout_test::Shapes::renamed));
static_assert(layout_test::digest_of_member(^^layout_test::Shapes::base)
              != layout_test::digest_of_member(^^layout_test::Shapes::retyped));
static_assert(layout_test::digest_of_member(^^layout_test::Shapes::base)
              != layout_test::digest_of_member(^^layout_test::Shapes::moved));
// A change inside a member held by value, the pointee of a pointer, the
// extent of an array and the width of a bit-field.
static_assert(layout_test::digest_of_member(^^layout_test::Shapes::holds_inner)
              != layout_test::digest_of_member(^^layout_test::Shapes::holds_changed_inner));
static_assert(layout_test::digest_of_member(^^layout_test::RawShapes::points_to_inner)
              != layout_test::digest_of_member(^^layout_test::RawShapes::points_to_changed_inner));
static_assert(layout_test::digest_of_member(^^layout_test::RawShapes::three_bytes)
              != layout_test::digest_of_member(^^layout_test::RawShapes::four_bytes));
static_assert(layout_test::digest_of_member(^^layout_test::Shapes::narrow_bits)
              != layout_test::digest_of_member(^^layout_test::Shapes::other_bits));
// The order of a list of types, and the C entries of a namespace.
static_assert(layout_digest_of<layout_test::Inner, layout_test::InnerSigned>()
              != layout_digest_of<layout_test::InnerSigned, layout_test::Inner>());
static_assert(c_entry_digest<^^layout_test>("layout_test_entry_")
              != c_entry_digest<^^layout_test>("layout_test_entry_first"));
static_assert(c_entry_digest<^^layout_test>("layout_test_none_") == c_entry_digest<^^layout_test>("no_entry_"));
// The noexcept of the C entries: the two entries are noexcept, the third one
// is not, and a prefix with no entry gives true.
static_assert(is_each_c_entry_noexcept<^^layout_test>("layout_test_entry_"));
static_assert(!is_each_c_entry_noexcept<^^layout_test>("layout_test_"));
static_assert(!is_each_c_entry_noexcept<^^layout_test>("layout_test_thrower_"));
static_assert(is_each_c_entry_noexcept<^^layout_test>("no_entry_"));

}  // namespace detail::stable_name_self_test

}  // namespace foundation::reflect
