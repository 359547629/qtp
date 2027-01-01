/** Copyright (c) 2013-2014
* All rights reserved.
* 
* 文件名称:	aot_thread_mutex.h 
* 摘	 要:	线程/同步原语
* 
* 当前版本:	1.0
* 作	 者:	范涛涛
* 操	 作:	新建
* 完成日期:	2013年2月21日
*/

#ifndef __AOT_THREAD_MUTEX_20130221_H__
#define __AOT_THREAD_MUTEX_20130221_H__

#include <aot_os_core/aot_core_def.h>

namespace aot{ namespace core {

#ifdef __AOT_WIN32

class thread_mutex
{
public:
	thread_mutex(){ ::InitializeCriticalSection(&this->mutex_); }
	~thread_mutex(){ ::DeleteCriticalSection(&this->mutex_); }
public:
	void acquire(){ ::EnterCriticalSection(&this->mutex_); }
	void release(){ ::LeaveCriticalSection(&this->mutex_); }
public:
	CRITICAL_SECTION mutex_;
};

#else	/// __AOT_WIN32

class thread_mutex
{
public:
	thread_mutex(){ pthread_mutex_init (&this->mutex_, NULL);; }
	~thread_mutex(){ pthread_mutex_destroy(&this->mutex_); }
public:
	void acquire(){ pthread_mutex_lock(&this->mutex_); }
	void release(){ pthread_mutex_unlock(&this->mutex_); }
public:
	pthread_mutex_t mutex_;
};

#endif	/// __AOT_WIN32


template<class MUTEX>
class auto_lock
{
public:
	auto_lock(MUTEX& t) : lock_(t)
	{
		lock_.acquire();
	}
	~auto_lock()
	{
		lock_.release();
	}
private:
	MUTEX& lock_;
};

}}

#endif /// __AOT_THREAD_MUTEX_20130221_H__