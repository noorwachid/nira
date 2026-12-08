#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

void nira_io_write_stdout(const uint8_t* data, int64_t len) {
	if (!data || len <= 0) return;
	fwrite(data, 1, (size_t)len, stdout);
	fflush(stdout);
}

void nira_io_write_stderr(const uint8_t* data, int64_t len) {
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