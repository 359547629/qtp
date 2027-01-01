/* $Id: hmac_sha1.c 3553 2011-05-05 06:14:19Z nanang $ */
/* 
 * Copyright (C) 2008-2011 Teluu Inc. (http://www.teluu.com)
 * Copyright (C) 2003-2008 Benny Prijono <benny@prijono.org>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA 
 */
#include "nd_hmac_sha1.h"

void nd_hmac_sha1_init(nd_hmac_sha1_context *hctx, const nd_uint8_t *key, unsigned key_len)
{
    nd_uint8_t k_ipad[64];
    nd_uint8_t tk[20];
    unsigned i;

    /* if key is longer than 64 bytes reset it to key=SHA1(key) */
    if (key_len > 64) {
        nd_sha1_context      tctx;

        nd_sha1_init(&tctx);
        nd_sha1_update(&tctx, key, key_len);
        nd_sha1_final(&tctx, tk);

        key = tk;
        key_len = 20;
    }

    /*
     * HMAC = H(K XOR opad, H(K XOR ipad, text))
     */

    /* start out by storing key in pads */
    nd_bzero( k_ipad, sizeof(k_ipad));
    nd_bzero( hctx->k_opad, sizeof(hctx->k_opad));
    memcpy( k_ipad, key, key_len);
    memcpy( hctx->k_opad, key, key_len);

    /* XOR key with ipad and opad values */
    for (i=0; i<64; i++) {
        k_ipad[i] ^= 0x36;
        hctx->k_opad[i] ^= 0x5c;
    }
    /*
     * perform inner SHA1
     */
    nd_sha1_init(&hctx->context);
    nd_sha1_update(&hctx->context, k_ipad, 64);
}

void nd_hmac_sha1_update(nd_hmac_sha1_context *hctx, const nd_uint8_t *input, unsigned input_len)
{
    nd_sha1_update(&hctx->context, input, input_len);
}

void nd_hmac_sha1_final(nd_hmac_sha1_context *hctx, nd_uint8_t digest[20])
{
    nd_sha1_final(&hctx->context, digest);

    /*
     * perform outer SHA1
     */
    nd_sha1_init(&hctx->context);
    nd_sha1_update(&hctx->context, hctx->k_opad, 64);
    nd_sha1_update(&hctx->context, digest, 20);
    nd_sha1_final(&hctx->context, digest);
}

void nd_hmac_sha1(const nd_uint8_t *input, unsigned input_len, const nd_uint8_t *key, unsigned key_len, nd_uint8_t digest[20] )
{
    nd_hmac_sha1_context ctx;

    nd_hmac_sha1_init(&ctx, key, key_len);
    nd_hmac_sha1_update(&ctx, input, input_len);
    nd_hmac_sha1_final(&ctx, digest);
}

