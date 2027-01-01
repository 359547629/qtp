/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_pre_build.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_PREBUILD_H_20190322__
#define __ND_QTP_PREBUILD_H_20190322__

#ifdef __cplusplus
extern "C" {
#endif
#include "nd_core/nd_typedef.h"
#define QTP_HAS_FEC

/// qevent模式发送时，不再copy，直接进行引用计数，因此这里必须始终打开宏定义
#define QTP_PACKET_HAS_MT_REF
#define QTP_PACKET_HAS_WR_LOCKED

/// #define		__QTP_TEST_TXRX_BUFLST_BUG__
/// #define		__QTP_TEST_TIMER_BUG__

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_PREBUILD_H_20190322__