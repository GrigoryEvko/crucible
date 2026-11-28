// The compile-time checks of foundation/core/Owner.h.

#include <foundation/core/Owner.h>

#include <foundation/core/Array.h>

#include <cstddef>
#include <type_traits>

namespace foundation::core::detail {

namespace owner {

// A state of the home with the marker and the two functions of the core.
struct CheckState {
    using owner_state_mark = OwnerStateMark;

    std::size_t first = 0;
    std::size_t count = 0;

    [[nodiscard]] static constexpr CheckState emptied(CheckState const& /*state*/) noexcept { return CheckState{}; }
    static constexpr void release(CheckState const& /*state*/) noexcept {}
};

// A state of the home with the marker that is not trivially copyable.
struct CheckStateWithCopy {
    using owner_state_mark = OwnerStateMark;

    std::size_t first = 0;

    CheckStateWithCopy() noexcept = default;
    CheckStateWithCopy(CheckStateWithCopy const& other) noexcept : first{other.first} {}
    CheckStateWithCopy& operator=(CheckStateWithCopy const& other) noexcept {
        first = other.first;
        return *this;
    }

    [[nodiscard]] static constexpr CheckStateWithCopy emptied(CheckStateWithCopy const& /*state*/) noexcept {
        return CheckStateWithCopy{};
    }
    static constexpr void release(CheckStateWithCopy const& /*state*/) noexcept {}
};

}  // namespace owner

namespace owner_checks {

// A state with the marker and the two functions of the core, in a
// namespace that is not a home.
struct StateOutsideHome {
    using owner_state_mark = OwnerStateMark;

    std::size_t first = 0;

    [[nodiscard]] static constexpr StateOutsideHome emptied(StateOutsideHome const& /*state*/) noexcept {
        return StateOutsideHome{};
    }
    static constexpr void release(StateOutsideHome const& /*state*/) noexcept {}
};

// A record with the two functions of the core and no marker.
struct RecordWithNoMark {
    std::size_t first = 0;

    [[nodiscard]] static constexpr RecordWithNoMark emptied(RecordWithNoMark const& /*state*/) noexcept {
        return RecordWithNoMark{};
    }
    static constexpr void release(RecordWithNoMark const& /*state*/) noexcept {}
};

// A record with a marker of a different type.
struct RecordWithOtherMark {
    using owner_state_mark = int;

    std::size_t first = 0;

    [[nodiscard]] static constexpr RecordWithOtherMark emptied(RecordWithOtherMark const& /*state*/) noexcept {
        return RecordWithOtherMark{};
    }
    static constexpr void release(RecordWithOtherMark const& /*state*/) noexcept {}
};

// A record with the marker and no release.
struct MarkedRecordWithNoRelease {
    using owner_state_mark = OwnerStateMark;

    std::size_t first = 0;

    [[nodiscard]] static constexpr MarkedRecordWithNoRelease
    emptied(MarkedRecordWithNoRelease const& /*state*/) noexcept {
        return MarkedRecordWithNoRelease{};
    }
};

// An owner on the core, with the moves of the core.  It is the Owner of its
// core, so it takes the key of its run.
struct CheckOwner final : public OwnerCore<owner::CheckState, CheckOwner> {
    CheckOwner() noexcept = default;
    CheckOwner(CheckOwner&&) noexcept = default;
    CheckOwner& operator=(CheckOwner&&) noexcept = default;

    [[nodiscard]] static constexpr OwnerRunKey key_of_run() noexcept { return run_key_(); }
};

// A second owner of the state of CheckOwner, as UnwrittenBytes is a second
// owner of the state of AlignedBytes.  Each owner of one state has a core of
// its own, and each takes the key of its run.
struct SecondCheckOwner final : public OwnerCore<owner::CheckState, SecondCheckOwner> {
    SecondCheckOwner() noexcept = default;
    SecondCheckOwner(SecondCheckOwner&&) noexcept = default;
    SecondCheckOwner& operator=(SecondCheckOwner&&) noexcept = default;

    [[nodiscard]] static constexpr OwnerRunKey key_of_run() noexcept { return run_key_(); }
};

// An owner on the core with a state outside each home.
struct OwnerOutsideHome final : public OwnerCore<StateOutsideHome, OwnerOutsideHome> {
    OwnerOutsideHome() noexcept = default;
    OwnerOutsideHome(OwnerOutsideHome&&) noexcept = default;
    OwnerOutsideHome& operator=(OwnerOutsideHome&&) noexcept = default;
};

// The core takes a state with the marker and the two functions from each
// namespace.  It refuses a record with no marker or a marker of another
// type, a state with no release, and a state that is not trivially
// copyable.
static_assert(OwnerState<owner::CheckState>);
static_assert(OwnerState<StateOutsideHome>);
static_assert(!OwnerState<RecordWithNoMark> && GivesOwnerOperations<RecordWithNoMark>);
static_assert(!OwnerState<RecordWithOtherMark> && GivesOwnerOperations<RecordWithOtherMark>);
static_assert(!OwnerState<MarkedRecordWithNoRelease> && MarksOwnerState<MarkedRecordWithNoRelease>);
static_assert(!OwnerState<owner::CheckStateWithCopy> && MarksOwnerState<owner::CheckStateWithCopy>);
static_assert(!OwnerState<int>);
static_assert(std::is_empty_v<OwnerStateMark>);

// The core is a public name of foundation::core, so an owner of each layer
// names it with no use of a detail namespace.
static_assert(std::meta::parent_of(^^OwnerCore) == ^^::foundation::core);

// The Owner of a core is a class of the base, and each owner of one state
// takes the key of its own run: the positive controls of the fixtures
// neg_core_owner_core_*.  A class outside the base is no Owner (the checks at
// the end of this file).
static_assert(OwnerOfTheBase<CheckOwner> && OwnerOfTheBase<SecondCheckOwner>);
static_assert(!OwnerOfTheBase<int> && !OwnerOfTheBase<owner::CheckState&>);
static_assert((static_cast<void>(CheckOwner::key_of_run()), true));
static_assert((static_cast<void>(SecondCheckOwner::key_of_run()), true));

// A class that is not the Owner of a core builds no core, moves no core and
// ends no core: each is private, and the Owner is the one friend.
static_assert(!std::is_default_constructible_v<OwnerCore<owner::CheckState, CheckOwner>>);
static_assert(!std::is_move_constructible_v<OwnerCore<owner::CheckState, CheckOwner>>);
static_assert(!std::is_destructible_v<OwnerCore<owner::CheckState, CheckOwner>>);
static_assert(std::is_default_constructible_v<CheckOwner> && std::is_destructible_v<SecondCheckOwner>);

// The core adds no byte to the state, and an owner on it moves and does not
// copy.
static_assert(sizeof(OwnerCore<owner::CheckState, CheckOwner>) == sizeof(owner::CheckState));
static_assert(sizeof(CheckOwner) == sizeof(owner::CheckState));
static_assert(std::is_nothrow_move_constructible_v<CheckOwner>);
static_assert(std::is_nothrow_move_assignable_v<CheckOwner>);
static_assert(!std::is_copy_constructible_v<CheckOwner>);
static_assert(!std::is_copy_assignable_v<CheckOwner>);
static_assert(!std::is_trivially_copyable_v<CheckOwner>);

// The verdict reads the state of an owner from its base, and the home of the
// state from the state.
static_assert(owner_state_of_(^^CheckOwner, ^^OwnerCore) == ^^owner::CheckState);
static_assert(owner_entity_of_(^^owner::CheckState) == ^^owner::CheckState);
static_assert(!has_own_move_(^^CheckOwner));

// A state with no statement can run code of an element, and a state that states
// it as false runs none.
struct StateWithNoCode {
    using owner_state_mark = OwnerStateMark;
    static constexpr bool runs_element_code = false;

    [[nodiscard]] static constexpr StateWithNoCode emptied(StateWithNoCode const& /*state*/) noexcept { return {}; }
    static constexpr void release(StateWithNoCode const& /*state*/) noexcept {}
};
struct StateWithCode {
    using owner_state_mark = OwnerStateMark;
    static constexpr bool runs_element_code = true;

    [[nodiscard]] static constexpr StateWithCode emptied(StateWithCode const& /*state*/) noexcept { return {}; }
    static constexpr void release(StateWithCode const& /*state*/) noexcept {}
};
template <class T>
struct StateOfElements {
    using owner_state_mark = OwnerStateMark;
    using released_element = T;

    [[nodiscard]] static constexpr StateOfElements emptied(StateOfElements const& /*state*/) noexcept { return {}; }
    static constexpr void release(StateOfElements const& /*state*/) noexcept {}
};
static_assert(RunsElementCode<owner::CheckState> && RunsElementCode<StateWithCode>);
static_assert(!RunsElementCode<StateWithNoCode> && !RunsElementCode<StateOfElements<int>>);

// A bare owner is its core and nothing more.  An owner with a member, with a
// move or an end of its own, and a class on the core of another owner are none.
struct OwnerWithMember final : public OwnerCore<owner::CheckState, OwnerWithMember> {
    OwnerWithMember() noexcept = default;
    OwnerWithMember(OwnerWithMember&&) noexcept = default;
    OwnerWithMember& operator=(OwnerWithMember&&) noexcept = default;

    std::size_t held = 0;
};
struct OwnerWithMove final : public OwnerCore<owner::CheckState, OwnerWithMove> {
    OwnerWithMove() noexcept = default;
    OwnerWithMove(OwnerWithMove&& other) noexcept : OwnerCore{static_cast<OwnerCore&&>(other)} {}
    OwnerWithMove& operator=(OwnerWithMove&&) noexcept = default;
};
struct OwnerWithEnd final : public OwnerCore<owner::CheckState, OwnerWithEnd> {
    OwnerWithEnd() noexcept = default;
    OwnerWithEnd(OwnerWithEnd&&) noexcept = default;
    OwnerWithEnd& operator=(OwnerWithEnd&&) noexcept = default;
    ~OwnerWithEnd() { static_cast<void>(sizeof(*this)); }
};
struct ClassOnAnotherCore : public OwnerCore<owner::CheckState, CheckOwner> {};
static_assert(BareOwner<CheckOwner> && BareOwner<SecondCheckOwner> && BareOwner<OwnerOutsideHome>);
static_assert(!BareOwner<OwnerWithMember> && !BareOwner<OwnerWithMove> && !BareOwner<OwnerWithEnd>);
static_assert(!BareOwner<ClassOnAnotherCore> && !BareOwner<owner::CheckState> && !BareOwner<int>);

// The move of a bare owner runs no code of a caller, and its end runs none when its
// state states that.  A class with a move or an end of its own can run code in each
// of the two.
struct QuietCheckOwner final : public OwnerCore<StateWithNoCode, QuietCheckOwner> {
    QuietCheckOwner() noexcept = default;
};
struct ClassWithMove {
    ClassWithMove() noexcept = default;
    ClassWithMove(ClassWithMove&&) noexcept {}
};
struct ClassWithEnd {
    ClassWithEnd() noexcept = default;
    ClassWithEnd(ClassWithEnd&&) noexcept = default;
    ~ClassWithEnd() {}
};
template <class T>
struct OwnerOfElements final : public OwnerCore<StateOfElements<T>, OwnerOfElements<T>> {
    OwnerOfElements() noexcept = default;
};
// A tree whose node owns nodes: the walk of its parts ends at the node.
struct TreeNode {
    OwnerOfElements<TreeNode> nodes{};
    int label = 0;
};
struct TreeNodeWithEnd {
    OwnerOfElements<TreeNodeWithEnd> nodes{};
    ClassWithEnd ended{};
};
static_assert(!EndRunsCode<OwnerOfElements<int>> && EndRunsCode<OwnerOfElements<ClassWithEnd>>);
static_assert(!MoveRunsCode<OwnerOfElements<ClassWithEnd>>);
static_assert(!EndRunsCode<TreeNode> && !MoveRunsCode<TreeNode> && !EndRunsCode<OwnerOfElements<TreeNode>>);
static_assert(EndRunsCode<TreeNodeWithEnd> && EndRunsCode<OwnerOfElements<TreeNodeWithEnd>>);
static_assert(!MoveRunsCode<int> && !MoveRunsCode<CheckOwner> && !MoveRunsCode<QuietCheckOwner>);
static_assert(MoveRunsCode<ClassWithMove> && MoveRunsCode<ClassWithEnd> && MoveRunsCode<OwnerWithMember>);
// A class that writes no move and no end leaves each to its parts, so the verdict of
// each part is its verdict.  A move or an end in the program text of a part, of a
// base or of an array element is code, and so is a copy that a class has no move
// beside.  A union that is not trivial has no verdict of its parts.
struct TwoOwners {
    CheckOwner first{};
    QuietCheckOwner second{};
    int count = 0;
};
struct QuietBase {
    QuietCheckOwner held{};
};
struct QuietParts : QuietBase {
    FixedArray<QuietCheckOwner, 2> rows{};
    int& count;
};
struct PartWithMove {
    QuietCheckOwner owner{};
    ClassWithMove moved{};
};
struct PartWithEnd {
    QuietCheckOwner owner{};
    ClassWithEnd ended{};
};
struct CopyInPlaceOfAMove {
    QuietCheckOwner owner{};
    CopyInPlaceOfAMove() noexcept = default;
    CopyInPlaceOfAMove(CopyInPlaceOfAMove const&) noexcept : owner{} {}
};
struct DefaultedInTheText {
    QuietCheckOwner owner{};
    DefaultedInTheText() noexcept = default;
    DefaultedInTheText(DefaultedInTheText&&) noexcept = default;
    ~DefaultedInTheText() = default;
};
union UnionOfAnOwner {
    UnionOfAnOwner() noexcept : count{0} {}
    ~UnionOfAnOwner() {}
    QuietCheckOwner owner;
    int count;
};
static_assert(!MoveRunsCode<TwoOwners> && EndRunsCode<TwoOwners>);
static_assert(!MoveRunsCode<QuietParts> && !EndRunsCode<QuietParts>);
static_assert(MoveRunsCode<PartWithMove> && !EndRunsCode<PartWithMove>);
static_assert(MoveRunsCode<PartWithEnd> && EndRunsCode<PartWithEnd>);
static_assert(MoveRunsCode<CopyInPlaceOfAMove> && !EndRunsCode<CopyInPlaceOfAMove>);
static_assert(!MoveRunsCode<DefaultedInTheText> && !EndRunsCode<DefaultedInTheText>);
static_assert(MoveRunsCode<UnionOfAnOwner> && EndRunsCode<UnionOfAnOwner>);
static_assert(!EndRunsCode<int> && !EndRunsCode<ClassWithMove> && !EndRunsCode<QuietCheckOwner>);
static_assert(EndRunsCode<CheckOwner> && EndRunsCode<ClassWithEnd> && EndRunsCode<OwnerWithMember>);
// A type that is only declared can end with code, so the walk finds code there
// and reads no trait of it.  The move of a bare owner of it still runs none.
struct OnlyDeclared;
static_assert(MoveRunsCode<OnlyDeclared> && EndRunsCode<OnlyDeclared> && !BareOwner<OnlyDeclared>);
static_assert(RunsElementCode<StateOfElements<OnlyDeclared>> && EndRunsCode<OwnerOfElements<OnlyDeclared>>);
static_assert(!MoveRunsCode<OwnerOfElements<OnlyDeclared>>);
// A class of the base that states a template argument as the type of its code
// (stated_code_of_) reads as that type, also with a written move and end.  A
// statement that names no template argument is no statement, so the class
// reads by its parts, and its written move is code.
template <class T>
struct StatesItsCode {
    using runs_code_of = T;
    StatesItsCode() noexcept = default;
    StatesItsCode(StatesItsCode&&) noexcept {}
    ~StatesItsCode() {}
};
template <class T>
struct StatesAnotherType {
    using runs_code_of = int;
    StatesAnotherType() noexcept = default;
    StatesAnotherType(StatesAnotherType&&) noexcept {}
};
static_assert(!MoveRunsCode<StatesItsCode<int>> && !EndRunsCode<StatesItsCode<int>>);
static_assert(!MoveRunsCode<StatesItsCode<QuietCheckOwner>> && !EndRunsCode<StatesItsCode<QuietCheckOwner>>);
static_assert(MoveRunsCode<StatesItsCode<ClassWithMove>> && !EndRunsCode<StatesItsCode<ClassWithMove>>);
static_assert(MoveRunsCode<StatesItsCode<ClassWithEnd>> && EndRunsCode<StatesItsCode<ClassWithEnd>>);
static_assert(MoveRunsCode<StatesAnotherType<long>> && !EndRunsCode<StatesAnotherType<long>>);
// The walk reads only a public statement, so a private one is no statement.
template <class T>
struct StatesItsCodeInPrivate {
    StatesItsCodeInPrivate() noexcept = default;
    StatesItsCodeInPrivate(StatesItsCodeInPrivate&&) noexcept {}

private:
    using runs_code_of = T;
};
static_assert(MoveRunsCode<StatesItsCodeInPrivate<int>> && !EndRunsCode<StatesItsCodeInPrivate<int>>);
// The read of a statement lists no members (stated_code_of_), and these checks
// hold what it takes for a statement.  The statement is a member type of the
// class itself.  A class that gets the name from a base states nothing, also
// through a using-declaration, and its written move is code.  A class that hides
// the statement of a base states its own type.
template <class T>
struct InheritsAStatement : StatesItsCode<T> {
    InheritsAStatement() noexcept = default;
    InheritsAStatement(InheritsAStatement&&) noexcept {}
};
template <class T>
struct UsesAStatement : StatesItsCode<T> {
    using StatesItsCode<T>::runs_code_of;
    UsesAStatement() noexcept = default;
    UsesAStatement(UsesAStatement&&) noexcept {}
};
template <class T>
struct HidesAStatement : StatesItsCode<long> {
    using runs_code_of = T;
    HidesAStatement() noexcept = default;
    HidesAStatement(HidesAStatement&&) noexcept {}
};
static_assert(stated_code_of_(^^StatesItsCode<int>) == ^^int);
static_assert(!MoveRunsCode<HidesAStatement<int>> && stated_code_of_(^^HidesAStatement<int>) == ^^int);
static_assert(stated_code_of_(^^InheritsAStatement<int>) == std::meta::info{} && MoveRunsCode<InheritsAStatement<int>>);
static_assert(stated_code_of_(^^UsesAStatement<int>) == std::meta::info{} && MoveRunsCode<UsesAStatement<int>>);
// A member with the name that is no type alias of a template argument is no
// statement: a member class, and a value.
template <class T>
struct NamesAMemberClass {
    struct runs_code_of {};
    NamesAMemberClass() noexcept = default;
    NamesAMemberClass(NamesAMemberClass&&) noexcept {}
};
template <class T>
struct NamesAValue {
    static constexpr int runs_code_of = 0;
    NamesAValue() noexcept = default;
    NamesAValue(NamesAValue&&) noexcept {}
};
static_assert(MoveRunsCode<NamesAMemberClass<int>> && MoveRunsCode<NamesAValue<int>>);
// The answer does not depend on the scope of the first question of a unit.  A
// class with a private statement asks in a member first.  A second class names the
// test class and the full read as its friends, so the two see its private
// statement.  Each of the two classes states nothing.
template <class T>
struct AsksInAMember {
    AsksInAMember() noexcept = default;
    AsksInAMember(AsksInAMember&&) noexcept {}
    [[nodiscard]] constexpr bool asks() const noexcept {
        constexpr bool runs_code = MoveRunsCode<AsksInAMember>;
        return runs_code;
    }

private:
    using runs_code_of = T;
};
template <class T>
struct ShowsItsPrivateStatement {
    ShowsItsPrivateStatement() noexcept = default;
    ShowsItsPrivateStatement(ShowsItsPrivateStatement&&) noexcept {}

private:
    friend struct ::foundation::core::detail::CodeTypeTest;
    friend std::meta::info(::foundation::core::detail::read_stated_code_<ShowsItsPrivateStatement>)();
    using runs_code_of = T;
};
static_assert(AsksInAMember<int>{}.asks() && MoveRunsCode<AsksInAMember<int>>);
static_assert(MoveRunsCode<ShowsItsPrivateStatement<int>>);
// The walk reads no assignment: a class with a trivial move constructor and a
// written move assignment reads as no code, so a door that trusts the verdict
// assigns no element on that arm.
struct AssignsWithCode {
    int value = 0;
    AssignsWithCode() noexcept = default;
    AssignsWithCode(AssignsWithCode&&) noexcept = default;
    AssignsWithCode& operator=(AssignsWithCode&& other) noexcept {
        value = other.value + 1;
        return *this;
    }
};
static_assert(!MoveRunsCode<AssignsWithCode> && !EndRunsCode<AssignsWithCode>);
static_assert(!std::is_trivially_move_assignable_v<AssignsWithCode>);

// The home holds the two states above and the states of each owner header
// that the unit includes, because the walk units compile this file after
// each header.  So the checks compare counts and pin no total: CheckOwner
// covers one state, a second CheckOwner is one stale owner, and an owner
// with a state outside the home is one stale owner.
using CheckHomes = OwnerHomes<^^owner>;
inline constexpr std::size_t kGapsWithNoOwner = ::foundation::core::count_owner_roster_gaps<CheckHomes>();
static_assert(kGapsWithNoOwner >= 2);
static_assert(::foundation::core::count_owner_roster_gaps<CheckHomes, CheckOwner>() + 1 == kGapsWithNoOwner);
static_assert(::foundation::core::count_owner_roster_gaps<CheckHomes, CheckOwner, CheckOwner>() == kGapsWithNoOwner);
static_assert(::foundation::core::count_owner_roster_gaps<CheckHomes, OwnerOutsideHome>() == kGapsWithNoOwner + 1);
static_assert(OwnerHomeList<CheckHomes> && OwnerHomeList<OwnerHomes<>> && !OwnerHomeList<int>);
static_assert(CheckHomes::count == 1 && OwnerHomes<>::count == 0);

// The stand-in roster has four states in two homes.  Three owners cover
// three of them, and four owners are stale: a second owner of one state, an
// owner with a move of its own, an owner with no core, and an owner with a
// state outside each home.  The verdict must count exactly that, so it can
// go red.
namespace standin_states {

struct StateA {};

template <class T>
struct StateB {};

struct StateC {};

}  // namespace standin_states

namespace standin_states_of_second_layer {

struct StateD {};

}  // namespace standin_states_of_second_layer

namespace standin_states_outside {

struct StateE {};

}  // namespace standin_states_outside

namespace standin_owners {

template <class State>
struct Core {
    State state_{};
};

struct CoveredA : Core<standin_states::StateA> {};

struct CoveredB : Core<standin_states::StateB<int>> {};

struct SecondA : Core<standin_states::StateA> {};

struct OwnMove : Core<standin_states::StateC> {
    OwnMove() noexcept = default;
    OwnMove(OwnMove&& /*other*/) noexcept {}
    OwnMove& operator=(OwnMove&& /*other*/) noexcept { return *this; }
};

struct NoCore {};

struct CoveredD : Core<standin_states_of_second_layer::StateD> {};

struct Outside : Core<standin_states_outside::StateE> {};

}  // namespace standin_owners

inline constexpr OwnerRosterVerdict kStandinVerdict =
    verdict_of_owner_roster<OwnerHomes<^^standin_states, ^^standin_states_of_second_layer>, ^^standin_owners::Core,
                            standin_owners::CoveredA, standin_owners::CoveredB, standin_owners::SecondA,
                            standin_owners::OwnMove, standin_owners::NoCore, standin_owners::CoveredD,
                            standin_owners::Outside>();

static_assert(kStandinVerdict.roster == 4, "the stand-in roster did not reflect the four states of its two homes");
static_assert(kStandinVerdict.covered == 3, "the verdict covered a state that no owner covers");
static_assert(kStandinVerdict.stale == 4,
              "the verdict missed a second owner of one state, an owner with a move of its own, an owner with no "
              "core, or an owner with a state outside each home");

// With one home, the state of the second layer is outside each home, so its
// owner is stale and its state is no member of the roster.
inline constexpr OwnerRosterVerdict kOneHomeVerdict =
    verdict_of_owner_roster<OwnerHomes<^^standin_states>, ^^standin_owners::Core, standin_owners::CoveredA,
                            standin_owners::CoveredD>();
static_assert(kOneHomeVerdict.roster == 3 && kOneHomeVerdict.covered == 1 && kOneHomeVerdict.stale == 1);

}  // namespace owner_checks

}  // namespace foundation::core::detail

// A class outside the namespaces foundation and fixy is no Owner of a core,
// also when it is a class of a namespace with one of the two names inside
// another namespace.
namespace owner_gate_checks {

struct OwnerOutsideTheBase final {};

namespace foundation {

struct OwnerOfAnInnerFoundation final {};

}  // namespace foundation

}  // namespace owner_gate_checks

static_assert(!::foundation::core::OwnerOfTheBase<owner_gate_checks::OwnerOutsideTheBase>);
static_assert(!::foundation::core::OwnerOfTheBase<owner_gate_checks::foundation::OwnerOfAnInnerFoundation>);
