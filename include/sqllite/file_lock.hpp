#pragma once

#include "sqllite/result.hpp"

#include <filesystem>

namespace sqllite {

// FileLock is NOT thread-safe. Caller must provide external synchronization
// (e.g. std::mutex) when used from multiple threads.
class FileLock {
public:
  explicit FileLock(std::filesystem::path dbPath);
  ~FileLock();

  [[nodiscard]] Status tryLock();
  void unlock();
  [[nodiscard]] bool isLocked() const;

  FileLock(const FileLock&) = delete;
  FileLock& operator=(const FileLock&) = delete;

private:
  int fd_ = -1;
  bool locked_ = false;
  std::filesystem::path lockPath_;
};

class FileLockGuard {
public:
  explicit FileLockGuard(FileLock& lock) : lock_(lock) { (void)lock_.tryLock(); }
  ~FileLockGuard() { if (lock_.isLocked()) lock_.unlock(); }

  FileLockGuard(const FileLockGuard&) = delete;
  FileLockGuard& operator=(const FileLockGuard&) = delete;

  [[nodiscard]] bool acquired() const { return lock_.isLocked(); }

private:
  FileLock& lock_;
};

} // namespace sqllite
