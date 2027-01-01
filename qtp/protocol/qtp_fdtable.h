/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_fdtable.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_FDTABLE_H_20190322__
#define __ND_QTP_FDTABLE_H_20190322__

#include "qtp_pre_build.h"
#include "nd_core/nd_core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	EQTP_FD_OBJ_TYPE_EP = 1,
	EQTP_FD_OBJ_TYPE_CH
}EQTP_FD_OBJ_TYPE;

typedef struct {
	/// @idx: 在fdtable结构中的索引
	int					idx;
	EQTP_FD_OBJ_TYPE	type;
	/// @user_data: 用户数据
	void				*user_data;
	/// @ref_count: 引用计数
	nd_atom_t			ref_count;
	int					err_code;
}qtp_fd_obj_t;

static ND_INLINE void
fd_obj_init(qtp_fd_obj_t *obj)
{
	nd_atom_init(&obj->ref_count, 1);
}
static ND_INLINE void
fd_obj_uninit(qtp_fd_obj_t *obj)
{
	nd_atom_destroy(&obj->ref_count);
}
static ND_INLINE nd_atom_val_type
fd_obj_addref(qtp_fd_obj_t *obj)
{
	return nd_atom_inc(&obj->ref_count);
}
static ND_INLINE nd_atom_val_type
fd_obj_decref(qtp_fd_obj_t *obj)
{
	return nd_atom_dec(&obj->ref_count);
}


#ifdef __QTP_USE_BMP_FDTABLE__
/// fdtable
typedef struct {
#define qtp_fdtable_lock_init(lock)			nd_spinlock_init(lock)
#define qtp_fdtable_lock_destroy(lock)		nd_spinlock_destroy(lock)
#define qtp_fdtable_lock(lock)				nd_spinlock_lock(lock)
#define qtp_fdtable_unlock(lock)			nd_spinlock_unlock(lock)
	nd_spinlock_t	lock;
	/// @bitmap: 全位图, 一个bit对应一个描述符
	nd_uint32_t		*bitmap;
	/// @pbm: 略缩位图, @bitmap的父位图, 一个bit对应一个nd_uint32_t
	nd_uint32_t		*pbm;
	/// @obj: [fd, void*] 对应表
	void			**obj;
	/// @psize: pbm bits
	int				psize;
	/// @size: 空间最大容量(obj）
	int				size;
	/// @cnt: 已使用数量
	int				cnt;
	/// @start: 下次查找起始位置
	int				start;
}qtp_fdtable_t;

#else

typedef struct qtp_fdtable_item_s{
	struct qtp_fdtable_item_s	*next;
	int							idx;
}qtp_fdtable_item_t;

typedef struct {
#define qtp_fdtable_lock_init(lock)			nd_spinlock_init(lock)
#define qtp_fdtable_lock_destroy(lock)		nd_spinlock_destroy(lock)
#define qtp_fdtable_lock(lock)				nd_spinlock_lock(lock)
#define qtp_fdtable_unlock(lock)			nd_spinlock_unlock(lock)
	nd_spinlock_t	lock;

	/// @obj: 数组
	qtp_fdtable_item_t	*objs;
	/// 
	qtp_fdtable_item_t	*free;
	/// @size: 空间最大容量(obj）
	int				size;
	/// @cnt: 已使用数量
	int				cnt;
	/// @start: 仅顺序递增
	int				top;
	int				max_size;
}qtp_fdtable_t;
#endif

int
qtp_fdtable_init(qtp_fdtable_t *t, int init_size, int max_size);

void
qtp_fdtable_destroy(qtp_fdtable_t *t);

int
qtp_fdtable_insert(qtp_fdtable_t *t, void *obj);

void*
qtp_fdtable_remove(qtp_fdtable_t *t, int fd);

void*
qtp_fdtable_find(qtp_fdtable_t *t, int fd);

void*
__qtp_fdtable_findep(qtp_fdtable_t *t, int fd, char *epid, void *ch);

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_FDTABLE_H_20190322__