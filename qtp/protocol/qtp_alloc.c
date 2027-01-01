#include "qtp_pre_build.h"
#include "qtp_alloc.h"
#include "qtp_global.h"

void*
qtp_alloc(size_t size)
{
	if (g_qtp_global->pool)
		return nd_pool_alloc(g_qtp_global->pool, size);
	else 
		return nd_alloc(size);
}

void*
qtp_calloc(size_t size)
{
	if (g_qtp_global->pool)
		return nd_pool_calloc(g_qtp_global->pool, size);
	else
		return nd_calloc(size);
}

void 
qtp_free(void *p)
{
	if (g_qtp_global->pool)
		nd_pool_free(g_qtp_global->pool, p);
	else
		nd_free(p);
}
