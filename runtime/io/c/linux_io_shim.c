#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

typedef struct {
	const void* tag;
	uint64_t payload;
} nira_any_t;

extern uint8_t* NrxByteArrayData(void* ba);
extern int64_t NrxByteArrayCount(void* ba);
extern void NrxAsyncEnqueueDescriptor(int64_t fd, int32_t isWrite, void* sm);
extern void NrxAsyncDequeueDescriptor(int64_t fd);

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

uint8_t nira_io_byte_at(const uint8_t* ptr, int64_t idx) {
	if (!ptr || idx < 0) return 0;
	return ptr[idx];
}

void nira_io_free(void* ptr) {
	if (ptr) free(ptr);
}

int64_t nira_io_open(const char* path, int32_t mode) {
	if (!path || !path[0]) return -1;
	int flags = O_NONBLOCK;
	if (mode == 0) flags |= O_RDONLY;
	else if (mode == 1) flags |= (O_WRONLY | O_CREAT | O_TRUNC);
	else if (mode == 2) flags |= (O_RDWR | O_CREAT);
	else if (mode == 3) flags |= (O_WRONLY | O_CREAT | O_APPEND);
	else flags |= O_RDONLY;
	return (int64_t)open(path, flags, 0644);
}

void nira_io_close(int64_t fd) {
	if (fd >= 0) close((int)fd);
}

int64_t nira_io_read(int64_t fd, void* byteArray) {
	if (fd < 0 || !byteArray) return -1;
	uint8_t* items = NrxByteArrayData(byteArray);
	int64_t cap = NrxByteArrayCount(byteArray);
	if (!items || cap <= 0) return -1;
	ssize_t r = read((int)fd, items, (size_t)cap);
	if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return -2;
	return (int64_t)r;
}

int64_t nira_io_write(int64_t fd, void* byteArray, int64_t count) {
	if (fd < 0 || !byteArray || count < 0) return -1;
	uint8_t* items = NrxByteArrayData(byteArray);
	int64_t cap = NrxByteArrayCount(byteArray);
	if (!items) return -1;
	if (count > cap) count = cap;
	ssize_t w = write((int)fd, items, (size_t)count);
	if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return -2;
	return (int64_t)w;
}

int64_t nira_io_write_raw(int64_t fd, const uint8_t* data, int64_t len) {
	if (fd < 0) return -1;
	if (len <= 0 || !data) return 0;
	ssize_t w = write((int)fd, data, (size_t)len);
	if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return -2;
	return (int64_t)w;
}

void nira_io_enqueue_descriptor(int64_t fd, int32_t isWrite, nira_any_t sm) {
	if (!sm.tag) return;
	NrxAsyncEnqueueDescriptor(fd, isWrite, (void*)(uintptr_t)sm.payload);
}

void nira_io_dequeue_descriptor(int64_t fd) {
	NrxAsyncDequeueDescriptor(fd);
}