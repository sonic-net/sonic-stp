/*
 * Copyright 2026 Cisco Systems, Inc.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * APPL_DB export for RSTP instance 0. vlanmgrd owns kernel VLAN membership;
 * ASIC blocking is SAI_STP_PORT_ATTR_STATE.
 */

#include "rstp_priv.h"

/* APPL keys must be a live ifname. stp_intf_get_port_name() falls back to
 * the decimal port_id when the AVL node is gone; StpOrch then cannot
 * getPort() that key and stalls STP_PORT_STATE_TABLE. */
static char *rstp_appl_ifname(PORT_ID port)
{
    if (port == BAD_PORT_ID || !stp_intf_get_node(port))
        return NULL;
    return stp_intf_get_port_name(port);
}

static const char *rstp_state_name(RstpPort *p, enum L2_PORT_STATE st)
{
    if (p && p->root_inconsistent)
        return "ROOT-INC";
    if (st == BLOCKING)
        return "DISCARDING";
    if (st == DISABLED)
        return "DISABLED";
    if (st == LEARNING)
        return "LEARNING";
    if (st == FORWARDING)
        return "FORWARDING";
    return l2_port_state_to_string((uint8_t)st, BAD_PORT_ID);
}

void rstp_flush_fdb(PORT_ID port)
{
    char *ifname = rstp_appl_ifname(port);
    if (ifname)
        stpsync_flush_instance_port(ifname, RSTP_INSTANCE_ID);
}

void rstp_sync_port_state(PORT_ID port, enum L2_PORT_STATE state)
{
    char *ifname = rstp_appl_ifname(port);
    if (ifname)
        stpsync_update_port_state(ifname, RSTP_INSTANCE_ID, (uint8_t)state);
}

void rstp_sync_del_port_state(PORT_ID port)
{
    char *ifname = rstp_appl_ifname(port);
    if (ifname)
        stpsync_del_port_state(ifname, RSTP_INSTANCE_ID);
}

void rstp_sync_port(PORT_ID port)
{
    RstpPort *p = rstp_port(port);
    STP_RSTP_PORT_TABLE t;
    char *ifname;

    if (!p)
        return;
    ifname = rstp_appl_ifname(port);
    if (!ifname)
        return;
    memset(&t, 0, sizeof(t));
    strncpy(t.if_name, ifname, sizeof(t.if_name) - 1);
    t.port_id = (uint16_t)(p->port_id & 0x0fff);
    t.port_priority = p->port_priority;
    t.path_cost = p->path_cost;
    t.designated_cost = p->portPriority.root_path_cost;
    t.designated_port = p->portPriority.designated_port;
    t.port_role = (uint8_t)p->role;
    t.forward_transitions = p->forward_transitions;
    t.tx_bpdu = p->tx_bpdu;
    t.rx_bpdu = p->rx_bpdu;
    t.rem_time = (uint8_t)p->rcvdInfoWhile;
    strncpy(t.port_state, rstp_state_name(p, p->hw_state), sizeof(t.port_state) - 1);
    rstp_bridge_id_str(&p->portPriority.root, t.designated_root, sizeof(t.designated_root));
    rstp_bridge_id_str(&p->portPriority.designated, t.designated_bridge,
                       sizeof(t.designated_bridge));
    stpsync_update_rstp_port_info(&t);
}

void rstp_sync_delete_port(PORT_ID port)
{
    char *ifname = rstp_appl_ifname(port);
    if (!ifname)
        return;
    stpsync_del_rstp_port_info(ifname);
    stpsync_del_port_state(ifname, RSTP_INSTANCE_ID);
}

void rstp_sync_instance(void)
{
    RstpBridge *br = rstp_bridge();
    STP_RSTP_INST_TABLE t;
    uint8_t tmp[20000];

    if (!br || !br->active)
        return;
    memset(&t, 0, sizeof(t));
    rstp_bridge_id_str(&br->bridge_id, t.bridge_id, sizeof(t.bridge_id));
    rstp_bridge_id_str(&br->rootPriority.root, t.root_bridge_id, sizeof(t.root_bridge_id));
    t.root_path_cost = br->root_path_cost;
    t.root_max_age = br->rootTimes.max_age;
    t.root_hello_time = br->rootTimes.hello_time;
    t.root_forward_delay = br->rootTimes.forward_delay;
    t.tx_hold_count = br->txHoldCount;
    t.bridge_priority = br->priority;
    if (br->rootPortId != BAD_PORT_ID) {
        char *n = rstp_appl_ifname(br->rootPortId);
        if (n)
            strncpy(t.root_port, n, sizeof(t.root_port) - 1);
    }
    memset(tmp, 0, sizeof(tmp));
    vlanmask_to_string((BITMAP_T *)&br->vlan_mask, tmp, sizeof(tmp));
    strncpy(t.vlan_mask, (char *)tmp, sizeof(t.vlan_mask) - 1);
    stpsync_update_rstp_info(&t);
}

void rstp_sync_delete_instance(void)
{
    VLAN_ID v;
    RstpBridge *br = rstp_bridge();

    if (br) {
        for (v = MIN_VLAN_ID; v < MAX_VLAN_ID; v++) {
            if (VLANMASK_ISSET(&br->vlan_mask, v))
                stpsync_del_vlan_from_instance(v, RSTP_INSTANCE_ID);
        }
    }
    stpsync_del_rstp_info();
}
