// Negative-compile test.  This file must fail to compile.
//
// A MetaLog consumer handle moves its tail only through a read: drain and
// try_drain_one release the records that they copied, through
// MetaLog::release_to, which checks the floor against the head.  A handle
// door that steps the tail by a count with no compare let a consumer move
// the tail past the head, and the next drain then copied slots that no
// producer published.  The handle has no such door.

#include <crucible/MetaLog.h>
#include <crucible/PermissionedMetaLog.h>

#include <fixy/concurrent/PermissionedChannel.h>
#include <foundation/Linear.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Tag {};
}  // namespace

int main() {
    auto root = ::foundation::permissions::mint_permission_root<::crucible::metalog_tag::Whole<Tag>>();
    using Log = ::crucible::permissioned_metalog_t<decltype(root)>;
    Log log{::foundation::effects::testing::test().alloc};
    auto tokens =
        ::foundation::permissions::mint_permission_split<Log::producer_tag, Log::consumer_tag>(std::move(root));
    ::foundation::linear::drop(std::move(tokens.at(::foundation::core::index<0>())));
    ::fixy::concurrent::with_consumer(
        log, std::move(tokens.at(::foundation::core::index<1>())), [](auto consumer) noexcept -> void {
            consumer.advance_tail(::fixy::WideStep<::crucible::MetaLog::MAX_CAPACITY>::check_within_bound(10));
            ::foundation::linear::drop(std::move(consumer).release());
        });
    return 0;
}
