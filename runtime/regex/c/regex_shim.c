#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__TINYC__)
#define NIRA_REGEX_TLS
#elif defined(_MSC_VER)
#define NIRA_REGEX_TLS __declspec(thread)
#else
#define NIRA_REGEX_TLS _Thread_local
#endif

static NIRA_REGEX_TLS char nira_regex_err_buf[512];
static NIRA_REGEX_TLS int64_t nira_regex_err_offset = -1;

uint8_t *nira_regex_last_error(void) {
	return (uint8_t *)nira_regex_err_buf;
}

int64_t nira_regex_last_error_offset(void) {
	return nira_regex_err_offset;
}

void *nira_regex_compile(
	const uint8_t *pattern,
	int64_t pat_len,
	int32_t case_insensitive,
	int32_t multiline,
	int32_t dot_all
) {
	nira_regex_err_buf[0] = '\0';
	nira_regex_err_offset = -1;

	if (pattern == NULL && pat_len > 0) {
		snprintf(nira_regex_err_buf, sizeof(nira_regex_err_buf), "null pattern");
		return NULL;
	}

	uint32_t options = PCRE2_UTF;
	if (case_insensitive) {
		options |= PCRE2_CASELESS;
	}
	if (multiline) {
		options |= PCRE2_MULTILINE;
	}
	if (dot_all) {
		options |= PCRE2_DOTALL;
	}

	int errcode = 0;
	PCRE2_SIZE erroffset = 0;
	pcre2_code *re = pcre2_compile(
		(PCRE2_SPTR)(pattern ? pattern : (const uint8_t *)""),
		(PCRE2_SIZE)(pat_len > 0 ? pat_len : 0),
		options,
		&errcode,
		&erroffset,
		NULL
	);
	if (re == NULL) {
		PCRE2_UCHAR msg[256];
		pcre2_get_error_message(errcode, msg, sizeof(msg));
		snprintf(nira_regex_err_buf, sizeof(nira_regex_err_buf), "%s", (const char *)msg);
		nira_regex_err_offset = (int64_t)erroffset;
		return NULL;
	}
	return (void *)re;
}

void nira_regex_free(void *re_ptr) {
	if (re_ptr != NULL) {
		pcre2_code_free((pcre2_code *)re_ptr);
	}
}

void *nira_regex_match_data_new(void *re_ptr) {
	if (re_ptr == NULL) {
		return NULL;
	}
	return (void *)pcre2_match_data_create_from_pattern((pcre2_code *)re_ptr, NULL);
}

void nira_regex_match_data_free(void *md_ptr) {
	if (md_ptr != NULL) {
		pcre2_match_data_free((pcre2_match_data *)md_ptr);
	}
}

int32_t nira_regex_exec(
	void *re_ptr,
	void *md_ptr,
	const uint8_t *subject,
	int64_t subj_len,
	int64_t start_offset
) {
	if (re_ptr == NULL || md_ptr == NULL || start_offset < 0 || start_offset > subj_len) {
		return -1;
	}
	int rc = pcre2_match(
		(pcre2_code *)re_ptr,
		(PCRE2_SPTR)(subject ? subject : (const uint8_t *)""),
		(PCRE2_SIZE)(subj_len > 0 ? subj_len : 0),
		(PCRE2_SIZE)start_offset,
		0,
		(pcre2_match_data *)md_ptr,
		NULL
	);
	if (rc < 0) {
		return -1;
	}
	return (int32_t)rc;
}

int64_t nira_regex_group_start(void *md_ptr, int32_t index) {
	if (md_ptr == NULL || index < 0) {
		return -1;
	}
	PCRE2_SIZE *ov = pcre2_get_ovector_pointer((pcre2_match_data *)md_ptr);
	PCRE2_SIZE val = ov[2 * index];
	if (val == PCRE2_UNSET) {
		return -1;
	}
	return (int64_t)val;
}

int64_t nira_regex_group_end(void *md_ptr, int32_t index) {
	if (md_ptr == NULL || index < 0) {
		return -1;
	}
	PCRE2_SIZE *ov = pcre2_get_ovector_pointer((pcre2_match_data *)md_ptr);
	PCRE2_SIZE val = ov[2 * index + 1];
	if (val == PCRE2_UNSET) {
		return -1;
	}
	return (int64_t)val;
}

uint8_t *nira_regex_replace(
	void *re_ptr,
	const uint8_t *subject,
	int64_t subj_len,
	const uint8_t *rep,
	int64_t rep_len,
	int32_t global,
	int64_t *out_len
) {
	if (out_len == NULL) {
		return NULL;
	}
	*out_len = 0;
	if (re_ptr == NULL) {
		return NULL;
	}

	const uint8_t *subj_ptr = subject ? subject : (const uint8_t *)"";
	const uint8_t *rep_ptr = rep ? rep : (const uint8_t *)"";
	PCRE2_SIZE slen = (PCRE2_SIZE)(subj_len > 0 ? subj_len : 0);
	PCRE2_SIZE rlen = (PCRE2_SIZE)(rep_len > 0 ? rep_len : 0);

	uint32_t flags = PCRE2_SUBSTITUTE_OVERFLOW_LENGTH;
	if (global) {
		flags |= PCRE2_SUBSTITUTE_GLOBAL;
	}

	PCRE2_SIZE cap = (slen + rlen + 64);
	uint8_t *buf = (uint8_t *)malloc(cap);
	if (buf == NULL) {
		return NULL;
	}
	PCRE2_SIZE olen = cap;
	int rc = pcre2_substitute(
		(pcre2_code *)re_ptr,
		(PCRE2_SPTR)subj_ptr,
		slen,
		0,
		flags,
		NULL,
		NULL,
		(PCRE2_SPTR)rep_ptr,
		rlen,
		(PCRE2_UCHAR *)buf,
		&olen
	);
	if (rc == PCRE2_ERROR_NOMEMORY) {
		free(buf);
		buf = (uint8_t *)malloc(olen + 1);
		if (buf == NULL) {
			return NULL;
		}
		rc = pcre2_substitute(
			(pcre2_code *)re_ptr,
			(PCRE2_SPTR)subj_ptr,
			slen,
			0,
			flags,
			NULL,
			NULL,
			(PCRE2_SPTR)rep_ptr,
			rlen,
			(PCRE2_UCHAR *)buf,
			&olen
		);
	}
	if (rc < 0) {
		free(buf);
		return NULL;
	}
	*out_len = (int64_t)olen;
	return buf;
}

void nira_regex_free_buf(void *ptr) {
	free(ptr);
}
