/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_log.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_LOG_H_20190322__
#define __ND_QTP_LOG_H_20190322__

#include "qtp_pre_build.h"
#include "nd_core/nd_core.h"

#ifdef __cplusplus
extern "C" {
#endif

nd_log_info_t* 
qtp_log_get();


#define qtp_log_enable(level)  nd_log_enable(qtp_log_get(), (level))

#define qtp_log(level, fmt, ...) \
	nd_log(qtp_log_get(), (level), 1, (fmt), ## __VA_ARGS__)

#define qtp_log2(level, pre_tag, fmt, ...) \
	nd_log(qtp_log_get(), (level), (pre_tag), (fmt), ## __VA_ARGS__)

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_LOG_H_20190322__