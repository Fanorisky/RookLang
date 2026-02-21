#pragma once

#if defined(_WIN32)
#include <dirent.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <sys/stat.h>

#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif
#ifndef O_DIRECTORY
#define O_DIRECTORY 0x10000
#endif
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0x20000
#endif
#ifndef AT_SYMLINK_NOFOLLOW
#define AT_SYMLINK_NOFOLLOW 0x100
#endif
#ifndef S_IFLNK
#define S_IFLNK 0120000
#endif
#ifndef S_ISLNK
#define S_ISLNK(mode) (((mode) & S_IFMT) == S_IFLNK)
#endif
#ifndef LOCK_EX
#define LOCK_EX 2
#endif
#ifndef LOCK_UN
#define LOCK_UN 8
#endif

extern "C" {
int rook_open(const char* path, int flags, ...);
int rook_lstat(const char* path, struct stat* st);
DIR* rook_fdopendir(int fd);
int rook_closedir(DIR* dir);
int rook_fstatat(int dirfd, const char* name, struct stat* st, int flags);
int rook_flock(int fd, int operation);
int rook_link(const char* source, const char* link);
int rook_rename(const char* source, const char* destination);
}
inline int rook_fsync(int fd) { return _commit(fd); }
inline int rook_getuid() { return 0; }

#define open rook_open
#define lstat rook_lstat
#define fdopendir rook_fdopendir
#define closedir rook_closedir
#define fstatat rook_fstatat
#define flock rook_flock
#define fsync rook_fsync
#define getpid _getpid
#define getuid rook_getuid
#define link rook_link
#endif
