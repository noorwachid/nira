#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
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

void nira_io_write_stdout(uint8_t* data, int64_t len) {
	if (!data || len <= 0) return;
	fwrite(data, 1, (size_t)len, stdout);
	fflush(stdout);
}

void nira_io_write_stderr(uint8_t* data, int64_t len) {
	if (!data || len <= 0) return;
	fwrite(data, 1, (size_t)len, stderr);
	fflush(stderr);
}

uint8_t* nira_io_read_stdin_line(int64_t* outLen) {
	if (outLen) *outLen = 0;
	size_t cap = 256;
	size_t len = 0;
	uint8_t* buf = (uint8_t*)malloc(cap);
	if (!buf) return NULL;
	int ch;
	while ((ch = fgetc(stdin)) != EOF) {
		if (len + 1 >= cap) {
			cap *= 2;
			uint8_t* nb = (uint8_t*)realloc(buf, cap);
			if (!nb) {
				free(buf);
				return NULL;
			}
			buf = nb;
		}
		buf[len++] = (uint8_t)ch;
		if (ch == '\n') break;
	}
	if (len == 0) {
		free(buf);
		return NULL;
	}
	buf[len] = 0;
	if (outLen) *outLen = (int64_t)len;
	return buf;
}

uint8_t* nira_io_read_stdin_bytes(int64_t count, int64_t* outLen) {
	if (outLen) *outLen = 0;
	if (count <= 0) return NULL;
	uint8_t* buf = (uint8_t*)malloc((size_t)count + 1);
	if (!buf) return NULL;
	size_t got = 0;
	while (got < (size_t)count) {
		size_t n = fread(buf + got, 1, (size_t)count - got, stdin);
		if (n == 0) break;
		got += n;
	}
	if (got == 0) {
		free(buf);
		return NULL;
	}
	buf[got] = 0;
	if (outLen) *outLen = (int64_t)got;
	return buf;
}

void nira_io_free(void* ptr) {
	if (ptr) free(ptr);
}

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
		int n = _write((int)handle, data + off, (unsigned int)(len - off));
		if (n > 0) {
			off += (int64_t)n;
			continue;
		}
		if (n == 0) return -EIO;
		return -(int64_t)errno;
	}
	return off;
}

void nira_io_close_handle(int64_t handle) {
	if (handle >= 0) {
		_close((int)handle);
	}
}

int64_t nira_io_stdin_handle(void) {
	return 0;
}

int64_t nira_io_stdout_handle(void) {
	return 1;
}

int64_t nira_io_stderr_handle(void) {
	return 2;
}

uint8_t* nira_io_strerror(int32_t err) {
	if (err < 0) err = -err;
	return (uint8_t*)strerror((int)err);
}

extern int NrxCliArgc;
extern char** NrxCliArgv;

int32_t nira_process_argc(void) {
	return (int32_t)NrxCliArgc;
}

uint8_t* nira_process_argv_at(int32_t idx) {
	if (idx < 0 || idx >= NrxCliArgc || !NrxCliArgv) return NULL;
	return (uint8_t*)NrxCliArgv[idx];
}

uint8_t* nira_process_get_env(uint8_t* name) {
	if (!name || !name[0]) return NULL;
	return (uint8_t*)getenv((const char*)name);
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

int32_t nira_process_exec_with_stdin(
	uint8_t* prog,
	uint8_t* packedArgs,
	int64_t packedLen,
	int32_t argCount,
	uint8_t* stdinData,
	int64_t stdinLen
) {
	if (!prog || !prog[0]) return -1;
	char* cmdLine = nira_win_build_cmdline((const char*)prog, (const char*)packedArgs, packedLen, argCount);
	if (!cmdLine) return -1;

	SECURITY_ATTRIBUTES sa;
	sa.nLength = sizeof(sa);
	sa.bInheritHandle = TRUE;
	sa.lpSecurityDescriptor = NULL;

	HANDLE hRead = NULL, hWrite = NULL;
	if (!CreatePipe(&hRead, &hWrite, &sa, 0)) {
		free(cmdLine);
		return -1;
	}
	SetHandleInformation(hWrite, HANDLE_FLAG_INHERIT, 0);

	STARTUPINFOA si;
	PROCESS_INFORMATION pi;
	ZeroMemory(&si, sizeof(si));
	si.cb = sizeof(si);
	si.dwFlags = STARTF_USESTDHANDLES;
	si.hStdInput = hRead;
	si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
	si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
	ZeroMemory(&pi, sizeof(pi));

	BOOL ok = CreateProcessA(NULL, cmdLine, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi);
	free(cmdLine);
	CloseHandle(hRead);
	if (!ok) {
		CloseHandle(hWrite);
		return -1;
	}

	int64_t off = 0;
	while (off < stdinLen) {
		DWORD written = 0;
		DWORD chunk = (DWORD)((stdinLen - off) > 65536 ? 65536 : (stdinLen - off));
		if (!WriteFile(hWrite, stdinData + off, chunk, &written, NULL) || written == 0) break;
		off += (int64_t)written;
	}
	CloseHandle(hWrite);

	WaitForSingleObject(pi.hProcess, INFINITE);
	DWORD exitCode = 1;
	GetExitCodeProcess(pi.hProcess, &exitCode);
	CloseHandle(pi.hProcess);
	CloseHandle(pi.hThread);
	return (int32_t)exitCode;
}

int64_t nira_process_spawn(
	uint8_t* packedArgv,
	int64_t packedLen,
	int32_t argCount,
	int64_t* outStdinHandle,
	int64_t* outStdoutHandle,
	int64_t* outStderrHandle
) {
	if (outStdinHandle) *outStdinHandle = -1;
	if (outStdoutHandle) *outStdoutHandle = -1;
	if (outStderrHandle) *outStderrHandle = -1;
	if (!packedArgv || argCount <= 0) return -1;

	char* cmdLine = nira_win_build_cmdline(NULL, (const char*)packedArgv, packedLen, argCount);
	if (!cmdLine) return -1;

	SECURITY_ATTRIBUTES sa;
	sa.nLength = sizeof(sa);
	sa.bInheritHandle = TRUE;
	sa.lpSecurityDescriptor = NULL;

	HANDLE inR = NULL, inW = NULL;
	HANDLE outR = NULL, outW = NULL;
	HANDLE errR = NULL, errW = NULL;
	if (!CreatePipe(&inR, &inW, &sa, 0) || !CreatePipe(&outR, &outW, &sa, 0) || !CreatePipe(&errR, &errW, &sa, 0)) {
		if (inR) CloseHandle(inR); if (inW) CloseHandle(inW);
		if (outR) CloseHandle(outR); if (outW) CloseHandle(outW);
		if (errR) CloseHandle(errR); if (errW) CloseHandle(errW);
		free(cmdLine);
		return -1;
	}
	SetHandleInformation(inW, HANDLE_FLAG_INHERIT, 0);
	SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
	SetHandleInformation(errR, HANDLE_FLAG_INHERIT, 0);

	STARTUPINFOA si;
	PROCESS_INFORMATION pi;
	ZeroMemory(&si, sizeof(si));
	si.cb = sizeof(si);
	si.dwFlags = STARTF_USESTDHANDLES;
	si.hStdInput = inR;
	si.hStdOutput = outW;
	si.hStdError = errW;
	ZeroMemory(&pi, sizeof(pi));

	BOOL ok = CreateProcessA(NULL, cmdLine, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi);
	free(cmdLine);
	CloseHandle(inR);
	CloseHandle(outW);
	CloseHandle(errW);
	if (!ok) {
		CloseHandle(inW);
		CloseHandle(outR);
		CloseHandle(errR);
		return -1;
	}

	if (outStdinHandle) *outStdinHandle = (int64_t)_open_osfhandle((intptr_t)inW, _O_WRONLY | _O_BINARY);
	else CloseHandle(inW);

	if (outStdoutHandle) *outStdoutHandle = (int64_t)_open_osfhandle((intptr_t)outR, _O_RDONLY | _O_BINARY);
	else CloseHandle(outR);

	if (outStderrHandle) *outStderrHandle = (int64_t)_open_osfhandle((intptr_t)errR, _O_RDONLY | _O_BINARY);
	else CloseHandle(errR);

	CloseHandle(pi.hThread);
	DWORD pid = pi.dwProcessId;
	CloseHandle(pi.hProcess);
	return (int64_t)pid;
}

int32_t nira_process_wait(int32_t pid, int32_t noHang, int32_t* outExitCode) {
	if (pid <= 0) return -1;
	HANDLE hProc = OpenProcess(PROCESS_QUERY_INFORMATION | SYNCHRONIZE, FALSE, (DWORD)pid);
	if (!hProc) return -1;
	DWORD waitRes = WaitForSingleObject(hProc, noHang ? 0 : INFINITE);
	if (waitRes == WAIT_TIMEOUT) {
		CloseHandle(hProc);
		return 0;
	}
	if (waitRes != WAIT_OBJECT_0) {
		CloseHandle(hProc);
		return -1;
	}
	DWORD code = 0;
	if (outExitCode) {
		if (GetExitCodeProcess(hProc, &code)) *outExitCode = (int32_t)code;
		else *outExitCode = -1;
	}
	CloseHandle(hProc);
	return 1;
}

int32_t nira_process_kill(int32_t pid, int32_t sig) {
	(void)sig;
	if (pid <= 0) return -1;
	HANDLE hProc = OpenProcess(PROCESS_TERMINATE, FALSE, (DWORD)pid);
	if (!hProc) return -1;
	BOOL ok = TerminateProcess(hProc, 1);
	CloseHandle(hProc);
	return ok ? 0 : -1;
}

static _Atomic int32_t g_stdin_reading = 0;

int32_t nira_io_stdin_reading(void) {
	return atomic_load(&g_stdin_reading);
}

void nira_io_set_stdin_reading(int32_t reading) {
	atomic_store(&g_stdin_reading, reading ? 1 : 0);
}

#define NIRA_MAX_SIGNALS 32
static int g_signal_write_fds[NIRA_MAX_SIGNALS];
static int g_signal_read_fds[NIRA_MAX_SIGNALS];
static int g_signal_inited = 0;

static void nira_signal_init_tables(void) {
	if (g_signal_inited) return;
	for (int i = 0; i < NIRA_MAX_SIGNALS; i++) {
		g_signal_write_fds[i] = -1;
		g_signal_read_fds[i] = -1;
	}
	g_signal_inited = 1;
}

static void nira_signal_handler(int sig) {
	if (sig <= 0 || sig >= NIRA_MAX_SIGNALS) return;
	int wfd = g_signal_write_fds[sig];
	if (wfd >= 0) {
		uint8_t b = (uint8_t)sig;
		int ignored = _write(wfd, &b, 1);
		(void)ignored;
	}
	signal(sig, nira_signal_handler);
}

int32_t nira_signal_number(int32_t kind) {
	switch (kind) {
		case 0: return SIGINT;
		case 1: return SIGTERM;
		default: return -1;
	}
}

int64_t nira_signal_watch(int32_t sig) {
	nira_signal_init_tables();
	if (sig <= 0 || sig >= NIRA_MAX_SIGNALS) return -EINVAL;
	if (g_signal_read_fds[sig] >= 0) return (int64_t)g_signal_read_fds[sig];
	int fds[2] = { -1, -1 };
	if (_pipe(fds, 256, _O_BINARY) != 0) return -(int64_t)errno;
	g_signal_write_fds[sig] = fds[1];
	g_signal_read_fds[sig] = fds[0];
	if (signal((int)sig, nira_signal_handler) == SIG_ERR) {
		g_signal_write_fds[sig] = -1;
		g_signal_read_fds[sig] = -1;
		_close(fds[0]);
		_close(fds[1]);
		return -EINVAL;
	}
	return (int64_t)fds[0];
}

void nira_signal_unwatch(int32_t sig) {
	nira_signal_init_tables();
	if (sig <= 0 || sig >= NIRA_MAX_SIGNALS) return;
	signal((int)sig, SIG_DFL);
	if (g_signal_write_fds[sig] >= 0) { _close(g_signal_write_fds[sig]); g_signal_write_fds[sig] = -1; }
	if (g_signal_read_fds[sig] >= 0) { _close(g_signal_read_fds[sig]); g_signal_read_fds[sig] = -1; }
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
	(void)pid;
	(void)sig;
	return -ENOSYS;
}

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
