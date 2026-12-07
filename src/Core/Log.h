#ifndef LAUNCHPAD_LOG_H
#define LAUNCHPAD_LOG_H

#include <CZ/Core/CZLogger.h>

/// Launchpad's logger (CZ_LAUNCHPAD_LOG_LEVEL).
#define Log LaunchpadLogger()

/// See Log.
const CZ::CZLogger &LaunchpadLogger() noexcept;

#endif // LAUNCHPAD_LOG_H
