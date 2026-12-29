#pragma once

// The recording wrapper is a free function rather than an endpoint method
// so that the endpoint header does not have to include the recording
// header.  As a method it would pull the whole recording machinery into
// every endpoint user.  As a free function in a dedicated header the
// include cost is opt-in.
//
// No mint wraps an endpoint in a crash watch.  The crash session
// (fixy/session/CrashTransport.h) admits only a protocol in which every
// receive has a branch for the crash of the peer.  The default protocol of
// an endpoint has no such branch.

#include <fixy/channels/Endpoint.h>
#include <fixy/session/EventLog.h>
#include <fixy/session/Recording.h>

#include <foundation/effects/Ctx.h>

#include <type_traits>
#include <utility>

namespace fixy::channels {

// The mint takes the one writer of a log, so each side of a channel
// records into a log of its own, on its own thread.  merge_session_logs of
// fixy/session/EventLog.h reads the two logs as one ordered record of the
// exchange.

// An endpoint whose session a recorder takes.  A recorder takes no session over
// an end of a merge channel (RecordableHandle of fixy/session/Recording.h).
template <class Substr, Direction Dir, class Ctx, class Handle>
concept RecordableEndpoint =
    IsBridgeableDirection<Substr, Dir>
    && ::fixy::session::RecordableHandle<decltype(std::declval<Endpoint<Substr, Dir, Ctx, Handle>>().into_session())>;

template <class Substr, Direction Dir, ::foundation::effects::IsCtx Ctx, class Handle>
    requires RecordableEndpoint<Substr, Dir, Ctx, Handle>
[[nodiscard]] constexpr auto
mint_recording_endpoint(Endpoint<Substr, Dir, Ctx, Handle>&& ep, ::fixy::session::SessionEventWriter writer,
                        ::fixy::session::RoleTagId self_role, ::fixy::session::RoleTagId peer_role) noexcept {
    return ::fixy::session::mint_recorded_session(std::move(ep).into_session(), std::move(writer), self_role,
                                                  peer_role);
}

}  // namespace fixy::channels
