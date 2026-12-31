// The SD card, for the usual fopen() and its friends, and what the C library keeps for each thread.
// wut has both, but its own are made for a newer C library than the one that comes with devkitPPC
// r46.1: they look for things in the wrong places. The linker takes these in place of wut's.
#include <coreinit/filesystem_fsa.h>
#include <coreinit/mutex.h>
#include <coreinit/thread.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <malloc.h>
#include <reent.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

// -------------------------------------------------------------- for each thread
#define MINE OS_THREAD_SPECIFIC_WUT_RESERVED_1
static OSThreadCleanupCallbackFn cleaner;

static void clean(OSThread *thread, void *stack) {
	struct _reent *r = OSGetThreadSpecific(MINE);
	if (cleaner) cleaner(thread, stack);
	if (!r || r == _impure_ptr) return;
	_reclaim_reent(r);
	OSSetThreadSpecific(MINE, _impure_ptr);
	free(r);
}

struct _reent *__wut_getreent(void) {
	struct _reent *r = OSGetThreadSpecific(MINE);
	if (r) return r;
	OSSetThreadSpecific(MINE, r = _impure_ptr);	// malloc() asks for this as well
	OSThread *self = OSGetCurrentThread();
	if (self == OSGetDefaultThread(1)) return r;
	struct _reent *own = malloc(sizeof(*own));
	if (!own) return r;
	memset(own, 0, sizeof(*own));
	_REENT_INIT_PTR_ZEROED(own);
	OSThreadCleanupCallbackFn before = OSSetThreadCleanupCallback(self, clean);
	if (before != clean) cleaner = before;
	OSSetThreadSpecific(MINE, own);
	return own;
}

// ---------------------------------------------------------------- the SD card
#define ROOT "/vol/external01"
#define BOUNCE 0x10000				// the system wants whole lines of 64 bytes: the rest goes through here
#define LONGEST 0x100000
typedef struct { FSAFileHandle at; uint8_t *bounce; uint32_t pos; bool appends, writes; OSMutex lock; } Open;
static FSAClientHandle client;
static char here[640] = ROOT;

static int wrong(struct _reent *r, FSError e) {
	switch (e) {
	case FS_ERROR_NOT_FOUND: r->_errno = ENOENT; break;
	case FS_ERROR_ALREADY_EXISTS: r->_errno = EEXIST; break;
	case FS_ERROR_NOT_DIR: r->_errno = ENOTDIR; break;
	case FS_ERROR_NOT_FILE: r->_errno = EISDIR; break;
	case FS_ERROR_NOT_EMPTY: r->_errno = ENOTEMPTY; break;
	case FS_ERROR_STORAGE_FULL: r->_errno = ENOSPC; break;
	case FS_ERROR_WRITE_PROTECTED: r->_errno = EROFS; break;
	case FS_ERROR_BUSY: case FS_ERROR_ALREADY_OPEN: r->_errno = EBUSY; break;
	case FS_ERROR_ACCESS_ERROR: case FS_ERROR_PERMISSION_ERROR: r->_errno = EACCES; break;
	case FS_ERROR_INVALID_PATH: r->_errno = ENAMETOOLONG; break;
	default: r->_errno = EIO;
	}
	return -1;
}

static const char *whole(const char *path, char to[640]) {
	const char *colon = strchr(path, ':');
	if (colon) path = colon + 1;
	while (path[0] == '.' && path[1] == '/') path += 2;
	if (!strcmp(path, ".")) path = "";
	if (*path == '/') snprintf(to, 640, "%s", path);
	else if (snprintf(to, 640, "%s%s%s", here, *path ? "/" : "", path) >= 640) *to = 0;	// the system says that there is no such thing
	const size_t n = strlen(to);
	if (n > 1 && to[n - 1] == '/') to[n - 1] = 0;
	return to;
}

static int file_open(struct _reent *r, void *file, const char *path, int flags, int mode) {
	Open *o = file;
	char full[640];
	FSAStat s;
	const char *how;
	const int access = flags & O_ACCMODE;
	const bool there = FSAGetStat(client, whole(path, full), &s) == FS_ERROR_OK;
	if (there && s.flags & FS_STAT_DIRECTORY) return r->_errno = EISDIR, -1;
	if (there && (flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL)) return r->_errno = EEXIST, -1;
	if (!there && !(flags & O_CREAT)) return r->_errno = ENOENT, -1;
	if (access == O_RDONLY) how = "r";
	else if (flags & O_APPEND) how = access == O_RDWR ? "a+" : "a";
	else if (flags & O_TRUNC || !there) how = access == O_RDWR ? "w+" : "w";
	else how = "r+";
	memset(o, 0, sizeof(*o));
	if (!(o->bounce = memalign(0x40, BOUNCE))) return r->_errno = ENOMEM, -1;
	const FSError e = FSAOpenFileEx(client, full, how, 0x660, FS_OPEN_FLAG_NONE, 0, &o->at);
	if (e < 0) {
		free(o->bounce);
		return wrong(r, e);
	}
	o->appends = flags & O_APPEND, o->writes = access != O_RDONLY;
	if (o->appends && there) o->pos = s.size;
	OSInitMutex(&o->lock);
	return 0;
}

static int file_close(struct _reent *r, void *file) {
	Open *o = file;
	const FSError e = FSACloseFile(client, o->at);
	free(o->bounce);
	return e < 0 ? wrong(r, e) : 0;
}

static ssize_t move(struct _reent *r, Open *o, uint8_t *data, size_t size, bool out) {
	size_t gone = 0;
	OSLockMutex(&o->lock);
	while (gone < size) {
		uint8_t *at = data + gone;
		size_t n = size - gone;
		const bool straight = !((uintptr_t)at & 0x3F) && n >= 0x40;
		if (straight) n = n > LONGEST ? LONGEST : n & ~(size_t)0x3F;
		else {
			const size_t odd = 0x40 - ((uintptr_t)at & 0x3F);	// up to where it can go straight, if much is left after that
			if (n > BOUNCE && odd < 0x40) n = odd;
			else if (n > BOUNCE) n = BOUNCE;
		}
		if (out && !straight) memcpy(o->bounce, at, n);
		const FSError done = out ? FSAWriteFile(client, straight ? at : o->bounce, 1, n, o->at, FSA_WRITE_FLAG_NONE) : FSAReadFile(client, straight ? at : o->bounce, 1, n, o->at, FSA_READ_FLAG_NONE);
		if (done < 0) {
			OSUnlockMutex(&o->lock);
			return gone ? (ssize_t)gone : wrong(r, done);
		}
		if (!out && !straight) memcpy(at, o->bounce, done);
		gone += done, o->pos += done;
		if ((size_t)done < n) break;
	}
	OSUnlockMutex(&o->lock);
	return gone;
}
static ssize_t file_write(struct _reent *r, void *file, const char *from, size_t size) { return move(r, file, (uint8_t *)from, size, true); }
static ssize_t file_read(struct _reent *r, void *file, char *to, size_t size) { return move(r, file, (uint8_t *)to, size, false); }

static off_t file_seek(struct _reent *r, void *file, off_t by, int from) {
	Open *o = file;
	off_t to = by;
	OSLockMutex(&o->lock);
	if (from == SEEK_CUR) to += o->pos;
	else if (from == SEEK_END) {
		FSAStat s;
		const FSError e = FSAGetStatFile(client, o->at, &s);
		if (e < 0) {
			OSUnlockMutex(&o->lock);
			return wrong(r, e);
		}
		to += s.size;
	}
	const FSError e = to < 0 ? FS_ERROR_OUT_OF_RANGE : (uint32_t)to == o->pos ? FS_ERROR_OK : FSASetPosFile(client, o->at, to);
	if (e >= 0) o->pos = to;
	OSUnlockMutex(&o->lock);
	return e < 0 ? wrong(r, e) : to;
}

static void about(const FSAStat *s, struct stat *st) {
	memset(st, 0, sizeof(*st));
	const bool folder = s->flags & FS_STAT_DIRECTORY;
	st->st_mode = (folder ? S_IFDIR | 0777 : S_IFREG | 0666);
	st->st_nlink = 1, st->st_size = folder ? 0 : s->size;
	st->st_blksize = BOUNCE, st->st_blocks = (st->st_size + 511) / 512;
}

static int file_stat(struct _reent *r, void *file, struct stat *st) {
	FSAStat s;
	const FSError e = FSAGetStatFile(client, ((Open *)file)->at, &s);
	return e < 0 ? wrong(r, e) : (about(&s, st), 0);
}
static int path_stat(struct _reent *r, const char *path, struct stat *st) {
	char full[640];
	FSAStat s;
	const FSError e = FSAGetStat(client, whole(path, full), &s);
	return e < 0 ? wrong(r, e) : (about(&s, st), 0);
}

static int gone(struct _reent *r, const char *path) {
	char full[640];
	const FSError e = FSARemove(client, whole(path, full));
	return e < 0 ? wrong(r, e) : 0;
}

static int enter(struct _reent *r, const char *path) {
	char full[640];
	const FSError e = FSAChangeDir(client, whole(path, full));
	if (e < 0) return wrong(r, e);
	memcpy(here, full, sizeof(here));
	return 0;
}

static int renamed(struct _reent *r, const char *path, const char *new) {
	char full[640], full_new[640];
	const FSError e = FSARename(client, whole(path, full), whole(new, full_new));
	return e < 0 ? wrong(r, e) : 0;
}

static int folder(struct _reent *r, const char *path, int mode) {
	char full[640];
	const FSError e = FSAMakeDir(client, whole(path, full), 0x660);
	return e < 0 ? wrong(r, e) : 0;
}

static int file_flush(struct _reent *r, void *file) {
	const FSError e = FSAFlushFile(client, ((Open *)file)->at);
	return e < 0 ? wrong(r, e) : 0;
}

static int room(struct _reent *r, const char *path, struct statvfs *s) {
	char full[640];
	uint64_t left = 0;
	const FSError e = FSAGetFreeSpaceSize(client, whole(path, full), &left);
	if (e < 0) return wrong(r, e);
	memset(s, 0, sizeof(*s));
	s->f_bsize = s->f_frsize = 0x8000, s->f_bfree = s->f_bavail = left / 0x8000, s->f_blocks = s->f_bfree, s->f_namemax = 255;
	return 0;
}

typedef struct { FSADirectoryHandle at; } List;
static DIR_ITER *list_open(struct _reent *r, DIR_ITER *d, const char *path) {
	char full[640];
	const FSError e = FSAOpenDir(client, whole(path, full), &((List *)d->dirStruct)->at);
	return e < 0 ? (wrong(r, e), NULL) : d;
}
static int list_again(struct _reent *r, DIR_ITER *d) {
	const FSError e = FSARewindDir(client, ((List *)d->dirStruct)->at);
	return e < 0 ? wrong(r, e) : 0;
}
static int list_next(struct _reent *r, DIR_ITER *d, char *name, struct stat *st) {
	FSADirectoryEntry entry;
	const FSError e = FSAReadDir(client, ((List *)d->dirStruct)->at, &entry);
	if (e == FS_ERROR_END_OF_DIR) return r->_errno = ENOENT, -1;
	if (e < 0) return wrong(r, e);
	snprintf(name, 256, "%s", entry.name);
	if (st) about(&entry.info, st);
	return 0;
}
static int list_close(struct _reent *r, DIR_ITER *d) {
	const FSError e = FSACloseDir(client, ((List *)d->dirStruct)->at);
	return e < 0 ? wrong(r, e) : 0;
}

static const devoptab_t device = {
	.name = "fs", .structSize = sizeof(Open), .open_r = file_open, .close_r = file_close, .write_r = file_write, .read_r = file_read, .seek_r = file_seek, .fstat_r = file_stat, .stat_r = path_stat, .lstat_r = path_stat,
	.unlink_r = gone, .rmdir_r = gone, .chdir_r = enter, .rename_r = renamed, .mkdir_r = folder, .dirStateSize = sizeof(List), .diropen_r = list_open, .dirreset_r = list_again, .dirnext_r = list_next, .dirclose_r = list_close,
	.statvfs_r = room, .fsync_r = file_flush,
};
static bool mounted;

FSError __init_wut_devoptab(void) {
	FSAInit();
	client = FSAAddClient(NULL);
	if (!client) return FS_ERROR_MAX_CLIENTS;
	const int number = AddDevice(&device);
	if (number < 0) return FS_ERROR_MAX_CLIENTS;
	setDefaultDevice(number);
	const FSError e = FSAMount(client, "/dev/sdcard01", ROOT, FSA_MOUNT_FLAG_LOCAL_MOUNT, NULL, 0);
	mounted = e >= 0;				// or whoever started the game has done it
	if (e >= 0 || e == FS_ERROR_ALREADY_EXISTS) chdir(ROOT);
	return FS_ERROR_OK;
}

FSError __fini_wut_devoptab(void) {
	if (mounted) FSAUnmount(client, ROOT, FSA_UNMOUNT_FLAG_BIND_MOUNT);
	RemoveDevice("fs:");
	return FSADelClient(client);
}
