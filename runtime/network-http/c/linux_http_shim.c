#include <llhttp.h>
#include <nghttp2/nghttp2.h>
#include <nghttp3/nghttp3.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct NiraBuf {
	uint8_t* data;
	size_t len;
	size_t cap;
} NiraBuf;

static void nira_buf_init(NiraBuf* b) {
	b->data = NULL;
	b->len = 0;
	b->cap = 0;
}

static void nira_buf_free(NiraBuf* b) {
	free(b->data);
	b->data = NULL;
	b->len = 0;
	b->cap = 0;
}

static int nira_buf_append(NiraBuf* b, const void* src, size_t n) {
	if (!src || n == 0) return 0;
	if (b->len + n + 1 > b->cap) {
		size_t newCap = b->cap == 0 ? 256 : b->cap * 2;
		while (newCap < b->len + n + 1) newCap *= 2;
		uint8_t* nb = (uint8_t*)realloc(b->data, newCap);
		if (!nb) return -1;
		b->data = nb;
		b->cap = newCap;
	}
	memcpy(b->data + b->len, src, n);
	b->len += n;
	b->data[b->len] = '\0';
	return 0;
}

static void nira_buf_append_str(NiraBuf* b, const char* s) {
	if (s) nira_buf_append(b, s, strlen(s));
}

static void nira_buf_reset(NiraBuf* b) {
	b->len = 0;
	if (b->data) b->data[0] = '\0';
}

/* =========================================================================
 * 1. HTTP/1.x Engine (llhttp)
 * ========================================================================= */

typedef struct NiraHttp1Parser {
	llhttp_t parser;
	llhttp_settings_t settings;
	int32_t isResponse;
	int32_t complete;
	int32_t headersComplete;
	int32_t statusCode;
	NiraBuf url;
	NiraBuf statusText;
	NiraBuf headers;
	NiraBuf curField;
	NiraBuf curValue;
	int32_t inValue;
	NiraBuf body;
	char errMsg[256];
} NiraHttp1Parser;

static void nira_h1_flush_header(NiraHttp1Parser* p) {
	if (p->curField.len > 0) {
		nira_buf_append(&p->headers, p->curField.data, p->curField.len);
		nira_buf_append_str(&p->headers, ": ");
		if (p->curValue.len > 0) {
			nira_buf_append(&p->headers, p->curValue.data, p->curValue.len);
		}
		nira_buf_append_str(&p->headers, "\n");
	}
	nira_buf_reset(&p->curField);
	nira_buf_reset(&p->curValue);
	p->inValue = 0;
}

static int nira_h1_on_url(llhttp_t* ll, const char* at, size_t len) {
	NiraHttp1Parser* p = (NiraHttp1Parser*)ll->data;
	return nira_buf_append(&p->url, at, len);
}

static int nira_h1_on_status(llhttp_t* ll, const char* at, size_t len) {
	NiraHttp1Parser* p = (NiraHttp1Parser*)ll->data;
	return nira_buf_append(&p->statusText, at, len);
}

static int nira_h1_on_header_field(llhttp_t* ll, const char* at, size_t len) {
	NiraHttp1Parser* p = (NiraHttp1Parser*)ll->data;
	if (p->inValue) {
		nira_h1_flush_header(p);
	}
	return nira_buf_append(&p->curField, at, len);
}

static int nira_h1_on_header_value(llhttp_t* ll, const char* at, size_t len) {
	NiraHttp1Parser* p = (NiraHttp1Parser*)ll->data;
	p->inValue = 1;
	return nira_buf_append(&p->curValue, at, len);
}

static int nira_h1_on_headers_complete(llhttp_t* ll) {
	NiraHttp1Parser* p = (NiraHttp1Parser*)ll->data;
	nira_h1_flush_header(p);
	p->headersComplete = 1;
	p->statusCode = (int32_t)ll->status_code;
	return 0;
}

static int nira_h1_on_body(llhttp_t* ll, const char* at, size_t len) {
	NiraHttp1Parser* p = (NiraHttp1Parser*)ll->data;
	return nira_buf_append(&p->body, at, len);
}

static int nira_h1_on_message_complete(llhttp_t* ll) {
	NiraHttp1Parser* p = (NiraHttp1Parser*)ll->data;
	p->complete = 1;
	return 0;
}

void* nira_http1_parser_new(int32_t isResponse) {
	NiraHttp1Parser* p = (NiraHttp1Parser*)calloc(1, sizeof(NiraHttp1Parser));
	if (!p) return NULL;
	p->isResponse = isResponse;
	nira_buf_init(&p->url);
	nira_buf_init(&p->statusText);
	nira_buf_init(&p->headers);
	nira_buf_init(&p->curField);
	nira_buf_init(&p->curValue);
	nira_buf_init(&p->body);

	llhttp_settings_init(&p->settings);
	p->settings.on_url = nira_h1_on_url;
	p->settings.on_status = nira_h1_on_status;
	p->settings.on_header_field = nira_h1_on_header_field;
	p->settings.on_header_value = nira_h1_on_header_value;
	p->settings.on_headers_complete = nira_h1_on_headers_complete;
	p->settings.on_body = nira_h1_on_body;
	p->settings.on_message_complete = nira_h1_on_message_complete;

	llhttp_init(&p->parser, isResponse ? HTTP_RESPONSE : HTTP_REQUEST, &p->settings);
	p->parser.data = p;
	return (void*)p;
}

int32_t nira_http1_parser_execute(void* ptr, uint8_t* data, int64_t len) {
	if (!ptr) return -1;
	NiraHttp1Parser* p = (NiraHttp1Parser*)ptr;
	if (!data || len <= 0) return p->complete ? 1 : 0;
	llhttp_errno_t err = llhttp_execute(&p->parser, (const char*)data, (size_t)len);
	if (err != HPE_OK && err != HPE_PAUSED && err != HPE_PAUSED_UPGRADE) {
		snprintf(p->errMsg, sizeof(p->errMsg), "%s: %s", llhttp_errno_name(err), llhttp_get_error_reason(&p->parser));
		return -1;
	}
	return p->complete ? 1 : 0;
}

int32_t nira_http1_parser_finish(void* ptr) {
	if (!ptr) return -1;
	NiraHttp1Parser* p = (NiraHttp1Parser*)ptr;
	llhttp_errno_t err = llhttp_finish(&p->parser);
	if (err != HPE_OK) {
		snprintf(p->errMsg, sizeof(p->errMsg), "%s", llhttp_errno_name(err));
		return -1;
	}
	return p->complete ? 1 : 0;
}

int32_t nira_http1_parser_status(void* ptr) {
	return ptr ? ((NiraHttp1Parser*)ptr)->statusCode : 0;
}

uint8_t* nira_http1_parser_method(void* ptr) {
	if (!ptr) return (uint8_t*)"";
	NiraHttp1Parser* p = (NiraHttp1Parser*)ptr;
	return (uint8_t*)llhttp_method_name((llhttp_method_t)p->parser.method);
}

uint8_t* nira_http1_parser_url(void* ptr, int64_t* outLen) {
	if (outLen) *outLen = 0;
	if (!ptr) return NULL;
	NiraHttp1Parser* p = (NiraHttp1Parser*)ptr;
	if (outLen) *outLen = (int64_t)p->url.len;
	return p->url.data;
}

uint8_t* nira_http1_parser_status_text(void* ptr, int64_t* outLen) {
	if (outLen) *outLen = 0;
	if (!ptr) return NULL;
	NiraHttp1Parser* p = (NiraHttp1Parser*)ptr;
	if (outLen) *outLen = (int64_t)p->statusText.len;
	return p->statusText.data;
}

uint8_t* nira_http1_parser_headers(void* ptr, int64_t* outLen) {
	if (outLen) *outLen = 0;
	if (!ptr) return NULL;
	NiraHttp1Parser* p = (NiraHttp1Parser*)ptr;
	if (outLen) *outLen = (int64_t)p->headers.len;
	return p->headers.data;
}

uint8_t* nira_http1_parser_body(void* ptr, int64_t* outLen) {
	if (outLen) *outLen = 0;
	if (!ptr) return NULL;
	NiraHttp1Parser* p = (NiraHttp1Parser*)ptr;
	if (outLen) *outLen = (int64_t)p->body.len;
	return p->body.data;
}

uint8_t* nira_http1_parser_error(void* ptr) {
	if (!ptr) return (uint8_t*)"null parser";
	return (uint8_t*)((NiraHttp1Parser*)ptr)->errMsg;
}

void nira_http1_parser_free(void* ptr) {
	if (!ptr) return;
	NiraHttp1Parser* p = (NiraHttp1Parser*)ptr;
	nira_buf_free(&p->url);
	nira_buf_free(&p->statusText);
	nira_buf_free(&p->headers);
	nira_buf_free(&p->curField);
	nira_buf_free(&p->curValue);
	nira_buf_free(&p->body);
	free(p);
}

/* =========================================================================
 * Shared Stream Result & Packed Header Helper for HTTP/2 & HTTP/3
 * ========================================================================= */

typedef struct NiraHttpStreamData {
	int64_t streamId;
	int32_t statusCode;
	NiraBuf method;
	NiraBuf path;
	NiraBuf headers;
	NiraBuf body;
	int32_t closed;
	struct NiraHttpStreamData* next;
} NiraHttpStreamData;

static NiraHttpStreamData* nira_stream_create(int64_t streamId) {
	NiraHttpStreamData* s = (NiraHttpStreamData*)calloc(1, sizeof(NiraHttpStreamData));
	if (!s) return NULL;
	s->streamId = streamId;
	nira_buf_init(&s->method);
	nira_buf_init(&s->path);
	nira_buf_init(&s->headers);
	nira_buf_init(&s->body);
	return s;
}

static void nira_stream_free(NiraHttpStreamData* s) {
	if (!s) return;
	nira_buf_free(&s->method);
	nira_buf_free(&s->path);
	nira_buf_free(&s->headers);
	nira_buf_free(&s->body);
	free(s);
}

static NiraHttpStreamData* nira_stream_find_or_add(NiraHttpStreamData** head, int64_t streamId) {
	NiraHttpStreamData* cur = *head;
	while (cur) {
		if (cur->streamId == streamId) return cur;
		cur = cur->next;
	}
	NiraHttpStreamData* ns = nira_stream_create(streamId);
	if (!ns) return NULL;
	ns->next = *head;
	*head = ns;
	return ns;
}

typedef struct NiraOutBody {
	uint8_t* data;
	size_t len;
	size_t offset;
} NiraOutBody;

/* =========================================================================
 * 2. HTTP/2 Engine (nghttp2)
 * ========================================================================= */

typedef struct NiraH2Session {
	nghttp2_session* session;
	int32_t isServer;
	NiraHttpStreamData* streams;
	NiraBuf sendBuf;
} NiraH2Session;

static int nira_h2_on_header_cb(
	nghttp2_session* session,
	const nghttp2_frame* frame,
	const uint8_t* name,
	size_t namelen,
	const uint8_t* value,
	size_t valuelen,
	uint8_t flags,
	void* user_data
) {
	(void)session;
	(void)flags;
	if (frame->hd.type != NGHTTP2_HEADERS) return 0;
	NiraH2Session* h2 = (NiraH2Session*)user_data;
	NiraHttpStreamData* s = nira_stream_find_or_add(&h2->streams, (int64_t)frame->hd.stream_id);
	if (!s) return NGHTTP2_ERR_CALLBACK_FAILURE;

	if (namelen == 7 && memcmp(name, ":method", 7) == 0) {
		nira_buf_reset(&s->method);
		nira_buf_append(&s->method, value, valuelen);
	} else if (namelen == 5 && memcmp(name, ":path", 5) == 0) {
		nira_buf_reset(&s->path);
		nira_buf_append(&s->path, value, valuelen);
	} else if (namelen == 7 && memcmp(name, ":status", 7) == 0) {
		char tmp[16];
		size_t cp = valuelen < sizeof(tmp) - 1 ? valuelen : sizeof(tmp) - 1;
		memcpy(tmp, value, cp);
		tmp[cp] = '\0';
		s->statusCode = atoi(tmp);
	} else if (namelen > 0 && name[0] != ':') {
		nira_buf_append(&s->headers, name, namelen);
		nira_buf_append_str(&s->headers, ": ");
		nira_buf_append(&s->headers, value, valuelen);
		nira_buf_append_str(&s->headers, "\n");
	}
	return 0;
}

static int nira_h2_on_data_chunk_cb(
	nghttp2_session* session,
	uint8_t flags,
	int32_t stream_id,
	const uint8_t* data,
	size_t len,
	void* user_data
) {
	(void)session;
	(void)flags;
	NiraH2Session* h2 = (NiraH2Session*)user_data;
	NiraHttpStreamData* s = nira_stream_find_or_add(&h2->streams, (int64_t)stream_id);
	if (!s) return NGHTTP2_ERR_CALLBACK_FAILURE;
	nira_buf_append(&s->body, data, len);
	return 0;
}

static int nira_h2_on_stream_close_cb(
	nghttp2_session* session,
	int32_t stream_id,
	uint32_t error_code,
	void* user_data
) {
	(void)session;
	(void)error_code;
	NiraH2Session* h2 = (NiraH2Session*)user_data;
	NiraHttpStreamData* s = nira_stream_find_or_add(&h2->streams, (int64_t)stream_id);
	if (s) s->closed = 1;
	return 0;
}

static int nira_h2_on_frame_recv_cb(
	nghttp2_session* session,
	const nghttp2_frame* frame,
	void* user_data
) {
	(void)session;
	NiraH2Session* h2 = (NiraH2Session*)user_data;
	if ((frame->hd.type == NGHTTP2_HEADERS || frame->hd.type == NGHTTP2_DATA) &&
		(frame->hd.flags & NGHTTP2_FLAG_END_STREAM)) {
		NiraHttpStreamData* s = nira_stream_find_or_add(&h2->streams, (int64_t)frame->hd.stream_id);
		if (s) s->closed = 1;
	}
	return 0;
}

static nghttp2_ssize nira_h2_data_source_read_cb(
	nghttp2_session* session,
	int32_t stream_id,
	uint8_t* buf,
	size_t length,
	uint32_t* data_flags,
	nghttp2_data_source* source,
	void* user_data
) {
	(void)session;
	(void)stream_id;
	(void)user_data;
	NiraOutBody* ob = (NiraOutBody*)source->ptr;
	if (!ob || ob->offset >= ob->len) {
		*data_flags |= NGHTTP2_DATA_FLAG_EOF;
		if (ob) {
			free(ob->data);
			free(ob);
			source->ptr = NULL;
		}
		return 0;
	}
	size_t rem = ob->len - ob->offset;
	size_t toCopy = rem < length ? rem : length;
	memcpy(buf, ob->data + ob->offset, toCopy);
	ob->offset += toCopy;
	if (ob->offset >= ob->len) {
		*data_flags |= NGHTTP2_DATA_FLAG_EOF;
		free(ob->data);
		free(ob);
		source->ptr = NULL;
	}
	return (nghttp2_ssize)toCopy;
}

void* nira_h2_session_new(int32_t isServer) {
	NiraH2Session* h2 = (NiraH2Session*)calloc(1, sizeof(NiraH2Session));
	if (!h2) return NULL;
	h2->isServer = isServer;
	nira_buf_init(&h2->sendBuf);

	nghttp2_session_callbacks* cbs = NULL;
	if (nghttp2_session_callbacks_new(&cbs) != 0) {
		free(h2);
		return NULL;
	}
	nghttp2_session_callbacks_set_on_header_callback(cbs, nira_h2_on_header_cb);
	nghttp2_session_callbacks_set_on_data_chunk_recv_callback(cbs, nira_h2_on_data_chunk_cb);
	nghttp2_session_callbacks_set_on_stream_close_callback(cbs, nira_h2_on_stream_close_cb);
	nghttp2_session_callbacks_set_on_frame_recv_callback(cbs, nira_h2_on_frame_recv_cb);

	int rc = isServer
		? nghttp2_session_server_new(&h2->session, cbs, h2)
		: nghttp2_session_client_new(&h2->session, cbs, h2);
	nghttp2_session_callbacks_del(cbs);
	if (rc != 0) {
		free(h2);
		return NULL;
	}

	nghttp2_settings_entry iv[1] = {
		{ NGHTTP2_SETTINGS_MAX_CONCURRENT_STREAMS, 100 }
	};
	nghttp2_submit_settings(h2->session, NGHTTP2_FLAG_NONE, iv, 1);
	return (void*)h2;
}

static size_t nira_parse_packed_headers_h2(
	const uint8_t* packed,
	int64_t packedLen,
	nghttp2_nv* outNv,
	size_t maxNv,
	size_t startIdx
) {
	size_t count = startIdx;
	if (!packed || packedLen <= 0) return count;
	int64_t i = 0;
	while (i < packedLen && count < maxNv) {
		int64_t lineEnd = i;
		while (lineEnd < packedLen && packed[lineEnd] != '\n') lineEnd++;
		int64_t colon = i;
		while (colon < lineEnd && packed[colon] != ':') colon++;
		if (colon > i && colon < lineEnd) {
			int64_t valStart = colon + 1;
			while (valStart < lineEnd && (packed[valStart] == ' ' || packed[valStart] == '\t')) valStart++;
			outNv[count].name = (uint8_t*)(packed + i);
			outNv[count].namelen = (size_t)(colon - i);
			outNv[count].value = (uint8_t*)(packed + valStart);
			outNv[count].valuelen = (size_t)(lineEnd - valStart);
			outNv[count].flags = NGHTTP2_NV_FLAG_NONE;
			count++;
		}
		i = lineEnd + 1;
	}
	return count;
}

int64_t nira_h2_submit_request(
	void* ptr,
	uint8_t* method,
	uint8_t* scheme,
	uint8_t* authority,
	uint8_t* path,
	uint8_t* packedHeaders,
	int64_t headersLen,
	uint8_t* body,
	int64_t bodyLen
) {
	if (!ptr) return -1;
	NiraH2Session* h2 = (NiraH2Session*)ptr;
	nghttp2_nv nva[64];
	nva[0] = (nghttp2_nv){ (uint8_t*)":method", method, 7, strlen((const char*)method), NGHTTP2_NV_FLAG_NONE };
	nva[1] = (nghttp2_nv){ (uint8_t*)":scheme", scheme, 7, strlen((const char*)scheme), NGHTTP2_NV_FLAG_NONE };
	nva[2] = (nghttp2_nv){ (uint8_t*)":authority", authority, 10, strlen((const char*)authority), NGHTTP2_NV_FLAG_NONE };
	nva[3] = (nghttp2_nv){ (uint8_t*)":path", path, 5, strlen((const char*)path), NGHTTP2_NV_FLAG_NONE };
	size_t nvlen = nira_parse_packed_headers_h2(packedHeaders, headersLen, nva, 64, 4);

	nghttp2_data_provider2* dpPtr = NULL;
	nghttp2_data_provider2 dp;
	if (body && bodyLen > 0) {
		NiraOutBody* ob = (NiraOutBody*)malloc(sizeof(NiraOutBody));
		ob->data = (uint8_t*)malloc((size_t)bodyLen);
		memcpy(ob->data, body, (size_t)bodyLen);
		ob->len = (size_t)bodyLen;
		ob->offset = 0;
		dp.source.ptr = ob;
		dp.read_callback = nira_h2_data_source_read_cb;
		dpPtr = &dp;
	}
	int32_t sid = nghttp2_submit_request2(h2->session, NULL, nva, nvlen, dpPtr, NULL);
	return (int64_t)sid;
}

int32_t nira_h2_submit_response(
	void* ptr,
	int64_t streamId,
	int32_t status,
	uint8_t* packedHeaders,
	int64_t headersLen,
	uint8_t* body,
	int64_t bodyLen
) {
	if (!ptr) return -1;
	NiraH2Session* h2 = (NiraH2Session*)ptr;
	char statusStr[16];
	snprintf(statusStr, sizeof(statusStr), "%d", (int)status);

	nghttp2_nv nva[64];
	nva[0] = (nghttp2_nv){ (uint8_t*)":status", (uint8_t*)statusStr, 7, strlen(statusStr), NGHTTP2_NV_FLAG_NONE };
	size_t nvlen = nira_parse_packed_headers_h2(packedHeaders, headersLen, nva, 64, 1);

	nghttp2_data_provider2* dpPtr = NULL;
	nghttp2_data_provider2 dp;
	if (body && bodyLen > 0) {
		NiraOutBody* ob = (NiraOutBody*)malloc(sizeof(NiraOutBody));
		ob->data = (uint8_t*)malloc((size_t)bodyLen);
		memcpy(ob->data, body, (size_t)bodyLen);
		ob->len = (size_t)bodyLen;
		ob->offset = 0;
		dp.source.ptr = ob;
		dp.read_callback = nira_h2_data_source_read_cb;
		dpPtr = &dp;
	}
	int rc = nghttp2_submit_response2(h2->session, (int32_t)streamId, nva, nvlen, dpPtr);
	return (int32_t)rc;
}

uint8_t* nira_h2_mem_send(void* ptr, int64_t* outLen) {
	if (outLen) *outLen = 0;
	if (!ptr) return NULL;
	NiraH2Session* h2 = (NiraH2Session*)ptr;
	nira_buf_reset(&h2->sendBuf);
	for (;;) {
		const uint8_t* data = NULL;
		nghttp2_ssize n = nghttp2_session_mem_send2(h2->session, &data);
		if (n <= 0) break;
		nira_buf_append(&h2->sendBuf, data, (size_t)n);
	}
	if (outLen) *outLen = (int64_t)h2->sendBuf.len;
	return h2->sendBuf.data;
}

int32_t nira_h2_mem_recv(void* ptr, uint8_t* data, int64_t len) {
	if (!ptr || !data || len <= 0) return 0;
	NiraH2Session* h2 = (NiraH2Session*)ptr;
	nghttp2_ssize rc = nghttp2_session_mem_recv2(h2->session, data, (size_t)len);
	return rc < 0 ? -1 : (int32_t)rc;
}

int64_t nira_h2_find_closed_stream(void* ptr) {
	if (!ptr) return 0;
	NiraH2Session* h2 = (NiraH2Session*)ptr;
	NiraHttpStreamData* cur = h2->streams;
	while (cur) {
		if (cur->closed) return cur->streamId;
		cur = cur->next;
	}
	return 0;
}

static NiraHttpStreamData* nira_find_stream(NiraHttpStreamData* head, int64_t streamId) {
	while (head) {
		if (head->streamId == streamId) return head;
		head = head->next;
	}
	return NULL;
}

int32_t nira_h2_stream_status(void* ptr, int64_t sid) {
	NiraHttpStreamData* s = ptr ? nira_find_stream(((NiraH2Session*)ptr)->streams, sid) : NULL;
	return s ? s->statusCode : 0;
}

uint8_t* nira_h2_stream_method(void* ptr, int64_t sid, int64_t* outLen) {
	if (outLen) *outLen = 0;
	NiraHttpStreamData* s = ptr ? nira_find_stream(((NiraH2Session*)ptr)->streams, sid) : NULL;
	if (!s) return NULL;
	if (outLen) *outLen = (int64_t)s->method.len;
	return s->method.data;
}

uint8_t* nira_h2_stream_path(void* ptr, int64_t sid, int64_t* outLen) {
	if (outLen) *outLen = 0;
	NiraHttpStreamData* s = ptr ? nira_find_stream(((NiraH2Session*)ptr)->streams, sid) : NULL;
	if (!s) return NULL;
	if (outLen) *outLen = (int64_t)s->path.len;
	return s->path.data;
}

uint8_t* nira_h2_stream_headers(void* ptr, int64_t sid, int64_t* outLen) {
	if (outLen) *outLen = 0;
	NiraHttpStreamData* s = ptr ? nira_find_stream(((NiraH2Session*)ptr)->streams, sid) : NULL;
	if (!s) return NULL;
	if (outLen) *outLen = (int64_t)s->headers.len;
	return s->headers.data;
}

uint8_t* nira_h2_stream_body(void* ptr, int64_t sid, int64_t* outLen) {
	if (outLen) *outLen = 0;
	NiraHttpStreamData* s = ptr ? nira_find_stream(((NiraH2Session*)ptr)->streams, sid) : NULL;
	if (!s) return NULL;
	if (outLen) *outLen = (int64_t)s->body.len;
	return s->body.data;
}

void nira_h2_session_free(void* ptr) {
	if (!ptr) return;
	NiraH2Session* h2 = (NiraH2Session*)ptr;
	if (h2->session) nghttp2_session_del(h2->session);
	NiraHttpStreamData* cur = h2->streams;
	while (cur) {
		NiraHttpStreamData* nx = cur->next;
		nira_stream_free(cur);
		cur = nx;
	}
	nira_buf_free(&h2->sendBuf);
	free(h2);
}

/* =========================================================================
 * 3. HTTP/3 Engine (nghttp3)
 * ========================================================================= */

typedef struct NiraH3Session {
	nghttp3_conn* conn;
	int32_t isServer;
	NiraHttpStreamData* streams;
	NiraBuf frameOut;
} NiraH3Session;

static int nira_h3_recv_header_cb(
	nghttp3_conn* conn,
	int64_t stream_id,
	int32_t token,
	nghttp3_rcbuf* name,
	nghttp3_rcbuf* value,
	uint8_t flags,
	void* conn_user_data,
	void* stream_user_data
) {
	(void)conn;
	(void)token;
	(void)flags;
	(void)stream_user_data;
	NiraH3Session* h3 = (NiraH3Session*)conn_user_data;
	NiraHttpStreamData* s = nira_stream_find_or_add(&h3->streams, stream_id);
	if (!s) return NGHTTP3_ERR_CALLBACK_FAILURE;

	nghttp3_vec nvName = nghttp3_rcbuf_get_buf(name);
	nghttp3_vec nvVal = nghttp3_rcbuf_get_buf(value);

	if (nvName.len == 7 && memcmp(nvName.base, ":method", 7) == 0) {
		nira_buf_reset(&s->method);
		nira_buf_append(&s->method, nvVal.base, nvVal.len);
	} else if (nvName.len == 5 && memcmp(nvName.base, ":path", 5) == 0) {
		nira_buf_reset(&s->path);
		nira_buf_append(&s->path, nvVal.base, nvVal.len);
	} else if (nvName.len == 7 && memcmp(nvName.base, ":status", 7) == 0) {
		char tmp[16];
		size_t cp = nvVal.len < sizeof(tmp) - 1 ? nvVal.len : sizeof(tmp) - 1;
		memcpy(tmp, nvVal.base, cp);
		tmp[cp] = '\0';
		s->statusCode = atoi(tmp);
	} else if (nvName.len > 0 && nvName.base[0] != ':') {
		nira_buf_append(&s->headers, nvName.base, nvName.len);
		nira_buf_append_str(&s->headers, ": ");
		nira_buf_append(&s->headers, nvVal.base, nvVal.len);
		nira_buf_append_str(&s->headers, "\n");
	}
	return 0;
}

static int nira_h3_recv_data_cb(
	nghttp3_conn* conn,
	int64_t stream_id,
	const uint8_t* data,
	size_t datalen,
	void* conn_user_data,
	void* stream_user_data
) {
	(void)conn;
	(void)stream_user_data;
	NiraH3Session* h3 = (NiraH3Session*)conn_user_data;
	NiraHttpStreamData* s = nira_stream_find_or_add(&h3->streams, stream_id);
	if (!s) return NGHTTP3_ERR_CALLBACK_FAILURE;
	nira_buf_append(&s->body, data, datalen);
	return 0;
}

static int nira_h3_end_stream_cb(
	nghttp3_conn* conn,
	int64_t stream_id,
	void* conn_user_data,
	void* stream_user_data
) {
	(void)conn;
	(void)stream_user_data;
	NiraH3Session* h3 = (NiraH3Session*)conn_user_data;
	NiraHttpStreamData* s = nira_stream_find_or_add(&h3->streams, stream_id);
	if (s) s->closed = 1;
	return 0;
}

static nghttp3_ssize nira_h3_read_data_cb(
	nghttp3_conn* conn,
	int64_t stream_id,
	nghttp3_vec* vec,
	size_t veccnt,
	uint32_t* pflags,
	void* conn_user_data,
	void* stream_user_data
) {
	(void)conn;
	(void)stream_id;
	(void)conn_user_data;
	NiraOutBody* ob = (NiraOutBody*)stream_user_data;
	if (!ob || ob->offset >= ob->len) {
		*pflags |= NGHTTP3_DATA_FLAG_EOF;
		return 0;
	}
	if (veccnt > 0) {
		vec[0].base = ob->data + ob->offset;
		vec[0].len = ob->len - ob->offset;
		ob->offset = ob->len;
		*pflags |= NGHTTP3_DATA_FLAG_EOF;
		return 1;
	}
	return 0;
}

static int nira_h3_stream_close_cb(
	nghttp3_conn* conn,
	int64_t stream_id,
	uint64_t app_error_code,
	void* conn_user_data,
	void* stream_user_data
) {
	(void)conn;
	(void)stream_id;
	(void)app_error_code;
	(void)conn_user_data;
	NiraOutBody* ob = (NiraOutBody*)stream_user_data;
	if (ob) {
		free(ob->data);
		free(ob);
	}
	return 0;
}

void* nira_h3_session_new(int32_t isServer) {
	NiraH3Session* h3 = (NiraH3Session*)calloc(1, sizeof(NiraH3Session));
	if (!h3) return NULL;
	h3->isServer = isServer;
	nira_buf_init(&h3->frameOut);

	nghttp3_callbacks cbs;
	memset(&cbs, 0, sizeof(cbs));
	cbs.recv_header = nira_h3_recv_header_cb;
	cbs.recv_data = nira_h3_recv_data_cb;
	cbs.end_stream = nira_h3_end_stream_cb;
	cbs.stream_close = nira_h3_stream_close_cb;

	nghttp3_settings settings;
	nghttp3_settings_default(&settings);

	int rc = isServer
		? nghttp3_conn_server_new(&h3->conn, &cbs, &settings, nghttp3_mem_default(), h3)
		: nghttp3_conn_client_new(&h3->conn, &cbs, &settings, nghttp3_mem_default(), h3);
	if (rc != 0) {
		free(h3);
		return NULL;
	}

	/* Bind unidirectional control & QPACK streams using standard QUIC IDs */
	int64_t ctrlId = isServer ? 3 : 2;
	int64_t qencId = isServer ? 7 : 6;
	int64_t qdecId = isServer ? 11 : 10;
	nghttp3_conn_bind_control_stream(h3->conn, ctrlId);
	nghttp3_conn_bind_qpack_streams(h3->conn, qencId, qdecId);
	return (void*)h3;
}

static size_t nira_parse_packed_headers_h3(
	const uint8_t* packed,
	int64_t packedLen,
	nghttp3_nv* outNv,
	size_t maxNv,
	size_t startIdx
) {
	size_t count = startIdx;
	if (!packed || packedLen <= 0) return count;
	int64_t i = 0;
	while (i < packedLen && count < maxNv) {
		int64_t lineEnd = i;
		while (lineEnd < packedLen && packed[lineEnd] != '\n') lineEnd++;
		int64_t colon = i;
		while (colon < lineEnd && packed[colon] != ':') colon++;
		if (colon > i && colon < lineEnd) {
			int64_t valStart = colon + 1;
			while (valStart < lineEnd && (packed[valStart] == ' ' || packed[valStart] == '\t')) valStart++;
			outNv[count].name = (uint8_t*)(packed + i);
			outNv[count].namelen = (size_t)(colon - i);
			outNv[count].value = (uint8_t*)(packed + valStart);
			outNv[count].valuelen = (size_t)(lineEnd - valStart);
			outNv[count].flags = NGHTTP3_NV_FLAG_NONE;
			count++;
		}
		i = lineEnd + 1;
	}
	return count;
}

int32_t nira_h3_submit_request(
	void* ptr,
	int64_t streamId,
	uint8_t* method,
	uint8_t* scheme,
	uint8_t* authority,
	uint8_t* path,
	uint8_t* packedHeaders,
	int64_t headersLen,
	uint8_t* body,
	int64_t bodyLen
) {
	if (!ptr) return -1;
	NiraH3Session* h3 = (NiraH3Session*)ptr;
	nghttp3_nv nva[64];
	nva[0] = (nghttp3_nv){ (uint8_t*)":method", method, 7, strlen((const char*)method), NGHTTP3_NV_FLAG_NONE };
	nva[1] = (nghttp3_nv){ (uint8_t*)":scheme", scheme, 7, strlen((const char*)scheme), NGHTTP3_NV_FLAG_NONE };
	nva[2] = (nghttp3_nv){ (uint8_t*)":authority", authority, 10, strlen((const char*)authority), NGHTTP3_NV_FLAG_NONE };
	nva[3] = (nghttp3_nv){ (uint8_t*)":path", path, 5, strlen((const char*)path), NGHTTP3_NV_FLAG_NONE };
	size_t nvlen = nira_parse_packed_headers_h3(packedHeaders, headersLen, nva, 64, 4);

	nghttp3_data_reader dr;
	nghttp3_data_reader* drPtr = NULL;
	NiraOutBody* ob = NULL;
	if (body && bodyLen > 0) {
		ob = (NiraOutBody*)malloc(sizeof(NiraOutBody));
		ob->data = (uint8_t*)malloc((size_t)bodyLen);
		memcpy(ob->data, body, (size_t)bodyLen);
		ob->len = (size_t)bodyLen;
		ob->offset = 0;
		dr.read_data = nira_h3_read_data_cb;
		drPtr = &dr;
	}
	int rc = nghttp3_conn_submit_request(h3->conn, streamId, nva, nvlen, drPtr, ob);
	return (int32_t)rc;
}

int32_t nira_h3_submit_response(
	void* ptr,
	int64_t streamId,
	int32_t status,
	uint8_t* packedHeaders,
	int64_t headersLen,
	uint8_t* body,
	int64_t bodyLen
) {
	if (!ptr) return -1;
	NiraH3Session* h3 = (NiraH3Session*)ptr;
	char statusStr[16];
	snprintf(statusStr, sizeof(statusStr), "%d", (int)status);

	nghttp3_nv nva[64];
	nva[0] = (nghttp3_nv){ (uint8_t*)":status", (uint8_t*)statusStr, 7, strlen(statusStr), NGHTTP3_NV_FLAG_NONE };
	size_t nvlen = nira_parse_packed_headers_h3(packedHeaders, headersLen, nva, 64, 1);

	nghttp3_data_reader dr;
	nghttp3_data_reader* drPtr = NULL;
	NiraOutBody* ob = NULL;
	if (body && bodyLen > 0) {
		ob = (NiraOutBody*)malloc(sizeof(NiraOutBody));
		ob->data = (uint8_t*)malloc((size_t)bodyLen);
		memcpy(ob->data, body, (size_t)bodyLen);
		ob->len = (size_t)bodyLen;
		ob->offset = 0;
		dr.read_data = nira_h3_read_data_cb;
		drPtr = &dr;
	}
	int rc = nghttp3_conn_submit_response(h3->conn, streamId, nva, nvlen, drPtr);
	if (rc == 0 && ob) {
		nghttp3_conn_set_stream_user_data(h3->conn, streamId, ob);
	}
	return (int32_t)rc;
}

uint8_t* nira_h3_write_stream(void* ptr, int64_t* outStreamId, int32_t* outFin, int64_t* outLen) {
	if (outStreamId) *outStreamId = -1;
	if (outFin) *outFin = 0;
	if (outLen) *outLen = 0;
	if (!ptr) return NULL;

	NiraH3Session* h3 = (NiraH3Session*)ptr;
	nira_buf_reset(&h3->frameOut);
	nghttp3_vec vec[16];
	int64_t sid = -1;
	int fin = 0;
	nghttp3_ssize n = nghttp3_conn_writev_stream(h3->conn, &sid, &fin, vec, 16);
	if (n < 0 || sid < 0) {
		return NULL;
	}
	size_t total = 0;
	for (nghttp3_ssize i = 0; i < n; i++) {
		nira_buf_append(&h3->frameOut, vec[i].base, vec[i].len);
		total += vec[i].len;
	}
	nghttp3_conn_add_write_offset(h3->conn, sid, total);
	if (outStreamId) *outStreamId = sid;
	if (outFin) *outFin = fin ? 1 : 0;
	if (outLen) *outLen = (int64_t)h3->frameOut.len;
	return h3->frameOut.data;
}

int64_t nira_h3_read_stream(void* ptr, int64_t streamId, uint8_t* data, int64_t len, int32_t fin) {
	if (!ptr) return -1;
	NiraH3Session* h3 = (NiraH3Session*)ptr;
	nghttp3_ssize n = nghttp3_conn_read_stream(h3->conn, streamId, data, (size_t)len, fin ? 1 : 0);
	if (n < 0) return (int64_t)n;
	nghttp3_conn_add_ack_offset(h3->conn, streamId, (size_t)n);
	return (int64_t)n;
}

int64_t nira_h3_find_closed_stream(void* ptr) {
	if (!ptr) return 0;
	NiraH3Session* h3 = (NiraH3Session*)ptr;
	NiraHttpStreamData* cur = h3->streams;
	while (cur) {
		if (cur->closed) return cur->streamId;
		cur = cur->next;
	}
	return -1;
}

int32_t nira_h3_stream_status(void* ptr, int64_t sid) {
	NiraHttpStreamData* s = ptr ? nira_find_stream(((NiraH3Session*)ptr)->streams, sid) : NULL;
	return s ? s->statusCode : 0;
}

uint8_t* nira_h3_stream_method(void* ptr, int64_t sid, int64_t* outLen) {
	if (outLen) *outLen = 0;
	NiraHttpStreamData* s = ptr ? nira_find_stream(((NiraH3Session*)ptr)->streams, sid) : NULL;
	if (!s) return NULL;
	if (outLen) *outLen = (int64_t)s->method.len;
	return s->method.data;
}

uint8_t* nira_h3_stream_path(void* ptr, int64_t sid, int64_t* outLen) {
	if (outLen) *outLen = 0;
	NiraHttpStreamData* s = ptr ? nira_find_stream(((NiraH3Session*)ptr)->streams, sid) : NULL;
	if (!s) return NULL;
	if (outLen) *outLen = (int64_t)s->path.len;
	return s->path.data;
}

uint8_t* nira_h3_stream_headers(void* ptr, int64_t sid, int64_t* outLen) {
	if (outLen) *outLen = 0;
	NiraHttpStreamData* s = ptr ? nira_find_stream(((NiraH3Session*)ptr)->streams, sid) : NULL;
	if (!s) return NULL;
	if (outLen) *outLen = (int64_t)s->headers.len;
	return s->headers.data;
}

uint8_t* nira_h3_stream_body(void* ptr, int64_t sid, int64_t* outLen) {
	if (outLen) *outLen = 0;
	NiraHttpStreamData* s = ptr ? nira_find_stream(((NiraH3Session*)ptr)->streams, sid) : NULL;
	if (!s) return NULL;
	if (outLen) *outLen = (int64_t)s->body.len;
	return s->body.data;
}

void nira_h3_session_free(void* ptr) {
	if (!ptr) return;
	NiraH3Session* h3 = (NiraH3Session*)ptr;
	if (h3->conn) nghttp3_conn_del(h3->conn);
	NiraHttpStreamData* cur = h3->streams;
	while (cur) {
		NiraHttpStreamData* nx = cur->next;
		nira_stream_free(cur);
		cur = nx;
	}
	nira_buf_free(&h3->frameOut);
	free(h3);
}

uint8_t* nira_http_engine_versions(void) {
	static char buf[128];
	const nghttp2_info* h2i = nghttp2_version(0);
	const nghttp3_info* h3i = nghttp3_version(0);
	snprintf(
		buf,
		sizeof(buf),
		"llhttp=%d.%d.%d nghttp2=%s nghttp3=%s",
		LLHTTP_VERSION_MAJOR,
		LLHTTP_VERSION_MINOR,
		LLHTTP_VERSION_PATCH,
		h2i ? h2i->version_str : "?",
		h3i ? h3i->version_str : "?"
	);
	return (uint8_t*)buf;
}
