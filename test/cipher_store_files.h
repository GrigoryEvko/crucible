#pragma once

// The files of a Cipher store of a test, below a scratch directory: the open of
// the store, its commits, the bytes of its files, and a store whose log holds a
// damage.  Each helper ends the test when a step that must pass fails.

#include "cipher_root.h"

#include <crucible/Cipher.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/session/EventLog.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PathText.h>
#include <foundation/os/RootSet.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::test {

using StoreBytes = ::fixy::HeapArray<std::byte>;

// The context of each door of a store of a test.
inline constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// A size that holds each file of a case.
inline constexpr std::size_t kFileBytes = 8192;

// The hash of the commit at a place of the order.
[[nodiscard]] inline ContentHash hash_of(std::uint64_t order) { return ContentHash{0xC000000000000000ULL + order}; }

// The path of the store name under scratch.
[[nodiscard]] inline ::foundation::os::PathText<Cipher::MAX_ROOT_PATH_BYTES>
store_path(::fixy::fs::TemporaryDirectory const& scratch, ::fixy::TextView name) {
    ::foundation::os::PathText<Cipher::MAX_ROOT_PATH_BYTES> path{};
    path.append(scratch.path().view()).expect("the scratch directory fits the path of a store");
    path.append('/').expect("the path of a store holds its slash");
    path.append(name).expect("the name fits the path of a store");
    return path;
}

// The result of the open of the store name under scratch.
[[nodiscard]] inline CipherOpenResult open_result(::fixy::fs::TemporaryDirectory const& scratch,
                                                  ::fixy::TextView name) {
    const ::foundation::os::PathText<Cipher::MAX_ROOT_PATH_BYTES> path = store_path(scratch, name);
    return open_cipher_at(kTest, kTest.cap().alloc, path.c_text().view());
}

// The store name under scratch.  A refused open ends the test.
[[nodiscard]] inline Cipher open_store(::fixy::fs::TemporaryDirectory const& scratch, ::fixy::TextView name) {
    return open_result(scratch, name).expect("the test opens its store");
}

// The directory at path under scratch.
[[nodiscard]] inline ::fixy::fs::DirectoryHandle open_directory(::fixy::fs::TemporaryDirectory const& scratch,
                                                                ::fixy::CText path) {
    return ::fixy::fs::open_directory_at(kTest, scratch.ref(), path).expect("the test opens a directory of its store");
}

// The bytes of the file name under dir, at most kFileBytes of them.
[[nodiscard]] inline StoreBytes read_bytes(::fixy::fs::DirectoryHandle const& dir, ::fixy::CText name) {
    const ::fixy::fs::FileOf<::fixy::fs::read_only> file =
        ::fixy::fs::mint_file_at<::fixy::fs::read_only>(kTest, dir.ref(), name)
            .expect("the test opens a file of its store")
            .consume();
    const auto [count, buffer] = ::fixy::with_mut(
        ::fixy::mint_heap_array(kTest.cap().alloc, ::fixy::HeapCount<std::byte>::constant<kFileBytes>(), std::byte{0}),
        [&file](auto run) noexcept { return ::fixy::fs::read_full(kTest, file.ref(), std::move(run)).value_or(0); });
    CRUCIBLE_TEST_ASSERT(kTest, count < kFileBytes && "a file of the test fits its buffer");
    return ::fixy::mint_heap_array_copy<std::byte>(kTest.cap().alloc,
                                                   buffer.view().window(0, count).expect("the read fills its buffer"));
}

// Puts bytes in place of the file name under dir.
inline void put_bytes(::fixy::fs::DirectoryHandle const& dir, ::fixy::CText name, ::fixy::View<std::byte const> bytes) {
    const ::foundation::os::RootSet roots = ::fixy::fs::mint_test_root_set(kTest, ::fixy::fs::RootPlan{});
    const ::fixy::fs::ProcRoot proc =
        ::fixy::fs::open_proc_root(kTest, roots.ref()).expect("the set of the test holds the proc root");
    CRUCIBLE_TEST_ASSERT(
        kTest,
        ::fixy::fs::replace_file_at<::fixy::fs::atomicity::Rename>(kTest, proc.ref(), dir.ref(), name, bytes).is_ok());
}

// The object of cipher with the hash of the place order, which no store wrote.
[[nodiscard]] inline StoredObject object_of(Cipher const& cipher, std::uint64_t order) {
    return cipher.mint_test_stored_object(kTest, hash_of(order));
}

// Commits the hash of the place order of the order at step.
inline void commit(Cipher& cipher, std::uint64_t order, std::uint64_t step) {
    const auto view = cipher.mint_open_view(kTest);
    CRUCIBLE_TEST_ASSERT(
        kTest, cipher.record_event(kTest, view, object_of(cipher, order), ::fixy::session::StepId{step}).is_ok());
}

// The bytes of a frame of a commit other than the digits of its step and of its
// order: the frame, two commas and the hash.
inline constexpr std::size_t kCommitOverhead = ::fixy::fs::kFrameOverheadBytes + 2 + 16;

// The bytes of a frame of a commit at a step of one digit with an order of one
// digit, and the offset of the record of the commit order in a log of them.
inline constexpr std::size_t kSmallRecord = kCommitOverhead + 2;

[[nodiscard]] constexpr std::size_t record_at(std::uint64_t order) {
    return ::fixy::fs::kFramedLogHeaderBytes + (order - 1) * kSmallRecord;
}

// Writes value at the offset place of the log under dir, a log of five small
// commits.  It gives the damaged log.
[[nodiscard]] inline StoreBytes damage_log(::fixy::fs::DirectoryHandle const& dir, std::size_t place, std::byte value) {
    StoreBytes log = read_bytes(dir, "log");
    CRUCIBLE_TEST_ASSERT(kTest, log.size() == record_at(6));
    log.set(place, value);
    put_bytes(dir, "log", log.view());
    return log;
}

// Makes the store name under scratch with the commits 1 to 5 at the steps 1 to
// 5, and writes value at the offset place of its log.  It gives the damaged log.
[[nodiscard]] inline StoreBytes make_damaged_store(::fixy::fs::TemporaryDirectory const& scratch, ::fixy::TextView name,
                                                   ::fixy::CText path, std::size_t place, std::byte value) {
    {
        Cipher cipher = open_store(scratch, name);
        for (std::uint64_t order = 1; order <= 5; ++order) {
            commit(cipher, order, order);
        }
    }
    return damage_log(open_directory(scratch, path), place, value);
}

// The damage that the open of the store name under scratch gives with its
// refusal log_damaged.
[[nodiscard]] inline cipher::DamagedLog damage_of(::fixy::fs::TemporaryDirectory const& scratch,
                                                  ::fixy::TextView name) {
    const Cipher::OpenRefusal refusal = open_result(scratch, name).err().expect("the open refuses the damaged log");
    CRUCIBLE_TEST_ASSERT(kTest, refusal.reason() == Cipher::OpenError::log_damaged);
    return refusal.damaged_log().expect("log_damaged gives its damage");
}

// The store name under scratch after open_past_damage with damaged_log.
[[nodiscard]] inline CipherOpenResult open_past(::fixy::fs::TemporaryDirectory const& scratch, ::fixy::TextView name,
                                                cipher::DamagedLog const& damaged_log) {
    const ::foundation::os::PathText<Cipher::MAX_ROOT_PATH_BYTES> path = store_path(scratch, name);
    const ::fixy::AbsolutePath root =
        ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(path.c_text().view()))
            .expect("the root of the test is an absolute path");
    ::fixy::fs::RootPlan plan{};
    const Cipher::RootKey key =
        plan.add_made<::fixy::fs::directory_rights>(root).expect("the root of the test fits a root of a set");
    const ::foundation::os::RootSet roots = ::fixy::fs::mint_test_root_set(kTest, plan);
    return Cipher::open_past_damage(kTest, kTest.cap().alloc, roots.ref(), key, damaged_log);
}

}  // namespace crucible::test
