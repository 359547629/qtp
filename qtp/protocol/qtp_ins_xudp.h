/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_ins_xudp.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_INS_XUDP_20190322__
#define __ND_QTP_INS_XUDP_20190322__

#include "qtp_pre_build.h"
#include "nd_core/nd_core.h"
#include "qtp_common_def.h"
#include "qtp_ins.h"

/// for UDP or RUDP

#ifdef __cplusplus
extern "C" {
#endif

typedef struct qtp_ins_xudp_s
{
	/// @base: 公共数据部分, 必须声明为首个成员
	qtp_ins_t					base;
}qtp_ins_xudp_t;


qtp_ins_xudp_t*
qtp_ins_xudp_create(qtp_ins_config_t *cfg);

void
qtp_ins_xudp_destroy(void *iqtp_ins);

int
qtp_ins_xudp_start(void *iqtp_ins);

void
qtp_ins_xudp_stop(void *iqtp_ins);

void
qtp_ins_xudp_wait(void *iqtp_ins);



#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_INS_XUDP_20190322__