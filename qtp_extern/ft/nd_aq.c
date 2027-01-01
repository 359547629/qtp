#include "nd_aq.h"

nd_int_t 
nd_aq_init(nd_aq_t *q)
{
	nd_queue_init(&q->que.queue);
	nd_mutex_init(&q->mutex);
	nd_cond_init(&q->cdt_customer, &q->mutex);
	nd_cond_init(&q->cdt_producer, &q->mutex);
	
	q->size = 0;
	q->shut_down = 0;
	return ND_RET_OK;
}

void 
nd_aq_destroy(nd_aq_t *q)
{
	nd_aq_clear(q, 0);

	nd_cond_destroy(&q->cdt_customer);
	nd_cond_destroy(&q->cdt_producer);

	nd_mutex_destroy(&q->mutex);
}

void 
nd_aq_clear(nd_aq_t *q, int signal)
{
	nd_queue_t *tmp_q;
	nd_aq_node_t *e;

	nd_mutex_lock(&q->mutex);
	while (!nd_queue_is_empty(&q->que.queue)) {
		tmp_q = nd_queue_head(&q->que.queue);
		e = nd_queue_data(tmp_q, nd_aq_node_t, queue);
		nd_queue_remove(tmp_q);
		if (q->destroy_node)
			q->destroy_node(e);
	}
	q->size = 0;
	if (signal)
		nd_cond_signal(&q->cdt_producer);
	nd_mutex_unlock(&q->mutex);
}

void
nd_aq_shutdown(nd_aq_t *q)
{
	if (!q->shut_down) {
		q->shut_down = 1;
		nd_cond_broadcast(&q->cdt_customer);
		nd_cond_broadcast(&q->cdt_producer);
	}
}

nd_int_t
nd_aq_enqueue(nd_aq_t *q, nd_aq_node_t* node, int msec)
{
	int ret = ND_RET_OK;

	nd_mutex_lock(&q->mutex);

	if (q->high_water <= 0) {
		/// 0 : no limit
		if (q->shut_down) {
			nd_mutex_unlock(&q->mutex);
			return ND_RET_ERROR;
		}
	}
	else {
		nd_uint64_t last = nd_get_ms();
		while (q->size >= q->high_water && ret != ND_RET_ERROR && !q->shut_down) {
			if (msec == 0) {
				ret = ND_RET_AGAIN;
				break;
			}
			else if (msec == -1) {
				ret = nd_cond_time_wait(&q->cdt_producer, -1);
			}
			else {
				nd_int64_t diff = nd_tm_u64_diff(last + msec, nd_get_ms());
				if (diff <= 0) {
					ret = ND_RET_AGAIN;
					break;
				}
				ret = nd_cond_time_wait(&q->cdt_producer, diff);
			}
		}

		if (ND_RET_OK != ret || q->shut_down) {
			nd_mutex_unlock(&q->mutex);
			return q->shut_down ? ND_RET_ERROR : ret;
		}
		if (q->size >= q->high_water) {
			nd_mutex_unlock(&q->mutex);
			return ND_RET_AGAIN;
		}
	}
	
	nd_queue_insert_tail(&q->que.queue, &node->queue);
	q->size++;
	nd_cond_signal(&q->cdt_customer);
	nd_mutex_unlock(&q->mutex);

	return ND_RET_OK;
}

nd_int_t
nd_aq_dequeue(nd_aq_t *q, nd_aq_node_t** node, int msec)
{
	nd_queue_t *tmp_q;
	int ret = ND_RET_OK;
	nd_uint64_t last = nd_get_ms();

	nd_mutex_lock(&q->mutex);

	while (q->size < 1 && ret != ND_RET_ERROR && !q->shut_down) {
		if (msec == 0) {
			ret = ND_RET_AGAIN;
			break;
		}
		else if (msec == -1) {
			ret = nd_cond_time_wait(&q->cdt_customer, -1);
		}
		else {
			nd_int64_t diff = nd_tm_u64_diff(last + msec, nd_get_ms());
			if (diff <= 0) {
				ret = ND_RET_AGAIN;
				break;
			}
			ret = nd_cond_time_wait(&q->cdt_customer, diff);
		}
	}

	if (ND_RET_OK != ret || q->shut_down) {
		nd_mutex_unlock(&q->mutex);
		return q->shut_down ? ND_RET_ERROR : ret;
	}
	if (q->size < 1) {
		nd_mutex_unlock(&q->mutex);
		return ND_RET_AGAIN;
	}

	tmp_q = nd_queue_head(&q->que.queue);
	*node = nd_queue_data(tmp_q, nd_aq_node_t, queue);
	nd_queue_remove(tmp_q);
	q->size--;
	nd_cond_signal(&q->cdt_producer);
	nd_mutex_unlock(&q->mutex);

	return ND_RET_OK;
}