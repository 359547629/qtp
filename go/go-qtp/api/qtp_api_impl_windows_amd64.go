package api

/*
#cgo CFLAGS: -I ../qtp/include
#cgo LDFLAGS: -L ../qtp/lib -lqtp -lopenfec -lm -lws2_32 -lole32 -lwinmm
#include "qtp_common_def.h"
#include "qtp_api.h"
#include <stdlib.h>
#include <memory.h>

// 便于cgo获取sizeof(void*)
typedef void* POINTER;
*/
import "C"

import (
	"fmt"
	"reflect"
	"unsafe"
)

type qtpApiStruct struct {
}

type qtpAddrStruct struct {
	addr C.qtp_addr_t
}

type qtpInsStruct struct {
	ins C.QTP_INS
}

type qtpXpollStruct struct {
	xpoll C.QTP_XPOLL
}

type qtpXpollEventStruct struct {
	event C.qtp_xpoll_event_t
}

type qtpXpollEventListStrcut struct {
	capacity int
	len      int
	evlst    *C.qtp_xpoll_event_t
}

var handle *qtpApiStruct = nil

// CreateQtpXpollEventList创建xpoll事件容器
//
// capacity为最大容量
func CreateQtpXpollEventList(capacity int) (QtpXpollEventList, error) {
	qlst := new(qtpXpollEventListStrcut)
	qlst.capacity = capacity
	qlst.len = 0
	qlst.evlst = (*C.qtp_xpoll_event_t)(C.malloc(C.ulonglong(capacity) * C.sizeof_qtp_xpoll_event_t))
	return qlst, nil
}

// CreateQtpApi返回go-qtp api的句柄
//
// 多次调用只会创建一个句柄
//
// 非线程安全, 初次创建时请勿多个线程同时调用
func CreateQtpApi() QtpApi {
	if handle != nil {
		return handle
	}

	handle = new(qtpApiStruct)
	return handle
}

func (qtpApi *qtpApiStruct) EnvInit(config QtpGlobalConfig) error {
	var globalConfig C.qtp_global_config_t
	C.memset(unsafe.Pointer(&globalConfig), 0, C.ulonglong(C.sizeof_qtp_global_config_t))
	globalConfig.log.level = C.int(config.Log.Level)
	globalConfig.log.opt = C.int(config.Log.Opt)
	globalConfig.log.fn = C.CString(config.Log.Fn)
	globalConfig.log.max_file_len = C.int(config.Log.MaxFileLen)
	globalConfig.fd_table_init_size = C.int(config.FdTableInitSize)
	if config.Pool.Enable {
		globalConfig.pool.enable = 1
	}
	globalConfig.pool.low_water_MB = C.int(config.Pool.LowWaterMB)
	globalConfig.pool.high_water_MB = C.int(config.Pool.HighWaterMB)

	if C.qtpapi_env_init(&globalConfig, (*C.char)(C.NULL)) != 0 {
		return fmt.Errorf("qtpapi_env_init error")
	}
	return nil
}

func (qtpApi *qtpApiStruct) EnvUninit() {
	C.qtpapi_env_uninit()
}

func (qtpApi *qtpApiStruct) MakeIpaddr(ip string, port int, useIpv6 bool) (QtpAddr, error) {
	qtpAddr := new(qtpAddrStruct)
	ipv6 := 0
	if useIpv6 {
		ipv6 = 1
	}

	if C.qtpapi_make_ipaddr(&qtpAddr.addr, C.CString(ip), C.int(port), C.int(ipv6)) != 0 {
		return nil, fmt.Errorf("invalid address")
	}
	return qtpAddr, nil
}

func (qtpApi *qtpApiStruct) MakeEpid() string {
	var id *C.char = (*C.char)(C.malloc(16))
	defer C.free(unsafe.Pointer(id))
	C.qtpapi_make_epid(id)
	return C.GoStringN(id, 16)
}

func (qtpApi *qtpApiStruct) InsCreate(cfg QtpInsConfig) (QtpIns, error) {
	var insConfig C.qtp_ins_config_t
	C.memset(unsafe.Pointer(&insConfig), 0, C.ulonglong(C.sizeof_qtp_ins_config_t))
	insConfig.protocol = C.EQTP_PROTOCOL(cfg.Protocol)
	insConfig.tq_size = C.int(cfg.TqSize)
	insConfig.evld_model = C.EQTP_EVLD_MODEL(cfg.EvldModel)
	insConfig.cycle_rd_cnt = C.int(cfg.CycleRdCnt)
	insConfig.cycle_wr_cnt = C.int(cfg.CycleWrCnt)
	insConfig.cycle_rd_limited_us = C.int(cfg.CycleRdLimitedUS)
	insConfig.cycle_wr_limited_us = C.int(cfg.CycleWrLimitedUS)
	insConfig.cycle_tq_limited_us = C.int(cfg.CycleTqLimitedUS)
	if cfg.Bind {
		insConfig.bind = 1
	}
	if cfg.NotRealtimeWakeup {
		insConfig.not_realtime_wakeup = 1
	}
	if cfg.Debug {
		insConfig.debug = 1
	}
	qins := new(qtpInsStruct)
	qins.ins = C.qtpapi_ins_create(&insConfig)
	if unsafe.Pointer(qins.ins) == C.QTP_ERR_HANDLE {
		return nil, fmt.Errorf("qtpapi_ins_create error")
	}
	return qins, nil
}

func (qtpApi *qtpApiStruct) InsStop(hins QtpIns) {
	if qins, ok := hins.(*qtpInsStruct); ok {
		C.qtpapi_ins_stop(qins.ins)
	}
}

func (qtpApi *qtpApiStruct) InsWait(hins QtpIns) {
	if qins, ok := hins.(*qtpInsStruct); ok {
		C.qtpapi_ins_wait(qins.ins)
	}
}

func (qtpApi *qtpApiStruct) InsDestroy(hins QtpIns) {
	if qins, ok := hins.(*qtpInsStruct); ok {
		C.qtpapi_ins_destroy(qins.ins)
	}
}

func (qtpApi *qtpApiStruct) ChCreate(hins QtpIns, chType EQtpChType, localAddr QtpAddr, param *QtpChParam) (QtpFd, error) {
	if hins == nil {
		return QtpErrFd, fmt.Errorf("invalid hins")
	}

	if qins, ok := hins.(*qtpInsStruct); ok {
		var qLocalAddr *C.qtp_addr_t
		if localAddr != nil {
			if qAddr, ok := localAddr.(*qtpAddrStruct); ok {
				qLocalAddr = &qAddr.addr
			} else {
				return QtpErrFd, fmt.Errorf("invalid localAddr")
			}
		}

		var qChParam *C.qtp_ch_param_t
		if param != nil {
			qChParam = (*C.qtp_ch_param_t)(C.malloc(C.sizeof_qtp_ch_param_t))
			C.memset(unsafe.Pointer(qChParam), 0, C.ulonglong(C.sizeof_qtp_ch_param_t))
			defer C.free(unsafe.Pointer(qChParam))

			qChParam.os_socket = C.int(param.OsSocket)
			if param.UseIpv6 {
				qChParam.ipv6 = 1
			}
			qChParam.qe_wrq_highwater = C.int(param.QeWrqHighwater)
			qChParam.qe_rdq_highwater = C.int(param.QeRdqHighwater)
		}

		var channel C.QTP_FD = C.qtpapi_ch_create(qins.ins, C.EQTP_CH_TYPE(chType), qLocalAddr, qChParam)
		if channel == C.QTP_ERR_FD {
			return QtpErrFd, fmt.Errorf("qtpapi_ch_create error")
		}
		return QtpFd(channel), nil
	} else {
		return QtpErrFd, fmt.Errorf("invalid hins")
	}
}

func (qtpApi *qtpApiStruct) ChShutDown(chFd QtpFd) {
	C.qtpapi_ch_shutdown(C.QTP_FD(chFd))
}

func (qtpApi *qtpApiStruct) ChClose(chFd QtpFd) {
	C.qtpapi_ch_close(C.QTP_FD(chFd))
}

func (qtpApi *qtpApiStruct) ChSetOpt(chFd QtpFd, optName EQtpChOptName, optVal interface{}) error {
	if optVal == nil {
		return fmt.Errorf("invalid optVal")
	}
	v := reflect.ValueOf(optVal)
	switch v.Kind() {
	case reflect.Int:
		val := v.Interface().(int)
		if C.qtpapi_ch_setopt(C.QTP_FD(chFd), C.int(optName), unsafe.Pointer(&val), C.sizeof_int) != 0 {
			return fmt.Errorf("qtpapi_ch_setopt error")
		}
	case reflect.UnsafePointer:
		if C.qtpapi_ch_setopt(C.QTP_FD(chFd), C.int(optName), v.Interface().(unsafe.Pointer), C.sizeof_POINTER) != 0 {
			return fmt.Errorf("qtpapi_ch_setopt error")
		}
	default:
		return fmt.Errorf("invalid optVal type")
	}
	return nil
}

func (qtpApi *qtpApiStruct) ChGetOpt(chFd QtpFd, optName EQtpChOptName, optVal interface{}) error {
	if optVal == nil {
		return fmt.Errorf("invalid optVal")
	}

	v := reflect.ValueOf(optVal)
	switch v.Kind() {
	case reflect.Ptr:
		switch v.Elem().Kind() {
		case reflect.Int:
			var val C.int
			optLen := C.int(C.sizeof_int)
			if C.qtpapi_ch_getopt(C.QTP_FD(chFd), C.int(optName), unsafe.Pointer(&val), &optLen) != 0 {
				return fmt.Errorf("qtpapi_ch_getopt error")
			}
			*(v.Interface().(*int)) = int(val)
		default:
			return fmt.Errorf("invalid optVal type")
		}
	case reflect.UnsafePointer:
		optLen := C.int(C.sizeof_POINTER)
		if C.qtpapi_ch_getopt(C.QTP_FD(chFd), C.int(optName), v.Interface().(unsafe.Pointer), &optLen) != 0 {
			return fmt.Errorf("qtpapi_ch_getopt error")
		}
	}

	return nil
}

func (qtpApi *qtpApiStruct) EpCreate(chFd QtpFd, epid string, param *QtpEpParam) (QtpFd, error) {
	var qEpid *C.char
	if len(epid) == 0 {
		qEpid = (*C.char)(C.NULL)
	} else {
		qEpid = C.CString(epid)
	}

	var qEpParam *C.qtp_ep_param_t
	if param != nil {
		qEpParam = (*C.qtp_ep_param_t)(C.malloc(C.sizeof_qtp_ep_param_t))
		C.memset(unsafe.Pointer(qEpParam), 0, C.ulonglong(C.sizeof_qtp_ep_param_t))
		defer C.free(unsafe.Pointer(qEpParam))

		qEpParam.cc_mode.mode = C.EQTP_CC_MODE(param.CCMode.Mode)
		qEpParam.cc_mode.fixrate_snd_inter_us = C.int(param.CCMode.FixrateSndInterUS)
		qEpParam.cc_mode.bbr2_mode = C.int(param.CCMode.BBR2Mode)
	}

	ep := C.qtpapi_ep_create(C.QTP_FD(chFd), qEpid, qEpParam)
	if ep == C.QTP_ERR_FD {
		return QtpErrFd, fmt.Errorf("qtpapi_ep_create error")
	}
	return QtpFd(ep), nil
}

func (qtpApi *qtpApiStruct) EpListen(epFd QtpFd) error {
	if C.qtpapi_ep_listen(C.QTP_FD(epFd)) != 0 {
		return fmt.Errorf("qtpapi_ep_listen error")
	}
	return nil
}

func (qtpApi *qtpApiStruct) EpAccept(epFd QtpFd, msec int) (QtpFd, error) {
	var newEpFd C.QTP_FD
	ret := C.qtpapi_ep_accept(C.QTP_FD(epFd), &newEpFd, C.int(msec))
	if ret == -1 {
		return QtpErrFd, fmt.Errorf("qtpapi_ep_accept error")
	} else if ret == -2 {
		return QtpErrFd, TimeoutError
	}

	return QtpFd(newEpFd), nil
}

func (qtpApi *qtpApiStruct) EpConnect(epFd QtpFd, addr QtpAddr, msec int) error {
	if addr == nil {
		return fmt.Errorf("invalid addr")
	}

	if qAddr, ok := addr.(*qtpAddrStruct); ok {
		ret := int(C.qtpapi_ep_connect(C.QTP_FD(epFd), &qAddr.addr, C.int(msec)))
		if ret == -1 {
			return fmt.Errorf("qtpapi_ep_connect error")
		} else if ret == -2 {
			return TimeoutError
		}
	} else {
		return fmt.Errorf("invalid addr")
	}

	return nil
}

func (qtpApi *qtpApiStruct) EpSend(epFd QtpFd, buf []byte, len int, msec int, flag int) (int, error) {
	if len <= 0 {
		return 0, fmt.Errorf("len should be > 0")
	}

	ret := int(C.qtpapi_ep_send(C.QTP_FD(epFd), unsafe.Pointer(&buf[0]), C.int(len), C.int(msec), C.int(flag)))
	if ret == -1 {
		return 0, fmt.Errorf("qtpapi_ep_send error")
	} else if ret == -2 {
		return 0, TimeoutError
	}

	return ret, nil
}

func (qtpApi *qtpApiStruct) EpRecv(epFd QtpFd, buf []byte, len int, msec int, flag int) (int, error) {
	if len <= 0 {
		return 0, fmt.Errorf("len should be > 0")
	}

	ret := int(C.qtpapi_ep_recv(C.QTP_FD(epFd), unsafe.Pointer(&buf[0]), C.int(len), C.int(msec), C.int(flag)))
	if ret == -1 {
		return 0, fmt.Errorf("qtpapi_ep_recv error")
	} else if ret == -2 {
		return 0, TimeoutError
	}

	return ret, nil
}

func (qtpApi *qtpApiStruct) EpShutDown(epFd QtpFd) {
	C.qtpapi_ep_shutdown(C.QTP_FD(epFd), 0)
}

func (qtpApi *qtpApiStruct) EpClose(epFd QtpFd) {
	C.qtpapi_ep_close(C.QTP_FD(epFd))
}

func (qtpApi *qtpApiStruct) EpSetOpt(epFd QtpFd, optName EQtpEpOptName, optVal interface{}) error {
	if optVal == nil {
		return fmt.Errorf("invalid optVal")
	}
	v := reflect.ValueOf(optVal)
	switch v.Kind() {
	case reflect.Int:
		val := v.Interface().(int)
		if C.qtpapi_ep_setopt(C.QTP_FD(epFd), C.int(optName), unsafe.Pointer(&val), C.sizeof_int) != 0 {
			return fmt.Errorf("qtpapi_ep_setopt error")
		}
	case reflect.UnsafePointer:
		if C.qtpapi_ep_setopt(C.QTP_FD(epFd), C.int(optName), v.Interface().(unsafe.Pointer), C.sizeof_POINTER) != 0 {
			return fmt.Errorf("qtpapi_ep_setopt error")
		}
	case reflect.Struct:
		if optName == EQtpEpOptNameCCMode {
			ccMode := v.Interface().(QtpOptCCMode)
			var ccm C.qtp_opt_ccmode_t
			ccm.mode = C.EQTP_CC_MODE(ccMode.Mode)
			ccm.fixrate_snd_inter_us = C.int(ccMode.FixrateSndInterUS)
			ccm.bbr2_mode = C.int(ccMode.BBR2Mode)
			if C.qtpapi_ep_setopt(C.QTP_FD(epFd), C.int(optName), unsafe.Pointer(&ccm), C.sizeof_qtp_opt_ccmode_t) != 0 {
				return fmt.Errorf("qtpapi_ep_setopt error")
			}
		} else {
			return fmt.Errorf("optval should be ")
		}
	default:
		return fmt.Errorf("invalid optVal type")
	}

	return nil
}

func (qtpApi *qtpApiStruct) EpGetOpt(epFd QtpFd, optName EQtpEpOptName, optVal interface{}) error {
	if optVal == nil {
		return fmt.Errorf("invalid optVal")
	}

	v := reflect.ValueOf(optVal)
	switch v.Kind() {
	case reflect.Ptr:
		switch v.Elem().Kind() {
		case reflect.Int:
			var val C.int
			optLen := C.int(C.sizeof_int)
			if C.qtpapi_ep_getopt(C.QTP_FD(epFd), C.int(optName), unsafe.Pointer(&val), &optLen) != 0 {
				return fmt.Errorf("qtpapi_ep_getopt error")
			}
			*(v.Interface().(*int)) = int(val)
		case reflect.Uint64:
			var val C.ulonglong
			optLen := C.int(C.sizeof_ulonglong)
			if C.qtpapi_ep_getopt(C.QTP_FD(epFd), C.int(optName), unsafe.Pointer(&val), &optLen) != 0 {
				return fmt.Errorf("qtpapi_ep_getopt error")
			}
			*(v.Interface().(*uint64)) = uint64(val)
		default:
			return fmt.Errorf("invalid optVal type")
		}
	case reflect.UnsafePointer:
		optLen := C.int(C.sizeof_POINTER)
		if C.qtpapi_ep_getopt(C.QTP_FD(epFd), C.int(optName), v.Interface().(unsafe.Pointer), &optLen) != 0 {
			return fmt.Errorf("qtpapi_ep_getopt error")
		}
	}

	return nil
}

func (qtpApi *qtpApiStruct) XpollCreate(flag EQtpXpollFlag) (QtpXpoll, error) {
	qXpoll := new(qtpXpollStruct)
	qXpoll.xpoll = C.qtpapi_xpoll_create(C.int(flag))
	if unsafe.Pointer(qXpoll) == C.QTP_ERR_HANDLE {
		return nil, fmt.Errorf("qtpapi_xpoll_create error")
	}
	return qXpoll, nil
}

func (qtpApi *qtpApiStruct) XpollClose(xpoll QtpXpoll) {
	if qXpoll, ok := xpoll.(*qtpXpollStruct); ok {
		C.qtpapi_xpoll_close(qXpoll.xpoll)
	}
}

func (qtpApi *qtpApiStruct) XpollBindEp(xpoll QtpXpoll, epFd QtpFd) error {
	if qXpoll, ok := xpoll.(*qtpXpollStruct); ok {
		if C.qtpapi_xpoll_bind_ep(qXpoll.xpoll, C.QTP_FD(epFd)) != 0 {
			return fmt.Errorf("qtpapi_xpoll_bind_ep error")
		}
	} else {
		return fmt.Errorf("invalid xpoll")
	}
	return nil
}

func (qtpApi *qtpApiStruct) XpollUnbindEp(xpoll QtpXpoll, epFd QtpFd) {
	if qXpoll, ok := xpoll.(*qtpXpollStruct); ok {
		C.qtpapi_xpoll_unbind_ep(qXpoll.xpoll, C.QTP_FD(epFd))
	}
}

func (qtpApi *qtpApiStruct) XpollAddEvent(xpoll QtpXpoll, epFd QtpFd, event int, userData unsafe.Pointer) error {
	if qXpoll, ok := xpoll.(*qtpXpollStruct); ok {
		if C.qtpapi_xpoll_add_event(qXpoll.xpoll, C.QTP_FD(epFd), C.int(event), userData) != 0 {
			return fmt.Errorf("qtpapi_xpoll_add_event error")
		}
	} else {
		return fmt.Errorf("invalid xpoll")
	}
	return nil
}

func (qtpApi *qtpApiStruct) XpollDelEvent(xpoll QtpXpoll, epFd QtpFd, event int) {
	if qXpoll, ok := xpoll.(*qtpXpollStruct); ok {
		C.qtpapi_xpoll_del_event(qXpoll.xpoll, C.QTP_FD(epFd), C.int(event))
	}
}

func (qtpApi *qtpApiStruct) XpollWait(xpoll QtpXpoll, evlst QtpXpollEventList, msec int) (int, error) {
	if evlst == nil {
		return 0, fmt.Errorf("invalid evlst")
	}

	if qXpoll, ok := xpoll.(*qtpXpollStruct); ok {
		if qEvlst, ok := evlst.(*qtpXpollEventListStrcut); ok {
			ret := C.qtpapi_xpoll_wait(qXpoll.xpoll, qEvlst.evlst, C.int(qEvlst.capacity), C.int(msec))
			if ret == -1 {
				qEvlst.len = 0
				return 0, fmt.Errorf("qtpapi_xpoll_wait error")
			} else if ret == -2 {
				qEvlst.len = 0
				return 0, TimeoutError
			}

			qEvlst.len = int(ret)
			return int(ret), nil
		} else {
			return 0, fmt.Errorf("invalid evlst")
		}
	} else {
		return 0, fmt.Errorf("invalid xpoll")
	}
}

func (qtpApi *qtpApiStruct) XpollWakeup(xpoll QtpXpoll) {
	if qXpoll, ok := xpoll.(*qtpXpollStruct); ok {
		C.qtpapi_xpoll_wakeup(qXpoll.xpoll)
	}
}

func (ev *qtpXpollEventStruct) EpFd() QtpFd {
	return QtpFd(ev.event.ep_fd)
}

func (ev *qtpXpollEventStruct) SigEvent() int {
	return int(ev.event.sig_event)
}

func (ev *qtpXpollEventStruct) UserData() unsafe.Pointer {
	return unsafe.Pointer(ev.event.udata)
}

func (list *qtpXpollEventListStrcut) Capacity() int {
	return list.capacity
}

func (list *qtpXpollEventListStrcut) Len() int {
	return list.len
}

func (list *qtpXpollEventListStrcut) IndexOf(i int) QtpXpollEvent {
	qEvent := new(qtpXpollEventStruct)
	qEvent.event = *(*C.qtp_xpoll_event_t)(unsafe.Pointer(uintptr(unsafe.Pointer(list.evlst)) +
		uintptr(i*C.sizeof_qtp_xpoll_event_t)))
	return qEvent
}

func (list *qtpXpollEventListStrcut) Destroy() {
	C.free(unsafe.Pointer(list.evlst))
}
