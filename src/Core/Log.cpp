#include <Core/Log.h>

using namespace CZ;

const CZLogger &LaunchpadLogger() noexcept
{
    static CZLogger logger { "Launchpad", "CZ_LAUNCHPAD_LOG_LEVEL" };
    return logger;
}
