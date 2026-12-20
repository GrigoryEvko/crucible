// The frozen kinds of fixy/os/Fs.h and the frozen map of fixy/os/Mmap.h, run
// against the kernel.
//
// Immutable memory:
//   - a frozen map reads the bytes of the mint, on two maps at one time
//   - the kernel refuses a write, a decrease and an increase of the size, a
//     writable shared map and a new seal of the memory
//   - an empty View gives einval
//   - a map whose range is not inside the memory gives enxio, also inside the
//     last page
//   - the adopt takes a memory file with the four seals, and its number of the
//     caller stays open.  The adopt refuses a memory file with no seal, one with
//     F_SEAL_FUTURE_WRITE in place of F_SEAL_WRITE, a pipe and a negative
//     descriptor.
//
// File with fs-verity:
//   - a file with no fs-verity is refused: eopnotsupp on a file system with no
//     fs-verity, and enodata on one that has it
//   - a directory gives eftype, and a path with no entry gives enoent
//   - when the file system of TMPDIR has fs-verity, the test enables it on a
//     file, maps the file as a frozen map, reads its bytes, and shows that an
//     open for a write is refused.  When the file system has no fs-verity, the
//     test reports a skip of that case.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Mmap.h>
#include <fixy/os/OwnedMmap.h>
#include <foundation/Linear.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
namespace mm = ::fixy::mmap;
namespace perm = ::foundation::permissions;
using ::foundation::os::Errno;

constexpr ::fixy::TestRunnerCtx kCtx{eff::testing::test()};

struct FrozenRegion final {
    using permission_row = eff::Row<>;
};

// The bytes of the memory: more than one page and less than two, so the last
// page holds bytes past the end of the memory.
constexpr std::size_t kMemoryBytes = 5000;
using MemoryBytes = ::fixy::FixedList<std::byte, kMemoryBytes>;

// The text of the file with fs-verity.
constexpr ::fixy::TextView kVerityText{"the bytes of a file that fs-verity guards\n"};

using WriteTruncate = ::fixy::atom::fs::mode<fs::open_mode::WriteTruncate>;
using WriteAppend = ::fixy::atom::fs::mode<fs::open_mode::WriteAppend>;
using ReadOnly = ::fixy::atom::fs::mode<fs::open_mode::ReadOnly>;

// The bytes of the memory, from a fixed formula: the byte at index i is
// (i * 31 + 7) mod 251.
[[nodiscard]] MemoryBytes memory_bytes() {
    MemoryBytes bytes{};
    for (std::size_t index = 0; index < kMemoryBytes; ++index) {
        std::uint8_t const value = ::fixy::wrapping_narrow<std::uint8_t>((index * 31 + 7) % 251);
        static_cast<void>(bytes.append(::fixy::bit_cast<std::byte>(value)).expect("the bytes fit the list"));
    }
    return bytes;
}

// The bytes of the text of the file with fs-verity.
using TextBytes = ::fixy::FixedList<std::byte, 64>;

[[nodiscard]] TextBytes verity_bytes() {
    TextBytes bytes{};
    for (char const character : kVerityText) {
        static_cast<void>(bytes.append(::fixy::bit_cast<std::byte>(character)).expect("the text fits the list"));
    }
    return bytes;
}

// The value of a mint, or the error of the mint.
template <class Value>
[[nodiscard]] ::fixy::Result<Value, Errno> value_of(::fixy::Result<::fixy::Linear<Value>, Errno> minted) {
    CRUCIBLE_TRY(made, std::move(minted));
    return std::move(made).consume();
}

// The error of a mint, or no error.  A value that the mint gave ends at once.
template <class Value>
[[nodiscard]] Errno error_of(::fixy::Result<::fixy::Linear<Value>, Errno> minted) {
    return value_of(std::move(minted)).err().value_or(Errno{});
}

// True when the frozen map of length bytes of the file reads expected.
template <class Kind, ::fixy::os::RightSet Rights, class Brand>
[[nodiscard]] bool reads_back(perm::Permission<FrozenRegion, Brand> const& owner,
                              ::fixy::os::HandleRef<Kind, Rights> file, ::fixy::View<std::byte const> expected) {
    auto const mapping =
        value_of(mm::mint_frozen_map(kCtx, owner, file, ::fixy::ByteCount{expected.size()})).expect("the frozen map");
    bool is_same = false;
    for (::fixy::View<std::byte const> const bytes : mapping.template view<std::byte const>()) {
        is_same = ::fixy::ct::eq(bytes, expected);
    }
    return is_same;
}

// Two frozen maps of the memory read the bytes of the mint.
template <class Brand>
void maps_the_bytes_of_the_mint(perm::Permission<FrozenRegion, Brand> const& owner) {
    MemoryBytes const bytes = memory_bytes();
    fs::ImmutableMemory const memory =
        value_of(fs::mint_immutable_memory(kCtx, bytes.view())).expect("the immutable memory");
    auto const first = value_of(mm::mint_frozen_map(kCtx, owner, memory.ref(), ::fixy::ByteCount{kMemoryBytes}))
                           .expect("a frozen map");
    CRUCIBLE_TEST_ASSERT(kCtx, reads_back(owner, memory.ref(), bytes.view()));
    for (::fixy::View<std::byte const> const read : first.template view<std::byte const>()) {
        CRUCIBLE_TEST_ASSERT(kCtx, ::fixy::ct::eq(read, bytes.view()));
    }
    ::fixy::check::pass(kCtx, "  maps_the_bytes_of_the_mint: PASSED\n");
}

// An empty View gives einval before each call.
void refuses_an_empty_view() {
    CRUCIBLE_TEST_ASSERT(kCtx,
                         error_of(fs::mint_immutable_memory(kCtx, ::fixy::View<std::byte const>{})) == Errno::einval);
    ::fixy::check::pass(kCtx, "  refuses_an_empty_view: PASSED\n");
}

// Each map of a range outside the memory gives enxio, also a range that ends
// inside the last page but past the last byte.  The borrow of an empty handle
// gives ebadf.
template <class Brand>
void refuses_a_map_past_the_end(perm::Permission<FrozenRegion, Brand> const& owner) {
    MemoryBytes const bytes = memory_bytes();
    fs::ImmutableMemory const memory =
        value_of(fs::mint_immutable_memory(kCtx, bytes.view())).expect("the immutable memory");
    auto const error_at = [&owner, &memory](std::size_t length, std::int64_t offset) {
        return error_of(
            mm::mint_frozen_map(kCtx, owner, memory.ref(), ::fixy::ByteCount{length}, fs::FileOffset{offset}));
    };
    CRUCIBLE_TEST_ASSERT(kCtx, error_at(kMemoryBytes + 1, 0) == Errno::enxio);
    CRUCIBLE_TEST_ASSERT(kCtx, error_at(8192, 0) == Errno::enxio);
    CRUCIBLE_TEST_ASSERT(kCtx, error_at(kMemoryBytes - 4095, 4096) == Errno::enxio);
    CRUCIBLE_TEST_ASSERT(kCtx, error_at(4096, -4096) == Errno::enxio);
    CRUCIBLE_TEST_ASSERT(kCtx, error_at(kMemoryBytes - 4096, 4096) == Errno{});
    fs::ImmutableMemory const empty{};
    CRUCIBLE_TEST_ASSERT(kCtx, error_of(mm::mint_frozen_map(kCtx, owner, empty.ref(), ::fixy::ByteCount{4096}))
                                   == Errno::ebadf);
    ::fixy::check::pass(kCtx, "  refuses_a_map_past_the_end: PASSED\n");
}

// A file with no fs-verity, a directory and a path with no entry are refused.
// The verdict for the file names the file system: eopnotsupp when it has no
// fs-verity, and enodata when it has it.
[[nodiscard]] Errno refuses_a_file_with_no_verity(fs::TemporaryDirectory const& owner) {
    fs::FileOf<WriteTruncate> const file =
        value_of(fs::mint_file_at<WriteTruncate>(kCtx, owner.ref(), "plain")).expect("the plain file opens");
    CRUCIBLE_TEST_ASSERT(kCtx, fs::write_full(kCtx, file.ref(), kVerityText).is_ok());
    Errno const plain = error_of(fs::mint_verity_file_at(kCtx, owner.ref(), "plain"));
    CRUCIBLE_TEST_ASSERT(kCtx, plain == Errno::eopnotsupp || plain == Errno::enodata);
    CRUCIBLE_TEST_ASSERT(kCtx, fs::make_directory_at(kCtx, owner.ref(), "inner").is_ok());
    CRUCIBLE_TEST_ASSERT(kCtx, error_of(fs::mint_verity_file_at(kCtx, owner.ref(), "inner")) == Errno::eftype);
    CRUCIBLE_TEST_ASSERT(kCtx, error_of(fs::mint_verity_file_at(kCtx, owner.ref(), "absent")) == Errno::enoent);
    ::fixy::check::pass(kCtx, "  refuses_a_file_with_no_verity: PASSED\n");
    return plain;
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[makes-memory-files]: the test makes memory files and seals with raw calls, and enables fs-verity")
#include <errno.h>
#include <fcntl.h>
#include <linux/fsverity.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace {

// A memory file that holds the bytes and the seals, as a C library makes
// one.  The caller closes it.
[[nodiscard]] int make_raw_memory(::fixy::View<std::byte const> bytes, unsigned int seals) {
    int const descriptor = ::memfd_create("crucible-adopt", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    CRUCIBLE_FATAL_INVARIANT(descriptor >= 0);
    CRUCIBLE_FATAL_INVARIANT(bytes.size() <= kMemoryBytes);
    std::byte buffer[kMemoryBytes] = {};
    std::size_t count = 0;
    for (std::byte const byte : bytes)
        buffer[count++] = byte;
    CRUCIBLE_FATAL_INVARIANT(::write(descriptor, buffer, count) == ::fixy::saturating_narrow<ssize_t>(count));
    CRUCIBLE_FATAL_INVARIANT(seals == 0 || ::fcntl(descriptor, F_ADD_SEALS, seals) == 0);
    return descriptor;
}

// True when the call gave -1 with EPERM.
[[nodiscard]] bool is_refused(long result) { return result == -1 && errno == EPERM; }

// The kernel refuses each change of the immutable memory: a write, a decrease
// and an increase of the size, a writable shared map and a new seal.
void refuses_each_change(fs::ImmutableMemory const& memory) {
    int const descriptor = memory.ref().abi_descriptor();
    char const byte = 'x';
    CRUCIBLE_TEST_ASSERT(kCtx, is_refused(::pwrite(descriptor, &byte, 1, 0)));
    CRUCIBLE_TEST_ASSERT(kCtx, is_refused(::ftruncate(descriptor, 0)));
    CRUCIBLE_TEST_ASSERT(kCtx, is_refused(::ftruncate(descriptor, 3 * kMemoryBytes)));
    CRUCIBLE_TEST_ASSERT(kCtx, is_refused(::fallocate(descriptor, 0, 0, 3 * kMemoryBytes)));
    void* const mapped = ::mmap(nullptr, kMemoryBytes, PROT_READ | PROT_WRITE, MAP_SHARED, descriptor, 0);
    CRUCIBLE_TEST_ASSERT(kCtx, mapped == MAP_FAILED && errno == EPERM);
    CRUCIBLE_TEST_ASSERT(kCtx, is_refused(::fcntl(descriptor, F_ADD_SEALS, F_SEAL_FUTURE_WRITE)));
    // A memory file of the mint on Linux 6.3 or a subsequent version also
    // holds F_SEAL_EXEC (MFD_NOEXEC_SEAL).
    int const four = F_SEAL_SEAL | F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE;
    CRUCIBLE_TEST_ASSERT(kCtx, (::fcntl(descriptor, F_GET_SEALS) & four) == four);
}

template <class Brand>
void refuses_each_change_of_the_memory(perm::Permission<FrozenRegion, Brand> const& owner) {
    MemoryBytes const bytes = memory_bytes();
    fs::ImmutableMemory const memory =
        value_of(fs::mint_immutable_memory(kCtx, bytes.view())).expect("the immutable memory");
    auto const mapping = value_of(mm::mint_frozen_map(kCtx, owner, memory.ref(), ::fixy::ByteCount{kMemoryBytes}))
                             .expect("a frozen map");
    refuses_each_change(memory);
    for (::fixy::View<std::byte const> const read : mapping.template view<std::byte const>()) {
        CRUCIBLE_TEST_ASSERT(kCtx, ::fixy::ct::eq(read, bytes.view()));
    }
    ::fixy::check::pass(kCtx, "  refuses_each_change_of_the_memory: PASSED\n");
}

// The adopt of a memory file with the four seals gives a handle of a second
// number, and the number of the caller stays open.  Each other descriptor is
// refused: no seal and F_SEAL_FUTURE_WRITE in place of F_SEAL_WRITE give eperm,
// a pipe gives einval, and a negative descriptor gives ebadf.
template <class Brand>
void adopts_only_sealed_memory(perm::Permission<FrozenRegion, Brand> const& owner) {
    MemoryBytes const bytes = memory_bytes();
    int const sealed = make_raw_memory(bytes.view(), F_SEAL_SEAL | F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE);
    {
        fs::ImmutableMemory const adopted =
            value_of(fs::adopt_immutable_memory(kCtx, mm::ForeignDescriptor{sealed})).expect("the adopt");
        CRUCIBLE_TEST_ASSERT(kCtx, adopted.ref().abi_descriptor() != sealed);
        CRUCIBLE_TEST_ASSERT(kCtx, reads_back(owner, adopted.ref(), bytes.view()));
        refuses_each_change(adopted);
    }
    CRUCIBLE_TEST_ASSERT(kCtx, ::fcntl(sealed, F_GETFD) >= 0);
    CRUCIBLE_TEST_ASSERT(kCtx, ::close(sealed) == 0);

    int const open = make_raw_memory(bytes.view(), 0);
    CRUCIBLE_TEST_ASSERT(kCtx, error_of(fs::adopt_immutable_memory(kCtx, mm::ForeignDescriptor{open})) == Errno::eperm);
    CRUCIBLE_TEST_ASSERT(kCtx, ::close(open) == 0);

    int const future = make_raw_memory(bytes.view(), F_SEAL_SEAL | F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_FUTURE_WRITE);
    CRUCIBLE_TEST_ASSERT(kCtx,
                         error_of(fs::adopt_immutable_memory(kCtx, mm::ForeignDescriptor{future})) == Errno::eperm);
    CRUCIBLE_TEST_ASSERT(kCtx, ::close(future) == 0);

    int ends[2] = {-1, -1};
    CRUCIBLE_FATAL_INVARIANT(::pipe2(ends, O_CLOEXEC) == 0);
    CRUCIBLE_TEST_ASSERT(kCtx,
                         error_of(fs::adopt_immutable_memory(kCtx, mm::ForeignDescriptor{ends[0]})) == Errno::einval);
    CRUCIBLE_TEST_ASSERT(kCtx, ::close(ends[0]) == 0 && ::close(ends[1]) == 0);

    CRUCIBLE_TEST_ASSERT(kCtx, error_of(fs::adopt_immutable_memory(kCtx, mm::ForeignDescriptor{-1})) == Errno::ebadf);
    ::fixy::check::pass(kCtx, "  adopts_only_sealed_memory: PASSED\n");
}

// Enables fs-verity on the file, and gives zero or the error of the kernel.
// The kernel refuses the enable while a writer of the file is open, so the
// writer closes before the enable.
[[nodiscard]] int enable_verity(fs::TemporaryDirectory const& owner) {
    {
        fs::FileOf<WriteTruncate> const file =
            value_of(fs::mint_file_at<WriteTruncate>(kCtx, owner.ref(), "verity")).expect("the verity file opens");
        CRUCIBLE_TEST_ASSERT(kCtx, fs::write_full(kCtx, file.ref(), kVerityText).is_ok());
    }
    fs::FileOf<ReadOnly> const reader =
        value_of(fs::mint_file_at<ReadOnly>(kCtx, owner.ref(), "verity")).expect("the verity file opens to read");
    ::fsverity_enable_arg argument{};
    argument.version = 1;
    argument.hash_algorithm = FS_VERITY_HASH_ALG_SHA256;
    argument.block_size = 4096;
    return ::ioctl(reader.ref().abi_descriptor(), FS_IOC_ENABLE_VERITY, &argument) == 0 ? 0 : errno;
}

}  // namespace

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() {
    auto owner = perm::mint_permission_root<FrozenRegion>();
    maps_the_bytes_of_the_mint(owner);
    refuses_an_empty_view();
    refuses_a_map_past_the_end(owner);
    refuses_each_change_of_the_memory(owner);
    adopts_only_sealed_memory(owner);

    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    fs::TemporaryDirectory const directory =
        std::move(fs::mint_temporary_directory(kCtx, roots.ref()).expect("the temporary directory opens")).consume();
    Errno const plain = refuses_a_file_with_no_verity(directory);
    bool const is_enabled = plain == Errno::enodata && enable_verity(directory) == 0;
    if (!is_enabled) {
        ::fixy::report(::fixy::Sink::Out,
                       "[skipped] the file system of TMPDIR has no fs-verity, so no file with fs-verity opens\n");
    } else {
        fs::VerityFile const verity =
            value_of(fs::mint_verity_file_at(kCtx, directory.ref(), "verity")).expect("the file with fs-verity");
        TextBytes const expected = verity_bytes();
        CRUCIBLE_TEST_ASSERT(kCtx, reads_back(owner, verity.ref(), expected.view()));
        CRUCIBLE_TEST_ASSERT(kCtx,
                             error_of(fs::mint_file_at<WriteAppend>(kCtx, directory.ref(), "verity")) == Errno::eperm);
        ::fixy::check::pass(kCtx, "  opens_a_file_with_verity: PASSED\n");
    }
    ::foundation::linear::drop(std::move(owner));
    ::fixy::check::pass(kCtx, "test_os_frozen_memory: all PASSED\n");
    return 0;
}
