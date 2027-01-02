#include "cipher_log_text.h"
#include "cipher_root.h"
#include "cipher_session_log.h"
#include "cipher_stored.h"
#include "scratch_dir.h"

#include <crucible/Cipher.h>
#include <crucible/MerkleDag.h>
#include <crucible/NumericalRecipe.h>
#include <crucible/Serialize.h>
#include <crucible/cipher/FederationProtocol.h>
#include <foundation/core/KeyedHash.h>

#include <memory>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <fixy/session/Subtype.h>
#include <fixy/check/Check.h>
#include <fixy/check/Fixture.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/LargeTesting.h>
#include <type_traits>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

using Bytes = ::fixy::Quantity<::fixy::unit::Byte, size_t>;
using StepId = ::fixy::session::StepId;

}  // namespace

using crucible::DagArena;
using crucible::test::is_store_error;

// Opening the store and its open view need a context whose row admits IO
// and Block.
[[nodiscard]] inline ::fixy::TestRunnerCtx store_ctx() {
    return ::fixy::TestRunnerCtx{::foundation::effects::testing::test()};
}

static auto g_test = ::foundation::effects::testing::test();

// The root path crosses a trust boundary, and every call site here has
// to say so.  The helper keeps that declaration from swamping the calls.
// The text of the root copies the characters of the directory.
[[nodiscard]] static crucible::Cipher open_cipher(::fixy::TextView dir) {
    ::foundation::core::GrowText root = ::foundation::core::mint_grow_text(crucible::Cipher::MAX_ROOT_PATH_BYTES);
    for (const char character : dir) {
        root.append(g_test.alloc, character).expect("the text holds each character of the directory");
    }
    ::foundation::core::HeapText const root_path = ::foundation::core::freeze(std::move(root));
    return crucible::test::open_cipher_at(store_ctx(), g_test.alloc, root_path.view())
        .expect("the test opens its store");
}

// The salt goes into the schema hashes, so two salts give two regions with
// two content hashes.  The ops, their arrays and the region are in
// dag_arena, and one frame on it builds them.
static crucible::DagRef<crucible::RegionNode> make_test_region(::fixy::BumpArena<DagArena>& dag_arena,
                                                               std::uint64_t salt = 0) {
    return ::foundation::core::with_arena_frame(dag_arena, [salt](auto& frame) noexcept {
        constexpr uint32_t NUM_OPS = 2;
        auto ops_run = crucible::make_op_run(g_test.alloc, frame, NUM_OPS);
        // A plain View of an arena run: the View carries no brand of its arena.
        const ::fixy::View<crucible::TraceEntry> ops = ops_run.view();

        for (uint32_t i = 0; i < NUM_OPS; i++) {
            crucible::TraceEntry& op = *ops.get(i).expect("i is below NUM_OPS");
            op.schema_hash = crucible::SchemaHash{0xCAFE0000 + i + (salt << 8)};

            crucible::TensorMeta meta{};
            meta.set_shape(::crucible::vector_tensor_shape(::crucible::tensor_dim(16)));
            meta.dtype = crucible::ScalarType::Float;
            const auto holder = crucible::hold_op(ops_run, i);
            crucible::TraceEntry::set_inputs(
                frame, holder, ::fixy::check::run_of(kTest, g_test.alloc, frame, meta),
                ::fixy::check::run_of(kTest, g_test.alloc, frame, crucible::StorageSource{}),
                ::fixy::check::run_of(kTest, g_test.alloc, frame, crucible::SlotId{}));
            crucible::TraceEntry::set_outputs(
                frame, holder, ::fixy::check::run_of(kTest, g_test.alloc, frame, meta),
                ::fixy::check::run_of(kTest, g_test.alloc, frame, crucible::StorageSource{}),
                ::fixy::check::run_of(kTest, g_test.alloc, frame, crucible::SlotId{i}));
        }

        return crucible::make_region(g_test.alloc, frame, ops_run).weaken();
    });
}

// A region of one op whose content hash folds a numerical recipe.  Its image does not
// carry the recipe, so no load folds the same hash.
static crucible::DagRef<crucible::RegionNode> make_recipe_region(::fixy::BumpArena<DagArena>& dag_arena) {
    return ::foundation::core::with_arena_frame(dag_arena, [](auto& frame) noexcept {
        auto ops_run = crucible::make_op_run(g_test.alloc, frame, 1);
        ops_run.view().get(0).expect("the run holds one op")->schema_hash = crucible::SchemaHash{0xCAFE0001};
        return crucible::make_region(g_test.alloc, frame, ops_run,
                                     crucible::compute_recipe_hash(crucible::NumericalRecipe{}))
            .weaken();
    });
}

// A region whose image is past the bound of a load.  Each op has the most inputs and
// outputs of an op, and all ops share one run for each array.  So the region itself takes
// some megabytes.
static crucible::DagRef<crucible::RegionNode> make_oversized_region(::fixy::BumpArena<DagArena>& dag_arena) {
    return ::foundation::core::with_arena_frame(dag_arena, [](auto& frame) noexcept {
        constexpr std::uint32_t kOps = 14000;
        constexpr std::uint32_t kTensors = 64;
        crucible::TensorMeta meta{};
        meta.set_shape(::crucible::vector_tensor_shape(::crucible::tensor_dim(16)));
        const auto metas = frame.template array<crucible::TensorMeta>(g_test.alloc, kTensors, meta);
        const auto sources =
            frame.template array<crucible::StorageSource>(g_test.alloc, kTensors, crucible::StorageSource{});
        const auto slots = frame.template array<crucible::SlotId>(g_test.alloc, kTensors, crucible::SlotId{});
        auto ops_run = crucible::make_op_run(g_test.alloc, frame, kOps);
        for (std::uint32_t at = 0; at < kOps; ++at) {
            const auto op = crucible::hold_op(ops_run, at);
            op->schema_hash = crucible::SchemaHash{0xCAFE0002};
            crucible::TraceEntry::set_inputs(frame, op, metas, sources, slots);
            crucible::TraceEntry::set_outputs(frame, op, metas, sources, slots);
        }
        return crucible::make_region(g_test.alloc, frame, ops_run).weaken();
    });
}

// The commit of hash at step, an object that no store wrote.
[[nodiscard]] static crucible::Cipher::CommitResult
commit_hash(crucible::Cipher& cipher, crucible::Cipher::OpenView const& view, crucible::ContentHash hash, StepId step) {
    return cipher.record_event(store_ctx(), view, cipher.mint_test_stored_object(store_ctx(), hash), step);
}

// The hash of the object that cipher stores for payload, or the none hash when the store
// fails.
[[nodiscard]] static crucible::ContentHash store_hash(crucible::Cipher& cipher,
                                                      crucible::Cipher::ContentAddressedRegionPayload payload) {
    const crucible::StoreResult stored = cipher.store(store_ctx(), cipher.mint_open_view(store_ctx()), payload);
    return crucible::test::hash_of_stored(stored);
}

// Commits a head and requires that the commit happened.
static void commit_head(crucible::Cipher& cipher, crucible::Cipher::OpenView const& view, crucible::ContentHash hash,
                        StepId step) {
    const auto committed = commit_hash(cipher, view, hash, step);
    CRUCIBLE_TEST_ASSERT(kTest, committed.is_ok() && "record_event must commit when the writes pass");
}

// The window of the log of the tests at steps first, first + 1, ...,
// first + count - 1: one batch.
[[nodiscard]] static crucible::Cipher::SessionEventWindow session_batch(std::uint64_t first, std::size_t count) {
    return crucible::Cipher::SessionEventWindow{.first = ::fixy::session::StepId{first},
                                                .last = ::fixy::session::StepId{first + count - 1}};
}

// The events of a load, copied out of its restored log, and the parts of its account.
// A gapless load skipped no batch and read the whole index.
struct LoadedEvents {
    ::fixy::SegmentList<crucible::Cipher::SessionEvent> events{};
    std::size_t skipped_batches = 0;
    crucible::cipher::IndexRead index_read = crucible::cipher::IndexRead::whole;
};

[[nodiscard]] static LoadedEvents load_events(crucible::Cipher const& cipher, crucible::Cipher::OpenView const& view,
                                              ::fixy::session::SessionTagId session,
                                              ::fixy::session::StepId from_step = ::fixy::session::StepId{0}) {
    LoadedEvents loaded{};
    const auto take_events = [&loaded](::fixy::session::RestoredSessionEventLog const& log) {
        for (const crucible::Cipher::SessionEvent& event : log.events())
            loaded.events.append(g_test.alloc, event);
    };
    const crucible::cipher::SessionLoad result =
        cipher.load_session_events(store_ctx(), view, g_test.alloc, session, from_step);
    result.match([&take_events](crucible::cipher::GaplessSession const& whole) { take_events(whole.log()); },
                 [&take_events, &loaded](crucible::cipher::PartialSession const& partial) {
                     take_events(partial.log_with_gaps());
                     loaded.skipped_batches = partial.account().skipped_batches;
                     loaded.index_read = partial.account().index_read;
                 });
    return loaded;
}

// The step of the event at position of a list of loaded events.
[[nodiscard]] static std::uint64_t step_at(LoadedEvents const& loaded, std::size_t position) {
    return loaded.events.get(position).expect("the position is inside the list of loaded events")->step_id().raw();
}

// The hash of a batch that the store persists.  A refusal ends the test.
[[nodiscard]] static crucible::ContentHash persisted_hash(crucible::Cipher::PersistResult const& persisted) {
    return persisted.match([](crucible::ContentHash hash) { return hash; },
                           [](crucible::Cipher::PersistError const&) -> crucible::ContentHash {
                               ::fixy::fatal("the store refuses a batch that the test persists");
                           });
}

// The root of a store of the tests.
[[nodiscard]] static ::fixy::TextView root_of(crucible::Cipher const& cipher CRUCIBLE_LIFETIMEBOUND) {
    return cipher.root();
}
void root_of(crucible::Cipher const&&) = delete("a temporary store releases its root at the end of the statement");

// The directory of the root of cipher.
[[nodiscard]] static ::fixy::fs::DirectoryHandle root_directory_of(crucible::Cipher const& cipher) {
    return ::crucible::test::open_planned_root<::fixy::fs::directory_rights>(
               store_ctx(),
               ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(root_of(cipher)))
                   .expect("the sanitizer passes the root of the test"))
        .expect("the root of the test opens");
}

// The path of the directory of the events of session under the root:
// "session_events/<16 digits>/".
[[nodiscard]] static ::foundation::os::PathText<64> session_events_path(::fixy::session::SessionTagId session) {
    ::foundation::os::PathText<64> path{};
    path.append(::fixy::TextView{"session_events/"}).expect("the session path fits its text");
    path.append_hex<16>(session.raw()).expect("the session path fits its text");
    path.append('/').expect("the session path fits its text");
    return path;
}

// Writes bytes over the batch file of hash in the directory of session under
// the root of cipher.  No bytes empty the file, so that a read of the file
// gives LoadError::file_size.
static void overwrite_batch_file(crucible::Cipher const& cipher, ::fixy::session::SessionTagId session,
                                 crucible::ContentHash hash, ::fixy::View<std::byte const> bytes) {
    ::foundation::os::PathText<64> batch = session_events_path(session);
    batch.append_hex<16>(hash.raw()).expect("the batch path fits its text");
    batch.append(::fixy::TextView{".cfed"}).expect("the batch path fits its text");
    using WriteTruncate = ::fixy::atom::fs::mode<::fixy::fs::open_mode::WriteTruncate>;
    const ::fixy::fs::DirectoryHandle root = root_directory_of(cipher);
    const ::fixy::fs::FileOf<WriteTruncate> file =
        ::fixy::fs::mint_file_at<WriteTruncate>(store_ctx(), root.ref(), batch.c_text())
            .expect("the test opens the batch file to write it")
            .consume();
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::fs::write_full(store_ctx(), file.ref(), bytes).is_ok());
}

// Appends text to the index of the events of session under the root of
// cipher: each line as one frame, and a last part with no newline as a torn
// frame (test/cipher_log_text.h).
static void append_index_line(crucible::Cipher const& cipher, ::fixy::session::SessionTagId session,
                              ::fixy::TextView line) {
    ::foundation::os::PathText<64> index = session_events_path(session);
    index.append(::fixy::TextView{"index"}).expect("the index path fits its text");
    crucible::test::append_framed_text(store_ctx(), root_directory_of(cipher), index.c_text(), line);
}

// The region of a load that gives one.
static const crucible::RegionNode& region_of(crucible::Cipher::LoadResult const& loaded) {
    return *crucible::Cipher::LoadResult{loaded}.expect("the load gives a region").get();
}

// True when the load gives a region from the resident cache.
static bool is_cache_hit(crucible::Cipher::LoadResult const& loaded) {
    return loaded.match(
        [](crucible::Cipher::LoadedContentAddressedRegionPayload const& payload) noexcept {
            return payload.cache_hit();
        },
        [](crucible::LoadError) noexcept { return false; });
}

// The reason of a load that refuses.  A load that gives a region ends the
// test.
static crucible::LoadError reason_of(crucible::Cipher::LoadResult const& loaded) {
    return loaded.err().expect("the load refuses");
}

// Writes bytes to the file of the object of hash under the root of the
// store, as a writer of the store can, and makes the directory of the object
// when it is missing.  The test gives a hash that no store of the test
// stored, so the cache holds no bytes of it, and a load reads this file.
static void write_object_file(::fixy::TextView root, crucible::ContentHash hash, ::fixy::View<const std::byte> bytes) {
    const ::fixy::TestRunnerCtx ctx = store_ctx();
    const ::fixy::fs::DirectoryHandle root_dir =
        ::crucible::test::open_planned_root<::fixy::fs::directory_rights>(
            ctx, ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(root))
                     .expect("the root of a store is a sanitized path"))
            .expect("the root of the store opens");
    ::foundation::os::PathText<64> object{};
    object.append(::fixy::TextView{"objects/"}).expect("the object path fits its text");
    object.append_hex<2>(hash.raw() >> 56U).expect("the object path fits its text");
    static_cast<void>(::fixy::fs::make_directory_at(ctx, root_dir.ref(), object.c_text()).is_ok());
    object.append('/').expect("the object path fits its text");
    object.append_hex<14>(hash.raw()).expect("the object path fits its text");
    using WriteTruncate = ::fixy::atom::fs::mode<::fixy::fs::open_mode::WriteTruncate>;
    const bool is_written =
        ::fixy::fs::mint_file_at<WriteTruncate>(ctx, root_dir.ref(), object.c_text())
            .match(
                [&](::fixy::Linear<::fixy::fs::FileOf<WriteTruncate>> opened) {
                    const ::fixy::fs::FileOf<WriteTruncate> file = std::move(opened).consume();
                    return bytes.size() == 0 || ::fixy::fs::write_full(ctx, file.ref(), bytes).is_ok();
                },
                [](::foundation::os::Errno) { return false; });
    CRUCIBLE_TEST_ASSERT(kTest, is_written && "the test writes the file of the object");
}

// The store at the directory name under root.  The open makes the directory
// when it is missing, and the removal of root at the end of the test removes
// it.
[[nodiscard]] static crucible::Cipher open_cipher_under(::fixy::TextView root, ::fixy::TextView name) {
    ::foundation::os::PathText<crucible::Cipher::MAX_ROOT_PATH_BYTES> path{};
    path.append(root).expect("the root of the test fits its path");
    path.append('/').expect("the root of the test fits its path");
    path.append(name).expect("the root of the test fits its path");
    return crucible::test::open_cipher_at(store_ctx(), g_test.alloc, path.c_text().view())
        .expect("the test opens its store");
}

// Makes the store at the directory name under root, ends it, and gives the
// directory of its root.  So no store is open on the root after the call.
[[nodiscard]] static ::fixy::fs::DirectoryHandle make_store_under(::fixy::TextView root, ::fixy::TextView name) {
    const crucible::Cipher made = open_cipher_under(root, name);
    return root_directory_of(made);
}

// Writes text as the whole log of the store whose root directory is root_dir,
// as a writer of the store can: each line as one frame, and a last part with no
// newline as a torn frame (test/cipher_log_text.h).  root_dir is a
// DirectoryHandle or a TemporaryDirectory.
template <class Directory>
static void write_store_log(Directory const& root_dir, ::fixy::TextView text) {
    crucible::test::write_framed_text(store_ctx(), root_dir, "log", text);
}

// The path of the file beside the object of hash under the root of a store:
// "objects/<2 digits>/<14 digits>" and then suffix.
[[nodiscard]] static ::foundation::os::PathText<64> beside_object_path(crucible::ContentHash hash,
                                                                       ::fixy::TextView suffix) {
    ::foundation::os::PathText<64> path{};
    path.append(::fixy::TextView{"objects/"}).expect("the object path fits its text");
    path.append_hex<2>(hash.raw() >> 56U).expect("the object path fits its text");
    path.append('/').expect("the object path fits its text");
    path.append_hex<14>(hash.raw()).expect("the object path fits its text");
    path.append(suffix).expect("the object path fits its text");
    return path;
}

// Writes text to the file beside the object of hash, as another writer of the
// store can, and makes the directory of the object when it is missing.
static void write_beside_object(::fixy::TextView root, crucible::ContentHash hash, ::fixy::TextView suffix,
                                ::fixy::TextView text) {
    const ::fixy::TestRunnerCtx ctx = store_ctx();
    const ::fixy::fs::DirectoryHandle root_dir =
        ::crucible::test::open_planned_root<::fixy::fs::directory_rights>(
            ctx, ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(root))
                     .expect("the root of a store is a sanitized path"))
            .expect("the root of the store opens");
    ::foundation::os::PathText<64> shard{};
    shard.append(::fixy::TextView{"objects/"}).expect("the shard path fits its text");
    shard.append_hex<2>(hash.raw() >> 56U).expect("the shard path fits its text");
    static_cast<void>(::fixy::fs::make_directory_at(ctx, root_dir.ref(), shard.c_text()).is_ok());
    const ::foundation::os::PathText<64> path = beside_object_path(hash, suffix);
    using WriteTruncate = ::fixy::atom::fs::mode<::fixy::fs::open_mode::WriteTruncate>;
    const bool is_written = ::fixy::fs::mint_file_at<WriteTruncate>(ctx, root_dir.ref(), path.c_text())
                                .match(
                                    [&](::fixy::Linear<::fixy::fs::FileOf<WriteTruncate>> opened) {
                                        const ::fixy::fs::FileOf<WriteTruncate> file = std::move(opened).consume();
                                        return ::fixy::fs::write_full(ctx, file.ref(), text).is_ok();
                                    },
                                    [](::foundation::os::Errno) { return false; });
    CRUCIBLE_TEST_ASSERT(kTest, is_written && "the test writes the file beside the object");
}

// True when the file beside the object of hash holds the characters of text.
[[nodiscard]] static bool holds_beside_object(::fixy::TextView root, crucible::ContentHash hash,
                                              ::fixy::TextView suffix, ::fixy::TextView text) {
    const ::fixy::TestRunnerCtx ctx = store_ctx();
    const ::fixy::fs::DirectoryHandle root_dir =
        ::crucible::test::open_planned_root<::fixy::fs::directory_rights>(
            ctx, ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(root))
                     .expect("the root of a store is a sanitized path"))
            .expect("the root of the store opens");
    const ::foundation::os::PathText<64> path = beside_object_path(hash, suffix);
    ::fixy::GrowText read = ::fixy::mint_grow_text(4096);
    const bool is_read = ::fixy::fs::read_whole_at(ctx, g_test.alloc, root_dir.ref(), path.c_text(), read).is_ok();
    return is_read && read.with_view([text](::fixy::TextView held) noexcept { return held == text; });
}

// A new temporary directory of the test.  The end of the owner removes the
// directory with each entry below it.
[[nodiscard]] static ::fixy::fs::TemporaryDirectory make_temporary_directory() {
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(store_ctx(), ::fixy::fs::RootPlan{});
    return std::move(::fixy::fs::mint_temporary_directory(store_ctx(), roots.ref())
                         .expect("the test makes a temporary directory"))
        .consume();
}

// An object lives at objects/<first two hex digits>/<remaining digits>,
// so a directory never accumulates every object at one level.  True when
// the store of cipher holds the file of the object of hash.
[[nodiscard]] static bool holds_object_file(crucible::Cipher const& cipher, crucible::ContentHash hash) {
    const ::fixy::fs::DirectoryHandle root = root_directory_of(cipher);
    const ::foundation::os::PathText<64> path = beside_object_path(hash, ::fixy::TextView{});
    return ::fixy::fs::has_entry_at(store_ctx(), root.ref(), path.c_text()).value_or(false);
}

// Removes the file of the object of hash from the store of cipher.  A file
// that is gone already is no error.
static void remove_object_file(crucible::Cipher const& cipher, crucible::ContentHash hash) {
    const ::fixy::fs::DirectoryHandle root = root_directory_of(cipher);
    const ::foundation::os::PathText<64> path = beside_object_path(hash, ::fixy::TextView{});
    static_cast<void>(::fixy::fs::unlink_at(store_ctx(), root.ref(), path.c_text()).is_ok());
}

// The size in bytes of the file of the object of hash in the store of cipher.
[[nodiscard]] static std::int64_t object_file_size(crucible::Cipher const& cipher, crucible::ContentHash hash) {
    const ::fixy::fs::DirectoryHandle root = root_directory_of(cipher);
    const ::foundation::os::PathText<64> path = beside_object_path(hash, ::fixy::TextView{});
    using ReadOnly = ::fixy::atom::fs::mode<::fixy::fs::open_mode::ReadOnly>;
    const ::fixy::fs::FileOf<ReadOnly> file = ::fixy::fs::mint_file_at<ReadOnly>(store_ctx(), root.ref(), path.c_text())
                                                  .expect("the test opens the file of the object")
                                                  .consume();
    return ::fixy::fs::file_size(store_ctx(), file.ref()).expect("the size of the file of the object reads").raw();
}

// True when the first line of the file name under the root of cipher holds
// the characters of text, with no newline.
[[nodiscard]] static bool has_first_line(crucible::Cipher const& cipher, ::fixy::CText name, ::fixy::TextView text) {
    const ::fixy::fs::DirectoryHandle root = root_directory_of(cipher);
    ::fixy::GrowText read = ::fixy::mint_grow_text(4096);
    const bool is_read = ::fixy::fs::read_whole_at(store_ctx(), g_test.alloc, root.ref(), name, read).is_ok();
    return is_read && read.with_view([text](::fixy::TextView held) noexcept {
        const std::size_t end = ::fixy::find(held, '\n').value_or(held.size());
        return held.window(0, end).expect("the first line is inside the file") == text;
    });
}

// The third field of the last line of the log, the place of the last
// commit.  Complexity: linear in the size of the log.
static std::uint64_t last_log_order(crucible::Cipher const& cipher) {
    const ::fixy::fs::DirectoryHandle root = root_directory_of(cipher);
    const ::fixy::HeapText log = crucible::test::read_framed_text(store_ctx(), root, "log", 1U << 20U);
    return [](::fixy::TextView text) noexcept {
        ::fixy::TextView last{};
        ::fixy::TextView rest = text;
        while (rest.size() > 0) {
            const std::size_t end = ::fixy::find(rest, '\n').value_or(rest.size());
            const ::fixy::TextView line = rest.window(0, end).expect("the line is inside the log");
            if (line.size() > 0) last = line;
            const std::size_t next = end < rest.size() ? end + 1 : end;
            rest = rest.window(next, rest.size() - next).expect("the rest of the log is inside the log");
        }
        // The search for the second comma starts after the first comma, or
        // at the start of the line when the line holds no comma.
        const std::size_t after_first = ::fixy::find(last, ',').match(
            [](std::size_t first) noexcept { return first + 1; }, [] noexcept { return std::size_t{0}; });
        const ::fixy::TextView tail =
            last.window(after_first, last.size() - after_first).expect("the tail is inside the line");
        const ::fixy::Option<std::size_t> second_comma = ::fixy::find(tail, ',');
        CRUCIBLE_TEST_ASSERT(kTest, second_comma.is_some());
        const std::size_t field_start = after_first + ::fixy::Option<std::size_t>{second_comma}.value_or(0) + 1;
        const ::fixy::TextView field =
            last.window(field_start, last.size() - field_start).expect("the field is inside the line");
        ::fixy::Result<std::uint64_t, ::fixy::ParseError> order = ::fixy::parse<std::uint64_t>(field);
        CRUCIBLE_TEST_ASSERT(kTest, order.is_ok());
        return std::move(order).value_or(0);
    }(log.view());
}

// True when a commit gives the error error.
[[nodiscard]] static bool is_commit_error(crucible::Cipher::CommitResult const& committed,
                                          crucible::Cipher::CommitError error) {
    return committed.err().is_some_and(
        [error](crucible::Cipher::CommitError given) noexcept { return given == error; });
}

static_assert(
    ::fixy::session::ContentAddressedType<typename crucible::Cipher::ContentAddressedRegionPayload::payload_type>);
static_assert(::fixy::session::ContentAddressedType<
              typename crucible::Cipher::LoadedContentAddressedRegionPayload::payload_type>);
// The marker names a region and holds none of its bytes, so the payload
// order keeps a region and its marker apart.
static_assert(!::fixy::session::is_payload_subsort_v<
              crucible::RegionNode, typename crucible::Cipher::ContentAddressedRegionPayload::payload_type>);
static_assert(sizeof(crucible::Cipher::ContentAddressedRegionPayload) == sizeof(const crucible::RegionNode*));

// A load result that holds a region comes only from the store, because its
// cache flag is a claim about where the bytes came from.  A payload comes
// only from content_addressed_payload.
static_assert(!std::is_constructible_v<crucible::Cipher::LoadedContentAddressedRegionPayload,
                                       crucible::DagRef<crucible::RegionNode>, bool>);
static_assert(!std::is_constructible_v<crucible::Cipher::LoadedContentAddressedRegionPayload, ::fixy::NoValue>,
              "a loaded value holds a region: a refused load gives the LoadError of its Result");
static_assert(!std::is_constructible_v<crucible::Cipher::LoadedContentAddressedRegionPayload, std::nullptr_t>,
              "no pointer converts to a loaded value");
static_assert(!std::is_constructible_v<crucible::Cipher::ContentAddressedRegionPayload,
                                       crucible::Cipher::ContentAddressedRegionPayload::Value>);
static_assert(!std::is_constructible_v<crucible::Cipher::ContentAddressedRegionPayload, const crucible::RegionNode*>);
static_assert(!std::is_default_constructible_v<crucible::Cipher::ContentAddressedRegionPayload>);
static_assert(sizeof(crucible::Cipher::LoadedContentAddressedRegionPayload::Value) == sizeof(crucible::RegionNode*),
              "the value of a load is a Ref, which holds one pointer");

// A store whose log holds the commits of the steps 1 to 10, and later opens of
// the store.  A commit at a step below the last commit is an error of the
// commit, and the process goes on.  A commit at the last step and after it
// passes.  Each commit runs in a child that opens the store, so a commit that
// ends its process shows as a child that does not exit with 0.  Each store of
// this test and of the tests below is a directory under root.
static void test_commit_below_the_last_step(::fixy::TextView root) {
    {
        auto first_run = open_cipher_under(root, ::fixy::TextView{"steps"});
        auto first_ov = first_run.mint_open_view(store_ctx());
        for (std::uint64_t step = 1; step <= 10; ++step) {
            commit_head(first_run, first_ov, crucible::ContentHash{0x5700000000000000ULL + step}, StepId{step});
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, open_cipher_under(root, ::fixy::TextView{"steps"})
                                        .last_committed_step()
                                        .is_some_and([](::fixy::session::StepId step) { return step.raw() == 10; })
                                    && "the open gives the step of the last commit of the log");
    const ::fixy::TestRunnerCtx child_ctx = store_ctx();
    const auto commit_in_child = [root, &child_ctx](std::uint64_t step, bool is_refusal_expected) {
        return ::fixy::process::wait(::fixy::process::spawn_child(
                                         child_ctx,
                                         [root, &child_ctx, step, is_refusal_expected] noexcept {
                                             auto run = open_cipher_under(root, ::fixy::TextView{"steps"});
                                             const bool is_refused =
                                                 commit_hash(run, run.mint_open_view(child_ctx),
                                                             crucible::ContentHash{0x5800000000000000ULL + step},
                                                             StepId{step})
                                                     .is_err();
                                             if (is_refused != is_refusal_expected) {
                                                 ::fixy::fatal("the commit gave another result than the test expects");
                                             }
                                         })
                                         .expect("the test starts a child"))
            .expect("the test waits for its child");
    };
    CRUCIBLE_TEST_ASSERT(kTest, commit_in_child(1, true).is_exit_with(0)
                                    && "a commit below the last step is an error, not the end of the process");
    CRUCIBLE_TEST_ASSERT(kTest, commit_in_child(9, true).is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(kTest, commit_in_child(10, false).is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(kTest, commit_in_child(11, false).is_exit_with(0));

    // The refusals in this process give their errors, and they take no place:
    // the commit after them takes the place after the last commit of the
    // children.
    using crucible::Cipher;
    auto second_run = open_cipher_under(root, ::fixy::TextView{"steps"});
    auto second_ov = second_run.mint_open_view(store_ctx());
    CRUCIBLE_TEST_ASSERT(kTest, is_commit_error(commit_hash(second_run, second_ov,
                                                            crucible::ContentHash{0x5800000000000001ULL}, StepId{1}),
                                                Cipher::CommitError::step_order));
    CRUCIBLE_TEST_ASSERT(
        kTest, is_commit_error(commit_hash(second_run, second_ov, crucible::ContentHash{0x5800000000000002ULL},
                                           StepId{Cipher::MAX_COMMIT_STEP + 1}),
                               Cipher::CommitError::step_above_limit));
    commit_head(second_run, second_ov, crucible::ContentHash{0x5800000000000003ULL}, StepId{11});
    CRUCIBLE_TEST_ASSERT(kTest, second_run.head() == crucible::ContentHash{0x5800000000000003ULL});
    CRUCIBLE_TEST_ASSERT(kTest, second_run.last_committed_step().is_some_and(
                                    [](::fixy::session::StepId step) { return step.raw() == 11; }));
    const ::fixy::HeapText log = crucible::test::read_framed_text(store_ctx(), root_directory_of(second_run), "log",
                                                                  crucible::Cipher::MAX_OBJECT_BYTES);
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::ends_with(log.view(), ::fixy::TextView{"10,580000000000000a,11\n"
                                                                               "11,580000000000000b,12\n"
                                                                               "11,5800000000000003,13\n"})
                                    && "a refused commit takes no place of the count");
}

// A log whose last line holds the step 2^64 - 1.  The line is corrupt, so the
// open skips it, and a commit after the step of the line before it passes.
// The old store took the line, and each later commit ended its process.  A
// line at MAX_COMMIT_STEP is a sound commit, and a commit below it gives
// step_order.
static void test_step_above_the_ceiling_is_corrupt(::fixy::TextView root) {
    write_store_log(make_store_under(root, ::fixy::TextView{"high_step"}),
                    ::fixy::TextView{"5,5900000000000001,1\n18446744073709551615,5900000000000002,2\n"});
    {
        const crucible::Cipher cipher = open_cipher_under(root, ::fixy::TextView{"high_step"});
        CRUCIBLE_TEST_ASSERT(kTest, cipher.last_committed_step().is_some_and(
                                        [](::fixy::session::StepId step) { return step.raw() == 5; }));
        CRUCIBLE_TEST_ASSERT(kTest, cipher.head() == crucible::ContentHash{0x5900000000000001ULL}
                                        && "the line of the step 2^64 - 1 is no commit");
    }
    const ::fixy::TestRunnerCtx child_ctx = store_ctx();
    const ::fixy::process::ChildReport report =
        ::fixy::process::wait(
            ::fixy::process::spawn_child(child_ctx,
                                         [root, &child_ctx] noexcept {
                                             auto cipher = open_cipher_under(root, ::fixy::TextView{"high_step"});
                                             if (commit_hash(cipher, cipher.mint_open_view(child_ctx),
                                                             crucible::ContentHash{0x5900000000000003ULL}, StepId{6})
                                                     .is_err()) {
                                                 ::fixy::fatal("a commit after the last sound step fails");
                                             }
                                         })
                .expect("the test starts a child"))
            .expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0) && "a corrupt step of the log ends no later commit");

    write_store_log(make_store_under(root, ::fixy::TextView{"ceiling_step"}),
                    ::fixy::TextView{"4611686018427387903,5900000000000004,1\n"});
    auto at_ceiling = open_cipher_under(root, ::fixy::TextView{"ceiling_step"});
    auto at_ceiling_ov = at_ceiling.mint_open_view(store_ctx());
    CRUCIBLE_TEST_ASSERT(kTest, at_ceiling.last_committed_step().is_some_and([](::fixy::session::StepId step) {
        return step.raw() == crucible::Cipher::MAX_COMMIT_STEP;
    }) && "a line at the ceiling is a commit");
    CRUCIBLE_TEST_ASSERT(kTest, is_commit_error(commit_hash(at_ceiling, at_ceiling_ov,
                                                            crucible::ContentHash{0x5900000000000005ULL}, StepId{1}),
                                                crucible::Cipher::CommitError::step_order));
    commit_head(at_ceiling, at_ceiling_ov, crucible::ContentHash{0x5900000000000006ULL},
                StepId{crucible::Cipher::MAX_COMMIT_STEP});
}

// A crash in the middle of an append leaves a torn last frame.  The next
// commit cuts the torn frame and appends after the last whole frame, so a
// reopen finds the commit.  The store of the text log wrote the commit after
// the torn bytes, and the two joined into one line.  A torn record of other
// characters made a line that does not parse, and the commit was lost.  A
// torn record of digits only made the commit at step 3 a line of the step 13.
static void test_commit_after_a_torn_record(::fixy::TextView root) {
    write_store_log(make_store_under(root, ::fixy::TextView{"torn_log"}),
                    ::fixy::TextView{"1,5b00000000000001,1\n0,01234"});
    {
        auto cipher = open_cipher_under(root, ::fixy::TextView{"torn_log"});
        auto ov = cipher.mint_open_view(store_ctx());
        CRUCIBLE_TEST_ASSERT(kTest, cipher.head() == crucible::ContentHash{0x5b00000000000001ULL});
        commit_head(cipher, ov, crucible::ContentHash{0x5b00000000000002ULL}, StepId{2});
    }
    const crucible::Cipher torn_reopened = open_cipher_under(root, ::fixy::TextView{"torn_log"});
    CRUCIBLE_TEST_ASSERT(kTest, torn_reopened.head() == crucible::ContentHash{0x5b00000000000002ULL}
                                    && "the commit after a torn record loads at the reopen");

    write_store_log(make_store_under(root, ::fixy::TextView{"torn_digit"}),
                    ::fixy::TextView{"1,5b00000000000003,1\n1"});
    {
        auto cipher = open_cipher_under(root, ::fixy::TextView{"torn_digit"});
        auto ov = cipher.mint_open_view(store_ctx());
        commit_head(cipher, ov, crucible::ContentHash{0x5b00000000000004ULL}, StepId{3});
    }
    auto digit_reopened = open_cipher_under(root, ::fixy::TextView{"torn_digit"});
    auto digit_ov = digit_reopened.mint_open_view(store_ctx());
    CRUCIBLE_TEST_ASSERT(kTest, digit_reopened.hash_at_step(digit_ov, StepId{5})
                                        == crucible::ContentHash{0x5b00000000000004ULL}
                                    && "the commit after a torn digit keeps its step 3");
}

// The bytes of the log under the root dir of a store, at most 256 of them.
[[nodiscard]] static ::fixy::FixedList<std::byte, 256> log_bytes_of(::fixy::fs::DirectoryHandle const& dir) {
    using ReadFile = ::fixy::fs::FileOf<::fixy::fs::read_only>;
    const ReadFile file = ::fixy::fs::mint_file_at<::fixy::fs::read_only>(store_ctx(), dir.ref(), "log")
                              .expect("the test opens the log of the store")
                              .consume();
    const auto [count, buffer] = ::fixy::build_fixed_array<std::byte, 256>([&file](auto run) noexcept {
        return ::fixy::fs::read_full(store_ctx(), file.ref(), std::move(run)).value_or(0);
    });
    ::fixy::FixedList<std::byte, 256> bytes{};
    for (const std::byte byte : buffer.view().window(0, count).expect("the read fills its buffer")) {
        static_cast<void>(bytes.append(byte).expect("the bytes fit their list"));
    }
    return bytes;
}

// A writer that ends in the middle of the append of a commit leaves a torn
// last frame.  The child writes the first half of the frame of a commit of
// another store to the log, and ends.  The reopen keeps the head of the commit
// before it, and the next commit loads at a second reopen.
static void test_commit_after_a_writer_that_ends(::fixy::TextView root) {
    auto source = open_cipher_under(root, ::fixy::TextView{"frame_source"});
    auto source_ov = source.mint_open_view(store_ctx());
    commit_head(source, source_ov, crucible::ContentHash{0x5c00000000000009ULL}, StepId{9});
    const ::fixy::FixedList<std::byte, 256> source_log = log_bytes_of(root_directory_of(source));
    const std::size_t header_bytes = ::fixy::fs::kFramedLogHeaderBytes;
    const std::size_t half = (source_log.size() - header_bytes) / 2;
    {
        auto cipher = open_cipher_under(root, ::fixy::TextView{"ended_writer"});
        auto ov = cipher.mint_open_view(store_ctx());
        commit_head(cipher, ov, crucible::ContentHash{0x5c00000000000001ULL}, StepId{1});
        const ::fixy::fs::DirectoryHandle dir = root_directory_of(cipher);
        ::fixy::check::expect_dies(
            kTest,
            [&dir, &source_log, header_bytes, half] noexcept {
                using WriteAppend = ::fixy::atom::fs::mode<::fixy::fs::open_mode::WriteAppend>;
                const ::fixy::fs::FileOf<WriteAppend> file =
                    ::fixy::fs::mint_file_at<WriteAppend>(store_ctx(), dir.ref(), "log")
                        .expect("the writer opens the log")
                        .consume();
                static_cast<void>(
                    ::fixy::fs::write_full(
                        store_ctx(), file.ref(),
                        source_log.view().window(header_bytes, half).expect("the log holds the half of its frame"))
                        .is_ok());
                ::fixy::fatal("the writer ends in the middle of a frame");
            },
            ::fixy::TextView{"the writer ends in the middle of a frame"});
    }
    {
        auto cipher = open_cipher_under(root, ::fixy::TextView{"ended_writer"});
        auto ov = cipher.mint_open_view(store_ctx());
        CRUCIBLE_TEST_ASSERT(kTest, cipher.head() == crucible::ContentHash{0x5c00000000000001ULL}
                                        && "the half frame of an ended writer is no commit");
        commit_head(cipher, ov, crucible::ContentHash{0x5c00000000000002ULL}, StepId{2});
    }
    const crucible::Cipher reopened = open_cipher_under(root, ::fixy::TextView{"ended_writer"});
    CRUCIBLE_TEST_ASSERT(kTest, reopened.head() == crucible::ContentHash{0x5c00000000000002ULL}
                                    && "the commit after the half frame of an ended writer loads");
}

// Replaces the log under the root dir of a store with bytes.
static void replace_log(::fixy::fs::DirectoryHandle const& dir, ::fixy::View<std::byte const> bytes) {
    const ::foundation::os::RootSet roots = ::fixy::fs::mint_test_root_set(store_ctx(), ::fixy::fs::RootPlan{});
    const ::fixy::fs::ProcRoot proc =
        ::fixy::fs::open_proc_root(store_ctx(), roots.ref()).expect("the set of the test holds the proc root");
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::fs::replace_file_at<::fixy::fs::atomicity::Rename>(store_ctx(), proc.ref(),
                                                                                           dir.ref(), "log", bytes)
                                    .is_ok());
}

// True when the open of the store at the directory name under root refuses
// with reason.
[[nodiscard]] static bool is_open_refused(::fixy::TextView root, ::fixy::TextView name,
                                          crucible::Cipher::OpenError reason) {
    ::foundation::os::PathText<crucible::Cipher::MAX_ROOT_PATH_BYTES> path{};
    path.append(root).expect("the root of the test fits its path");
    path.append('/').expect("the root of the test fits its path");
    path.append(name).expect("the root of the test fits its path");
    return crucible::test::open_cipher_at(store_ctx(), g_test.alloc, path.c_text().view())
        .is_err_and([reason](crucible::Cipher::OpenRefusal const& given) noexcept { return given.reason() == reason; });
}

// A log of the text form, which the store wrote before the framed form,
// refuses the open with log_not_framed.  A log whose middle record fails its
// checksum refuses the open with log_damaged.  The open changes no byte of
// either log.
static void test_log_of_another_form_refuses_the_open(::fixy::TextView root) {
    const ::fixy::fs::DirectoryHandle text_dir = make_store_under(root, ::fixy::TextView{"text_log"});
    const ::fixy::TextView text_log{"1,5d00000000000001,1\n"};
    ::fixy::FixedList<std::byte, 256> text_bytes{};
    for (const char character : text_log) {
        static_cast<void>(
            text_bytes.append(::fixy::bit_cast<std::byte>(character)).expect("the text log fits its list"));
    }
    replace_log(text_dir, text_bytes.view());
    CRUCIBLE_TEST_ASSERT(
        kTest, is_open_refused(root, ::fixy::TextView{"text_log"}, crucible::Cipher::OpenError::log_not_framed));
    const ::fixy::FixedList<std::byte, 256> text_kept = log_bytes_of(text_dir);
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(text_kept.view(), text_bytes.view()) && "the open keeps the text log");

    const ::fixy::fs::DirectoryHandle damaged_dir = make_store_under(root, ::fixy::TextView{"damaged_log"});
    crucible::test::write_framed_text(store_ctx(), damaged_dir, "log",
                                      ::fixy::TextView{"1,5d00000000000002,1\n2,5d00000000000003,2\n"
                                                       "3,5d00000000000004,3\n"});
    // The first frame starts after the header, and its first character
    // follows its length word.
    const std::size_t flipped = ::fixy::fs::kFramedLogHeaderBytes + 4;
    ::fixy::FixedList<std::byte, 256> damaged_bytes{};
    std::size_t position = 0;
    const ::fixy::FixedList<std::byte, 256> whole_bytes = log_bytes_of(damaged_dir);
    for (const std::byte byte : whole_bytes.view()) {
        static_cast<void>(
            damaged_bytes.append(position == flipped ? std::byte{'7'} : byte).expect("the log fits its list"));
        ++position;
    }
    replace_log(damaged_dir, damaged_bytes.view());
    CRUCIBLE_TEST_ASSERT(
        kTest, is_open_refused(root, ::fixy::TextView{"damaged_log"}, crucible::Cipher::OpenError::log_damaged));
    const ::fixy::FixedList<std::byte, 256> damaged_kept = log_bytes_of(damaged_dir);
    CRUCIBLE_TEST_ASSERT(kTest,
                         ::fixy::equal(damaged_kept.view(), damaged_bytes.view()) && "the open keeps the damaged log");
}

// Another writer holds the temporary file <leaf>.tmp of an object.  A store of
// the object writes a temporary file of its own, and it leaves the file of the
// other writer as it is.  The old store opened <leaf>.tmp with O_TRUNC, cut
// the bytes of the other writer and renamed that file onto the object.  A
// sound object of a hash with other bytes, here the image of another variant,
// stays as it is, and the store reports it durable.
static void test_store_leaves_the_file_of_another_writer(::fixy::TextView root) {
    ::fixy::BumpArena<DagArena> writers_dag = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::RegionNode& writer_region = *make_test_region(writers_dag, 0x61);
    const crucible::ContentHash writer_hash = writer_region.content_hash;
    {
        auto cipher = open_cipher_under(root, ::fixy::TextView{"writers"});
        write_beside_object(root_of(cipher), writer_hash, ::fixy::TextView{".tmp"}, ::fixy::TextView{"another writer"});
        CRUCIBLE_TEST_ASSERT(kTest, store_hash(cipher, crucible::Cipher::content_addressed(::fixy::to(writer_region)))
                                        == writer_hash);
        CRUCIBLE_TEST_ASSERT(kTest, holds_beside_object(root_of(cipher), writer_hash, ::fixy::TextView{".tmp"},
                                                        ::fixy::TextView{"another writer"})
                                        && "the store leaves the temporary file of another writer");
    }
    {
        const crucible::Cipher fresh = open_cipher_under(root, ::fixy::TextView{"writers"});
        const auto fresh_ov = fresh.mint_open_view(store_ctx());
        ::fixy::BumpArena<DagArena> fresh_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
        const auto loaded = fresh.load_content_addressed(store_ctx(), fresh_ov, g_test.alloc, writer_hash, fresh_arena);
        CRUCIBLE_TEST_ASSERT(kTest, loaded.is_ok() && !is_cache_hit(loaded) && "the stored object loads from the disk");
    }

    crucible::RegionNode& variant = *make_test_region(writers_dag, 0x62);
    variant.variant_id.advance(7);
    auto const& variant_read = variant;
    auto [variant_bytes, variant_image] = ::fixy::with_mut(
        ::fixy::mint_heap_array(g_test.alloc, ::fixy::HeapCount<std::byte>::constant<4096>(), std::byte{0}),
        [&variant_read](auto run) noexcept {
            return crucible::serialize_region(::fixy::to(variant_read), std::move(run));
        });
    CRUCIBLE_TEST_ASSERT(kTest, variant_bytes > 0);
    const crucible::RegionNode& plain = *make_test_region(writers_dag, 0x62);
    CRUCIBLE_TEST_ASSERT(kTest, plain.content_hash == variant.content_hash);
    {
        auto cipher = open_cipher_under(root, ::fixy::TextView{"writers"});
        write_object_file(root_of(cipher), variant.content_hash,
                          variant_image.view().window(0, variant_bytes).expect("the writer writes inside its image"));
        CRUCIBLE_TEST_ASSERT(kTest, store_hash(cipher, crucible::Cipher::content_addressed(::fixy::to(plain)))
                                        == plain.content_hash);
    }
    const crucible::Cipher fresh = open_cipher_under(root, ::fixy::TextView{"writers"});
    const auto fresh_ov = fresh.mint_open_view(store_ctx());
    ::fixy::BumpArena<DagArena> fresh_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const auto loaded =
        fresh.load_content_addressed(store_ctx(), fresh_ov, g_test.alloc, plain.content_hash, fresh_arena);
    CRUCIBLE_TEST_ASSERT(kTest, loaded.is_ok() && region_of(loaded).variant_id.get() == 7
                                    && "a store keeps a sound object of its hash");
}

// A child process removes the object of a region again and again, while the
// store writes it again and again.  Each store gives the hash for each order of
// the steps of the two, and the object loads after the child ended.
// check_two_writers_at_one_time of test/fixy/test_os_durable_file.cpp holds two
// processes that write one entry at the same time.
static void test_store_beside_a_process_that_removes_the_object(::fixy::TextView root) {
    ::fixy::BumpArena<DagArena> object_dag = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::RegionNode& removed_region = *make_test_region(object_dag, 0x63);
    const ::foundation::os::PathText<64> object = beside_object_path(removed_region.content_hash, ::fixy::TextView{});
    const ::fixy::TestRunnerCtx child_ctx = store_ctx();
    {
        auto cipher = open_cipher_under(root, ::fixy::TextView{"removed_object"});
        auto ov = cipher.mint_open_view(store_ctx());
        const ::fixy::fs::DirectoryHandle store_root = root_directory_of(cipher);
        const ::fixy::process::ProcessId owner = ::fixy::process::current_process(child_ctx);
        const auto remove_again_and_again = [&child_ctx, &store_root, &object, owner] noexcept {
            while (!::fixy::fs::has_entry_at(child_ctx, store_root.ref(), "end").value_or(false)
                   && ::fixy::process::probe_process(child_ctx, owner) != ::fixy::process::ProcessState::gone) {
                static_cast<void>(::fixy::fs::unlink_at(child_ctx, store_root.ref(), object.c_text()).is_ok());
            }
        };
        ::fixy::process::Child remover =
            ::fixy::process::spawn_child(child_ctx, remove_again_and_again).expect("the test starts a child");
        bool is_each_stored = true;
        for (std::size_t round = 0; round < 80; ++round) {
            is_each_stored = store_hash(cipher, crucible::Cipher::content_addressed(::fixy::to(removed_region)))
                              == removed_region.content_hash
                          && is_each_stored;
        }
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::fs::make_directory_at(store_ctx(), store_root.ref(), "end").is_ok());
        CRUCIBLE_TEST_ASSERT(
            kTest, ::fixy::process::wait(std::move(remover)).expect("the test waits for its child").is_exit_with(0));
        CRUCIBLE_TEST_ASSERT(kTest, is_each_stored && "a store beside a remove of its object gives the hash");
        CRUCIBLE_TEST_ASSERT(kTest, store_hash(cipher, crucible::Cipher::content_addressed(::fixy::to(removed_region)))
                                        == removed_region.content_hash);
    }
    const crucible::Cipher fresh = open_cipher_under(root, ::fixy::TextView{"removed_object"});
    const auto fresh_ov = fresh.mint_open_view(store_ctx());
    ::fixy::BumpArena<DagArena> fresh_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    CRUCIBLE_TEST_ASSERT(kTest, fresh.load_content_addressed(store_ctx(), fresh_ov, g_test.alloc,
                                                             removed_region.content_hash, fresh_arena)
                                        .is_ok()
                                    && "the object loads after the process that removes it ended");
}

// A torn last frame of a session-event index, and a persist of a second batch
// after it.  The persist cuts the torn frame, so the load gives the events of
// the two batches.  The index of the text form joined the line of the second
// batch to the torn line, and the load skipped the second batch.
static void test_batch_after_a_torn_index_line(::fixy::TextView root) {
    ::fixy::session::PersistedSessionEventLog ticks{cipher_session_log::kSession};
    cipher_session_log::record_test_ticks(ticks);
    auto cipher = open_cipher_under(root, ::fixy::TextView{"torn_index"});
    auto ov = cipher.mint_open_view(store_ctx());
    const auto first_batch = session_batch(10, 5);
    const auto second_batch = session_batch(15, 5);
    CRUCIBLE_TEST_ASSERT(kTest,
                         cipher.persist_session_events(store_ctx(), ov, g_test.alloc, ticks, first_batch).is_ok());
    const ::fixy::session::SessionTagId session = cipher_session_log::kSession;
    append_index_line(cipher, session, ::fixy::TextView{"15,1"});
    CRUCIBLE_TEST_ASSERT(kTest,
                         cipher.persist_session_events(store_ctx(), ov, g_test.alloc, ticks, second_batch).is_ok());
    const auto loaded = load_events(cipher, ov, session);
    CRUCIBLE_TEST_ASSERT(kTest, loaded.events.size() == 10 && loaded.skipped_batches == 0
                                    && "the batch after a torn index line loads");
    CRUCIBLE_TEST_ASSERT(kTest, step_at(loaded, 0) == 10 && step_at(loaded, 9) == 19);
}

// True when the first temporary file of a write of the object of hash is in
// the store of cipher.
[[nodiscard]] static bool holds_object_temporary(crucible::Cipher const& cipher, crucible::ContentHash hash) {
    const ::fixy::fs::DirectoryHandle root = root_directory_of(cipher);
    const ::foundation::os::PathText<64> path = beside_object_path(hash, ::fixy::TextView{".tmp-00"});
    return ::fixy::fs::has_entry_at(store_ctx(), root.ref(), path.c_text()).value_or(true);
}

// A store of a new object keeps an object at its name with the keep commit.  On a
// file system with neither O_TMPFILE nor RENAME_NOREPLACE, such as NFS, the object is
// written and loads from the disk, and no temporary file stays.  A device error of
// the keep commit is a failure: the store reports it, no temporary file stays, and
// the object of the store before it still loads.
static void test_keep_rename_faults_of_a_new_object(::fixy::TextView root) {
    ::fixy::BumpArena<DagArena> fault_dag = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::RegionNode& written_region = *make_test_region(fault_dag, 0x71);
    const crucible::RegionNode& failed_region = *make_test_region(fault_dag, 0x72);
    {
        auto cipher = open_cipher_under(root, ::fixy::TextView{"rename_fault"});
        auto ov = cipher.mint_open_view(store_ctx());
        {
            // The object is the first write of this owner on such a file system, so its
            // store also removes the file that an earlier owner left.
            using NewFile = ::fixy::atom::fs::mode<::fixy::fs::open_mode::WriteExclusive>;
            const ::fixy::fs::DirectoryHandle dir = root_directory_of(cipher);
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::fs::mint_file_at<NewFile>(store_ctx(), dir.ref(), ".durable-left")
                                            .expect("the test makes a left file")
                                            .consume()
                                            .is_open());
            const ::fixy::fs::PlainFileSystemScope plain = ::fixy::fs::PlainFileSystemScope::arm(kTest);
            CRUCIBLE_TEST_ASSERT(kTest,
                                 store_hash(cipher, crucible::Cipher::content_addressed(::fixy::to(written_region)))
                                         == written_region.content_hash
                                     && "a store writes its object on a plain file system");
            CRUCIBLE_TEST_ASSERT(kTest,
                                 !::fixy::fs::has_entry_at(store_ctx(), dir.ref(), ".durable-left").value_or(true));
        }
        CRUCIBLE_TEST_ASSERT(kTest, !holds_object_temporary(cipher, written_region.content_hash));
        {
            const ::fixy::fs::PlainFileSystemScope plain =
                ::fixy::fs::PlainFileSystemScope::arm(kTest, ::fixy::fs::PlainLinks::absent);
            CRUCIBLE_TEST_ASSERT(
                kTest, is_store_error(cipher.store(store_ctx(), ov,
                                                   crucible::Cipher::content_addressed(::fixy::to(failed_region))),
                                      crucible::StoreError::no_keep_commit)
                           && "a store tells that its file system has no call that keeps an object");
        }
        {
            const ::fixy::fs::RenameFaultScope fault =
                ::fixy::fs::RenameFaultScope::arm(kTest, ::fixy::fs::RenameFailure::device_error);
            CRUCIBLE_TEST_ASSERT(
                kTest, is_store_error(cipher.store(store_ctx(), ov,
                                                   crucible::Cipher::content_addressed(::fixy::to(failed_region))),
                                      crucible::StoreError::write_failed)
                           && "a store reports a device error of the keep commit");
        }
        {
            // A refused link gives the errno of a file system with no keep call, and it
            // is no reason to put the store on another file system.
            const ::fixy::fs::RenameFaultScope fault =
                ::fixy::fs::RenameFaultScope::arm(kTest, ::fixy::fs::RenameFailure::call_refused);
            CRUCIBLE_TEST_ASSERT(
                kTest, is_store_error(cipher.store(store_ctx(), ov,
                                                   crucible::Cipher::content_addressed(::fixy::to(failed_region))),
                                      crucible::StoreError::write_failed)
                           && "only a refused keep gives no_keep_commit");
        }
        CRUCIBLE_TEST_ASSERT(kTest, !holds_object_file(cipher, failed_region.content_hash));
        CRUCIBLE_TEST_ASSERT(kTest, !holds_object_temporary(cipher, failed_region.content_hash));
    }

    const crucible::Cipher fresh = open_cipher_under(root, ::fixy::TextView{"rename_fault"});
    const auto fresh_ov = fresh.mint_open_view(store_ctx());
    ::fixy::BumpArena<DagArena> fresh_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const auto loaded =
        fresh.load_content_addressed(store_ctx(), fresh_ov, g_test.alloc, written_region.content_hash, fresh_arena);
    CRUCIBLE_TEST_ASSERT(kTest,
                         loaded.is_ok() && !is_cache_hit(loaded) && "the object after einval loads from the disk");
}

// A store refuses a region whose object no load takes, for the hash of a recipe and for an
// image past the bound of a load.  It writes no object, so no commit can name one.  The
// check of the size refuses a count of ops past the bound of a load too.
static void test_store_refuses_a_region_that_no_load_takes(::fixy::TextView root) {
    ::fixy::BumpArena<DagArena> refused_dag = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 23});
    auto cipher = open_cipher_under(root, ::fixy::TextView{"unloadable"});
    auto ov = cipher.mint_open_view(store_ctx());

    const crucible::RegionNode& of_recipe = *make_recipe_region(refused_dag);
    CRUCIBLE_TEST_ASSERT(
        kTest, is_store_error(cipher.store(store_ctx(), ov, crucible::Cipher::content_addressed(::fixy::to(of_recipe))),
                              crucible::StoreError::unloadable_hash));
    CRUCIBLE_TEST_ASSERT(kTest, !holds_object_file(cipher, of_recipe.content_hash));

    const crucible::RegionNode& oversized = *make_oversized_region(refused_dag);
    CRUCIBLE_TEST_ASSERT(kTest, crucible::region_image_size(oversized).raw() > crucible::Cipher::MAX_OBJECT_BYTES);
    CRUCIBLE_TEST_ASSERT(
        kTest, is_store_error(cipher.store(store_ctx(), ov, crucible::Cipher::content_addressed(::fixy::to(oversized))),
                              crucible::StoreError::unloadable_size));
    CRUCIBLE_TEST_ASSERT(kTest, !holds_object_file(cipher, oversized.content_hash));

    // A region past the bound of the ops takes 500 MB, so its two numbers go to the check alone.
    constexpr ::fixy::ElementCount kMostOps{crucible::CDAG_MAX_OPS};
    constexpr ::fixy::ElementCount kOneOpMore{std::size_t{crucible::CDAG_MAX_OPS} + 1};
    constexpr ::fixy::ByteCount kMostBytes{crucible::Cipher::MAX_OBJECT_BYTES};
    constexpr ::fixy::ByteCount kOneByteMore{crucible::Cipher::MAX_OBJECT_BYTES + 1};
    CRUCIBLE_TEST_ASSERT(kTest, crucible::Cipher::is_loadable_size(kMostOps, kMostBytes));
    CRUCIBLE_TEST_ASSERT(kTest, !crucible::Cipher::is_loadable_size(kOneOpMore, ::fixy::ByteCount{0}));
    CRUCIBLE_TEST_ASSERT(kTest, !crucible::Cipher::is_loadable_size(::fixy::ElementCount{1}, kOneByteMore));
}

// An object belongs to one open of its store.  The next open of the same root refuses it,
// although the root is the same directory with the same object, and the refused commit
// takes no place.  A store of the region in that open gives an object that commits.
static void test_object_of_an_earlier_open(::fixy::TextView root) {
    ::fixy::BumpArena<DagArena> kept_dag = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::RegionNode& kept_region = *make_test_region(kept_dag, 0x73);
    const auto payload = crucible::Cipher::content_addressed(::fixy::to(kept_region));
    const auto store_in = [&payload](crucible::Cipher& cipher) {
        return cipher.store(store_ctx(), cipher.mint_open_view(store_ctx()), payload)
            .expect("the store holds the region");
    };
    const crucible::StoredObject kept = [&root, &store_in] {
        auto earlier = open_cipher_under(root, ::fixy::TextView{"reopened"});
        return store_in(earlier);
    }();
    auto cipher = open_cipher_under(root, ::fixy::TextView{"reopened"});
    auto ov = cipher.mint_open_view(store_ctx());
    CRUCIBLE_TEST_ASSERT(kTest, is_commit_error(cipher.record_event(store_ctx(), ov, kept, StepId{1}),
                                                crucible::Cipher::CommitError::object_of_another_store));
    CRUCIBLE_TEST_ASSERT(kTest, !static_cast<bool>(cipher.head()));
    CRUCIBLE_TEST_ASSERT(kTest, cipher.record_event(store_ctx(), ov, store_in(cipher), StepId{1}).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, cipher.head() == kept_region.content_hash && last_log_order(cipher) == 1u);
}

// The whole text of the index of the events of session under the root of
// cipher.
[[nodiscard]] static ::fixy::HeapText index_text_of(crucible::Cipher const& cipher,
                                                    ::fixy::session::SessionTagId session) {
    ::foundation::os::PathText<64> index = session_events_path(session);
    index.append(::fixy::TextView{"index"}).expect("the index path fits its text");
    ::fixy::GrowText text = ::fixy::mint_grow_text(crucible::Cipher::MAX_OBJECT_BYTES);
    const ::fixy::fs::DirectoryHandle root = root_directory_of(cipher);
    CRUCIBLE_TEST_ASSERT(
        kTest, ::fixy::fs::read_whole_at(store_ctx(), g_test.alloc, root.ref(), index.c_text(), text).is_ok());
    return ::fixy::freeze(std::move(text));
}

// A persist whose index append fails after a part of its frame cuts the index
// back to its whole frames.  The index holds its bytes of before the persist,
// and a reopen loads the events of the batch before it.  The write fault of
// the test lets the batch file pass whole, and it cuts the index line after
// five bytes, as a full disk does.
static void test_failed_index_append_cuts_back(::fixy::TextView root) {
    ::fixy::session::PersistedSessionEventLog ticks{cipher_session_log::kSession};
    cipher_session_log::record_test_ticks(ticks);
    const ::fixy::session::SessionTagId session = cipher_session_log::kSession;
    {
        auto cipher = open_cipher_under(root, ::fixy::TextView{"index_fault"});
        auto ov = cipher.mint_open_view(store_ctx());
        const auto first_batch = session_batch(10, 5);
        const auto second_batch = session_batch(15, 5);
        CRUCIBLE_TEST_ASSERT(kTest,
                             cipher.persist_session_events(store_ctx(), ov, g_test.alloc, ticks, first_batch).is_ok());
        const ::fixy::HeapText before = index_text_of(cipher, session);
        {
            const ::foundation::core::ByteCount budget{crucible::cipher::federation::FEDERATION_HEADER_BYTES
                                                       + crucible::Cipher::SESSION_EVENT_BATCH_HEADER_BYTES
                                                       + 5 * sizeof(crucible::Cipher::SessionEvent) + 5};
            const ::fixy::fs::WriteFaultScope fault =
                ::fixy::fs::WriteFaultScope::arm(kTest, budget, ::fixy::fs::WriteFailure::no_space);
            const crucible::Cipher::PersistResult persisted =
                cipher.persist_session_events(store_ctx(), ov, g_test.alloc, ticks, second_batch);
            CRUCIBLE_TEST_ASSERT(kTest, persisted.is_err_and([](crucible::Cipher::PersistError const& error) {
                return error.match(
                    [](crucible::Cipher::PersistRefusal refusal) {
                        return refusal == crucible::Cipher::PersistRefusal::index_append_failed;
                    },
                    [](crucible::LoadError) { return false; });
            }));
        }
        const ::fixy::HeapText after = index_text_of(cipher, session);
        CRUCIBLE_TEST_ASSERT(kTest, after.view() == before.view() && "the failed append leaves no part of its line");
    }

    const crucible::Cipher reopened = open_cipher_under(root, ::fixy::TextView{"index_fault"});
    const auto reopened_ov = reopened.mint_open_view(store_ctx());
    const auto loaded = load_events(reopened, reopened_ov, session);
    CRUCIBLE_TEST_ASSERT(kTest, loaded.events.size() == 5 && loaded.skipped_batches == 0);
    CRUCIBLE_TEST_ASSERT(kTest, step_at(loaded, 0) == 10 && step_at(loaded, 4) == 14);
}

// True when persisted is the refusal expected.
[[nodiscard]] static bool is_refused_with(crucible::Cipher::PersistResult const& persisted,
                                          crucible::Cipher::PersistRefusal expected) {
    return persisted.is_err_and([expected](crucible::Cipher::PersistError const& error) {
        return error.match([expected](crucible::Cipher::PersistRefusal refusal) { return refusal == expected; },
                           [](crucible::LoadError) { return false; });
    });
}

// A child after a fork shares the store of its parent and does not own it.  Each
// write door of the child refuses, and it writes no byte.  The end of the store in
// the child leaves the root to the parent, whose next commit takes the next place.
static void test_child_does_not_write_the_store_of_its_parent(::fixy::TextView root) {
    ::fixy::session::PersistedSessionEventLog ticks{cipher_session_log::kSession};
    cipher_session_log::record_test_ticks(ticks);
    ::fixy::BumpArena<DagArena> forked_dag = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::RegionNode& forked_region = *make_test_region(forked_dag, 0x64);
    auto cipher = open_cipher_under(root, ::fixy::TextView{"forked"});
    auto ov = cipher.mint_open_view(store_ctx());
    commit_head(cipher, ov, crucible::ContentHash{0x5e00000000000001ULL}, StepId{1});
    const ::fixy::fs::DirectoryHandle dir = root_directory_of(cipher);
    const ::fixy::FixedList<std::byte, 256> before = log_bytes_of(dir);
    const ::fixy::TestRunnerCtx child_ctx = store_ctx();
    const auto write_in_child = [&cipher, &ov, &child_ctx, &ticks, &forked_region] noexcept {
        if (!is_commit_error(commit_hash(cipher, ov, crucible::ContentHash{0x5e00000000000002ULL}, StepId{2}),
                             crucible::Cipher::CommitError::forked_child)) {
            ::fixy::fatal("a child commits to the store of its parent");
        }
        if (!is_refused_with(cipher.persist_session_events(child_ctx, ov, g_test.alloc, ticks, session_batch(10, 5)),
                             crucible::Cipher::PersistRefusal::forked_child)) {
            ::fixy::fatal("a child persists to the store of its parent");
        }
        if (!is_store_error(cipher.store(child_ctx, ov, crucible::Cipher::content_addressed(::fixy::to(forked_region))),
                            crucible::StoreError::forked_child)) {
            ::fixy::fatal("a child stores a region in the store of its parent");
        }
    };
    const ::fixy::process::ChildReport report =
        ::fixy::process::wait(::fixy::process::spawn_child(child_ctx, write_in_child).expect("the test starts a child"))
            .expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0) && "a child writes nothing to the store of its parent");
    const ::fixy::FixedList<std::byte, 256> after = log_bytes_of(dir);
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(after.view(), before.view()));
    CRUCIBLE_TEST_ASSERT(kTest, !holds_object_file(cipher, forked_region.content_hash));
    commit_head(cipher, ov, crucible::ContentHash{0x5e00000000000002ULL}, StepId{2});
    const ::fixy::HeapText log =
        crucible::test::read_framed_text(store_ctx(), dir, "log", crucible::Cipher::MAX_OBJECT_BYTES);
    CRUCIBLE_TEST_ASSERT(kTest, log.view() == ::fixy::TextView{"1,5e00000000000001,1\n2,5e00000000000002,2\n"});

    const ::fixy::process::ChildReport end_report =
        ::fixy::process::wait(::fixy::process::spawn_child(
                                  child_ctx, [&cipher] noexcept { const crucible::Cipher ended = std::move(cipher); })
                                  .expect("the test starts a child"))
            .expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(kTest, end_report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(kTest,
                         is_open_refused(root, ::fixy::TextView{"forked"}, crucible::Cipher::OpenError::store_in_use)
                             && "the end of the store in a child leaves the root to its parent");
}

// A failed sync of the index of a session poisons its file for the process.
// The persist of a batch that the store holds writes no batch file, so the
// sync fault of the test reaches the sync of the index line.  That persist
// gives index_append_failed, and each next persist of the session gives
// index_poisoned.
static void test_failed_index_sync_poisons_the_index(::fixy::TextView root) {
    ::fixy::session::PersistedSessionEventLog ticks{cipher_session_log::kSession};
    cipher_session_log::record_test_ticks(ticks);
    auto cipher = open_cipher_under(root, ::fixy::TextView{"index_poison"});
    auto ov = cipher.mint_open_view(store_ctx());
    const auto batch = session_batch(10, 5);
    CRUCIBLE_TEST_ASSERT(kTest, cipher.persist_session_events(store_ctx(), ov, g_test.alloc, ticks, batch).is_ok());
    {
        const ::fixy::fs::SyncFaultScope fault = ::fixy::fs::SyncFaultScope::arm(kTest);
        CRUCIBLE_TEST_ASSERT(kTest,
                             is_refused_with(cipher.persist_session_events(store_ctx(), ov, g_test.alloc, ticks, batch),
                                             crucible::Cipher::PersistRefusal::index_append_failed));
    }
    CRUCIBLE_TEST_ASSERT(kTest,
                         is_refused_with(cipher.persist_session_events(store_ctx(), ov, g_test.alloc, ticks, batch),
                                         crucible::Cipher::PersistRefusal::index_poisoned));
}

// The size of a file of a store that the child of a refused read cannot
// hold, and the room of the address space of that child.  The file holds no
// block of the disk.
constexpr std::int64_t kRoomlessFileBytes = std::int64_t{64} << 20;
constexpr std::size_t kReadRoomBytes = std::size_t{8} << 20;

// Sets the size of the file at path under the root of cipher to
// kRoomlessFileBytes with no write: the bytes past the old end read zero, and
// the file holds no new block of the disk.
static void grow_store_file(crucible::Cipher const& cipher, ::fixy::CText path) {
    using WriteCreate = ::fixy::atom::fs::mode<::fixy::fs::open_mode::WriteCreate>;
    const ::fixy::fs::DirectoryHandle root = root_directory_of(cipher);
    const ::fixy::fs::FileOf<WriteCreate> file = ::fixy::fs::mint_file_at<WriteCreate>(store_ctx(), root.ref(), path)
                                                     .expect("the test opens the file of the store to size it")
                                                     .consume();
    CRUCIBLE_TEST_ASSERT(
        kTest, ::fixy::fs::set_file_size(store_ctx(), file.ref(), ::fixy::fs::FileOffset{kRoomlessFileBytes}).is_ok());
}

// Runs body in a child under an address-space limit of kReadRoomBytes more
// than its size, and ends the test when the child does not exit with the code
// 0.  So the read of a file of kRoomlessFileBytes fails in the child with no
// touch of the memory of the host.  A failed assert of the body ends the
// child, and the test writes its output.
//
// The heap keeps the address space that it has, and a limit takes none of it
// back.  So the child closes the spaces of the large blocks first, and it proves
// that its heap refuses the whole file.
template <class Body>
static void require_in_read_room(Body body) {
    namespace fp = ::fixy::process;
    const auto limited = [&body](fp::ForkedChild const& forked) noexcept {
        ::foundation::heap::LargeTesting::close_large_range(kTest.cap());
        CRUCIBLE_TEST_ASSERT(
            kTest, fp::limit_address_space(kTest, forked, ::foundation::core::ByteCount{kReadRoomBytes}).is_ok());
        constexpr ::fixy::ElementCount kWholeFile{std::size_t{kRoomlessFileBytes}};
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::try_mint_heap_array_zeroed<std::byte>(g_test.alloc, kWholeFile).is_err()
                                        && "the heap of the child has no room for the whole file");
        body();
    };
    fp::Child child = fp::spawn_child(kTest, limited).expect("the test starts a child");
    const fp::ChildReport report = fp::wait(std::move(child)).expect("the test waits for its child");
    if (!report.is_exit_with(0)) {
        ::fixy::report(::fixy::Sink::Err, "the child of a refused read wrote:\n{}\n", report.output());
    }
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0) && "the child of a refused read lives and passes");
}

// A log of the commits whose file the host cannot hold opens in a room of a
// fixed size: the read holds one frame at a time.  The log of the case holds
// one commit and a tail of zeros up to kRoomlessFileBytes, as a crash can
// leave it, and the open runs in a child with a room of kReadRoomBytes.  The
// open of the text form read the whole file, and it refused such a log.
static void test_log_past_the_room_opens(::fixy::TextView root) {
    {
        auto made = open_cipher_under(root, ::fixy::TextView{"roomless_log"});
        auto made_ov = made.mint_open_view(store_ctx());
        commit_head(made, made_ov, crucible::ContentHash{0x5e00000000000001ULL}, StepId{1});
        grow_store_file(made, ::fixy::CText{"log"});
    }
    ::foundation::os::PathText<crucible::Cipher::MAX_ROOT_PATH_BYTES> path{};
    path.append(root).expect("the root of the test fits its path");
    path.append(::fixy::TextView{"/roomless_log"}).expect("the root of the test fits its path");
    require_in_read_room([&path] noexcept {
        const auto opened = crucible::test::open_cipher_at(store_ctx(), g_test.alloc, path.c_text().view());
        CRUCIBLE_TEST_ASSERT(kTest, opened.is_ok_and([](crucible::Cipher const& cipher) noexcept {
            return cipher.head() == crucible::ContentHash{0x5e00000000000001ULL};
        }));
    });
}

// An index of a session whose file the host cannot hold loads in a room of a
// fixed size: the read holds one frame at a time.  The index of the case
// holds the line of one batch and a tail of zeros up to kRoomlessFileBytes.
// The load of the text form read the whole file, and it refused such an
// index.
static void test_index_past_the_room_loads(::fixy::TextView root) {
    ::fixy::session::PersistedSessionEventLog ticks{cipher_session_log::kSession};
    cipher_session_log::record_test_ticks(ticks);
    auto cipher = open_cipher_under(root, ::fixy::TextView{"roomless_index"});
    auto ov = cipher.mint_open_view(store_ctx());
    const auto batch = session_batch(10, 5);
    CRUCIBLE_TEST_ASSERT(kTest, cipher.persist_session_events(store_ctx(), ov, g_test.alloc, ticks, batch).is_ok());
    const ::fixy::session::SessionTagId session = cipher_session_log::kSession;
    ::foundation::os::PathText<64> index = session_events_path(session);
    index.append(::fixy::TextView{"index"}).expect("the index path fits its text");
    grow_store_file(cipher, index.c_text());
    require_in_read_room([&cipher, &ov, session] noexcept {
        const auto loaded = load_events(cipher, ov, session);
        CRUCIBLE_TEST_ASSERT(kTest, loaded.index_read == crucible::cipher::IndexRead::whole);
        CRUCIBLE_TEST_ASSERT(kTest, loaded.events.size() == 5 && loaded.skipped_batches == 0);
    });
}

// An object whose size the host cannot hold refuses the load with
// storage_refused, and the process goes on.  The size is below
// MAX_OBJECT_BYTES, so only the room of the child refuses it.  The old read
// took the storage of the object from the door that does not fail, and a host
// with no room for it ended the process.
static void test_object_past_the_room_refuses_the_load(::fixy::TextView root) {
    const crucible::Cipher cipher = open_cipher_under(root, ::fixy::TextView{"roomless_object"});
    const auto ov = cipher.mint_open_view(store_ctx());
    const crucible::ContentHash hash{0x5A170B1EC7AB5E00ULL};
    ::foundation::os::PathText<crucible::Cipher::MAX_ROOT_PATH_BYTES> path{};
    path.append(root).expect("the root of the test fits its path");
    path.append(::fixy::TextView{"/roomless_object"}).expect("the root of the test fits its path");
    write_object_file(path.c_text().view(), hash, ::fixy::View<const std::byte>{});
    const ::foundation::os::PathText<64> object = beside_object_path(hash, ::fixy::TextView{""});
    grow_store_file(cipher, object.c_text());
    require_in_read_room([&cipher, &ov, hash] noexcept {
        ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
        const auto loaded = cipher.load_content_addressed(store_ctx(), ov, g_test.alloc, hash, arena);
        CRUCIBLE_TEST_ASSERT(kTest, reason_of(loaded) == crucible::LoadError::storage_refused);
    });
}

int main() {
    // The end of the owner removes the root of the test with each store below
    // it.
    const ::fixy::fs::TemporaryDirectory dir_owner = make_temporary_directory();
    CRUCIBLE_TEST_ASSERT(kTest, dir_owner.is_open() && "the test makes its temporary directory");
    const ::fixy::TextView dir = dir_owner.path().view();

    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});

    {
        auto cipher = open_cipher(dir);
        CRUCIBLE_TEST_ASSERT(kTest, cipher.empty() && "freshly opened Cipher must be empty");
        // The store keeps each character of its root.
        CRUCIBLE_TEST_ASSERT(kTest, root_of(cipher).size() == dir.size());
        CRUCIBLE_TEST_ASSERT(kTest, root_of(cipher) == dir);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::fs::open_directory_at(store_ctx(), dir_owner.ref(), "objects").is_ok());
    }

    const crucible::RegionNode& region = *make_test_region(dag_arena);
    const crucible::ContentHash expected_hash = region.content_hash;
    CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(expected_hash));

    {
        auto cipher = open_cipher(dir);
        CRUCIBLE_TEST_ASSERT(kTest, store_hash(cipher, crucible::Cipher::content_addressed(::fixy::to(region)))
                                        == expected_hash);

        CRUCIBLE_TEST_ASSERT(kTest, holds_object_file(cipher, expected_hash)
                                        && "serialized object file must exist after store()");

        // The content decides the name, so storing the same region
        // again names the same object.
        CRUCIBLE_TEST_ASSERT(kTest, store_hash(cipher, crucible::Cipher::content_addressed(::fixy::to(region)))
                                        == expected_hash);
    }

    {
        // A fresh arena receives the loaded region, so nothing it holds
        // can be a pointer back into the arena that produced it.
        auto cipher = open_cipher(dir);
        auto ov = cipher.mint_open_view(store_ctx());
        ::fixy::BumpArena<DagArena> arena2 = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
        auto loaded_ca = cipher.load_content_addressed(store_ctx(), ov, g_test.alloc, expected_hash, arena2);
        CRUCIBLE_TEST_ASSERT(kTest, loaded_ca.is_ok() && "load() must succeed for a stored hash");
        CRUCIBLE_TEST_ASSERT(kTest, region_of(loaded_ca).content_hash == expected_hash);
        CRUCIBLE_TEST_ASSERT(kTest, region_of(loaded_ca).num_ops() == region.num_ops());
    }

    {
        auto cipher = open_cipher(dir);
        auto ov = cipher.mint_open_view(store_ctx());
        const crucible::StoredObject object =
            cipher.store(store_ctx(), ov, crucible::Cipher::content_addressed(::fixy::to(region)))
                .expect("the store holds the region");

        // The log line of the first commit of the store holds the first
        // place, one.
        CRUCIBLE_TEST_ASSERT(kTest, cipher.record_event(store_ctx(), ov, object, StepId{10}).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, cipher.head() == expected_hash);
        CRUCIBLE_TEST_ASSERT(kTest, last_log_order(cipher) == 1u);

        // The HEAD file holds the hash as sixteen lowercase hex digits
        // on one line, and that spelling is what another reader parses.
        ::fixy::FixedText<16> hex{};
        ::fixy::append_hex<16>(hex, expected_hash.raw()).expect("sixteen digits fit the text");
        CRUCIBLE_TEST_ASSERT(kTest,
                             has_first_line(cipher, "HEAD", hex.view()) && "HEAD file must contain the hex hash");

        // The second commit takes the next place.  Its object comes from the
        // mint of a test, because the case needs no second region.
        const crucible::ContentHash hash2{0xDEADBEEF12345678ULL};
        commit_head(cipher, ov, hash2, StepId{50});
        CRUCIBLE_TEST_ASSERT(kTest, cipher.head() == hash2);
        CRUCIBLE_TEST_ASSERT(kTest, last_log_order(cipher) == 2u && "the second commit takes the next place");
    }

    {
        // Opening again reads the log back from disk, so the queries
        // below run against the parsed file and not against state left
        // in memory by the block above.
        auto cipher = open_cipher(dir);
        auto ov = cipher.mint_open_view(store_ctx());

        const crucible::ContentHash hash2{0xDEADBEEF12345678ULL};

        // A step before the first commit has no answer.
        CRUCIBLE_TEST_ASSERT(kTest, !cipher.hash_at_step(ov, StepId{0})
                                        && "hash_at_step before first commit must return default");

        // The log holds commits at steps 10 and 50.  A step between or
        // beyond them resolves to the last commit at or before it.
        CRUCIBLE_TEST_ASSERT(kTest, cipher.hash_at_step(ov, StepId{10}) == expected_hash);
        CRUCIBLE_TEST_ASSERT(kTest, cipher.hash_at_step(ov, StepId{30}) == expected_hash);
        CRUCIBLE_TEST_ASSERT(kTest, cipher.hash_at_step(ov, StepId{50}) == hash2);
        CRUCIBLE_TEST_ASSERT(kTest, cipher.hash_at_step(ov, StepId{999}) == hash2);
    }

    // Each refusal of a load names its reason.  The files below have hashes
    // that no store of the test stored, so the cache holds no bytes of
    // them, and each load reads its file.
    {
        auto cipher = open_cipher(dir);
        auto ov = cipher.mint_open_view(store_ctx());
        ::fixy::BumpArena<DagArena> arena3 = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
        ::fixy::BumpArena<DagArena> reason_dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
        const auto load = [&](std::uint64_t hash) {
            return cipher.load_content_addressed(store_ctx(), ov, g_test.alloc, crucible::ContentHash{hash}, arena3);
        };
        using crucible::LoadError;
        CRUCIBLE_TEST_ASSERT(kTest, reason_of(load(0)) == LoadError::none_hash);
        CRUCIBLE_TEST_ASSERT(kTest, reason_of(load(0xBADBADBADBADBAD0ULL)) == LoadError::file_open_failed);

        const crucible::RegionNode& other_region = *make_test_region(reason_dag_arena, 0x5E);
        auto [image_bytes, image] = ::fixy::with_mut(
            ::fixy::mint_heap_array(g_test.alloc, ::fixy::HeapCount<std::byte>::constant<4096>(), std::byte{0}),
            [&other_region](auto run) noexcept {
                return crucible::serialize_region(::fixy::to(other_region), std::move(run));
            });
        CRUCIBLE_TEST_ASSERT(kTest, image_bytes > 0);
        const ::fixy::View<const std::byte> sound =
            image.view().window(0, image_bytes).expect("the image holds its bytes");

        write_object_file(root_of(cipher), crucible::ContentHash{0x1111111111111111ULL},
                          ::fixy::View<const std::byte>{});
        CRUCIBLE_TEST_ASSERT(kTest, reason_of(load(0x1111111111111111ULL)) == LoadError::file_size);

        // A sound region under the name of another hash.
        write_object_file(root_of(cipher), crucible::ContentHash{0x2222222222222222ULL}, sound);
        CRUCIBLE_TEST_ASSERT(kTest, reason_of(load(0x2222222222222222ULL)) == LoadError::object_hash_mismatch);

        // A damaged image gives the reason of its first fault.
        write_object_file(root_of(cipher), crucible::ContentHash{0x3333333333333333ULL},
                          sound.window(0, 16).expect("the image holds sixteen bytes"));
        CRUCIBLE_TEST_ASSERT(kTest, reason_of(load(0x3333333333333333ULL)) == LoadError::truncated);
        image.set(0, std::byte{0});
        write_object_file(root_of(cipher), crucible::ContentHash{0x4444444444444444ULL},
                          image.view().window(0, image_bytes).expect("the image holds its bytes"));
        CRUCIBLE_TEST_ASSERT(kTest, reason_of(load(0x4444444444444444ULL)) == LoadError::bad_magic);
    }

    {
        // The end of the owner removes the directory and the store in it.
        const ::fixy::fs::TemporaryDirectory dir_ca = make_temporary_directory();
        CRUCIBLE_TEST_ASSERT(kTest, dir_ca.is_open());

        ::fixy::BumpArena<DagArena> ca_dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
        const crucible::RegionNode& ca_region = *make_test_region(ca_dag_arena);
        const auto ca_payload = crucible::Cipher::content_addressed(::fixy::to(ca_region));

        auto cipher = open_cipher(dir_ca.path().view());
        auto ov = cipher.mint_open_view(store_ctx());
        const crucible::ContentHash hash = store_hash(cipher, ca_payload);
        CRUCIBLE_TEST_ASSERT(kTest, hash == ca_region.content_hash);

        CRUCIBLE_TEST_ASSERT(kTest, holds_object_file(cipher, hash));

        // A short object is a damaged object, such as one that a crash left
        // before its bytes reached the disk.  The store does not count it as
        // durable: it writes the object again, and the file grows back to its
        // full size.  A sound object stays as it is (the block of the
        // temporary file of another writer below).
        write_beside_object(root_of(cipher), hash, ::fixy::TextView{}, ::fixy::TextView{"hash-only"});
        const std::int64_t corrupted_size = object_file_size(cipher, hash);

        CRUCIBLE_TEST_ASSERT(kTest, store_hash(cipher, ca_payload) == hash);
        CRUCIBLE_TEST_ASSERT(kTest, object_file_size(cipher, hash) > corrupted_size
                                        && "a store writes a damaged object of its hash again");

        // Deleting the object leaves the load no disk to fall back on,
        // so a successful read can only have come from memory.
        remove_object_file(cipher, hash);
        ::fixy::BumpArena<DagArena> read_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
        auto loaded = cipher.load_content_addressed(store_ctx(), ov, g_test.alloc, hash, read_arena);
        CRUCIBLE_TEST_ASSERT(kTest, is_cache_hit(loaded) && "resident ContentAddressed bytes must avoid disk fetch");
        CRUCIBLE_TEST_ASSERT(kTest, loaded.is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, region_of(loaded).content_hash == hash);
    }

    // A restart with a store of the version before this build.  A region can
    // have one content hash in the two versions, because the hash does not fold
    // the version.  The load refuses the object by its version, so the Vigil
    // records again.  The next store of the region does not count the object as
    // stored: it writes the image of this build over it, and a later restart
    // loads that image from the disk.
    {
        const ::fixy::fs::TemporaryDirectory old_dir = make_temporary_directory();
        CRUCIBLE_TEST_ASSERT(kTest, old_dir.is_open());
        ::fixy::BumpArena<DagArena> old_dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
        const crucible::RegionNode& kept_region = *make_test_region(old_dag_arena);
        const crucible::ContentHash kept_hash = kept_region.content_hash;
        auto [image_bytes, image] = ::fixy::with_mut(
            ::fixy::mint_heap_array(g_test.alloc, ::fixy::HeapCount<std::byte>::constant<4096>(), std::byte{0}),
            [&kept_region](auto run) noexcept {
                return crucible::serialize_region(::fixy::to(kept_region), std::move(run));
            });
        CRUCIBLE_TEST_ASSERT(kTest, image_bytes > 0);
        // The version word follows the four bytes of the magic number.
        const std::uint8_t version =
            ::fixy::narrow<std::uint8_t>(crucible::CDAG_VERSION.value()).expect("a version of one byte");
        CRUCIBLE_TEST_ASSERT(kTest, *image.get(4).expect("the image holds its header") == std::byte{version});
        image.set(4, static_cast<std::byte>(version - 1));
        ::fixy::BumpArena<DagArena> old_read_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
        {
            auto cipher = open_cipher(old_dir.path().view());
            auto ov = cipher.mint_open_view(store_ctx());
            write_object_file(root_of(cipher), kept_hash,
                              image.view().window(0, image_bytes).expect("the image holds its bytes"));
            const auto refused =
                cipher.load_content_addressed(store_ctx(), ov, g_test.alloc, kept_hash, old_read_arena);
            CRUCIBLE_TEST_ASSERT(kTest, reason_of(refused) == crucible::LoadError::version_mismatch);
            const auto payload = crucible::Cipher::content_addressed(::fixy::to(kept_region));
            CRUCIBLE_TEST_ASSERT(kTest, store_hash(cipher, payload) == kept_hash);
        }
        auto reopened = open_cipher(old_dir.path().view());
        auto ov = reopened.mint_open_view(store_ctx());
        const auto loaded = reopened.load_content_addressed(store_ctx(), ov, g_test.alloc, kept_hash, old_read_arena);
        CRUCIBLE_TEST_ASSERT(kTest, loaded.is_ok() && !is_cache_hit(loaded)
                                        && "a store writes an object of an older version again");
        CRUCIBLE_TEST_ASSERT(kTest, region_of(loaded).content_hash == kept_hash);
    }

    // Two independent stores of the same region, in two separate roots,
    // must agree on the name.  That agreement is what lets one side
    // send a hash instead of the bytes.
    {
        const ::fixy::fs::TemporaryDirectory sender_dir = make_temporary_directory();
        const ::fixy::fs::TemporaryDirectory receiver_dir = make_temporary_directory();
        CRUCIBLE_TEST_ASSERT(kTest, sender_dir.is_open());
        CRUCIBLE_TEST_ASSERT(kTest, receiver_dir.is_open());

        ::fixy::BumpArena<DagArena> ca_dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
        const auto ca_payload = crucible::Cipher::content_addressed(make_test_region(ca_dag_arena));

        auto sender = open_cipher(sender_dir.path().view());
        auto receiver = open_cipher(receiver_dir.path().view());
        auto sender_ov = sender.mint_open_view(store_ctx());
        auto receiver_ov = receiver.mint_open_view(store_ctx());
        const crucible::StoredObject sent =
            sender.store(store_ctx(), sender_ov, ca_payload).expect("the sender stores the region");
        const crucible::StoredObject received =
            receiver.store(store_ctx(), receiver_ov, ca_payload).expect("the receiver stores the region");
        const crucible::ContentHash sender_hash = sent.hash();
        const crucible::ContentHash receiver_hash = received.hash();
        CRUCIBLE_TEST_ASSERT(kTest, sender_hash == receiver_hash);

        // An object proves only that its own store holds it, also when the
        // two stores hold one hash.  The refused commit takes no place.
        CRUCIBLE_TEST_ASSERT(kTest, is_commit_error(receiver.record_event(store_ctx(), receiver_ov, sent, StepId{1}),
                                                    crucible::Cipher::CommitError::object_of_another_store));
        CRUCIBLE_TEST_ASSERT(kTest, !static_cast<bool>(receiver.head()));
        CRUCIBLE_TEST_ASSERT(kTest, receiver.record_event(store_ctx(), receiver_ov, received, StepId{1}).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, receiver.head() == receiver_hash && last_log_order(receiver) == 1u);

        remove_object_file(receiver, receiver_hash);
        ::fixy::BumpArena<DagArena> read_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
        auto loaded = receiver.load_content_addressed(store_ctx(), receiver_ov, g_test.alloc, sender_hash, read_arena);
        CRUCIBLE_TEST_ASSERT(kTest, is_cache_hit(loaded));
        CRUCIBLE_TEST_ASSERT(kTest, loaded.is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, region_of(loaded).content_hash == sender_hash);
    }

    // No caller builds a store that is not open: the constructor that takes
    // a root is private, and open gives a store only when its root opens.
    static_assert(!std::is_constructible_v<crucible::Cipher, ::foundation::effects::Alloc>);

    {
        auto cipher = open_cipher(dir);
        // Minting the view is itself the check.  Every call below takes
        // it as proof and repeats no check of its own.
        auto ov = cipher.mint_open_view(store_ctx());
        const crucible::StoredObject object =
            cipher.store(store_ctx(), ov, crucible::Cipher::content_addressed(make_test_region(dag_arena)))
                .expect("the store holds the region");
        const crucible::ContentHash hash = object.hash();
        CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(hash));
        CRUCIBLE_TEST_ASSERT(kTest, cipher.record_event(store_ctx(), ov, object, StepId{100}).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, cipher.head() == hash);
        CRUCIBLE_TEST_ASSERT(kTest, cipher.hash_at_step(ov, StepId{100}) == hash);
    }

    {
        // The empty payload stores nothing.  Only content_addressed_payload
        // makes the empty payload.
        auto cipher = open_cipher(dir);
        auto ov = cipher.mint_open_view(store_ctx());
        const crucible::StoreResult stored = cipher.store(
            store_ctx(), ov,
            crucible::cipher::content_addressed_payload<crucible::RegionNode, crucible::DagArena>(::fixy::none));
        CRUCIBLE_TEST_ASSERT(kTest, is_store_error(stored, crucible::StoreError::no_payload));
    }

    {
        auto cipher = open_cipher(dir);
        auto const moved = std::move(cipher);
        CRUCIBLE_TEST_ASSERT(kTest, root_of(moved) == dir && "the store that a move builds has the root");
    }

    // The log is parsed without exceptions, so a malformed line has to
    // be skipped rather than aborting the parse.  Each bad line below
    // encodes a different way for a line to be malformed.
    {
        const ::fixy::fs::TemporaryDirectory dir2 = make_temporary_directory();
        CRUCIBLE_TEST_ASSERT(kTest, dir2.is_open());
        static_cast<void>(::fixy::fs::make_directory_at(store_ctx(), dir2.ref(), "objects").is_ok());

        write_store_log(dir2,
                        ::fixy::TextView{"10,deadbeef00000001,1000\n"  // valid
                                         "0x14,deadbeef00000002,2000\n"  // bad: step_id with a hex prefix
                                         "20,GHI,2000\n"  // bad: invalid hex
                                         "30,deadbeef00000003\n"  // bad: missing field
                                         // valid, and then a sound line in a torn frame
                                         "40,deadbeef00000004,4000\n50,deadbeef00000005,5000"});

        auto cipher = open_cipher(dir2.path().view());
        auto ov = cipher.mint_open_view(store_ctx());
        CRUCIBLE_TEST_ASSERT(kTest,
                             cipher.hash_at_step(ov, StepId{10}) == crucible::ContentHash{0xdeadbeef00000001ULL});
        CRUCIBLE_TEST_ASSERT(kTest,
                             cipher.hash_at_step(ov, StepId{40}) == crucible::ContentHash{0xdeadbeef00000004ULL});
        // The last frame is torn: its append did not end, and it is no commit.
        CRUCIBLE_TEST_ASSERT(kTest, cipher.hash_at_step(ov, StepId{50}) == crucible::ContentHash{0xdeadbeef00000004ULL}
                                        && "a torn last frame is no commit");
        // Step 30 falls where a skipped line claimed a commit.  It must
        // resolve back to step 10, which is what shows the bad line was
        // dropped rather than half-parsed.
        CRUCIBLE_TEST_ASSERT(kTest,
                             cipher.hash_at_step(ov, StepId{30}) == crucible::ContentHash{0xdeadbeef00000001ULL});
    }

    // One batch of session events at steps 10 to 19, and one at steps 20
    // to 24.  A load from a step inside the first batch gives the rest of
    // that batch and all of the second, in step order.
    {
        ::fixy::session::PersistedSessionEventLog ticks{cipher_session_log::kSession};
        cipher_session_log::record_test_ticks(ticks);
        const ::fixy::fs::TemporaryDirectory dir_events = make_temporary_directory();
        CRUCIBLE_TEST_ASSERT(kTest, dir_events.is_open());
        auto cipher = open_cipher(dir_events.path().view());
        auto ov = cipher.mint_open_view(store_ctx());
        const auto first_batch = session_batch(10, 10);
        const auto second_batch = session_batch(20, 5);
        const crucible::ContentHash first_hash =
            persisted_hash(cipher.persist_session_events(store_ctx(), ov, g_test.alloc, ticks, first_batch));
        CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(first_hash));
        const crucible::ContentHash second_hash =
            persisted_hash(cipher.persist_session_events(store_ctx(), ov, g_test.alloc, ticks, second_batch));
        CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(second_hash));
        // A batch whose file the store holds gives its hash again, after a
        // compare of the stored bytes with the bytes of the batch.
        CRUCIBLE_TEST_ASSERT(
            kTest, persisted_hash(cipher.persist_session_events(store_ctx(), ov, g_test.alloc, ticks, first_batch))
                       == first_hash);

        const ::fixy::session::SessionTagId session = cipher_session_log::kSession;
        const auto from_middle = load_events(cipher, ov, session, ::fixy::session::StepId{15});
        CRUCIBLE_TEST_ASSERT(kTest, from_middle.events.size() == 10 && from_middle.skipped_batches == 0);
        for (std::size_t i = 0; i < from_middle.events.size(); ++i) {
            CRUCIBLE_TEST_ASSERT(kTest, step_at(from_middle, i) == 15 + i);
        }
        // The index holds the line of the first batch two times, and the
        // second line is no skip.
        const auto every_event = load_events(cipher, ov, session);
        CRUCIBLE_TEST_ASSERT(kTest, every_event.events.size() == 15 && every_event.skipped_batches == 0);
        CRUCIBLE_TEST_ASSERT(kTest, step_at(every_event, 0) == 10 && step_at(every_event, 14) == 24);
        const auto second_only = load_events(cipher, ov, session, ::fixy::session::StepId{20});
        CRUCIBLE_TEST_ASSERT(kTest, second_only.events.size() == 5 && step_at(second_only, 0) == 20);

        // A batch at steps 35 to 39, and then a batch at steps 30 to 34.  The
        // load holds steps 35 to 39 when it reads the second line, so it skips
        // that batch, counts the skip and reports it.
        const auto latest_batch = session_batch(35, 5);
        const auto late_batch = session_batch(30, 5);
        CRUCIBLE_TEST_ASSERT(kTest,
                             cipher.persist_session_events(store_ctx(), ov, g_test.alloc, ticks, latest_batch).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest,
                             cipher.persist_session_events(store_ctx(), ov, g_test.alloc, ticks, late_batch).is_ok());
        const auto out_of_order = load_events(cipher, ov, session);
        CRUCIBLE_TEST_ASSERT(kTest, out_of_order.events.size() == 25 && step_at(out_of_order, 15) == 30
                                        && step_at(out_of_order, 20) == 35);
        CRUCIBLE_TEST_ASSERT(kTest, out_of_order.skipped_batches == 0
                                        && "a batch that is stored behind a later one takes its place");

        // The batch file of the first batch does not read.  A persist of
        // the first batch gives the LoadError of the read, and no hash.
        overwrite_batch_file(cipher, session, first_hash, ::fixy::View<std::byte const>{});
        const bool is_unreadable_reported =
            cipher.persist_session_events(store_ctx(), ov, g_test.alloc, ticks, first_batch)
                .match([](crucible::ContentHash) { return false; },
                       [](crucible::Cipher::PersistError error) {
                           return error.match(
                               [](crucible::Cipher::PersistRefusal) { return false; },
                               [](crucible::LoadError reason) { return reason == crucible::LoadError::file_size; });
                       });
        CRUCIBLE_TEST_ASSERT(kTest, is_unreadable_reported && "a stored batch that does not read gives its LoadError");

        // A load skips the first batch at each of its two lines, and the
        // batch at steps 30 to 34.  It counts each skip and reports it.  The
        // load runs in a child, so the test reads the report.
        const auto without_first = load_events(cipher, ov, session);
        CRUCIBLE_TEST_ASSERT(kTest, without_first.events.size() == 15 && step_at(without_first, 0) == 20);
        CRUCIBLE_TEST_ASSERT(kTest, step_at(without_first, 5) == 30 && without_first.skipped_batches == 2);
        const ::fixy::TestRunnerCtx child_ctx = store_ctx();
        const ::fixy::process::ChildReport report =
            ::fixy::process::wait(::fixy::process::spawn_child(child_ctx,
                                                               [&cipher, &ov, &child_ctx, session] noexcept {
                                                                   static_cast<void>(cipher.load_session_events(
                                                                       child_ctx, ov, g_test.alloc, session));
                                                               })
                                      .expect("the test starts a child"))
                .expect("the test waits for its child");
        CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
        CRUCIBLE_TEST_ASSERT(
            kTest, ::fixy::find(report.output(),
                                ::fixy::TextView{"[crucible] the Cipher store skips the session-event batch "})
                       .is_some());
        CRUCIBLE_TEST_ASSERT(
            kTest, ::fixy::find(report.output(), crucible::load_error_text(crucible::LoadError::file_size)).is_some());

        // The batch file at steps 35 to 39 holds bytes that are no
        // federation entry, and a new line of the index counts 3 events for
        // the 5 steps 60 to 64.  The load skips the two, and the batch at
        // steps 30 to 34 then overlaps no loaded step.
        const crucible::ContentHash latest_hash =
            persisted_hash(cipher.persist_session_events(store_ctx(), ov, g_test.alloc, ticks, latest_batch));
        ::fixy::FixedArray<std::byte, 24> garbage{};
        garbage.fill(std::byte{0x5A});
        overwrite_batch_file(cipher, session, latest_hash, garbage.view());
        ::fixy::FixedText<16> latest_digits{};
        ::fixy::append_hex<16>(latest_digits, latest_hash.raw()).expect("sixteen digits fit the text");
        ::fixy::FixedText<96> counted_line{};
        append_index_line(cipher, session,
                          ::fixy::format(counted_line, "60,64,3,{}\n", latest_digits.view())
                              .expect("an index line fits 96 characters"));
        const auto damaged = load_events(cipher, ov, session);
        CRUCIBLE_TEST_ASSERT(kTest, damaged.events.size() == 10 && step_at(damaged, 5) == 30);
        CRUCIBLE_TEST_ASSERT(kTest, damaged.skipped_batches == 5
                                        && "two lines of each damaged batch, and the line of the wrong count");
        const ::fixy::process::ChildReport damaged_report =
            ::fixy::process::wait(::fixy::process::spawn_child(child_ctx,
                                                               [&cipher, &ov, &child_ctx, session] noexcept {
                                                                   static_cast<void>(cipher.load_session_events(
                                                                       child_ctx, ov, g_test.alloc, session));
                                                               })
                                      .expect("the test starts a child"))
                .expect("the test waits for its child");
        CRUCIBLE_TEST_ASSERT(kTest, damaged_report.is_exit_with(0));
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::find(damaged_report.output(),
                                                 crucible::load_error_text(crucible::LoadError::batch_entry_malformed))
                                        .is_some());
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::find(damaged_report.output(),
                                                 crucible::load_error_text(crucible::LoadError::batch_count_mismatch))
                                        .is_some());
    }

    // The batch hash names a stored batch file, so its value for given bytes
    // must not change.  Each value is the hash of the release of this
    // format: the bytes 0 to 143, 72 bytes of 0xAB, and no byte.
    {
        ::foundation::core::FixedArray<std::byte, 144> const counting =
            ::foundation::core::build_fixed_array<std::byte, 144>([](auto cells) noexcept {
                std::size_t position = 0;
                for (std::byte& byte : cells) {
                    byte = static_cast<std::byte>(position);
                    ++position;
                }
            });
        ::foundation::core::FixedArray<std::byte, 72> repeated{};
        repeated.fill(std::byte{0xAB});
        CRUCIBLE_TEST_ASSERT(kTest, crucible::Cipher::session_event_batch_hash(counting.view())
                                        == crucible::ContentHash{0xeb48340c1ea14751ULL});
        CRUCIBLE_TEST_ASSERT(kTest, crucible::Cipher::session_event_batch_hash(repeated.view())
                                        == crucible::ContentHash{0x1a51e80700eac78fULL});
        CRUCIBLE_TEST_ASSERT(kTest, crucible::Cipher::session_event_batch_hash(::fixy::View<std::byte const>{})
                                        == crucible::ContentHash{0x35c3cb3b6b06b0e2ULL});

        // The federation key in the header of a batch is the keyed BLAKE3 of
        // the payload under the key "crucible cipher session events 2".  Each
        // value is the output of the official BLAKE3 C at the commit
        // 657284b1, as four little-endian words.
        using ::crucible::cipher::federation::FederationKey;
        using ::foundation::core::Hash256;
        const FederationKey counting_key{
            Hash256{0x78b117643bdd5d63ULL, 0x637360a4b51fa722ULL, 0xe7fd70a65a9f030dULL, 0xd95da61236d8f887ULL}};
        const FederationKey repeated_key{
            Hash256{0x87b6a87e3ca535d0ULL, 0x482bd9e3290213c7ULL, 0x8f9efe6225b472a0ULL, 0x9e74f9b92b0cf626ULL}};
        const FederationKey empty_key{
            Hash256{0x8017e8ac3fb85a68ULL, 0xe1668b978596f805ULL, 0x0379df74210974b3ULL, 0x9960f40a5d09d12dULL}};
        CRUCIBLE_TEST_ASSERT(kTest, crucible::Cipher::session_event_batch_key(counting.view()) == counting_key);
        CRUCIBLE_TEST_ASSERT(kTest, crucible::Cipher::session_event_batch_key(repeated.view()) == repeated_key);
        CRUCIBLE_TEST_ASSERT(kTest,
                             crucible::Cipher::session_event_batch_key(::fixy::View<std::byte const>{}) == empty_key);
    }

    // The cache of object bytes holds at most 64 entries, and it removes the
    // entry used least recently.  A load of the first object before the last
    // store makes the first object the most recent entry.  So the 65th store
    // removes the second object, and the first and the last stay.  The files
    // are deleted first, so a load finds a region only in the cache.
    {
        const ::fixy::fs::TemporaryDirectory dir_cache = make_temporary_directory();
        CRUCIBLE_TEST_ASSERT(kTest, dir_cache.is_open());
        ::fixy::BumpArena<DagArena> cache_dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 20});
        auto cipher = open_cipher(dir_cache.path().view());
        auto ov = cipher.mint_open_view(store_ctx());
        constexpr std::size_t kStoreCount = 65;
        ::fixy::FixedArray<crucible::ContentHash, kStoreCount> hashes{};
        ::fixy::BumpArena<DagArena> read_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
        for (std::size_t i = 0; i < kStoreCount; ++i) {
            if (i + 1 == kStoreCount) {
                CRUCIBLE_TEST_ASSERT(
                    kTest, is_cache_hit(cipher.load_content_addressed(store_ctx(), ov, g_test.alloc,
                                                                      hashes.at(::fixy::index<0>()), read_arena)));
            }
            crucible::ContentHash const stored =
                store_hash(cipher, crucible::Cipher::content_addressed(make_test_region(cache_dag_arena, i + 1)));
            hashes.set(::fixy::Index<kStoreCount>::check(i).expect(
                           "a test reads an element at or past the count of its array"),
                       stored);
            CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(stored));
        }
        for (const crucible::ContentHash hash : hashes) {
            remove_object_file(cipher, hash);
        }
        // The cache removed the second object, and its file is gone.
        CRUCIBLE_TEST_ASSERT(kTest, reason_of(cipher.load_content_addressed(store_ctx(), ov, g_test.alloc,
                                                                            hashes.at(::fixy::index<1>()), read_arena))
                                        == crucible::LoadError::file_open_failed);
        CRUCIBLE_TEST_ASSERT(kTest, is_cache_hit(cipher.load_content_addressed(
                                        store_ctx(), ov, g_test.alloc, hashes.at(::fixy::index<0>()), read_arena)));
        const auto newest = cipher.load_content_addressed(store_ctx(), ov, g_test.alloc,
                                                          hashes.at(::fixy::index<kStoreCount - 1>()), read_arena);
        CRUCIBLE_TEST_ASSERT(kTest, is_cache_hit(newest) && newest.is_ok());
    }

    // The tests of the order of the steps, of a torn record, of an object that
    // another process removes, of a torn index line and of a child that shares the
    // store.  Each store is a directory under the root of the test.
    {
        const crucible::Cipher anchor = open_cipher(dir);
        test_commit_below_the_last_step(root_of(anchor));
        test_step_above_the_ceiling_is_corrupt(root_of(anchor));
        test_commit_after_a_torn_record(root_of(anchor));
        test_commit_after_a_writer_that_ends(root_of(anchor));
        test_log_of_another_form_refuses_the_open(root_of(anchor));
        test_store_leaves_the_file_of_another_writer(root_of(anchor));
        test_store_beside_a_process_that_removes_the_object(root_of(anchor));
        test_batch_after_a_torn_index_line(root_of(anchor));
        test_failed_index_append_cuts_back(root_of(anchor));
        test_child_does_not_write_the_store_of_its_parent(root_of(anchor));
        test_failed_index_sync_poisons_the_index(root_of(anchor));
        test_keep_rename_faults_of_a_new_object(root_of(anchor));
        test_store_refuses_a_region_that_no_load_takes(root_of(anchor));
        test_object_of_an_earlier_open(root_of(anchor));
        test_log_past_the_room_opens(root_of(anchor));
        test_index_past_the_room_loads(root_of(anchor));
        test_object_past_the_room_refuses_the_load(root_of(anchor));
    }

    ::fixy::check::pass(kTest, "test_cipher: all tests passed\n");
    return 0;
}
