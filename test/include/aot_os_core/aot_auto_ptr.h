/** Copyright (c) 2013-2014
 * All rights reserved.
 * 
 * 文件名称:	aot_auto_ptr.h 
 * 摘	 要:	智能指针
 * 
 * 当前版本:	1.0
 * 作	 者:	范涛涛
 * 操	 作:	新建
 * 完成日期:	2013年2月21日
 */

#ifndef __AOT_AUTO_PTR_20130221_H__
#define __AOT_AUTO_PTR_20130221_H__

#include "aot_core_def.h"

namespace aot{ namespace core {

template<class T>
struct aot_auto_ptr
{
	aot_auto_ptr(T* ptr) : ptr_(ptr)
	{

	}
	aot_auto_ptr(){ this->ptr_ = NULL; }
	~aot_auto_ptr(){ if( this->ptr_ ) delete this->ptr_; }
	T* operator->() { return this->ptr_; }
	T* operator*() { return this->ptr_; }
	T* get(){ return this->ptr_; }
	void reset(T* p)
	{
		if( this->ptr_ ) delete this->ptr_;
		this->ptr_ = p;
	}
	T* detach()
	{
		T* p = this->ptr_; this->ptr_ = NULL;
		return p;
	}
	T* ptr_;
};

}}

#endif /// __AOT_AUTO_PTR_20130221_H__