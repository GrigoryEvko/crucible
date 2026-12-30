// The compile-time checks of fixy/os/Handle.h.

#include <fixy/os/Handle.h>

#include <fixy/os/AtomPack.h>
#include <fixy/os/Fd.h>
#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/core/Choice.h>
#include <foundation/core/LendTable.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>

#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace handle_outside {

// A part of a transit outside the base.  It names an owner, so only the test
// of the base refuses it.
struct OwnerPart final {
    template <class Kind, ::fixy::os::RightSet Rights>
    using owner = Kind;
};

}  // namespace handle_outside

namespace fixy::os::detail::handle_invariants {

inline constexpr RightSet kReadSeek = RightSet::read | RightSet::seek;
inline constexpr RightSet kReadWrite = RightSet::read | RightSet::write;

using ReadFile = Handle<kind::File, kReadSeek>;
using ReadFileRef = HandleRef<kind::File, kReadSeek>;

// The rights: the union and the subset test.
static_assert((RightSet::read | RightSet::write) == kReadWrite && (RightSet::write | RightSet::read) == kReadWrite);
static_assert(HoldsRights<kReadWrite, RightSet::read> && HoldsRights<kReadWrite, kReadWrite>);
static_assert(HoldsRights<RightSet::read, RightSet::none>, "each set holds the empty set");
static_assert(!HoldsRights<RightSet::read, RightSet::write> && !HoldsRights<RightSet::read, kReadWrite>);
static_assert(!HoldsRights<RightSet::none, RightSet::read>);
static_assert(!std::is_convertible_v<std::uint64_t, RightSet> && !std::is_convertible_v<int, RightSet>,
              "no number becomes a set of rights");
static_assert(std::to_underlying(RightSet::ioctl_ptp) >> 32U == 1U, "the ioctl families are the high 32 bits");

// The kinds: the closed table, with a row for each class of namespace kind and
// for the template of the socket kinds.
struct NotAKind final {};
// A socket tag of the base that keeps one message for each call.
struct[[= message_socket{}]] MessageTag final {};
template <class Tag>
struct NotAFamily final {};
static_assert(HandleKind<kind::File> && HandleKind<kind::Directory> && HandleKind<kind::PtpClock>
              && HandleKind<kind::SealedMemory> && HandleKind<kind::CharacterDevice>);
static_assert(HandleKind<kind::Socket<NotAKind>>, "a socket kind takes the tag of its socket");
static_assert(!HandleKind<NotAKind> && !HandleKind<int> && !HandleKind<kind::File const>);
static_assert(!HandleKind<NotAFamily<kind::File>>, "a family of classes has no row of its own");
static_assert(::fixy::atom_pack::every_tag_in_satisfies<
                  ^^kind, [](std::meta::info tag) consteval { return kind_row_of_(tag) < kind_count; }>(),
              "each kind has a row in the table of the kinds, with its proof");

// The proof of each kind that a path can name: the type of its opened number.
using ::fixy::fs::OpenedDescriptor;
using ::fixy::fs::OpenedType;
static_assert(opened_type_of<kind::File>() == OpenedType::regular_file);
static_assert(opened_type_of<kind::CharacterDevice>() == OpenedType::character_device
              && opened_type_of<kind::PtpClock>() == OpenedType::character_device);
static_assert(opened_type_of<kind::Directory>() == OpenedType::of_call
              && opened_type_of<kind::Socket<NotAKind>>() == OpenedType::of_call);

// The handle: one owner, and no descriptor from a number.
static_assert(!std::is_copy_constructible_v<ReadFile> && !std::is_copy_assignable_v<ReadFile>);
static_assert(std::is_nothrow_move_constructible_v<ReadFile> && std::is_nothrow_move_assignable_v<ReadFile>);
static_assert(!std::is_constructible_v<ReadFile, int>, "a public constructor would close a descriptor of a caller");
static_assert(!std::is_constructible_v<ReadFile, OpenedDescriptor<OpenedType::regular_file>&&>,
              "only the doors of an open give an opened number to a handle");
static_assert(!std::is_trivially_copyable_v<ReadFile>, "std::bit_cast must not build a handle");
static_assert(std::is_default_constructible_v<ReadFile>, "the empty handle claims nothing, so it stays reachable");
static_assert(sizeof(ReadFile) == sizeof(int), "a handle is the descriptor and no more");
static_assert(ReadFile::rights == kReadSeek && std::is_same_v<ReadFile::kind_type, kind::File>);

// The borrow: a borrow of the base, with no right that its handle lacks.
template <class Ref, RightSet Fewer>
concept CanRestrict = requires(Ref borrow) { borrow.template restrict<Fewer>(); };

static_assert(std::is_same_v<decltype(std::declval<ReadFile const&>().ref()), ReadFileRef>);
static_assert(!std::is_trivially_copyable_v<ReadFileRef> && std::is_trivially_copy_constructible_v<ReadFileRef>,
              "std::bit_cast must not build a borrow, and the ABI still passes a borrow in a register");
static_assert(sizeof(ReadFileRef) == sizeof(::fixy::fs::DescriptorStamp), "the seal of a borrow adds no byte");
static_assert(sizeof(::fixy::fs::DescriptorStamp) == sizeof(int) + sizeof(std::uint32_t),
              "a stamp is the number and its generation, and no address of a handle");
static_assert(!::foundation::core::HoldsNoBorrow<ReadFileRef>,
              "a borrow of a descriptor states refers, so no frame result carries it out");
static_assert(!::foundation::transfer::Sendable<ReadFileRef> && !::foundation::transfer::Shareable<ReadFileRef>
                  && !::foundation::transfer::SendableBeside<ReadFileRef>
                  && !::foundation::transfer::SendableOwned<ReadFileRef>,
              "a borrow of a descriptor stays on its thread, so no door of a second thread acts on its number");

// The handle stays on its thread, and its transit moves it to another one.
using ReadFileTransit = HandleInTransit<kind::File, kReadSeek>;
static_assert(!::foundation::transfer::Sendable<ReadFile> && !::foundation::transfer::SendableBeside<ReadFile>
                  && !::foundation::transfer::SendableOwned<ReadFile>,
              "a handle stays on its thread, so no other thread closes it while a borrow of this thread is in a door");
static_assert(::foundation::transfer::Shareable<ReadFile> && !::foundation::transfer::Synchronized<ReadFile>,
              "a joined body can read a handle while its owner waits, and no two threads write it");
static_assert(::foundation::transfer::Sendable<ReadFileTransit>
                  && ::foundation::transfer::SendableBeside<ReadFileTransit>
                  && ::foundation::transfer::SendableOwned<ReadFileTransit>,
              "a transit holds no borrow, so each door of a thread and of a channel takes it");
static_assert(::foundation::linear::is_linear_v<ReadFileTransit>
                  && ::foundation::linear::owes_consume_at_end(^^ReadFileTransit),
              "a transit ends in its arrive, and no drop door ends it");
static_assert(!std::is_copy_constructible_v<ReadFileTransit> && !std::is_move_assignable_v<ReadFileTransit>
              && std::is_nothrow_move_constructible_v<ReadFileTransit>);
static_assert(!std::is_constructible_v<ReadFileTransit, int>, "a transit comes only from the departure of a handle");
static_assert(sizeof(ReadFileTransit) == sizeof(int), "a transit is the descriptor and no more");
static_assert(std::is_same_v<decltype(std::declval<ReadFile&&>().depart()), ReadFileTransit>
              && std::is_same_v<decltype(std::declval<ReadFileTransit&&>().arrive()), ReadFile>);
template <class Owner>
concept DepartsNamed = requires(Owner& owner) { owner.depart(); };
template <class Transit>
concept ArrivesNamed = requires(Transit& transit) { transit.arrive(); };
static_assert(!DepartsNamed<ReadFile> && !ArrivesNamed<ReadFileTransit>,
              "a named handle departs and a named transit arrives only through std::move");

// The part of a transit names the class of its owner.  Only a class of the
// base names one, so no class outside the base forges a transit of a number.
static_assert(TransitPart<whole_handle, kind::File, kReadSeek>
              && std::is_same_v<ReadFileTransit, HandleInTransit<kind::File, kReadSeek, whole_handle>>);
static_assert(!TransitPart<::handle_outside::OwnerPart, kind::File, kReadSeek>,
              "a part outside the base names no owner of a transit");
static_assert(!std::is_default_constructible_v<TransitKey> && !std::is_copy_constructible_v<TransitKey>
                  && !std::is_move_constructible_v<TransitKey>,
              "only a transit makes a key, and the key stays in the call that it opens");

// The opened number: one owner that must give it to a Handle, and no number of a caller.
static_assert(::foundation::linear::is_linear_v<OpenedDescriptor<OpenedType::regular_file>>
                  && ::foundation::linear::owes_consume_at_end(^^OpenedDescriptor<OpenedType::regular_file>),
              "a path that drops an opened number leaks its descriptor");
static_assert(!std::is_copy_constructible_v<OpenedDescriptor<OpenedType::regular_file>>
                  && !std::is_constructible_v<OpenedDescriptor<OpenedType::regular_file>, int>,
              "an opened number comes only from the door of an open, and no copy gives it to two handles");
static_assert(
    !std::is_constructible_v<OpenedDescriptor<OpenedType::regular_file>, OpenedDescriptor<OpenedType::of_call>&&>,
    "no conversion changes the type that an opened number proves");
static_assert(CanRestrict<ReadFileRef, RightSet::read> && CanRestrict<ReadFileRef, RightSet::none>);
static_assert(!CanRestrict<ReadFileRef, RightSet::write>, "a borrow gives no right that its handle lacks");
static_assert(!std::is_constructible_v<ReadFileRef, int const&>, "no descriptor of a caller becomes a borrow");
static_assert(!std::is_constructible_v<HandleRef<kind::File, kReadWrite>, ReadFileRef>,
              "no conversion adds a right to a borrow");
static_assert(!std::is_default_constructible_v<HandleDoor> && !std::is_copy_constructible_v<HandleDoor>,
              "no object of the door of a descriptor exists");

namespace eff = ::foundation::effects;
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
using IoOnlyCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO>>;
using AnySocket = kind::Socket<NotAKind>;

inline constexpr RightSet kEachCall = RightSet::read | RightSet::write | RightSet::seek | RightSet::map
                                    | RightSet::map_exec | RightSet::sync | RightSet::lookup | RightSet::create
                                    | RightSet::remove | RightSet::list | RightSet::ioctl_ptp | RightSet::ioctl_socket
                                    | RightSet::ioctl_perf;

// The rights that a duplicate of a kind can hold, when its borrow holds each
// right.
template <class Kind, RightSet Fewer, typename CtxT = IoBlockCtx>
inline constexpr bool duplicates = CtxFitsDuplicate<CtxT, Kind, kEachCall, Fewer>;

// The row of each kind states what its duplicate shares.
consteval SharedState shared_state_of(std::meta::info kind) { return kind_table[kind_row_of_(kind)].shared; }
static_assert(kind_count == 14, "a new row has a pin of its shared state below");
static_assert(shared_state_of(^^kind::File) == SharedState::position
              && shared_state_of(^^kind::CharacterDevice) == SharedState::position
              && shared_state_of(^^kind::Directory) == SharedState::position
              && shared_state_of(^^kind::SealedMemory) == SharedState::position
              && shared_state_of(^^kind::VerityFile) == SharedState::position
              && shared_state_of(^^kind::ImmutableMemory) == SharedState::position);
static_assert(shared_state_of(^^kind::Socket) == SharedState::socket);
static_assert(shared_state_of(^^kind::PtpClock) == SharedState::none);
static_assert(shared_state_of(^^kind::PerfEvent) == SharedState::owned
              && shared_state_of(^^kind::IoRing) == SharedState::owned);
// A BPF object gives no duplicate: the kernel counts the references of a map
// and of a program, and the end of a link ends its attach.
static_assert(shared_state_of(^^kind::BpfMap) == SharedState::owned
              && shared_state_of(^^kind::BpfProgram) == SharedState::owned
              && shared_state_of(^^kind::BpfLink) == SharedState::owned
              && shared_state_of(^^kind::BpfTypeInfo) == SharedState::owned);

// The write of a socket can raise SIGPIPE, so a door of a write blocks the
// signal for it.  The write of each other kind raises none.  A row that
// states no answer can raise the signal, so a new kind keeps the block.
static_assert(pipe_signal_of_(^^AnySocket) == PipeSignal::can_raise);
static_assert(pipe_signal_of_(^^kind::File) == PipeSignal::raises_none
              && pipe_signal_of_(^^kind::CharacterDevice) == PipeSignal::raises_none
              && pipe_signal_of_(^^kind::PtpClock) == PipeSignal::raises_none
              && pipe_signal_of_(^^kind::Directory) == PipeSignal::raises_none
              && pipe_signal_of_(^^kind::PerfEvent) == PipeSignal::raises_none
              && pipe_signal_of_(^^kind::IoRing) == PipeSignal::raises_none
              && pipe_signal_of_(^^kind::SealedMemory) == PipeSignal::raises_none
              && pipe_signal_of_(^^kind::VerityFile) == PipeSignal::raises_none
              && pipe_signal_of_(^^kind::ImmutableMemory) == PipeSignal::raises_none
              && pipe_signal_of_(^^kind::BpfMap) == PipeSignal::raises_none
              && pipe_signal_of_(^^kind::BpfProgram) == PipeSignal::raises_none
              && pipe_signal_of_(^^kind::BpfLink) == PipeSignal::raises_none
              && pipe_signal_of_(^^kind::BpfTypeInfo) == PipeSignal::raises_none);
static_assert(KindRow{}.pipe_signal == PipeSignal::can_raise);

// A duplicate of a message socket and of a PTP clock holds each right of its
// borrow.  A duplicate of a stream socket holds no direction (the shape of a
// socket kind): AnySocket has a tag of the base with no statement.
static_assert(duplicates<kind::Socket<MessageTag>, RightSet::read | RightSet::write | RightSet::ioctl_socket>);
static_assert(duplicates<kind::PtpClock, RightSet::ioctl_ptp>);
static_assert(duplicates<AnySocket, RightSet::ioctl_socket>);
static_assert(!duplicates<AnySocket, RightSet::read> && !duplicates<AnySocket, RightSet::write>,
              "two handles of one stream socket must not hold one direction");
static_assert(is_message_socket_(^^kind::Socket<MessageTag>) && !is_message_socket_(^^AnySocket)
              && !is_message_socket_(^^kind::File));
static_assert(StreamSocketKind<AnySocket> && !StreamSocketKind<kind::Socket<MessageTag>>
              && !StreamSocketKind<kind::File>);
static_assert(rights_without<RightSet::read | RightSet::write | RightSet::ioctl_socket, RightSet::write>
              == (RightSet::read | RightSet::ioctl_socket));

// A kind with a position gives no duplicate that reads, writes or seeks.
static_assert(duplicates<kind::File, RightSet::map> && duplicates<kind::File, RightSet::sync | RightSet::map_exec>);
static_assert(!duplicates<kind::File, RightSet::read> && !duplicates<kind::File, RightSet::write>
                  && !duplicates<kind::File, RightSet::seek>,
              "two handles of one file must not move one position");
static_assert(!duplicates<kind::File, RightSet::map | RightSet::write>);
static_assert(!duplicates<kind::CharacterDevice, RightSet::read>
              && !duplicates<kind::CharacterDevice, RightSet::write>);
static_assert(duplicates<kind::Directory, RightSet::lookup | RightSet::create | RightSet::remove>);
static_assert(duplicates<kind::Directory, RightSet::list>, "a listing reads a new open, not the offset of the handle");
static_assert(duplicates<kind::SealedMemory, RightSet::map>
              && !duplicates<kind::SealedMemory, RightSet::read | RightSet::write | RightSet::map>);

// A perf event and a ring give no duplicate, with no right either.
static_assert(!duplicates<kind::PerfEvent, RightSet::none> && !duplicates<kind::IoRing, RightSet::none>,
              "a state with one owner gives no duplicate");
static_assert(KindRow{}.shared == SharedState::owned, "a row that states no shared state gives no duplicate");

// The gate: the rights of the borrow, and a context that admits a call that
// can wait.
static_assert(!CtxFitsDuplicate<IoBlockCtx, AnySocket, RightSet::read, RightSet::write>,
              "a duplicate gives no right that its borrow lacks");
static_assert(!duplicates<AnySocket, RightSet::read, IoOnlyCtx>, "the growth of the table of the numbers can wait");
static_assert(!DuplicatesWith<int, RightSet::none> && !DuplicatesWith<NotAKind, RightSet::none>,
              "a class that is no kind has no duplicate");

// The door: no object of it exists, and the mint is its one caller.
static_assert(!std::is_default_constructible_v<DuplicateDoor> && !std::is_copy_constructible_v<DuplicateDoor>);
template <class Door>
concept OwnsANumber =
    requires(::foundation::os::OpenNumber number) { Door::template own_<kind::File, RightSet::map>(number); };
static_assert(!OwnsANumber<DuplicateDoor>, "a number becomes a duplicate only through the mint");

// The rows of Handle and HandleInTransit in the lend table of the base (the
// words of foundation/core/LendTable.h, and the table in its check file).
//                                  Handle                   HandleInTransit
//   gives out                      ref                      nothing
//   doors that end, move or free   none (release_to_abi     none (arrive takes
//                                  and depart take an       an rvalue)
//                                  rvalue)
//   mark                           none                     none
//   step                           flow_kind                no_borrow
//   rule                           agrees                   agrees
// The borrow of a Handle also holds the stamp of the descriptor, so a read
// after the close gives ebadf at run time and makes no call.
namespace core = ::foundation::core;

template <class Owner>
concept GivesARef = requires(Owner const& owner) { owner.ref(); };
template <class Owner>
concept FreesFromAnLvalue = requires(Owner& owner) { owner.depart(); } || requires(Owner& owner) {
    owner.release_to_abi();
} || requires(Owner& owner) { owner.arrive(); };
static_assert(!core::GivesBorrowOut<ReadFile> && GivesARef<ReadFile> && !FreesFromAnLvalue<ReadFile>);
static_assert(core::holds_row<ReadFile>(core::LendClass::gives_out, core::StorageMark::bare, core::LendStep::flow_kind,
                                        core::LendRule::agrees));
static_assert(!core::holds_row<ReadFile>(core::LendClass::gives_out, core::StorageMark::bare,
                                         core::LendStep::storage_stays, core::LendRule::agrees));
static_assert(!core::GivesBorrowOut<ReadFileTransit> && !GivesARef<ReadFileTransit>
              && !FreesFromAnLvalue<ReadFileTransit>);
static_assert(core::holds_row<ReadFileTransit>(core::LendClass::gives_nothing, core::StorageMark::bare,
                                               core::LendStep::no_borrow, core::LendRule::agrees));
static_assert(!core::holds_row<ReadFileTransit>(core::LendClass::gives_nothing, core::StorageMark::bare,
                                                core::LendStep::flow_kind, core::LendRule::agrees));

}  // namespace fixy::os::detail::handle_invariants
