#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <errno.h>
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

int64_t nira_disk_open_file(uint8_t* path, int32_t flags) {
	if (!path || !path[0]) return -1;
	int rd = (flags & 1) != 0;
	int wr = (flags & 2) != 0;
	int oflags = (rd && wr) ? O_RDWR : (wr ? O_WRONLY : O_RDONLY);
	if (flags & 4) oflags |= O_CREAT;
	if (flags & 8) oflags |= O_APPEND;
	if (flags & 16) oflags |= O_TRUNC;
	return (int64_t)open((const char*)path, oflags, 0644);
}

void nira_disk_close_file(int64_t handle) {
	if (handle >= 0) close((int)handle);
}
