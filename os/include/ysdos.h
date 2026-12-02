/* ============================================================
 * YSD9000_poc  os/include/ysdos.h
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-03  SYS_EXEC/PUTDATA/GETDATA, block and file system protocols, fs client API.
 *   0.1.0  2026-10-03  Added SYS_SHUTDOWN (20) to match os/kernel/defs.fs.
 *   0.1.0  2026-10-04  Process server protocol, SYS_SETPM/SYS_REAP, F_EXEC.
 *   0.1.0  2026-10-04  Memory server protocol, pager calls, F_MEM.
 *   0.1.0  2026-10-04  Shared memory protocol and calls.
 *   0.1.0  2026-10-04  FS_PROG, SYS_ROMREAD, ysd_fs_prog, ysd_taskflags.
 *   0.1.0  2026-10-18  BLK_WRITE; FS_CREATE/WRITE/TRUNC/UNLINK/RENAME, FS_STATFS, new error codes, ysd_fs_create/write/... (YFS version 2).
 * ============================================================ */
/* SORA user API for C programs (system calls over IPC, console service protocol). */
#ifndef _YSDOS_H
#define _YSDOS_H

typedef struct { int tag, w1, w2, w3; } ysd_msg_t;      /* message = r2..r5 */

/* system call numbers (os/kernel/defs.fs) */
#define SYS_SEND 0
#define SYS_RECV 1
#define SYS_CALL 2
#define SYS_REPLY 3
#define SYS_REPLYRECV 4
#define SYS_YIELD 5
#define SYS_EXIT 6
#define SYS_SLEEP 7
#define SYS_TICKS 8
#define SYS_SPAWN 9
#define SYS_IRQ_ATTACH 10
#define SYS_IRQ_DONE 11
#define SYS_SBRK 12
#define SYS_SETSVC 13
#define SYS_GETSVC 14
#define SYS_GETTID 15
#define SYS_DEBUG 16
#define SYS_KILL 17
#define SYS_PS 18
#define SYS_PROGNAME 19
#define SYS_SHUTDOWN 20
#define SYS_EXEC 21
#define SYS_PUTDATA 22
#define SYS_GETDATA 23
#define SYS_SETPM 24
#define SYS_REAP 25
#define SYS_SETPAGER 26
#define SYS_NEXTFAULT 27
#define SYS_MAPNEW 28
#define SYS_RESUME 29
#define SYS_MEMINFO 30
#define SYS_FRAMEALLOC 31
#define SYS_FRAMEFREE 32
#define SYS_FINDVA 33
#define SYS_MAPFRAME 34
#define SYS_ROMREAD 35

#define YSD_ANY (-1)
#define SVC_CONSOLE 0
#define SVC_TIMER 1
#define SVC_BLOCK 2
#define SVC_FS 3
#define SVC_PM 4
#define SVC_MM 5
#define F_IO 1
#define F_SPAWN 2
#define F_IRQ 4
#define F_EXEC 8
#define F_MEM 16
#define F_GPU 64                             /* the GPU window: the YSD8008 registers at FD40-FD7F (the same page as the NPU window; the GPU reads the whole RAM: trusted programs only) */
#define F_NPU 32                             /* the NPU window: the YSD8007 registers at FD00-FD37 (not the rest of the I/O page) */
#define P_SERVER 0
#define P_NORMAL 1
#define P_LOW 2

/* console service */
#define CON_PUTC 1
#define CON_WRITE 2
#define CON_GETC 3
#define CON_POLL 4                /* reply tag = number of characters waiting (none is taken) */

/* ---- block driver service (os/user/sdrv.c, YSD8003 SD card) ----------------------------------------
 * BLK_READ: w1 = LBA low, w2 = LBA high, w3 = address of a 512-byte writable buffer in the caller -> reply tag = 0 / <0
 * BLK_INFO: -> reply tag = 0 (card initialised) / <0 (no card), w1/w2 = sector count low/high, w3 = flags (bit0 writes supported
 *            = YSD8003A, bit1 the card is write protected)
 * BLK_WRITE: w1 = LBA low, w2 = LBA high, w3 = address of a 512-byte readable buffer in the caller -> reply tag = 0 / -1 (card error)
 *            / -2 (no write support or write protected) / -5 (bad buffer)                                          */
#define BLK_READ 1
#define BLK_READN 4                /* tag = BLK_READN | (n << 8), n = 1..8: w1 / w2 = LBA, w3 = address of an n * 512 byte writable buffer: n sectors with one PUTDATA -> reply tag = 0 / <0 */
#define BLK_INFO 2
#define BLK_WRITE 3

/* ---- memory server (os/user/mm.c; docs/MM.md) -----------------------------------------------------------
 * The kernel forwards page faults inside a task's lazy heap to the memory server (the pager).  The server applies
 * the policy (per-task quota, out of memory) and asks the kernel to map a zeroed frame and retry, or to kill.
 * Requests are plain calls: tag = operation, w1 = argument; reply tag = status, w1..w3 = results.              */
#define MM_INFO 1                /* -> w1 free frames, w2 total frames, w3 reserved frames (kernel, archive, RX ring)   */
#define MM_USAGE 2               /* w1 = tid -> w1 frames the task holds, w2 its quota (pages), w3 pages served to it   */
#define MM_STATS 3               /* -> w1 faults served, w2 denied (quota), w3 refused (out of memory)                  */
/* shared memory (segments live in the server; the kernel only provides frames and mappings):
 * MM_SHM_GET: w1 = key, w2 = pages (1..8), w3 = 1 create if missing -> tag = segment id (>= 1) or error
 * MM_SHM_ATTACH: w1 = id, w2 = 1 read/write, 0 read only -> w1 = address (pages above the heap, below the break limit)
 * MM_SHM_DETACH: w1 = address.   MM_SHM_REMOVE: w1 = id (the frames are freed when no live task has it attached) */
#define MM_SHM_GET 4
#define MM_SHM_ATTACH 5
#define MM_SHM_DETACH 6
#define MM_SHM_REMOVE 7
#define MM_ENOENT (-30)          /* no such segment                                                                     */
#define MM_ENOMEM (-31)          /* no free frames, segment slots or address space                                      */
#define MM_EQUOTA (-4)           /* exit code of a task killed because its quota or the memory ran out                  */
#define MM_TAG_FAULT ((int)0xF200)  /* kernel -> memory server notification: page faults are waiting (SYS_NEXTFAULT)    */

/* ---- process server (os/user/pm.c; docs/PM.md) --------------------------------------------------------
 * Requests are calls with tag = operation and w1 = address of a pm_req_t in the caller's memory; reply tag = status
 * (>= 0 ok, < 0 error), w1 = result (exit code).  The kernel keeps the mechanisms (create/kill tasks, scheduling);
 * the server keeps names, policy (privileges of started programs), the process table, wait/exit codes.         */
#define PM_SPAWN 1               /* name, arg = priority (1 normal, 2 low) -> tid                                */
#define PM_RUN 2                 /* spawn and wait for the exit: reply (deferred) w1 = exit code                 */
#define PM_WAIT 3                /* tid of a process started through the server: reply (deferred) w1 = exit code  */
#define PM_KILL 4                /* tid: only processes started through the server (applications) can be killed  */
#define PM_LIST 5                /* arg = slot 1..15, buf = pm_ent_t: reply 0 filled, 1 empty slot, 2 past the end */
#define PM_SHUTDOWN 6            /* arg = exit code                                                              */
#define PM_ENOENT (-20)          /* no such program                                                              */
#define PM_ESRCH (-21)           /* no such process                                                              */
#define PM_EPERM (-22)           /* not allowed (servers cannot be killed through the server)                    */
#define PM_TAG_EXIT ((int)0xF100)  /* kernel -> process server notification: tasks exited, fetch with SYS_REAP    */
typedef struct { unsigned name, arg, buf, tid; } pm_req_t;                       /* 8 bytes */
typedef struct { unsigned tid, state, prio, parent; char name[12]; } pm_ent_t;  /* 20 bytes */

/* ---- file system service (os/user/fs.c, YFS volume on the SD card; docs/FS.md) ------------------------
 * Every request is a call with tag = operation and w1 = address of an fs_req_t in the caller's memory.
 * Reply tag = status (>= 0 ok, < 0 error), w1/w2/w3 = results (see the wrappers in lib/os_fs.c).          */
#define FS_STAT 1
#define FS_READ 2
#define FS_READDIR 3
#define FS_EXEC 4
#define FS_INFO 5
#define FS_PROG 6                /* program name (or /rom/name) -> tag = program id of the ROM program archive, FS_ENOENT */
/* writing (YFS version 2 on a YSD8003A card; a version 1 volume or a card that cannot write gives FS_EROFS) */
#define FS_CREATE 7              /* path, arg = FS_TYPE_FILE or FS_TYPE_DIR: a new empty file / directory (FS_EEXIST if it exists) */
#define FS_WRITE 8               /* path (an existing file), offset, buf, len: write; offset <= size (append at size); -> bytes written */
#define FS_TRUNC 9               /* path (a file), off = new size (<= the size): cut the file; frees the sectors behind it */
#define FS_UNLINK 10             /* path: remove a file or an empty directory */
#define FS_RENAME 11             /* path -> the path at buf (a NUL-terminated string in the caller's memory); files and directories */
#define FS_STATFS 12             /* buf = 6 words: total sectors (lo, hi), free sectors (lo, hi), flags (bit0 writable), version */
#define FS_ENOENT (-10)          /* no such file or directory */
#define FS_ENOTDIR (-11)         /* path component is not a directory / operation needs a file */
#define FS_EIO (-12)             /* no card or read error */
#define FS_ENOFS (-13)           /* no valid YFS volume */
#define FS_EBIG (-14)            /* file too large to load */
#define FS_EEXIST (-15)          /* the name exists */
#define FS_ENOSPC (-16)          /* no free sectors (or no contiguous run big enough), or the directory cannot grow */
#define FS_EROFS (-17)           /* read only: version 1 volume, YSD8003 (no write), or a write protected card */
#define FS_ENOTEMPTY (-18)       /* the directory is not empty */
#define FS_EINVAL (-19)          /* bad argument (offset beyond the end, bad name, rename into itself, /rom ...) */
#define FS_TYPE_FILE 1
#define FS_TYPE_DIR 2
typedef struct { unsigned path, off_lo, off_hi, buf, len, arg; } fs_req_t;       /* 12 bytes */
typedef struct { char name[16]; unsigned type, flags, start_lo, start_hi, size_lo, size_hi, rsv0, rsv1; } fs_dirent_t;   /* 32 bytes = on-disk entry */

int _ipc(int nr, int peer, ysd_msg_t *m);             /* raw system call; returns r0 */
int ysd_send(int dest, ysd_msg_t *m);
int ysd_recv(int from, ysd_msg_t *m);                  /* returns sender tid */
int ysd_call(int dest, ysd_msg_t *m);
int ysd_reply(int dest, ysd_msg_t *m);
int ysd_replyrecv(int dest, ysd_msg_t *m);
void ysd_yield(void);
void ysd_sleep(int ticks);
unsigned long ysd_ticks(void);
int ysd_gettid(void);
int ysd_spawn(int prog, int flags, int prio);
int ysd_getsvc(int svc);
int ysd_setsvc(int svc);
int ysd_progname(int id, char *name9);                 /* name of ROM program `id` (via the file system server's /rom), 0 if ok */
int ysd_findprog(const char *name);                    /* program id by name or -1 */
int ysd_romread(unsigned page, unsigned off, void *buf, unsigned len);   /* bytes of the program archive (F_SPAWN) */
int ysd_ps(int slot, int *state, int *prio, int *prog);
void *sbrk(int n);
int ysd_setpm(void);                                                               /* become the process server (F_SPAWN) */
int ysd_reap(int *code, unsigned *tag);                                            /* next exit record: tid / 0 none */
int ysd_kill(int tid);
int ysd_shutdown(int code);
/* process server client (lib/os_pm.c) */
int ysd_pm_spawn(const char *name, int prio);                                      /* tid / <0 */
int ysd_pm_run(const char *name, int *code);                                       /* 0 / <0, exit code of the program */
int ysd_pm_wait(int tid, int *code);
int ysd_pm_kill(int tid);
int ysd_pm_list(unsigned slot, pm_ent_t *ent);
int ysd_pm_shutdown(int code);
int ysd_setpager(void);                                                            /* become the memory server (F_MEM) */
int ysd_nextfault(unsigned *serial, unsigned *addr, unsigned *cause, unsigned *tag);   /* tid / 0 none */
int ysd_mapnew(int tid, unsigned serial, unsigned vpage);
int ysd_resume(int tid, unsigned serial, int code);
int ysd_framealloc(void);                                                          /* ppn / <0 (F_MEM) */
int ysd_framefree(int ppn);
int ysd_findva(int tid, unsigned pages);                                           /* first page of a free run / <0 */
int ysd_mapframe(int tid, unsigned vpage, int ppn, int rw);                        /* ppn 0 unmaps */
int ysd_meminfo(int tid, unsigned *a, unsigned *b, unsigned *c);                    /* tid 0: free, total, reserved; else frames, heap pages, serial */
/* memory server client (lib/os_mm.c) */
int ysd_mm_info(unsigned *freef, unsigned *total, unsigned *reserved);
int ysd_mm_usage(int tid, unsigned *frames, unsigned *quota, unsigned *served);
int ysd_mm_stats(unsigned *served, unsigned *denied, unsigned *refused);
int ysd_shm_get(int key, unsigned pages, int create);                               /* id >= 1 / <0 */
void *ysd_shm_attach(int id, int rw);                                               /* 0 on error */
int ysd_shm_detach(void *p);
int ysd_shm_remove(int id);
int ysd_exec(const void *image, unsigned len, int flags, int prio, int tag);       /* new task from a YXE image in memory -> tid / <0 */
int ysd_putdata(int to_tid, unsigned remote, const void *local, unsigned len);     /* local -> memory of a task blocked in a call to us */
int ysd_getdata(int from_tid, unsigned remote, void *local, unsigned len);         /* memory of that task -> local */
/* file system client (lib/os_fs.c) */
int ysd_fs_info(unsigned long *sectors);
int ysd_fs_stat(const char *path, unsigned long *size, int *type);
int ysd_fs_read(const char *path, unsigned long offset, void *buf, unsigned len);    /* bytes read / <0 */
int ysd_fs_readdir(const char *dir, unsigned index, fs_dirent_t *ent);               /* 0 ok, 1 end of directory, <0 error */
int ysd_fs_exec(const char *path, int prio);
int ysd_fs_prog(const char *name);                                                   /* ROM program id / <0 */
int ysd_fs_create(const char *path, int type);                                       /* 0 / <0: an empty file (FS_TYPE_FILE) or directory (FS_TYPE_DIR) */
int ysd_fs_write(const char *path, unsigned long offset, const void *buf, unsigned len);   /* bytes written / <0 */
int ysd_fs_trunc(const char *path, unsigned long size);                              /* 0 / <0 */
int ysd_fs_unlink(const char *path);                                                 /* 0 / <0: a file or an empty directory */
int ysd_fs_rename(const char *from, const char *to);                                 /* 0 / <0 */
int ysd_fs_statfs(unsigned long *total, unsigned long *free_sectors, int *writable); /* 0 / <0 */
int ysd_taskflags(int tid);                                                           /* privileges (F_*) of a task, <0 if none */                                         /* tid / <0 */
void ysd_flush(void);
int ysd_kbhit(void);                                   /* number of characters waiting on the console */
unsigned long ysd_cycles(void);                         /* 32-bit clock counter (mfsr cyclo/cychi) */

#endif
