#pragma once

#include <QLockFile>

class RunGuard
{
public:
    explicit RunGuard(const QString &lockPath);
    bool tryToRun();
    [[nodiscard]] QLockFile::LockError error() const { return m_lock.error(); }

private:
    QLockFile m_lock;
};
