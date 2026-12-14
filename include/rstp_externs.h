/*
 * Copyright 2026 Cisco Systems, Inc.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Frozen ABI used by stp_mgr.c / stp_pkt.c / stp_timer.c / stp_intf.c.
 */

#ifndef __RSTP_EXTERNS_H__
#define __RSTP_EXTERNS_H__

extern bool rstpmgr_init(void);
extern void rstpmgr_deinit(void);
extern void rstpmgr_process_bridge_config_msg(void *msg);
extern void rstpmgr_process_port_config_msg(void *msg);
extern void rstpmgr_delete_control_port(PORT_ID port);
extern void rstpmgr_process_vlan_mem_config_msg(void *msg);
extern bool rstpmgr_process_rx_bpdu(VLAN_ID vlan_id, PORT_ID port_number,
                                    void *bufptr, UINT32 size);
extern void rstpmgr_timer_tick(void);
extern void rstpmgr_port_event(PORT_ID port_number, bool up);
extern bool rstpmgr_is_bpdu_rcvd_on_bpdu_guard_enabled_port(PORT_ID port_id);
extern void rstpmgr_reset_bpdu_guard_active(PORT_ID port_id);
extern void rstpdbg_process_ctl_msg(void *msg);

#endif /* __RSTP_EXTERNS_H__ */
