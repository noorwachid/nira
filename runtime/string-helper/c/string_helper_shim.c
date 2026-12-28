#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define NIRA_SH_STACK_LPS_CAP 256

static inline uint8_t nira_sh_ascii_upper_byte(uint8_t c) {
	return (c >= (uint8_t)'a' && c <= (uint8_t)'z')
		? (uint8_t)(c & (uint8_t)~0x20u)
		: c;
}

static inline uint8_t nira_sh_ascii_lower_byte(uint8_t c) {
	return (c >= (uint8_t)'A' && c <= (uint8_t)'Z')
		? (uint8_t)(c | (uint8_t)0x20u)
		: c;
}

static void nira_sh_kmp_build_lps_ci(const uint8_t *pat, int64_t pat_len, int64_t *lps) {
	if (pat_len <= 0) {
		return;
	}
	lps[0] = 0;
	int64_t len = 0;
	int64_t i = 1;
	while (i < pat_len) {
		uint8_t pi = nira_sh_ascii_upper_byte(pat[i]);
		uint8_t pl = nira_sh_ascii_upper_byte(pat[len]);
		if (pi == pl) {
			len += 1;
			lps[i] = len;
			i += 1;
		} else if (len != 0) {
			len = lps[len - 1];
		} else {
			lps[i] = 0;
			i += 1;
		}
	}
}

int64_t nira_sh_kmp_find_ci_with_lps(
	const uint8_t *hay,
	int64_t hay_len,
	const uint8_t *pat,
	int64_t pat_len,
	const int64_t *lps,
	int64_t start_pos
) {
	if (start_pos < 0) {
		start_pos = 0;
	}
	if (pat_len <= 0) {
		return (start_pos <= hay_len) ? start_pos : -1;
	}
	if (hay == NULL || pat == NULL || lps == NULL || pat_len > hay_len - start_pos) {
		return -1;
	}

	int64_t i = start_pos;
	int64_t j = 0;
	while (i < hay_len) {
		if (nira_sh_ascii_upper_byte(hay[i]) == nira_sh_ascii_upper_byte(pat[j])) {
			i += 1;
			j += 1;
			if (j == pat_len) {
				return i - pat_len;
			}
		} else if (j != 0) {
			j = lps[j - 1];
		} else {
			i += 1;
		}
	}
	return -1;
}

int64_t nira_sh_kmp_find_ci(
	const uint8_t *hay,
	int64_t hay_len,
	const uint8_t *pat,
	int64_t pat_len,
	int64_t start_pos
) {
	if (start_pos < 0) {
		start_pos = 0;
	}
	if (pat_len <= 0) {
		return (start_pos <= hay_len) ? start_pos : -1;
	}
	if (hay == NULL || pat == NULL || pat_len > hay_len - start_pos) {
		return -1;
	}

	int64_t stack_lps[NIRA_SH_STACK_LPS_CAP];
	int64_t *lps = stack_lps;
	if (pat_len > NIRA_SH_STACK_LPS_CAP) {
		lps = (int64_t *)malloc((size_t)pat_len * sizeof(int64_t));
		if (lps == NULL) {
			return -1;
		}
	}

	nira_sh_kmp_build_lps_ci(pat, pat_len, lps);
	int64_t idx = nira_sh_kmp_find_ci_with_lps(hay, hay_len, pat, pat_len, lps, start_pos);

	if (lps != stack_lps) {
		free(lps);
	}
	return idx;
}

void *nira_sh_kmp_lps_new_ci(const uint8_t *pat, int64_t pat_len) {
	if (pat == NULL || pat_len <= 0) {
		return NULL;
	}
	int64_t *lps = (int64_t *)malloc((size_t)pat_len * sizeof(int64_t));
	if (lps == NULL) {
		return NULL;
	}
	nira_sh_kmp_build_lps_ci(pat, pat_len, lps);
	return (void *)lps;
}

void nira_sh_kmp_lps_free(void *lps) {
	free(lps);
}

int32_t nira_sh_starts_with_ci(
	const uint8_t *a,
	int64_t a_len,
	const uint8_t *b,
	int64_t b_len
) {
	if (b_len <= 0) {
		return 1;
	}
	if (a == NULL || b == NULL || b_len > a_len) {
		return 0;
	}
	for (int64_t i = 0; i < b_len; i++) {
		if (nira_sh_ascii_upper_byte(a[i]) != nira_sh_ascii_upper_byte(b[i])) {
			return 0;
		}
	}
	return 1;
}

int32_t nira_sh_ends_with_ci(
	const uint8_t *a,
	int64_t a_len,
	const uint8_t *b,
	int64_t b_len
) {
	if (b_len <= 0) {
		return 1;
	}
	if (a == NULL || b == NULL || b_len > a_len) {
		return 0;
	}
	int64_t offset = a_len - b_len;
	for (int64_t i = 0; i < b_len; i++) {
		if (nira_sh_ascii_upper_byte(a[offset + i]) != nira_sh_ascii_upper_byte(b[i])) {
			return 0;
		}
	}
	return 1;
}

int64_t nira_sh_compare_ci(
	const uint8_t *a,
	int64_t a_len,
	const uint8_t *b,
	int64_t b_len
) {
	int64_t min_len = (a_len < b_len) ? a_len : b_len;
	for (int64_t i = 0; i < min_len; i++) {
		uint8_t ua = nira_sh_ascii_upper_byte(a[i]);
		uint8_t ub = nira_sh_ascii_upper_byte(b[i]);
		if (ua < ub) {
			return -1;
		}
		if (ua > ub) {
			return 1;
		}
	}
	if (a_len < b_len) {
		return -1;
	}
	if (a_len > b_len) {
		return 1;
	}
	return 0;
}

uint8_t *nira_sh_replace_ci(
	const uint8_t *hay,
	int64_t hay_len,
	const uint8_t *pat,
	int64_t pat_len,
	const uint8_t *rep,
	int64_t rep_len,
	int64_t *out_len
) {
	if (out_len == NULL) {
		return NULL;
	}
	if (pat_len <= 0 || hay_len < pat_len) {
		*out_len = hay_len;
		if (hay_len <= 0) {
			return NULL;
		}
		uint8_t *copy = (uint8_t *)malloc((size_t)hay_len);
		if (copy != NULL && hay != NULL) {
			memcpy(copy, hay, (size_t)hay_len);
		}
		return copy;
	}

	int64_t idx = nira_sh_kmp_find_ci(hay, hay_len, pat, pat_len, 0);
	if (idx < 0) {
		*out_len = hay_len;
		uint8_t *copy = (uint8_t *)malloc((size_t)hay_len);
		if (copy != NULL && hay != NULL) {
			memcpy(copy, hay, (size_t)hay_len);
		}
		return copy;
	}

	int64_t total = hay_len - pat_len + rep_len;
	*out_len = total;
	if (total <= 0) {
		return NULL;
	}
	uint8_t *out = (uint8_t *)malloc((size_t)total);
	if (out == NULL) {
		*out_len = 0;
		return NULL;
	}
	if (idx > 0) {
		memcpy(out, hay, (size_t)idx);
	}
	if (rep_len > 0 && rep != NULL) {
		memcpy(out + idx, rep, (size_t)rep_len);
	}
	int64_t tail_len = hay_len - (idx + pat_len);
	if (tail_len > 0) {
		memcpy(out + idx + rep_len, hay + idx + pat_len, (size_t)tail_len);
	}
	return out;
}

uint8_t *nira_sh_replace_all_ci(
	const uint8_t *hay,
	int64_t hay_len,
	const uint8_t *pat,
	int64_t pat_len,
	const uint8_t *rep,
	int64_t rep_len,
	int64_t *out_len
) {
	if (out_len == NULL) {
		return NULL;
	}
	if (pat_len <= 0 || hay_len < pat_len) {
		*out_len = hay_len;
		if (hay_len <= 0) {
			return NULL;
		}
		uint8_t *copy = (uint8_t *)malloc((size_t)hay_len);
		if (copy != NULL && hay != NULL) {
			memcpy(copy, hay, (size_t)hay_len);
		}
		return copy;
	}

	int64_t stack_lps[NIRA_SH_STACK_LPS_CAP];
	int64_t *lps = stack_lps;
	if (pat_len > NIRA_SH_STACK_LPS_CAP) {
		lps = (int64_t *)malloc((size_t)pat_len * sizeof(int64_t));
		if (lps == NULL) {
			*out_len = 0;
			return NULL;
		}
	}
	nira_sh_kmp_build_lps_ci(pat, pat_len, lps);

	int64_t count = 0;
	int64_t pos = 0;
	while (pos <= hay_len - pat_len) {
		int64_t found = nira_sh_kmp_find_ci_with_lps(hay, hay_len, pat, pat_len, lps, pos);
		if (found < 0) {
			break;
		}
		count += 1;
		pos = found + pat_len;
	}

	if (count == 0) {
		if (lps != stack_lps) {
			free(lps);
		}
		*out_len = hay_len;
		uint8_t *copy = (uint8_t *)malloc((size_t)hay_len);
		if (copy != NULL && hay != NULL) {
			memcpy(copy, hay, (size_t)hay_len);
		}
		return copy;
	}

	int64_t total = hay_len + count * (rep_len - pat_len);
	*out_len = total;
	if (total <= 0) {
		if (lps != stack_lps) {
			free(lps);
		}
		return NULL;
	}

	uint8_t *out = (uint8_t *)malloc((size_t)total);
	if (out == NULL) {
		if (lps != stack_lps) {
			free(lps);
		}
		*out_len = 0;
		return NULL;
	}

	int64_t src_pos = 0;
	int64_t dst_pos = 0;
	while (src_pos <= hay_len - pat_len) {
		int64_t found = nira_sh_kmp_find_ci_with_lps(hay, hay_len, pat, pat_len, lps, src_pos);
		if (found < 0) {
			break;
		}
		int64_t prefix_len = found - src_pos;
		if (prefix_len > 0) {
			memcpy(out + dst_pos, hay + src_pos, (size_t)prefix_len);
			dst_pos += prefix_len;
		}
		if (rep_len > 0 && rep != NULL) {
			memcpy(out + dst_pos, rep, (size_t)rep_len);
			dst_pos += rep_len;
		}
		src_pos = found + pat_len;
	}
	int64_t tail_len = hay_len - src_pos;
	if (tail_len > 0) {
		memcpy(out + dst_pos, hay + src_pos, (size_t)tail_len);
	}

	if (lps != stack_lps) {
		free(lps);
	}
	return out;
}

void nira_sh_to_upper(const uint8_t *src, int64_t len, uint8_t *dst) {
	if (src == NULL || dst == NULL || len <= 0) {
		return;
	}
	for (int64_t i = 0; i < len; i++) {
		dst[i] = nira_sh_ascii_upper_byte(src[i]);
	}
}

void nira_sh_to_lower(const uint8_t *src, int64_t len, uint8_t *dst) {
	if (src == NULL || dst == NULL || len <= 0) {
		return;
	}
	for (int64_t i = 0; i < len; i++) {
		dst[i] = nira_sh_ascii_lower_byte(src[i]);
	}
}

void nira_sh_free(void *ptr) {
	free(ptr);
}
