#pragma once
#include <fcntl.h>
#include <unistd.h>
namespace sp
{
// On macOS fsync() only reaches the drive's volatile cache; F_FULLFSYNC asks the drive to flush it,
// so a committed save survives power loss. Volumes that refuse F_FULLFSYNC (some network and FUSE
// file systems) fall back to fsync().
inline bool fullSync(int fd)
{
    if (fd < 0)
        return false;
    return ::fcntl(fd, F_FULLFSYNC) == 0 || ::fsync(fd) == 0;
}
} // namespace sp
