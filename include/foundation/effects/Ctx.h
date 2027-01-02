#pragma once

// An execution context is the scope an operation runs in: which
// capability source the caller holds, and which effects the scope has
// claimed.  A body that claims row R may run in a context whose row
// covers R, and a context may claim no more than its capability source
// permits.  That pair is the whole of reject-by-default for effects: a
// context minted with the empty row admits nothing effectful, and every
// relaxation is a wider row named in the type.
//
// A context carries a capability source and a row, and no other axis: no
// NUMA policy, allocator class, heat tier, cache residency, workload hint
// or progress class.  A caller that wants to say how hot a path is or
// which allocator it reaches for grades the value with the band wrapper
// for that axis.  A channel or a fork that wants a budget takes it as its
// own parameter.  A context describes the surrounding scope, not a value.
//
// A context that holds a gate keeps the level of that gate in its source (the
// held source), so the gates that a scope holds are a fact of the source
// axis.

#include <foundation/reflect/Members.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/FpMode.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/os/ClaimRegistry.h>
#include <foundation/os/FpControl.h>
#include <foundation/reflect/Hash.h>

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <string_view>
#include <type_traits>
#include <vector>

namespace foundation {

// The levels of the gates of the foundation layer (the level of a gate
// below).  No gate of foundation exists: a gate waits through the futex door
// of fixy, so each gate of the tree is in fixy or in the product.
enum class GateLevel : std::uint8_t {
};

}  // namespace foundation

namespace foundation::effects {

namespace testing {
struct ForegroundWitness;
}  // namespace testing

// The owner of the foreground key, and the producer claim that is its one
// friend.  Both are defined below in this header, for the reason
// Effect.h gives for the other owners.
namespace host {
struct ForegroundOwner;
template <class Brand>
class ProducerClaim;
}  // namespace host

// Declared here so that a branded source can name the one context that
// builds it in place.  The definition and its default arguments are below.
template <class Cap, class Row>
class Ctx;

namespace detail::ctx_mint {

// Both constructors are user-provided, for the reason Effect.h gives for
// the other keys: a key with a trivial constructor is built by
// std::bit_cast or std::start_lifetime_as without the access check.
class fg_key {
private:
    constexpr fg_key() noexcept {}

    friend struct ::foundation::effects::host::ForegroundOwner;
    friend struct ::foundation::effects::testing::ForegroundWitness;

public:
    constexpr fg_key(const fg_key&) noexcept {}
};

}  // namespace detail::ctx_mint

// The level of a gate (fixy/os/SpinLock.h) in the order of the locks.
//
// Each layer has one enum of the levels of its gates: enum class GateLevel :
// std::uint8_t in the namespace crucible, fixy or foundation, directly under
// the global namespace.  The order of the levels is the direction of the
// calls.  Code of a higher layer holds its gate and calls down into the base,
// so each level of crucible is below each level of fixy, and each level of
// fixy is below each level of foundation.  Inside a layer, the value of the
// enum gives the order.  A gate gets its level from the gates that its holder
// can take while it holds it: a gate whose holder takes no other gate has the
// top of the range of its layer.
//
// A context that holds a gate (the held source below) takes a gate only of a
// level above the level that it holds.  So each thread takes its gates in one
// order, and no two threads wait on each other in a cycle.  Two gates of one
// level do not nest.  Two objects of one gate type have one level, so they do
// not nest either: such a pair, such as the two accounts of a transfer, needs
// one gate of its own over the data of the two.
//
// The test reads the enum by reflection, in a function at namespace scope
// that is not a template, so no unit can specialize what it admits.  A file
// outside the base declares nothing in the namespace fixy or foundation (the
// rule base-namespace), so no enum of the product poses as a level of the
// base.
namespace detail {

// The count of the layers of the gates.
inline constexpr std::size_t gate_layer_count = 3;

}  // namespace detail

// The rank of the layer of the type of a gate level, from the outer layer,
// which has the lower levels: crucible 0, fixy 1, foundation 2.  The count of
// the layers for a type that is no gate level.  The base type is
// std::uint8_t, which is unsigned char on each platform of the tree.
[[nodiscard]] consteval std::size_t gate_layer_rank(std::meta::info type) {
    namespace refl = ::foundation::reflect;
    std::meta::info const bare = std::meta::dealias(std::meta::remove_cv(type));
    if (!std::meta::is_scoped_enum_type(bare) || !refl::has_identifier_named(bare, "GateLevel")
        || std::meta::dealias(std::meta::underlying_type(bare)) != ^^unsigned char) {
        return detail::gate_layer_count;
    }
    // The global namespace has no parent, so an enum there is no level.
    std::meta::info const layer = std::meta::parent_of(bare);
    if (!std::meta::is_namespace(layer) || layer == ^^:: || std::meta::parent_of(layer) != ^^::) {
        return detail::gate_layer_count;
    }
    if (refl::has_identifier_named(layer, "crucible")) return 0;
    if (refl::has_identifier_named(layer, "fixy")) return 1;
    if (refl::has_identifier_named(layer, "foundation")) return 2;
    return detail::gate_layer_count;
}

// A value of the enum of the gate levels of a layer.
template <class Level>
concept IsGateLevel = gate_layer_rank(^^Level) < detail::gate_layer_count;

// The level Low is below the level High in the order of the gates: the rank
// of its layer is lower, or the rank is the same and its value is lower.  The
// key of a level is the rank of its layer times 256, plus its value.  It is a
// concept, so no unit can specialize what it admits.
template <auto Low, auto High>
concept GateLevelBelow =
    IsGateLevel<decltype(Low)> && IsGateLevel<decltype(High)>
    && (gate_layer_rank(^^decltype(Low)) * std::size_t{256} + std::size_t{static_cast<std::uint8_t>(Low)}
        < gate_layer_rank(^^decltype(High)) * std::size_t{256} + std::size_t{static_cast<std::uint8_t>(High)});

// The brand of a thread (the thread source below).  A brand is a type with
// no value.  Each door that starts a thread gives each body the context of a
// brand of its own (child_thread), and the thread of the entry of the
// process, a test driver too, has the brand main_thread of
// foundation/effects/Effect.h.
//
// A context of a bare source names no thread, and its brand reads as
// calling_thread of foundation/effects/Effect.h.

// The brand of the thread of the body Index of the door call Site, started
// by a thread of the brand ParentBrand.  Site is the fresh brand of the call
// (foundation/Brand.h), so the bodies of two call sites have two brands.  The
// bodies of one call site in a loop, such as the workers of one spawn, share
// one brand: the brand proves a thread of that call site, not one thread.
template <class ParentBrand, class Site, std::size_t Index>
struct child_thread final {};

namespace ctx_cap {

// Declared here so that the concept of a thread source and the held source can
// name it.  The definition is below.
template <class Source, class Brand>
    requires IsContext<Source> && SoleThreadBrand<Brand>
class OnThread;

}  // namespace ctx_cap

// A thread source is recognized by reflection on its template, in a function
// at namespace scope that is not a template, so no translation unit can
// specialize the test.
[[nodiscard]] consteval bool is_thread_source(std::meta::info type) {
    const std::meta::info dealiased = std::meta::dealias(type);
    return std::meta::has_template_arguments(dealiased) && std::meta::template_of(dealiased) == ^^ctx_cap::OnThread;
}

template <class T>
concept IsThreadSource = is_thread_source(^^T);

// A source that a held source can hold: a rostered context, or a thread
// source over one.
template <class T>
concept IsHoldableSource = IsContext<T> || IsThreadSource<T>;

namespace ctx_cap {

// Declared here so that the value atoms of a held source can name the one
// source that builds them.  The definition is below.
template <class Source, auto Level>
    requires IsHoldableSource<Source> && IsGateLevel<decltype(Level)>
class Held;

// The value atoms of a held source: a copy of each field of the source
// (AtomField of Effect.h).  A door that copies an atom from a context
// (extract_bare_from_ctx below) reads a held source as it reads its source.
// The constructor is private, and the held source is its one friend.
template <class PermittedRow>
struct HeldAtoms;

template <Effect Own, Effect... Holds>
struct HeldAtoms<Row<Own, Holds...>> : ::foundation::effects::detail::AtomField<Holds>... {
private:
    template <class Fields>
    constexpr explicit HeldAtoms(Fields const& fields) noexcept
        : ::foundation::effects::detail::AtomField<Holds>(
              static_cast<::foundation::effects::detail::AtomField<Holds> const&>(fields))... {}

    template <class Source, auto Level>
        requires IsHoldableSource<Source> && IsGateLevel<decltype(Level)>
    friend class Held;

    template <class Source, class Brand>
        requires IsContext<Source> && SoleThreadBrand<Brand>
    friend class OnThread;
};

// The tag of the constructors that build a held source in place: the one of
// the held source and the one of its context.  Both are private, so the tag
// opens no door.
struct HeldBuild final {};

}  // namespace ctx_cap

namespace ctx_cap {
// The foreground thread holds no value atom.  A reach for one fails to
// compile, because this source has no member of any capability type.  It
// permits the empty row, spelled the way a context spells its own, so
// that one reader below serves every source.
//
// It is still evidence.  A branded source names the single-producer
// state whose claim built it, and only the claim of that brand builds
// one.  A gate of the brand therefore states that its caller runs on the
// thread that owns that state, and it refuses the claim of any other
// state.  The unbranded source below names no state, and any translation
// unit can declare a brand of its own, so no route turns a branded source
// into an unbranded one.  Only the test door builds the unbranded source.
//
// A branded source has no copy and no move, so the context that holds one
// has none either.  A by-value lambda capture or a thread argument makes
// a copy, and the copy on the other thread is evidence of a claim that
// the thread does not hold.  The context builds the source in place from
// the key, and every gate takes the context by reference.  The destructor
// is user-provided, so the type is not trivially copyable and
// std::bit_cast refuses it.  The annotation makes the checked lifetime
// start refuse it and every class that holds one.
//
// A reference to a context can still reach another thread, for example
// through a lambda that captures it by reference.  A cold gate of the
// brand therefore also checks the calling thread at run time, against the
// live claims of the brand (host::require_brand_thread below).  A gate
// that runs for each op does not do this check, because the check reads
// the thread identity.  One residual stays: a reference to a context,
// captured and used on another thread, at a gate that runs for each op.
// The run-time check also admits every thread while no claim of the brand
// is live.  The test door builds a context with no claim, and a context
// can stay after the claim that built it.
//
// The unbranded source keeps a trivial copy constructor, so a call passes
// it in no register.  Its copy assignment is user-provided, so
// std::bit_cast refuses it, and the annotation refuses the checked
// lifetime start.
//
// The source belongs to the thread that holds the claim of its brand, so it
// neither moves to another thread nor gives a reference to two threads
// (foundation/Transfer.h).  A class that holds a reference to it is neither
// Sendable nor Shareable, and a door that starts a thread refuses it.  Each
// source states no_static_storage{}, so no object of static storage holds a
// context.
template <class Brand>
class[[= ::foundation::lifetime::no_start_over_bytes{}]][[= ::foundation::transfer::not_sendable{}]]
     [[= ::foundation::transfer::not_shareable{}]][[= ::foundation::transfer::no_static_storage{}]] BrandedFg {
public:
    using brand_type = Brand;

    template <template <Effect...> class R>
    using permitted_as = R<>;

    BrandedFg(const BrandedFg&) = delete("a copy of a branded source can go to a thread that holds no claim");
    BrandedFg(BrandedFg&&) = delete("a moved branded source can go to a thread that holds no claim");
    BrandedFg&
    operator=(const BrandedFg&) = delete("a copy of a branded source can go to a thread that holds no claim");
    BrandedFg& operator=(BrandedFg&&) = delete("a moved branded source can go to a thread that holds no claim");

    // User-provided, so the source is not trivially copyable.  GCC counts a
    // class whose copies are all deleted as trivially copyable, and
    // std::bit_cast would then build one from a byte.
    constexpr ~BrandedFg() noexcept {}

private:
    constexpr explicit BrandedFg(detail::ctx_mint::fg_key) noexcept {}

    // Only the context builds the source, from the key that a producer
    // claim or the test witness gives it.
    friend class ::foundation::effects::Ctx<BrandedFg, ::foundation::effects::Row<>>;
};

// The unbranded source is the foreground source of calling_thread: it names
// the thread that holds it, with no name, so it goes to no other thread and
// gives a reference to no other thread, as a bare rostered source does.
class[[= ::foundation::lifetime::no_start_over_bytes{}]][[= ::foundation::transfer::not_sendable{}]]
     [[= ::foundation::transfer::not_shareable{}]][[= ::foundation::transfer::no_static_storage{}]] Fg {
public:
    template <template <Effect...> class R>
    using permitted_as = R<>;

    constexpr explicit Fg(detail::ctx_mint::fg_key) noexcept {}

    constexpr Fg(const Fg&) noexcept = default;
    constexpr Fg(Fg&&) noexcept = default;
    constexpr Fg& operator=(const Fg&) noexcept { return *this; }
    constexpr Fg& operator=(Fg&&) noexcept { return *this; }
    ~Fg() = default;
};

// The source of a kernel context.  A kernel runs on one thread, under the
// FP mode Mode of the register of that thread, and the source permits the
// empty row: no allocation, no IO, no block and no Nondet.  The source keeps
// the address of the FP scope that it came from and the thread of the mint
// (foundation/os/FpControl.h).  The address is a borrow, so a body of the
// frame door of the scope cannot give the context back past the end of the
// scope (FpScopeBody).  It has no copy and no move, as a branded source has
// none.  Only the kernel context builds it, and only
// mint_kernel_context builds a kernel context.
template <class Brand, ::foundation::core::FpMode Mode>
class[[= ::foundation::lifetime::no_start_over_bytes{}]] KernelSource {
public:
    using brand_type = Brand;
    static constexpr ::foundation::core::FpMode fp_mode = Mode;

    template <template <Effect...> class R>
    using permitted_as = R<>;

    KernelSource(const KernelSource&) = delete("a copy of a kernel source can go to a thread whose register holds "
                                               "another mode");
    KernelSource(KernelSource&&) = delete("a moved kernel source can go to a thread whose register holds another "
                                          "mode");
    KernelSource& operator=(const KernelSource&) = delete("a kernel source names one scope of one thread");
    KernelSource& operator=(KernelSource&&) = delete("a kernel source names one scope of one thread");
    constexpr ~KernelSource() noexcept {}

    // The epoch of the FP scope of the mint, and the thread of the mint.
    [[nodiscard]] std::uint64_t fp_scope_epoch() const noexcept { return scope_->epoch(); }
    [[nodiscard]] constexpr ::foundation::core::ThreadIdentity thread() const noexcept { return thread_; }

private:
    constexpr KernelSource(::foundation::os::FpScope<Mode> const& scope,
                           ::foundation::core::ThreadIdentity thread) noexcept
        : scope_{&scope}, thread_{thread} {}

    friend class ::foundation::effects::Ctx<KernelSource, ::foundation::effects::Row<>>;

    ::foundation::os::FpScope<Mode> const* scope_ = nullptr;
    ::foundation::core::ThreadIdentity thread_ = ::foundation::core::ThreadIdentity::no_thread;
};

// The source of a context that holds a gate (the level of a gate): the
// rostered source Source of the context that took the gate, and the level
// Level of the deepest gate that the context holds.  A gate admits such a
// context only for a level above Level.  The source permits the row of Source
// and holds its value atoms, so each door that reads a row or copies an atom
// reads the context as it reads a context of Source.
//
// A gate asks Block or Div, so only a context of a rostered source takes one,
// and a held source holds a rostered one or a thread source over one.  A held
// source over a thread source keeps that thread source as its source_type, so
// the brand of the thread stays in the type of the held context.  The source
// has no copy and no move, and it goes to no other thread
// (foundation/Transfer.h): a copy that outlives the body of its gate, or a
// copy on another thread, would name a level that no thread holds.  Only a
// context builds one, from the fields of the source of the context that takes
// the gate (mint_held_context below).  The destructor is user-provided, so the
// type is not trivially copyable and std::bit_cast refuses it.
template <class Source, auto Level>
    requires IsHoldableSource<Source> && IsGateLevel<decltype(Level)>
class[[= ::foundation::lifetime::no_start_over_bytes{}]][[= ::foundation::transfer::not_sendable{}]]
     [[= ::foundation::transfer::not_shareable{}]][[= ::foundation::transfer::no_static_storage{}]] Held
    : public HeldAtoms<typename Source::template permitted_as<Row>> {
public:
    using source_type = Source;
    // A thread source of a thread door names a brand of a lambda type, which
    // has no linkage, so a unit that reads no level would warn on the member.
    [[maybe_unused]] static constexpr auto level = Level;

    template <template <Effect...> class R>
    using permitted_as = typename Source::template permitted_as<R>;

    Held(const Held&) = delete("a held source names a gate that one thread holds for one body: a copy can outlive "
                               "the body or go to another thread");
    Held(Held&&) = delete("a held source names a gate that one thread holds for one body: a moved source can "
                          "outlive the body or go to another thread");
    Held& operator=(const Held&) = delete("a held source names one gate of one body");
    Held& operator=(Held&&) = delete("a held source names one gate of one body");
    constexpr ~Held() noexcept {}

private:
    // The tag keeps the copy constructor out of a build from a held source of
    // the same type.
    template <class Fields>
    constexpr Held(HeldBuild /*tag*/, Fields const& fields) noexcept
        : HeldAtoms<typename Source::template permitted_as<Row>>(fields) {}

    template <class, class>
    friend class ::foundation::effects::Ctx;
};

// The source of a context of one thread: the rostered source Source (Bg, Init
// or Test), and the brand Brand of the thread that may use the context.  The
// source permits the row of Source and holds its value atoms, as a held source
// does, so each door that reads a row or copies an atom reads the context as
// it reads a context of Source.
//
// The source belongs to the thread of its brand, so it goes to no other thread
// and gives a reference to no other thread (foundation/Transfer.h).  Each door
// that starts a thread refuses it, and gives each body a context of a brand of
// its own, minted for the thread of the body (detail::mint_thread_context_
// below).  A copy on the thread of the brand is legal, so a call can take the
// context by value.  The copy assignment is user-provided, so the type is not
// trivially copyable and std::bit_cast refuses it.
//
// The brand names one thread (SoleThreadBrand).  The context of calling_thread
// holds the bare source, so no thread source names that brand.
//
// No door gives the rostered source out of a thread source, and the thread
// source is no base of it.  One build drops the name of the thread: the erase
// of Ctx below gives the context of calling_thread over the same source,
// on the same thread.  No route goes back from calling_thread to a name, and
// each other context that a thread source builds, a narrowed one, a held one
// or the context of a child thread, names a brand.
template <class Source, class Brand>
    requires IsContext<Source> && SoleThreadBrand<Brand>
class[[= ::foundation::lifetime::no_start_over_bytes{}]][[= ::foundation::transfer::not_sendable{}]]
     [[= ::foundation::transfer::not_shareable{}]][[= ::foundation::transfer::no_static_storage{}]] OnThread
    : public HeldAtoms<typename Source::template permitted_as<Row>> {
public:
    using source_type = Source;
    using brand_type = Brand;

    template <template <Effect...> class R>
    using permitted_as = typename Source::template permitted_as<R>;

    constexpr OnThread(const OnThread&) noexcept = default;
    constexpr OnThread(OnThread&&) noexcept = default;
    constexpr OnThread& operator=(const OnThread&) noexcept { return *this; }
    constexpr OnThread& operator=(OnThread&&) noexcept { return *this; }
    constexpr ~OnThread() noexcept = default;

private:
    // The tag keeps the copy constructor out of a build from the fields of a
    // source.
    template <class Fields>
    constexpr OnThread(HeldBuild /*tag*/, Fields const& fields) noexcept
        : HeldAtoms<typename Source::template permitted_as<Row>>(fields) {}

    // The build of an owner door of foundation/effects/Effect.h, from the
    // rostered source that the door mints for the entry of a thread.
    constexpr explicit OnThread(Source const& source) noexcept
        : HeldAtoms<typename Source::template permitted_as<Row>>(source) {}

    template <class, class>
    friend class ::foundation::effects::Ctx;
    friend struct ::foundation::effects::host::InitOwner;
    friend struct ::foundation::effects::host::BackgroundOwner;
};

// These name the same three types the enclosing namespace declares.
// Either spelling works; the aliases only give the axis a uniform look.
using Bg = ::foundation::effects::Bg;
using Init = ::foundation::effects::Init;
using Test = ::foundation::effects::Test;
}  // namespace ctx_cap

// A capability source is the foreground marker or a rostered context.
// This is a concept over the roster in Effect.h, so nothing a
// translation unit declares can add a source.  The value and the trait
// spellings are derived from it and read by nothing that gates.
//
// A branded source is recognized by reflection on its template, in a
// function at namespace scope that is not a template, so no translation
// unit can specialize the test.
[[nodiscard]] consteval bool is_branded_foreground(std::meta::info type) {
    const std::meta::info dealiased = std::meta::dealias(type);
    return std::meta::has_template_arguments(dealiased) && std::meta::template_of(dealiased) == ^^ctx_cap::BrandedFg;
}

template <class T>
concept IsBrandedForeground = is_branded_foreground(^^T);

// A kernel source is recognized the same way.
[[nodiscard]] consteval bool is_kernel_source(std::meta::info type) {
    const std::meta::info dealiased = std::meta::dealias(type);
    return std::meta::has_template_arguments(dealiased) && std::meta::template_of(dealiased) == ^^ctx_cap::KernelSource;
}

template <class T>
concept IsKernelSource = is_kernel_source(^^T);

// A held source is recognized the same way.
[[nodiscard]] consteval bool is_held_source(std::meta::info type) {
    const std::meta::info dealiased = std::meta::dealias(type);
    return std::meta::has_template_arguments(dealiased) && std::meta::template_of(dealiased) == ^^ctx_cap::Held;
}

template <class T>
concept IsHeldSource = is_held_source(^^T);

template <class T>
concept IsCapType = std::same_as<T, ctx_cap::Fg> || IsBrandedForeground<T> || IsKernelSource<T> || IsHeldSource<T>
                 || IsThreadSource<T> || IsContext<T>;

// The one door of a kernel context, declared here so that the context can
// name it as a friend.  The definition is below.
template <class Brand, ::foundation::core::FpMode Mode>
    requires ::foundation::os::EncodableFpMode<Mode>
[[nodiscard]] auto mint_kernel_context(::foundation::os::FpScope<Mode> const& scope) noexcept
    -> Ctx<ctx_cap::KernelSource<Brand, Mode>, Row<>>;
template <class T>
inline constexpr bool is_cap_type_v = IsCapType<T>;
template <class T>
struct is_cap_type : std::bool_constant<IsCapType<T>> {};

// The row recognition trait, is_effect_row, lives in Row.h beside the
// row it recognizes.

// The largest row each capability source can authorize, read off the
// source's own declaration: a context permits its own atom and the
// value atoms it holds, and the foreground marker permits nothing.  A
// context's own row must stay inside it, which is what stops a
// foreground context from claiming a background effect.
template <IsCapType Cap>
struct cap_permitted_row {
    using type = typename Cap::template permitted_as<Row>;
};

template <IsCapType Cap>
using cap_permitted_row_t = typename cap_permitted_row<Cap>::type;

// The two checks are folded into one concept so that a bad argument
// reports one diagnostic.  Conjunction short-circuits at the first
// failing atom, which also stops the Subrow atom from being substituted
// and asking a non-capability type for its permitted row.
//
// The concept is checked by a static_assert in the class body rather
// than by a constraint on the template head.  The friend declaration
// that names this template sits in Effect.h, which cannot include the
// row algebra without a cycle, so it could not repeat a matching
// constraint.
template <class Cap, class Row>
concept WellFormedCtx = IsCapType<Cap> && IsEffectRow<Row> && Subrow<Row, cap_permitted_row_t<Cap>>;

// A type is an execution context when it is a specialization of Ctx
// with the structure that the primary template gives it:
//
//   - a capability source and a row that WellFormedCtx admits
//   - cap_type and row_type naming exactly those two arguments
//   - exactly two data members, both private: the source, then the row.
//
// The check reads that structure by reflection.  A name match alone
// admits an explicit specialization of an unused row spelling, which
// replaces the whole class: it can have a public default constructor and
// no source at all, and every ctx-bound gate then admits the forged
// scope.  A specialization that passes the check holds a real capability
// source, and no route builds a source without its key.  Complexity: one
// walk over two data members for each context type.
//
// The walk reads every member with unchecked access, because the members
// it asks about are private.  It reads the type and the access of each
// member, and no splice follows, so no private state is written.
//
// Top-level cv and reference are stripped before the check, so a concept
// fed a forwarding-reference deduction still recognizes the context.
//
// The check is a function that is not a template, and the concept reads
// it directly.  No translation unit can specialize either.  A variable
// template or a function template in their place is a door: an explicit
// specialization of it skips the structure test, and a plain struct with a
// row_type then passes every ctx-bound gate.  The two queries of the check
// copy into a std::vector.  A ReflectionList there costs each includer
// about 52 M instructions, and Permission.h and Closure.h give reflections
// that are no constants.
//
// The check and the concepts of the row come before the class, because the
// class names the tag door below as a friend, and the head of the door
// reads them.  Each one reads the class only when a gate evaluates it, and
// the class is complete then.
namespace detail {

// True when the class has a public member type with the identifier, and
// that member names the expected type.
[[nodiscard]] consteval bool names_member_type_(std::meta::info type, std::string_view identifier,
                                                std::meta::info expected) {
    const std::meta::info member =
        ::foundation::reflect::member_named_in(type, std::meta::access_context::current(), identifier);
    return member != std::meta::info{} && std::meta::is_type(member)
        && std::meta::dealias(member) == std::meta::dealias(expected);
}

}  // namespace detail

[[nodiscard]] consteval bool is_ctx(std::meta::info spelled) {
    const std::meta::info type = std::meta::dealias(std::meta::remove_cvref(spelled));
    if (!std::meta::has_template_arguments(type) || std::meta::template_of(type) != ^^Ctx) return false;
    const std::vector<std::meta::info> arguments = std::meta::template_arguments_of(type);
    const std::meta::info cap = arguments[0];
    const std::meta::info row = arguments[1];
    if (!std::meta::extract<bool>(std::meta::substitute(^^WellFormedCtx, {cap, row}))) return false;
    if (!detail::names_member_type_(type, "cap_type", cap) || !detail::names_member_type_(type, "row_type", row)) {
        return false;
    }
    const std::vector<std::meta::info> members =
        std::meta::nonstatic_data_members_of(type, std::meta::access_context::unchecked());
    const std::meta::info expected_types[] = {std::meta::dealias(cap), std::meta::dealias(row)};
    if (members.size() != std::size(expected_types)) return false;
    for (std::size_t index = 0; index < members.size(); ++index) {
        if (!std::meta::is_private(members[index])) return false;
        if (std::meta::dealias(std::meta::type_of(members[index])) != expected_types[index]) return false;
    }
    return true;
}

template <class T>
concept IsCtx = is_ctx(^^T);

template <IsCtx CtxT>
using cap_type_of_t = typename CtxT::cap_type;
template <IsCtx CtxT>
using row_type_of_t = typename CtxT::row_type;

// A body that claims row R may run in a context whose row covers R.
template <class CtxT, class R>
concept CtxAdmits = IsCtx<CtxT> && IsEffectRow<R> && Subrow<R, row_type_of_t<CtxT>>;

template <class CtxT, Effect Cap>
concept CtxOwnsCapability = IsCtx<CtxT> && row_contains(^^row_type_of_t<CtxT>, Cap);

// The two named lifts below cost exactly what writing the fold by hand
// costs.  What they buy is that a reviewer recognizes the shape of an
// authorization at a glance, and that a rename of the row extractor
// reaches every site through one definition.
template <class CtxT, Effect... Es>
concept CtxOwnsAnyOf = IsCtx<CtxT> && (row_contains(^^row_type_of_t<CtxT>, Es) || ...);

template <class CtxT, Effect... Es>
concept CtxOwnsAllOf = IsCtx<CtxT> && (row_contains(^^row_type_of_t<CtxT>, Es) && ...);

// A context of a pure caller: its source permits no atom.  The row of a
// context tells what one body does, and in_row drops atoms from the row with
// no evidence.  The narrowed context keeps its source, so the context of a
// test, an init step or a background stage keeps a source that permits atoms.
// A gate that promises a pure caller reads the source with this concept, and
// not only the row.  The foreground source, each branded source and the kernel
// source permit no atom.  The row of a context is a subrow of what its source
// permits, so a context that passes has the empty row too.
template <class CtxT>
concept CtxHasPureSource = IsCtx<CtxT> && Subrow<cap_permitted_row_t<cap_type_of_t<std::remove_cvref_t<CtxT>>>, Row<>>;

// The bare tag of the value atom E, from a context whose row holds E.  The
// read of a clock reader and the pop of a merge take cap::Nondet in this
// form.  The context names this door as a friend, and the door copies the
// atom from the source of the context.  It makes no capability token, so it
// holds no contract check, and a noexcept body that calls it needs no
// terminate pad.  The definition is below the class.
template <Effect E, IsCtx CtxT>
    requires CtxOwnsCapability<CtxT, E> && HasBareTag<E>
[[nodiscard]] constexpr bare_tag_t<E> extract_bare_from_ctx(CtxT const& ctx) noexcept;

// The rostered source of a source: the source itself, or the source that a
// held source holds.  The function is no template, so no unit can specialize
// its answer.
[[nodiscard]] consteval std::meta::info rostered_source_of(std::meta::info cap) {
    std::meta::info const bare = std::meta::dealias(cap);
    if (!is_held_source(bare)) return bare;
    return std::meta::dealias(
        ::foundation::reflect::member_named_in(bare, std::meta::access_context::current(), "source_type"));
}

// The context that holds a gate of the level Level, from the context CtxT that
// takes the gate: the rostered source of CtxT under that level, and the row of
// CtxT.  A context that held a gate before holds the new level, which is above
// the level that it held.
template <IsCtx CtxT, auto Level>
using held_context_t =
    Ctx<ctx_cap::Held<typename[:rostered_source_of(^^cap_type_of_t<CtxT>):], Level>, row_type_of_t<CtxT>>;

// The context holds no gate, or only gates of levels below Level (the level
// of a gate).
template <class CtxT, auto Level>
concept CtxHoldsBelow = IsCtx<CtxT> && IsGateLevel<decltype(Level)>
                     && (!IsHeldSource<cap_type_of_t<CtxT>> || GateLevelBelow<cap_type_of_t<CtxT>::level, Level>);

// A context that may hold a gate of the level Level: a context of a rostered
// source or of a held source, which holds no gate or only gates below Level.
template <class CtxT, auto Level>
concept CtxMayHoldLevel =
    IsCtx<CtxT>
    && (IsContext<cap_type_of_t<CtxT>> || IsThreadSource<cap_type_of_t<CtxT>> || IsHeldSource<cap_type_of_t<CtxT>>)
    && CtxHoldsBelow<CtxT, Level>;

// The brand of the thread of a source: the brand of a thread source, a
// branded source or a kernel source, the brand of the source that a held
// source holds, and calling_thread for a bare source.  The function is no
// template, so no unit can specialize its answer.
[[nodiscard]] consteval std::meta::info thread_brand_of(std::meta::info cap) {
    std::meta::info const bare = std::meta::dealias(cap);
    if (is_held_source(bare)) {
        return thread_brand_of(
            ::foundation::reflect::member_named_in(bare, std::meta::access_context::current(), "source_type"));
    }
    if (is_thread_source(bare) || is_branded_foreground(bare) || is_kernel_source(bare)) {
        return std::meta::dealias(
            ::foundation::reflect::member_named_in(bare, std::meta::access_context::current(), "brand_type"));
    }
    return ^^calling_thread;
}

// The rostered source under a source: the source that a held source and a
// thread source hold, at each depth, and a rostered source itself.  Each other
// source gives itself.
[[nodiscard]] consteval std::meta::info thread_base_source_of(std::meta::info cap) {
    std::meta::info const bare = std::meta::dealias(cap);
    if (!is_held_source(bare) && !is_thread_source(bare)) return bare;
    return thread_base_source_of(
        ::foundation::reflect::member_named_in(bare, std::meta::access_context::current(), "source_type"));
}

// The brand of the thread of a context.
template <IsCtx CtxT>
using brand_of_t = typename[:thread_brand_of(^^cap_type_of_t<std::remove_cvref_t<CtxT>>):];

// A context of the thread of the brand Brand.
template <class CtxT, class Brand>
concept CtxOfThread = IsCtx<CtxT> && std::same_as<brand_of_t<CtxT>, Brand>;

// A context from which a door that starts a thread mints the context of a
// child thread: its source is a rostered source (Bg, Init or Test), a thread
// source over one, or a held source over one of the two.
template <class CtxT>
concept CtxGivesThreadContexts =
    IsCtx<CtxT> && IsContext<typename[:thread_base_source_of(^^cap_type_of_t<std::remove_cvref_t<CtxT>>):]>;

// The context of a child thread of the brand ChildBrand, from the context CtxT
// of the thread that starts it: a thread source over the rostered source of
// CtxT, and the row of CtxT.  A child thread holds no gate, so the level of a
// held source does not go to the child.
template <CtxGivesThreadContexts CtxT, class ChildBrand>
using child_context_t =
    Ctx<ctx_cap::OnThread<typename[:thread_base_source_of(^^cap_type_of_t<std::remove_cvref_t<CtxT>>):], ChildBrand>,
        row_type_of_t<std::remove_cvref_t<CtxT>>>;

namespace detail {

// The context of a child thread of the brand ChildBrand, from the context of
// the thread that starts it.  A door that starts a thread calls it, one time
// for each body, and gives the context to that body only.  The context keeps
// the row of the parent, so a child holds no atom that its parent does not
// hold.  The door is in a detail namespace, so the rule owners refuses each
// use outside the base: no code of the product gives a context a brand.  The
// definition is below the class.
template <class ChildBrand, CtxGivesThreadContexts CtxT>
[[nodiscard]] constexpr auto mint_thread_context_(CtxT const& parent) noexcept -> child_context_t<CtxT, ChildBrand>;

}  // namespace detail

// The context that holds a gate of the level Level, from the context that
// takes it.  A gate door calls it, and gives the held context to its body.  A
// held context admits fewer gates than its context, and the same row, so the
// mint gives no caller a right that its context did not give.  The
// definition is below the class.
template <auto Level, class CtxT>
    requires CtxMayHoldLevel<CtxT, Level>
[[nodiscard]] constexpr auto mint_held_context(CtxT const& ctx) noexcept -> held_context_t<CtxT, Level>;

template <class Cap = ctx_cap::Fg, class Row = ::foundation::effects::Row<>>
class [[nodiscard]] Ctx {
public:
    static_assert(WellFormedCtx<Cap, Row>,
                  "One argument to Ctx is not a member of its axis, or the row exceeds what the "
                  "capability source permits.  The axes are a capability source (ctx_cap::Fg, Bg, Init, "
                  "Test) and an effect Row that is a subrow of what the source permits.");

private:
    // The members are private, and the capability member is why.  It
    // holds a context whose own default constructor is private and
    // friended here, so exposing the member would let any translation
    // unit copy out a capability context that it could not have
    // constructed for itself.
    //
    // Making this a class rather than a struct changes only the default
    // member access.
    [[no_unique_address]] Cap cap_{};
    [[no_unique_address]] Row row_{};

public:
    // Every context is handed the capability it claims, and that
    // capability IS the evidence.  No capability source has a public
    // default constructor: a background, init or test source comes from
    // mint_context, and a foreground source from its key.
    //
    // There is no default constructor.  One existed for the foreground
    // context, on the reasoning that a context which claims nothing has
    // nothing to forge.  A gate that admits only the foreground context
    // claims something, though: that the caller runs on the thread that
    // won the producer claim, and a default constructor let any thread
    // make that claim.  An older form of it was public for every
    // specialization, and `Ctx<Init, Row<Init, Alloc, IO>>{}` then
    // built an init context without the init key.
    constexpr explicit Ctx(Cap cap) noexcept
        requires(!IsBrandedForeground<Cap> && !IsKernelSource<Cap> && !IsHeldSource<Cap>)
        : cap_{cap} {}

private:
    // A held source has no copy, so the context builds it in place from the
    // fields of the source of the context that took the gate.  A thread
    // source is built in place from the fields of the source of the parent.
    // This constructor is private, so only mint_held_context, in_row and
    // detail::mint_thread_context_ build a held context or a thread context.
    template <class Fields>
    constexpr Ctx(ctx_cap::HeldBuild tag, Fields const& fields) noexcept
        requires IsHeldSource<Cap> || IsThreadSource<Cap>
        : cap_{tag, fields} {}

    template <class ChildBrand, CtxGivesThreadContexts CtxT>
    friend constexpr auto detail::mint_thread_context_(CtxT const& parent) noexcept
        -> child_context_t<CtxT, ChildBrand>;

    // in_row of one context builds a context of another row.
    template <class, class>
    friend class Ctx;

    template <auto Level, class CtxT>
        requires CtxMayHoldLevel<CtxT, Level>
    friend constexpr auto mint_held_context(CtxT const& ctx) noexcept -> held_context_t<CtxT, Level>;

    // A branded source has no copy, so the context builds it in place from
    // the key.  This constructor is private, so only a producer claim and
    // the test witness build a branded context.
    constexpr explicit Ctx(detail::ctx_mint::fg_key key) noexcept
        requires IsBrandedForeground<Cap>
        : cap_{key} {}

    // A kernel source has no copy either, so the context builds it in place
    // from a scope and a thread.  Only the mint of a kernel context calls this
    // constructor.
    template <::foundation::core::FpMode Mode>
        requires IsKernelSource<Cap> && ::foundation::os::EncodableFpMode<Mode>
    constexpr Ctx(::foundation::os::FpScope<Mode> const& scope, ::foundation::core::ThreadIdentity thread) noexcept
        : cap_{scope, thread} {}

    template <class Brand>
    friend class host::ProducerClaim;
    friend struct testing::ForegroundWitness;

    template <class Brand, ::foundation::core::FpMode Mode>
        requires ::foundation::os::EncodableFpMode<Mode>
    friend auto mint_kernel_context(::foundation::os::FpScope<Mode> const& scope) noexcept
        -> Ctx<ctx_cap::KernelSource<Brand, Mode>, ::foundation::effects::Row<>>;

    // The tag door reads the source of a context whose row does not claim
    // each atom of the source.  It copies only the atom that the row claims.
    template <Effect E, IsCtx CtxT>
        requires CtxOwnsCapability<CtxT, E> && HasBareTag<E>
    friend constexpr bare_tag_t<E> extract_bare_from_ctx(CtxT const& ctx) noexcept;

public:
    // The only way to reach the capability, and it borrows rather than
    // copies.  The source authorizes every atom it permits, and a holder
    // of it mints any of them and builds a context of any row it permits.
    // So a context lends its source only when its row already claims all
    // of them.  A narrower context keeps its source, and nothing reached
    // from it claims an atom that its row does not.
    [[nodiscard]] constexpr Cap const& cap() const noexcept
        requires Subrow<cap_permitted_row_t<Cap>, Row>
    {
        return cap_;
    }

    using cap_type = Cap;
    using row_type = Row;

    // Each builder returns a fresh context with one axis replaced.
    // Every link of a chain is a distinct type and every link is one
    // byte.
    // Promoting the capability axis takes the capability itself, not
    // merely its name.  This used to be `with_cap<NewCap>()`, naming
    // the type and handing back a context that owned one, which is how
    // `Ctx<>{}.with_cap<Init>()` climbed from a foreground context
    // to an init context in a single call with no evidence at all.
    template <class NewCap>
        requires IsCapType<NewCap> && Subrow<Row, cap_permitted_row_t<NewCap>>
    [[nodiscard]] constexpr auto with_cap(NewCap cap) const noexcept -> Ctx<NewCap, Row> {
        return Ctx<NewCap, Row>{cap};
    }

    // A context narrows its row with no evidence, because the narrower row
    // claims less.  It never widens.  A wider row claims an atom that this
    // context does not, and the evidence for that atom is the source
    // itself, held by value: Ctx<Cap, Wider>{source}.  cap() lends the
    // source only from a context that already claims every atom of it, so
    // that evidence never comes out of a narrower context.
    //
    // A narrowed row tells what the body does, and not who the caller is.
    // The narrowed context keeps the source, so a gate that promises a pure
    // caller reads the source (CtxHasPureSource) and refuses it.  A narrowed
    // held context keeps its level, so a body that holds a blocking gate can
    // narrow its row and take a spin gate of a deeper level.
    template <class NewRow>
        requires IsEffectRow<NewRow> && Subrow<NewRow, Row>
    [[nodiscard]] constexpr auto in_row() const noexcept -> Ctx<Cap, NewRow> {
        if constexpr (IsHeldSource<Cap>) {
            return Ctx<Cap, NewRow>{ctx_cap::HeldBuild{}, cap_};
        } else {
            return Ctx<Cap, NewRow>{cap_};
        }
    }

    // The erase of the brand reads the source of a context of a named thread
    // of each row (erase_thread below).
    template <class NewRow, class Source, class Brand, class FromRow>
        requires IsEffectRow<NewRow> && Subrow<NewRow, FromRow>
    friend constexpr auto erase_thread(Ctx<ctx_cap::OnThread<Source, Brand>, FromRow> const& named) noexcept
        -> Ctx<Source, NewRow>;

    [[nodiscard]] static consteval std::string_view kind_name() noexcept { return "Ctx"; }
};

// The erase of the brand: the context of calling_thread over the bare source
// of a context of a named thread, with the row NewRow, a subrow of its row.
// The sources that convert are OnThread<Bg, B>, OnThread<Init, B> and
// OnThread<Test, B>, each to its bare source (detail::ctx_mint::EraseDoor of
// foundation/effects/Effect.h).  The erase runs on the thread of the named
// context, and the bare source goes to no other thread, so the new context
// still names the thread that calls.  No held source, no branded or kernel
// source and no bare source converts, so no gate level and no claim drops in
// silence.  No route goes from calling_thread back to a named brand.
template <class NewRow, class Source, class Brand, class FromRow>
    requires IsEffectRow<NewRow> && Subrow<NewRow, FromRow>
[[nodiscard]] constexpr auto erase_thread(Ctx<ctx_cap::OnThread<Source, Brand>, FromRow> const& named) noexcept
    -> Ctx<Source, NewRow> {
    return Ctx<Source, NewRow>{detail::ctx_mint::EraseDoor::bare_source_of(named.cap_)};
}

// The erase with the row of the named context.
template <class Source, class Brand, class FromRow>
[[nodiscard]] constexpr auto erase_thread(Ctx<ctx_cap::OnThread<Source, Brand>, FromRow> const& named) noexcept
    -> Ctx<Source, FromRow> {
    return erase_thread<FromRow>(named);
}

// The one door of the foreground context.  The key is the evidence: its
// constructor is private to the foreground owner and to the test witness.
[[nodiscard]] constexpr auto mint_foreground_context(detail::ctx_mint::fg_key key) noexcept -> Ctx<ctx_cap::Fg, Row<>> {
    return Ctx<ctx_cap::Fg, Row<>>{ctx_cap::Fg{key}};
}

// The held source copies the value atoms of the source of ctx, so the held
// context lends each atom that ctx lends.  The copy of an atom is an empty
// body, so the mint costs no instruction in each build.
template <auto Level, class CtxT>
    requires CtxMayHoldLevel<CtxT, Level>
[[nodiscard]] constexpr auto mint_held_context(CtxT const& ctx) noexcept -> held_context_t<CtxT, Level> {
    return held_context_t<CtxT, Level>{ctx_cap::HeldBuild{}, ctx.cap_};
}

// The thread source copies the value atoms of the source of the parent, so the
// child context lends each atom that the parent lends.  The copy of an atom is
// an empty body, so the mint costs no instruction in each build.
template <class ChildBrand, CtxGivesThreadContexts CtxT>
[[nodiscard]] constexpr auto detail::mint_thread_context_(CtxT const& parent) noexcept
    -> child_context_t<CtxT, ChildBrand> {
    return child_context_t<CtxT, ChildBrand>{ctx_cap::HeldBuild{}, parent.cap_};
}

namespace detail::producer_claim {

// The record of one brand (host::ProducerClaim below): the thread that holds
// the live claims of the brand, and how many it holds.  The claim registry
// of the brands gives the record of a brand its slot one time, and the
// record keeps the brand for the life of the process.  The type holds no key
// and builds no context.  The two words are cells of the Atomic family
// (foundation/core/Atomic.h), so a model check of the family reaches the
// registry.
//
// Holder.  The holder is no thread exactly when claims is zero.  A thread
// enters the record when it is the holder, or when its compare-and-swap of
// the holder from no thread to itself wins, and then it adds one to claims.
// A thread whose swap loses gets the refusal of its claim at once, and it
// never waits.  The last leave of the holder stores no thread with release,
// so the swap of the next holder acquires each write of the last one.  The
// record takes no lock.  claims is an atomic, and its changes are a fetch_add
// and a fetch_sub, because the end of a static claim at the exit of the
// process can run on a thread that is not the holder.
struct BrandRecord {
    ::foundation::core::Atomic<::foundation::core::ThreadIdentity> holder{
        ::foundation::core::ThreadIdentity::no_thread};
    ::foundation::core::Atomic<std::uint64_t> claims{std::uint64_t{0}};
};

// The number of brands that one process can claim.  The claim of one more
// brand ends the process.
inline constexpr std::size_t brand_capacity = 64;

// The slot of a brand in the registry.
using BrandSlot = ::foundation::core::Index<brand_capacity>;

// The keys of every brand, in the claim registry of
// foundation/os/ClaimRegistry.h, and the record of each slot.  A claim of a
// brand that meets the claim of another thread waits for its publish with a
// bounded spin and a futex wait.
struct BrandRegistry {
    ::foundation::os::ClaimRegistry<brand_capacity> keys{};
    ::foundation::core::FixedArray<BrandRecord, brand_capacity> records{};
};

// One registry for the process.  A claim won in one shared library and the
// brand check in another read the same record.  A static of the claim
// template cannot do this: the instantiation for a brand takes the visibility
// of the brand, which is hidden, so each shared library would hold a copy.
CRUCIBLE_PROCESS_WIDE inline constinit BrandRegistry brand_registry{};

// The doors of the record of a brand take the key or the slot of the brand
// and no template, and their bodies are in src/foundation/ProducerClaim.cpp.
// So each library holds one copy of them, and a unit that includes this
// header compiles none of them.  They reach the one registry of the process
// above, and they give a slot or a value, never an address of a record.

// Enters the record of the brand of key for the calling thread (the holder
// of BrandRecord), and gives its slot, or none when another thread holds a
// live claim of the brand.  The first claim of a brand claims and publishes
// its slot of the claim registry.  A second thread that wins a claim of the
// brand while the first holds one is refused at once, because the record
// then cannot tell the two threads apart.  A collision of two names, or more
// brands than brand_capacity, ends the process.  Only a won claim and its
// destructor write a record, so the record is never on the path that runs
// for each op.  Complexity: linear in brand_capacity.
[[nodiscard]] ::foundation::core::Option<BrandSlot>
enter_brand_record(::foundation::os::RegistryIds key, ::foundation::core::ThreadIdentity thread_identity) noexcept;

// The leave of one claim of the record of slot.  The last leave frees the
// holder with release.
void leave_brand_record(BrandSlot slot) noexcept;

// The thread that holds the live claims of the brand of key, or no thread
// when no claim of the brand is live or none was ever won.  It reads with no
// claim and no wait: a slot takes its brand once and keeps it (find of
// foundation/os/ClaimRegistry.h).  Complexity: linear in brand_capacity.
[[nodiscard]] ::foundation::core::ThreadIdentity holder_of_brand(::foundation::os::RegistryIds key) noexcept;

}  // namespace detail::producer_claim

namespace host {

// The one production builder of the foreground key.  Its member is
// private, and the producer claims below are its only friends.
struct ForegroundOwner final {
private:
    [[nodiscard]] static constexpr auto key() noexcept -> detail::ctx_mint::fg_key {
        return detail::ctx_mint::fg_key{};
    }

    template <class Brand>
    friend class ProducerClaim;
};

// The one production route to a foreground context.  The first thread
// that asks for a context holds the claim until it gives the claim up
// (release_claim) or this object ends.  A request from any other thread
// while the claim is held ends the process.
//
// Only the brand builds its claim, and the context names the brand.  The
// single-producer state S holds a ProducerClaim<S>, so a context branded
// S is evidence that its holder runs on the thread that owns an S.  A
// thread that holds the claim of another state passes no gate of S.
//
// The claim belongs to the thread that holds it, so a claim, and each state
// that holds one, moves to no other thread and takes no write of another
// thread (thread_bound of foundation/Transfer.h).  A read through a reference
// to const, such as is_claimable_by_caller, is safe on each thread.
template <class Brand>
class[[= ::foundation::transfer::thread_bound{}]] ProducerClaim {
public:
    ProducerClaim(const ProducerClaim&) = delete("a claim names one owner of single-producer state");
    ProducerClaim& operator=(const ProducerClaim&) = delete("a claim names one owner of single-producer state");
    ProducerClaim(ProducerClaim&&) = delete("a claim names one owner of single-producer state");
    ProducerClaim& operator=(ProducerClaim&&) = delete("a claim names one owner of single-producer state");

    // User-provided, so the claim is neither trivially copyable nor an
    // implicit-lifetime type.  GCC counts a class whose copies are all
    // deleted as trivially copyable, and std::start_lifetime_as would
    // then build a claim over bytes that a thread already holds.  A claim
    // that a thread won also removes itself from the record of its brand.
    ~ProducerClaim() noexcept {
        for (BrandSlot const slot : entered_slot_) {
            detail::producer_claim::leave_brand_record(slot);
        }
    }

    // The part that inlines is a relaxed load, a comparison and a branch: the
    // question of the claim cell if the calling thread holds the claim.  The
    // claim and the failure report sit out of line and cold.  The body reads
    // the thread identity and an atomic, so it is not constexpr.
    [[nodiscard]] CRUCIBLE_INLINE auto mint_producer_context() noexcept -> Ctx<ctx_cap::BrandedFg<Brand>, Row<>> {
        if (!holder_.is_held_by_caller()) [[unlikely]]
            claim_or_reject_();
        return Ctx<ctx_cap::BrandedFg<Brand>, Row<>>{ForegroundOwner::key()};
    }

    // Claims this state for the calling thread, or gives false.  True when the
    // calling thread holds the claim after the call, also when it held it
    // before.  False when another thread holds this claim, or holds a live
    // claim of another state of the brand, and nothing changes then.  No
    // branch ends the process, so a caller whose thread comes from outside
    // the program, such as a C entry of a foreign runtime, gives its refusal
    // on false.  After a true, mint_producer_context on the same thread takes
    // its fast path and never ends the process.  The part that inlines is the
    // one of mint_producer_context.
    [[nodiscard]] CRUCIBLE_INLINE bool try_claim() noexcept {
        if (holder_.is_held_by_caller()) [[likely]]
            return true;
        return claim_() == ClaimOutcome::claimed;
    }

    // The two doors above, for an owner that keeps a fact of the thread that
    // holds the claim, such as its id.  When the call takes the claim, it calls
    // on_claim one time after that, on the thread of the claim.  A call of a
    // thread that holds the claim calls nothing.  on_claim runs in the cold
    // path, so the part that inlines stays the one of the doors above.
    template <class OnClaim>
        requires ::foundation::linear::LentNothrowCallTo<void, OnClaim const&>
    [[nodiscard]] CRUCIBLE_INLINE auto mint_producer_context(OnClaim on_claim) noexcept
        -> Ctx<ctx_cap::BrandedFg<Brand>, Row<>> {
        if (!holder_.is_held_by_caller()) [[unlikely]]
            claim_or_reject_and_call_(on_claim);
        return Ctx<ctx_cap::BrandedFg<Brand>, Row<>>{ForegroundOwner::key()};
    }
    template <class OnClaim>
        requires ::foundation::linear::LentNothrowCallTo<void, OnClaim const&>
    [[nodiscard]] CRUCIBLE_INLINE bool try_claim(OnClaim on_claim) noexcept {
        if (holder_.is_held_by_caller()) [[likely]]
            return true;
        return try_claim_and_call_(on_claim);
    }

    // The claim calls the body and ends it, so a body that holds a linear value would
    // lose it.
    template <class OnClaim>
        requires(!::foundation::linear::HoldsNoLinearValue<OnClaim>)
    void mint_producer_context(OnClaim on_claim) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class OnClaim>
        requires(!::foundation::linear::HoldsNoLinearValue<OnClaim>)
    void try_claim(OnClaim on_claim) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // Gives up the claim of the calling thread.  The next request for a
    // context claims again, from any thread.  With no claim, nothing changes.
    // A claim of another thread ends the process in each build.
    //
    // The release leaves the record of the brand first, and then frees the
    // holder with a release store.  A claim reads the free holder with an
    // acquire swap, so each write of the last holder happens before each
    // access of the next holder, and the next holder finds the record free.
    // The release writes the shared record of the brand, so it is cold.
    [[gnu::cold, gnu::noinline]] void release_claim() noexcept {
        if (!holder_.is_held_by_caller()) {
            // Not a contract clause, for the reason of claim_or_reject_.
            CRUCIBLE_FATAL_INVARIANT(holder_.load_acquire() == ::foundation::core::ThreadIdentity::no_thread);
            return;
        }
        ::foundation::core::Option<BrandSlot> const entered = entered_slot_;
        entered_slot_ = ::foundation::core::none;
        for (BrandSlot const slot : entered) {
            detail::producer_claim::leave_brand_record(slot);
        }
        holder_.release_by_caller();
    }

    // The release above, for an owner that keeps a fact of the thread that holds the
    // claim.  When the calling thread holds the claim, the call calls on_release one time
    // before it gives the claim up.  So no other thread holds the claim during on_release,
    // and each write of on_release happens before each access of the next holder.  With no
    // claim, it calls nothing.
    template <class OnRelease>
        requires ::foundation::linear::LentNothrowCallTo<void, OnRelease const&>
    [[gnu::cold, gnu::noinline]] void release_claim(OnRelease on_release) noexcept {
        if (holder_.is_held_by_caller()) ::foundation::linear::call_lent(on_release);
        release_claim();
    }
    template <class OnRelease>
        requires(!::foundation::linear::HoldsNoLinearValue<OnRelease>)
    void release_claim(OnRelease on_release) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // True when no thread holds the claim yet, or the calling thread
    // holds it.  Two threads that both ask before either claims both read
    // true, and the loser of the claim then ends the process.
    [[nodiscard]] bool is_claimable_by_caller() const noexcept {
        return holder_.is_held_by_caller() || holder_.load_acquire() == ::foundation::core::ThreadIdentity::no_thread;
    }

    // True when no claim of this brand is live, or the calling thread
    // holds the live claims.  A cold gate of the brand asks this through
    // require_brand_thread below.
    [[nodiscard]] static bool can_caller_use_brand() noexcept {
        const ::foundation::core::ThreadIdentity holder = detail::producer_claim::holder_of_brand(brand_key_);
        return holder == ::foundation::core::ThreadIdentity::no_thread
            || holder == ::foundation::core::calling_thread_identity();
    }

private:
    constexpr ProducerClaim() noexcept = default;

    friend Brand;

    // The proof that the caller is the one writer of the counters of the
    // single-producer state of the brand in the role Role (the proof of the
    // one writer of foundation/SoleWriterProof.h).  The context is the
    // evidence: only mint_producer_context makes it, after the check of the
    // calling thread.  The door is private, so only the brand calls it, with
    // the context that it minted in the same call.  So the proof needs no
    // second check of the thread, and it costs no instruction.
    //
    // One thread holds all the live claims of a brand (enter_brand_), so a
    // proof holds for each state of the brand.  A thread that gives the claim
    // up frees the holder with a release store, and the next holder acquires
    // it, so each write of the last writer happens before each write of the
    // next one.
    template <class Role>
    [[nodiscard]] CRUCIBLE_INLINE ::foundation::SoleWriterProof<ProducerClaim, Role>
    prove_sole_writer(Ctx<ctx_cap::BrandedFg<Brand>, Row<>> const& /*context*/) const noexcept {
        return ::foundation::SoleWriterProof<ProducerClaim, Role>{};
    }

    using BrandSlot = detail::producer_claim::BrandSlot;

    // The key of the brand in the process-wide registry: the stable type id
    // of the brand, and the stable type id of this claim class, whose stable
    // name is the name of the brand after a fixed prefix.  So an accidental
    // collision of the first word ends the process at the first claim.  A
    // brand needs a stable identity, because the key must be the same in
    // every shared library: stable_type_id refuses a brand with internal
    // linkage or with no declared name, and it names the reason.  The first
    // use of the key evaluates the initializer one time, so a refused brand
    // gives one error.
    static constexpr ::foundation::os::RegistryIds brand_key_{
        .type_id = ::foundation::reflect::stable_type_id(^^Brand),
        .name_hash = ::foundation::reflect::stable_type_id(^^ProducerClaim),
    };

    // The outcome of a claim of the calling thread: the thread holds the
    // claim, another thread holds it, or another thread holds a live claim of
    // another state of the brand.
    enum class ClaimOutcome : std::uint8_t {
        claimed,
        held_by_other_thread,
        brand_held_by_other_thread,
    };

    // The claim of the calling thread, with no end of the process.  A failed
    // claim changes nothing.
    [[gnu::cold, gnu::noinline]] ClaimOutcome claim_() noexcept {
        if (holder_.is_held_by_caller()) return ClaimOutcome::claimed;
        // The swap acquires the release store of release_claim, so the
        // writes of the thread that gave up the claim happen before each
        // access of this thread.  A failed swap means that another thread
        // holds the claim.
        if (!holder_.try_claim_by_caller()) return ClaimOutcome::held_by_other_thread;
        ::foundation::core::Option<BrandSlot> const entered =
            detail::producer_claim::enter_brand_record(brand_key_, ::foundation::core::calling_thread_identity());
        if (entered.is_none()) {
            // Another thread holds a live claim of this brand.  The claim is
            // undone first, so that its destructor removes no entry that it
            // did not make.
            holder_.release_by_caller();
            return ClaimOutcome::brand_held_by_other_thread;
        }
        entered_slot_ = entered;
        return ClaimOutcome::claimed;
    }

    [[gnu::cold, gnu::noinline]] void claim_or_reject_() noexcept {
        const ClaimOutcome outcome = claim_();
        // Not contract clauses.  The predicates are about a thread identity
        // this function just read, and a contract evaluates to nothing in a
        // target built with the semantic set to `ignore`.
        CRUCIBLE_FATAL_INVARIANT(outcome != ClaimOutcome::brand_held_by_other_thread);
        CRUCIBLE_FATAL_INVARIANT(outcome != ClaimOutcome::held_by_other_thread);
    }

    template <class OnClaim>
    [[gnu::cold, gnu::noinline]] void claim_or_reject_and_call_(OnClaim on_claim) noexcept {
        claim_or_reject_();
        ::foundation::linear::call_lent(on_claim);
    }

    template <class OnClaim>
    [[nodiscard, gnu::cold, gnu::noinline]] bool try_claim_and_call_(OnClaim on_claim) noexcept {
        if (claim_() != ClaimOutcome::claimed) return false;
        ::foundation::linear::call_lent(on_claim);
        return true;
    }

    // The thread that holds the claim, or no thread: the claim cell of the
    // Atomic family (the claim of a thread of foundation/core/Atomic.h).  Its
    // one relaxed read asks if the calling thread holds the claim, and no
    // door takes an identity.  An atomic word is lock-free on every target of
    // the tree, so the check on the dispatch path takes no hidden mutex.
    ::foundation::core::Atomic<::foundation::core::ThreadIdentity, ::foundation::core::ThreadClaim> holder_{};

    // The slot of the record that the win of this claim entered, or none
    // before a win.  The destructor leaves that record without a second scan
    // of the registry.  Only the winning thread writes the slot, one time,
    // after its entry.  test/foundation/test_producer_claim_across_libraries.cpp
    // and test/test_process_wide_across_libraries.cpp win a claim in one
    // shared library and read or destroy it in another.
    ::foundation::core::Option<BrandSlot> entered_slot_{};
};

// The run-time half of a cold gate of a brand.  The context is evidence
// that a claim of its brand was won, but a reference to the context can
// reach another thread.  This check ends the process when a claim of the
// brand is live and the calling thread does not hold it.  It reads the
// thread identity, so a gate that runs for each op does not call it.
template <class Brand>
void require_brand_thread(Ctx<ctx_cap::BrandedFg<Brand>, Row<>> const&) noexcept {
    CRUCIBLE_FATAL_INVARIANT(ProducerClaim<Brand>::can_caller_use_brand());
}

}  // namespace host

// The context of a compute kernel: the brand of its thread, the FP mode of
// the register of that thread, and the empty row.  Each door gate refuses
// it, so a kernel allocates nothing, does no IO, does not block, and reads
// no clock, no merge and no peer.  Two modes are two types.
template <class Brand, ::foundation::core::FpMode Mode>
using KernelCtx = Ctx<ctx_cap::KernelSource<Brand, Mode>, Row<>>;

// The one door of a kernel context.  The context keeps the address of the
// scope and the thread of the caller, so the mode in its type is the mode of
// the register of that thread while the scope lives.  Only the body of
// with_fp_scope holds a scope, and the address keeps the context in that body.
template <class Brand, ::foundation::core::FpMode Mode>
    requires ::foundation::os::EncodableFpMode<Mode>
[[nodiscard]] auto mint_kernel_context(::foundation::os::FpScope<Mode> const& scope CRUCIBLE_LIFETIMEBOUND) noexcept
    -> Ctx<ctx_cap::KernelSource<Brand, Mode>, Row<>> {
    return Ctx<ctx_cap::KernelSource<Brand, Mode>, Row<>>{scope, ::foundation::core::calling_thread_identity()};
}

// The context holds the address of the scope, so the mint takes the scope only
// as an lvalue of the body of with_fp_scope.
template <class Brand, ::foundation::core::FpMode Mode>
    requires ::foundation::os::EncodableFpMode<Mode>
auto mint_kernel_context(::foundation::os::FpScope<Mode> const&&) noexcept
    -> Ctx<ctx_cap::KernelSource<Brand, Mode>, Row<>> = delete("a kernel context holds the address of its scope, "
                                                               "so it takes the scope that the body of "
                                                               "with_fp_scope names");

namespace host {

// The run-time half of a kernel context.  The context lives in the body of
// the frame door of its scope (FpScopeBody of foundation/os/FpControl.h), so
// the scope lives while the context lives.  But an inner body can take a
// reference to the context of an outer scope while an inner scope of another
// mode is open.  So the check reads, in each build, that the scope of the
// context is the innermost FP scope of the calling thread.  The epoch is
// unique in the process, so the check also proves that the calling thread is
// the thread of the scope, and the test builds read the thread as an oracle.
// The check reads no register.  A write from outside the base is a fact of a
// foreign boundary, which reads the register one time
// (FpScope::require_register_mode).
template <class Brand, ::foundation::core::FpMode Mode>
void require_kernel_scope(KernelCtx<Brand, Mode> const& ctx) noexcept {
    if constexpr (::foundation::has_test_oracles) {
        CRUCIBLE_FATAL_INVARIANT(ctx.cap().thread() == ::foundation::core::calling_thread_identity());
    }
    CRUCIBLE_FATAL_INVARIANT(::foundation::os::is_innermost_fp_scope(ctx.cap().fp_scope_epoch()));
}

}  // namespace host

template <class Brand, ::foundation::core::FpMode Mode>
class KernelCall;

namespace detail {

// True when an object of the type is an owner on OwnerCore, or holds one by
// value through a base, a data member, a member of a union or an element of an
// array, at each depth.  The end of such an object frees storage.  A pointer
// and a reference hold no owner by value.  A class that is only declared shows
// no part, and no kernel takes one by value.  The function is no template, so
// no file can specialize its answer.  Complexity: linear in the parts of the
// type at each depth, and a type that two parts hold is read two times.
[[nodiscard]] consteval bool holds_owner_by_value_(std::meta::info type) {
    namespace refl = ::foundation::reflect;
    std::meta::info const bare = std::meta::remove_all_extents(refl::bare_type(type));
    if (!::foundation::core::detail::is_class_or_union_(bare) || !std::meta::is_complete_type(bare)) return false;
    if (std::meta::has_template_arguments(bare) && std::meta::template_of(bare) == ^^::foundation::core::OwnerCore) {
        return true;
    }
    // The bases and the data members, with the private ones.  A reference
    // member is no part held by value.
    for (refl::TypeNode const& part : refl::member_components_of(refl::TypeNode{bare, true})) {
        if (part.is_held_by_value && holds_owner_by_value_(part.type)) return true;
    }
    return false;
}

}  // namespace detail

// An argument of a kernel: no owner on OwnerCore, and no class that holds one
// by value (detail::holds_owner_by_value_), also behind a reference.  The end
// of an owner frees its storage, and a free can take a lock of the allocator.
// A kernel that takes an owner by value frees it at its end, and a kernel that
// takes a reference to one can move the owner out and free it.  So a kernel
// takes its buffers as views, and the caller keeps each owner.
template <class Argument>
concept KernelArgument = !detail::holds_owner_by_value_(^^Argument);

// A kernel of the context KernelCtx<Brand, Mode>: a callable that takes the
// token of one call first and its buffers after it, and returns nothing.  It
// holds no linear value by value (HoldsNoLinearValue of foundation/Linear.h):
// run_kernel calls it and ends it, and a call is no consume.  It stores no
// borrow outside the call (StoresNoBorrowOutside of
// foundation/core/CaptureStore.h), so no borrow of the token leaves the call.
// Each argument is a KernelArgument, so the kernel frees no owner.  No argument can
// keep a borrow of a local of the kernel or of its token (LentArgument of
// foundation/core/CaptureStore.h).  Neither the kernel nor an argument reaches a
// door that parks its caller, such as a join of a worker of a pool
// (parks_its_caller of foundation/Transfer.h): a kernel waits for nobody, and its
// thread runs no job of another caller.
template <class Kernel, class Brand, ::foundation::core::FpMode Mode, class... Args>
concept IsKernelOf =
    ::foundation::linear::LentNothrowCallTo<void, Kernel&, KernelCall<Brand, Mode> const&, Args&&...>
    && std::is_void_v<::foundation::linear::lent_result_t<Kernel&, KernelCall<Brand, Mode> const&, Args&&...>>
    && ::foundation::linear::HoldsNoLinearValue<Kernel> && ::foundation::core::StoresNoBorrowOutside<Kernel>
    && (KernelArgument<Args> && ...) && (::foundation::core::LentArgument<Args> && ...)
    && ::foundation::transfer::ReachesNoParkingDoor<Kernel, Args...>;

// The one door of a token, declared here so that the token can name it as a
// friend.  The definition is below the token.
template <class Brand, ::foundation::core::FpMode Mode, class Kernel, class... Args>
    requires IsKernelOf<Kernel, Brand, Mode, Args...>
void run_kernel(KernelCtx<Brand, Mode> const& ctx, Kernel&& kernel, Args&&... args) noexcept;

// The token of one call of a kernel.  run_kernel makes one after the check of
// the context (host::require_kernel_scope), and gives it to the kernel by
// reference.  Only run_kernel builds a token.  So a direct call of a kernel
// has no token and does not compile, and no call skips the check.  The token
// has no copy and no move, so it does not live past its call.  The kernel
// reaches its context through the token.
template <class Brand, ::foundation::core::FpMode Mode>
class[[= ::foundation::lifetime::no_start_over_bytes{}]] KernelCall {
public:
    using brand_type = Brand;
    static constexpr ::foundation::core::FpMode fp_mode = Mode;

    KernelCall(const KernelCall&) = delete("a token names one call of run_kernel, and a copy can live past the call");
    KernelCall(KernelCall&&) = delete("a token names one call of run_kernel, and a move can live past the call");
    KernelCall& operator=(const KernelCall&) = delete("a token names one call of run_kernel");
    KernelCall& operator=(KernelCall&&) = delete("a token names one call of run_kernel");
    constexpr ~KernelCall() noexcept {}

    // The context of the call, which run_kernel checked.
    [[nodiscard]] constexpr KernelCtx<Brand, Mode> const& ctx() const noexcept { return *ctx_; }

private:
    explicit constexpr KernelCall(KernelCtx<Brand, Mode> const& ctx) noexcept : ctx_{&ctx} {}

    template <class FriendBrand, ::foundation::core::FpMode FriendMode, class Kernel, class... Args>
        requires IsKernelOf<Kernel, FriendBrand, FriendMode, Args...>
    friend void run_kernel(KernelCtx<FriendBrand, FriendMode> const& ctx, Kernel&& kernel, Args&&... args) noexcept;

    KernelCtx<Brand, Mode> const* ctx_ = nullptr;
};

// Runs one kernel under its context, after the check of the context
// (host::require_kernel_scope).  The kernel takes the token of the call
// first, and its buffers after it.  It writes its results into its output
// buffers and returns nothing.  The check is one read of a thread-local slot
// and one compare for each kernel, not for each element.  It reads no
// register, and a build with test oracles also compares the thread.
template <class Brand, ::foundation::core::FpMode Mode, class Kernel, class... Args>
    requires IsKernelOf<Kernel, Brand, Mode, Args...>
void run_kernel(KernelCtx<Brand, Mode> const& ctx, Kernel&& kernel, Args&&... args) noexcept {
    host::require_kernel_scope(ctx);
    KernelCall<Brand, Mode> const call{ctx};
    ::foundation::core::detail::call_with_arguments_(kernel, call, static_cast<Args&&>(args)...);
}

// A kernel that holds a linear value by value binds to this overload, so the
// refusal gives its reason (IsKernelOf).  The overload tests no call, as the
// twin of call_lent does.
template <class Brand, ::foundation::core::FpMode Mode, class Kernel, class... Args>
    requires(!::foundation::linear::HoldsNoLinearValue<Kernel>)
void run_kernel(KernelCtx<Brand, Mode> const& ctx, Kernel&& kernel,
                Args&&... args) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A kernel that can store a borrow outside its call, or an argument that can keep
// one, binds to this overload, so the refusal gives its reason (IsKernelOf).  An
// owner among the arguments gives the reason of the overload below.
template <class Brand, ::foundation::core::FpMode Mode, class Kernel, class... Args>
    requires ::foundation::linear::LentCallTo<void, Kernel&, KernelCall<Brand, Mode> const&, Args&&...>
              && ::foundation::linear::HoldsNoLinearValue<Kernel>
              && (!::foundation::core::StoresNoBorrowOutside<Kernel>
                  || ((KernelArgument<Args> && ...) && !(::foundation::core::LentArgument<Args> && ...)))
void run_kernel(KernelCtx<Brand, Mode> const& ctx, Kernel&& kernel,
                Args&&... args) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// A kernel that reaches a door that parks its caller, by a capture or by an argument,
// binds to this overload, so the refusal gives its reason (ReachesNoParkingDoor).
template <class Brand, ::foundation::core::FpMode Mode, class Kernel, class... Args>
    requires ::foundation::linear::LentCallTo<void, Kernel&, KernelCall<Brand, Mode> const&, Args&&...>
              && ::foundation::linear::HoldsNoLinearValue<Kernel> && ::foundation::core::StoresNoBorrowOutside<Kernel>
              && (KernelArgument<Args> && ...) && (::foundation::core::LentArgument<Args> && ...)
              && (!::foundation::transfer::ReachesNoParkingDoor<Kernel, Args...>)
void run_kernel(KernelCtx<Brand, Mode> const& ctx, Kernel&& kernel, Args&&... args) = delete(
    "a kernel reaches no worker and no host of a pool: a join or a loop there can park the thread, and the thread "
    "then runs jobs of other callers under the context of the kernel.  Split the work before the kernels, and run one "
    "kernel in each grain");

// A kernel that takes an owner, or a class that holds one by value, binds to
// this overload, so the refusal gives its reason (KernelArgument).
template <class Brand, ::foundation::core::FpMode Mode, class Kernel, class... Args>
    requires ::foundation::linear::LentCallTo<void, Kernel&, KernelCall<Brand, Mode> const&, Args&&...>
              && ::foundation::linear::HoldsNoLinearValue<Kernel> && ::foundation::core::StoresNoBorrowOutside<Kernel>
              && (!(KernelArgument<Args> && ...))
void run_kernel(KernelCtx<Brand, Mode> const& ctx, Kernel&& kernel, Args&&... args) = delete(
    "a kernel takes no owner and no class that holds one by value: the end of an owner frees its storage, and a free "
    "can take a lock.  Give the kernel a view of the buffer, and keep the owner a local of the caller");

// The test door of the foreground context.  The rule owners of
// the quarantine plugin refuses a use of it in code that ships, as it does
// for the door in Effect.h.
namespace testing {

struct ForegroundWitness {
    [[nodiscard]] static constexpr auto fg() noexcept -> Ctx<ctx_cap::Fg, Row<>> {
        return mint_foreground_context(detail::ctx_mint::fg_key{});
    }

    template <class Brand>
    [[nodiscard]] static constexpr auto branded_fg() noexcept -> Ctx<ctx_cap::BrandedFg<Brand>, Row<>> {
        return Ctx<ctx_cap::BrandedFg<Brand>, Row<>>{detail::ctx_mint::fg_key{}};
    }
};

// With no brand, the unbranded context; with a brand, the context a
// claim of that brand would mint.
template <class Brand = void>
[[nodiscard]] inline constexpr auto foreground() noexcept {
    if constexpr (std::is_void_v<Brand>) {
        return ForegroundWitness::fg();
    } else {
        return ForegroundWitness::branded_fg<Brand>();
    }
}

// The context ctx with the brand Brand, for a test that drives a door whose
// parameter names the context of a thread of the product, such as the
// context of a stage.  The rule owners refuses a use in code that ships.  The
// brand main_thread needs the proof of the thread, so a test takes it from
// check::on_main_thread of fixy/check/Check.h.  The brand calling_thread
// names no thread, so no door mints it for a test.
template <OtherThanMainThread Brand, CtxGivesThreadContexts CtxT>
    requires SoleThreadBrand<Brand>
[[nodiscard]] constexpr auto on_thread(CtxT const& ctx) noexcept -> child_context_t<CtxT, Brand> {
    return detail::mint_thread_context_<Brand>(ctx);
}

}  // namespace testing

// The row holds E, and the source permits each atom of the row.  Only a
// context permits a value atom, and a context holds each value atom that it
// permits as a field.  So the source has the field of E, and the door copies
// it.  The copy of an atom is an empty body, so the door costs no
// instruction in each build.
template <Effect E, IsCtx CtxT>
    requires CtxOwnsCapability<CtxT, E> && HasBareTag<E>
[[nodiscard]] constexpr bare_tag_t<E> extract_bare_from_ctx(CtxT const& ctx) noexcept {
    if constexpr (E == Effect::Alloc) {
        return ctx.cap_.alloc;
    } else if constexpr (E == Effect::IO) {
        return ctx.cap_.io;
    } else if constexpr (E == Effect::Block) {
        return ctx.cap_.block;
    } else {
        static_assert(E == Effect::Nondet, "a value atom with a bare tag needs its arm in extract_bare_from_ctx");
        return ctx.cap_.nondet;
    }
}

namespace detail::ctx_witnesses {

// Witnesses in the shape of the named contexts the layer above defines
// (fixy/Ctx.h).  They are scaffolding, not a second spelling of those
// contexts.
//
// They live in the header rather than in a test because fixy/Ctx.h,
// Permission.h, the check files of this layer and many tests and
// fixtures name them.  The check file of this header holds the
// assertions, which are invariants of the shipped concepts read against
// these shapes.  test/foundation/test_ctx.cpp builds a promotion chain,
// probes with_cap and drives every operation at run time.
using FgWitness = Ctx<ctx_cap::Fg, Row<>>;
using BgWitness = Ctx<Bg, Row<Effect::Bg, Effect::Alloc>>;
using BgIoWitness = Ctx<Bg, Row<Effect::Bg, Effect::Alloc, Effect::IO>>;
using BgBlockWitness = Ctx<Bg, Row<Effect::Bg, Effect::Alloc, Effect::IO, Effect::Block, Effect::Nondet, Effect::Div>>;
using BgNondetWitness = Ctx<Bg, Row<Effect::Bg, Effect::Nondet>>;
using InitWitness = Ctx<Init, Row<Effect::Init, Effect::Alloc, Effect::IO>>;
using InitBlockWitness =
    Ctx<Init, Row<Effect::Init, Effect::Alloc, Effect::IO, Effect::Block, Effect::Nondet, Effect::Div>>;
using TestWitnessCtx =
    Ctx<Test, Row<Effect::Test, Effect::Alloc, Effect::IO, Effect::Block, Effect::Nondet, Effect::Div>>;

// The eight named contexts.  Each has two axes, the capability source
// and the row.  Each is one witness above.  The check file of this
// header states the row of each, so the layer that promotes them to
// production contexts starts from a declaration.

// The context of the foreground thread that runs dispatch.
using HotFgCtx = FgWitness;

using BgDrainCtx = BgWitness;

// The compile context claims IO on top of the drain row, because
// compiling writes kernel artifacts.
using BgCompileCtx = BgIoWitness;

// The load context claims Block and Nondet on top of the compile row.
// Work that enters the kernel and waits there, such as a BPF program load
// waiting on the verifier, needs Block, and a wait to a deadline reads a
// clock.  The background capability permits these five atoms, so this is
// the widest row a background context can claim.
using BgLoadCtx = BgBlockWitness;

// The observe context claims Nondet on top of the atom of the thread, and
// nothing else.  A watchdog of a background thread reads a clock and
// compares it with a deadline.  It allocates nothing and does no IO.
using BgObserveCtx = BgNondetWitness;

// The context of process startup, before the threads are pinned.
using ColdInitCtx = InitWitness;

// The startup load context claims Block and Nondet on top of the cold
// init row.  Startup work that waits in the kernel, such as a BPF program
// load that waits for the verifier, needs Block, and a calibration reads a
// clock.  The init capability permits these five atoms, so this is the
// widest row an init context can claim.
using InitLoadCtx = InitBlockWitness;

// A fixture may claim any effect this row names, and no others.  It holds
// Nondet, so a test can read a clock.  In
// particular it cannot claim the background or initialization effects,
// so it cannot stand in for either of those contexts.
using TestRunnerCtx = TestWitnessCtx;

}  // namespace detail::ctx_witnesses

}  // namespace foundation::effects

// The probe contexts of the door check of foundation/Transfer.h (the probe of
// a context door).  Together they own each capability atom: the background,
// the initialization and the test atom, each with Alloc, IO, Block, Nondet and
// Div.  The check reads a door template whose one parameter is a context as
// its specialization for the first of them that substitutes.  The seal counts
// the three, so a probe that a later file adds stops the build.
namespace foundation::transfer::door_probe_contexts {

inline constexpr door_probe_context background{.context =
                                                   ^^::foundation::effects::detail::ctx_witnesses::BgBlockWitness};
inline constexpr door_probe_context initialization{
    .context = ^^::foundation::effects::detail::ctx_witnesses::InitBlockWitness};
inline constexpr door_probe_context test{.context = ^^::foundation::effects::detail::ctx_witnesses::TestWitnessCtx};
inline constexpr door_probe_seal sealed{.count = 3};

}  // namespace foundation::transfer::door_probe_contexts
