#include "sqllite/file_lock.hpp"
#include "sqllite/result.hpp"

#include <cerrno>
#include <fcntl.h>
#include <filesystem>
#include <unistd.h>

#include <cstring>
#include <string>
#include <utility>

namespace sqllite {

FileLock::FileLock(std::filesystem::path dbPath)
  : lockPath_(std::move(dbPath))
{
  lockPath_ += ".lock";
}

FileLock::~FileLock()
{
  if (locked_) {
    unlock();
  }
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
}

Status FileLock::tryLock()
{
  if (locked_) {
    return Status::ok();
  }

  if (fd_ < 0) {
    fd_ = ::open(lockPath_.c_str(), O_WRONLY | O_CREAT, 0644);
    if (fd_ < 0) {
      return Status::error("failed to create lock file: " + std::string(std::strerror(errno)));
    }
  }

  struct flock fl;
  std::memset(&fl, 0, sizeof(fl));
  fl.l_type = F_WRLCK;
  fl.l_whence = SEEK_SET;
  fl.l_start = 0;
  fl.l_len = 0;

  if (::fcntl(fd_, F_SETLK, &fl) == -1) {
    return Status::error("database is locked");
  }

  locked_ = true;
  return Status::ok();
}

void FileLock::unlock()
{
  if (!locked_ || fd_ < 0) {
    return;
  }

  struct flock fl;
  std::memset(&fl, 0, sizeof(fl));
  fl.l_type = F_UNLCK;
  fl.l_whence = SEEK_SET;
  fl.l_start = 0;
  fl.l_len = 0;

  if (::fcntl(fd_, F_SETLK, &fl) == -1) {
    locked_ = false;
    return;
  }
  locked_ = false;
}

bool FileLock::isLocked() const
{
  return locked_;
}

} // namespace sqllite
