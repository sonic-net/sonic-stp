/*
 * Copyright 2026 Cisco Systems, Inc.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * stpctl dump helpers for RSTP.
 */

#include "rstp_priv.h"

static const char *rstp_role_name(enum rstp_role r)
{
    switch (r) {
    case RSTP_ROLE_ALTERNATE: return "ALTERNATE";
    case RSTP_ROLE_ROOT: return "ROOT";
    case RSTP_ROLE_DESIGNATED: return "DESIGNATED";
    case RSTP_ROLE_BACKUP: return "BACKUP";
    case RSTP_ROLE_DISABLED: return "DISABLED";
    default: return "UNKNOWN";
    }
}

void rstp_debug_dump_bridge(void)
{
    RstpBridge *br = rstp_bridge();
    char bid[32], rid[32], vm[512];
    char *root_if;

    if (!br) {
        STP_DUMP("RSTP bridge not allocated\n");
        return;
    }
    rstp_bridge_id_str(&br->bridge_id, bid, sizeof(bid));
    rstp_bridge_id_str(&br->rootPriority.root, rid, sizeof(rid));
    memset(vm, 0, sizeof(vm));
    vlanmask_to_string((BITMAP_T *)&br->vlan_mask, (uint8_t *)vm, sizeof(vm));
    root_if = (br->rootPortId == BAD_PORT_ID) ? NULL : stp_intf_get_port_name(br->rootPortId);
    STP_DUMP("RSTP instance 0 active=%u forceVersion=%u\n", br->active, br->forceVersion);
    STP_DUMP("bridge %s priority %u\n", bid, br->priority);
    STP_DUMP("root %s cost %u port %s\n", rid, br->root_path_cost,
             root_if ? root_if : "none");
    STP_DUMP("times hello=%u max_age=%u fwd=%u\n",
             br->rootTimes.hello_time, br->rootTimes.max_age, br->rootTimes.forward_delay);
    STP_DUMP("vlans %s\n", vm);
}

void rstp_debug_dump_port(PORT_ID port)
{
    RstpPort *p = rstp_port(port);
    char dr[32], db[32];
    char *ifname;

    if (!p) {
        STP_DUMP("RSTP port %u not present\n", port);
        return;
    }
    ifname = stp_intf_get_port_name(port);
    rstp_bridge_id_str(&p->portPriority.root, dr, sizeof(dr));
    rstp_bridge_id_str(&p->portPriority.designated, db, sizeof(db));
    STP_DUMP("RSTP %s (%u) role=%s state=%s enabled=%u edge=%u p2p=%u\n",
             ifname ? ifname : "unknown", port, rstp_role_name(p->role),
             p->forwarding ? "FORWARDING" : (p->learning ? "LEARNING" : "DISCARDING"),
             p->portEnabled, p->operEdge, p->operPointToPoint);
    STP_DUMP("port_id=0x%04x cost=%u tx=%u rx=%u\n", p->port_id, p->path_cost,
             p->tx_bpdu, p->rx_bpdu);
    STP_DUMP("root %s desig %s dport 0x%04x\n", dr, db, p->portPriority.designated_port);
}

void rstp_debug_dump_tree(void)
{
    RstpBridge *br = rstp_bridge();
    PORT_ID p;

    rstp_debug_dump_bridge();
    if (!br)
        return;
    for (p = port_mask_get_first_port(br->control_mask);
         p != BAD_PORT_ID;
         p = port_mask_get_next_port(br->control_mask, p))
        rstp_debug_dump_port(p);
}

void rstpdbg_process_ctl_msg(void *msg)
{
    STP_CTL_MSG *pmsg = (STP_CTL_MSG *)msg;
    PORT_ID port;

    if (!pmsg)
        return;
    switch (pmsg->cmd_type) {
    case STP_CTL_DUMP_GLOBAL:
    case STP_CTL_DUMP_ALL:
        STP_DUMP_START;
        rstp_debug_dump_tree();
        STP_DUMP_STOP;
        break;
    case STP_CTL_DUMP_INTF:
        port = stp_intf_get_port_id_by_name(pmsg->intf_name);
        STP_DUMP_START;
        rstp_debug_dump_port(port);
        STP_DUMP_STOP;
        break;
    case STP_CTL_CLEAR_ALL:
    case STP_CTL_CLEAR_INTF: {
        RstpBridge *br = rstp_bridge();
        PORT_ID i;
        if (!br)
            break;
        if (pmsg->cmd_type == STP_CTL_CLEAR_INTF) {
            RstpPort *rp = rstp_port(stp_intf_get_port_id_by_name(pmsg->intf_name));
            if (rp)
                rp->tx_bpdu = rp->rx_bpdu = rp->rx_rstp = rp->rx_config = rp->rx_tcn = 0;
        } else {
            for (i = 0; i < g_max_stp_port; i++) {
                RstpPort *rp = rstp_port(i);
                if (rp)
                    rp->tx_bpdu = rp->rx_bpdu = rp->rx_rstp = rp->rx_config = rp->rx_tcn = 0;
            }
        }
        break;
    }
    case STP_CTL_SET_DBG:
        debugGlobal.rstp.enabled = pmsg->dbg.enabled;
        debugGlobal.rstp.verbose = pmsg->dbg.verbose;
        debugGlobal.rstp.bpdu_rx = pmsg->dbg.bpdu_rx;
        debugGlobal.rstp.bpdu_tx = pmsg->dbg.bpdu_tx;
        debugGlobal.rstp.event = pmsg->dbg.event;
        break;
    case STP_CTL_SET_LOG_LVL:
        STP_LOG_SET_LEVEL(pmsg->level);
        break;
    default:
        break;
    }
}
