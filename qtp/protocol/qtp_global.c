#include "qtp_pre_build.h"
#include "qtp_global.h"
#include "qtp_alloc.h"
#include "qtp_log.h"
#include "qtp_endpoint.h"
#include "qtp_ins_xudp.h"

qtp_global_t *g_qtp_global = NULL;

/// ND_MUTEXT_STATIC_INIT  在win下无意义
nd_mutex_t g_init_lock = ND_MUTEXT_STATIC_INIT;

#ifdef __ND_WIN32__
volatile nd_int64_t g_init_cnt = 0;
volatile int g_init_lock_is_inited = 0;
#endif



static int
__init_pool()
{
	int i, j, chunk_cnt;
	static nd_uint32_t chunk_size[] = {
		48, 64, 128, 256, 512, 1024
	};

	if (!g_qtp_global->config.pool.enable ||
		g_qtp_global->config.pool.high_water_MB == 0)
		return 0;

	g_qtp_global->pool_param.low_water = g_qtp_global->config.pool.low_water_MB;
	g_qtp_global->pool_param.low_water *= 1024 * 1024;

	g_qtp_global->pool_param.high_water = g_qtp_global->config.pool.high_water_MB;
	g_qtp_global->pool_param.high_water *= 1024 * 1024;

	chunk_cnt = sizeof(chunk_size) / sizeof(chunk_size[0]);
	g_qtp_global->pool_param.idx = malloc(chunk_size[chunk_cnt - 1] + 1);

	for (i = 0, j = 0; i < chunk_cnt; i++) {
		for (; j <= (int)chunk_size[i]; j++) {
			g_qtp_global->pool_param.idx[j] = (nd_uint8_t)i;
		}
	}
	g_qtp_global->pool_param.idx_num = chunk_size[chunk_cnt - 1];
	g_qtp_global->pool_param.chunk_size_lst = chunk_size;
	g_qtp_global->pool_param.chunk_size_lst_num = chunk_cnt;
	g_qtp_global->pool_param.lock = 1;

	g_qtp_global->pool = nd_create_pool(&g_qtp_global->pool_param);

	return 0;
}

static void
__uninit_pool()
{
	if (!g_qtp_global->config.pool.enable ||
		g_qtp_global->config.pool.high_water_MB == 0)
		return;


	if (g_qtp_global->pool){
		nd_destroy_pool(g_qtp_global->pool);
		g_qtp_global->pool = NULL;
	}

	if (g_qtp_global->pool_param.idx) {
		free(g_qtp_global->pool_param.idx);
		g_qtp_global->pool_param.idx = NULL;
	}
}

#ifdef __ND_WIN32__
#pragma warning(disable:4996)
#endif

static void
__init_log()
{
	nd_log_info_t *log = qtp_log_get();

	log->config.level = g_qtp_global->config.log.level;
	log->config.opt = g_qtp_global->config.log.opt;
	log->config.max_len = g_qtp_global->config.log.max_file_len;
	if (log->config.max_len <= 0) {
		log->config.max_len = 10 * 1024 * 1024;
	}

	if (g_qtp_global->config.log.fn && 
		log->config.level && 
		(log->config.opt & ND_LOG_OPT_FILE)) {
		strcpy(log->config.fn, g_qtp_global->config.log.fn);
	}

	nd_log_init(log);

	qtp_log(ND_LOG_LV_PRINT, "\r\nqtp version 2.0: 20201028\r\n");
}

#ifdef __ND_WIN32__
#pragma warning(default:4996)
#endif

#if 0
static nd_uint64_t
__cal_segment_mem_uplimit(int total_mem_MB, int max_eps)
{
	nd_uint64_t m, m2;

	if (total_mem_MB < 1 || max_eps < 1)
		return -1;

	m = total_mem_MB * 1024 * 1024;
	/// ep + cc + debug + ...
	m2 = (sizeof(qtp_endpoint_t) + 1024 * 2) * (max_eps + max_eps / 4);
	if (m <= m2)
		return -1;

	return (m - m2);
}
#endif

static int
__check_config()
{
	if (g_qtp_global->config.fd_table_init_size == 0)
		g_qtp_global->config.fd_table_init_size = 1024;

#ifdef __ND_HAS_OS_IO_XMMSG
#else
	g_qtp_global->config.enable_xmmsg = 0;
#endif

	if (g_qtp_global->config.enable_xmmsg) {
		g_qtp_global->config.xmmsg_snd_size = nd_bound(g_qtp_global->config.xmmsg_snd_size, 0, ND_XMMSG_MAX_SIZE);
		g_qtp_global->config.xmmsg_rcv_size = nd_bound(g_qtp_global->config.xmmsg_rcv_size, 0, ND_XMMSG_MAX_SIZE);

		if (g_qtp_global->config.xmmsg_snd_size == 0)
			g_qtp_global->config.xmmsg_snd_size = 256;
		if (g_qtp_global->config.xmmsg_rcv_size == 0)
			g_qtp_global->config.xmmsg_rcv_size = 256;
	}

	if (g_qtp_global->config.total_mem_uplimit_MB > 0) {
		nd_uint64_t u;
		u = g_qtp_global->config.total_mem_uplimit_MB;
		u = u * 1024 * 1024;
		u -= u / 8;
		g_qtp_global->segment_mem_uplimit = u;
	}

	return 0;
}

int
__global_init(qtp_global_config_t *config, const char *kvtext)
{
#ifdef __ND_WIN32__
	WSADATA wd;
	WSAStartup(MAKEWORD(2, 2), &wd);
#endif

	g_qtp_global = (qtp_global_t*)nd_calloc(sizeof(qtp_global_t));
	if (!g_qtp_global)
		return -1;

	nd_atom_init(&g_qtp_global->ref, 1);
	nd_atom_init(&g_qtp_global->curr_segment_mem, 0);
	nd_spinlock_init(&g_qtp_global->epid_seed_lock);

	memcpy(&g_qtp_global->config, config, sizeof(qtp_global_config_t));

	if (0 != __check_config()) {
		qtp_global_uninit();
		return -1;
	}

	/// pool
	if (0 != __init_pool()) {
		qtp_global_uninit();
		return -1;
	}

	/// log
	__init_log();

	/// inslst
	nd_queue_init(&g_qtp_global->inslst.queue);
	nd_spinlock_init(&g_qtp_global->inslst.lock);

	/// @fdtable
	if (0 != qtp_fdtable_init(&g_qtp_global->fdtable,
		g_qtp_global->config.fd_table_init_size, g_qtp_global->config.fd_table_max_size)) {
		qtp_global_uninit();
		return -1;
	}

	/// ep pool
	nd_spinlock_init(&g_qtp_global->ep_pool_lock);

	/// 
	g_qtp_global->log_appcalltm = 0;

	return 0;
}

int
qtp_global_init(qtp_global_config_t *config, const char *kvtext)
{
	int r;
#ifdef __ND_WIN32__
	if (0 == InterlockedExchangeAdd64(&g_init_cnt, 1)) {
		nd_mutex_init(&g_init_lock);
		g_init_lock_is_inited = 1;
	}
	else {
		while (!g_init_lock_is_inited) {
		}
	}
#endif

	nd_mutex_lock(&g_init_lock);
	if (g_qtp_global) {
		/// 这种处理方式, 并非真正线程安全
		nd_atom_inc(&g_qtp_global->ref);
		r = 0;
	}
	else {
		r = __global_init(config, kvtext);
	}
	nd_mutex_unlock(&g_init_lock);

	return r;
}

void
__global_uninit()
{
	/// inslst
	while (!nd_queue_is_empty(&g_qtp_global->inslst.queue)) {
		nd_queue_t *q = nd_queue_head(&g_qtp_global->inslst.queue);
		qtp_ins_t *ins = nd_queue_data(q, qtp_ins_t, node_in_global);
		nd_queue_remove(q);
		ins->fp->stop(ins);
		ins->fp->wait(ins);
		ins->fp->destroy(ins);
	}
	nd_spinlock_destroy(&g_qtp_global->inslst.lock);

	/// ep pool
	g_qtp_global->ep_pool_shutdown = 1;
	while (g_qtp_global->ep_pool) {	
		struct qtp_endpoint_s *next = g_qtp_global->ep_pool->next;
		qtp_ep_destroy(g_qtp_global->ep_pool);
		g_qtp_global->ep_pool = next;
	}
	nd_spinlock_destroy(&g_qtp_global->ep_pool_lock);

	/// fdtable
	qtp_fdtable_destroy(&g_qtp_global->fdtable);

	/// log
	nd_log_uninit(&g_qtp_global->log);

	__uninit_pool();

	nd_atom_destroy(&g_qtp_global->ref);
	nd_spinlock_destroy(&g_qtp_global->epid_seed_lock);
	nd_atom_destroy(&g_qtp_global->curr_segment_mem);
	nd_free(g_qtp_global);
	g_qtp_global = NULL;

#ifdef __ND_WIN32__
	WSACleanup();
#endif
}

void
qtp_global_uninit()
{
	nd_mutex_lock(&g_init_lock);
	if (g_qtp_global && 
		1 == nd_atom_dec(&g_qtp_global->ref)) {
		__global_uninit();
	}
	nd_mutex_unlock(&g_init_lock);
}

/// qtp_ins

int 
qtp_global_bind_ins(struct qtp_ins_s *ins)
{
	nd_spinlock_lock(&g_qtp_global->inslst.lock);
	if (!ins->bitset.in_global) {
		nd_queue_insert_tail(&g_qtp_global->inslst.queue, &ins->node_in_global);
		ins->bitset.in_global = 1;
	}
	nd_spinlock_unlock(&g_qtp_global->inslst.lock);
	return 0;
}

void
qtp_global_unbind_ins(struct qtp_ins_s *ins)
{
	nd_spinlock_lock(&g_qtp_global->inslst.lock);
	if (ins->bitset.in_global) {
		nd_queue_remove(&ins->node_in_global);
		ins->bitset.in_global = 0;
	}
	nd_spinlock_unlock(&g_qtp_global->inslst.lock);
}


struct qtp_endpoint_s* qtp_global_pool_get_ep()
{
	struct qtp_endpoint_s* ep;
	ep = NULL;

	if (qtp_global_eppool_enable()) {
		nd_spinlock_lock(&g_qtp_global->ep_pool_lock);
		if (g_qtp_global->ep_pool) {
			ep = g_qtp_global->ep_pool;
			g_qtp_global->ep_pool = g_qtp_global->ep_pool->next;
			nd_assert(ep->in_pool);
			nd_assert(ep->base.ref_count.val == 1);
			ep->in_pool = 0;
			ep->next = NULL;
			nd_assert(g_qtp_global->ep_pool_cnt > 0);
			g_qtp_global->ep_pool_cnt--;
			nd_assert(ep->bitset.recycle);
		}
		nd_spinlock_unlock(&g_qtp_global->ep_pool_lock);
	}
	return ep;
}

int
qtp_global_pool_put_ep(struct qtp_endpoint_s* ep)
{
	nd_assert(ep->in_pool == 0);
	if (qtp_global_eppool_enable() && !g_qtp_global->ep_pool_shutdown) {
		nd_spinlock_lock(&g_qtp_global->ep_pool_lock);
		if (g_qtp_global->config.ep_pool_size >= 0 &&
			g_qtp_global->ep_pool_cnt >= g_qtp_global->config.ep_pool_size) {
		}
		else {
			/// 加引用计数
			nd_atom_val_type v;
			v = fd_obj_addref(&ep->base);
			nd_assert(v == 0);
			ep->in_pool = 1;
			ep->bitset.recycle = 1;
			ep->next = g_qtp_global->ep_pool;	
			g_qtp_global->ep_pool = ep;
			g_qtp_global->ep_pool_cnt++;
			nd_spinlock_unlock(&g_qtp_global->ep_pool_lock);
			return 0;
		}
		nd_spinlock_unlock(&g_qtp_global->ep_pool_lock);
	}
	return -1;
}