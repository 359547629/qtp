
#ifndef __ND_SHA1_H_20180627__
#define __ND_SHA1_H_20180627__

#include "nd_typedef.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nd_sha1_context
{
    nd_uint32_t state[5];
    nd_uint32_t count[2];
	nd_uint8_t	buffer[64];
} nd_sha1_context;


#define ND_SHA1_DIGEST_SIZE	20

void nd_sha1_init(nd_sha1_context *ctx);

void nd_sha1_update(nd_sha1_context *ctx, const nd_uint8_t *data,  const nd_size_t nbytes);

void nd_sha1_final(nd_sha1_context *ctx, nd_uint8_t digest[ND_SHA1_DIGEST_SIZE]);


#ifdef __cplusplus
}
#endif


#endif	/// __ND_SHA1_H_20180627__

