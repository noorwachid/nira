#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <sys/stat.h>

#ifndef NIRA_BYTEBUFFER_TYPEDEF
typedef struct Nr_ByteBuffer Nr_ByteBuffer;
#endif

extern uint8_t* NrxByteBufferData(void* bb);
extern int64_t NrxByteBufferCount(void* bb);

int32_t nira_disk_exists(uint8_t* path) {
	if (!path || !path[0]) return 0;
	struct stat st;
	return (lstat((const char*)path, &st) == 0) ? 1 : 0;
}

int32_t nira_disk_is_file(uint8_t* path) {
	if (!path || !path[0]) return 0;
	struct stat st;
	return (stat((const char*)path, &st) == 0 && S_ISREG(st.st_mode)) ? 1 : 0;
}

int32_t nira_disk_is_dir(uint8_t* path) {
	if (!path || !path[0]) return 0;
	struct stat st;
	return (stat((const char*)path, &st) == 0 && S_ISDIR(st.st_mode)) ? 1 : 0;
}

int32_t nira_disk_is_executable(uint8_t* path) {
	if (!path || !path[0]) return 0;
	struct stat st;
	return (stat((const char*)path, &st) == 0 && S_ISREG(st.st_mode) && access((const char*)path, X_OK) == 0) ? 1 : 0;
}

int64_t nira_disk_file_size(uint8_t* path) {
	if (!path || !path[0]) return -1;
	struct stat st;
	if (stat((const char*)path, &st) != 0) return -1;
	return (int64_t)st.st_size;
}

int64_t nira_disk_modified_time(uint8_t* path) {
	if (!path || !path[0]) return -1;
	struct stat st;
	if (stat((const char*)path, &st) != 0) return -1;
	return (int64_t)st.st_mtime;
}

uint8_t* nira_disk_read_file(uint8_t* path, int64_t* outLen) {
	if (outLen) *outLen = 0;
	if (!path || !path[0]) return NULL;
	FILE* f = fopen((const char*)path, "rb");
	if (!f) return NULL;
	if (fseek(f, 0, SEEK_END) != 0) {
		fclose(f);
		return NULL;
	}
	long sz = ftell(f);
	if (sz < 0) {
		fclose(f);
		return NULL;
	}
	fseek(f, 0, SEEK_SET);
	uint8_t* buf = (uint8_t*)malloc((size_t)sz + 1);
	if (!buf) {
		fclose(f);
		return NULL;
	}
	size_t rd = 0;
	if (sz > 0) {
		rd = fread(buf, 1, (size_t)sz, f);
	}
	buf[rd] = 0;
	fclose(f);
	if (outLen) *outLen = (int64_t)rd;
	return buf;
}

void nira_disk_free(void* ptr) {
	if (ptr) free(ptr);
}

int32_t nira_disk_write_file(uint8_t* path, uint8_t* data, int64_t len) {
	if (!path || !path[0]) return 0;
	FILE* f = fopen((const char*)path, "wb");
	if (!f) return 0;
	if (len > 0 && data) {
		size_t wr = fwrite(data, 1, (size_t)len, f);
		if ((int64_t)wr != len) {
			fclose(f);
			return 0;
		}
	}
	fclose(f);
	return 1;
}

int32_t nira_disk_append_file(uint8_t* path, uint8_t* data, int64_t len) {
	if (!path || !path[0]) return -EINVAL;
	int fd = open((const char*)path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (fd < 0) return -(int32_t)errno;
	int64_t off = 0;
	while (data && off < len) {
		ssize_t w = write(fd, data + off, (size_t)(len - off));
		if (w > 0) { off += (int64_t)w; continue; }
		if (w < 0 && errno == EINTR) continue;
		int err = errno ? errno : EIO;
		close(fd);
		return -(int32_t)err;
	}
	close(fd);
	return 0;
}

int32_t nira_disk_copy_file(uint8_t* src, uint8_t* dst) {
	if (!src || !src[0] || !dst || !dst[0]) return -EINVAL;
	int sfd = open((const char*)src, O_RDONLY | O_CLOEXEC);
	if (sfd < 0) return -(int32_t)errno;
	struct stat st;
	mode_t mode = 0644;
	if (fstat(sfd, &st) == 0) {
		mode = st.st_mode & 0777;
	}
	int dfd = open((const char*)dst, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
	if (dfd < 0) {
		int err = errno;
		close(sfd);
		return -(int32_t)err;
	}
	uint8_t buf[16384];
	while (1) {
		ssize_t r = read(sfd, buf, sizeof(buf));
		if (r == 0) break;
		if (r < 0) {
			if (errno == EINTR) continue;
			int err = errno;
			close(sfd);
			close(dfd);
			return -(int32_t)err;
		}
		ssize_t off = 0;
		while (off < r) {
			ssize_t w = write(dfd, buf + off, (size_t)(r - off));
			if (w > 0) { off += w; continue; }
			if (w < 0 && errno == EINTR) continue;
			int err = errno ? errno : EIO;
			close(sfd);
			close(dfd);
			return -(int32_t)err;
		}
	}
	close(sfd);
	close(dfd);
	return 0;
}

int32_t nira_disk_remove_file(uint8_t* path) {
	if (!path || !path[0]) return 0;
	return (unlink((const char*)path) == 0) ? 1 : 0;
}

int32_t nira_disk_rename(uint8_t* oldPath, uint8_t* newPath) {
	if (!oldPath || !oldPath[0] || !newPath || !newPath[0]) return 0;
	return (rename((const char*)oldPath, (const char*)newPath) == 0) ? 1 : 0;
}

int32_t nira_disk_create_dir(uint8_t* path) {
	if (!path || !path[0]) return 0;
	size_t len = strlen((const char*)path);
	char* tmp = (char*)malloc(len + 1);
	if (!tmp) return 0;
	memcpy(tmp, path, len + 1);
	for (size_t i = 1; i < len; i++) {
		if (tmp[i] == '/') {
			tmp[i] = '\0';
			mkdir(tmp, 0755);
			tmp[i] = '/';
		}
	}
	int rc = mkdir(tmp, 0755);
	int ok = (rc == 0 || errno == EEXIST);
	if (!ok) {
		struct stat st;
		ok = (stat(tmp, &st) == 0 && S_ISDIR(st.st_mode));
	}
	free(tmp);
	return ok ? 1 : 0;
}

static void nira_disk_remove_dir_rec(const char* path) {
	struct stat st;
	if (lstat(path, &st) != 0) return;
	if (!S_ISDIR(st.st_mode)) {
		unlink(path);
		return;
	}
	DIR* d = opendir(path);
	if (d) {
		struct dirent* ent;
		while ((ent = readdir(d)) != NULL) {
			if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
			size_t n = strlen(path) + strlen(ent->d_name) + 2;
			char* child = (char*)malloc(n);
			if (child) {
				snprintf(child, n, "%s/%s", path, ent->d_name);
				nira_disk_remove_dir_rec(child);
				free(child);
			}
		}
		closedir(d);
	}
	rmdir(path);
}

int32_t nira_disk_remove_dir(uint8_t* path) {
	if (!path || !path[0]) return 0;
	nira_disk_remove_dir_rec((const char*)path);
	struct stat st;
	return (lstat((const char*)path, &st) != 0) ? 1 : 0;
}

int32_t nira_disk_get_cwd(uint8_t* buf, int32_t maxLen) {
	if (!buf || maxLen <= 0) return 0;
	if (getcwd((char*)buf, (size_t)maxLen) == NULL) return 0;
	return (int32_t)strlen((const char*)buf);
}

int32_t nira_disk_set_cwd(uint8_t* path) {
	if (!path || !path[0]) return 0;
	return (chdir((const char*)path) == 0) ? 1 : 0;
}

void* nira_disk_dir_open(uint8_t* path) {
	if (!path || !path[0]) return NULL;
	return (void*)opendir((const char*)path);
}

int32_t nira_disk_dir_next(void* handle, uint8_t* nameBuf, int32_t maxLen) {
	if (!handle || !nameBuf || maxLen <= 0) return -1;
	DIR* d = (DIR*)handle;
	struct dirent* ent;
	while ((ent = readdir(d)) != NULL) {
		if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
		size_t n = strlen(ent->d_name);
		if ((int32_t)n >= maxLen) n = (size_t)(maxLen - 1);
		memcpy(nameBuf, ent->d_name, n);
		nameBuf[n] = 0;
		return (int32_t)n;
	}
	return -1;
}

void nira_disk_dir_close(void* handle) {
	if (handle) closedir((DIR*)handle);
}

/* flags: 1=read, 2=write, 4=create, 8=append, 16=truncate, 32=exclusive */
int64_t nira_disk_open_file(uint8_t* path, int32_t flags) {
	if (!path || !path[0]) return -EINVAL;
	int rd = (flags & 1) != 0;
	int wr = (flags & 2) != 0;
	int oflags = ((rd && wr) ? O_RDWR : (wr ? O_WRONLY : O_RDONLY)) | O_CLOEXEC;
	if (flags & 4) oflags |= O_CREAT;
	if (flags & 8) oflags |= O_APPEND;
	if (flags & 16) oflags |= O_TRUNC;
	if (flags & 32) oflags |= O_EXCL;
	int fd = open((const char*)path, oflags, 0644);
	if (fd < 0) return -(int64_t)errno;
	return (int64_t)fd;
}

void nira_disk_close_file(int64_t handle) {
	if (handle >= 0) close((int)handle);
}

int64_t nira_disk_seek(int64_t handle, int64_t offset, int32_t whence) {
	if (handle < 0) return -EBADF;
	int w = (whence == 1) ? SEEK_CUR : ((whence == 2) ? SEEK_END : SEEK_SET);
	off_t r = lseek((int)handle, (off_t)offset, w);
	if (r < 0) return -(int64_t)errno;
	return (int64_t)r;
}

int64_t nira_disk_read(int64_t handle, uint8_t* buf, int64_t maxBytes) {
	if (handle < 0 || !buf || maxBytes <= 0) return -EINVAL;
	while (1) {
		ssize_t n = read((int)handle, buf, (size_t)maxBytes);
		if (n >= 0) return (int64_t)n;
		if (errno == EINTR) continue;
		return -(int64_t)errno;
	}
}

int64_t nira_disk_write(int64_t handle, uint8_t* data, int64_t len) {
	if (handle < 0) return -EBADF;
	if (!data || len <= 0) return 0;
	int64_t written = 0;
	while (written < len) {
		ssize_t n = write((int)handle, data + written, (size_t)(len - written));
		if (n > 0) { written += (int64_t)n; continue; }
		if (n == 0) return -EIO;
		if (errno == EINTR) continue;
		return -(int64_t)errno;
	}
	return written;
}

int64_t nira_disk_pread(int64_t handle, uint8_t* buf, int64_t maxBytes, int64_t offset) {
	if (handle < 0 || !buf || maxBytes <= 0) return -EINVAL;
	while (1) {
		ssize_t n = pread((int)handle, buf, (size_t)maxBytes, (off_t)offset);
		if (n >= 0) return (int64_t)n;
		if (errno == EINTR) continue;
		return -(int64_t)errno;
	}
}

int64_t nira_disk_pwrite(int64_t handle, uint8_t* data, int64_t len, int64_t offset) {
	if (handle < 0) return -EBADF;
	if (!data || len <= 0) return 0;
	int64_t written = 0;
	while (written < len) {
		ssize_t n = pwrite((int)handle, data + written, (size_t)(len - written), (off_t)(offset + written));
		if (n > 0) { written += (int64_t)n; continue; }
		if (n == 0) return -EIO;
		if (errno == EINTR) continue;
		return -(int64_t)errno;
	}
	return written;
}

int32_t nira_disk_truncate(int64_t handle, int64_t size) {
	if (handle < 0 || size < 0) return -EINVAL;
	while (ftruncate((int)handle, (off_t)size) != 0) {
		if (errno == EINTR) continue;
		return -(int32_t)errno;
	}
	return 0;
}

int32_t nira_disk_sync(int64_t handle) {
	if (handle < 0) return -EBADF;
	return fsync((int)handle) == 0 ? 0 : -(int32_t)errno;
}

static void nira_disk_fill_stat(
	const struct stat* st,
	int64_t* outSize,
	int32_t* outKind,
	int32_t* outMode,
	int64_t* outMtime,
	int64_t* outAtime,
	int64_t* outCtime
) {
	if (outSize) *outSize = (int64_t)st->st_size;
	int32_t k = 0;
	if (S_ISREG(st->st_mode)) k = 1;
	else if (S_ISDIR(st->st_mode)) k = 2;
	else if (S_ISLNK(st->st_mode)) k = 3;
	if (outKind) *outKind = k;
	if (outMode) *outMode = (int32_t)(st->st_mode & 07777);
	if (outMtime) *outMtime = (int64_t)st->st_mtime;
	if (outAtime) *outAtime = (int64_t)st->st_atime;
	if (outCtime) *outCtime = (int64_t)st->st_ctime;
}

int32_t nira_disk_stat(
	uint8_t* path,
	int32_t followSymlink,
	int64_t* outSize,
	int32_t* outKind,
	int32_t* outMode,
	int64_t* outMtime,
	int64_t* outAtime,
	int64_t* outCtime
) {
	if (!path || !path[0]) return -EINVAL;
	struct stat st;
	int rc = followSymlink ? stat((const char*)path, &st) : lstat((const char*)path, &st);
	if (rc != 0) return -(int32_t)errno;
	nira_disk_fill_stat(&st, outSize, outKind, outMode, outMtime, outAtime, outCtime);
	return 0;
}

int32_t nira_disk_fstat(
	int64_t handle,
	int64_t* outSize,
	int32_t* outKind,
	int32_t* outMode,
	int64_t* outMtime,
	int64_t* outAtime,
	int64_t* outCtime
) {
	if (handle < 0) return -EBADF;
	struct stat st;
	if (fstat((int)handle, &st) != 0) return -(int32_t)errno;
	nira_disk_fill_stat(&st, outSize, outKind, outMode, outMtime, outAtime, outCtime);
	return 0;
}

int32_t nira_disk_symlink(uint8_t* target, uint8_t* linkPath) {
	if (!target || !target[0] || !linkPath || !linkPath[0]) return -EINVAL;
	return symlink((const char*)target, (const char*)linkPath) == 0 ? 0 : -(int32_t)errno;
}

int32_t nira_disk_readlink(uint8_t* path, uint8_t* buf, int32_t cap) {
	if (!path || !path[0] || !buf || cap <= 1) return -EINVAL;
	ssize_t n = readlink((const char*)path, (char*)buf, (size_t)(cap - 1));
	if (n < 0) return -(int32_t)errno;
	buf[n] = '\0';
	return (int32_t)n;
}

int32_t nira_disk_realpath(uint8_t* path, uint8_t* buf, int32_t cap) {
	if (!path || !path[0] || !buf || cap <= 1) return -EINVAL;
	char resolved[PATH_MAX];
	if (!realpath((const char*)path, resolved)) return -(int32_t)errno;
	size_t n = strlen(resolved);
	if ((int32_t)n >= cap) return -ENAMETOOLONG;
	memcpy(buf, resolved, n + 1);
	return (int32_t)n;
}

int32_t nira_disk_temp_dir(uint8_t* buf, int32_t cap) {
	if (!buf || cap <= 1) return -EINVAL;
	const char* t = getenv("TMPDIR");
	if (!t || !t[0]) t = getenv("TMP");
	if (!t || !t[0]) t = getenv("TEMP");
	if (!t || !t[0]) t = "/tmp";
	size_t n = strlen(t);
	if ((int32_t)n >= cap) n = (size_t)(cap - 1);
	memcpy(buf, t, n);
	buf[n] = '\0';
	return (int32_t)n;
}
