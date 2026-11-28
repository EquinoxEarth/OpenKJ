#include "runguard.h"

RunGuard::RunGuard(const QString &lockPath)
    : m_lock(lockPath)
{
    // Shows can run indefinitely. Use the owning process to detect a stale lock.
    m_lock.setStaleLockTime(0);
}

bool RunGuard::tryToRun()
{
    return m_lock.tryLock(0);
}
