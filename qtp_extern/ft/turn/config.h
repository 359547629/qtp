#ifndef __TURN_CONFIG_H__
#define __TURN_CONFIG_H__

#ifdef __cplusplus
extern "C" {
#endif

#ifdef WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <WinSock2.h>
#include <WS2tcpip.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

#pragma comment(lib, "ws2_32.lib")


typedef INT8	int8_t;
typedef UINT8	uint8_t;
typedef INT16	int16_t;
typedef UINT16	uint16_t;
typedef INT32 int32_t; 
typedef UINT32 uint32_t; 
typedef INT64 int64_t; 
typedef UINT64 uint64_t;  

typedef int socklen_t;
typedef int uid_t;
typedef int gid_t;

typedef int mode_t;
typedef int ssize_t;
typedef int pid_t;
#define TURN_INLINE			__inline
#else
#include <sys/time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <netdb.h>
#include <ctype.h>
#include <fcntl.h>
#include <errno.h>
#include <assert.h>
#include <sys/types.h>
#include <pwd.h>

#define TURN_INLINE		inline

#endif

#include "./../nd_md5.h"
#define TURN_MD5_DIGEST_LENGTH		(16)

#ifdef __cplusplus
}
#endif

#endif