/*
 * Copyright 2026 Cisco Systems, Inc.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Bridge, port, and VLAN membership for a single RSTP instance.
 */

#include "rstp_priv.h"

RstpSystem g_rstp;

void rstp_bridge_id_from_mac(RstpBridgeId *id, uint16_t priority, const MAC_ADDRESS *mac)
{
    id->identifier = (uint16_t)((priority & 0xf000) | (priority & 0x0fff));
    id->mac[0] = (uint8_t)((mac->_ulong >> 24) & 0xff);
    id->mac[1] = (uint8_t)((mac->_ulong >> 16) & 0xff);
    id->mac[2] = (uint8_t)((mac->_ulong >> 8) & 0xff);
    id->mac[3] = (uint8_t)(mac->_ulong & 0xff);
    id->mac[4] = (uint8_t)((mac->_ushort >> 8) & 0xff);
    id->mac[5] = (uint8_t)(mac->_ushort & 0xff);
}

int rstp_bridge_id_cmp(const RstpBridgeId *a, const RstpBridgeId *b)
{
    if (a->identifier < b->identifier)
        return -1;
    if (a->identifier > b->identifier)
        return 1;
    return memcmp(a->mac, b->mac, 6);
}

void rstp_bridge_id_str(const RstpBridgeId *id, char *buf, size_t len)
{
    snprintf(buf, len, "%04x.%02x%02x.%02x%02x.%02x%02x",
             id->identifier, id->mac[0], id->mac[1], id->mac[2],
             id->mac[3], id->mac[4], id->mac[5]);
}

uint16_t rstp_encode_port_id(uint8_t priority, PORT_ID number)
{
    return (uint16_t)(((priority & 0xf0) << 8) | (number & 0x0fff));
}

RstpBridge *rstp_bridge(void)
{
    return g_rstp.bridge;
}

RstpPort *rstp_port(PORT_ID port)
{
    if (!g_rstp.bridge || !g_rstp.bridge->ports || port >= g_max_stp_port)
        return NULL;
    return g_rstp.bridge->ports[port];
}

RstpPort *rstp_port_ensure(PORT_ID port)
{
    RstpPort *p;

    if (!g_rstp.bridge || port >= g_max_stp_port)
        return NULL;
    p = g_rstp.bridge->ports[port];
    if (p)
        return p;
    p = (RstpPort *)calloc(1, sizeof(*p));
    if (!p)
        return NULL;
    vlan_bmp_init(&p->vlans);
    p->untag_vlan = VLAN_ID_INVALID;
    p->role = RSTP_ROLE_DISABLED;
    p->selectedRole = RSTP_ROLE_DISABLED;
    p->infoIs = RSTP_INFO_DISABLED;
    p->hw_state = DISABLED;
    p->port_priority = RSTP_DEFAULT_PORT_PRIORITY;
    p->port_id = rstp_encode_port_id(p->port_priority, port);
    p->path_cost = stp_intf_get_path_cost(port);
    p->autoEdge = true;
    p->adminEdge = false;
    p->operPointToPoint = true;
    /* Zero is the best IEEE priority vector; never leave calloc zeros in place. */
    memset(&p->portPriority, 0xff, sizeof(p->portPriority));
    memset(&p->msgPriority, 0xff, sizeof(p->msgPriority));
    g_rstp.bridge->ports[port] = p;
    return p;
}

void rstp_port_release(PORT_ID port)
{
    RstpPort *p = rstp_port(port);
    if (!p)
        return;
    free(p);
    g_rstp.bridge->ports[port] = NULL;
}

bool rstp_bridge_init(void)
{
    RstpBridge *br;

    memset(&g_rstp, 0, sizeof(g_rstp));
    br = (RstpBridge *)calloc(1, sizeof(*br));
    if (!br)
        return false;
    br->forceVersion = RSTP_VERSION_ID;
    br->priority = RSTP_DEFAULT_PRIORITY;
    br->txHoldCount = RSTP_TX_HOLD_COUNT;
    br->bridgeTimes.hello_time = RSTP_DEFAULT_HELLO;
    br->bridgeTimes.max_age = RSTP_DEFAULT_MAX_AGE;
    br->bridgeTimes.forward_delay = RSTP_DEFAULT_FWD_DELAY;
    br->rootPortId = BAD_PORT_ID;
    vlan_bmp_init(&br->vlan_mask);
    if (bmp_alloc(&br->control_mask, g_max_stp_port) != 0)
        goto fail;
    if (bmp_alloc(&br->enable_mask, g_max_stp_port) != 0)
        goto fail;
    br->ports = (RstpPort **)calloc(g_max_stp_port, sizeof(RstpPort *));
    if (!br->ports)
        goto fail;
    rstp_bridge_id_from_mac(&br->bridge_id, br->priority, &g_stp_base_mac_addr);
    /* Publish only after every allocation succeeds so a failed init cannot
     * make rstpmgr_init() treat a half-built bridge as ready. */
    g_rstp.bridge = br;
    return true;
fail:
    if (br->control_mask)
        bmp_free(br->control_mask);
    if (br->enable_mask)
        bmp_free(br->enable_mask);
    free(br->ports);
    free(br);
    return false;
}

void rstp_bridge_deinit(void)
{
    PORT_ID p;

    if (!g_rstp.bridge)
        return;
    if (g_rstp.bridge->ports) {
        for (p = 0; p < g_max_stp_port; p++)
            rstp_port_release(p);
        free(g_rstp.bridge->ports);
    }
    if (g_rstp.bridge->control_mask)
        bmp_free(g_rstp.bridge->control_mask);
    if (g_rstp.bridge->enable_mask)
        bmp_free(g_rstp.bridge->enable_mask);
    free(g_rstp.bridge);
    memset(&g_rstp, 0, sizeof(g_rstp));
}

void rstp_refresh_vlan_mask(void)
{
    RstpBridge *br = rstp_bridge();
    PORT_ID p;
    VLAN_ID v;

    if (!br)
        return;
    vlanmask_clear_all(&br->vlan_mask);
    for (p = 0; p < g_max_stp_port; p++) {
        RstpPort *port = rstp_port(p);
        if (!port || !is_member(br->control_mask, p))
            continue;
        for (v = MIN_VLAN_ID; v < MAX_VLAN_ID; v++) {
            if (VLANMASK_ISSET(&port->vlans, v))
                vlanmask_set_bit(&br->vlan_mask, v);
        }
    }
}

void rstp_vlan_add(PORT_ID port, VLAN_ID vlan, int8_t tagging_mode)
{
    RstpPort *p = rstp_port_ensure(port);

    if (!p || !IS_VALID_VLAN(vlan))
        return;
    vlanmask_set_bit(&p->vlans, vlan);
    if (tagging_mode == RSTP_UNTAGGED)
        p->untag_vlan = vlan;
    rstp_refresh_vlan_mask();
}

void rstp_vlan_del(PORT_ID port, VLAN_ID vlan)
{
    RstpPort *p = rstp_port(port);

    if (!p || !IS_VALID_VLAN(vlan))
        return;
    vlanmask_clear_bit(&p->vlans, vlan);
    if (p->untag_vlan == vlan)
        p->untag_vlan = VLAN_ID_INVALID;
    rstp_refresh_vlan_mask();
}

bool rstp_vlan_present(VLAN_ID vlan)
{
    RstpBridge *br = rstp_bridge();
    return br && VLANMASK_ISSET(&br->vlan_mask, vlan);
}

unsigned rstp_vlan_member_count(VLAN_ID vlan)
{
    RstpBridge *br = rstp_bridge();
    PORT_ID p;
    unsigned n = 0;

    if (!br)
        return 0;
    for (p = 0; p < g_max_stp_port; p++) {
        RstpPort *port = rstp_port(p);
        if (port && is_member(br->control_mask, p) && VLANMASK_ISSET(&port->vlans, vlan))
            n++;
    }
    return n;
}
