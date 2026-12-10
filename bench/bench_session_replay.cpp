// The record and the replay of a session event log with payload images
// (fixy/session/EventLog.h and fixy/session/Replay.h).
//
// The record rows open a fresh log and its writer in each body, which
// reserves the first segment of the events and of the images, and append 64
// events through the writer: closes with no image, and sends with an image of
// 4 and of 64 bytes.  The replay row mints a replayed session of 64 receives
// of an int over the cursor of one recorded log in each body, takes each
// receive, and closes it: each receive checks its event, reads its image
// through the window of a segment, decodes it and checks its digest.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/Replay.h>

#include <foundation/core/Array.h>
#include <foundation/core/Protocol.h>
#include <foundation/core/Scalar.h>
#include <foundation/effects/Ctx.h>

#include "bench_harness.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace s = ::fixy::session;

constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;
constexpr s::RoleTagId kSelf{1};
constexpr s::RoleTagId kPeer{2};
constexpr std::size_t kEventsPerBody = 64;

using BgCtx = ::fixy::BgLoadCtx;

// kEventsPerBody receives of an int, then the end.
template <std::size_t Count>
struct Receives {
    using type = s::Recv<int, typename Receives<Count - 1>::type>;
};
template <>
struct Receives<0> {
    using type = s::End;
};
using ReceiveProto = Receives<kEventsPerBody>::type;

// The bytes of one image of the given size.
template <std::size_t Size>
[[nodiscard]] ::foundation::core::FixedArray<std::byte, Size> image_bytes() noexcept {
    ::foundation::core::FixedArray<std::byte, Size> bytes{};
    for (std::size_t place = 0; place < Size; ++place)
        bytes.set(::foundation::core::Index<Size>::check(place).expect("a place of the image"),
                  static_cast<std::byte>(place & 0xFFU));
    return bytes;
}

bench::Report record_closes() {
    return bench::run(::fixy::TextView{"record 64 closes with no image"}, [] {
        s::SessionEventLog log;
        s::SessionEventWriter writer = s::mint_session_event_writer(kAlloc, log);
        for (std::size_t event = 0; event < kEventsPerBody; ++event)
            writer.record_now(s::SessionEvent::close(kSelf, kPeer));
        bench::do_not_optimize(log.size());
    });
}

template <std::size_t Size>
bench::Report record_sends() {
    auto const bytes = image_bytes<Size>();
    return bench::run(bench::format_name("record 64 sends with an image of {} bytes", Size), [&bytes] {
        s::SessionEventLog log;
        s::SessionEventWriter writer = s::mint_session_event_writer(kAlloc, log);
        for (std::size_t event = 0; event < kEventsPerBody; ++event)
            writer.record_now(s::SessionEvent::send(kSelf, kPeer, s::default_schema_hash<int>, s::PayloadHash{7}),
                              bytes.view());
        bench::do_not_optimize(log.images().size());
    });
}

// The log of kEventsPerBody receives of the ints 0, 1, and so on, with their
// digests and their images, and the close, as a recorder writes them.
void record_receives(s::SessionEventLog& log) noexcept {
    s::SessionEventWriter writer = s::mint_session_event_writer(kAlloc, log);
    for (std::size_t event = 0; event < kEventsPerBody; ++event) {
        int const value = ::fixy::narrow<int>(event).expect("the place of an event of the bench fits an int");
        // The image of an int is the bytes of its value.
        auto const image = ::foundation::core::bit_cast<::foundation::core::FixedArray<std::byte, sizeof(int)>>(value);
        writer.record_now(s::SessionEvent::recv(kSelf, kPeer, s::default_schema_hash<int>,
                                                s::PayloadHash{::foundation::core::hash(value).raw()}),
                          image.view());
    }
    writer.record_now(s::SessionEvent::close(kSelf, kPeer));
}

template <typename Handle>
[[nodiscard]] int receive_each(Handle handle) noexcept {
    if constexpr (std::is_same_v<typename Handle::protocol, s::End>) {
        return std::move(handle).close().is_at_end() ? 0 : 1;
    } else {
        auto [value, next] = std::move(handle).recv();
        bench::do_not_optimize(value);
        return receive_each(std::move(next));
    }
}

bench::Report replay_receives() {
    s::SessionEventLog log;
    record_receives(log);
    return bench::run(::fixy::TextView{"replay 64 receives of an int"}, [&log] {
        auto replayed = s::mint_replayed_session<ReceiveProto>(BgCtx{::foundation::effects::testing::bg()},
                                                               s::ReplayCursor{log}, kSelf, kPeer);
        bench::do_not_optimize(receive_each(std::move(replayed)));
    });
}

}  // namespace

int main() {
    ::fixy::FixedArray<bench::Report, 4> reports{
        record_closes(),
        record_sends<4>(),
        record_sends<64>(),
        replay_receives(),
    };
    bench::emit_reports_text(reports.view());
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
