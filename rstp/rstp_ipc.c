/*
 * Copyright 2026 Cisco Systems, Inc.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * stpd IPC handlers for dedicated RSTP mode (frozen ABI).
 */

#include "rstp_priv.h"

bool rstpmgr_init(void)
{
    if (g_max_stp_port == 0)
        return true;
    if (g_rstp.bridge)
        return true;
    if (!rstp_bridge_init()) {
        STP_LOG_ERR("RSTP bridge allocation failed");
        return false;
    }
    memset(&debugGlobal.rstp, 0, sizeof(debugGlobal.rstp));
    debugGlobal.rstp.all_ports = true;
    debugGlobal.rstp.all_instance = true;
    bmp_alloc(&debugGlobal.rstp.port_mask, g_max_stp_port);
    bmp_alloc(&debugGlobal.rstp.instance_mask, 1);
    return true;
}

void rstpmgr_deinit(void)
{
    rstp_engine_halt();
    rstp_bridge_deinit();
}

static void rstp_map_vlan_instance(VLAN_ID vlan, bool add)
{
    if (add)
        stpsync_add_vlan_to_instance(vlan, RSTP_INSTANCE_ID);
    else if (rstp_vlan_member_count(vlan) == 0)
        stpsync_del_vlan_from_instance(vlan, RSTP_INSTANCE_ID);
}

static void rstp_bind_port_vlans(PORT_ID port)
{
    RstpPort *p = rstp_port(port);
    VLAN_ID v;

    if (!p)
        return;
    for (v = MIN_VLAN_ID; v < MAX_VLAN_ID; v++) {
        if (!VLANMASK_ISSET(&p->vlans, v))
            continue;
        rstp_map_vlan_instance(v, true);
    }
    rstp_refresh_vlan_mask();
}

/* Drop every VLAN on the port from instance 0 (port STP disable / delete). */
static void rstp_unbind_port_vlans(PORT_ID port)
{
    RstpPort *p = rstp_port(port);
    VLAN_ID v;

    if (!p)
        return;
    for (v = MIN_VLAN_ID; v < MAX_VLAN_ID; v++) {
        if (!VLANMASK_ISSET(&p->vlans, v))
            continue;
        rstp_vlan_del(port, v);
        rstp_map_vlan_instance(v, false);
    }
    rstp_refresh_vlan_mask();
}

void rstpmgr_process_bridge_config_msg(void *msg)
{
    STP_BRIDGE_CONFIG_MSG *pmsg = (STP_BRIDGE_CONFIG_MSG *)msg;

    if (!pmsg)
        return;

    if (pmsg->opcode == STP_DEL_COMMAND) {
        stp_global.enable = false;
        stp_global.proto_mode = L2_NONE;
        rstp_engine_halt();
        stp_intf_reset_port_params();
        return;
    }

    if (pmsg->base_mac_addr[0] | pmsg->base_mac_addr[1] | pmsg->base_mac_addr[2] |
        pmsg->base_mac_addr[3] | pmsg->base_mac_addr[4] | pmsg->base_mac_addr[5]) {
        memcpy(g_stp_base_mac, pmsg->base_mac_addr, L2_ETH_ADD_LEN);
        g_stp_base_mac_addr._ulong =
            ((uint32_t)pmsg->base_mac_addr[0] << 24) |
            ((uint32_t)pmsg->base_mac_addr[1] << 16) |
            ((uint32_t)pmsg->base_mac_addr[2] << 8) |
            pmsg->base_mac_addr[3];
        g_stp_base_mac_addr._ushort =
            ((uint16_t)pmsg->base_mac_addr[4] << 8) | pmsg->base_mac_addr[5];
    }

    stp_global.enable = true;
    stp_global.proto_mode = L2_RSTP;
    rstp_engine_apply_bridge_times(pmsg->hello_time, pmsg->max_age, pmsg->forward_delay);
    if (pmsg->priority < 0)
        rstp_engine_apply_priority(RSTP_DEFAULT_PRIORITY);
    else
        rstp_engine_apply_priority((uint16_t)pmsg->priority);
    rstp_engine_begin();
}

static void rstp_apply_port_vlans(PORT_ID port, STP_PORT_CONFIG_MSG *pmsg, bool participate)
{
    int i;

    for (i = 0; i < pmsg->count; i++) {
        VLAN_ID vid = (VLAN_ID)pmsg->vlan_list[i].vlan_id;
        int8_t mode = pmsg->vlan_list[i].mode;

        if (participate) {
            rstp_vlan_add(port, vid, mode);
            rstp_map_vlan_instance(vid, true);
        } else {
            rstp_vlan_del(port, vid);
            rstp_map_vlan_instance(vid, false);
        }
    }
}

void rstpmgr_delete_control_port(PORT_ID port)
{
    if (!STP_IS_PROTOCOL_ENABLED(L2_RSTP))
        return;
    if (!rstp_port(port))
        return;
    rstp_unbind_port_vlans(port);
    rstp_engine_port_selected(port, false);
    rstp_port_release(port);
    rstp_sync_instance();
}

void rstpmgr_process_port_config_msg(void *msg)
{
    STP_PORT_CONFIG_MSG *pmsg = (STP_PORT_CONFIG_MSG *)msg;
    PORT_ID port;
    RstpPort *rp;
    bool participate;

    if (!pmsg || !STP_IS_PROTOCOL_ENABLED(L2_RSTP))
        return;
    port = stp_intf_get_port_id_by_name(pmsg->intf_name);
    if (port == BAD_PORT_ID) {
        /* Last-member cleanup already released the PO ID. Preconfig on DEL
         * would allocate another that netlink delete never frees. */
        if (pmsg->opcode == STP_DEL_COMMAND) {
            stpsync_del_rstp_port_info(pmsg->intf_name);
            stpsync_del_port_state(pmsg->intf_name, RSTP_INSTANCE_ID);
            return;
        }
        if (!STP_IS_PO_PORT(pmsg->intf_name))
            return;
        port = stp_intf_handle_po_preconfig(pmsg->intf_name);
        if (port == BAD_PORT_ID)
            return;
    }

    if (pmsg->opcode == STP_DEL_COMMAND) {
        rstpmgr_delete_control_port(port);
        return;
    }

    participate = pmsg->enabled ? true : false;
    rp = rstp_port_ensure(port);
    if (!rp)
        return;

    if (pmsg->root_guard)
        set_mask_bit(g_stp_root_protect_mask, port);
    else
        clear_mask_bit(g_stp_root_protect_mask, port);
    rstp_engine_apply_root_guard(port, pmsg->root_guard != 0);

    if (pmsg->bpdu_guard)
        set_mask_bit(g_stp_protect_mask, port);
    else
        clear_mask_bit(g_stp_protect_mask, port);
    if (pmsg->bpdu_guard_do_disable)
        set_mask_bit(g_stp_protect_do_disable_mask, port);
    else
        clear_mask_bit(g_stp_protect_do_disable_mask, port);

    rstp_engine_apply_admin_edge(port, pmsg->edge != 0);
    rstp_engine_apply_p2p(port, pmsg->link_type);
    /* 0 means the STP_PORT path_cost leaf is unset. The helper maps that to
     * stp_intf_get_path_cost(); skip it and a later SET leaves a stale cost. */
    rstp_engine_apply_path_cost(port,
                                pmsg->path_cost > 0 ? (uint32_t)pmsg->path_cost : 0);
    /* stpmgrd sends priority -1 when STP_PORT has no priority leaf. 0 is a
     * valid IEEE port priority; do not treat it as unset. */
    if (pmsg->priority < 0)
        rstp_engine_apply_port_priority(port, RSTP_DEFAULT_PORT_PRIORITY);
    else
        rstp_engine_apply_port_priority(port, (uint16_t)pmsg->priority);

    if (participate) {
        rstp_apply_port_vlans(port, pmsg, true);
        rstp_engine_port_selected(port, true);
        rstp_bind_port_vlans(port);
        rstp_sync_port(port);
        /* Engine publishes APPL state only on change; seed it here. */
        rp = rstp_port(port);
        if (rp && !vlanmask_is_clear(&rp->vlans))
            rstp_sync_port_state(port, rp->hw_state);
    } else {
        rstpmgr_delete_control_port(port);
    }
}

void rstpmgr_process_vlan_mem_config_msg(void *msg)
{
    STP_VLAN_MEM_CONFIG_MSG *pmsg = (STP_VLAN_MEM_CONFIG_MSG *)msg;
    PORT_ID port;
    VLAN_ID vid;
    bool add;
    RstpBridge *br;

    if (!pmsg || !STP_IS_PROTOCOL_ENABLED(L2_RSTP))
        return;
    port = stp_intf_get_port_id_by_name(pmsg->intf_name);
    if (port == BAD_PORT_ID) {
        if (pmsg->opcode != STP_SET_COMMAND || !STP_IS_PO_PORT(pmsg->intf_name))
            return;
        port = stp_intf_handle_po_preconfig(pmsg->intf_name);
        if (port == BAD_PORT_ID)
            return;
    }
    vid = (VLAN_ID)pmsg->vlan_id;
    add = (pmsg->opcode == STP_SET_COMMAND);
    br = rstp_bridge();

    if (add) {
        RstpPort *p = rstp_port_ensure(port);
        bool first = p && vlanmask_is_clear(&p->vlans);

        rstp_vlan_add(port, vid, pmsg->mode);
        /* Do not map the VLAN into instance 0 while STP is off on this port. */
        if (pmsg->enabled && br && is_member(br->control_mask, port)) {
            rstp_map_vlan_instance(vid, true);
            if (first)
                rstp_sync_port_state(port, p->hw_state);
        }
    } else {
        RstpPort *p;

        rstp_vlan_del(port, vid);
        rstp_map_vlan_instance(vid, false);
        p = rstp_port(port);
        if (p && vlanmask_is_clear(&p->vlans))
            rstpmgr_delete_control_port(port);
    }
    rstp_sync_instance();
}

bool rstpmgr_process_rx_bpdu(VLAN_ID vlan_id, PORT_ID port_number, void *bufptr, UINT32 size)
{
    RstpBridge *br = rstp_bridge();

    (void)vlan_id;
    if (!STP_IS_PROTOCOL_ENABLED(L2_RSTP) || !bufptr)
        return false;
    if (!br || !is_member(br->control_mask, port_number))
        return true;
    rstp_engine_rx_frame(port_number, (const uint8_t *)bufptr, size);
    return true;
}

void rstpmgr_timer_tick(void)
{
    if (STP_IS_PROTOCOL_ENABLED(L2_RSTP))
        rstp_engine_tick();
}

void rstpmgr_port_event(PORT_ID port_number, bool up)
{
    if (STP_IS_PROTOCOL_ENABLED(L2_RSTP))
        rstp_engine_link(port_number, up);
}

bool rstpmgr_is_bpdu_rcvd_on_bpdu_guard_enabled_port(PORT_ID port_id)
{
    RstpPort *p = rstp_port(port_id);

    if (!p)
        return false;
    if (!p->bpdu_guard_warned) {
        p->bpdu_guard_warned = true;
        return true;
    }
    return false;
}

void rstpmgr_reset_bpdu_guard_active(PORT_ID port_id)
{
    RstpPort *p = rstp_port(port_id);
    if (p)
        p->bpdu_guard_warned = false;
}
