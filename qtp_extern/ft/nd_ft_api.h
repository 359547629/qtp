#ifndef __ND_FT_API_H_20180525__
#define __ND_FT_API_H_20180525__

#include "nd_ft_common_def.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void*	FT_SENDER;
typedef void*	FT_RECVER;
typedef void*	FT_ACCEPTOR;


/// kvlist operate

ND_FT_API FT_KVLIST
ndft_kvlist_create();

ND_FT_API void
ndft_kvlist_destroy(FT_KVLIST hlst);

ND_FT_API const char*
ndft_kvlist_get(FT_KVLIST hlst, const char* key, const char* def);

ND_FT_API int
ndft_kvlist_set(FT_KVLIST hlst, const char* key, const char* val);

ND_FT_API FT_KVLIST
ndft_kvlist_clone(FT_KVLIST hlst);

ND_FT_API char*
ndft_kvlist_build(FT_KVLIST hlst);

ND_FT_API void
ndft_kvlist_release_buf(void *buf);

ND_FT_API int
ndft_kvlist_parser(FT_KVLIST hlst, const char* text);

/// initial/uninitial

ND_FT_API int
ndft_init();

ND_FT_API int
ndft_init2(const char* kvtext);

ND_FT_API void
ndft_uninit();

/// sender operate

ND_FT_API FT_SENDER
ndft_sender_create(const char* kvtext, void *user_data, void* on_event_cb);

ND_FT_API void
ndft_sender_destroy(FT_SENDER sender);

ND_FT_API int
ndft_sender_add_task(FT_SENDER sender, const char* kvtext);

ND_FT_API void
ndft_sender_stop(FT_SENDER sender);

ND_FT_API void
ndft_sender_wait(FT_SENDER sender);

ND_FT_API int
ndft_sender_ctrl(FT_SENDER sender, int ctrl);

ND_FT_API int
ndft_sender_setopt(FT_SENDER sender, const char* kvtext);

ND_FT_API void*
ndft_sender_get_user_data(FT_SENDER sender);

ND_FT_API FT_KVLIST
ndft_sender_get_kvcfg(FT_SENDER sender);

ND_FT_API void
ndft_sender_put_nat_cmd(FT_SENDER sender, const char* kvtext);

ND_FT_API FT_KVLIST
ndft_sender_get_nat_kvcfg(FT_SENDER sender);

/// recver operate

ND_FT_API FT_RECVER
ndft_recver_create(const char* kvtext, void *user_data, void* on_event_cb);

ND_FT_API void
ndft_recver_destroy(FT_RECVER recver);

ND_FT_API void
ndft_recver_stop(FT_RECVER recver);

ND_FT_API void
ndft_recver_wait(FT_RECVER recver);

ND_FT_API void*
ndft_recver_get_user_data(FT_RECVER recver);

ND_FT_API FT_KVLIST
ndft_recver_get_kvcfg(FT_RECVER recver);

ND_FT_API int
ndft_recver_get_listen_port(FT_RECVER recver);

ND_FT_API void
ndft_recver_put_nat_cmd(FT_RECVER recver, const char* kvtext);

ND_FT_API FT_KVLIST
ndft_recver_get_nat_kvcfg(FT_RECVER recver);

/// acceptor operate

ND_FT_API FT_ACCEPTOR
ndft_acceptor_create(const char *kvtext, void *user_data, void* on_event_cb);

ND_FT_API void
ndft_acceptor_destroy(FT_ACCEPTOR acceptor);

ND_FT_API void
ndft_acceptor_stop(FT_ACCEPTOR acceptor);

ND_FT_API void
ndft_acceptor_wait(FT_ACCEPTOR acceptor);

ND_FT_API void*
ndft_acceptor_get_user_data(FT_ACCEPTOR acceptor);

ND_FT_API FT_KVLIST
ndft_acceptor_get_kvcfg(FT_ACCEPTOR acceptor);

ND_FT_API int
ndft_acceptor_get_listen_port(FT_ACCEPTOR acceptor);



#ifdef __cplusplus
}
#endif

#endif /// __ND_FT_API_H_20180525__