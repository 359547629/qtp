/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_alloc.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_ALLOC_H_20190322__
#define __ND_QTP_ALLOC_H_20190322__

#include "qtp_pre_build.h"
#include "nd_core/nd_core.h"

#ifdef __cplusplus
extern "C" {
#endif

void*
qtp_alloc(size_t size);

void*
qtp_calloc(size_t size);

void 
qtp_free(void *p);

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_ALLOC_H_20190322__