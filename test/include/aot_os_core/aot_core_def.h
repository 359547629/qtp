/** Copyright (c) 2013-2014
 * All rights reserved.
 * 
 * 文件名称:	aot_core_def.h 
 * 摘	 要:	全局类型定义
 * 
 * 当前版本:	1.0
 * 作	 者:	范涛涛
 * 操	 作:	新建
 * 完成日期:	2013年2月21日
 */

#ifndef __AOT_CORE_DEF_20130221_H__
#define __AOT_CORE_DEF_20130221_H__

#ifdef WIN32
#define __AOT_WIN32	(1)
#endif

#ifndef __AOT_WIN32
#define __AOT_NEED_CHARSET_CONV__
#define __AOT_USE_UTF8__		/// 当前, 非win平台都使用UTF-8编码
#endif

#if defined(__GNUC__) && ( defined(__APPLE_CPP__) || defined(__APPLE_CC__) || defined(__MACOS_CLASSIC__) ) 
#define __AOT_IOS
#endif

#ifdef __AOT_WIN32

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <WinSock2.h>
#include <errno.h>
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#pragma comment(lib, "ws2_32.lib")

#define AOT_CALL_PRO	WINAPI

typedef UINT8			aot_uint8_t;
typedef UINT16			aot_uint16_t;
typedef UINT32			aot_uint32_t;
typedef UINT64			aot_uint64_t;
typedef unsigned long   aot_ulong_t;
typedef unsigned int	aot_uint_t;
typedef INT8			aot_int8_t;
typedef INT16			aot_int16_t;
typedef INT32			aot_int32_t;
typedef INT64			aot_int64_t;
typedef long			aot_long_t;
typedef int				aot_int_t;
typedef INT_PTR			aot_int_ptr;
typedef UINT_PTR		aot_uint_ptr;
typedef LONG_PTR		aot_long_ptr;
typedef HWND			aot_wnd_t;
typedef int				aot_socklen_t;

typedef WPARAM			aot_wparam_t;
typedef LPARAM			aot_lparam_t;

typedef HANDLE AOT_HANDLE;
typedef SOCKET AOT_SOCKET;
#define AOT_INVALID_SOCKET INVALID_SOCKET

#define aot_set_last_error(x)	do{errno = x;}while(0)
#define aot_get_last_error()	errno

#define aot_get_socket_err_no()		::WSAGetLastError()
#define aot_assert			assert

//#  define EWOULDBLOCK             WSAEWOULDBLOCK
//#  define ETIMEDOUT               WSAETIMEDOUT
//#  define EINPROGRESS             WSAEINPROGRESS

#else	/// __AOT_WIN32

#define AOT_CALL_PRO	//__stdcall

#include <stdlib.h>
#include <stdio.h>
#include <sys/time.h>
#include <sys/types.h>
#include <pthread.h>
#include <semaphore.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <string.h>
#include <netdb.h>
#include <ctype.h>
#include <fcntl.h>
#include <errno.h>
#include <assert.h>
#include <signal.h>
#include <stdint.h>

typedef uint8_t				aot_uint8_t;
typedef uint16_t			aot_uint16_t;
typedef uint32_t			aot_uint32_t;
typedef uint64_t			aot_uint64_t;
typedef unsigned long   aot_ulong_t;
typedef unsigned int	aot_uint_t;
typedef int8_t			aot_int8_t;
typedef int16_t			aot_int16_t;
typedef int32_t			aot_int32_t;
typedef int64_t			aot_int64_t;
typedef long			aot_long_t;
typedef int				aot_int_t;
typedef intptr_t		aot_int_ptr;
typedef uintptr_t		aot_uint_ptr;
typedef intptr_t		aot_long_ptr;
typedef void*			aot_wnd_t;
typedef socklen_t		aot_socklen_t;

typedef aot_long_ptr	aot_wparam_t;
typedef aot_long_ptr	aot_lparam_t;

typedef int AOT_HANDLE;
typedef AOT_HANDLE AOT_SOCKET;
# define AOT_INVALID_SOCKET (-1)

#define aot_set_last_error(x)	do{errno = x;}while(0)
#define aot_get_last_error()	errno
#define aot_get_socket_err_no() errno

#define aot_assert	assert

#endif /// __AOT_WIN32

/* 其他平台 */

inline aot_uint64_t aot_gettimeofday()
{
#ifdef _WIN32
	FILETIME filetime;
	aot_uint64_t time = 0;
	GetSystemTimeAsFileTime(&filetime);

	time |= filetime.dwHighDateTime;
	time <<= 32;
	time |= filetime.dwLowDateTime;

	time /= 10;
	time -= 11644473600000000LL;
	time /= 1000;

	return time;
#else
	struct timeval tv;
	::gettimeofday(&tv, 0);
	return (tv.tv_sec * 1000000LL + tv.tv_usec)/1000;
#endif
}



/* 平台无关 */

/// ios下 arm体系要求类型转换时(如, voud* 成int* 时, 要求4字节对齐)
#if (defined(__arm__) && defined(__ARMCC_VERSION)) || defined(__AOT_IOS)
//#define AOT_PACKED __packed
inline void* __aot_memcpy(void* dst, const void* src, size_t count)
{
	void* ret = dst;
	while( count-- ) 
	{
		*(char *)dst = *(char *)src;
		dst = (char *)dst + 1;
		src = (char *)src + 1;
	}
	return ret;
}
#else
//#define AOT_PACKED
#define __aot_memcpy memcpy
#endif

/* 平台无关 */
typedef aot_int_t		aot_err_t;
typedef aot_int_t		aot_bool_t;
typedef aot_uint32_t	aot_innerid_t;
typedef aot_long_t		aot_seconds_t;
typedef aot_long_t		aot_microseconds_t;
typedef aot_long_ptr	aot_token_t;
typedef aot_uint32_t	aot_nbrnum_t;

#define aot_int2ptr(i)	((void *)(aot_int_ptr)((int)(i)))
#define aot_uint2ptr(ui)	((void *)(aot_uint_ptr)((unsigned int)(ui)))

#define aot_ptr2int(p)  ((aot_int_t)(aot_int_ptr) (p) )
#define aot_ptr2uint(p) ((aot_uint_t)(aot_uint_ptr) (p) )


#define aot_thread_volatile		volatile


#define AOT_TRUE			(1)
#define AOT_FALSE			(0)

#define AOT_ERR_OK			(0)
#define AOT_ERR_FAILED		(-1)
#define AOT_ERR_AGAIN		(-2)

#ifndef NULL
#ifdef __cplusplus
#define NULL    0
#else
#define NULL    ((void *)0)
#endif
#endif




#define aot_htons(x) htons(x)
#define aot_htonl(x) htonl(x)
#define aot_ntohs(x) ntohs(x)
#define aot_ntohl(x) ntohl(x)

typedef void (AOT_CALL_PRO *AOT_THREAD_FUN)(void*);

struct aot_time_t
{
	aot_seconds_t sec;				/// 秒
	aot_microseconds_t usec;		/// 微秒
};

struct aot_sys_time_t
{
	aot_uint64_t file_time;
	aot_uint32_t year;
	aot_uint32_t month;
	aot_uint32_t day;
	aot_uint32_t hour;
	aot_uint32_t minute;
	aot_uint32_t sec;
	aot_uint32_t usec;
};

struct aot_inet_addr_t
{
	/// host byte order
	aot_uint16_t port;
	aot_uint32_t ip;
};

#endif /// __AOT_CORE_DEF_20130221_H__