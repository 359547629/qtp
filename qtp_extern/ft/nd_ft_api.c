#include "nd_ft_api.h"
#include "nd_sf.h"
#include "nd_rf.h"
#include "nd_acceptor.h"
#include "nd_kvlist.h"
#include "nd_nat_api.h"

ND_FT_API FT_KVLIST
ndft_kvlist_create()
{
	return nd_kvlist_create(0);
}

ND_FT_API void
ndft_kvlist_destroy(FT_KVLIST hlst)
{
	if (hlst)
		nd_kvlist_destroy(hlst);
}

ND_FT_API const char*
ndft_kvlist_get(FT_KVLIST hlst, const char* key, const char* def)
{
	if (!hlst)
		return def;
	return nd_kvlist_get(hlst, key, def);
}

ND_FT_API int
ndft_kvlist_set(FT_KVLIST hlst, const char* key, const char* val)
{
	if (!hlst)
		return -1;
	return nd_kvlist_set(hlst, key, val);
}

ND_FT_API FT_KVLIST
ndft_kvlist_clone(FT_KVLIST hlst)
{
	if (!hlst)
		return NULL;
	return nd_kvlist_clone(hlst, 0);
}

ND_FT_API char*
ndft_kvlist_build(FT_KVLIST hlst)
{
	if (!hlst)
		return NULL;
	else {
		nd_string_t str;
		nd_string_init(&str);
		nd_string_resize(&str, 1024);
		if (0 != nd_kvlist_build(hlst, &str)) {
			nd_string_release(&str);
			return NULL;
		}
		/// 如果build成功，则外部需负责释放该内存
		return str.data;
	}
}

ND_FT_API void
ndft_kvlist_release_buf(void *buf)
{
	if (buf)
		__nd_string_dealloc(buf);
}

ND_FT_API int
ndft_kvlist_parser(FT_KVLIST hlst, const char* text)
{
	if (!hlst || !text)
		return -1;
	return nd_kvlist_parser(hlst, text, strlen(text));
}

/// 

ND_FT_API FT_SENDER
ndft_sender_create(const char* kvtext, void *user_data, void* on_event_cb)
{
	ft_sender_t *fs = ft_sender_create(kvtext);
	if (!fs)
		return NULL;

	fs->user_data = user_data;
	fs->on_event = (FS_ON_EVENT_CB)on_event_cb;
	ft_sender_run(fs);
	return fs;
}

ND_FT_API int
ndft_init()
{
	qtp_global_config_t global_config;

	memset(&global_config, 0, sizeof(qtp_global_config_t));
	if (0 != qtpapi_env_init(&global_config, NULL))
		return -1;
	else
		return 0;
}

ND_FT_API int
ndft_init2(const char* kvtext)
{
	qtp_global_config_t global_config;
	int level, opt;
	nd_kvlist_t *kvlst;
	
	memset(&global_config, 0, sizeof(qtp_global_config_t));
	kvlst = nd_kvlist_create(0);
	nd_kvlist_parser(kvlst, kvtext, strlen(kvtext));

	level = nd_kvlist_get_u32(kvlst, "qtp_log_level", 0);
	opt = nd_kvlist_get_u32(kvlst, "qtp_log_opt", 0);
	if (level || opt) {
		const char *fn = nd_kvlist_get(kvlst, "qtp_log_fn", "");
		global_config.log.level = level;
		global_config.log.opt = opt;
		global_config.log.fn = fn;
	}
	nd_kvlist_destroy(kvlst);

	if (0 != qtpapi_env_init(&global_config, NULL))
		return -1;
	else
		return 0;
}

ND_FT_API void
ndft_uninit()
{
	qtpapi_env_uninit();
}

ND_FT_API void
ndft_sender_destroy(FT_SENDER sender)
{
	ft_sender_t *fs = (ft_sender_t*)sender;
	if (!fs)
		return;

	ft_sender_destroy(fs);
}

ND_FT_API void
ndft_sender_stop(FT_SENDER sender)
{
	ft_sender_t *fs = (ft_sender_t*)sender;
	if (!fs)
		return;

	ft_sender_stop(fs);
}

ND_FT_API void
ndft_sender_wait(FT_SENDER sender)
{
	ft_sender_t *fs = (ft_sender_t*)sender;
	if (!fs)
		return;

	ft_sender_wait(fs);
}

ND_FT_API int
ndft_sender_ctrl(FT_SENDER sender, int ctrl)
{
	ft_sender_t *fs = (ft_sender_t*)sender;
	if (!fs)
		return -1;

	switch (ctrl) {
	case FT_CTRL_PAUSE:
		fs->pause = 1;
		return 0;
	case FT_CTRL_CONTINUE:
		fs->pause = 0;
		return 0;
	default:
		return -1;
	}
}

ND_FT_API int
ndft_sender_setopt(FT_SENDER sender, const char* kvtext)
{
	ft_sender_t *fs = (ft_sender_t*)sender;
	if (!fs)
		return -1;

	return ft_sender_set_opt(fs, kvtext);
}

ND_FT_API int
ndft_sender_add_task(FT_SENDER sender, const char* kvtext)
{
	ft_sender_t *fs = (ft_sender_t*)sender;
	if (!fs)
		return -1;

	return ft_sender_add_task(sender, kvtext);
}

ND_FT_API void*
ndft_sender_get_user_data(FT_SENDER sender)
{
	ft_sender_t *fs = (ft_sender_t*)sender;
	if (!fs)
		return NULL;

	return fs->user_data;
}

ND_FT_API FT_KVLIST
ndft_sender_get_kvcfg(FT_SENDER sender)
{
	ft_sender_t *fs = (ft_sender_t*)sender;
	if (!fs)
		return NULL;

	return fs->kvcfg;
}

ND_FT_API void
ndft_sender_put_nat_cmd(FT_SENDER sender, const char* kvtext)
{
	ft_sender_t *fs = (ft_sender_t*)sender;
	if (!fs || !fs->nat_info.nat)
		return;

	ndnat_put_cmd(fs->nat_info.nat, kvtext);
}

ND_FT_API FT_KVLIST
ndft_sender_get_nat_kvcfg(FT_SENDER sender)
{
	ft_sender_t *fs = (ft_sender_t*)sender;
	if (!fs || !fs->nat_info.nat)
		return NULL;

	return ndnat_get_kvcfg(fs->nat_info.nat);
}

/// recver opreate

ND_FT_API FT_RECVER
ndft_recver_create(const char* kvtext, void *user_data, void* on_event_cb)
{
	ft_recver_t *fr = ft_recver_create(kvtext);
	if (!fr)
		return NULL;

	fr->user_data = user_data;
	fr->on_event = (FR_ON_EVENT_CB)on_event_cb;
	ft_recver_run(fr);
	return fr;
}

ND_FT_API void
ndft_recver_destroy(FT_RECVER recver)
{
	ft_recver_t *fr = (ft_recver_t*)recver;
	if (!fr)
		return;

	ft_recver_destroy(fr);
}

ND_FT_API void
ndft_recver_stop(FT_RECVER recver)
{
	ft_recver_t *fr = (ft_recver_t*)recver;
	if (!fr)
		return;

	ft_recver_stop(fr);
}

ND_FT_API void
ndft_recver_wait(FT_RECVER recver)
{
	ft_recver_t *fr = (ft_recver_t*)recver;
	if (!fr)
		return;

	ft_recver_wait(fr);
}

ND_FT_API void*
ndft_recver_get_user_data(FT_RECVER recver)
{
	ft_recver_t *fr = (ft_recver_t*)recver;
	if (!fr)
		return NULL;

	return fr->user_data;
}

ND_FT_API FT_KVLIST
ndft_recver_get_kvcfg(FT_RECVER recver)
{
	ft_recver_t *fr = (ft_recver_t*)recver;
	if (!fr)
		return NULL;

	return fr->kvcfg;
}

ND_FT_API int
ndft_recver_get_listen_port(FT_RECVER recver)
{
	ft_recver_t *fr = (ft_recver_t*)recver;
	if (!fr)
		return 0;

	return fr->listen_port;
}

ND_FT_API void
ndft_recver_put_nat_cmd(FT_RECVER recver, const char* kvtext)
{
	ft_recver_t *fr = (ft_recver_t*)recver;
	if (!fr)
		return;

	ndnat_put_cmd(fr->nat_info.nat, kvtext);
}

ND_FT_API FT_KVLIST
ndft_recver_get_nat_kvcfg(FT_RECVER recver)
{
	ft_recver_t *fr = (ft_recver_t*)recver;
	if (!fr)
		return NULL;

	return ndnat_get_kvcfg(fr->nat_info.nat);
}

/// acceptor operate

ND_FT_API FT_ACCEPTOR
ndft_acceptor_create(const char *kvtext, void *user_data, void* on_event_cb)
{
	ft_acceptor_t *fa = ft_acceptor_create(kvtext);
	if (!fa)
		return NULL;

	fa->user_data = user_data;
	fa->on_event = (FT_ACCEPTOR_ON_EVENT_CB)on_event_cb;
	ft_acceptor_run(fa);
	return fa;
}

ND_FT_API void
ndft_acceptor_destroy(FT_ACCEPTOR acceptor)
{
	ft_acceptor_t *fa = (ft_acceptor_t*)acceptor;
	if (!fa)
		return;

	ft_acceptor_destroy(fa);
}

ND_FT_API void
ndft_acceptor_stop(FT_ACCEPTOR acceptor)
{
	ft_acceptor_t *fa = (ft_acceptor_t*)acceptor;
	if (!fa)
		return;

	ft_acceptor_stop(fa);
}

ND_FT_API void
ndft_acceptor_wait(FT_ACCEPTOR acceptor)
{
	ft_acceptor_t *fa = (ft_acceptor_t*)acceptor;
	if (!fa)
		return;

	ft_acceptor_wait(fa);
}

ND_FT_API void*
ndft_acceptor_get_user_data(FT_ACCEPTOR acceptor)
{
	ft_acceptor_t *fa = (ft_acceptor_t*)acceptor;
	if (!fa)
		return NULL;

	return fa->user_data;
}

ND_FT_API FT_KVLIST
ndft_acceptor_get_kvcfg(FT_ACCEPTOR acceptor)
{
	ft_acceptor_t *fa = (ft_acceptor_t*)acceptor;
	if (!fa)
		return NULL;

	return fa->kvcfg;
}

ND_FT_API int
ndft_acceptor_get_listen_port(FT_ACCEPTOR acceptor)
{
	ft_acceptor_t *fa = (ft_acceptor_t*)acceptor;
	if (!fa)
		return 0;

	return fa->listen_port;
}


