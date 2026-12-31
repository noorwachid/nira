#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int NrxCliArgc;
extern char** NrxCliArgv;

#if defined(__TINYC__)
#define NIRA_TLS
#elif defined(_MSC_VER)
#define NIRA_TLS __declspec(thread)
#else
#define NIRA_TLS _Thread_local
#endif

/* ---- Helpers & Errors ---- */

void nira_io_free(void* ptr) {
	if (ptr) free(ptr);
}

uint8_t* nira_io_ptr_offset(uint8_t* ptr, int64_t offset) {
	if (!ptr) return NULL;
	return ptr + offset;
}

static NIRA_TLS char g_io_err_buf[256];

uint8_t* nira_io_strerror(int32_t err) {
	if (err < 0) err = -err;
	if (err == 0) {
		g_io_err_buf[0] = '\0';
		return (uint8_t*)g_io_err_buf;
	}
	if (err >= 10000 || err > 140) {
		DWORD n = FormatMessageA(
			FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
			NULL,
			(DWORD)err,
			MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
			g_io_err_buf,
			(DWORD)sizeof(g_io_err_buf),
			NULL
		);
		if (n > 0) {
			while (n > 0 && (g_io_err_buf[n - 1] == '\r' || g_io_err_buf[n - 1] == '\n' || g_io_err_buf[n - 1] == ' ')) {
				g_io_err_buf[--n] = '\0';
			}
			return (uint8_t*)g_io_err_buf;
		}
	}
	const char* s = strerror((int)err);
	if (s) {
		snprintf(g_io_err_buf, sizeof(g_io_err_buf), "%s", s);
	} else {
		snprintf(g_io_err_buf, sizeof(g_io_err_buf), "error %d", (int)err);
	}
	return (uint8_t*)g_io_err_buf;
}

int32_t nira_io_error_kind(int32_t err) {
	if (err < 0) err = -err;
	switch (err) {
		case ENOENT:
		case ERROR_FILE_NOT_FOUND:
		case ERROR_PATH_NOT_FOUND: return 1;
		case EACCES:
		case EPERM:
		case ERROR_ACCESS_DENIED: return 2;
		case EEXIST:
		case ERROR_FILE_EXISTS:
		case ERROR_ALREADY_EXISTS: return 3;
		case EINVAL:
		case ERROR_INVALID_PARAMETER: return 4;
		case EPIPE:
		case ERROR_BROKEN_PIPE:
		case ERROR_NO_DATA: return 5;
		case EAGAIN:
		case WSAEWOULDBLOCK: return 6;
		case EINTR:
		case WSAEINTR: return 7;
		case WSAETIMEDOUT:
		case WAIT_TIMEOUT: return 8;
		case WSAECONNREFUSED: return 9;
		case WSAECONNRESET: return 10;
		case WSAEADDRINUSE: return 11;
		case WSAEADDRNOTAVAIL: return 12;
		case WSAENOTCONN: return 13;
		case ERROR_HANDLE_EOF: return 14;
		case EBADF:
		case ERROR_INVALID_HANDLE: return 15;
		case ENOSYS:
		case ERROR_NOT_SUPPORTED: return 16;
		default: return 0;
	}
}

/* ---- Raw Handle I/O ---- */

int64_t nira_io_read_handle(int64_t handle, uint8_t* buf, int64_t maxBytes) {
	if (handle < 0 || !buf || maxBytes <= 0) return -EINVAL;
	int n = _read((int)handle, buf, (unsigned int)maxBytes);
	if (n >= 0) return (int64_t)n;
	return -(int64_t)errno;
}

int64_t nira_io_write_handle(int64_t handle, uint8_t* data, int64_t len) {
	if (handle < 0) return -EBADF;
	if (!data || len <= 0) return 0;
	int n = _write((int)handle, data, (unsigned int)len);
	if (n >= 0) return (int64_t)n;
	return -(int64_t)errno;
}

int64_t nira_io_write_all_handle(int64_t handle, uint8_t* data, int64_t len) {
	if (handle < 0) return -EBADF;
	if (!data || len <= 0) return 0;
	int64_t off = 0;
	while (off < len) {
		unsigned int chunk = (unsigned int)((len - off) > 0x7FFFFFFFLL ? 0x7FFFFFFFLL : (len - off));
		int n = _write((int)handle, data + off, chunk);
		if (n > 0) {
			off += (int64_t)n;
			continue;
		}
		if (n == 0) return -EIO;
		return -(int64_t)errno;
	}
	return off;
}

int64_t nira_io_try_write_handle(int64_t handle, uint8_t* data, int64_t len) {
	if (handle < 0) return -EBADF;
	if (!data || len <= 0) return 0;
	HANDLE h = (HANDLE)_get_osfhandle((int)handle);
	if (h == INVALID_HANDLE_VALUE) return -EBADF;
	DWORD ftype = GetFileType(h);
	if (ftype == FILE_TYPE_PIPE) {
		DWORD prevMode = 0;
		if (GetNamedPipeHandleStateA(h, &prevMode, NULL, NULL, NULL, NULL, 0)) {
			DWORD nbMode = prevMode | PIPE_NOWAIT;
			SetNamedPipeHandleState(h, &nbMode, NULL, NULL);
			DWORD written = 0;
			BOOL ok = WriteFile(h, data, (DWORD)(len > 65536 ? 65536 : len), &written, NULL);
			DWORD err = ok ? 0 : GetLastError();
			SetNamedPipeHandleState(h, &prevMode, NULL, NULL);
			if (ok) return (int64_t)written;
			if (err == ERROR_NO_DATA || err == ERROR_PIPE_BUSY) return -EAGAIN;
			return -(int64_t)err;
		}
	}
	return nira_io_write_handle(handle, data, len);
}

int64_t nira_io_try_write_all_handle(int64_t handle, uint8_t* data, int64_t len) {
	if (handle < 0) return -EBADF;
	if (!data || len <= 0) return 0;
	int64_t off = 0;
	while (off < len) {
		int64_t n = nira_io_try_write_handle(handle, data + off, len - off);
		if (n > 0) {
			off += n;
			continue;
		}
		if (off > 0 && (n == -EAGAIN || n == -WSAEWOULDBLOCK || n == 0)) return off;
		return n;
	}
	return off;
}

int32_t nira_io_shutdown_handle(int64_t handle) {
	if (handle < 0) return -EBADF;
	if (shutdown((SOCKET)handle, SD_SEND) == 0) return 0;
	return -(int32_t)WSAGetLastError();
}

void nira_io_close_handle(int64_t handle) {
	if (handle >= 0) {
		_close((int)handle);
	}
}

int64_t nira_io_stdin_handle(void) { return 0; }
int64_t nira_io_stdout_handle(void) { return 1; }
int64_t nira_io_stderr_handle(void) { return 2; }

static _Atomic int32_t g_stdin_reading = 0;

int32_t nira_io_stdin_reading(void) {
	return atomic_load(&g_stdin_reading);
}

void nira_io_set_stdin_reading(int32_t reading) {
	atomic_store(&g_stdin_reading, reading ? 1 : 0);
}

/* ---- Pipe & Named Pipe (uv_pipe_t) ---- */

static _Atomic uint64_t g_pipe_seq = 1;

static int nira_win_create_overlapped_pipe(HANDLE* outRead, HANDLE* outWrite, BOOL inheritRead, BOOL inheritWrite) {
	char name[128];
	uint64_t seq = atomic_fetch_add(&g_pipe_seq, 1);
	snprintf(name, sizeof(name), "\\\\.\\pipe\\nira_pipe_%lu_%llu", (unsigned long)GetCurrentProcessId(), (unsigned long long)seq);

	SECURITY_ATTRIBUTES saR = { sizeof(SECURITY_ATTRIBUTES), NULL, inheritRead };
	SECURITY_ATTRIBUTES saW = { sizeof(SECURITY_ATTRIBUTES), NULL, inheritWrite };

	HANDLE hRead = CreateNamedPipeA(
		name,
		PIPE_ACCESS_INBOUND | (inheritRead ? 0 : FILE_FLAG_OVERLAPPED),
		PIPE_TYPE_BYTE | PIPE_WAIT,
		1,
		65536,
		65536,
		0,
		&saR
	);
	if (hRead == INVALID_HANDLE_VALUE) return -(int)GetLastError();

	HANDLE hWrite = CreateFileA(
		name,
		GENERIC_WRITE,
		0,
		&saW,
		OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL | (inheritWrite ? 0 : FILE_FLAG_OVERLAPPED),
		NULL
	);
	if (hWrite == INVALID_HANDLE_VALUE) {
		int err = (int)GetLastError();
		CloseHandle(hRead);
		return -err;
	}
	*outRead = hRead;
	*outWrite = hWrite;
	return 0;
}

int32_t nira_pipe_pair(int64_t* outReadHandle, int64_t* outWriteHandle) {
	if (outReadHandle) *outReadHandle = -1;
	if (outWriteHandle) *outWriteHandle = -1;
	HANDLE hR = INVALID_HANDLE_VALUE, hW = INVALID_HANDLE_VALUE;
	int rc = nira_win_create_overlapped_pipe(&hR, &hW, FALSE, FALSE);
	if (rc < 0) return (int32_t)rc;
	if (outReadHandle) *outReadHandle = (int64_t)_open_osfhandle((intptr_t)hR, _O_RDONLY | _O_BINARY);
	else CloseHandle(hR);
	if (outWriteHandle) *outWriteHandle = (int64_t)_open_osfhandle((intptr_t)hW, _O_WRONLY | _O_BINARY);
	else CloseHandle(hW);
	return 0;
}

#define NIRA_MAX_PIPE_SERVERS 64
typedef struct NiraWinPipeServer {
	int active;
	char path[260];
} NiraWinPipeServer;

static SRWLOCK g_pipe_srv_lock = SRWLOCK_INIT;
static NiraWinPipeServer g_pipe_srvs[NIRA_MAX_PIPE_SERVERS];

int64_t nira_pipe_listen(uint8_t* path, int32_t backlog) {
	(void)backlog;
	if (!path || !path[0]) return -EINVAL;
	AcquireSRWLockExclusive(&g_pipe_srv_lock);
	int slot = -1;
	for (int i = 0; i < NIRA_MAX_PIPE_SERVERS; i++) {
		if (!g_pipe_srvs[i].active) { slot = i; break; }
	}
	if (slot < 0) {
		ReleaseSRWLockExclusive(&g_pipe_srv_lock);
		return -ENOMEM;
	}
	g_pipe_srvs[slot].active = 1;
	if (strncmp((const char*)path, "\\\\.\\pipe\\", 9) == 0) {
		snprintf(g_pipe_srvs[slot].path, sizeof(g_pipe_srvs[slot].path), "%s", (const char*)path);
	} else {
		snprintf(g_pipe_srvs[slot].path, sizeof(g_pipe_srvs[slot].path), "\\\\.\\pipe\\%s", (const char*)path);
	}
	ReleaseSRWLockExclusive(&g_pipe_srv_lock);
	return (int64_t)(slot + 1);
}

int64_t nira_pipe_accept(int64_t serverHandle) {
	int slot = (int)serverHandle - 1;
	if (slot < 0 || slot >= NIRA_MAX_PIPE_SERVERS) return -EBADF;
	char path[260];
	AcquireSRWLockExclusive(&g_pipe_srv_lock);
	if (!g_pipe_srvs[slot].active) {
		ReleaseSRWLockExclusive(&g_pipe_srv_lock);
		return -EBADF;
	}
	snprintf(path, sizeof(path), "%s", g_pipe_srvs[slot].path);
	ReleaseSRWLockExclusive(&g_pipe_srv_lock);

	HANDLE h = CreateNamedPipeA(
		path,
		PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
		PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
		PIPE_UNLIMITED_INSTANCES,
		65536,
		65536,
		0,
		NULL
	);
	if (h == INVALID_HANDLE_VALUE) return -(int64_t)GetLastError();

	OVERLAPPED ov;
	memset(&ov, 0, sizeof(ov));
	ov.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
	BOOL ok = ConnectNamedPipe(h, &ov);
	if (!ok) {
		DWORD err = GetLastError();
		if (err == ERROR_IO_PENDING) {
			DWORD dummy = 0;
			if (!GetOverlappedResult(h, &ov, &dummy, TRUE)) {
				err = GetLastError();
				CloseHandle(ov.hEvent);
				CloseHandle(h);
				return -(int64_t)err;
			}
		} else if (err != ERROR_PIPE_CONNECTED) {
			CloseHandle(ov.hEvent);
			CloseHandle(h);
			return -(int64_t)err;
		}
	}
	CloseHandle(ov.hEvent);
	return (int64_t)_open_osfhandle((intptr_t)h, _O_RDWR | _O_BINARY);
}

int64_t nira_pipe_connect(uint8_t* path) {
	if (!path || !path[0]) return -EINVAL;
	char fullPath[260];
	if (strncmp((const char*)path, "\\\\.\\pipe\\", 9) == 0) {
		snprintf(fullPath, sizeof(fullPath), "%s", (const char*)path);
	} else {
		snprintf(fullPath, sizeof(fullPath), "\\\\.\\pipe\\%s", (const char*)path);
	}
	HANDLE h = CreateFileA(
		fullPath,
		GENERIC_READ | GENERIC_WRITE,
		0,
		NULL,
		OPEN_EXISTING,
		FILE_FLAG_OVERLAPPED,
		NULL
	);
	if (h == INVALID_HANDLE_VALUE) return -(int64_t)GetLastError();
	return (int64_t)_open_osfhandle((intptr_t)h, _O_RDWR | _O_BINARY);
}

void nira_pipe_close_server(int64_t serverHandle, uint8_t* unlinkPath) {
	(void)unlinkPath;
	int slot = (int)serverHandle - 1;
	if (slot < 0 || slot >= NIRA_MAX_PIPE_SERVERS) return;
	AcquireSRWLockExclusive(&g_pipe_srv_lock);
	g_pipe_srvs[slot].active = 0;
	g_pipe_srvs[slot].path[0] = '\0';
	ReleaseSRWLockExclusive(&g_pipe_srv_lock);
}

int32_t nira_pipe_chmod(uint8_t* path, int32_t mode) {
	(void)path;
	(void)mode;
	return 0;
}

int32_t nira_pipe_sockname(int64_t handle, uint8_t* buf, int32_t cap) {
	(void)handle; (void)buf; (void)cap;
	return -ENOSYS;
}

int32_t nira_pipe_peername(int64_t handle, uint8_t* buf, int32_t cap) {
	(void)handle; (void)buf; (void)cap;
	return -ENOSYS;
}

/* ---- TTY (uv_tty_t) ---- */

static SRWLOCK g_tty_lock = SRWLOCK_INIT;
static HANDLE g_tty_saved_handle = INVALID_HANDLE_VALUE;
static DWORD g_tty_orig_mode = 0;

int32_t nira_tty_is_tty(int64_t handle) {
	if (handle < 0) return 0;
	HANDLE h = (HANDLE)_get_osfhandle((int)handle);
	if (h == INVALID_HANDLE_VALUE) return 0;
	DWORD mode = 0;
	return GetConsoleMode(h, &mode) ? 1 : 0;
}

int32_t nira_tty_set_mode(int64_t handle, int32_t mode) {
	if (handle < 0) return -EBADF;
	HANDLE h = (HANDLE)_get_osfhandle((int)handle);
	if (h == INVALID_HANDLE_VALUE) return -EBADF;
	DWORD cur = 0;
	if (!GetConsoleMode(h, &cur)) return -EINVAL;

	AcquireSRWLockExclusive(&g_tty_lock);
	if (g_tty_saved_handle == INVALID_HANDLE_VALUE) {
		g_tty_saved_handle = h;
		g_tty_orig_mode = cur;
	}
	DWORD target = g_tty_orig_mode;
	if (mode == 0) {
		target = g_tty_orig_mode;
	} else if (mode == 1) {
		target = (g_tty_orig_mode & ~(DWORD)(ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT)) | ENABLE_WINDOW_INPUT;
	} else if (mode == 2) {
		target = (g_tty_orig_mode & ~(DWORD)(ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT)) | ENABLE_VIRTUAL_TERMINAL_INPUT;
	} else {
		ReleaseSRWLockExclusive(&g_tty_lock);
		return -EINVAL;
	}
	BOOL ok = SetConsoleMode(h, target);
	DWORD err = ok ? 0 : GetLastError();
	ReleaseSRWLockExclusive(&g_tty_lock);
	return ok ? 0 : -(int32_t)err;
}

int32_t nira_tty_reset_mode(void) {
	AcquireSRWLockExclusive(&g_tty_lock);
	if (g_tty_saved_handle == INVALID_HANDLE_VALUE) {
		ReleaseSRWLockExclusive(&g_tty_lock);
		return 0;
	}
	BOOL ok = SetConsoleMode(g_tty_saved_handle, g_tty_orig_mode);
	DWORD err = ok ? 0 : GetLastError();
	if (ok) g_tty_saved_handle = INVALID_HANDLE_VALUE;
	ReleaseSRWLockExclusive(&g_tty_lock);
	return ok ? 0 : -(int32_t)err;
}

int32_t nira_tty_get_winsize(int64_t handle, int32_t* outWidth, int32_t* outHeight) {
	if (outWidth) *outWidth = 0;
	if (outHeight) *outHeight = 0;
	if (handle < 0) return -EBADF;
	HANDLE h = (HANDLE)_get_osfhandle((int)handle);
	if (h == INVALID_HANDLE_VALUE) return -EBADF;
	CONSOLE_SCREEN_BUFFER_INFO info;
	if (!GetConsoleScreenBufferInfo(h, &info)) return -(int32_t)GetLastError();
	if (outWidth) *outWidth = (int32_t)(info.srWindow.Right - info.srWindow.Left + 1);
	if (outHeight) *outHeight = (int32_t)(info.srWindow.Bottom - info.srWindow.Top + 1);
	return 0;
}

/* ---- Process & Environment (uv_process_t) ---- */

int32_t nira_process_argc(void) {
	return (int32_t)NrxCliArgc;
}

uint8_t* nira_process_argv_at(int32_t idx) {
	if (idx < 0 || idx >= NrxCliArgc || !NrxCliArgv) return NULL;
	return (uint8_t*)NrxCliArgv[idx];
}

int32_t nira_process_get_pid(void) {
	return (int32_t)GetCurrentProcessId();
}

int32_t nira_process_get_ppid(void) {
	return 0;
}

uint8_t* nira_process_get_env(uint8_t* name, int32_t* outFound) {
	if (outFound) *outFound = 0;
	if (!name || !name[0]) return NULL;
	const char* v = getenv((const char*)name);
	if (!v) return NULL;
	if (outFound) *outFound = 1;
	return (uint8_t*)v;
}

int32_t nira_process_set_env(uint8_t* name, uint8_t* value) {
	if (!name || !name[0]) return -EINVAL;
	return SetEnvironmentVariableA((const char*)name, value ? (const char*)value : "") ? 0 : -(int32_t)GetLastError();
}

int32_t nira_process_unset_env(uint8_t* name) {
	if (!name || !name[0]) return -EINVAL;
	return SetEnvironmentVariableA((const char*)name, NULL) ? 0 : -(int32_t)GetLastError();
}

uint8_t* nira_process_list_env(int64_t* outLen) {
	if (outLen) *outLen = 0;
	LPCH block = GetEnvironmentStringsA();
	if (!block) return NULL;
	const char* p = block;
	size_t total = 0;
	while (*p) {
		size_t n = strlen(p);
		total += n + 1;
		p += n + 1;
	}
	if (total == 0) {
		FreeEnvironmentStringsA(block);
		return NULL;
	}
	uint8_t* buf = (uint8_t*)malloc(total + 1);
	if (!buf) {
		FreeEnvironmentStringsA(block);
		return NULL;
	}
	memcpy(buf, block, total);
	buf[total] = 0;
	FreeEnvironmentStringsA(block);
	if (outLen) *outLen = (int64_t)total;
	return buf;
}

int32_t nira_process_exe_path(uint8_t* buf, int32_t cap) {
	if (!buf || cap <= 1) return -EINVAL;
	DWORD n = GetModuleFileNameA(NULL, (char*)buf, (DWORD)(cap - 1));
	if (n == 0) return -(int32_t)GetLastError();
	buf[n] = '\0';
	return (int32_t)n;
}

void nira_process_exit(int32_t code) {
	exit((int)code);
}

static void nira_win_append_quoted_arg(char** buf, size_t* len, size_t* cap, const char* arg) {
	size_t alen = strlen(arg);
	int needQuote = (alen == 0);
	for (size_t i = 0; i < alen; i++) {
		if (arg[i] == ' ' || arg[i] == '\t' || arg[i] == '"' || arg[i] == '\n' || arg[i] == '\v') {
			needQuote = 1;
			break;
		}
	}
	size_t needed = *len + alen * 2 + 16;
	if (needed > *cap) {
		*cap = needed * 2;
		*buf = (char*)realloc(*buf, *cap);
	}
	if (*len > 0) (*buf)[(*len)++] = ' ';
	if (!needQuote) {
		memcpy(*buf + *len, arg, alen);
		*len += alen;
		(*buf)[*len] = '\0';
		return;
	}
	(*buf)[(*len)++] = '"';
	size_t backslashes = 0;
	for (size_t i = 0; i < alen; i++) {
		char c = arg[i];
		if (c == '\\') {
			backslashes++;
		} else if (c == '"') {
			for (size_t b = 0; b < backslashes * 2 + 1; b++) (*buf)[(*len)++] = '\\';
			(*buf)[(*len)++] = '"';
			backslashes = 0;
		} else {
			for (size_t b = 0; b < backslashes; b++) (*buf)[(*len)++] = '\\';
			backslashes = 0;
			(*buf)[(*len)++] = c;
		}
	}
	for (size_t b = 0; b < backslashes * 2; b++) (*buf)[(*len)++] = '\\';
	(*buf)[(*len)++] = '"';
	(*buf)[*len] = '\0';
}

static char* nira_win_build_cmdline(const char* prog, const char* packedArgs, int64_t packedLen, int32_t argCount) {
	size_t cap = 256;
	size_t len = 0;
	char* cmd = (char*)malloc(cap);
	if (!cmd) return NULL;
	cmd[0] = '\0';
	if (prog) nira_win_append_quoted_arg(&cmd, &len, &cap, prog);
	int32_t idx = 0;
	int64_t pos = 0;
	while (idx < argCount && pos < packedLen) {
		const char* a = packedArgs + pos;
		nira_win_append_quoted_arg(&cmd, &len, &cap, a);
		while (pos < packedLen && packedArgs[pos] != '\0') pos++;
		if (pos < packedLen) pos++;
		idx++;
	}
	return cmd;
}

int32_t nira_process_exec(uint8_t* prog, uint8_t* packedArgs, int64_t packedLen, int32_t argCount) {
	if (!prog || !prog[0]) return -1;
	char* cmdLine = nira_win_build_cmdline((const char*)prog, (const char*)packedArgs, packedLen, argCount);
	if (!cmdLine) return -1;
	STARTUPINFOA si;
	PROCESS_INFORMATION pi;
	ZeroMemory(&si, sizeof(si));
	si.cb = sizeof(si);
	ZeroMemory(&pi, sizeof(pi));
	BOOL ok = CreateProcessA(NULL, cmdLine, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi);
	free(cmdLine);
	if (!ok) return -1;
	WaitForSingleObject(pi.hProcess, INFINITE);
	DWORD exitCode = 1;
	GetExitCodeProcess(pi.hProcess, &exitCode);
	CloseHandle(pi.hProcess);
	CloseHandle(pi.hThread);
	return (int32_t)exitCode;
}

/* Process handle table to keep hProcess open until release (prevents fast-exit race & PID reuse) */
#define NIRA_MAX_PROCS 256
typedef struct NiraWinProcSlot {
	int active;
	HANDLE hProcess;
	DWORD pid;
} NiraWinProcSlot;

static SRWLOCK g_proc_lock = SRWLOCK_INIT;
static NiraWinProcSlot g_proc_slots[NIRA_MAX_PROCS];

static int64_t nira_win_proc_alloc(HANDLE hProcess, DWORD pid) {
	AcquireSRWLockExclusive(&g_proc_lock);
	for (int i = 0; i < NIRA_MAX_PROCS; i++) {
		if (!g_proc_slots[i].active) {
			g_proc_slots[i].active = 1;
			g_proc_slots[i].hProcess = hProcess;
			g_proc_slots[i].pid = pid;
			ReleaseSRWLockExclusive(&g_proc_lock);
			return (int64_t)(i + 1);
		}
	}
	ReleaseSRWLockExclusive(&g_proc_lock);
	return -1;
}

int64_t nira_process_spawn_ex(
	uint8_t* packedArgv,
	int64_t packedLen,
	int32_t argCount,
	uint8_t* cwd,
	uint8_t* packedEnv,
	int64_t envLen,
	int32_t envCount,
	int32_t clearEnv,
	int32_t stdinMode,
	int64_t stdinFd,
	int32_t stdoutMode,
	int64_t stdoutFd,
	int32_t stderrMode,
	int64_t stderrFd,
	int32_t detached,
	int64_t* outStdinHandle,
	int64_t* outStdoutHandle,
	int64_t* outStderrHandle,
	int32_t* outPid,
	int32_t* outErrno
) {
	if (outStdinHandle) *outStdinHandle = -1;
	if (outStdoutHandle) *outStdoutHandle = -1;
	if (outStderrHandle) *outStderrHandle = -1;
	if (outPid) *outPid = -1;
	if (outErrno) *outErrno = 0;
	if (!packedArgv || argCount <= 0) {
		if (outErrno) *outErrno = EINVAL;
		return -1;
	}

	char* cmdLine = nira_win_build_cmdline(NULL, (const char*)packedArgv, packedLen, argCount);
	if (!cmdLine) {
		if (outErrno) *outErrno = ENOMEM;
		return -1;
	}

	HANDLE inR = INVALID_HANDLE_VALUE, inW = INVALID_HANDLE_VALUE;
	HANDLE outR = INVALID_HANDLE_VALUE, outW = INVALID_HANDLE_VALUE;
	HANDLE errR = INVALID_HANDLE_VALUE, errW = INVALID_HANDLE_VALUE;
	HANDLE nullIn = INVALID_HANDLE_VALUE, nullOut = INVALID_HANDLE_VALUE;
	SECURITY_ATTRIBUTES saInherit = { sizeof(SECURITY_ATTRIBUTES), NULL, TRUE };

	if (stdinMode == 0) {
		int rc = nira_win_create_overlapped_pipe(&inR, &inW, TRUE, FALSE);
		if (rc < 0) { if (outErrno) *outErrno = -rc; free(cmdLine); return -1; }
	}
	if (stdoutMode == 0) {
		int rc = nira_win_create_overlapped_pipe(&outR, &outW, FALSE, TRUE);
		if (rc < 0) {
			if (outErrno) *outErrno = -rc;
			if (inR != INVALID_HANDLE_VALUE) CloseHandle(inR);
			if (inW != INVALID_HANDLE_VALUE) CloseHandle(inW);
			free(cmdLine);
			return -1;
		}
	}
	if (stderrMode == 0) {
		int rc = nira_win_create_overlapped_pipe(&errR, &errW, FALSE, TRUE);
		if (rc < 0) {
			if (outErrno) *outErrno = -rc;
			if (inR != INVALID_HANDLE_VALUE) CloseHandle(inR);
			if (inW != INVALID_HANDLE_VALUE) CloseHandle(inW);
			if (outR != INVALID_HANDLE_VALUE) CloseHandle(outR);
			if (outW != INVALID_HANDLE_VALUE) CloseHandle(outW);
			free(cmdLine);
			return -1;
		}
	}

	STARTUPINFOA si;
	PROCESS_INFORMATION pi;
	ZeroMemory(&si, sizeof(si));
	si.cb = sizeof(si);
	si.dwFlags = STARTF_USESTDHANDLES;
	ZeroMemory(&pi, sizeof(pi));

	if (stdinMode == 0) si.hStdInput = inR;
	else if (stdinMode == 2) { nullIn = CreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &saInherit, OPEN_EXISTING, 0, NULL); si.hStdInput = nullIn; }
	else if (stdinMode == 3 && stdinFd >= 0) si.hStdInput = (HANDLE)_get_osfhandle((int)stdinFd);
	else si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

	if (stdoutMode == 0) si.hStdOutput = outW;
	else if (stdoutMode == 2) { nullOut = CreateFileA("NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &saInherit, OPEN_EXISTING, 0, NULL); si.hStdOutput = nullOut; }
	else if (stdoutMode == 3 && stdoutFd >= 0) si.hStdOutput = (HANDLE)_get_osfhandle((int)stdoutFd);
	else si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);

	if (stderrMode == 0) si.hStdError = errW;
	else if (stderrMode == 2) {
		if (nullOut == INVALID_HANDLE_VALUE) nullOut = CreateFileA("NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &saInherit, OPEN_EXISTING, 0, NULL);
		si.hStdError = nullOut;
	}
	else if (stderrMode == 3 && stderrFd >= 0) si.hStdError = (HANDLE)_get_osfhandle((int)stderrFd);
	else si.hStdError = GetStdHandle(STD_ERROR_HANDLE);

	char* envBlock = NULL;
	if (clearEnv || (packedEnv && envCount > 0 && envLen > 0)) {
		size_t cap = (size_t)(envLen > 0 ? envLen : 0) + 16;
		LPCH curEnv = clearEnv ? NULL : GetEnvironmentStringsA();
		size_t curLen = 0;
		if (curEnv) {
			const char* p = curEnv;
			while (*p) { size_t n = strlen(p); curLen += n + 1; p += n + 1; }
		}
		cap += curLen;
		envBlock = (char*)malloc(cap);
		if (envBlock) {
			size_t off = 0;
			if (curEnv && curLen > 0) {
				memcpy(envBlock, curEnv, curLen);
				off += curLen;
			}
			if (packedEnv && envLen > 0 && envCount > 0) {
				memcpy(envBlock + off, packedEnv, (size_t)envLen);
				off += (size_t)envLen;
			}
			envBlock[off] = '\0';
			envBlock[off + 1] = '\0';
		}
		if (curEnv) FreeEnvironmentStringsA(curEnv);
	}

	DWORD flags = detached ? (CREATE_NEW_PROCESS_GROUP | DETACHED_PROCESS) : 0;
	const char* workDir = (cwd && cwd[0]) ? (const char*)cwd : NULL;
	BOOL ok = CreateProcessA(NULL, cmdLine, NULL, NULL, TRUE, flags, envBlock, workDir, &si, &pi);
	DWORD lastErr = ok ? 0 : GetLastError();
	free(cmdLine);
	if (envBlock) free(envBlock);
	if (inR != INVALID_HANDLE_VALUE) CloseHandle(inR);
	if (outW != INVALID_HANDLE_VALUE) CloseHandle(outW);
	if (errW != INVALID_HANDLE_VALUE) CloseHandle(errW);
	if (nullIn != INVALID_HANDLE_VALUE) CloseHandle(nullIn);
	if (nullOut != INVALID_HANDLE_VALUE) CloseHandle(nullOut);

	if (!ok) {
		if (inW != INVALID_HANDLE_VALUE) CloseHandle(inW);
		if (outR != INVALID_HANDLE_VALUE) CloseHandle(outR);
		if (errR != INVALID_HANDLE_VALUE) CloseHandle(errR);
		if (outErrno) *outErrno = (int32_t)lastErr;
		return -1;
	}

	CloseHandle(pi.hThread);
	int64_t slotHandle = nira_win_proc_alloc(pi.hProcess, pi.dwProcessId);
	if (slotHandle < 0) {
		TerminateProcess(pi.hProcess, 1);
		CloseHandle(pi.hProcess);
		if (inW != INVALID_HANDLE_VALUE) CloseHandle(inW);
		if (outR != INVALID_HANDLE_VALUE) CloseHandle(outR);
		if (errR != INVALID_HANDLE_VALUE) CloseHandle(errR);
		if (outErrno) *outErrno = ENOMEM;
		return -1;
	}

	if (inW != INVALID_HANDLE_VALUE) {
		if (outStdinHandle) *outStdinHandle = (int64_t)_open_osfhandle((intptr_t)inW, _O_WRONLY | _O_BINARY);
		else CloseHandle(inW);
	}
	if (outR != INVALID_HANDLE_VALUE) {
		if (outStdoutHandle) *outStdoutHandle = (int64_t)_open_osfhandle((intptr_t)outR, _O_RDONLY | _O_BINARY);
		else CloseHandle(outR);
	}
	if (errR != INVALID_HANDLE_VALUE) {
		if (outStderrHandle) *outStderrHandle = (int64_t)_open_osfhandle((intptr_t)errR, _O_RDONLY | _O_BINARY);
		else CloseHandle(errR);
	}
	if (outPid) *outPid = (int32_t)pi.dwProcessId;
	return slotHandle;
}

int32_t nira_process_wait_ex(int64_t procHandle, int32_t noHang, int32_t* outExitCode, int32_t* outTermSignal) {
	int slot = (int)procHandle - 1;
	if (slot < 0 || slot >= NIRA_MAX_PROCS) return -EINVAL;
	AcquireSRWLockExclusive(&g_proc_lock);
	HANDLE hProc = g_proc_slots[slot].active ? g_proc_slots[slot].hProcess : INVALID_HANDLE_VALUE;
	ReleaseSRWLockExclusive(&g_proc_lock);
	if (hProc == INVALID_HANDLE_VALUE) return -EINVAL;

	DWORD waitRes = WaitForSingleObject(hProc, noHang ? 0 : INFINITE);
	if (waitRes == WAIT_TIMEOUT) return 0;
	if (waitRes != WAIT_OBJECT_0) return -(int32_t)GetLastError();
	DWORD code = 0;
	if (outExitCode) {
		if (GetExitCodeProcess(hProc, &code)) *outExitCode = (int32_t)code;
		else *outExitCode = -1;
	}
	if (outTermSignal) *outTermSignal = 0;
	return 1;
}

int32_t nira_process_kill_ex(int64_t procHandle, int32_t sig) {
	(void)sig;
	int slot = (int)procHandle - 1;
	if (slot < 0 || slot >= NIRA_MAX_PROCS) return -EINVAL;
	AcquireSRWLockExclusive(&g_proc_lock);
	HANDLE hProc = g_proc_slots[slot].active ? g_proc_slots[slot].hProcess : INVALID_HANDLE_VALUE;
	ReleaseSRWLockExclusive(&g_proc_lock);
	if (hProc == INVALID_HANDLE_VALUE) return -EINVAL;
	return TerminateProcess(hProc, 1) ? 0 : -(int32_t)GetLastError();
}

void nira_process_release(int64_t procHandle) {
	int slot = (int)procHandle - 1;
	if (slot < 0 || slot >= NIRA_MAX_PROCS) return;
	AcquireSRWLockExclusive(&g_proc_lock);
	if (g_proc_slots[slot].active) {
		if (g_proc_slots[slot].hProcess != INVALID_HANDLE_VALUE) {
			CloseHandle(g_proc_slots[slot].hProcess);
		}
		g_proc_slots[slot].hProcess = INVALID_HANDLE_VALUE;
		g_proc_slots[slot].active = 0;
	}
	ReleaseSRWLockExclusive(&g_proc_lock);
}

/* ---- Signal (uv_signal_t — multi-watcher + ConsoleCtrlHandler) ---- */

#define NIRA_MAX_SIGNALS 32
#define NIRA_MAX_SIGNAL_WATCHERS 128

typedef struct NiraSignalWatcher {
	_Atomic int active;
	_Atomic int sig;
	_Atomic int wfd;
	int rfd;
} NiraSignalWatcher;

static SRWLOCK g_signal_lock = SRWLOCK_INIT;
static NiraSignalWatcher g_signal_watchers[NIRA_MAX_SIGNAL_WATCHERS];
static int g_signal_refcounts[NIRA_MAX_SIGNALS];
static int g_signal_inited = 0;
static int g_ctrl_handler_installed = 0;

static void nira_signal_dispatch(int sig) {
	if (sig <= 0 || sig >= NIRA_MAX_SIGNALS) return;
	uint8_t b = (uint8_t)sig;
	for (int i = 0; i < NIRA_MAX_SIGNAL_WATCHERS; i++) {
		if (atomic_load(&g_signal_watchers[i].active) &&
			atomic_load(&g_signal_watchers[i].sig) == sig) {
			int wfd = atomic_load(&g_signal_watchers[i].wfd);
			if (wfd >= 0) {
				int ign = _write(wfd, &b, 1);
				(void)ign;
			}
		}
	}
}

static void nira_signal_handler(int sig) {
	nira_signal_dispatch(sig);
	signal(sig, nira_signal_handler);
}

static BOOL WINAPI nira_console_ctrl_handler(DWORD ctrlType) {
	int sig = -1;
	if (ctrlType == CTRL_C_EVENT) sig = SIGINT;
	else if (ctrlType == CTRL_BREAK_EVENT) sig = SIGBREAK;
	else if (ctrlType == CTRL_CLOSE_EVENT) sig = 1; /* SIGHUP-like */
	if (sig > 0 && sig < NIRA_MAX_SIGNALS && g_signal_refcounts[sig] > 0) {
		nira_signal_dispatch(sig);
		return TRUE;
	}
	return FALSE;
}

static void nira_signal_init_locked(void) {
	if (g_signal_inited) return;
	for (int i = 0; i < NIRA_MAX_SIGNAL_WATCHERS; i++) {
		atomic_store(&g_signal_watchers[i].active, 0);
		atomic_store(&g_signal_watchers[i].sig, 0);
		atomic_store(&g_signal_watchers[i].wfd, -1);
		g_signal_watchers[i].rfd = -1;
	}
	for (int s = 0; s < NIRA_MAX_SIGNALS; s++) g_signal_refcounts[s] = 0;
	g_signal_inited = 1;
}

int32_t nira_signal_number(int32_t kind) {
	switch (kind) {
		case 0: return SIGINT;
		case 1: return SIGTERM;
		case 2: return 1; /* SIGHUP via CTRL_CLOSE_EVENT */
		case 4: return 9; /* SIGKILL for send/kill */
		case 5: return SIGABRT;
		case 14: return SIGBREAK;
		default: return -1;
	}
}

int64_t nira_signal_watch(int32_t sig, int32_t* outWatcherId) {
	if (outWatcherId) *outWatcherId = -1;
	if (sig <= 0 || sig >= NIRA_MAX_SIGNALS) return -EINVAL;

	AcquireSRWLockExclusive(&g_signal_lock);
	nira_signal_init_locked();
	int slot = -1;
	for (int i = 0; i < NIRA_MAX_SIGNAL_WATCHERS; i++) {
		if (!atomic_load(&g_signal_watchers[i].active)) { slot = i; break; }
	}
	if (slot < 0) {
		ReleaseSRWLockExclusive(&g_signal_lock);
		return -ENOMEM;
	}
	int fds[2] = { -1, -1 };
	if (_pipe(fds, 256, _O_BINARY) != 0) {
		int err = errno;
		ReleaseSRWLockExclusive(&g_signal_lock);
		return -(int64_t)err;
	}
	atomic_store(&g_signal_watchers[slot].sig, (int)sig);
	atomic_store(&g_signal_watchers[slot].wfd, fds[1]);
	g_signal_watchers[slot].rfd = fds[0];
	atomic_store(&g_signal_watchers[slot].active, 1);

	if (g_signal_refcounts[sig] == 0) {
		if (sig == SIGINT || sig == SIGBREAK || sig == 1) {
			if (!g_ctrl_handler_installed) {
				SetConsoleCtrlHandler(nira_console_ctrl_handler, TRUE);
				g_ctrl_handler_installed = 1;
			}
		}
		if (sig == SIGINT || sig == SIGTERM || sig == SIGABRT || sig == SIGBREAK) {
			signal((int)sig, nira_signal_handler);
		}
	}
	g_signal_refcounts[sig]++;
	ReleaseSRWLockExclusive(&g_signal_lock);

	if (outWatcherId) *outWatcherId = (int32_t)slot;
	return (int64_t)fds[0];
}

void nira_signal_unwatch(int32_t watcherId) {
	if (watcherId < 0 || watcherId >= NIRA_MAX_SIGNAL_WATCHERS) return;
	AcquireSRWLockExclusive(&g_signal_lock);
	nira_signal_init_locked();
	if (!atomic_load(&g_signal_watchers[watcherId].active)) {
		ReleaseSRWLockExclusive(&g_signal_lock);
		return;
	}
	int sig = atomic_load(&g_signal_watchers[watcherId].sig);
	atomic_store(&g_signal_watchers[watcherId].active, 0);
	int wfd = atomic_exchange(&g_signal_watchers[watcherId].wfd, -1);
	int rfd = g_signal_watchers[watcherId].rfd;
	g_signal_watchers[watcherId].rfd = -1;
	if (sig > 0 && sig < NIRA_MAX_SIGNALS && g_signal_refcounts[sig] > 0) {
		g_signal_refcounts[sig]--;
		if (g_signal_refcounts[sig] == 0) {
			if (sig == SIGINT || sig == SIGTERM || sig == SIGABRT || sig == SIGBREAK) {
				signal(sig, SIG_DFL);
			}
		}
	}
	ReleaseSRWLockExclusive(&g_signal_lock);
	if (wfd >= 0) _close(wfd);
	if (rfd >= 0) _close(rfd);
}

int32_t nira_signal_ignore(int32_t sig) {
	if (sig <= 0 || sig >= NIRA_MAX_SIGNALS) return -EINVAL;
	return signal((int)sig, SIG_IGN) == SIG_ERR ? -EINVAL : 0;
}

int32_t nira_signal_reset(int32_t sig) {
	if (sig <= 0 || sig >= NIRA_MAX_SIGNALS) return -EINVAL;
	return signal((int)sig, SIG_DFL) == SIG_ERR ? -EINVAL : 0;
}

int32_t nira_signal_raise(int32_t sig) {
	return raise((int)sig) == 0 ? 0 : -1;
}

int32_t nira_signal_send(int32_t pid, int32_t sig) {
	if (pid <= 0) return -EINVAL;
	if (sig == SIGTERM || sig == 9) {
		HANDLE hProc = OpenProcess(PROCESS_TERMINATE, FALSE, (DWORD)pid);
		if (!hProc) return -(int32_t)GetLastError();
		BOOL ok = TerminateProcess(hProc, 1);
		DWORD err = ok ? 0 : GetLastError();
		CloseHandle(hProc);
		return ok ? 0 : -(int32_t)err;
	}
	return -ENOSYS;
}

/* ---- Host Info ---- */

uint8_t* nira_io_host_arch(void) {
#if defined(__x86_64__) || defined(_M_X64)
	return (uint8_t*)"x86_64";
#elif defined(__aarch64__) || defined(_M_ARM64)
	return (uint8_t*)"arm64";
#elif defined(__i386__) || defined(_M_IX86)
	return (uint8_t*)"x86";
#elif defined(__arm__) || defined(_M_ARM)
	return (uint8_t*)"arm";
#else
	return (uint8_t*)"unknown";
#endif
}

int32_t nira_io_cpu_count(void) {
	SYSTEM_INFO si;
	GetSystemInfo(&si);
	return si.dwNumberOfProcessors > 0 ? (int32_t)si.dwNumberOfProcessors : 1;
}
