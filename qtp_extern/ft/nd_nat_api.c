#include "nd_nat_api.h"
#include "nd_nat.h"

/// nat operate

ND_FT_API NDNAT
ndnat_create(const char *kvtext, void *user_data, void* on_event_cb)
{
	nd_nat_t *nat = nd_nat_create(kvtext);
	if (!nat)
		return NULL;

	nat->user_data = user_data;
	nat->on_event = (NDNAT_ON_EVENT_CB)on_event_cb;
	nd_nat_run(nat);
	return nat;
}

ND_FT_API NDNAT
ndnat_create_ex(const char *kvtext, void *user_data, void* on_event_cb)
{
	nd_nat_t *nat = nd_nat_create(kvtext);
	if (!nat)
		return NULL;

	nat->user_data = user_data;
	nat->on_event = (NDNAT_ON_EVENT_CB)on_event_cb;
	return nat;
}

ND_FT_API void
ndnat_run(NDNAT nat)
{
	nd_nat_t *nd_nat = (nd_nat_t*)nat;
	if (!nd_nat)
		return;
	nd_nat_run(nat);
}


ND_FT_API void
ndnat_put_cmd(NDNAT nat, const char *kvtext)
{
	nd_nat_t *nd_nat = (nd_nat_t*)nat;
	if (!nd_nat)
		return;

	nat_put_cmd(nd_nat, kvtext);
}

ND_FT_API void
ndnat_destroy(NDNAT nat)
{
	nd_nat_t *nd_nat = (nd_nat_t*)nat;
	if (!nd_nat)
		return;

	nd_nat_destroy(nd_nat);
}

ND_FT_API void
ndnat_stop(NDNAT nat)
{
	nd_nat_t *nd_nat = (nd_nat_t*)nat;
	if (!nd_nat)
		return;

	nd_nat_stop(nd_nat);
}

ND_FT_API void
ndnat_wait(NDNAT nat)
{
	nd_nat_t *nd_nat = (nd_nat_t*)nat;
	if (!nd_nat)
		return;

	nd_nat_wait(nd_nat);
}

ND_FT_API void*
ndnat_get_user_data(NDNAT nat)
{
	nd_nat_t *nd_nat = (nd_nat_t*)nat;
	if (!nd_nat)
		return NULL;

	return nd_nat->user_data;
}

ND_FT_API FT_KVLIST
ndnat_get_kvcfg(NDNAT nat)
{
	nd_nat_t *nd_nat = (nd_nat_t*)nat;
	if (!nd_nat)
		return NULL;

	return nd_nat->kvcfg;
}

/// 

ND_FT_API NDTURN
ndnat_get_turn(NDNAT nat)
{
	nd_nat_t *nd_nat = (nd_nat_t*)nat;
	if (!nd_nat)
		return NULL;

	return nd_nat->turn;
}

ND_FT_API void
ndnat_turn_add_ref(NDTURN turn)
{
	nd_turn_t *nd_turn = (nd_turn_t*)turn;
	if (nd_turn)
		nd_turn_add_ref(nd_turn);
}

ND_FT_API void
ndnat_turn_destroy(NDTURN turn)
{
	nd_turn_t *nd_turn = (nd_turn_t*)turn;
	if (nd_turn) {
		nd_turn_destroy(nd_turn);
	}
}

ND_FT_API int
ndnat_turn_handle_after_recv(NDTURN turn, char *buf, int buf_len, char** new_buf, int *new_buf_len, void *qtp_ei)
{
	nd_turn_t *nd_turn = (nd_turn_t*)turn;
	if (!nd_turn)
		return -1;

	return nd_turn_handle_after_recv(nd_turn, buf, buf_len, new_buf, new_buf_len, qtp_ei);
}

ND_FT_API int
ndnat_turn_handle_before_send(NDTURN turn, char *buf, int buf_len, char **new_buf, int *new_buf_len, void *qtp_ei)
{
	nd_turn_t *nd_turn = (nd_turn_t*)turn;
	if (!nd_turn)
		return -1;

	return nd_turn_handle_before_send(nd_turn, buf, buf_len, new_buf, new_buf_len, qtp_ei);
}

ND_FT_API void
ndnat_turn_handle_before_close(NDTURN turn, int s)
{
	nd_turn_t *nd_turn = (nd_turn_t*)turn;
	if (!nd_turn)
		return;

	nd_turn_handle_before_close(nd_turn, s);
}

ND_FT_API void
ndnat_turn_handle_refresh(NDTURN turn, int s)
{
	nd_turn_t *nd_turn = (nd_turn_t*)turn;
	if (!nd_turn)
		return;

	nd_turn_handle_refresh(nd_turn, s);
}

ND_FT_API void
ndnat_turn_send_close_allocation(NDTURN turn)
{
	nd_turn_t *nd_turn = (nd_turn_t*)turn;
	if (!nd_turn)
		return;

	nd_turn_send_refresh_allocation(nd_turn, 0);
}