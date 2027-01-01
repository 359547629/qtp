/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_epid.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_GUID_20190322__
#define __ND_QTP_GUID_20190322__

#include "qtp_pre_build.h"
#include "nd_core/nd_core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define QTP_EPID_LEN				16

int
qtp_epid_gen(char *epid);

void
qtp_epid_tostr(const char *epid, char *buf);

static ND_INLINE int
qtp_epid_is_valid(char *epid)
{
#if 1
	return !(*((nd_uint32_t*)epid) == 0 &&
		*((nd_uint32_t*)(epid + 4)) == 0 &&
		*((nd_uint32_t*)(epid + 8)) == 0 &&
		*((nd_uint32_t*)(epid + 12)) == 0);
#else
	/// 某些OS上需要8字节对齐
	return !(*((nd_uint64_t*)epid) == 0 &&
		*((nd_uint64_t*)(epid + 8)) == 0);
#endif
}

static ND_INLINE nd_uint_t
qtp_epid_hash(char *epid)
{
	nd_uint64_t hash;
	int i;
	hash = 0;
	for (i = 0; i < QTP_EPID_LEN; i++) {
		hash = hash * 31 + nd_to_lower(epid[i]);
	}

	return (hash & 0x7FFFFFFF);
}

static ND_INLINE int
qtp_epid_cmp(char *epid1, char *epid2)
{
#if 1
	return memcmp(epid1, epid2, QTP_EPID_LEN);
#else
	/// 某些OS上需要8字节对齐
	nd_int64_t v = (nd_int64_t)(*((nd_uint64_t*)epid1) - *((nd_uint64_t*)epid2));
	nd_int64_t v2;
	if (v) return v > 0 ? 1 : -1;
	v2 = (nd_int64_t)(*((nd_uint64_t*)(epid1 + 8)) - *((nd_uint64_t*)(epid2 + 8)));
	if (v2) return v2 > 0 ? 1 : -1;
	return 0;
#endif
}

static ND_INLINE void
qtp_epid_cpy(char *dest, char *src)
{
#if 0
	memcpy(dest, src, QTP_EPID_LEN);
#else
	*((nd_uint64_t*)dest) = *((nd_uint64_t*)src);
	*((nd_uint64_t*)(dest + 8)) = *((nd_uint64_t*)(src + 8));
#endif
}

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_GUID_20190322__