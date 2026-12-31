#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__TINYC__)
#define NIRA_TLS_LOCAL
#elif defined(_MSC_VER)
#define NIRA_TLS_LOCAL __declspec(thread)
#else
#define NIRA_TLS_LOCAL _Thread_local
#endif

static NIRA_TLS_LOCAL char nira_tls_err_buf[512];

static void nira_tls_set_err_openssl(const char* prefix) {
	unsigned long err = ERR_get_error();
	if (err != 0) {
		char ossl[256];
		ERR_error_string_n(err, ossl, sizeof(ossl));
		snprintf(nira_tls_err_buf, sizeof(nira_tls_err_buf), "%s: %s", prefix, ossl);
	} else {
		snprintf(nira_tls_err_buf, sizeof(nira_tls_err_buf), "%s", prefix);
	}
}

uint8_t* nira_tls_last_error(void) {
	return (uint8_t*)nira_tls_err_buf;
}

typedef struct NiraTlsAlpnData {
	uint8_t* wire;
	size_t len;
} NiraTlsAlpnData;

static int nira_tls_alpn_select_cb(
	SSL* ssl,
	const unsigned char** out,
	unsigned char* outlen,
	const unsigned char* in,
	unsigned int inlen,
	void* arg
) {
	(void)ssl;
	NiraTlsAlpnData* data = (NiraTlsAlpnData*)arg;
	if (!data || !data->wire || data->len == 0) {
		return SSL_TLSEXT_ERR_NOACK;
	}
	unsigned char* selected = NULL;
	unsigned char selectedLen = 0;
	int rc = SSL_select_next_proto(
		&selected,
		&selectedLen,
		data->wire,
		(unsigned int)data->len,
		in,
		inlen
	);
	if (rc == OPENSSL_NPN_NEGOTIATED) {
		*out = selected;
		*outlen = selectedLen;
		return SSL_TLSEXT_ERR_OK;
	}
	return SSL_TLSEXT_ERR_NOACK;
}

static int nira_tls_load_ca_pem(SSL_CTX* ctx, const char* caPem) {
	BIO* bio = BIO_new_mem_buf(caPem, -1);
	if (!bio) return 0;
	X509_STORE* store = SSL_CTX_get_cert_store(ctx);
	int loaded = 0;
	while (1) {
		X509* cert = PEM_read_bio_X509(bio, NULL, NULL, NULL);
		if (!cert) break;
		if (X509_STORE_add_cert(store, cert) == 1) loaded++;
		X509_free(cert);
	}
	ERR_clear_error();
	BIO_free(bio);
	return loaded > 0 ? 1 : 0;
}

void* nira_tls_ctx_new_client(
	int32_t verifyPeer,
	uint8_t* caFile,
	uint8_t* caPem,
	uint8_t* alpnWire,
	int32_t alpnLen
) {
#ifdef SIGPIPE
	signal(SIGPIPE, SIG_IGN);
#endif
	SSL_CTX* ctx = SSL_CTX_new(TLS_client_method());
	if (!ctx) {
		nira_tls_set_err_openssl("SSL_CTX_new(client) failed");
		return NULL;
	}
	SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);

	if (verifyPeer) {
		SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
		if (caPem && caPem[0]) {
			if (!nira_tls_load_ca_pem(ctx, (const char*)caPem)) {
				nira_tls_set_err_openssl("failed to load CA PEM");
				SSL_CTX_free(ctx);
				return NULL;
			}
		} else if (caFile && caFile[0]) {
			if (SSL_CTX_load_verify_locations(ctx, (const char*)caFile, NULL) != 1) {
				nira_tls_set_err_openssl("SSL_CTX_load_verify_locations failed");
				SSL_CTX_free(ctx);
				return NULL;
			}
		} else {
			SSL_CTX_set_default_verify_paths(ctx);
		}
	} else {
		SSL_CTX_set_verify(ctx, SSL_VERIFY_NONE, NULL);
	}

	if (alpnWire && alpnLen > 0) {
		SSL_CTX_set_alpn_protos(ctx, (const unsigned char*)alpnWire, (unsigned int)alpnLen);
	}
	return (void*)ctx;
}

void* nira_tls_ctx_new_server(
	uint8_t* certFile,
	uint8_t* keyFile,
	uint8_t* certPem,
	uint8_t* keyPem,
	uint8_t* alpnWire,
	int32_t alpnLen,
	void** outAlpnHolder
) {
	if (outAlpnHolder) *outAlpnHolder = NULL;
	int usePem = (certPem && certPem[0] && keyPem && keyPem[0]);
	if (!usePem && (!certFile || !certFile[0] || !keyFile || !keyFile[0])) {
		snprintf(nira_tls_err_buf, sizeof(nira_tls_err_buf), "server certFile/keyFile or certPem/keyPem are required");
		return NULL;
	}

#ifdef SIGPIPE
	signal(SIGPIPE, SIG_IGN);
#endif
	SSL_CTX* ctx = SSL_CTX_new(TLS_server_method());
	if (!ctx) {
		nira_tls_set_err_openssl("SSL_CTX_new(server) failed");
		return NULL;
	}
	SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);

	if (usePem) {
		BIO* cbio = BIO_new_mem_buf((const char*)certPem, -1);
		X509* cert = cbio ? PEM_read_bio_X509(cbio, NULL, NULL, NULL) : NULL;
		if (!cert || SSL_CTX_use_certificate(ctx, cert) != 1) {
			nira_tls_set_err_openssl("SSL_CTX_use_certificate(PEM) failed");
			if (cert) X509_free(cert);
			if (cbio) BIO_free(cbio);
			SSL_CTX_free(ctx);
			return NULL;
		}
		X509_free(cert);
		while (1) {
			X509* chain = PEM_read_bio_X509(cbio, NULL, NULL, NULL);
			if (!chain) break;
			SSL_CTX_add_extra_chain_cert(ctx, chain);
		}
		ERR_clear_error();
		BIO_free(cbio);

		BIO* kbio = BIO_new_mem_buf((const char*)keyPem, -1);
		EVP_PKEY* pkey = kbio ? PEM_read_bio_PrivateKey(kbio, NULL, NULL, NULL) : NULL;
		if (kbio) BIO_free(kbio);
		if (!pkey || SSL_CTX_use_PrivateKey(ctx, pkey) != 1) {
			nira_tls_set_err_openssl("SSL_CTX_use_PrivateKey(PEM) failed");
			if (pkey) EVP_PKEY_free(pkey);
			SSL_CTX_free(ctx);
			return NULL;
		}
		EVP_PKEY_free(pkey);
	} else {
		if (SSL_CTX_use_certificate_chain_file(ctx, (const char*)certFile) != 1) {
			nira_tls_set_err_openssl("SSL_CTX_use_certificate_chain_file failed");
			SSL_CTX_free(ctx);
			return NULL;
		}
		if (SSL_CTX_use_PrivateKey_file(ctx, (const char*)keyFile, SSL_FILETYPE_PEM) != 1) {
			nira_tls_set_err_openssl("SSL_CTX_use_PrivateKey_file failed");
			SSL_CTX_free(ctx);
			return NULL;
		}
	}

	if (SSL_CTX_check_private_key(ctx) != 1) {
		nira_tls_set_err_openssl("SSL_CTX_check_private_key failed");
		SSL_CTX_free(ctx);
		return NULL;
	}

	if (alpnWire && alpnLen > 0) {
		NiraTlsAlpnData* holder = (NiraTlsAlpnData*)malloc(sizeof(NiraTlsAlpnData));
		if (holder) {
			holder->wire = (uint8_t*)malloc((size_t)alpnLen);
			if (holder->wire) {
				memcpy(holder->wire, alpnWire, (size_t)alpnLen);
				holder->len = (size_t)alpnLen;
				SSL_CTX_set_alpn_select_cb(ctx, nira_tls_alpn_select_cb, holder);
				if (outAlpnHolder) *outAlpnHolder = (void*)holder;
			} else {
				free(holder);
			}
		}
	}

	return (void*)ctx;
}

void nira_tls_ctx_free(void* ctx, void* alpnHolder) {
	if (ctx) {
		SSL_CTX_free((SSL_CTX*)ctx);
	}
	if (alpnHolder) {
		NiraTlsAlpnData* holder = (NiraTlsAlpnData*)alpnHolder;
		free(holder->wire);
		free(holder);
	}
}

static void nira_tls_configure_sni(SSL* ssl, SSL_CTX* ctx, int32_t isServer, const uint8_t* serverName) {
	if (!isServer && serverName && serverName[0]) {
		SSL_set_tlsext_host_name(ssl, (const char*)serverName);
		if (SSL_CTX_get_verify_mode(ctx) & SSL_VERIFY_PEER) {
#if OPENSSL_VERSION_NUMBER >= 0x40000000L
			SSL_set1_dnsname(ssl, (const char*)serverName);
#else
			SSL_set1_host(ssl, (const char*)serverName);
#endif
		}
	}
}

void nira_tls_ssl_close(void* sslPtr) {
	if (!sslPtr) return;
	SSL* ssl = (SSL*)sslPtr;
	SSL_shutdown(ssl);
	SSL_free(ssl);
}

uint8_t* nira_tls_alpn_selected(void* sslPtr, int64_t* outLen) {
	if (outLen) *outLen = 0;
	if (!sslPtr) return NULL;
	const unsigned char* data = NULL;
	unsigned int len = 0;
	SSL_get0_alpn_selected((SSL*)sslPtr, &data, &len);
	if (!data || len == 0) return NULL;
	if (outLen) *outLen = (int64_t)len;
	return (uint8_t*)data;
}

uint8_t* nira_tls_version(void* sslPtr) {
	if (!sslPtr) return (uint8_t*)"";
	return (uint8_t*)SSL_get_version((SSL*)sslPtr);
}

uint8_t* nira_tls_cipher(void* sslPtr) {
	if (!sslPtr) return (uint8_t*)"";
	return (uint8_t*)SSL_get_cipher_name((SSL*)sslPtr);
}

int32_t nira_tls_peer_verified(void* sslPtr) {
	if (!sslPtr) return 0;
	return SSL_get_verify_result((SSL*)sslPtr) == X509_V_OK ? 1 : 0;
}

/* --- Memory BIO support for transport-agnostic AsyncIO --- */

void* nira_tls_ssl_new_bio(void* ctxPtr, uint8_t* serverName, int32_t isServer) {
	if (!ctxPtr) {
		snprintf(nira_tls_err_buf, sizeof(nira_tls_err_buf), "invalid TLS context");
		return NULL;
	}
	SSL_CTX* ctx = (SSL_CTX*)ctxPtr;
	SSL* ssl = SSL_new(ctx);
	if (!ssl) {
		nira_tls_set_err_openssl("SSL_new failed");
		return NULL;
	}
	BIO* rbio = BIO_new(BIO_s_mem());
	BIO* wbio = BIO_new(BIO_s_mem());
	if (!rbio || !wbio) {
		if (rbio) BIO_free(rbio);
		if (wbio) BIO_free(wbio);
		SSL_free(ssl);
		return NULL;
	}
	SSL_set_bio(ssl, rbio, wbio);
	nira_tls_configure_sni(ssl, ctx, isServer, serverName);
	if (isServer) {
		SSL_set_accept_state(ssl);
	} else {
		SSL_set_connect_state(ssl);
	}
	return (void*)ssl;
}

int32_t nira_tls_do_handshake(void* sslPtr) {
	if (!sslPtr) return -1;
	SSL* ssl = (SSL*)sslPtr;
	int rc = SSL_do_handshake(ssl);
	if (rc == 1) return 1;
	int err = SSL_get_error(ssl, rc);
	if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) return 0;
	nira_tls_set_err_openssl("SSL_do_handshake failed");
	return -1;
}

int32_t nira_tls_bio_feed(void* sslPtr, uint8_t* data, int64_t len) {
	if (!sslPtr || !data || len <= 0) return 0;
	BIO* rbio = SSL_get_rbio((SSL*)sslPtr);
	if (!rbio) return -1;
	return (int32_t)BIO_write(rbio, data, (int)len);
}

uint8_t* nira_tls_bio_drain(void* sslPtr, int64_t* outLen) {
	if (outLen) *outLen = 0;
	if (!sslPtr) return NULL;
	BIO* wbio = SSL_get_wbio((SSL*)sslPtr);
	if (!wbio) return NULL;
	int pending = BIO_ctrl_pending(wbio);
	if (pending <= 0) return NULL;
	uint8_t* buf = (uint8_t*)malloc((size_t)pending);
	if (!buf) return NULL;
	int n = BIO_read(wbio, buf, pending);
	if (n <= 0) {
		free(buf);
		return NULL;
	}
	if (outLen) *outLen = (int64_t)n;
	return buf;
}

void nira_tls_free_buf(void* ptr) {
	free(ptr);
}

int64_t nira_tls_bio_read(void* sslPtr, uint8_t* buf, int64_t len) {
	if (!sslPtr || !buf || len <= 0) return 0;
	SSL* ssl = (SSL*)sslPtr;
	int r = SSL_read(ssl, buf, (int)len);
	if (r > 0) return (int64_t)r;
	int err = SSL_get_error(ssl, r);
	if (err == SSL_ERROR_ZERO_RETURN) return 0;
	if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) return -2;
	nira_tls_set_err_openssl("SSL_read failed");
	return -1;
}

int64_t nira_tls_bio_write(void* sslPtr, uint8_t* buf, int64_t offset, int64_t len) {
	if (!sslPtr || !buf || len <= 0) return 0;
	SSL* ssl = (SSL*)sslPtr;
	int chunk = len > 16384 ? 16384 : (int)len;
	int w = SSL_write(ssl, buf + offset, chunk);
	if (w > 0) return (int64_t)w;
	int err = SSL_get_error(ssl, w);
	if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) return -2;
	nira_tls_set_err_openssl("SSL_write failed");
	return -1;
}

int32_t nira_tls_bio_shutdown(void* sslPtr) {
	if (!sslPtr) return 0;
	return (int32_t)SSL_shutdown((SSL*)sslPtr);
}
