#include <crucible/cntp/CongestionControl.h>

// A raw selection under the public source tag is not a declared choice.  The
// tag of a declared choice is keyed, so only a mint of a choice gives one, and
// a copy of the old mint_tagged call does not compile.

int main() {
    namespace cntp = crucible::cntp;

    cntp::DeclaredCcChoice const choice = ::fixy::mint_tagged<::fixy::tags::source::CcAlgorithm>(cntp::CcSelection{
        .algorithm = cntp::CcAlgorithm::Dctcp,
        .kernel_name = cntp::KernelCcName::from("dctcp").expect("the name is a kernel name"),
    });
    (void)choice;
    return 0;
}
