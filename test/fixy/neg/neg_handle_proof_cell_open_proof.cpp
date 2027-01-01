// A cell whose proof each thread can build.  The proof states thread_bound{} and
// not_shareable{}, but its constructor is public.  So a second thread builds a proof of its
// own and opens the cell beside the owner thread.  The constructor of the cell checks that
// each door takes a proof of one owner thread, so no program builds this cell (the build of
// a token of foundation/Transfer.h).

#include <fixy/handle/ProofCell.h>
#include <foundation/Transfer.h>

class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] OpenProof final {
public:
    OpenProof() noexcept {}
    OpenProof(OpenProof const&) = delete("a proof names the one owner thread of the cell");
    OpenProof& operator=(OpenProof const&) = delete("a proof names the one owner thread of the cell");
    ~OpenProof() {}
};

int main() {
    ::fixy::handle::ProofCell<int, OpenProof> cell{1};
    return cell.with(OpenProof{}, [](int& value) noexcept { return value; });
}
