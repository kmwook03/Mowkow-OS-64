#ifndef MOWKOW64_UAPI_UNIX64_H
#define MOWKOW64_UAPI_UNIX64_H

/* Shared kernel/SDK wire ABI. Do not include kernel or libc-private types. */
#define UNIX64_ABI_LEGACY 0
#define UNIX64_ABI_VERSION 1
#define UNIX64_NOTE_NAME "MOWKOW"
#define UNIX64_NOTE_NAMESZ 7
#define UNIX64_NOTE_TYPE 1
#define UNIX64_NOTE_DESCSZ 4
#define UNIX64_SYS_FIRST 0x100
#define UNIX64_SYS_LAST 0x1ff

/* Process syscall numbers; unimplemented operations return -ENOSYS. */
/* Paths: up to 4095 bytes plus NUL (ENAMETOOLONG), components of at most
 * 255 bytes, valid UTF-8 (EILSEQ); empty is ENOENT. Relative paths start at
 * the working directory. ".", ".." and repeated slashes resolve component by
 * component; a non-directory prefix or a trailing slash on a file is ENOTDIR.
 * ext2 is "/" and FAT "/boot", or FAT is "/" on a disk without usable ext2.
 * On FAT only the root's entries are reachable (ENOTSUP inside a
 * subdirectory), with names of at most 159 bytes in its own charset.
 */
#define UNIX64_SYS_EXIT 0x100       /* status */
#define UNIX64_SYS_READ 0x101       /* fd, buffer, count -> signed byte count */
#define UNIX64_SYS_WRITE 0x102      /* fd, buffer, count -> signed byte count */
#define UNIX64_SYS_FORK 0x103       /* -> child PID in parent, 0 in child */
#define UNIX64_SYS_EXECVE 0x104     /* path, argv, envp */
/* pid (> 0, -1 any, 0 own group, < -1 group), int32_t *status, options -> PID */
#define UNIX64_SYS_WAITPID 0x105
#define UNIX64_SYS_GETPID 0x106
#define UNIX64_SYS_GETPPID 0x107
#define UNIX64_SYS_TCB_SET 0x108     /* aligned writable user thread pointer */
#define UNIX64_SYS_ANON_ALLOC 0x109  /* page-multiple size -> zeroed RW address */
#define UNIX64_SYS_ANON_FREE 0x10a   /* exact address, size; internal libc arena */
#define UNIX64_SYS_OPEN 0x10b        /* path, UNIX64_OPEN_* flags, mode -> fd */
#define UNIX64_SYS_CLOSE 0x10c       /* fd */
#define UNIX64_SYS_SEEK 0x10d        /* fd, signed offset, whence -> offset */
#define UNIX64_SYS_ISATTY 0x10e      /* fd -> 0 or negative errno */
#define UNIX64_SYS_FUTEX_WAIT 0x10f  /* private int32 address, value, relative timespec */
#define UNIX64_SYS_FUTEX_WAKE 0x110  /* private int32 address -> number woken */
/* timespec output, UNIX64_CLOCK_* -> 0, 10-ms resolution. Wall time is UTC as
 * the RTC had it at boot; without an RTC it starts at 1970.
 */
#define UNIX64_SYS_CLOCK_GET 0x111
#define UNIX64_CLOCK_MONOTONIC 0
#define UNIX64_CLOCK_REALTIME 1
/* A1 internal signal 32. Not POSIX sigaction/kill/job control.
 * SET(handler, restorer), zero/zero disables; RAISE() calls handler(32, PC),
 * PC being where it interrupted the thread. If that was in another handler, it
 * is called again when that one has returned.
 * Blocked while its handler runs; nested RAISE returns EBUSY. RETURN() is
 * for restorers only, those of SIGACTION handlers included.
 */
#define UNIX64_SYS_SIGNAL_SET 0x112
#define UNIX64_SYS_SIGNAL_RAISE 0x113
#define UNIX64_SYS_SIGNAL_RETURN 0x114
#define UNIX64_SYS_SIGNAL_SEND 0x115 /* positive PID; coalesced, deferred while active */
#define UNIX64_SYS_FCNTL 0x116       /* fd, wire command, argument */
/* oldfd, newfd -> newfd over every slot, stdio included. Invalid source/range
 * is EBADF. Replacement clears CLOEXEC; self-dup keeps it. Failure preserves
 * the target.
 */
#define UNIX64_SYS_DUP2 0x117
/* fd, signed length -> 0. Needs write access (EBADF) and a FAT file (EINVAL);
 * negative is EINVAL, beyond 4 GiB - 1 EFBIG. Growth reads back as zeros and
 * a failed growth is rolled back. The shared offset never moves.
 */
#define UNIX64_SYS_FTRUNCATE 0x118
/* fd -> 0 once all dirty FAT data/metadata and the device cache are flushed.
 * Any access mode; console streams are EINVAL. fdatasync uses the same call.
 * On ext2 a failure is final: the volume takes no more writes (EIO).
 */
#define UNIX64_SYS_FSYNC 0x119
/* -> 0 or the writeback/device errno; libc sync() discards it. Failed
 * writeback keeps dirty data for a later retry.
 */
#define UNIX64_SYS_SYNC 0x11a
/* fd, buffer, count, signed offset -> signed count; the shared offset never
 * moves. Seekable FAT files only (console ESPIPE); negative offset EINVAL.
 * PREAD beyond EOF returns 0; PWRITE beyond EOF or on an APPEND OFD is ENOTSUP.
 */
#define UNIX64_SYS_PREAD 0x11b
#define UNIX64_SYS_PWRITE 0x11c
/* fd or path, struct UNIX_STAT64 * -> 0. FAT has no owners
 * or permission bits: uid/gid are 0 and mode is 0755, minus write bits for the
 * read-only attribute. All three times are the FAT modification time read as
 * UTC (0 if absent), links is 1. Elsewhere reading leaves the access time.
 * blocks counts 512-byte units of the size. FAT's root directory is inode 1. Devices and console
 * stdio are S_IFCHR 0666; stdio reports /dev/tty's inode.
 */
#define UNIX64_SYS_FSTAT 0x11d
#define UNIX64_SYS_STAT 0x11e
#define UNIX64_S_IFMT 0170000
#define UNIX64_S_IFIFO 0010000
#define UNIX64_S_IFCHR 0020000
#define UNIX64_S_IFDIR 0040000
#define UNIX64_S_IFREG 0100000
#define UNIX64_S_IFSOCK 0140000
#define UNIX64_S_ISUID 04000
#define UNIX64_S_ISGID 02000
#define UNIX64_S_ISVTX 01000
/* path, signed length -> 0. FTRUNCATE semantics without an
 * fd: a directory is EISDIR, a read-only file or volume EACCES, as for a
 * writable OPEN. Every open handle to the file sees the new size.
 */
#define UNIX64_SYS_TRUNCATE 0x11f
/* path -> 0: the directory becomes the working directory, inherited by fork
 * and kept across exec. ENOTDIR for a file. No FCHDIR until directories open.
 */
#define UNIX64_SYS_CHDIR 0x120
/* buffer, size -> length including NUL of the canonical working directory
 * ("/" first). ERANGE if size is smaller; the buffer is untouched then.
 */
#define UNIX64_SYS_GETCWD 0x121
/* path -> 0. UNLINK drops a file's name; an open file keeps its data until
 * closed. RMDIR removes an empty directory. MKDIR (path, mode) makes one;
 * the umask applies to mode. RENAME (old, new) replaces a
 * file, or an empty directory with a directory, atomically for other
 * callers. LINK (old, new) adds a name for a file; both paths of RENAME and
 * LINK must be on one filesystem (EXDEV). MKDIR and RMDIR accept trailing
 * slashes. Filesystems without these are ENOTSUP (FAT and /tmp for now).
 */
#define UNIX64_SYS_UNLINK 0x122
#define UNIX64_SYS_RMDIR 0x123
#define UNIX64_SYS_MKDIR 0x124
#define UNIX64_SYS_RENAME 0x125
#define UNIX64_SYS_LINK 0x126
/* int32_t fds[2] (read end, write end), flags of CLOEXEC and NONBLOCK -> 0.
 * 64 KiB; writes up to 4096 bytes are atomic. Reading an empty pipe is EOF
 * once every write descriptor is closed; writing without a reader is EPIPE.
 */
#define UNIX64_SYS_PIPE 0x127
#define UNIX64_PIPE_CLOEXEC 1
#define UNIX64_PIPE_NONBLOCK 2
/* number, const struct UNIX_SIGACTION64 *, struct UNIX_SIGACTION64 *old -> 0.
 * Either pointer may be null. KILL and STOP are EINVAL. A handler is called
 * as f(number) and returns to the restorer, which issues SIGNAL_RETURN.
 */
#define UNIX64_SYS_SIGACTION 0x128
/* how, set -> the previous set. Sets hold bit number - 1. */
#define UNIX64_SYS_SIGMASK 0x129
#define UNIX64_SYS_SIGPENDING 0x12a  /* -> blocked signals that are pending */
#define UNIX64_SYS_SIGSUSPEND 0x12b  /* set -> EINTR after a handler ran */
/* pid (> 0, 0 own group, -1 every other process, < -1 group), number or 0. */
#define UNIX64_SYS_KILL 0x12c
#define UNIX64_SYS_SETPGID 0x12d     /* pid or 0, pgid or 0 -> 0 */
#define UNIX64_SYS_GETPGID 0x12e     /* pid or 0 -> pgid */
#define UNIX64_SYS_SETSID 0x12f      /* -> new session ID */
#define UNIX64_SYS_GETSID 0x130      /* pid or 0 -> session ID */
/* fd, UNIX64_TTY_* operation, argument, when -> 0 unless noted. ENOTTY for other
 * files and, for the groups, a terminal that is not the caller's; EIO once it
 * has hung up. A background group that changes a terminal gets SIGTTOU.
 */
#define UNIX64_SYS_TTY_CONTROL 0x131
/* struct UNIX_POLL64 *, count, milliseconds (< 0 for no limit), const uint64_t *
 * signal set for the time of the wait or NULL -> entries with results. Files
 * that never block are always ready. A handler ends it with EINTR, whatever
 * its flags; a stop does not. At most 32 entries; none makes it a sleep.
 */
#define UNIX64_SYS_POLL 0x132
/* entry, stack end (16-aligned), thread pointer as for TCB_SET, argument -> ID
 * of a thread that calls entry(argument) there with the caller's signal mask.
 * It must not return from entry. EAGAIN beyond 16 threads.
 */
#define UNIX64_SYS_THREAD_CREATE 0x133
/* int32 address or 0: the thread ends; once it no longer needs its stack or
 * thread pointer, 1 is stored there and FUTEX_WAKE follows. A process ends with
 * status 0 when its last thread does so; EXIT and a fatal signal end them all.
 */
#define UNIX64_SYS_THREAD_EXIT 0x134
#define UNIX64_SYS_THREAD_ID 0x135   /* -> ID, the process's for its first thread */
#define UNIX64_SYS_THREAD_KILL 0x136 /* ID in this process, number, 32 or 0 -> 0 */
/* address, length, PROT_*, flags of either SHARED or PRIVATE and optionally
 * FIXED, descriptor, offset -> the address. With ANONYMOUS it is zeroed memory,
 * else that of a regular file (ENODEV), open for reading, and for writing if
 * SHARED with WRITE (EACCES). ENXIO: whole pages beyond the file's end. PRIVATE
 * takes a copy at once. SHARED ones of a file, and its reads and writes, agree;
 * they end with the pages the first one found, ENOMEM. Without FIXED, address is
 * a hint. Mappings lie in 256 MiB of their own: FIXED, MUNMAP and MPROTECT are
 * EINVAL elsewhere. WRITE with EXEC is ENOTSUP, a SHARED EXEC mapping EINVAL.
 * ENOMEM beyond 64 MiB or 256 mappings in a process. Fork copies PRIVATE ones.
 * A call that sleeps while its buffer is unmapped or replaced ends in EFAULT.
 */
#define UNIX64_SYS_MMAP 0x137
#define UNIX64_SYS_MUNMAP 0x138      /* address, length -> 0; holes are fine */
#define UNIX64_SYS_MPROTECT 0x139    /* address, length, PROT_* -> 0; ENOMEM for a hole */
/* struct UNIX_ITIMER64 *new or 0, *old or 0 -> 0. SIGALRM goes to the process
 * after `value` and then every `interval`, never early; a zero value stops it.
 * `old` is what was left. Exec keeps the timer, a forked child has none.
 */
#define UNIX64_SYS_ITIMER 0x13a
/* address, length, MS_SYNC or MS_ASYNC -> 0. Both write SHARED mappings to
 * their files, SYNC also to the device. So do munmap, exec and exit, of the
 * last mapping of a file. ENOMEM for a hole.
 */
#define UNIX64_SYS_MSYNC 0x13b
#define UNIX64_MS_ASYNC 1
#define UNIX64_MS_INVALIDATE 2
#define UNIX64_MS_SYNC 4
/* struct UNIX_CREDENTIALS64 *output -> 0 */
#define UNIX64_SYS_CREDENTIALS 0x13c
/* UNIX64_IDS_*, real, effective, saved ID, 32-bit all ones to keep one -> 0.
 * Without effective user ID 0 each must be one the process has now (EPERM).
 * All threads change at once; a call in progress ends as it began. Exec makes
 * the effective IDs the saved ones, fork copies everything.
 */
#define UNIX64_SYS_SET_IDS 0x13d
#define UNIX64_IDS_USER 0
#define UNIX64_IDS_GROUP 1
/* count, const uint32_t *groups -> 0; for effective user ID 0 only (EPERM). */
#define UNIX64_SYS_SET_GROUPS 0x13e
#define UNIX64_GROUPS_MAX 16
/* Files belong to a user and a group; mode has rwx for the owner, the group
 * and the rest, and of these the first that fits a caller decides. Opening,
 * running, searching directories and changing names in them need permission
 * (EACCES) of the effective IDs. In a sticky directory only the owner of the
 * file or directory removes a name (EPERM). User ID 0 passes, but runs only
 * what somebody may run. Set-ID programs that would change an ID do not run
 * (ENOTSUP).
 */
/* new mask -> old mask, 022 at first; fork copies it, exec keeps it. Its bits
 * are off in the mode of what OPEN and MKDIR create.
 */
#define UNIX64_SYS_UMASK 0x13f
/* path or fd, mode (07777 bits) -> 0 for the owner or user ID 0 (EPERM).
 * ENOTSUP where modes do not exist: FAT, pipes, standard streams.
 */
#define UNIX64_SYS_CHMOD 0x140
#define UNIX64_SYS_FCHMOD 0x141
/* path or fd, uid, gid, 32-bit all ones to keep one -> 0. Only user ID 0 gives
 * a file away; its owner may choose among its own groups (EPERM). Clears the
 * set-ID bits. ENOTSUP as above.
 */
#define UNIX64_SYS_CHOWN 0x142
#define UNIX64_SYS_FCHOWN 0x143
/* path, UNIX64_ACCESS_* bits or 0 for existence -> 0, EACCES, or EROFS for
 * writing to a read-only volume. Goes by the real IDs, with
 * UNIX64_ACCESS_EFFECTIVE by the effective ones.
 */
#define UNIX64_SYS_ACCESS 0x144
#define UNIX64_ACCESS_READ 4
#define UNIX64_ACCESS_WRITE 2
#define UNIX64_ACCESS_EXEC 1
#define UNIX64_ACCESS_EFFECTIVE 0x200
/* Sockets. Reading and writing one are RECEIVE and SEND without flags; a wrong
 * descriptor is ENOTSOCK. Local addresses are paths of socket files in /tmp,
 * ENOTSUP elsewhere; BIND makes the file, unlink removes it, and CONNECT needs
 * write permission. A socket never bound has a local address without a path.
 */
/* UNIX64_AF_*, UNIX64_SOCK_* with its flags, protocol or 0 -> fd */
#define UNIX64_SYS_SOCKET 0x145
/* as SOCKET, int32_t fds[2] -> 0; UNIX64_AF_LOCAL only */
#define UNIX64_SYS_SOCKETPAIR 0x146
/* fd, const struct UNIX_ADDRESS64 * -> 0 */
#define UNIX64_SYS_BIND 0x147
/* fd, connections to keep until ACCEPT, at most 16 -> 0 */
#define UNIX64_SYS_LISTEN 0x148
/* fd, struct UNIX_ADDRESS64 *peer or 0, UNIX64_SOCK_* flags -> fd */
#define UNIX64_SYS_ACCEPT 0x149
/* as BIND. ECONNREFUSED without a listener. It waits while a local listener
 * has no room (EAGAIN if NONBLOCK).
 */
#define UNIX64_SYS_CONNECT 0x14a
/* fd, UNIX64_SHUT_* -> 0 */
#define UNIX64_SYS_SHUTDOWN 0x14b
/* fd, struct UNIX_MESSAGE64 *, UNIX64_MSG_* -> signed byte count. RECEIVE sets
 * the address and flags of the record.
 */
#define UNIX64_SYS_SEND 0x14c
#define UNIX64_SYS_RECEIVE 0x14d
/* fd, struct UNIX_ADDRESS64 *, 0 for its own or 1 for the peer's -> 0 */
#define UNIX64_SYS_SOCKET_NAME 0x14e
/* fd, UNIX64_SO_*, int64_t *value, 0 to read or 1 to write -> 0. ENOPROTOOPT for
 * an option that the socket does not have.
 */
#define UNIX64_SYS_SOCKET_OPTION 0x14f
/* fd, struct UNIX_DIRENT64 * -> 1 entry, 0 at end, or negative errno.
 * Only successful delivery advances the open file's shared position.
 */
#define UNIX64_SYS_READDIR 0x150

/* Window sessions and system status. No arguments. Shutdown requires root. */
#define UNIX64_SYS_NEW_WINDOW 0x151
#define UNIX64_SYS_POWEROFF 0x152
#define UNIX64_SYS_FREE_KIB 0x153
#define UNIX64_SYS_TASK_COUNT 0x154
#define UNIX64_ADDRESS_PATH 108
#define UNIX64_AF_LOCAL 1
#define UNIX64_AF_INET 2
#define UNIX64_SOCK_STREAM 1
#define UNIX64_SOCK_DATAGRAM 2
#define UNIX64_SOCK_CLOEXEC 0x100
#define UNIX64_SOCK_NONBLOCK 0x200
#define UNIX64_SHUT_READ 0
#define UNIX64_SHUT_WRITE 1
#define UNIX64_SHUT_BOTH 2
#define UNIX64_MSG_PEEK 1
#define UNIX64_MSG_DONTWAIT 2
#define UNIX64_MSG_WAITALL 4
#define UNIX64_MSG_NOSIGNAL 8    /* EPIPE without SIGPIPE */
#define UNIX64_MSG_TRUNCATED 16  /* out: the rest of a datagram is lost */
#define UNIX64_SO_ERROR 1        /* reading clears it */
#define UNIX64_SO_TYPE 2         /* these three can only be read */
#define UNIX64_SO_DOMAIN 3
#define UNIX64_SO_LISTENING 4
#define UNIX64_SO_RECEIVE_TIMEOUT 5  /* milliseconds, 0 for none; then EAGAIN */
#define UNIX64_SO_SEND_TIMEOUT 6
#define UNIX64_SO_REUSE_ADDRESS 7    /* from here on INET only; 0 or 1 */
#define UNIX64_SO_KEEP_ALIVE 8
#define UNIX64_SO_BROADCAST 9
#define UNIX64_SO_NO_DELAY 10        /* streams only */
#define UNIX64_SO_RECEIVE_BUFFER 11  /* bytes; a write is accepted and changes nothing */
#define UNIX64_SO_SEND_BUFFER 12
#define UNIX64_PROT_READ 1
#define UNIX64_PROT_WRITE 2
#define UNIX64_PROT_EXEC 4
#define UNIX64_MAP_SHARED 1
#define UNIX64_MAP_PRIVATE 2
#define UNIX64_MAP_FIXED 0x10
#define UNIX64_MAP_ANONYMOUS 0x20
#define UNIX64_POLLIN 1
#define UNIX64_POLLOUT 4
#define UNIX64_POLLERR 8         /* these three come unasked */
#define UNIX64_POLLHUP 16
#define UNIX64_POLLNVAL 32

#define UNIX64_SIGHUP 1
#define UNIX64_SIGINT 2
#define UNIX64_SIGQUIT 3
#define UNIX64_SIGILL 4
#define UNIX64_SIGTRAP 5
#define UNIX64_SIGABRT 6
#define UNIX64_SIGBUS 7
#define UNIX64_SIGFPE 8
#define UNIX64_SIGKILL 9
#define UNIX64_SIGUSR1 10
#define UNIX64_SIGSEGV 11
#define UNIX64_SIGUSR2 12
#define UNIX64_SIGPIPE 13
#define UNIX64_SIGALRM 14
#define UNIX64_SIGTERM 15
#define UNIX64_SIGCHLD 17
#define UNIX64_SIGCONT 18
#define UNIX64_SIGSTOP 19
#define UNIX64_SIGTSTP 20
#define UNIX64_SIGTTIN 21
#define UNIX64_SIGTTOU 22
#define UNIX64_SIGURG 23
#define UNIX64_SIGWINCH 28

#define UNIX64_SIG_DFL 0
#define UNIX64_SIG_IGN 1
#define UNIX64_SIG_BLOCK 0
#define UNIX64_SIG_UNBLOCK 1
#define UNIX64_SIG_SETMASK 2
#define UNIX64_SA_NOCLDSTOP 0x1U
#define UNIX64_SA_NOCLDWAIT 0x2U
/* Reissue an interrupted READ, WRITE, WAITPID, ACCEPT, CONNECT, SEND or RECEIVE;
 * others report EINTR.
 */
#define UNIX64_SA_RESTART 0x10000000U
#define UNIX64_SA_NODEFER 0x40000000U
#define UNIX64_SA_RESETHAND 0x80000000U
/* Wire commands are independent of libc's F_* values. GETFD ignores argument;
 * SETFD accepts only FD_CLOEXEC bits. Unsupported commands return EINVAL.
 */
#define UNIX64_F_GETFD 1
#define UNIX64_F_SETFD 2
/* Any open source; out-of-range minimum is EINVAL.
 * Returns the lowest free FD >= minimum, or EMFILE when no slot remains.
 * DUPFD clears CLOEXEC; DUPFD_CLOEXEC sets it. Both share the source offset.
 */
#define UNIX64_F_DUPFD 3
#define UNIX64_F_DUPFD_CLOEXEC 4
/* Per-OFD status word, shared by dup/fork aliases. GETFL ignores argument and
 * returns an FL access mode plus APPEND/NONBLOCK. SETFL ignores access-mode
 * bits, replaces APPEND/NONBLOCK and rejects other bits with EINVAL.
 * FL values are not open flags.
 */
#define UNIX64_F_GETFL 5
#define UNIX64_F_SETFL 6
#define UNIX64_FL_RDONLY 0
#define UNIX64_FL_WRONLY 1
#define UNIX64_FL_RDWR 2
#define UNIX64_FL_ACCMODE 3
#define UNIX64_FL_APPEND 4
#define UNIX64_FL_NONBLOCK 8
#define UNIX64_FD_CLOEXEC 1
/* OPEN flags: no access bit is read-only; WRONLY and RDWR are exclusive.
 * CREAT/TRUNC need write access;
 * CREAT alone opens an existing file; CREAT|EXCL makes an existing name
 * EEXIST, and EXCL without CREAT is EINVAL. APPEND sets UNIX64_FL_APPEND.
 * With MODE the third argument has the permission bits of a file that CREAT
 * makes, else they are 0666; the umask applies.
 * Other bits are EINVAL.
 */
#define UNIX64_OPEN_CLOEXEC 1
#define UNIX64_OPEN_WRONLY 2
#define UNIX64_OPEN_RDWR 4
#define UNIX64_OPEN_CREAT 8
#define UNIX64_OPEN_TRUNC 16
#define UNIX64_OPEN_APPEND 32
#define UNIX64_OPEN_EXCL 64
#define UNIX64_OPEN_MODE 256
/* Require a directory, read-only. Plain OPEN still refuses directories. */
#define UNIX64_OPEN_DIRECTORY 512
#define UNIX64_TTY_GETATTR 1     /* struct UNIX_TERMIOS64 * */
/* struct UNIX_TERMIOS64 *, when: TCSANOW, TCSADRAIN, TCSAFLUSH. Bits that are
 * not supported are dropped and read back as 0.
 */
#define UNIX64_TTY_SETATTR 2
#define UNIX64_TTY_FLUSH 3       /* TCIFLUSH, TCOFLUSH, TCIOFLUSH */
#define UNIX64_TTY_FLOW 4        /* TCOOFF, TCOON, TCIOFF, TCION */
#define UNIX64_TTY_DRAIN 5
#define UNIX64_TTY_GETPGRP 6     /* -> foreground group */
#define UNIX64_TTY_SETPGRP 7     /* group of the caller's session, else EPERM */
#define UNIX64_TTY_GETSIZE 8     /* struct UNIX_WINSIZE64 * */
#define UNIX64_TTY_SETSIZE 9
#define UNIX64_TTY_GETSID 10     /* -> session */
/* A session leader without a terminal takes one that no session has; EPERM
 * otherwise. Leaving sends SIGHUP and SIGCONT to the foreground group. The end of
 * the leader leaves a pseudoterminal too. Opening a terminal never takes it.
 */
#define UNIX64_TTY_CONTROL_SET 11
#define UNIX64_TTY_CONTROL_LEAVE 12
/* -> N of /dev/pts/N, on it or on the master that opening /dev/ptmx made. The
 * master reads what programs write and types what it writes; EIO when they have
 * all closed the terminal. Closing it hangs the terminal up. ENOTTY for others.
 */
#define UNIX64_TTY_NUMBER 13
#define UNIX64_TCSAFLUSH 2
#define UNIX64_TCOFLUSH 1
#define UNIX64_TCIOFLUSH 2
#define UNIX64_TCOOFF 0
#define UNIX64_TCOON 1
#define UNIX64_TCION 3

/* Supported termios bits and indices, equal to libc's. */
#define UNIX64_INLCR 0100
#define UNIX64_IGNCR 0200
#define UNIX64_ICRNL 0400
#define UNIX64_IXON 02000
#define UNIX64_IXANY 04000
#define UNIX64_IXOFF 010000      /* kept, without effect */
#define UNIX64_IUTF8 040000
#define UNIX64_OPOST 1
#define UNIX64_ONLCR 4
#define UNIX64_CS8 060
#define UNIX64_CREAD 0200
#define UNIX64_CBAUD 010017      /* any speed is kept, without effect */
#define UNIX64_B38400 017
#define UNIX64_ISIG 1
#define UNIX64_ICANON 2
#define UNIX64_ECHO 010
#define UNIX64_ECHOE 020
#define UNIX64_ECHOK 040
#define UNIX64_ECHONL 0100
#define UNIX64_NOFLSH 0200
#define UNIX64_TOSTOP 0400
#define UNIX64_ECHOCTL 01000
#define UNIX64_IEXTEN 0100000    /* kept, without effect */
#define UNIX64_VINTR 0
#define UNIX64_VQUIT 1
#define UNIX64_VERASE 2
#define UNIX64_VKILL 3
#define UNIX64_VEOF 4
#define UNIX64_VTIME 5
#define UNIX64_VMIN 6
#define UNIX64_VSTART 8
#define UNIX64_VSTOP 9
#define UNIX64_VSUSP 10
#define UNIX64_VEOL 11
#define UNIX64_NCCS 32

#define UNIX64_WAIT_NOHANG 1
#define UNIX64_WAIT_UNTRACED 2
#define UNIX64_WAIT_CONTINUED 8
/* Status: exit code << 8, or the fatal signal, or a stop's signal << 8 | 0x7f,
 * or this.
 */
#define UNIX64_WAIT_CONTINUED_STATUS 0xffff

#define UNIX64_ENOEXEC 8
#define UNIX64_ENOSYS 38
#define UNIX64_ERRNO_MAX 4095
#define UNIX64_PAGE_SIZE 4096

#ifndef __ASSEMBLER__
#include <stddef.h>
#include <stdint.h>

/* Pointers on the wire are uint64_t user addresses, never kernel pointers.
 * Sysdeps convert these records field by field to libc structures. Callers
 * zero reserved fields; the kernel never exports its padding or private data.
 */
struct UNIX_TERMIOS64 {
	uint32_t iflag;
	uint32_t oflag;
	uint32_t cflag;
	uint32_t lflag;
	/* 0 disables a control character. */
	uint8_t cc[UNIX64_NCCS];
};

struct UNIX_POLL64 {
	int32_t fd;         /* negative: skipped */
	int16_t events, results;
};

/* Port and address have network byte order; the path ends with a NUL. */
struct UNIX_ADDRESS64 {
	uint16_t family;
	uint16_t port;
	uint32_t address;
	char path[UNIX64_ADDRESS_PATH];
	uint32_t reserved;
};

struct UNIX_MESSAGE64 {
	uint64_t buffer;
	uint64_t size;
	/* Family 0 for none. */
	struct UNIX_ADDRESS64 address;
	uint32_t flags;
	uint32_t reserved;
};

struct UNIX_WINSIZE64 {
	uint16_t rows;
	uint16_t columns;
	uint16_t pixel_width;
	uint16_t pixel_height;
};

struct UNIX_SIGACTION64 {
	uint64_t handler;
	uint64_t restorer;
	uint32_t mask;
	uint32_t flags;
};

#define UNIX64_ID_REAL 0
#define UNIX64_ID_EFFECTIVE 1
#define UNIX64_ID_SAVED 2
struct UNIX_CREDENTIALS64 {
	uint32_t uid[3];
	uint32_t gid[3];
	uint32_t group_count;
	uint32_t groups[UNIX64_GROUPS_MAX];
};
struct UNIX_TIMESPEC64 {
	int64_t seconds;
	int64_t nanoseconds;
};

struct UNIX_ITIMER64 {
	struct UNIX_TIMESPEC64 interval;
	struct UNIX_TIMESPEC64 value;
};

struct UNIX_DIRENT64 {
	uint64_t inode;
	int64_t next;
	uint32_t type; /* UNIX64_S_IF* */
	uint32_t reserved;
	char name[256];
};

struct UNIX_STAT64 {
	uint64_t device;
	uint64_t inode;
	uint64_t links;
	uint64_t special_device;
	int64_t size;
	int64_t blocks;
	uint32_t mode;
	uint32_t uid;
	uint32_t gid;
	uint32_t block_size;
	struct UNIX_TIMESPEC64 access_time;
	struct UNIX_TIMESPEC64 modify_time;
	struct UNIX_TIMESPEC64 change_time;
	uint64_t reserved[2];
};

#ifdef __cplusplus
#define UNIX64_ASSERT(condition, message) static_assert(condition, message)
#else
#define UNIX64_ASSERT(condition, message) _Static_assert(condition, message)
#endif
UNIX64_ASSERT(sizeof(void *) == 8 && sizeof(long) == 8, "UNIX v1 requires LP64");
UNIX64_ASSERT(sizeof(struct UNIX_TIMESPEC64) == 16, "timespec wire size");
UNIX64_ASSERT(offsetof(struct UNIX_TIMESPEC64, nanoseconds) == 8, "timespec ns");
UNIX64_ASSERT(sizeof(struct UNIX_ADDRESS64) == 120, "socket address wire size");
UNIX64_ASSERT(sizeof(struct UNIX_MESSAGE64) == 144, "message wire size");
UNIX64_ASSERT(sizeof(struct UNIX_DIRENT64) == 280, "directory entry wire size");
UNIX64_ASSERT(offsetof(struct UNIX_DIRENT64, name) == 24, "directory entry name");
UNIX64_ASSERT(sizeof(struct UNIX_STAT64) == 128, "stat wire size");
UNIX64_ASSERT(offsetof(struct UNIX_STAT64, device) == 0, "stat device");
UNIX64_ASSERT(offsetof(struct UNIX_STAT64, inode) == 8, "stat inode");
UNIX64_ASSERT(offsetof(struct UNIX_STAT64, links) == 16, "stat links");
UNIX64_ASSERT(offsetof(struct UNIX_STAT64, special_device) == 24, "stat rdev");
UNIX64_ASSERT(offsetof(struct UNIX_STAT64, size) == 32, "stat size");
UNIX64_ASSERT(offsetof(struct UNIX_STAT64, blocks) == 40, "stat blocks");
UNIX64_ASSERT(offsetof(struct UNIX_STAT64, mode) == 48, "stat mode");
UNIX64_ASSERT(offsetof(struct UNIX_STAT64, uid) == 52, "stat uid");
UNIX64_ASSERT(offsetof(struct UNIX_STAT64, gid) == 56, "stat gid");
UNIX64_ASSERT(offsetof(struct UNIX_STAT64, block_size) == 60, "stat block size");
UNIX64_ASSERT(offsetof(struct UNIX_STAT64, access_time) == 64, "stat atime");
UNIX64_ASSERT(offsetof(struct UNIX_STAT64, modify_time) == 80, "stat mtime");
UNIX64_ASSERT(offsetof(struct UNIX_STAT64, change_time) == 96, "stat ctime");
UNIX64_ASSERT(offsetof(struct UNIX_STAT64, reserved) == 112, "stat reserved");
#undef UNIX64_ASSERT

/* mlibc sysdeps return positive errno and put successful data in out params. */
static inline int unix64_result_errno(int64_t result)
{
	return result < 0 && result >= -UNIX64_ERRNO_MAX ? (int) -result : 0;
}
#endif

#endif
