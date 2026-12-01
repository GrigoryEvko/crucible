#include <crucible/cntp/CongestionControl.h>

// The key of a declared choice has a private constructor, and its one friend
// is the door of the two mints of a choice.  A file that writes the key at the
// keyed retag does not compile, so no file tags a selection that no mint
// checked.

int main() {
    namespace cntp = crucible::cntp;

    cntp::DeclaredCcChoice const choice = ::fixy::retag<cntp::declared::CcChoice>(
        ::fixy::mint_tagged<::fixy::tags::source::CcAlgorithm>(cntp::CcSelection{
            .algorithm = cntp::CcAlgorithm::Dctcp,
            .kernel_name = cntp::KernelCcName::from("dctcp").expect("the name is a kernel name"),
        }),
        cntp::detail::CcChoiceKey{});
    (void)choice;
    return 0;
}
