// Each write of the cell takes the proof of the one writer that the token of
// the publishing stage makes, and only the token makes it.  A stage that is
// not the publisher builds the proof to bump the counter, so a reader could
// be released before the side effects the count announces.

#include <fixy/handle/PublishCommit.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>

struct CommitTag {};
struct PublishingStage;

class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] Publisher final {
    Publisher() noexcept {}
    friend struct PublishingStage;

public:
    Publisher(Publisher const&) = delete("a publisher token names the one writer of the cell");
};

struct OtherStage {
    template <class Cell>
    static void bump(Cell& cell) noexcept {
        (void)cell.bump(::foundation::SoleWriterProof<Publisher, CommitTag>{});
    }
};

int main() {
    fixy::handle::PublishCommitCell<CommitTag, Publisher> cell;
    OtherStage::bump(cell);
    return 0;
}
