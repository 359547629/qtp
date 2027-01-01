#include "qtp_pre_build.h"
#include "qtp_log.h"
#include "qtp_global.h"

#ifdef __ND_WIN32__
#pragma warning(disable:4996)
#endif

nd_log_info_t* 
qtp_log_get()
{
	return &g_qtp_global->log;
}

#ifdef __ND_WIN32__
#pragma warning(default:4996)
#endif