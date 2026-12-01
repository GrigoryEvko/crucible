#include <crucible/cog/NicConfig.h>

namespace crucible::cog::nic {

// A declared configuration comes only from a mint of NicConfig.h, which ran
// its validator, so the apply doors below do not run it again.

::fixy::Result<::fixy::Unit, NicConfigError> apply_config(DeclaredNicConfig config) noexcept {
    if (!config.value().allow_privileged_apply) {
        return ::fixy::err(NicConfigError::PrivilegedApplyDeferred);
    }
    return ::fixy::err(NicConfigError::PrivilegedBackendUnavailable);
}

::fixy::Result<::fixy::Unit, NicConfigError> apply_ethtool(DeclaredEthtoolConfig config) noexcept {
    static_cast<void>(config);
    return ::fixy::err(NicConfigError::PrivilegedApplyDeferred);
}

::fixy::Result<::fixy::Unit, NicConfigError> apply_qdisc(DeclaredQdiscConfig config) noexcept {
    static_cast<void>(config);
    return ::fixy::err(NicConfigError::PrivilegedApplyDeferred);
}

::fixy::Result<::fixy::Unit, NicConfigError> apply_sysctl(DeclaredSysctlConfig config) noexcept {
    static_cast<void>(config);
    return ::fixy::err(NicConfigError::PrivilegedApplyDeferred);
}

::fixy::Result<DeclaredNicConfig, NicConfigError> query_current(CogIdentity identity,
                                                                cntp::NicInterfaceName interface) noexcept {
    static_cast<void>(interface);
    if (identity.uuid.is_zero()) {
        return ::fixy::err(NicConfigError::ZeroCog);
    }
    if (identity.kind != CogKind::NicPort) {
        return ::fixy::err(NicConfigError::NonNicCog);
    }
    return ::fixy::err(NicConfigError::QueryDeferred);
}

}  // namespace crucible::cog::nic
