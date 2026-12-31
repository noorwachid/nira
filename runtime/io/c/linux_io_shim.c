#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

extern char** environ;
extern int NrxCliArgc;
extern char** NrxCliArgv;

/* ---- Helpers & Errors ---- */

void nira_io_free(void* ptr) {
	if (ptr) free(ptr);
}

uint8_t* nira_io_ptr_offset(uint8_t* ptr, int64_t offset) {
	if (!ptr) return NULL;
	return ptr + offset;
}

#if defined(__TINYC__)
#define NIRA_TLS
#else
#define NIRA_TLS _Thread_local
#endif

static NIRA_TLS char g_io_err_buf[256];

uint8_t* nira_io_strerror(int32_t err) {
	if (err < 0) err = -err;
	if (err == 0) {
		g_io_err_buf[0] = '\0';
		return (uint8_t*)g_io_err_buf;
	}
#if defined(__GLIBC__) && defined(_GNU_SOURCE)
	char* s = strerror_r((int)err, g_io_err_buf, sizeof(g_io_err_buf));
	return (uint8_t*)(s ? s : g_io_err_buf);
#else
	if (strerror_r((int)err, g_io_err_buf, sizeof(g_io_err_buf)) != 0) {
		snprintf(g_io_err_buf, sizeof(g_io_err_buf), "errno %d", (int)err);
	}
	return (uint8_t*)g_io_err_buf;
#endif
}

int32_t nira_io_error_kind(int32_t err) {
	if (err < 0) err = -err;
	switch (err) {
		case ENOENT: return 1;
		case EACCES:
		case EPERM: return 2;
		case EEXIST: return 3;
		case EINVAL: return 4;
		case EPIPE: return 5;
		case EAGAIN:
#if defined(EWOULDBLOCK) && EWOULDBLOCK != EAGAIN
		case EWOULDBLOCK:
#endif
			return 6;
		case EINTR: return 7;
		case ETIMEDOUT: return 8;
		case ECONNREFUSED: return 9;
		case ECONNRESET: return 10;
		case EADDRINUSE: return 11;
		case EADDRNOTAVAIL: return 12;
		case ENOTCONN: return 13;
		case EBADF: return 15;
		case ENOSYS:
#ifdef ENOTSUP
		case ENOTSUP:
#endif
#if defined(EOPNOTSUPP) && (!defined(ENOTSUP) || EOPNOTSUPP != ENOTSUP)
		case EOPNOTSUPP:
#endif
			return 16;
		default: return 0;
	}
}

static void nira_io_set_cloexec(int fd) {
	if (fd >= 0) {
		fcntl(fd, F_SETFD, FD_CLOEXEC);
	}
}

static void nira_io_disable_sigpipe(int fd) {
#ifdef SO_NOSIGPIPE
	if (fd >= 0) {
		int yes = 1;
		setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
	}
#else
	(void)fd;
#endif
}

static int nira_io_make_pipe_cloexec(int fds[2]) {
#if defined(__linux__)
	if (pipe2(fds, O_CLOEXEC) == 0) return 0;
	if (errno != ENOSYS) return -1;
#endif
	if (pipe(fds) != 0) return -1;
	nira_io_set_cloexec(fds[0]);
	nira_io_set_cloexec(fds[1]);
	return 0;
}

/* ---- Raw Handle I/O ---- */

int64_t nira_io_read_handle(int64_t handle, uint8_t* buf, int64_t maxBytes) {
	if (handle < 0 || !buf || maxBytes <= 0) return -EINVAL;
	while (1) {
		ssize_t n = read((int)handle, buf, (size_t)maxBytes);
		if (n >= 0) return (int64_t)n;
		if (errno == EINTR) continue;
		return -(int64_t)errno;
	}
}

int64_t nira_io_write_handle(int64_t handle, uint8_t* data, int64_t len) {
	if (handle < 0) return -EBADF;
	if (!data || len <= 0) return 0;
	while (1) {
		ssize_t n = write((int)handle, data, (size_t)len);
		if (n >= 0) return (int64_t)n;
		if (errno == EINTR) continue;
		return -(int64_t)errno;
	}
}

int64_t nira_io_write_all_handle(int64_t handle, uint8_t* data, int64_t len) {
	if (handle < 0) return -EBADF;
	if (!data || len <= 0) return 0;
	int64_t off = 0;
	while (off < len) {
		ssize_t n = write((int)handle, data + off, (size_t)(len - off));
		if (n > 0) {
			off += (int64_t)n;
			continue;
		}
		if (n == 0) return -EIO;
		if (errno == EINTR) continue;
		return -(int64_t)errno;
	}
	return off;
}

int64_t nira_io_try_write_handle(int64_t handle, uint8_t* data, int64_t len) {
	if (handle < 0) return -EBADF;
	if (!data || len <= 0) return 0;
	int fd = (int)handle;
	int oldFlags = fcntl(fd, F_GETFL, 0);
	if (oldFlags < 0) return -(int64_t)errno;
	int restore = 0;
	if (!(oldFlags & O_NONBLOCK)) {
		if (fcntl(fd, F_SETFL, oldFlags | O_NONBLOCK) == 0) {
			restore = 1;
		}
	}
	ssize_t n;
	int err = 0;
	while (1) {
		n = write(fd, data, (size_t)len);
		if (n >= 0) break;
		if (errno == EINTR) continue;
		err = errno;
		break;
	}
	if (restore) {
		fcntl(fd, F_SETFL, oldFlags);
	}
	if (n >= 0) return (int64_t)n;
	return -(int64_t)err;
}

int64_t nira_io_try_write_all_handle(int64_t handle, uint8_t* data, int64_t len) {
	if (handle < 0) return -EBADF;
	if (!data || len <= 0) return 0;
	int fd = (int)handle;
	int oldFlags = fcntl(fd, F_GETFL, 0);
	if (oldFlags < 0) return -(int64_t)errno;
	int restore = 0;
	if (!(oldFlags & O_NONBLOCK)) {
		if (fcntl(fd, F_SETFL, oldFlags | O_NONBLOCK) == 0) {
			restore = 1;
		}
	}
	int64_t off = 0;
	int err = 0;
	while (off < len) {
		ssize_t n = write(fd, data + off, (size_t)(len - off));
		if (n > 0) {
			off += (int64_t)n;
			continue;
		}
		if (n == 0) {
			err = EIO;
			break;
		}
		if (errno == EINTR) continue;
		err = errno;
		break;
	}
	if (restore) {
		fcntl(fd, F_SETFL, oldFlags);
	}
	if (off > 0) {
		if (err == 0 || err == EAGAIN || err == EWOULDBLOCK) return off;
		return -(int64_t)err;
	}
	return err != 0 ? -(int64_t)err : 0;
}

int32_t nira_io_shutdown_handle(int64_t handle) {
	if (handle < 0) return -EBADF;
	if (shutdown((int)handle, SHUT_WR) == 0) return 0;
	return -(int32_t)errno;
}

void nira_io_close_handle(int64_t handle) {
	if (handle >= 0) {
		close((int)handle);
	}
}

int64_t nira_io_stdin_handle(void) { return (int64_t)STDIN_FILENO; }
int64_t nira_io_stdout_handle(void) { return (int64_t)STDOUT_FILENO; }
int64_t nira_io_stderr_handle(void) { return (int64_t)STDERR_FILENO; }

static _Atomic int32_t g_stdin_reading = 0;

int32_t nira_io_stdin_reading(void) {
	return atomic_load(&g_stdin_reading);
}

void nira_io_set_stdin_reading(int32_t reading) {
	atomic_store(&g_stdin_reading, reading ? 1 : 0);
}

/* ---- Pipe & Unix Domain Socket (uv_pipe_t) ---- */

int32_t nira_pipe_pair(int64_t* outReadHandle, int64_t* outWriteHandle) {
	if (outReadHandle) *outReadHandle = -1;
	if (outWriteHandle) *outWriteHandle = -1;
	int fds[2] = { -1, -1 };
	if (nira_io_make_pipe_cloexec(fds) != 0) {
		return -(int32_t)errno;
	}
	if (outReadHandle) *outReadHandle = (int64_t)fds[0];
	else close(fds[0]);
	if (outWriteHandle) *outWriteHandle = (int64_t)fds[1];
	else close(fds[1]);
	return 0;
}

int64_t nira_pipe_listen(uint8_t* path, int32_t backlog) {
	if (!path || !path[0]) return -EINVAL;
	struct sockaddr_un addr;
	memset(&addr, 0, sizeof(addr));
	size_t plen = strlen((const char*)path);
	if (plen >= sizeof(addr.sun_path)) return -ENAMETOOLONG;

	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) return -(int64_t)errno;
	nira_io_set_cloexec(fd);
	nira_io_disable_sigpipe(fd);

	struct stat st;
	if (lstat((const char*)path, &st) == 0 && S_ISSOCK(st.st_mode)) {
		unlink((const char*)path);
	}

	addr.sun_family = AF_UNIX;
	memcpy(addr.sun_path, path, plen + 1);
	if (bind(fd, (struct sockaddr*)&addr, (socklen_t)sizeof(addr)) != 0) {
		int err = errno;
		close(fd);
		return -(int64_t)err;
	}
	if (listen(fd, backlog > 0 ? (int)backlog : 128) != 0) {
		int err = errno;
		close(fd);
		unlink((const char*)path);
		return -(int64_t)err;
	}
	return (int64_t)fd;
}

int64_t nira_pipe_accept(int64_t serverHandle) {
	if (serverHandle < 0) return -EBADF;
	int clientFd = -1;
	while (1) {
		clientFd = accept((int)serverHandle, NULL, NULL);
		if (clientFd >= 0) break;
		if (errno == EINTR) continue;
		return -(int64_t)errno;
	}
	nira_io_set_cloexec(clientFd);
	nira_io_disable_sigpipe(clientFd);
	return (int64_t)clientFd;
}

int64_t nira_pipe_connect(uint8_t* path) {
	if (!path || !path[0]) return -EINVAL;
	struct sockaddr_un addr;
	memset(&addr, 0, sizeof(addr));
	size_t plen = strlen((const char*)path);
	if (plen >= sizeof(addr.sun_path)) return -ENAMETOOLONG;

	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) return -(int64_t)errno;
	nira_io_set_cloexec(fd);
	nira_io_disable_sigpipe(fd);

	addr.sun_family = AF_UNIX;
	memcpy(addr.sun_path, path, plen + 1);
	while (connect(fd, (struct sockaddr*)&addr, (socklen_t)sizeof(addr)) != 0) {
		if (errno == EINTR) continue;
		int err = errno;
		close(fd);
		return -(int64_t)err;
	}
	return (int64_t)fd;
}

void nira_pipe_close_server(int64_t serverHandle, uint8_t* unlinkPath) {
	if (serverHandle >= 0) {
		close((int)serverHandle);
	}
	if (unlinkPath && unlinkPath[0]) {
		struct stat st;
		if (lstat((const char*)unlinkPath, &st) == 0 && S_ISSOCK(st.st_mode)) {
			unlink((const char*)unlinkPath);
		}
	}
}

int32_t nira_pipe_chmod(uint8_t* path, int32_t mode) {
	if (!path || !path[0]) return -EINVAL;
	if (chmod((const char*)path, (mode_t)mode) != 0) return -(int32_t)errno;
	return 0;
}

int32_t nira_pipe_sockname(int64_t handle, uint8_t* buf, int32_t cap) {
	if (handle < 0 || !buf || cap <= 0) return -EINVAL;
	struct sockaddr_un addr;
	socklen_t slen = sizeof(addr);
	memset(&addr, 0, sizeof(addr));
	if (getsockname((int)handle, (struct sockaddr*)&addr, &slen) != 0) {
		return -(int32_t)errno;
	}
	if (addr.sun_family != AF_UNIX) return -EINVAL;
	size_t n = strnlen(addr.sun_path, sizeof(addr.sun_path));
	if ((int32_t)n >= cap) n = (size_t)(cap - 1);
	memcpy(buf, addr.sun_path, n);
	buf[n] = '\0';
	return (int32_t)n;
}

int32_t nira_pipe_peername(int64_t handle, uint8_t* buf, int32_t cap) {
	if (handle < 0 || !buf || cap <= 0) return -EINVAL;
	struct sockaddr_un addr;
	socklen_t slen = sizeof(addr);
	memset(&addr, 0, sizeof(addr));
	if (getpeername((int)handle, (struct sockaddr*)&addr, &slen) != 0) {
		return -(int32_t)errno;
	}
	if (addr.sun_family != AF_UNIX) return -EINVAL;
	size_t n = strnlen(addr.sun_path, sizeof(addr.sun_path));
	if ((int32_t)n >= cap) n = (size_t)(cap - 1);
	memcpy(buf, addr.sun_path, n);
	buf[n] = '\0';
	return (int32_t)n;
}

/* ---- TTY (uv_tty_t) ---- */

static pthread_mutex_t g_tty_mutex = PTHREAD_MUTEX_INITIALIZER;
static int g_tty_saved_fd = -1;
static struct termios g_tty_orig_termios;

int32_t nira_tty_is_tty(int64_t handle) {
	if (handle < 0) return 0;
	return isatty((int)handle) ? 1 : 0;
}

int32_t nira_tty_set_mode(int64_t handle, int32_t mode) {
	if (handle < 0) return -EBADF;
	int fd = (int)handle;
	if (!isatty(fd)) return -ENOTTY;

	pthread_mutex_lock(&g_tty_mutex);
	if (g_tty_saved_fd < 0) {
		if (tcgetattr(fd, &g_tty_orig_termios) != 0) {
			int err = errno;
			pthread_mutex_unlock(&g_tty_mutex);
			return -(int32_t)err;
		}
		g_tty_saved_fd = fd;
	}

	struct termios tmp = g_tty_orig_termios;
	if (mode == 0) {
		/* normal */
		int rc = tcsetattr(fd, TCSANOW, &g_tty_orig_termios);
		int err = errno;
		pthread_mutex_unlock(&g_tty_mutex);
		return rc == 0 ? 0 : -(int32_t)err;
	} else if (mode == 1) {
		/* raw */
		tmp.c_iflag &= ~(unsigned int)(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
		tmp.c_oflag |= (unsigned int)(ONLCR);
		tmp.c_cflag |= (unsigned int)(CS8);
		tmp.c_lflag &= ~(unsigned int)(ECHO | ICANON | IEXTEN | ISIG);
		tmp.c_cc[VMIN] = 1;
		tmp.c_cc[VTIME] = 0;
	} else if (mode == 2) {
		/* raw_io */
		cfmakeraw(&tmp);
		tmp.c_cc[VMIN] = 1;
		tmp.c_cc[VTIME] = 0;
	} else {
		pthread_mutex_unlock(&g_tty_mutex);
		return -EINVAL;
	}
	int rc = tcsetattr(fd, TCSANOW, &tmp);
	int err = errno;
	pthread_mutex_unlock(&g_tty_mutex);
	return rc == 0 ? 0 : -(int32_t)err;
}

int32_t nira_tty_reset_mode(void) {
	pthread_mutex_lock(&g_tty_mutex);
	if (g_tty_saved_fd < 0) {
		pthread_mutex_unlock(&g_tty_mutex);
		return 0;
	}
	int fd = g_tty_saved_fd;
	int rc = tcsetattr(fd, TCSANOW, &g_tty_orig_termios);
	int err = errno;
	if (rc == 0) g_tty_saved_fd = -1;
	pthread_mutex_unlock(&g_tty_mutex);
	return rc == 0 ? 0 : -(int32_t)err;
}

int32_t nira_tty_get_winsize(int64_t handle, int32_t* outWidth, int32_t* outHeight) {
	if (outWidth) *outWidth = 0;
	if (outHeight) *outHeight = 0;
	if (handle < 0) return -EBADF;
	struct winsize ws;
	memset(&ws, 0, sizeof(ws));
	if (ioctl((int)handle, TIOCGWINSZ, &ws) != 0) {
		return -(int32_t)errno;
	}
	if (outWidth) *outWidth = (int32_t)ws.ws_col;
	if (outHeight) *outHeight = (int32_t)ws.ws_row;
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
	return (int32_t)getpid();
}

int32_t nira_process_get_ppid(void) {
	return (int32_t)getppid();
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
	const char* v = value ? (const char*)value : "";
	return setenv((const char*)name, v, 1) == 0 ? 0 : -(int32_t)errno;
}

int32_t nira_process_unset_env(uint8_t* name) {
	if (!name || !name[0]) return -EINVAL;
	return unsetenv((const char*)name) == 0 ? 0 : -(int32_t)errno;
}

uint8_t* nira_process_list_env(int64_t* outLen) {
	if (outLen) *outLen = 0;
	if (!environ) return NULL;
	size_t total = 0;
	for (char** ep = environ; *ep != NULL; ep++) {
		total += strlen(*ep) + 1;
	}
	if (total == 0) return NULL;
	uint8_t* buf = (uint8_t*)malloc(total + 1);
	if (!buf) return NULL;
	size_t off = 0;
	for (char** ep = environ; *ep != NULL; ep++) {
		size_t n = strlen(*ep);
		memcpy(buf + off, *ep, n + 1);
		off += n + 1;
	}
	buf[off] = 0;
	if (outLen) *outLen = (int64_t)off;
	return buf;
}

int32_t nira_process_exe_path(uint8_t* buf, int32_t cap) {
	if (!buf || cap <= 1) return -EINVAL;
#if defined(__APPLE__)
	uint32_t sz = (uint32_t)cap;
	if (_NSGetExecutablePath((char*)buf, &sz) != 0) return -ENAMETOOLONG;
	buf[cap - 1] = '\0';
	return (int32_t)strlen((const char*)buf);
#else
	ssize_t n = readlink("/proc/self/exe", (char*)buf, (size_t)(cap - 1));
	if (n < 0) return -(int32_t)errno;
	buf[n] = '\0';
	return (int32_t)n;
#endif
}

void nira_process_exit(int32_t code) {
	exit((int)code);
}

static char** nira_build_argv(const char* prog, const char* packedArgs, int64_t packedLen, int32_t argCount) {
	char** argv = (char**)calloc((size_t)argCount + 2, sizeof(char*));
	if (!argv) return NULL;
	argv[0] = (char*)prog;
	int32_t idx = 1;
	int64_t pos = 0;
	while (idx <= argCount && pos < packedLen) {
		argv[idx++] = (char*)(packedArgs + pos);
		while (pos < packedLen && packedArgs[pos] != '\0') pos++;
		if (pos < packedLen) pos++;
	}
	argv[idx] = NULL;
	return argv;
}

static char** nira_build_argv_only(const char* packedArgv, int64_t packedLen, int32_t argCount) {
	if (!packedArgv || argCount <= 0) return NULL;
	char** argv = (char**)calloc((size_t)argCount + 1, sizeof(char*));
	if (!argv) return NULL;
	int32_t idx = 0;
	int64_t pos = 0;
	while (idx < argCount && pos < packedLen) {
		argv[idx++] = (char*)(packedArgv + pos);
		while (pos < packedLen && packedArgv[pos] != '\0') pos++;
		if (pos < packedLen) pos++;
	}
	argv[idx] = NULL;
	if (idx == 0 || !argv[0] || !argv[0][0]) {
		free(argv);
		return NULL;
	}
	return argv;
}

int32_t nira_process_exec(uint8_t* prog, uint8_t* packedArgs, int64_t packedLen, int32_t argCount) {
	if (!prog || !prog[0]) return -1;
	char** argv = nira_build_argv((const char*)prog, (const char*)packedArgs, packedLen, argCount);
	if (!argv) return -1;
	pid_t pid = fork();
	if (pid < 0) {
		free(argv);
		return -1;
	}
	if (pid == 0) {
		execvp((const char*)prog, argv);
		_exit(127);
	}
	free(argv);
	int status = 0;
	while (waitpid(pid, &status, 0) < 0) {
		if (errno == EINTR) continue;
		return -1;
	}
	if (WIFEXITED(status)) return (int32_t)WEXITSTATUS(status);
	return -1;
}

/* StdioMode: 0 = pipe, 1 = inherit, 2 = ignore (/dev/null), 3 = fd */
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

	char** argv = nira_build_argv_only((const char*)packedArgv, packedLen, argCount);
	if (!argv) {
		if (outErrno) *outErrno = EINVAL;
		return -1;
	}

	int stdinPipe[2] = { -1, -1 };
	int stdoutPipe[2] = { -1, -1 };
	int stderrPipe[2] = { -1, -1 };
	int errPipe[2] = { -1, -1 };

	if (nira_io_make_pipe_cloexec(errPipe) != 0) {
		if (outErrno) *outErrno = errno;
		free(argv);
		return -1;
	}
	if (stdinMode == 0 && nira_io_make_pipe_cloexec(stdinPipe) != 0) {
		if (outErrno) *outErrno = errno;
		close(errPipe[0]); close(errPipe[1]);
		free(argv);
		return -1;
	}
	if (stdoutMode == 0 && nira_io_make_pipe_cloexec(stdoutPipe) != 0) {
		if (outErrno) *outErrno = errno;
		if (stdinPipe[0] >= 0) { close(stdinPipe[0]); close(stdinPipe[1]); }
		close(errPipe[0]); close(errPipe[1]);
		free(argv);
		return -1;
	}
	if (stderrMode == 0 && nira_io_make_pipe_cloexec(stderrPipe) != 0) {
		if (outErrno) *outErrno = errno;
		if (stdinPipe[0] >= 0) { close(stdinPipe[0]); close(stdinPipe[1]); }
		if (stdoutPipe[0] >= 0) { close(stdoutPipe[0]); close(stdoutPipe[1]); }
		close(errPipe[0]); close(errPipe[1]);
		free(argv);
		return -1;
	}

	pid_t pid = fork();
	if (pid < 0) {
		if (outErrno) *outErrno = errno;
		if (stdinPipe[0] >= 0) { close(stdinPipe[0]); close(stdinPipe[1]); }
		if (stdoutPipe[0] >= 0) { close(stdoutPipe[0]); close(stdoutPipe[1]); }
		if (stderrPipe[0] >= 0) { close(stderrPipe[0]); close(stderrPipe[1]); }
		close(errPipe[0]); close(errPipe[1]);
		free(argv);
		return -1;
	}

	if (pid == 0) {
		close(errPipe[0]);

		if (detached) {
			setsid();
		}

		/* Setup stdin */
		if (stdinMode == 0) {
			dup2(stdinPipe[0], STDIN_FILENO);
		} else if (stdinMode == 2) {
			int nullFd = open("/dev/null", O_RDONLY);
			if (nullFd >= 0) { dup2(nullFd, STDIN_FILENO); close(nullFd); }
		} else if (stdinMode == 3 && stdinFd >= 0) {
			if ((int)stdinFd != STDIN_FILENO) dup2((int)stdinFd, STDIN_FILENO);
		}

		/* Setup stdout */
		if (stdoutMode == 0) {
			dup2(stdoutPipe[1], STDOUT_FILENO);
		} else if (stdoutMode == 2) {
			int nullFd = open("/dev/null", O_WRONLY);
			if (nullFd >= 0) { dup2(nullFd, STDOUT_FILENO); close(nullFd); }
		} else if (stdoutMode == 3 && stdoutFd >= 0) {
			if ((int)stdoutFd != STDOUT_FILENO) dup2((int)stdoutFd, STDOUT_FILENO);
		}

		/* Setup stderr */
		if (stderrMode == 0) {
			dup2(stderrPipe[1], STDERR_FILENO);
		} else if (stderrMode == 2) {
			int nullFd = open("/dev/null", O_WRONLY);
			if (nullFd >= 0) { dup2(nullFd, STDERR_FILENO); close(nullFd); }
		} else if (stderrMode == 3 && stderrFd >= 0) {
			if ((int)stderrFd != STDERR_FILENO) dup2((int)stderrFd, STDERR_FILENO);
		}

		if (stdinPipe[0] >= 0) { close(stdinPipe[0]); close(stdinPipe[1]); }
		if (stdoutPipe[0] >= 0) { close(stdoutPipe[0]); close(stdoutPipe[1]); }
		if (stderrPipe[0] >= 0) { close(stderrPipe[0]); close(stderrPipe[1]); }

		/* Reset SIGPIPE to default for child */
		signal(SIGPIPE, SIG_DFL);

		if (cwd && cwd[0]) {
			if (chdir((const char*)cwd) != 0) {
				int err = errno;
				ssize_t ign = write(errPipe[1], &err, sizeof(err));
				(void)ign;
				_exit(127);
			}
		}

		if (clearEnv) {
			static char* emptyEnv[1] = { NULL };
			environ = emptyEnv;
		}
		if (packedEnv && envCount > 0 && envLen > 0) {
			int64_t pos = 0;
			int32_t idx = 0;
			while (idx < envCount && pos < envLen) {
				const char* kv = (const char*)(packedEnv + pos);
				const char* eq = strchr(kv, '=');
				if (eq && eq > kv) {
					size_t klen = (size_t)(eq - kv);
					char* kbuf = (char*)malloc(klen + 1);
					if (kbuf) {
						memcpy(kbuf, kv, klen);
						kbuf[klen] = '\0';
						setenv(kbuf, eq + 1, 1);
						free(kbuf);
					}
				}
				while (pos < envLen && packedEnv[pos] != '\0') pos++;
				if (pos < envLen) pos++;
				idx++;
			}
		}

		execvp(argv[0], argv);
		int err = errno;
		ssize_t ign = write(errPipe[1], &err, sizeof(err));
		(void)ign;
		_exit(127);
	}

	free(argv);
	close(errPipe[1]);
	if (stdinPipe[0] >= 0) close(stdinPipe[0]);
	if (stdoutPipe[1] >= 0) close(stdoutPipe[1]);
	if (stderrPipe[1] >= 0) close(stderrPipe[1]);

	int childErr = 0;
	ssize_t er = 0;
	while ((er = read(errPipe[0], &childErr, sizeof(childErr))) < 0 && errno == EINTR) {}
	close(errPipe[0]);

	if (er > 0 && childErr != 0) {
		if (stdinPipe[1] >= 0) close(stdinPipe[1]);
		if (stdoutPipe[0] >= 0) close(stdoutPipe[0]);
		if (stderrPipe[0] >= 0) close(stderrPipe[0]);
		int st = 0;
		while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
		if (outErrno) *outErrno = childErr;
		return -1;
	}

	if (stdinPipe[1] >= 0) {
		if (outStdinHandle) *outStdinHandle = (int64_t)stdinPipe[1];
		else close(stdinPipe[1]);
	}
	if (stdoutPipe[0] >= 0) {
		if (outStdoutHandle) *outStdoutHandle = (int64_t)stdoutPipe[0];
		else close(stdoutPipe[0]);
	}
	if (stderrPipe[0] >= 0) {
		if (outStderrHandle) *outStderrHandle = (int64_t)stderrPipe[0];
		else close(stderrPipe[0]);
	}
	if (outPid) *outPid = (int32_t)pid;
	return (int64_t)pid;
}

int32_t nira_process_wait_ex(int64_t procHandle, int32_t noHang, int32_t* outExitCode, int32_t* outTermSignal) {
	if (procHandle <= 0) return -EINVAL;
	int status = 0;
	int flags = noHang ? WNOHANG : 0;
	pid_t r;
	while (1) {
		r = waitpid((pid_t)procHandle, &status, flags);
		if (r < 0 && errno == EINTR) continue;
		break;
	}
	if (r < 0) return -(int32_t)errno;
	if (r == 0) return 0;
	if (WIFEXITED(status)) {
		if (outExitCode) *outExitCode = (int32_t)WEXITSTATUS(status);
		if (outTermSignal) *outTermSignal = 0;
	} else if (WIFSIGNALED(status)) {
		int sig = WTERMSIG(status);
		if (outExitCode) *outExitCode = (int32_t)(128 + sig);
		if (outTermSignal) *outTermSignal = (int32_t)sig;
	} else {
		if (outExitCode) *outExitCode = -1;
		if (outTermSignal) *outTermSignal = 0;
	}
	return 1;
}

int32_t nira_process_kill_ex(int64_t procHandle, int32_t sig) {
	if (procHandle <= 0) return -EINVAL;
	return kill((pid_t)procHandle, (int)sig) == 0 ? 0 : -(int32_t)errno;
}

void nira_process_release(int64_t procHandle) {
	if (procHandle <= 0) return;
	int status = 0;
	waitpid((pid_t)procHandle, &status, WNOHANG);
}

/* ---- Signal (uv_signal_t — multi-watcher, errno-safe) ---- */

#define NIRA_MAX_SIGNALS 64
#define NIRA_MAX_SIGNAL_WATCHERS 128

typedef struct NiraSignalWatcher {
	_Atomic int active;
	_Atomic int sig;
	_Atomic int wfd;
	int rfd;
} NiraSignalWatcher;

static pthread_mutex_t g_signal_mutex = PTHREAD_MUTEX_INITIALIZER;
static NiraSignalWatcher g_signal_watchers[NIRA_MAX_SIGNAL_WATCHERS];
static int g_signal_refcounts[NIRA_MAX_SIGNALS];
static int g_signal_inited = 0;

static void nira_signal_init_locked(void) {
	if (g_signal_inited) return;
	for (int i = 0; i < NIRA_MAX_SIGNAL_WATCHERS; i++) {
		atomic_store(&g_signal_watchers[i].active, 0);
		atomic_store(&g_signal_watchers[i].sig, 0);
		atomic_store(&g_signal_watchers[i].wfd, -1);
		g_signal_watchers[i].rfd = -1;
	}
	for (int s = 0; s < NIRA_MAX_SIGNALS; s++) {
		g_signal_refcounts[s] = 0;
	}
	g_signal_inited = 1;
}

static void nira_signal_handler(int sig) {
	int savedErrno = errno;
	if (sig > 0 && sig < NIRA_MAX_SIGNALS) {
		uint8_t b = (uint8_t)sig;
		for (int i = 0; i < NIRA_MAX_SIGNAL_WATCHERS; i++) {
			if (atomic_load_explicit(&g_signal_watchers[i].active, memory_order_acquire) &&
				atomic_load_explicit(&g_signal_watchers[i].sig, memory_order_relaxed) == sig) {
				int wfd = atomic_load_explicit(&g_signal_watchers[i].wfd, memory_order_relaxed);
				if (wfd >= 0) {
					ssize_t ign = write(wfd, &b, 1);
					(void)ign;
				}
			}
		}
	}
	errno = savedErrno;
}

int32_t nira_signal_number(int32_t kind) {
	switch (kind) {
		case 0: return SIGINT;
		case 1: return SIGTERM;
		case 2: return SIGHUP;
		case 3: return SIGQUIT;
		case 4: return SIGKILL;
		case 5: return SIGABRT;
		case 6: return SIGSTOP;
		case 7: return SIGCONT;
		case 8: return SIGUSR1;
		case 9: return SIGUSR2;
		case 10: return SIGCHLD;
		case 11: return SIGPIPE;
		case 12: return SIGALRM;
		case 13: return SIGWINCH;
		case 14: return -1; /* breakSignal is Windows-only */
		default: return -1;
	}
}

int64_t nira_signal_watch(int32_t sig, int32_t* outWatcherId) {
	if (outWatcherId) *outWatcherId = -1;
	if (sig <= 0 || sig >= NIRA_MAX_SIGNALS) return -EINVAL;

	pthread_mutex_lock(&g_signal_mutex);
	nira_signal_init_locked();

	int slot = -1;
	for (int i = 0; i < NIRA_MAX_SIGNAL_WATCHERS; i++) {
		if (!atomic_load(&g_signal_watchers[i].active)) {
			slot = i;
			break;
		}
	}
	if (slot < 0) {
		pthread_mutex_unlock(&g_signal_mutex);
		return -ENOMEM;
	}

	int fds[2] = { -1, -1 };
	if (nira_io_make_pipe_cloexec(fds) != 0) {
		int err = errno;
		pthread_mutex_unlock(&g_signal_mutex);
		return -(int64_t)err;
	}
	int wflags = fcntl(fds[1], F_GETFL, 0);
	if (wflags >= 0) fcntl(fds[1], F_SETFL, wflags | O_NONBLOCK);

	atomic_store_explicit(&g_signal_watchers[slot].sig, (int)sig, memory_order_relaxed);
	atomic_store_explicit(&g_signal_watchers[slot].wfd, fds[1], memory_order_relaxed);
	g_signal_watchers[slot].rfd = fds[0];
	atomic_store_explicit(&g_signal_watchers[slot].active, 1, memory_order_release);

	if (g_signal_refcounts[sig] == 0) {
		struct sigaction sa;
		memset(&sa, 0, sizeof(sa));
		sa.sa_handler = nira_signal_handler;
		sigemptyset(&sa.sa_mask);
		sa.sa_flags = SA_RESTART;
		if (sigaction((int)sig, &sa, NULL) != 0) {
			int err = errno;
			atomic_store(&g_signal_watchers[slot].active, 0);
			atomic_store(&g_signal_watchers[slot].wfd, -1);
			g_signal_watchers[slot].rfd = -1;
			close(fds[0]);
			close(fds[1]);
			pthread_mutex_unlock(&g_signal_mutex);
			return -(int64_t)err;
		}
	}
	g_signal_refcounts[sig]++;
	pthread_mutex_unlock(&g_signal_mutex);

	if (outWatcherId) *outWatcherId = (int32_t)slot;
	return (int64_t)fds[0];
}

void nira_signal_unwatch(int32_t watcherId) {
	if (watcherId < 0 || watcherId >= NIRA_MAX_SIGNAL_WATCHERS) return;
	pthread_mutex_lock(&g_signal_mutex);
	nira_signal_init_locked();
	if (!atomic_load(&g_signal_watchers[watcherId].active)) {
		pthread_mutex_unlock(&g_signal_mutex);
		return;
	}
	int sig = atomic_load(&g_signal_watchers[watcherId].sig);
	atomic_store_explicit(&g_signal_watchers[watcherId].active, 0, memory_order_release);
	int wfd = atomic_exchange(&g_signal_watchers[watcherId].wfd, -1);
	int rfd = g_signal_watchers[watcherId].rfd;
	g_signal_watchers[watcherId].rfd = -1;

	if (sig > 0 && sig < NIRA_MAX_SIGNALS && g_signal_refcounts[sig] > 0) {
		g_signal_refcounts[sig]--;
		if (g_signal_refcounts[sig] == 0) {
			struct sigaction sa;
			memset(&sa, 0, sizeof(sa));
			sa.sa_handler = SIG_DFL;
			sigemptyset(&sa.sa_mask);
			sigaction(sig, &sa, NULL);
		}
	}
	pthread_mutex_unlock(&g_signal_mutex);

	if (wfd >= 0) close(wfd);
	if (rfd >= 0) close(rfd);
}

int32_t nira_signal_ignore(int32_t sig) {
	if (sig <= 0 || sig >= NIRA_MAX_SIGNALS) return -EINVAL;
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = SIG_IGN;
	sigemptyset(&sa.sa_mask);
	return sigaction((int)sig, &sa, NULL) == 0 ? 0 : -(int32_t)errno;
}

int32_t nira_signal_reset(int32_t sig) {
	if (sig <= 0 || sig >= NIRA_MAX_SIGNALS) return -EINVAL;
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = SIG_DFL;
	sigemptyset(&sa.sa_mask);
	return sigaction((int)sig, &sa, NULL) == 0 ? 0 : -(int32_t)errno;
}

int32_t nira_signal_raise(int32_t sig) {
	return raise((int)sig) == 0 ? 0 : -1;
}

int32_t nira_signal_send(int32_t pid, int32_t sig) {
	if (pid <= 0) return -EINVAL;
	return kill((pid_t)pid, (int)sig) == 0 ? 0 : -(int32_t)errno;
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
	long n = sysconf(_SC_NPROCESSORS_ONLN);
	return n > 0 ? (int32_t)n : 1;
}
