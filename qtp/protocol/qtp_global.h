/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_global.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_GLOBAL_20190322__
#define __ND_QTP_GLOBAL_20190322__

#include "qtp_pre_build.h"
#include "nd_core/nd_core.h"
#include "qtp_common_def.h"
#include "qtp_fdtable.h"

#ifdef __cplusplus
extern "C" {
#endif

struct qtp_endpoint_s;
struct qtp_ins_s;
struct qtp_ins_xudp_s;

typedef struct qtp_global_s
{
	qtp_global_config_t			config;

	nd_pool_t					*pool;
	nd_pool_init_param_t		pool_param;

	nd_log_info_t				log;

	/// @ins_queue: 受托管的 qtp_ins 队列
	struct {
		nd_queue_t					queue;
		nd_spinlock_t				lock;
	}inslst;

	nd_atom_t					ref;
	nd_spinlock_t				epid_seed_lock;

	nd_atom_t					curr_segment_mem;
	nd_uint64_t					segment_mem_uplimit;

	/// @fdtable: /// [fd, ep or ch] 对应表
	qtp_fdtable_t				fdtable;
	int							log_appcalltm;

	struct qtp_endpoint_s		*ep_pool;
	nd_spinlock_t				ep_pool_lock;
	volatile int				ep_pool_cnt;
	volatile int				ep_pool_shutdown;
}qtp_global_t;

#define  qtp_global_eppool_enable() (g_qtp_global->config.ep_pool_size)

extern qtp_global_t *g_qtp_global;

int
qtp_global_init(qtp_global_config_t *config, const char *kvtext);

void
qtp_global_uninit();


/// qtp_ins
int
qtp_global_bind_ins(struct qtp_ins_s *ins);

void
qtp_global_unbind_ins(struct qtp_ins_s *ins);

struct qtp_endpoint_s*
qtp_global_pool_get_ep();

int
qtp_global_pool_put_ep(struct qtp_endpoint_s* ep);


#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_GLOBAL_20190322__