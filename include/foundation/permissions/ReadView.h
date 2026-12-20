#pragma once

// The read borrow of the permission family.
//
// A read proof exists only inside a callback.  with_read_view takes a
// source by value category rvalue, keeps it in its own frame, gives the
// body a ReadView by const reference, and hands the source back when the
// body returns.  The view is not copyable and not movable, and only the
// door constructs one, so no view lives past the frame of its door.
// While the body runs, the caller holds no name for the source, so the
// body cannot move it, end it, or upgrade it.  This is the callback
// shape of a borrow (Thiemann, ICFP 2023), and the frame rule of
// separation logic: the door frames the source out and frames it back.
//
// A source is one of three things:
//
//   * a Permission, the exclusive token of a region
//   * a SharedPermissionGuard, a live share of a pool
//   * a ReadLoan, a read right that travels to a reader on another thread.
//
// A ReadLoan comes from mint_read_loan, which parks the Permission in a
// LentPermission.  The parked token comes back only through
// mint_permission_after_loan, which consumes the loan too.  So the loan
// and the token never exist together.  These are the borrow and the
// inheritance of the lifetime logic of RustBelt (Jung, Jourdan,
// Krebbers and Dreyer, POPL 2018): the loan is the borrow, and the
// parked token comes back when the loan ends.
//
// A view carries the brand of its source, so it proves something about a
// region of that brand.  The brand names a mint site and not one region: two
// runs of one site, such as two turns of a loop, give two regions of one
// brand (fact 2 of foundation/Brand.h).  No door gives a view, a loan or a
// parked token on the erased identity for a branded source.
//
// Identity of a loan
//   Two loans of one tag and one brand have one type, and the types do not
//   tell them apart.  So mint_read_loan makes an Identity
//   (foundation/core/Identity.h), and the loan and its parked token hold it.
//   mint_permission_after_loan compares the two, so a loan ends only the
//   parked token of its own mint.  A loan of another mint ends the process
//   in each build, also under the ignore semantic, because the token would
//   come back beside a live reader of its region.  A loan and a parked token
//   take 8 bytes each, for the Identity.  Each holds it as a right of one
//   holder (UniqueIdentity), so a move leaves none under the old name.  So
//   the old name of a moved loan opens no view, and a pair of a loan and its
//   parked token gives the token back only once.
//
//   A view holds no Identity.  It is a proof for the body of its door, and
//   no door takes a view as the key of memory.  A door that takes a view as
//   such a key needs the Identity of the source of the view too.
//
// A body cannot keep its view.  A result that names a view is refused,
// and the store check of the door (StoresNoBorrowOutside of
// foundation/core/CaptureStore.h) refuses a body that stores a pointer or
// a reference in an object of the caller, which it captures by reference
// (neg_read_view_address_kept_past_its_frame).  What stays open, stated
// rather than implied: a body can store the address in an object of
// static storage duration, which it does not capture.  That pointer
// dangles when the door returns.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Identity.h>
#include <foundation/core/Record.h>
#include <foundation/diag/RowHash.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/SharedPermission.h>
#include <foundation/reflect/TypeComponents.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace foundation::permissions {

template <typename Tag, typename Brand = ::foundation::brand::DefaultBrand>
class ReadView;

template <typename Tag, typename Brand = ::foundation::brand::DefaultBrand>
class ReadLoan;

template <typename Tag, typename Brand = ::foundation::brand::DefaultBrand>
class LentPermission;

// The row gate.  A view is a proof about a region, so a borrow is
// bounded by who may hold that region.  A door that reads no context is
// sound only for the empty row, which is the rule that
// SharedPermissionPool::lend states for the pooled share of the same
// region.  permission_row_empty answers false for a tag that declares no
// row, so an undeclared tag is refused and not admitted by omission.  An
// effectful region borrows through SharedPermissionPool::lend(ctx).
template <typename Tag>
concept ReadViewNeedsNoCtx = permission_row_empty(^^Tag);

// ── The loan mints ───────────────────────────────────────────────────

// Parks the token and gives the read loan of its region.  The token
// comes back only with the loan, through mint_permission_after_loan.
// Complexity: O(1), one atomic add for the Identity of the loan.
template <typename Tag, typename Brand>
    requires ReadViewNeedsNoCtx<Tag>
[[nodiscard]] ::foundation::core::Record<ReadLoan<Tag, Brand>, LentPermission<Tag, Brand>>
mint_read_loan(Permission<Tag, Brand>&& token) noexcept;

// A named token stays with the caller, so a loan of it would exist
// beside the token.  The deleted twin refuses it with the reason.
template <typename Tag, typename Brand>
    requires ReadViewNeedsNoCtx<Tag>
constexpr void mint_read_loan(Permission<Tag, Brand> const&) =
    delete("mint_read_loan parks the token until the loan comes back.  Pass the token with std::move");

// Ends a loan: consumes the loan and gives back the parked token.  The tags
// and the brands of the two must agree, so a loan of one tag or one brand
// cannot end the loan of another.  The Identities of the two must agree too
// (identity of a loan), so a loan of another mint of the same site ends the
// process.  It carries the row gate of mint_read_loan, because no loan of
// another tag exists to end.  Complexity: O(1), one compare of a word.
// The door ends the loan when it comes back, and it takes the parked token
// out of its carrier.  The mark detach_door on this first declaration tells
// the rule must-consume of the quarantine plugin that the call ends the two
// linear values that it takes, and GCC joins the attributes of the
// definition to it.
template <typename Tag, typename Brand>
    requires ReadViewNeedsNoCtx<Tag>
[[= ::foundation::linear::detach_door{}]] [[nodiscard]] Permission<Tag, Brand>
    mint_permission_after_loan(LentPermission<Tag, Brand>&& lent, ReadLoan<Tag, Brand>&& loan) noexcept;

namespace detail {

// The only code that constructs a ReadView.  It has no member that
// returns a view: a view exists only as a local of lend, for the time
// that the body runs.
struct read_view_door;

// The class templates whose specializations can lend a read view.
inline constexpr std::meta::info read_view_source_families[] = {
    ^^Permission,
    ^^SharedPermissionGuard,
    ^^ReadLoan,
};

[[nodiscard]] consteval bool is_read_view_source(std::meta::info type) {
    const std::meta::info bare = std::meta::dealias(type);
    if (!std::meta::has_template_arguments(bare)) return false;
    const std::meta::info family = std::meta::template_of(bare);
    for (const std::meta::info source_family : read_view_source_families) {
        if (family == source_family) return true;
    }
    return false;
}

}  // namespace detail

// A source that a door can take: a non-const object of one of the three
// families, passed as an rvalue.
template <typename Source>
concept ReadViewSource =
    !std::is_reference_v<Source> && !std::is_const_v<Source> && detail::is_read_view_source(^^Source);

// A body takes the view of the source, with the brand of the source, by
// const reference.  A body that takes the view by value asks for a copy,
// and the view has none.  A body that takes a view of another brand, the
// erased one too, asks for a proof about another region.
template <typename Body, typename Tag, typename Brand>
concept ReadViewBody = ::foundation::linear::LentCall<Body, ReadView<Tag, Brand> const&>;

namespace detail {

template <typename Body, typename Tag, typename Brand>
using read_view_result_t = ::foundation::linear::lent_result_t<Body, ReadView<Tag, Brand> const&>;

// True for a node that names a ReadView, for an address whose target the
// walk cannot read, and for a class whose state the walk cannot read.
// A pointer to void and a function are the parts that type erasure
// keeps: std::function, std::any and a coroutine handle hold a view
// through them and show no ReadView in their type.  The walk reaches a
// function through a pointer, a reference or a pointer to a member
// function, and the function can reach a view through state that no
// type names.  A lambda is a class whose captures are its members (the
// sixth GCC patch), so the walk reads what a lambda captures.  On a
// compiler without the patch a lambda with captures shows no member, and
// the walk refuses it as a class it cannot read.
inline constexpr auto may_carry_a_read_view = [](::foundation::reflect::TypeNode node) consteval {
    const std::meta::info type = node.type;
    if (std::meta::has_template_arguments(type) && std::meta::template_of(type) == ^^ReadView) return true;
    if (std::meta::is_function_type(type)) return true;
    if (std::meta::is_pointer_type(type)
        && std::meta::is_void_type(std::meta::remove_cv(std::meta::remove_pointer(type)))) {
        return true;
    }
    return ::foundation::reflect::holds_unreadable_state(node);
};

}  // namespace detail

// What a body returns leaves the frame of the door, so it must not take
// the view with it.  A reference result is refused, because a reference
// that leaves the frame names something that the result does not own.
// A result that names a ReadView through a pointer, a member or a
// template argument is refused, and so is a result that holds an address
// the walk cannot follow (a function, a type-erased callable, std::any, a
// coroutine handle) and a lambda whose captures the walk cannot read.
template <typename R>
concept ReadViewResultStaysInside =
    std::is_void_v<R>
    || (!std::is_reference_v<R> && !::foundation::reflect::any_component_satisfies<detail::may_carry_a_read_view>(^^R));

// The door gives a result and the source back in one Record, so a result is
// a part of a Record.  A result whose move or end can throw is refused.  A
// const result goes into the Record with no const, because a const part
// would block the move of the Record and of the source in it.
template <typename R>
concept ReadViewResultFitsARecord = std::is_void_v<R> || ::foundation::core::RecordElement<std::remove_cv_t<R>>;

// ── The door ─────────────────────────────────────────────────────────

namespace detail {

// The door throws only if the body throws.  The result goes into the
// Record with no move, and a moved Record moves its parts with no throw.
template <typename Source, typename Body>
inline constexpr bool read_view_door_nothrow_v =
    ::foundation::linear::LentNothrowCall<Body,
                                          ReadView<typename Source::tag_type, typename Source::brand_type> const&>;

struct read_view_door {
    // Complexity: the cost of the body.  The frame holds the source and
    // one empty view, so the door adds no instruction when it is inlined.
    template <typename Source, typename Body>
    [[nodiscard]] static constexpr auto lend(Source&& source,
                                             Body&& body) noexcept(read_view_door_nothrow_v<Source, Body>) {
        using Tag = typename Source::tag_type;
        using Brand = typename Source::brand_type;
        using View = ReadView<Tag, Brand>;
        using Result = read_view_result_t<Body, Tag, Brand>;
        static_assert(ReadViewResultStaysInside<Result>,
                      "with_read_view: the body returns a reference, a type that names a ReadView, a type that "
                      "holds an untyped address (a pointer to void or to a function, as in std::function, "
                      "std::any or a coroutine handle), or a lambda whose captures cannot be read.  The result "
                      "leaves the frame of the door, so return a value that does not hold the view");
        // A reference result fails the first assertion, so the second one
        // judges only a result that stays inside.
        constexpr bool is_refused = !ReadViewResultStaysInside<Result> || !ReadViewResultFitsARecord<Result>;
        static_assert(!ReadViewResultStaysInside<Result> || ReadViewResultFitsARecord<Result>,
                      "with_read_view: the body returns a value whose move or end can throw.  The door gives the "
                      "value and the source back in one Record, and a part of a Record moves and ends with no "
                      "throw, so return a value whose move and destructor are noexcept");
        if constexpr (std::is_same_v<Source, SharedPermissionGuard<Tag, Brand>>) {
            // A guard that a move emptied holds no share, so it opens no
            // view.  The fact is a fatal invariant, for the reason of the
            // loan below: under the ignore semantic the view would read
            // with no share, beside a writer.
            CRUCIBLE_FATAL_INVARIANT(source.holds_share());
        }
        if constexpr (std::is_same_v<Source, ReadLoan<Tag, Brand>>) {
            // A loan that a move emptied opens no view.  The fact is a fatal
            // invariant, because a precondition is only an assumption under
            // the ignore semantic, and the view would read beside a writer.
            CRUCIBLE_FATAL_INVARIANT(source.identity_.is_held());
        }
        Source held{std::move(source)};
        View const view{};
        if constexpr (std::is_void_v<Result>) {
            ::foundation::linear::call_lent(std::forward<Body>(body), view);
            return held;
        } else if constexpr (is_refused) {
            // An assertion above refuses the result.  This arm builds no
            // Record, so the refusal is the one error.
            return held;
        } else {
            return ::foundation::core::Record<std::remove_cv_t<Result>, Source>{
                ::foundation::linear::call_lent(std::forward<Body>(body), view), std::move(held)};
        }
    }
};

}  // namespace detail

// Lends the source to the body and hands it back.  A body that returns
// nothing gives the source back.  A body that returns a value gives a
// Record of that value and the source.  The body holds no linear value by
// value, and it stores no borrow outside the frame (FrameGates of
// foundation/core/DoorGates.h).
template <typename Source, typename Body>
    requires ReadViewSource<Source> && ReadViewNeedsNoCtx<typename Source::tag_type>
          && ReadViewBody<Body, typename Source::tag_type, typename Source::brand_type>
          && ::foundation::core::FrameGates<Body>
[[nodiscard]] constexpr auto with_read_view(Source&& source,
                                            Body&& body) noexcept(detail::read_view_door_nothrow_v<Source, Body>) {
    return detail::read_view_door::lend(std::move(source), std::forward<Body>(body));
}

// A named source stays with the caller while the body runs, so the body
// could move it or end it through a capture.  The deleted twin refuses a
// named source, and a const one, which cannot be moved into the frame.
// It carries the row gate, so an effectful region is refused by the gate
// that names the row.
template <typename Source, typename Body>
    requires(std::is_lvalue_reference_v<Source> || std::is_const_v<std::remove_reference_t<Source>>)
             && ReadViewSource<std::remove_cvref_t<Source>>
             && ReadViewNeedsNoCtx<typename std::remove_cvref_t<Source>::tag_type>
constexpr void with_read_view(Source&&, Body&&) =
    delete("with_read_view lends its source to the body and hands the source back.  Pass the source with "
           "std::move, and keep the source that the call returns");

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).  The
// overload tests no call, as the twin of call_lent does: ReadViewBody refuses
// a linear body.
template <typename Source, typename Body>
    requires ReadViewSource<Source> && ReadViewNeedsNoCtx<typename Source::tag_type>
              && ::foundation::core::LinearBody<Body>
constexpr void with_read_view(Source&&, Body&&) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A body that stores a borrow outside the frame binds to this overload, so
// the refusal gives its reason (StoringBody of foundation/core/DoorGates.h).
// A Ref of the view in an object of the caller would name the frame of the
// door after the door returns.
template <typename Source, typename Body>
    requires ::foundation::core::StoringBody<Body> && ReadViewSource<Source>
              && ReadViewNeedsNoCtx<typename Source::tag_type>
              && ReadViewBody<Body, typename Source::tag_type, typename Source::brand_type>
constexpr void with_read_view(Source&&, Body&&) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// ── The view ─────────────────────────────────────────────────────────

template <typename Tag, typename Brand>
class [[nodiscard]] ReadView {
    static_assert(::foundation::brand::IsBrand<Brand>, "ReadView<Tag, Brand>: Brand must be an empty class type: "
                                                       "the brand of the source of the view, or DefaultBrand.");

public:
    using tag_type = Tag;
    using brand_type = Brand;

    // No copy and no move, so no view leaves the frame of its door.  A
    // copy or a move could build a view inside a longer-lived object,
    // for example through std::optional::emplace.  With all four deleted
    // and the default constructor private, no constructor is trivial, so
    // std::bit_cast and std::start_lifetime_as refuse the type too.
    ReadView(const ReadView&) = delete("a ReadView lives in the frame of its door. A copy could outlive the source");
    ReadView(ReadView&&) = delete("a ReadView lives in the frame of its door. A move could carry it out of the frame");
    ReadView& operator=(const ReadView&) = delete("a ReadView binds one frame. Assignment would rebind it");
    ReadView& operator=(ReadView&&) = delete("a ReadView binds one frame. Assignment would rebind it");

    // User-provided, and not defaulted.  With every copy and move
    // deleted, GCC 16 still calls the class trivially copyable, because
    // it counts a deleted member as trivial, and std::bit_cast then
    // builds a view from a byte.  A destructor that is not trivial
    // refuses std::bit_cast and std::start_lifetime_as.  It compiles to
    // nothing, because the class is empty.
    constexpr ~ReadView() {}

    static void* operator new(std::size_t) = delete("a ReadView lives in the frame of its door, not on the heap");
    static void* operator new[](std::size_t) = delete("a ReadView lives in the frame of its door, not on the heap");
    static void* operator new(std::size_t,
                              std::align_val_t) = delete("a ReadView lives in the frame of its door, not on the heap");
    static void* operator new[](std::size_t, std::align_val_t) =
        delete("a ReadView lives in the frame of its door, not on the heap");
    static void operator delete(void*) = delete;
    static void operator delete[](void*) = delete;
    static void operator delete(void*, std::align_val_t) = delete;
    static void operator delete[](void*, std::align_val_t) = delete;

private:
    // A proof that is built from nothing is not a proof.  Only the door
    // reaches this constructor.
    constexpr ReadView() noexcept {}

    friend struct detail::read_view_door;
};

// ── The loan ─────────────────────────────────────────────────────────

// One read right over a region whose token is parked.  A loan moves, so
// it can travel in a message to a reader on another thread, and it does
// not copy, so one parked token has one loan.  A view comes from a loan
// only through with_read_view.
// A loan is a linear value: the lender gets its token back only with the
// loan, so a lost loan keeps the token parked.
template <typename Tag, typename Brand>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] ReadLoan {
    static_assert(PermissionTag<Tag>, "ReadLoan<Tag>: Tag must be an empty non-union class type, as a "
                                      "Permission tag is");
    static_assert(::foundation::brand::IsBrand<Brand>, "ReadLoan<Tag, Brand>: Brand must be an empty class type: "
                                                       "the brand of the parked token, or DefaultBrand.");

public:
    using tag_type = Tag;
    using brand_type = Brand;

    // No conversion drops the brand of a loan.  A loan of one region ends
    // only the parked token of that region.
    ReadLoan(const ReadLoan&) = delete("a ReadLoan is one read right. A copy is a second right that the parked "
                                       "token does not wait for");
    ReadLoan& operator=(const ReadLoan&) = delete("a ReadLoan is one read right. A copy is a second right that "
                                                  "the parked token does not wait for");
    // A loan holds the Identity of its mint as a right of one holder, so a move
    // empties the source, and the old name of a moved loan opens no view and
    // ends no loan.  The rule use-after-move does not see each such name, as a
    // second reference parameter that names one object.  The move is
    // user-provided in the Identity, so std::bit_cast refuses the loan and the
    // ABI passes it by value in memory.  The annotation no_start_over_bytes
    // refuses the checked lifetime start.
    [[nodiscard]] constexpr ReadLoan(ReadLoan&&) noexcept = default;
    constexpr ReadLoan& operator=(ReadLoan&&) noexcept = default;
    ~ReadLoan() = default;

private:
    [[nodiscard]] constexpr explicit ReadLoan(::foundation::core::Identity identity) noexcept : identity_{identity} {}

    // The Identity of the mint, which no code builds from bytes (its seal).
    ::foundation::core::UniqueIdentity identity_;

    friend struct detail::read_view_door;

    template <typename Tag_, typename Brand_>
        requires ReadViewNeedsNoCtx<Tag_>
    friend ::foundation::core::Record<ReadLoan<Tag_, Brand_>, LentPermission<Tag_, Brand_>>
    mint_read_loan(Permission<Tag_, Brand_>&& token) noexcept;

    template <typename Tag_, typename Brand_>
        requires ReadViewNeedsNoCtx<Tag_>
    friend Permission<Tag_, Brand_> mint_permission_after_loan(LentPermission<Tag_, Brand_>&& lent,
                                                               ReadLoan<Tag_, Brand_>&& loan) noexcept;
};

// The token of a region while its read loan is out.  It holds the token
// and gives no access to it.  Only mint_permission_after_loan, which
// takes the loan too, gives the token back, so that mint is the release
// door of a parked token.  A parked token is a linear value, as the token
// that it holds is.
template <typename Tag, typename Brand>
class [[nodiscard]][[= ::foundation::linear::linear{}]] LentPermission {
public:
    using tag_type = Tag;
    using brand_type = Brand;

    // No conversion drops the brand of a parked token, as no conversion
    // drops the brand of its loan.
    LentPermission(const LentPermission&) = delete("a LentPermission holds a linear token. A copy is a second owner");
    LentPermission&
    operator=(const LentPermission&) = delete("a LentPermission holds a linear token. A copy is a second owner");
    // A move empties the source, so the old name of a moved parked token gives
    // no token back.  The token that it holds is an empty class and keeps no
    // record of a move, so the Identity is the one record.
    [[nodiscard]] constexpr LentPermission(LentPermission&& other) noexcept
        : parked_{std::move(other.parked_)}, identity_{std::move(other.identity_)} {}
    LentPermission&
    operator=(LentPermission&&) = delete("a LentPermission binds one loan. Assignment would drop the token it holds");
    ~LentPermission() = default;

private:
    [[nodiscard]] constexpr LentPermission(Permission<Tag, Brand>&& token,
                                           ::foundation::core::Identity identity) noexcept
        : parked_{std::move(token)}, identity_{identity} {}

    [[no_unique_address]] Permission<Tag, Brand> parked_;
    // The Identity of the mint, which the loan of the mint holds too.
    ::foundation::core::UniqueIdentity identity_;

    template <typename Tag_, typename Brand_>
        requires ReadViewNeedsNoCtx<Tag_>
    friend ::foundation::core::Record<ReadLoan<Tag_, Brand_>, LentPermission<Tag_, Brand_>>
    mint_read_loan(Permission<Tag_, Brand_>&& token) noexcept;

    template <typename Tag_, typename Brand_>
        requires ReadViewNeedsNoCtx<Tag_>
    friend Permission<Tag_, Brand_> mint_permission_after_loan(LentPermission<Tag_, Brand_>&& lent,
                                                               ReadLoan<Tag_, Brand_>&& loan) noexcept;
};

template <typename Tag, typename Brand>
    requires ReadViewNeedsNoCtx<Tag>
[[nodiscard]] ::foundation::core::Record<ReadLoan<Tag, Brand>, LentPermission<Tag, Brand>>
mint_read_loan(Permission<Tag, Brand>&& token) noexcept {
    ::foundation::core::Identity const identity = ::foundation::core::mint_identity();
    return {ReadLoan<Tag, Brand>{identity}, LentPermission<Tag, Brand>{std::move(token), identity}};
}

template <typename Tag, typename Brand>
    requires ReadViewNeedsNoCtx<Tag>
[[nodiscard]] Permission<Tag, Brand> mint_permission_after_loan(LentPermission<Tag, Brand>&& lent,
                                                                ReadLoan<Tag, Brand>&& loan) noexcept {
    // The check stands for fact 2 of foundation/Brand.h, because no type tells two runs of one site apart.
    CRUCIBLE_FATAL_INVARIANT(lent.identity_.pairs_with(loan.identity_));
    ReadLoan<Tag, Brand> ended{std::move(loan)};
    (void)ended;
    LentPermission<Tag, Brand> held{std::move(lent)};
    return std::move(held.parked_);
}

// The fixture tags of the checks of this header.  They stay here, beside
// their rows, so that test/test_permission_row_roster.cpp finds the
// admitted one when it walks the permission tags.  Each one declares its
// row as a member, so permission_rows holds only the edges of the
// canonical tags of Permission.h.
namespace detail {
struct read_view_test_tag {
    using permission_row = ::foundation::effects::Row<>;
};
struct read_view_brand_a {};
struct read_view_brand_b {};
// Two tags the row gate must refuse, kept beside the one it admits: a
// region whose row names an effect, and a region that declares no row.
struct read_view_effectful_tag {
    using permission_row = ::foundation::effects::Row<::foundation::effects::Effect::IO>;
};
struct read_view_rowless_tag {};
}  // namespace detail

namespace row_discipline {
struct read_view;
struct read_loan;
struct lent_permission;
}  // namespace row_discipline

}  // namespace foundation::permissions

// A borrow of a region folds the region's row as its payload, as the
// tokens in Permission.h do, so a view over an IO region is not a view
// over a pure one.  The loan and the parked token fold the same row
// under their own disciplines.
namespace foundation::diag {

template <typename Tag, typename Brand>
struct row_hash_contribution<::foundation::permissions::ReadView<Tag, Brand>> {
    static constexpr std::uint64_t value =
        discipline_row_hash_v<::foundation::permissions::row_discipline::read_view,
                              ::foundation::permissions::detail::row_payload_of_tag_t<Tag>>;
};

template <typename Tag, typename Brand>
struct row_hash_contribution<::foundation::permissions::ReadLoan<Tag, Brand>> {
    static constexpr std::uint64_t value =
        discipline_row_hash_v<::foundation::permissions::row_discipline::read_loan,
                              ::foundation::permissions::detail::row_payload_of_tag_t<Tag>>;
};

template <typename Tag, typename Brand>
struct row_hash_contribution<::foundation::permissions::LentPermission<Tag, Brand>> {
    static constexpr std::uint64_t value =
        discipline_row_hash_v<::foundation::permissions::row_discipline::lent_permission,
                              ::foundation::permissions::detail::row_payload_of_tag_t<Tag>>;
};

}  // namespace foundation::diag
