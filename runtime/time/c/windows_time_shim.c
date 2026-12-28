#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdint.h>
#include <time.h>

static SRWLOCK nira_time_mono_mutex = SRWLOCK_INIT;
static int64_t nira_time_last_monotonic_ns = 0;
static LARGE_INTEGER nira_time_qpc_freq = { 0 };

int64_t nira_time_now_realtime_ns(void) {
	FILETIME ft;
	GetSystemTimeAsFileTime(&ft);
	ULARGE_INTEGER uli;
	uli.LowPart = ft.dwLowDateTime;
	uli.HighPart = ft.dwHighDateTime;
	/* Windows FILETIME epoch is 1601-01-01, Unix epoch is 1970-01-01 (11644473600 seconds) */
	uint64_t ticks100ns = uli.QuadPart - 116444736000000000ULL;
	return (int64_t)(ticks100ns * 100ULL);
}

int64_t nira_time_now_monotonic_ns(void) {
	if (nira_time_qpc_freq.QuadPart == 0) {
		QueryPerformanceFrequency(&nira_time_qpc_freq);
	}
	LARGE_INTEGER counter;
	QueryPerformanceCounter(&counter);
	int64_t freq = (int64_t)nira_time_qpc_freq.QuadPart;
	int64_t now = 0;
	if (freq > 0) {
		int64_t sec = (int64_t)counter.QuadPart / freq;
		int64_t rem = (int64_t)counter.QuadPart % freq;
		now = sec * 1000000000LL + (rem * 1000000000LL) / freq;
	}

	AcquireSRWLockExclusive(&nira_time_mono_mutex);
	if (now > nira_time_last_monotonic_ns) {
		nira_time_last_monotonic_ns = now;
	}
	int64_t result = nira_time_last_monotonic_ns;
	ReleaseSRWLockExclusive(&nira_time_mono_mutex);
	return result;
}

void nira_time_sleep_ns(int64_t ns) {
	if (ns <= 0) return;
	DWORD ms = (DWORD)(ns / 1000000LL);
	if (ms == 0 && ns > 0) ms = 1;
	Sleep(ms);
}

static int64_t nira_time_days_from_civil(int64_t y, int64_t m, int64_t d) {
	y -= (m <= 2) ? 1 : 0;
	int64_t era = (y >= 0 ? y : y - 399) / 400;
	int64_t yoe = y - era * 400;
	int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + doe - 719468;
}

int32_t nira_time_local_offset_seconds(int64_t unix_sec) {
	time_t t = (time_t)unix_sec;
	struct tm lt;
	struct tm gt;
	if (localtime_s(&lt, &t) != 0 || gmtime_s(&gt, &t) != 0) {
		return 0;
	}
	int64_t l_days = nira_time_days_from_civil(
		(int64_t)lt.tm_year + 1900,
		(int64_t)lt.tm_mon + 1,
		(int64_t)lt.tm_mday
	);
	int64_t g_days = nira_time_days_from_civil(
		(int64_t)gt.tm_year + 1900,
		(int64_t)gt.tm_mon + 1,
		(int64_t)gt.tm_mday
	);
	int64_t l_sec = l_days * 86400LL + (int64_t)lt.tm_hour * 3600LL + (int64_t)lt.tm_min * 60LL + (int64_t)lt.tm_sec;
	int64_t g_sec = g_days * 86400LL + (int64_t)gt.tm_hour * 3600LL + (int64_t)gt.tm_min * 60LL + (int64_t)gt.tm_sec;
	return (int32_t)(l_sec - g_sec);
}
