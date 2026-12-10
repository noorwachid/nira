#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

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