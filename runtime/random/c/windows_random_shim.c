#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include <stddef.h>
#include <stdint.h>

static SRWLOCK nira_global_rng_mutex = SRWLOCK_INIT;

int nira_random_platform_entropy(uint8_t *buf, size_t len) {
	if (!buf && len > 0) return -1;
	if (len == 0) return 0;
	NTSTATUS st = BCryptGenRandom(NULL, buf, (ULONG)len, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
	return st == 0 ? 0 : -1;
}

uint64_t nira_random_platform_fallback_seed(const void *ptr) {
	FILETIME ft;
	GetSystemTimeAsFileTime(&ft);
	ULARGE_INTEGER uli;
	uli.LowPart = ft.dwLowDateTime;
	uli.HighPart = ft.dwHighDateTime;
	return (uint64_t)(uintptr_t)ptr ^ ((uint64_t)GetCurrentProcessId() << 32) ^ uli.QuadPart;
}

void nira_random_platform_lock(void) {
	AcquireSRWLockExclusive(&nira_global_rng_mutex);
}

void nira_random_platform_unlock(void) {
	ReleaseSRWLockExclusive(&nira_global_rng_mutex);
}
