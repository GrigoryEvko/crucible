// The word of a choice is a LabelWord of fixy/session/LabelWord.h, and not
// a number.  A write that takes the word as std::size_t has no write shape
// of a word, so the select refuses it with the reason of the word shape.  A
// value of a channel and a word of the channel then cannot stand as one type.

#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <cstddef>
#include <utility>

namespace s = ::fixy::session;

namespace neg_sess_select_writes_a_raw_word_types {
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    std::size_t last_word = 0;
};
using Choice = s::Select<s::End, s::End>;
}  // namespace neg_sess_select_writes_a_raw_word_types

using namespace neg_sess_select_writes_a_raw_word_types;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Choice>(ctx, Wire{});
    auto at_end = std::move(head).select<1>([](Wire& wire, std::size_t word) noexcept {
        wire.last_word = word;
        return true;
    });
    static_cast<void>(std::move(at_end).close());
    return 0;
}
