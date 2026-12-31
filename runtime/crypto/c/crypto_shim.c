#include <openssl/bio.h>
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/rsa.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__TINYC__)
#define NIRA_CRYPTO_TLS
#elif defined(_MSC_VER)
#define NIRA_CRYPTO_TLS __declspec(thread)
#else
#define NIRA_CRYPTO_TLS _Thread_local
#endif

static NIRA_CRYPTO_TLS char nira_crypto_err_buf[512];

static void nira_crypto_set_err(const char *prefix) {
	unsigned long err = ERR_get_error();
	if (err != 0) {
		char ossl[256];
		ERR_error_string_n(err, ossl, sizeof(ossl));
		snprintf(nira_crypto_err_buf, sizeof(nira_crypto_err_buf), "%s: %s", prefix, ossl);
	} else {
		snprintf(nira_crypto_err_buf, sizeof(nira_crypto_err_buf), "%s", prefix);
	}
}

uint8_t *nira_crypto_last_error(void) {
	return (uint8_t *)nira_crypto_err_buf;
}

int32_t nira_crypto_hash(
	const uint8_t *alg,
	const uint8_t *data,
	int64_t len,
	uint8_t *out,
	int64_t *out_len
) {
	if (alg == NULL || out == NULL || out_len == NULL || len < 0) {
		nira_crypto_set_err("invalid hash arguments");
		return -1;
	}
	const EVP_MD *md = EVP_get_digestbyname((const char *)alg);
	if (md == NULL) {
		nira_crypto_set_err("unknown digest algorithm");
		return -1;
	}
	unsigned int dlen = 0;
	const uint8_t *src = (data != NULL) ? data : (const uint8_t *)"";
	if (EVP_Digest(src, (size_t)len, out, &dlen, md, NULL) != 1) {
		nira_crypto_set_err("EVP_Digest failed");
		return -1;
	}
	*out_len = (int64_t)dlen;
	return 0;
}

int32_t nira_crypto_hmac(
	const uint8_t *alg,
	const uint8_t *key,
	int64_t key_len,
	const uint8_t *data,
	int64_t data_len,
	uint8_t *out,
	int64_t *out_len
) {
	if (alg == NULL || out == NULL || out_len == NULL || key_len < 0 || data_len < 0) {
		nira_crypto_set_err("invalid hmac arguments");
		return -1;
	}
	const EVP_MD *md = EVP_get_digestbyname((const char *)alg);
	if (md == NULL) {
		nira_crypto_set_err("unknown digest algorithm");
		return -1;
	}
	unsigned int dlen = 0;
	const uint8_t *k = (key != NULL) ? key : (const uint8_t *)"";
	const uint8_t *d = (data != NULL) ? data : (const uint8_t *)"";
	if (HMAC(md, k, (int)key_len, d, (size_t)data_len, out, &dlen) == NULL) {
		nira_crypto_set_err("HMAC failed");
		return -1;
	}
	*out_len = (int64_t)dlen;
	return 0;
}

static const EVP_CIPHER *nira_aes_cbc_cipher(int64_t key_len) {
	if (key_len == 16) {
		return EVP_aes_128_cbc();
	}
	if (key_len == 32) {
		return EVP_aes_256_cbc();
	}
	return NULL;
}

static const EVP_CIPHER *nira_aes_gcm_cipher(int64_t key_len) {
	if (key_len == 16) {
		return EVP_aes_128_gcm();
	}
	if (key_len == 32) {
		return EVP_aes_256_gcm();
	}
	return NULL;
}

uint8_t *nira_crypto_aes_cbc_encrypt(
	const uint8_t *key,
	int64_t key_len,
	const uint8_t *iv,
	int64_t iv_len,
	const uint8_t *plaintext,
	int64_t pt_len,
	int64_t *out_len
) {
	if (out_len == NULL || key == NULL || iv == NULL || iv_len != 16 || pt_len < 0) {
		nira_crypto_set_err("invalid AES-CBC encrypt arguments");
		return NULL;
	}
	const EVP_CIPHER *cipher = nira_aes_cbc_cipher(key_len);
	if (cipher == NULL) {
		nira_crypto_set_err("AES-CBC key must be 16 or 32 bytes");
		return NULL;
	}

	EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
	if (ctx == NULL) {
		nira_crypto_set_err("EVP_CIPHER_CTX_new failed");
		return NULL;
	}
	if (EVP_EncryptInit_ex(ctx, cipher, NULL, key, iv) != 1) {
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("EVP_EncryptInit_ex failed");
		return NULL;
	}

	uint8_t *out = (uint8_t *)malloc((size_t)pt_len + 32);
	if (out == NULL) {
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("malloc failed");
		return NULL;
	}

	int len1 = 0;
	const uint8_t *pt = (plaintext != NULL) ? plaintext : (const uint8_t *)"";
	if (pt_len > 0 && EVP_EncryptUpdate(ctx, out, &len1, pt, (int)pt_len) != 1) {
		free(out);
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("EVP_EncryptUpdate failed");
		return NULL;
	}

	int len2 = 0;
	if (EVP_EncryptFinal_ex(ctx, out + len1, &len2) != 1) {
		free(out);
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("EVP_EncryptFinal_ex failed");
		return NULL;
	}

	EVP_CIPHER_CTX_free(ctx);
	*out_len = (int64_t)(len1 + len2);
	return out;
}

uint8_t *nira_crypto_aes_cbc_decrypt(
	const uint8_t *key,
	int64_t key_len,
	const uint8_t *iv,
	int64_t iv_len,
	const uint8_t *ciphertext,
	int64_t ct_len,
	int64_t *out_len
) {
	if (out_len == NULL || key == NULL || iv == NULL || iv_len != 16 || ct_len <= 0) {
		nira_crypto_set_err("invalid AES-CBC decrypt arguments");
		return NULL;
	}
	const EVP_CIPHER *cipher = nira_aes_cbc_cipher(key_len);
	if (cipher == NULL) {
		nira_crypto_set_err("AES-CBC key must be 16 or 32 bytes");
		return NULL;
	}

	EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
	if (ctx == NULL) {
		nira_crypto_set_err("EVP_CIPHER_CTX_new failed");
		return NULL;
	}
	if (EVP_DecryptInit_ex(ctx, cipher, NULL, key, iv) != 1) {
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("EVP_DecryptInit_ex failed");
		return NULL;
	}

	uint8_t *out = (uint8_t *)malloc((size_t)ct_len + 32);
	if (out == NULL) {
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("malloc failed");
		return NULL;
	}

	int len1 = 0;
	if (EVP_DecryptUpdate(ctx, out, &len1, ciphertext, (int)ct_len) != 1) {
		free(out);
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("EVP_DecryptUpdate failed");
		return NULL;
	}

	int len2 = 0;
	if (EVP_DecryptFinal_ex(ctx, out + len1, &len2) != 1) {
		free(out);
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("AES-CBC decryption/padding failed");
		return NULL;
	}

	EVP_CIPHER_CTX_free(ctx);
	*out_len = (int64_t)(len1 + len2);
	return out;
}

uint8_t *nira_crypto_aes_gcm_encrypt(
	const uint8_t *key,
	int64_t key_len,
	const uint8_t *iv,
	int64_t iv_len,
	const uint8_t *plaintext,
	int64_t pt_len,
	const uint8_t *aad,
	int64_t aad_len,
	uint8_t *tag16,
	int64_t *out_len
) {
	if (out_len == NULL || key == NULL || iv == NULL || iv_len <= 0 || tag16 == NULL || pt_len < 0 || aad_len < 0) {
		nira_crypto_set_err("invalid AES-GCM encrypt arguments");
		return NULL;
	}
	const EVP_CIPHER *cipher = nira_aes_gcm_cipher(key_len);
	if (cipher == NULL) {
		nira_crypto_set_err("AES-GCM key must be 16 or 32 bytes");
		return NULL;
	}

	EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
	if (ctx == NULL) {
		nira_crypto_set_err("EVP_CIPHER_CTX_new failed");
		return NULL;
	}
	if (EVP_EncryptInit_ex(ctx, cipher, NULL, NULL, NULL) != 1) {
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("EVP_EncryptInit_ex failed");
		return NULL;
	}
	if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, (int)iv_len, NULL) != 1) {
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("EVP_CTRL_GCM_SET_IVLEN failed");
		return NULL;
	}
	if (EVP_EncryptInit_ex(ctx, NULL, NULL, key, iv) != 1) {
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("EVP_EncryptInit_ex key/iv failed");
		return NULL;
	}

	int tmp_len = 0;
	if (aad != NULL && aad_len > 0) {
		if (EVP_EncryptUpdate(ctx, NULL, &tmp_len, aad, (int)aad_len) != 1) {
			EVP_CIPHER_CTX_free(ctx);
			nira_crypto_set_err("AES-GCM AAD failed");
			return NULL;
		}
	}

	uint8_t *out = (uint8_t *)malloc((size_t)(pt_len > 0 ? pt_len : 1));
	if (out == NULL) {
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("malloc failed");
		return NULL;
	}

	int len1 = 0;
	if (plaintext != NULL && pt_len > 0) {
		if (EVP_EncryptUpdate(ctx, out, &len1, plaintext, (int)pt_len) != 1) {
			free(out);
			EVP_CIPHER_CTX_free(ctx);
			nira_crypto_set_err("EVP_EncryptUpdate failed");
			return NULL;
		}
	}

	int len2 = 0;
	if (EVP_EncryptFinal_ex(ctx, out + len1, &len2) != 1) {
		free(out);
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("EVP_EncryptFinal_ex failed");
		return NULL;
	}

	if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, tag16) != 1) {
		free(out);
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("EVP_CTRL_GCM_GET_TAG failed");
		return NULL;
	}

	EVP_CIPHER_CTX_free(ctx);
	*out_len = (int64_t)(len1 + len2);
	return out;
}

uint8_t *nira_crypto_aes_gcm_decrypt(
	const uint8_t *key,
	int64_t key_len,
	const uint8_t *iv,
	int64_t iv_len,
	const uint8_t *ciphertext,
	int64_t ct_len,
	const uint8_t *aad,
	int64_t aad_len,
	const uint8_t *tag16,
	int64_t tag_len,
	int64_t *out_len
) {
	if (out_len == NULL || key == NULL || iv == NULL || iv_len <= 0 || tag16 == NULL || tag_len != 16 || ct_len < 0 || aad_len < 0) {
		nira_crypto_set_err("invalid AES-GCM decrypt arguments");
		return NULL;
	}
	const EVP_CIPHER *cipher = nira_aes_gcm_cipher(key_len);
	if (cipher == NULL) {
		nira_crypto_set_err("AES-GCM key must be 16 or 32 bytes");
		return NULL;
	}

	EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
	if (ctx == NULL) {
		nira_crypto_set_err("EVP_CIPHER_CTX_new failed");
		return NULL;
	}
	if (EVP_DecryptInit_ex(ctx, cipher, NULL, NULL, NULL) != 1) {
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("EVP_DecryptInit_ex failed");
		return NULL;
	}
	if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, (int)iv_len, NULL) != 1) {
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("EVP_CTRL_GCM_SET_IVLEN failed");
		return NULL;
	}
	if (EVP_DecryptInit_ex(ctx, NULL, NULL, key, iv) != 1) {
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("EVP_DecryptInit_ex key/iv failed");
		return NULL;
	}

	int tmp_len = 0;
	if (aad != NULL && aad_len > 0) {
		if (EVP_DecryptUpdate(ctx, NULL, &tmp_len, aad, (int)aad_len) != 1) {
			EVP_CIPHER_CTX_free(ctx);
			nira_crypto_set_err("AES-GCM AAD failed");
			return NULL;
		}
	}

	uint8_t *out = (uint8_t *)malloc((size_t)(ct_len > 0 ? ct_len : 1));
	if (out == NULL) {
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("malloc failed");
		return NULL;
	}

	int len1 = 0;
	if (ciphertext != NULL && ct_len > 0) {
		if (EVP_DecryptUpdate(ctx, out, &len1, ciphertext, (int)ct_len) != 1) {
			free(out);
			EVP_CIPHER_CTX_free(ctx);
			nira_crypto_set_err("EVP_DecryptUpdate failed");
			return NULL;
		}
	}

	if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, (void *)tag16) != 1) {
		free(out);
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("EVP_CTRL_GCM_SET_TAG failed");
		return NULL;
	}

	int len2 = 0;
	if (EVP_DecryptFinal_ex(ctx, out + len1, &len2) != 1) {
		free(out);
		EVP_CIPHER_CTX_free(ctx);
		nira_crypto_set_err("AES-GCM authentication failed");
		return NULL;
	}

	EVP_CIPHER_CTX_free(ctx);
	*out_len = (int64_t)(len1 + len2);
	return out;
}

int32_t nira_crypto_pbkdf2_sha256(
	const uint8_t *pass,
	int64_t pass_len,
	const uint8_t *salt,
	int64_t salt_len,
	int32_t iterations,
	int64_t key_len,
	uint8_t *out
) {
	if (iterations <= 0 || key_len <= 0 || out == NULL || pass_len < 0 || salt_len < 0) {
		nira_crypto_set_err("invalid PBKDF2 arguments");
		return -1;
	}
	const char *p = (pass != NULL) ? (const char *)pass : "";
	const uint8_t *s = (salt != NULL) ? salt : (const uint8_t *)"";
	if (PKCS5_PBKDF2_HMAC(p, (int)pass_len, s, (int)salt_len, iterations, EVP_sha256(), (int)key_len, out) != 1) {
		nira_crypto_set_err("PKCS5_PBKDF2_HMAC failed");
		return -1;
	}
	return 0;
}

int32_t nira_crypto_random_bytes(uint8_t *out, int64_t len) {
	if (len < 0 || (len > 0 && out == NULL)) {
		nira_crypto_set_err("invalid randomBytes arguments");
		return -1;
	}
	if (len == 0) {
		return 0;
	}
	if (RAND_bytes(out, (int)len) != 1) {
		nira_crypto_set_err("RAND_bytes failed");
		return -1;
	}
	return 0;
}

int32_t nira_crypto_constant_time_equal(const uint8_t *a, const uint8_t *b, int64_t len) {
	if (len == 0) {
		return 1;
	}
	if (a == NULL || b == NULL || len < 0) {
		return 0;
	}
	return CRYPTO_memcmp(a, b, (size_t)len) == 0 ? 1 : 0;
}

void nira_crypto_free(void *ptr) {
	free(ptr);
}

static EVP_PKEY *nira_load_public_pem(const uint8_t *pem, int64_t pem_len) {
	if (pem == NULL || pem_len <= 0) {
		nira_crypto_set_err("empty public key PEM");
		return NULL;
	}
	BIO *bio = BIO_new_mem_buf(pem, (int)pem_len);
	if (bio == NULL) {
		nira_crypto_set_err("BIO_new_mem_buf failed");
		return NULL;
	}
	EVP_PKEY *pkey = PEM_read_bio_PUBKEY(bio, NULL, NULL, NULL);
	BIO_free(bio);
	if (pkey == NULL) {
		nira_crypto_set_err("failed to parse public key PEM");
	}
	return pkey;
}

static EVP_PKEY *nira_load_private_pem(const uint8_t *pem, int64_t pem_len) {
	if (pem == NULL || pem_len <= 0) {
		nira_crypto_set_err("empty private key PEM");
		return NULL;
	}
	BIO *bio = BIO_new_mem_buf(pem, (int)pem_len);
	if (bio == NULL) {
		nira_crypto_set_err("BIO_new_mem_buf failed");
		return NULL;
	}
	EVP_PKEY *pkey = PEM_read_bio_PrivateKey(bio, NULL, NULL, NULL);
	BIO_free(bio);
	if (pkey == NULL) {
		nira_crypto_set_err("failed to parse private key PEM");
	}
	return pkey;
}

static uint8_t *nira_bio_to_malloc(BIO *bio, int64_t *out_len) {
	BUF_MEM *bptr = NULL;
	BIO_get_mem_ptr(bio, &bptr);
	if (bptr == NULL || bptr->data == NULL || bptr->length == 0) {
		*out_len = 0;
		return NULL;
	}
	uint8_t *out = (uint8_t *)malloc(bptr->length);
	if (out == NULL) {
		*out_len = 0;
		return NULL;
	}
	memcpy(out, bptr->data, bptr->length);
	*out_len = (int64_t)bptr->length;
	return out;
}

int32_t nira_crypto_rsa_keygen(
	int32_t bits,
	uint8_t **out_pub_pem,
	int64_t *out_pub_len,
	uint8_t **out_priv_pem,
	int64_t *out_priv_len
) {
	if (out_pub_pem == NULL || out_pub_len == NULL || out_priv_pem == NULL || out_priv_len == NULL || bits < 1024) {
		nira_crypto_set_err("invalid RSA keygen arguments (bits must be >= 1024)");
		return -1;
	}
	*out_pub_pem = NULL;
	*out_pub_len = 0;
	*out_priv_pem = NULL;
	*out_priv_len = 0;

	EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, NULL);
	if (ctx == NULL) {
		nira_crypto_set_err("EVP_PKEY_CTX_new_id failed");
		return -1;
	}
	if (EVP_PKEY_keygen_init(ctx) <= 0 || EVP_PKEY_CTX_set_rsa_keygen_bits(ctx, bits) <= 0) {
		EVP_PKEY_CTX_free(ctx);
		nira_crypto_set_err("RSA keygen init failed");
		return -1;
	}
	EVP_PKEY *pkey = NULL;
	if (EVP_PKEY_generate(ctx, &pkey) <= 0 || pkey == NULL) {
		EVP_PKEY_CTX_free(ctx);
		nira_crypto_set_err("EVP_PKEY_generate failed");
		return -1;
	}
	EVP_PKEY_CTX_free(ctx);

	BIO *pub_bio = BIO_new(BIO_s_mem());
	BIO *priv_bio = BIO_new(BIO_s_mem());
	if (pub_bio == NULL || priv_bio == NULL) {
		if (pub_bio) BIO_free(pub_bio);
		if (priv_bio) BIO_free(priv_bio);
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("BIO_new failed");
		return -1;
	}

	if (PEM_write_bio_PUBKEY(pub_bio, pkey) != 1 ||
		PEM_write_bio_PrivateKey(priv_bio, pkey, NULL, NULL, 0, NULL, NULL) != 1) {
		BIO_free(pub_bio);
		BIO_free(priv_bio);
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("PEM_write_bio failed");
		return -1;
	}
	EVP_PKEY_free(pkey);

	*out_pub_pem = nira_bio_to_malloc(pub_bio, out_pub_len);
	*out_priv_pem = nira_bio_to_malloc(priv_bio, out_priv_len);
	BIO_free(pub_bio);
	BIO_free(priv_bio);

	if (*out_pub_pem == NULL || *out_priv_pem == NULL) {
		free(*out_pub_pem);
		free(*out_priv_pem);
		*out_pub_pem = NULL;
		*out_priv_pem = NULL;
		nira_crypto_set_err("failed to export RSA PEM");
		return -1;
	}
	return 0;
}

uint8_t *nira_crypto_rsa_encrypt(
	const uint8_t *pub_pem,
	int64_t pem_len,
	const uint8_t *plaintext,
	int64_t pt_len,
	int64_t *out_len
) {
	if (out_len == NULL || pt_len < 0) {
		nira_crypto_set_err("invalid RSA encrypt arguments");
		return NULL;
	}
	*out_len = 0;
	EVP_PKEY *pkey = nira_load_public_pem(pub_pem, pem_len);
	if (pkey == NULL) {
		return NULL;
	}
	EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new(pkey, NULL);
	if (ctx == NULL) {
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("EVP_PKEY_CTX_new failed");
		return NULL;
	}
	if (EVP_PKEY_encrypt_init(ctx) <= 0 ||
		EVP_PKEY_CTX_set_rsa_padding(ctx, RSA_PKCS1_OAEP_PADDING) <= 0 ||
		EVP_PKEY_CTX_set_rsa_oaep_md(ctx, EVP_sha256()) <= 0) {
		EVP_PKEY_CTX_free(ctx);
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("RSA OAEP encrypt init failed");
		return NULL;
	}
	const uint8_t *pt = (plaintext != NULL) ? plaintext : (const uint8_t *)"";
	size_t olen = 0;
	if (EVP_PKEY_encrypt(ctx, NULL, &olen, pt, (size_t)pt_len) <= 0) {
		EVP_PKEY_CTX_free(ctx);
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("RSA encrypt size query failed");
		return NULL;
	}
	uint8_t *out = (uint8_t *)malloc(olen);
	if (out == NULL) {
		EVP_PKEY_CTX_free(ctx);
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("malloc failed");
		return NULL;
	}
	if (EVP_PKEY_encrypt(ctx, out, &olen, pt, (size_t)pt_len) <= 0) {
		free(out);
		EVP_PKEY_CTX_free(ctx);
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("RSA encrypt failed");
		return NULL;
	}
	EVP_PKEY_CTX_free(ctx);
	EVP_PKEY_free(pkey);
	*out_len = (int64_t)olen;
	return out;
}

uint8_t *nira_crypto_rsa_decrypt(
	const uint8_t *priv_pem,
	int64_t pem_len,
	const uint8_t *ciphertext,
	int64_t ct_len,
	int64_t *out_len
) {
	if (out_len == NULL || ciphertext == NULL || ct_len <= 0) {
		nira_crypto_set_err("invalid RSA decrypt arguments");
		return NULL;
	}
	*out_len = 0;
	EVP_PKEY *pkey = nira_load_private_pem(priv_pem, pem_len);
	if (pkey == NULL) {
		return NULL;
	}
	EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new(pkey, NULL);
	if (ctx == NULL) {
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("EVP_PKEY_CTX_new failed");
		return NULL;
	}
	if (EVP_PKEY_decrypt_init(ctx) <= 0 ||
		EVP_PKEY_CTX_set_rsa_padding(ctx, RSA_PKCS1_OAEP_PADDING) <= 0 ||
		EVP_PKEY_CTX_set_rsa_oaep_md(ctx, EVP_sha256()) <= 0) {
		EVP_PKEY_CTX_free(ctx);
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("RSA OAEP decrypt init failed");
		return NULL;
	}
	size_t olen = 0;
	if (EVP_PKEY_decrypt(ctx, NULL, &olen, ciphertext, (size_t)ct_len) <= 0) {
		EVP_PKEY_CTX_free(ctx);
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("RSA decrypt size query failed");
		return NULL;
	}
	uint8_t *out = (uint8_t *)malloc(olen > 0 ? olen : 1);
	if (out == NULL) {
		EVP_PKEY_CTX_free(ctx);
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("malloc failed");
		return NULL;
	}
	if (EVP_PKEY_decrypt(ctx, out, &olen, ciphertext, (size_t)ct_len) <= 0) {
		free(out);
		EVP_PKEY_CTX_free(ctx);
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("RSA decrypt failed");
		return NULL;
	}
	EVP_PKEY_CTX_free(ctx);
	EVP_PKEY_free(pkey);
	*out_len = (int64_t)olen;
	return out;
}

uint8_t *nira_crypto_rsa_sign_sha256(
	const uint8_t *priv_pem,
	int64_t pem_len,
	const uint8_t *data,
	int64_t data_len,
	int64_t *out_len
) {
	if (out_len == NULL || data_len < 0) {
		nira_crypto_set_err("invalid RSA sign arguments");
		return NULL;
	}
	*out_len = 0;
	EVP_PKEY *pkey = nira_load_private_pem(priv_pem, pem_len);
	if (pkey == NULL) {
		return NULL;
	}
	EVP_MD_CTX *mctx = EVP_MD_CTX_new();
	if (mctx == NULL) {
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("EVP_MD_CTX_new failed");
		return NULL;
	}
	if (EVP_DigestSignInit(mctx, NULL, EVP_sha256(), NULL, pkey) != 1) {
		EVP_MD_CTX_free(mctx);
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("EVP_DigestSignInit failed");
		return NULL;
	}
	const uint8_t *src = (data != NULL) ? data : (const uint8_t *)"";
	size_t sig_len = 0;
	if (EVP_DigestSign(mctx, NULL, &sig_len, src, (size_t)data_len) != 1) {
		EVP_MD_CTX_free(mctx);
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("EVP_DigestSign size query failed");
		return NULL;
	}
	uint8_t *sig = (uint8_t *)malloc(sig_len);
	if (sig == NULL) {
		EVP_MD_CTX_free(mctx);
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("malloc failed");
		return NULL;
	}
	if (EVP_DigestSign(mctx, sig, &sig_len, src, (size_t)data_len) != 1) {
		free(sig);
		EVP_MD_CTX_free(mctx);
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("EVP_DigestSign failed");
		return NULL;
	}
	EVP_MD_CTX_free(mctx);
	EVP_PKEY_free(pkey);
	*out_len = (int64_t)sig_len;
	return sig;
}

int32_t nira_crypto_rsa_verify_sha256(
	const uint8_t *pub_pem,
	int64_t pem_len,
	const uint8_t *data,
	int64_t data_len,
	const uint8_t *sig,
	int64_t sig_len
) {
	if (data_len < 0 || sig == NULL || sig_len <= 0) {
		return 0;
	}
	EVP_PKEY *pkey = nira_load_public_pem(pub_pem, pem_len);
	if (pkey == NULL) {
		return -1;
	}
	EVP_MD_CTX *mctx = EVP_MD_CTX_new();
	if (mctx == NULL) {
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("EVP_MD_CTX_new failed");
		return -1;
	}
	if (EVP_DigestVerifyInit(mctx, NULL, EVP_sha256(), NULL, pkey) != 1) {
		EVP_MD_CTX_free(mctx);
		EVP_PKEY_free(pkey);
		nira_crypto_set_err("EVP_DigestVerifyInit failed");
		return -1;
	}
	const uint8_t *src = (data != NULL) ? data : (const uint8_t *)"";
	int rc = EVP_DigestVerify(mctx, sig, (size_t)sig_len, src, (size_t)data_len);
	EVP_MD_CTX_free(mctx);
	EVP_PKEY_free(pkey);
	if (rc == 1) {
		return 1;
	}
	if (rc == 0) {
		return 0;
	}
	nira_crypto_set_err("EVP_DigestVerify failed");
	return -1;
}

/* ---- Streaming Hasher ---- */

typedef struct NiraHasher {
	EVP_MD_CTX *ctx;
	const EVP_MD *md;
} NiraHasher;

void *nira_crypto_hasher_new(const uint8_t *alg) {
	if (alg == NULL || alg[0] == '\0') {
		nira_crypto_set_err("invalid hash algorithm");
		return NULL;
	}
	const EVP_MD *md = EVP_get_digestbyname((const char *)alg);
	if (md == NULL) {
		nira_crypto_set_err("unknown digest algorithm");
		return NULL;
	}
	NiraHasher *h = (NiraHasher *)calloc(1, sizeof(NiraHasher));
	if (h == NULL) {
		nira_crypto_set_err("malloc failed");
		return NULL;
	}
	h->ctx = EVP_MD_CTX_new();
	h->md = md;
	if (h->ctx == NULL || EVP_DigestInit_ex(h->ctx, md, NULL) != 1) {
		if (h->ctx != NULL) EVP_MD_CTX_free(h->ctx);
		free(h);
		nira_crypto_set_err("EVP_DigestInit_ex failed");
		return NULL;
	}
	return (void *)h;
}

int32_t nira_crypto_hasher_update(void *handle, const uint8_t *data, int64_t len) {
	if (handle == NULL || len < 0) {
		nira_crypto_set_err("invalid hasher update arguments");
		return -1;
	}
	if (len == 0) return 0;
	if (data == NULL) {
		nira_crypto_set_err("null data in hasher update");
		return -1;
	}
	NiraHasher *h = (NiraHasher *)handle;
	if (EVP_DigestUpdate(h->ctx, data, (size_t)len) != 1) {
		nira_crypto_set_err("EVP_DigestUpdate failed");
		return -1;
	}
	return 0;
}

int32_t nira_crypto_hasher_finalize(void *handle, uint8_t *out, int64_t *out_len) {
	if (handle == NULL || out == NULL || out_len == NULL) {
		nira_crypto_set_err("invalid hasher finalize arguments");
		return -1;
	}
	NiraHasher *h = (NiraHasher *)handle;
	unsigned int dlen = 0;
	if (EVP_DigestFinal_ex(h->ctx, out, &dlen) != 1) {
		nira_crypto_set_err("EVP_DigestFinal_ex failed");
		return -1;
	}
	*out_len = (int64_t)dlen;
	/* Re-initialize for reuse if caller resets/continues */
	EVP_DigestInit_ex(h->ctx, h->md, NULL);
	return 0;
}

int32_t nira_crypto_hasher_reset(void *handle) {
	if (handle == NULL) {
		nira_crypto_set_err("hasher is closed");
		return -1;
	}
	NiraHasher *h = (NiraHasher *)handle;
	if (EVP_DigestInit_ex(h->ctx, h->md, NULL) != 1) {
		nira_crypto_set_err("EVP_DigestInit_ex failed");
		return -1;
	}
	return 0;
}

void nira_crypto_hasher_free(void *handle) {
	if (handle == NULL) return;
	NiraHasher *h = (NiraHasher *)handle;
	if (h->ctx != NULL) EVP_MD_CTX_free(h->ctx);
	free(h);
}
