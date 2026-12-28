#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <direct.h>
#include <io.h>
#include <fcntl.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifndef NIRA_BYTEBUFFER_TYPEDEF
typedef struct Nr_ByteBuffer Nr_ByteBuffer;
#endif

extern uint8_t* NrxByteBufferData(void* bb);
extern int64_t NrxByteBufferCount(void* bb);

int32_t nira_disk_exists(uint8_t* path) {
	if (!path || !path[0]) return 0;
	DWORD attrs = GetFileAttributesA((const char*)path);
	return (attrs != INVALID_FILE_ATTRIBUTES) ? 1 : 0;
}

int32_t nira_disk_is_file(uint8_t* path) {
	if (!path || !path[0]) return 0;
	DWORD attrs = GetFileAttributesA((const char*)path);
	return (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
}

int32_t nira_disk_is_dir(uint8_t* path) {
	if (!path || !path[0]) return 0;
	DWORD attrs = GetFileAttributesA((const char*)path);
	return (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
}

int32_t nira_disk_is_executable(uint8_t* path) {
	if (!nira_disk_is_file(path)) return 0;
	const char* p = (const char*)path;
	size_t n = strlen(p);
	if (n >= 4) {
		const char* ext = p + n - 4;
		if (_stricmp(ext, ".exe") == 0 || _stricmp(ext, ".bat") == 0 || _stricmp(ext, ".cmd") == 0 || _stricmp(ext, ".com") == 0) {
			return 1;
		}
	}
	return 1;
}

int64_t nira_disk_file_size(uint8_t* path) {
	if (!path || !path[0]) return -1;
	struct _stat64 st;
	if (_stat64((const char*)path, &st) != 0) return -1;
	return (int64_t)st.st_size;
}

int64_t nira_disk_modified_time(uint8_t* path) {
	if (!path || !path[0]) return -1;
	struct _stat64 st;
	if (_stat64((const char*)path, &st) != 0) return -1;
	return (int64_t)st.st_mtime;
}

uint8_t* nira_disk_read_file(uint8_t* path, int64_t* outLen) {
	if (outLen) *outLen = 0;
	if (!path || !path[0]) return NULL;
	FILE* f = fopen((const char*)path, "rb");
	if (!f) return NULL;
	if (_fseeki64(f, 0, SEEK_END) != 0) {
		fclose(f);
		return NULL;
	}
	int64_t sz = _ftelli64(f);
	if (sz < 0) {
		fclose(f);
		return NULL;
	}
	_fseeki64(f, 0, SEEK_SET);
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
	return (_unlink((const char*)path) == 0) ? 1 : 0;
}

int32_t nira_disk_rename(uint8_t* oldPath, uint8_t* newPath) {
	if (!oldPath || !oldPath[0] || !newPath || !newPath[0]) return 0;
	return MoveFileExA((const char*)oldPath, (const char*)newPath, MOVEFILE_REPLACE_EXISTING) ? 1 : 0;
}

int32_t nira_disk_create_dir(uint8_t* path) {
	if (!path || !path[0]) return 0;
	size_t len = strlen((const char*)path);
	char* tmp = (char*)malloc(len + 1);
	if (!tmp) return 0;
	memcpy(tmp, path, len + 1);
	for (size_t i = 1; i < len; i++) {
		if (tmp[i] == '/' || tmp[i] == '\\') {
			if (i == 2 && tmp[1] == ':') continue;
			char saved = tmp[i];
			tmp[i] = '\0';
			_mkdir(tmp);
			tmp[i] = saved;
		}
	}
	int rc = _mkdir(tmp);
	int ok = (rc == 0 || errno == EEXIST || nira_disk_is_dir((uint8_t*)tmp));
	free(tmp);
	return ok ? 1 : 0;
}

static void nira_disk_remove_dir_rec(const char* path) {
	DWORD attrs = GetFileAttributesA(path);
	if (attrs == INVALID_FILE_ATTRIBUTES) return;
	if (!(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
		_unlink(path);
		return;
	}
	size_t plen = strlen(path);
	char* pattern = (char*)malloc(plen + 3);
	if (pattern) {
		snprintf(pattern, plen + 3, "%s/*", path);
		WIN32_FIND_DATAA fd;
		HANDLE h = FindFirstFileA(pattern, &fd);
		if (h != INVALID_HANDLE_VALUE) {
			do {
				if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
				size_t n = plen + strlen(fd.cFileName) + 2;
				char* child = (char*)malloc(n);
				if (child) {
					snprintf(child, n, "%s/%s", path, fd.cFileName);
					nira_disk_remove_dir_rec(child);
					free(child);
				}
			} while (FindNextFileA(h, &fd));
			FindClose(h);
		}
		free(pattern);
	}
	RemoveDirectoryA(path);
}

int32_t nira_disk_remove_dir(uint8_t* path) {
	if (!path || !path[0]) return 0;
	nira_disk_remove_dir_rec((const char*)path);
	return (GetFileAttributesA((const char*)path) == INVALID_FILE_ATTRIBUTES) ? 1 : 0;
}

int32_t nira_disk_get_cwd(uint8_t* buf, int32_t maxLen) {
	if (!buf || maxLen <= 0) return 0;
	if (_getcwd((char*)buf, (int)maxLen) == NULL) return 0;
	return (int32_t)strlen((const char*)buf);
}

int32_t nira_disk_set_cwd(uint8_t* path) {
	if (!path || !path[0]) return 0;
	return (_chdir((const char*)path) == 0) ? 1 : 0;
}

typedef struct NiraWinDir {
	HANDLE handle;
	WIN32_FIND_DATAA fd;
	int first;
} NiraWinDir;

void* nira_disk_dir_open(uint8_t* path) {
	if (!path || !path[0]) return NULL;
	size_t len = strlen((const char*)path);
	char* pattern = (char*)malloc(len + 3);
	if (!pattern) return NULL;
	snprintf(pattern, len + 3, "%s/*", (const char*)path);
	NiraWinDir* d = (NiraWinDir*)calloc(1, sizeof(NiraWinDir));
	if (!d) {
		free(pattern);
		return NULL;
	}
	d->handle = FindFirstFileA(pattern, &d->fd);
	free(pattern);
	if (d->handle == INVALID_HANDLE_VALUE) {
		free(d);
		return NULL;
	}
	d->first = 1;
	return (void*)d;
}

int32_t nira_disk_dir_next(void* handle, uint8_t* nameBuf, int32_t maxLen) {
	if (!handle || !nameBuf || maxLen <= 0) return -1;
	NiraWinDir* d = (NiraWinDir*)handle;
	while (1) {
		if (d->first) {
			d->first = 0;
		} else {
			if (!FindNextFileA(d->handle, &d->fd)) return -1;
		}
		if (strcmp(d->fd.cFileName, ".") == 0 || strcmp(d->fd.cFileName, "..") == 0) continue;
		size_t n = strlen(d->fd.cFileName);
		if ((int32_t)n >= maxLen) n = (size_t)(maxLen - 1);
		memcpy(nameBuf, d->fd.cFileName, n);
		nameBuf[n] = 0;
		return (int32_t)n;
	}
}

void nira_disk_dir_close(void* handle) {
	if (!handle) return;
	NiraWinDir* d = (NiraWinDir*)handle;
	if (d->handle != INVALID_HANDLE_VALUE) FindClose(d->handle);
	free(d);
}

int64_t nira_disk_open_file(uint8_t* path, int32_t flags) {
	if (!path || !path[0]) return -1;
	int rd = (flags & 1) != 0;
	int wr = (flags & 2) != 0;
	int oflags = _O_BINARY | ((rd && wr) ? _O_RDWR : (wr ? _O_WRONLY : _O_RDONLY));
	if (flags & 4) oflags |= _O_CREAT;
	if (flags & 8) oflags |= _O_APPEND;
	if (flags & 16) oflags |= _O_TRUNC;
	return (int64_t)_open((const char*)path, oflags, _S_IREAD | _S_IWRITE);
}

void nira_disk_close_file(int64_t handle) {
	if (handle >= 0) _close((int)handle);
}
