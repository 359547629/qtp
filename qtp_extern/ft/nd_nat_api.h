#ifndef __ND_NAT_API_H_20180627__
#define __ND_NAT_API_H_20180627__

#include "nd_ft_common_def.h"

#ifdef __cplusplus
extern "C" {
#endif

/// nat operate

typedef void*		NDNAT;
typedef void*		NDTURN;

ND_FT_API NDNAT
ndnat_create(const char *kvtext, void *user_data, void* on_event_cb);

ND_FT_API NDNAT
ndnat_create_ex(const char *kvtext, void *user_data, void* on_event_cb);

ND_FT_API void
ndnat_run(NDNAT nat);

ND_FT_API void
ndnat_put_cmd(NDNAT nat, const char *kvtext);

ND_FT_API void
ndnat_destroy(NDNAT nat);

ND_FT_API void
ndnat_stop(NDNAT nat);

ND_FT_API void
ndnat_wait(NDNAT nat);

ND_FT_API void*
ndnat_get_user_data(NDNAT nat);

ND_FT_API FT_KVLIST
ndnat_get_kvcfg(NDNAT nat);

/// turn operate
ND_FT_API NDTURN
ndnat_get_turn(NDNAT nat);

ND_FT_API void
ndnat_turn_add_ref(NDTURN turn);

ND_FT_API void
ndnat_turn_destroy(NDTURN turn);

ND_FT_API int
ndnat_turn_handle_after_recv(NDTURN turn, char *buf, int buf_len, char** new_buf, int *new_buf_len, void *qtp_ei);

ND_FT_API int
ndnat_turn_handle_before_send(NDTURN turn, char *buf, int buf_len, char **new_buf, int *new_buf_len, void *qtp_ei);

ND_FT_API void
ndnat_turn_handle_before_close(NDTURN turn, int s);

ND_FT_API void
ndnat_turn_handle_refresh(NDTURN turn, int s);

ND_FT_API void
ndnat_turn_send_close_allocation(NDTURN turn);

#ifdef __cplusplus
}
#endif

#endif /// __ND_NAT_API_H_20180627__