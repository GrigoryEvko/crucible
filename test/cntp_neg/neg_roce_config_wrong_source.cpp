// A config tagged with another source is not a RoCE config.  The tag is
// part of the type, and no conversion runs between two tags, so an External
// config does not reach the apply path that takes a declared one.

#include <crucible/cntp/RoceConfig.h>

// apply_roce_config is a stub that carries [[deprecated]].  The suppression
// keeps that warning from failing this translation unit, so the only error
// left is the refused binding.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"

int main() {
    auto iface = crucible::cntp::NicInterfaceName::from("eth0").expect("eth0 is an interface name");
    auto external = ::fixy::mint_tagged<::fixy::tags::source::External>(crucible::cntp::RoceConfig{.interface = iface});
    auto result = crucible::cntp::apply_roce_config(external);
    return result.is_ok() ? 0 : 1;
}

#pragma GCC diagnostic pop
