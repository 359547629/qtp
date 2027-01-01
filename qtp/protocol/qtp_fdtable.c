#include "qtp_pre_build.h"
#include "qtp_fdtable.h"
#include "qtp_log.h"
#include "qtp_global.h"

#ifdef __QTP_USE_BMP_FDTABLE__

#define QTP_BYTES_PER_LONG	(sizeof(nd_uint32_t))
#define QTP_BITS_PER_LONG	(8 * QTP_BYTES_PER_LONG)
#define QTP_ULONG_MASK		(0xFFFFFFFF)

int
qtp_fdtable_init(qtp_fdtable_t *t, int init_size)
{
	int bytes, pbm_bytes;

	/// 因为我们总是以nd_uint32_t为单位进行位图的查找, 所以这里
	/// 需确保@bytes为 QTP_BYTES_PER_LONG 的倍数
	bytes = (1 + init_size / QTP_BITS_PER_LONG) * QTP_BYTES_PER_LONG;
	pbm_bytes = (1 + bytes / (QTP_BYTES_PER_LONG * QTP_BITS_PER_LONG)) * QTP_BYTES_PER_LONG;;

	t->bitmap = nd_calloc(bytes);
	if (!t->bitmap) 
		return -1;

	t->pbm = nd_calloc(pbm_bytes);
	if (!t->pbm) {
		nd_free(t->bitmap);
		return -1;
	}

	/// 更新@t->size为实际可容纳的obj数量
	t->size = bytes * 8;
	/// 更新@t->psize为@t->pbm bits
	t->psize = pbm_bytes * 8;

	t->obj = (void **)nd_calloc(t->size * sizeof(void*));
	if (!t->obj) {
		nd_free(t->bitmap);
		nd_free(t->pbm);
		return -1;
	}

	/// 0不允许使用
	t->cnt = 1;
	t->bitmap[0] = 1;
	t->start = 1;
	qtp_fdtable_lock_init(&t->lock);
	return 0;
}

void
qtp_fdtable_destroy(qtp_fdtable_t *t)
{
	if (t->bitmap) {
		nd_free(t->bitmap);
		t->bitmap = NULL;
	}
	if (t->pbm) {
		nd_free(t->pbm);
		t->pbm = NULL;
	}
	if (t->obj) {
		nd_free(t->obj);
		t->obj = NULL;
	}
	qtp_fdtable_lock_destroy(&t->lock);
}

static ND_INLINE int
__expand_table(qtp_fdtable_t *t)
{
	int size, bytes, pbm_bytes;
	nd_uint32_t *bitmap, *pbm;
	void **obj;

	/// 新的@size扩大一倍
	size = t->size + t->size;
	/// 新的@t->bitmap 字节数
	bytes = size / 8;
	/// 新的@t->pbm 字节数
	pbm_bytes = (t->psize + t->psize) / 8;

	bitmap = nd_calloc(bytes);
	pbm = nd_calloc(pbm_bytes);
	obj = (void **)nd_calloc(size * sizeof(void*));

	if (!bitmap || !pbm || !obj) {
		if (bitmap) nd_free(bitmap);
		if (pbm) nd_free(pbm);
		if (obj) nd_free(pbm);
		return -1;
	}

	memcpy(bitmap, t->bitmap, t->size / 8);
	memcpy(pbm, t->pbm, t->psize / 8);
	memcpy(obj, t->obj, t->size * sizeof(void*));

	nd_free(t->bitmap);
	nd_free(t->pbm);
	nd_free(t->obj);

	t->bitmap = bitmap;
	t->pbm = pbm;
	t->obj = obj;

	/// 更新@t->size为实际可容纳的obj数量
	t->size = size;
	/// 更新@t->psize为@t->pbm bits
	t->psize += t->psize;
	return 0;
}

int
qtp_fdtable_insert(qtp_fdtable_t *t, void *obj)
{
	int j, start, pi, pj, find_pos;
	int size = t->size / QTP_BITS_PER_LONG;
	int psize = t->psize / QTP_BITS_PER_LONG;

	qtp_fdtable_lock(&t->lock);
	/// 如果已满, 则重新分配空间
	if (t->cnt == t->size) {
		t->start = t->size;
		if (0 != __expand_table(t)) {
			qtp_fdtable_unlock(&t->lock);
			return -1;
		}
	}

	start = -1;
	/// pbm
	pi = t->start / (QTP_BITS_PER_LONG * QTP_BITS_PER_LONG);

	/// 这里查找时, 即使@psize所表示的bits总数可能大于实际@size所表示的
	/// bis总数也没关系. 因为我们在前面总是确保cnt <= t->size
	for (; pi < psize; pi++) {
		if (t->pbm[pi] != QTP_ULONG_MASK) {
			for (pj = 0; pj < QTP_BITS_PER_LONG; pj++) {
				if (!(t->pbm[pi] & ((nd_uint32_t)0x00000001 << pj))) {
					/// found				
					start = pi * QTP_BITS_PER_LONG + pj;
					break;
				}
			}
			break;
		}
	}

	if (start == -1) {
		qtp_fdtable_unlock(&t->lock);
		qtp_log(ND_LOG_LV_BUG, "[qtp_fdtable_get()]");
		nd_assert(0);
		return -1;
	}

	/// bitmap
	for (j = 0; j < QTP_BITS_PER_LONG; j++) {
		if (!(t->bitmap[start] & ((nd_uint32_t)0x00000001 << j))) {
			/// found
			find_pos = start * QTP_BITS_PER_LONG + j;
			/// 设置新的obj
			t->obj[find_pos] = obj;
			/// 标记位图该bit为1
			t->bitmap[start] |= ((nd_uint32_t)0x00000001 << j);
			if (t->bitmap[start] == QTP_ULONG_MASK) {
				/// 如果t->bitmap[i]所有bit都为1, 则设置pbm对应bit
				t->pbm[pi] |= ((nd_uint32_t)0x00000001 << pj);
				/// 更新@start
				t->start = (start + 1) * QTP_BITS_PER_LONG;
			}
			else
				t->start = find_pos + 1;

			t->cnt++;
			qtp_fdtable_unlock(&t->lock);
			return find_pos;
		}
	}
	qtp_fdtable_unlock(&t->lock);

	qtp_log(ND_LOG_LV_BUG, "[qtp_fdtable_get()] 2");
	nd_assert(0);
	return -1;
}

void*
qtp_fdtable_remove(qtp_fdtable_t *t, int fd)
{
	void* obj;
	int i, j, pi, pj, b;
	if (fd < 1) {
		nd_assert(0);
		return NULL;
	}

	obj = NULL;
	i = fd / QTP_BITS_PER_LONG;
	j = (fd % QTP_BITS_PER_LONG);
	pi = i / QTP_BITS_PER_LONG;
	pj = (i % QTP_BITS_PER_LONG);

	qtp_fdtable_lock(&t->lock);
	obj = t->obj[fd];
	t->obj[fd] = NULL;
	/// 清除对应bit
	b = (t->bitmap[i] & ((nd_uint32_t)0x00000001 << j));
	t->bitmap[i] &= ~((nd_uint32_t)0x00000001 << j);
	t->pbm[pi] &= ~((nd_uint32_t)0x00000001 << pj);
	if (t->start > fd) t->start = fd;
	if (b) t->cnt--;
	qtp_fdtable_unlock(&t->lock);

	nd_assert(b);
	return obj;
}

void*
qtp_fdtable_find(qtp_fdtable_t *t, int fd)
{
	void* obj;
	if (fd < 1) {
		nd_assert(0);
		return NULL;
	}
	qtp_fdtable_lock(&t->lock);
	obj = t->obj[fd];
	qtp_fdtable_unlock(&t->lock);
	return obj;
}

#else

int
qtp_fdtable_init(qtp_fdtable_t *t, int init_size, int max_size)
{
	if (init_size < 4) init_size = 4;

	t->max_size = max_size;
	if (t->max_size < 1)
		t->max_size = 0x7fffffff;

	if (init_size > t->max_size)
		init_size = t->max_size;

	t->size = init_size;
	
	t->objs = (qtp_fdtable_item_t *)nd_calloc(t->size * sizeof(qtp_fdtable_item_t));
	if (!t->objs) {
		return -1;
	}

	/// 0不允许使用
	t->cnt = 1;
	t->top = 1;
	t->free = NULL;
	qtp_fdtable_lock_init(&t->lock);
	return 0;
}

void
qtp_fdtable_destroy(qtp_fdtable_t *t)
{
	if (t->objs) {
		nd_free(t->objs);
		t->objs = NULL;
	}
	qtp_fdtable_lock_destroy(&t->lock);
}

static ND_INLINE int
__expand_table(qtp_fdtable_t *t)
{
	int size;
	qtp_fdtable_item_t *objs;

	if (t->size >= t->max_size / 2) {
		size = t->max_size;
	}
	else {
		/// 新的@size扩大一倍
		size = t->size + t->size;
	}

	if (size <= t->size) {
		/// 达到上限值
		return -1;
	}

	if (g_qtp_global->segment_mem_uplimit > 0) {
		nd_atom_val_type mem_size;
		nd_uint64_t old_size;
		mem_size = sizeof(qtp_fdtable_item_t) * (size - t->size);
		old_size = nd_atom_add(&g_qtp_global->curr_segment_mem, (long)mem_size);
		if (old_size + mem_size >= g_qtp_global->segment_mem_uplimit) {
			nd_atom_sub(&g_qtp_global->curr_segment_mem, (long)mem_size);
			return -1;
		}
	}

	objs = (qtp_fdtable_item_t *)nd_calloc(size * sizeof(qtp_fdtable_item_t));

	if (!objs) {
		return -1;
	}

	memcpy(objs, t->objs, t->size * sizeof(qtp_fdtable_item_t));
	nd_free(t->objs);

	t->objs = objs;
	nd_assert(t->top == t->size);
	/// 更新@t->size为实际可容纳的obj数量
	t->size = size;
	
	return 0;
}

int
qtp_fdtable_insert(qtp_fdtable_t *t, void *obj)
{
	qtp_fdtable_item_t *item;
	int idx;

	qtp_fdtable_lock(&t->lock);

	/// 1. 先从@free 查找
	if (t->free) {
		nd_assert(t->cnt < t->size);
		item = t->free;
		t->free = t->free->next;
		/// item不在@free链表, 则复用@item->next字段
		item->next = (qtp_fdtable_item_t *)obj;
		t->cnt++;
		idx = item->idx;
		qtp_fdtable_unlock(&t->lock);
		
		return idx;
	}

	/// 2. 检查是否需扩展
	if (t->cnt >= t->size) {
		nd_assert(t->top == t->size && t->cnt == t->size);
		if (0 != __expand_table(t)) {
			qtp_fdtable_unlock(&t->lock);
			nd_assert(0);
			return -1;
		}
	}

	/// 3. 顺序递增查找
	if (t->cnt < t->size && t->top < t->size) {
		item = &t->objs[t->top];
		/// @item->idx 采用惰性分配，无需扩展或者初始化时设置，效率更高
		item->idx = t->top;
		idx = item->idx;
		/// item不在@free链表, 则复用@item->next字段
		item->next = (qtp_fdtable_item_t *)obj;

		t->cnt++;
		t->top++;
		qtp_fdtable_unlock(&t->lock);
		return idx;
	}

	qtp_fdtable_unlock(&t->lock);

	nd_assert(0);
	return -1;
}

void*
qtp_fdtable_remove(qtp_fdtable_t *t, int fd)
{
	qtp_fdtable_item_t *item;
	void* obj;

	if (fd < 1 || fd >= t->size) {
		nd_assert(0);
		return NULL;
	}

	obj = NULL;

	qtp_fdtable_lock(&t->lock);
	item = &t->objs[fd];
	obj = (void *)item->next;
	/// item不在@t->objs, 则复用@item->next字段
	item->next = t->free;
	t->free = item;
	t->cnt--;
	qtp_fdtable_unlock(&t->lock);

	return obj;
}

void*
qtp_fdtable_find(qtp_fdtable_t *t, int fd)
{
	void* obj;

	if (fd < 1 || fd >= t->size) {
		nd_assert(0);
		return NULL;
	}

	qtp_fdtable_lock(&t->lock);
	obj = (void *)t->objs[fd].next;
	qtp_fdtable_unlock(&t->lock);
	return obj;
}

#include "qtp_endpoint.h"
#include "qtp_epid.h"

void*
__qtp_fdtable_findep(qtp_fdtable_t *t, int fd, char *epid, void *ch)
{
	void* obj;
	qtp_endpoint_t *ep;

	if (fd < 1 || fd >= t->size) {
		nd_assert(0);
		return NULL;
	}

	qtp_fdtable_lock(&t->lock);
	obj = (void *)t->objs[fd].next;
	if (obj && ((qtp_fd_obj_t*)obj)->type == EQTP_FD_OBJ_TYPE_EP) {
		ep = (qtp_endpoint_t*)obj;
		if (0 == qtp_epid_cmp(ep->epid, epid) && ep->ch == ch && ep->bitset.bind_ch) {
			qtp_fdtable_unlock(&t->lock);
			return obj;
		}
	}
	qtp_fdtable_unlock(&t->lock);
	return NULL;
}

#endif /// __QTP_USE_BMP_FDTABLE__