#ifndef __ND_HMAC_SHA1_H_20180627__
#define __ND_HMAC_SHA1_H_20180627__

#include "nd_sha1.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct
{
    nd_sha1_context context;	/**< SHA1 context	    */
    nd_uint8_t	    k_opad[64];	/**< opad xor-ed with key   */
} nd_hmac_sha1_context;


void nd_hmac_sha1(const nd_uint8_t *input, unsigned input_len, const nd_uint8_t *key, unsigned key_len, nd_uint8_t digest[20]);


void nd_hmac_sha1_init(nd_hmac_sha1_context *hctx, const nd_uint8_t *key, unsigned key_len);

void nd_hmac_sha1_update(nd_hmac_sha1_context *hctx, const nd_uint8_t *input, unsigned input_len);

void nd_hmac_sha1_final(nd_hmac_sha1_context *hctx, nd_uint8_t digest[20]);


#ifdef __cplusplus
}
#endif


#endif	/// __ND_HMAC_SHA1_H_20180627__


