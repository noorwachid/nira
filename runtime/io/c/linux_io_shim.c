#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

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

void nira_io_close_handle(int64_t handle) {
	if (handle >= 0) {
		close((int)handle);
	}
}

int64_t nira_io_stdin_handle(void) {
	return (int64_t)STDIN_FILENO;
}

int64_t nira_io_stdout_handle(void) {
	return (int64_t)STDOUT_FILENO;
}

int64_t nira_io_stderr_handle(void) {
	return (int64_t)STDERR_FILENO;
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
	if (waitpid(pid, &status, 0) < 0) return -1;
	if (WIFEXITED(status)) return (int32_t)WEXITSTATUS(status);
	return -1;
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
	char** argv = nira_build_argv((const char*)prog, (const char*)packedArgs, packedLen, argCount);
	if (!argv) return -1;
	int pipefd[2];
	if (pipe(pipefd) != 0) {
		free(argv);
		return -1;
	}
	pid_t pid = fork();
	if (pid < 0) {
		close(pipefd[0]);
		close(pipefd[1]);
		free(argv);
		return -1;
	}
	if (pid == 0) {
		close(pipefd[1]);
		dup2(pipefd[0], STDIN_FILENO);
		close(pipefd[0]);
		execvp((const char*)prog, argv);
		_exit(127);
	}
	free(argv);
	close(pipefd[0]);
	int64_t off = 0;
	while (off < stdinLen) {
		ssize_t w = write(pipefd[1], stdinData + off, (size_t)(stdinLen - off));
		if (w <= 0) break;
		off += (int64_t)w;
	}
	close(pipefd[1]);
	int status = 0;
	if (waitpid(pid, &status, 0) < 0) return -1;
	if (WIFEXITED(status)) return (int32_t)WEXITSTATUS(status);
	return -1;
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

	char** argv = nira_build_argv_only((const char*)packedArgv, packedLen, argCount);
	if (!argv) return -1;

	int stdinPipe[2] = { -1, -1 };
	int stdoutPipe[2] = { -1, -1 };
	int stderrPipe[2] = { -1, -1 };

	if (pipe(stdinPipe) != 0) {
		free(argv);
		return -1;
	}
	if (pipe(stdoutPipe) != 0) {
		close(stdinPipe[0]);
		close(stdinPipe[1]);
		free(argv);
		return -1;
	}
	if (pipe(stderrPipe) != 0) {
		close(stdinPipe[0]);
		close(stdinPipe[1]);
		close(stdoutPipe[0]);
		close(stdoutPipe[1]);
		free(argv);
		return -1;
	}

	pid_t pid = fork();
	if (pid < 0) {
		close(stdinPipe[0]);
		close(stdinPipe[1]);
		close(stdoutPipe[0]);
		close(stdoutPipe[1]);
		close(stderrPipe[0]);
		close(stderrPipe[1]);
		free(argv);
		return -1;
	}

	if (pid == 0) {
		dup2(stdinPipe[0], STDIN_FILENO);
		dup2(stdoutPipe[1], STDOUT_FILENO);
		dup2(stderrPipe[1], STDERR_FILENO);

		close(stdinPipe[0]);
		close(stdinPipe[1]);
		close(stdoutPipe[0]);
		close(stdoutPipe[1]);
		close(stderrPipe[0]);
		close(stderrPipe[1]);

		execvp(argv[0], argv);
		_exit(127);
	}

	free(argv);
	close(stdinPipe[0]);
	close(stdoutPipe[1]);
	close(stderrPipe[1]);

	if (outStdinHandle) *outStdinHandle = (int64_t)stdinPipe[1];
	else close(stdinPipe[1]);

	if (outStdoutHandle) *outStdoutHandle = (int64_t)stdoutPipe[0];
	else close(stdoutPipe[0]);

	if (outStderrHandle) *outStderrHandle = (int64_t)stderrPipe[0];
	else close(stderrPipe[0]);

	return (int64_t)pid;
}

int32_t nira_process_wait(int32_t pid, int32_t noHang, int32_t* outExitCode) {
	if (pid <= 0) return -1;
	int status = 0;
	int flags = noHang ? WNOHANG : 0;
	pid_t r;
	while (1) {
		r = waitpid((pid_t)pid, &status, flags);
		if (r < 0 && errno == EINTR) continue;
		break;
	}
	if (r < 0) return -1;
	if (r == 0) return 0;
	if (outExitCode) {
		if (WIFEXITED(status)) *outExitCode = (int32_t)WEXITSTATUS(status);
		else if (WIFSIGNALED(status)) *outExitCode = (int32_t)(128 + WTERMSIG(status));
		else *outExitCode = -1;
	}
	return 1;
}

int32_t nira_process_kill(int32_t pid, int32_t sig) {
	if (pid <= 0) return -1;
	return kill((pid_t)pid, (int)sig) == 0 ? 0 : -1;
}

static _Atomic int32_t g_stdin_reading = 0;

int32_t nira_io_stdin_reading(void) {
	return atomic_load(&g_stdin_reading);
}

void nira_io_set_stdin_reading(int32_t reading) {
	atomic_store(&g_stdin_reading, reading ? 1 : 0);
}

#define NIRA_MAX_SIGNALS 64
static _Atomic int g_signal_write_fds[NIRA_MAX_SIGNALS];
static int g_signal_read_fds[NIRA_MAX_SIGNALS];
static int g_signal_inited = 0;

static void nira_signal_init_tables(void) {
	if (g_signal_inited) return;
	for (int i = 0; i < NIRA_MAX_SIGNALS; i++) {
		atomic_store(&g_signal_write_fds[i], -1);
		g_signal_read_fds[i] = -1;
	}
	g_signal_inited = 1;
}

static void nira_signal_handler(int sig) {
	if (sig <= 0 || sig >= NIRA_MAX_SIGNALS) return;
	int wfd = atomic_load(&g_signal_write_fds[sig]);
	if (wfd >= 0) {
		uint8_t b = (uint8_t)sig;
		ssize_t ignored = write(wfd, &b, 1);
		(void)ignored;
	}
}

int32_t nira_signal_number(int32_t kind) {
	switch (kind) {
		case 0: return SIGINT;
		case 1: return SIGTERM;
		case 2: return SIGHUP;
		case 3: return SIGQUIT;
		case 4: return SIGUSR1;
		case 5: return SIGUSR2;
		case 6: return SIGCHLD;
		case 7: return SIGPIPE;
		case 8: return SIGALRM;
		default: return -1;
	}
}

int64_t nira_signal_watch(int32_t sig) {
	nira_signal_init_tables();
	if (sig <= 0 || sig >= NIRA_MAX_SIGNALS) return -EINVAL;
	if (g_signal_read_fds[sig] >= 0) {
		return (int64_t)g_signal_read_fds[sig];
	}
	int fds[2] = { -1, -1 };
	if (pipe(fds) != 0) {
		return -(int64_t)errno;
	}
	fcntl(fds[0], F_SETFD, FD_CLOEXEC);
	fcntl(fds[1], F_SETFD, FD_CLOEXEC);
	int wflags = fcntl(fds[1], F_GETFL, 0);
	if (wflags >= 0) fcntl(fds[1], F_SETFL, wflags | O_NONBLOCK);

	atomic_store(&g_signal_write_fds[sig], fds[1]);
	g_signal_read_fds[sig] = fds[0];

	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = nira_signal_handler;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = SA_RESTART;
	if (sigaction((int)sig, &sa, NULL) != 0) {
		int err = errno;
		atomic_store(&g_signal_write_fds[sig], -1);
		g_signal_read_fds[sig] = -1;
		close(fds[0]);
		close(fds[1]);
		return -(int64_t)err;
	}
	return (int64_t)fds[0];
}

void nira_signal_unwatch(int32_t sig) {
	nira_signal_init_tables();
	if (sig <= 0 || sig >= NIRA_MAX_SIGNALS) return;
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = SIG_DFL;
	sigemptyset(&sa.sa_mask);
	sigaction((int)sig, &sa, NULL);

	int wfd = atomic_exchange(&g_signal_write_fds[sig], -1);
	int rfd = g_signal_read_fds[sig];
	g_signal_read_fds[sig] = -1;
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
