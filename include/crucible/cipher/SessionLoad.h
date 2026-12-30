#pragma once

// What a load of the events of a session gives (Cipher::load_session_events of
// crucible/Cipher.h).  Only the load makes the two results.  Each one holds the
// restored log, so no caller reaches the events of a load without the answer to one
// question: does a step lack between them?

#include <fixy/Core.h>
#include <fixy/session/EventLog.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible {

class Cipher;

namespace cipher {

// How the index of the batches of a session read.
enum class IndexRead : std::uint8_t {
    // The read gave each line, or the session has no index.
    whole,
    // Bytes before the end of the index are in no whole line.  The load has the
    // batches of the whole lines before and behind them.
    damaged,
    // A read error, no memory of the host for the index, more than MAX_INDEX_BYTES,
    // or a file of another kind.  The load has no event.
    refused,
};

// The steps first to last of a session, with both of them.
struct StepRange {
    ::fixy::session::StepId first{std::uint64_t{0}};
    ::fixy::session::StepId last{std::uint64_t{0}};

    [[nodiscard]] constexpr bool operator==(StepRange const& other) const noexcept = default;
};

// The account of a load.
struct SessionLoadAccount {
    // The batches whose file does not read or fails a check.  The load reports each
    // of them with its LoadError.
    std::size_t skipped_batches = 0;
    // The batches that hold another event for a step that the load has already.  The
    // store then holds two histories of the same steps, as two runs with one session
    // tag leave them.  The load keeps the batch with the lower first step, and of two
    // with the same first step the one that was stored first.  It takes no event of
    // the other batch, and it reports it.
    std::size_t contradicting_batches = 0;
    IndexRead index_read = IndexRead::whole;
    // The bytes of a line at the end of the index that a stop of the host cut in its
    // append.  The persist of its batch reported no hash.  A last line that rotted can
    // look the same.
    ::fixy::ByteCount cut_index_bytes{0};
    // The bytes of the index before its end that are in no whole line.  Such a line
    // can name a batch that its persist reported.
    ::fixy::ByteCount damaged_index_bytes{0};
};

// The events of a session with no step missing between the first step that the caller
// asked for and the last step that the load found.  It promises nothing about the steps
// behind that last one: when the store lost the batch at the end of a session, no line
// of the index tells it.  A session with no batch gives a log with no event.
class [[nodiscard]] GaplessSession {
public:
    // The restored events, in the order of their steps.
    [[nodiscard]] ::fixy::session::RestoredSessionEventLog const& log() const& noexcept { return *log_; }
    void log() const&& = delete("the log lives in the result of the load, so keep that result");

    // The bytes of a cut line at the end of the index (SessionLoadAccount).
    [[nodiscard]] ::fixy::ByteCount cut_index_bytes() const noexcept { return cut_index_bytes_; }

private:
    friend class ::crucible::Cipher;

    GaplessSession(::fixy::Box<::fixy::session::RestoredSessionEventLog>&& log,
                   ::fixy::ByteCount cut_index_bytes) noexcept
        : log_{std::move(log)}, cut_index_bytes_{cut_index_bytes} {}

    ::fixy::Box<::fixy::session::RestoredSessionEventLog, ::fixy::WithHolder> log_;
    ::fixy::ByteCount cut_index_bytes_{0};
};

// The events that a load found, when it knows that they are not all: a step lacks
// between them, a batch was skipped or contradicts another one, or the index is damaged
// or did not read.
class [[nodiscard]] PartialSession {
public:
    // The restored events, in the order of their steps, with the steps of gaps()
    // missing.
    [[nodiscard]] ::fixy::session::RestoredSessionEventLog const& log_with_gaps() const& noexcept { return *log_; }
    void log_with_gaps() const&& = delete("the log lives in the result of the load, so keep that result");

    // The steps that no batch of the load holds, from the first step that the caller
    // asked for to the last step of the log, in their order.  The list can be empty: a
    // batch was skipped, and another batch holds its steps.  account() counts the skip.
    [[nodiscard]] ::fixy::SegmentList<StepRange, ::fixy::WithHolder> const& gaps() const& noexcept { return gaps_; }
    void gaps() const&& = delete("the gaps live in the result of the load, so keep that result");

    [[nodiscard]] SessionLoadAccount const& account() const& noexcept { return account_; }
    void account() const&& = delete("the account lives in the result of the load, so keep that result");

private:
    friend class ::crucible::Cipher;

    PartialSession(::fixy::Box<::fixy::session::RestoredSessionEventLog>&& log, SessionLoadAccount const& account,
                   ::fixy::SegmentList<StepRange>&& gaps) noexcept
        : log_{std::move(log)}, account_{account}, gaps_{std::move(gaps)} {}

    ::fixy::Box<::fixy::session::RestoredSessionEventLog, ::fixy::WithHolder> log_;
    SessionLoadAccount account_{};
    ::fixy::SegmentList<StepRange, ::fixy::WithHolder> gaps_{};
};

// The result of a load of the events of a session.
using SessionLoad = ::fixy::OneOf<GaplessSession, PartialSession>;

}  // namespace cipher
}  // namespace crucible
