/*
 * Copyright 2026 Cisco Systems, Inc.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * IEEE 802.1w internals — not part of the stpd IPC ABI.
 */

#ifndef __RSTP_PRIV_H__
#define __RSTP_PRIV_H__

#include "rstp_inc.h"

#define RSTP_UNTAGGED  0
#define RSTP_TAGGED    1

bool rstp_bridge_init(void);
void rstp_bridge_deinit(void);
RstpBridge *rstp_bridge(void);
RstpPort *rstp_port(PORT_ID port);
RstpPort *rstp_port_ensure(PORT_ID port);
void rstp_port_release(PORT_ID port);
void rstp_vlan_add(PORT_ID port, VLAN_ID vlan, int8_t tagging_mode);
void rstp_vlan_del(PORT_ID port, VLAN_ID vlan);
void rstp_refresh_vlan_mask(void);
bool rstp_vlan_present(VLAN_ID vlan);
unsigned rstp_vlan_member_count(VLAN_ID vlan);
void rstp_bridge_id_from_mac(RstpBridgeId *id, uint16_t priority, const MAC_ADDRESS *mac);
int rstp_bridge_id_cmp(const RstpBridgeId *a, const RstpBridgeId *b);
void rstp_bridge_id_str(const RstpBridgeId *id, char *buf, size_t len);
uint16_t rstp_encode_port_id(uint8_t priority, PORT_ID number);

void rstp_bpdu_tx_rstp(PORT_ID port);
void rstp_bpdu_tx_config(PORT_ID port);
void rstp_bpdu_tx_tcn(PORT_ID port);
bool rstp_bpdu_parse(const uint8_t *frame, uint32_t len, uint8_t *type, uint8_t *version,
                     uint8_t *flags, RstpPrioVector *vec, RstpTimes *times);

void rstp_engine_begin(void);
void rstp_engine_halt(void);
void rstp_engine_port_selected(PORT_ID port, bool enable);
void rstp_engine_link(PORT_ID port, bool up);
void rstp_engine_rx_frame(PORT_ID port, const uint8_t *frame, uint32_t len);
void rstp_engine_tick(void);
void rstp_engine_apply_bridge_times(uint8_t hello, uint8_t max_age, uint8_t fwd);
void rstp_engine_apply_priority(uint16_t priority);
void rstp_engine_apply_path_cost(PORT_ID port, uint32_t cost);
void rstp_engine_apply_port_priority(PORT_ID port, uint16_t priority);
void rstp_engine_apply_admin_edge(PORT_ID port, bool edge);
void rstp_engine_apply_p2p(PORT_ID port, LINK_TYPE type);
void rstp_engine_apply_root_guard(PORT_ID port, bool enable);
void rstp_engine_run(void);

void rstp_sync_instance(void);
void rstp_sync_port(PORT_ID port);
void rstp_sync_port_state(PORT_ID port, enum L2_PORT_STATE state);
void rstp_sync_del_port_state(PORT_ID port);
void rstp_sync_delete_port(PORT_ID port);
void rstp_sync_delete_instance(void);
void rstp_flush_fdb(PORT_ID port);

void rstp_debug_dump_bridge(void);
void rstp_debug_dump_port(PORT_ID port);
void rstp_debug_dump_tree(void);

#endif
