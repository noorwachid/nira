#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include <stdint.h>

static SRWLOCK nira_uuid_v7_mutex = SRWLOCK_INIT;
static int64_t nira_uuid_v7_last_ms = -1;
static uint16_t nira_uuid_v7_last_seq = 0;

int32_t nira_uuid_random_bytes(uint8_t *buf, int64_t len) {
	if (buf == NULL || len < 0) {
		return -1;
	}
	if (len == 0) {
		return 0;
	}
	NTSTATUS st = BCryptGenRandom(NULL, buf, (ULONG)len, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
	return st == 0 ? 0 : -1;
}

int64_t nira_uuid_now_ms(void) {
	FILETIME ft;
	GetSystemTimeAsFileTime(&ft);
	ULARGE_INTEGER uli;
	uli.LowPart = ft.dwLowDateTime;
	uli.HighPart = ft.dwHighDateTime;
	uint64_t ticks100ns = uli.QuadPart - 116444736000000000ULL;
	return (int64_t)(ticks100ns / 10000ULL);
}

int32_t nira_uuid_generate_v7(uint8_t *out16) {
	if (out16 == NULL) {
		return -1;
	}
	if (nira_uuid_random_bytes(out16, 16) != 0) {
		return -1;
	}

	int64_t now_ms = nira_uuid_now_ms();
	if (now_ms < 0) {
		now_ms = 0;
	}

	AcquireSRWLockExclusive(&nira_uuid_v7_mutex);
	if (now_ms > nira_uuid_v7_last_ms) {
		nira_uuid_v7_last_ms = now_ms;
		nira_uuid_v7_last_seq = (uint16_t)(((out16[6] & 0x0F) << 8) | out16[7]);
	} else {
		nira_uuid_v7_last_seq = (uint16_t)((nira_uuid_v7_last_seq + 1) & 0x0FFF);
		if (nira_uuid_v7_last_seq == 0) {
			nira_uuid_v7_last_ms += 1;
		}
	}
	uint64_t ts = (uint64_t)nira_uuid_v7_last_ms;
	uint16_t seq = nira_uuid_v7_last_seq;
	ReleaseSRWLockExclusive(&nira_uuid_v7_mutex);

	out16[0] = (uint8_t)((ts >> 40) & 0xFF);
	out16[1] = (uint8_t)((ts >> 32) & 0xFF);
	out16[2] = (uint8_t)((ts >> 24) & 0xFF);
	out16[3] = (uint8_t)((ts >> 16) & 0xFF);
	out16[4] = (uint8_t)((ts >> 8) & 0xFF);
	out16[5] = (uint8_t)(ts & 0xFF);

	out16[6] = (uint8_t)(0x70 | ((seq >> 8) & 0x0F));
	out16[7] = (uint8_t)(seq & 0xFF);

	out16[8] = (uint8_t)((out16[8] & 0x3F) | 0x80);

	return 0;
}
