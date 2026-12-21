#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <time.h>

static pthread_mutex_t nira_time_mono_mutex = PTHREAD_MUTEX_INITIALIZER;
static int64_t nira_time_last_monotonic_ns = 0;

int64_t nira_time_now_realtime_ns(void) {
	struct timespec ts;
	if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
		return 0;
	}
	return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

int64_t nira_time_now_monotonic_ns(void) {
	struct timespec ts;
	int ok = (clock_gettime(CLOCK_MONOTONIC, &ts) == 0);
	int64_t now = ok ? ((int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec) : 0;

	pthread_mutex_lock(&nira_time_mono_mutex);
	if (ok && now > nira_time_last_monotonic_ns) {
		nira_time_last_monotonic_ns = now;
	}
	int64_t result = nira_time_last_monotonic_ns;
	pthread_mutex_unlock(&nira_time_mono_mutex);
	return result;
}

void nira_time_sleep_ns(int64_t ns) {
	if (ns <= 0) return;
	struct timespec req;
	struct timespec rem;
	req.tv_sec = (time_t)(ns / 1000000000LL);
	req.tv_nsec = (long)(ns % 1000000000LL);
	while (nanosleep(&req, &rem) == -1 && errno == EINTR) {
		req = rem;
	}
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
	if (localtime_r(&t, &lt) == NULL || gmtime_r(&t, &gt) == NULL) {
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
