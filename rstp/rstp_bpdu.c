/*
 * Copyright 2026 Cisco Systems, Inc.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * IEEE 802.1w / 802.1D BPDU encode, decode, and transmit.
 */

#include "rstp_priv.h"

static const uint8_t rstp_group_da[6] = { 0x01, 0x80, 0xc2, 0x00, 0x00, 0x00 };

static void rstp_put_bridge_id(uint8_t *dst, const RstpBridgeId *id)
{
    uint16_t ident = htons(id->identifier);
    memcpy(dst, &ident, 2);
    memcpy(dst + 2, id->mac, 6);
}

static void rstp_get_bridge_id(RstpBridgeId *id, const uint8_t *src)
{
    uint16_t ident;
    memcpy(&ident, src, 2);
    id->identifier = ntohs(ident);
    memcpy(id->mac, src + 2, 6);
}

static uint8_t rstp_wire_role(enum rstp_role role)
{
    if (role == RSTP_ROLE_ROOT)
        return RSTP_WIRE_ROLE_ROOT;
    if (role == RSTP_ROLE_DESIGNATED)
        return RSTP_WIRE_ROLE_DESG;
    /* Backup and Alternate share on-wire value 01 (802.1w). */
    return RSTP_WIRE_ROLE_ALT;
}

static uint8_t rstp_build_flags(RstpPort *p)
{
    uint8_t flags = 0;
    if (p->tcWhile)
        flags |= RSTP_FLAG_TC;
    if (p->proposing)
        flags |= RSTP_FLAG_PROPOSAL;
    if (p->agree)
        flags |= RSTP_FLAG_AGREEMENT;
    if (p->learning)
        flags |= RSTP_FLAG_LEARNING;
    if (p->forwarding)
        flags |= RSTP_FLAG_FORWARDING;
    if (p->tcAck)
        flags |= RSTP_FLAG_TCA;
    flags |= (uint8_t)(rstp_wire_role(p->role) << RSTP_FLAG_ROLE_SHIFT);
    return flags;
}

static uint16_t rstp_sec_to_wire(uint8_t seconds)
{
    return htons((uint16_t)(seconds * 256));
}

static uint8_t rstp_wire_to_sec(uint16_t net)
{
    uint16_t host = ntohs(net);
    return (uint8_t)(host / 256);
}

static bool rstp_tx_frame(PORT_ID port, uint8_t *frame, uint16_t len)
{
    /* stp_pkt_tx_handler() takes STP PORT_ID and looks up kif_index itself.
     * Passing kif_index here sends on the wrong port or drops the frame. */
    return stp_pkt_tx_handler(port, 0, (char *)frame, len, false) != -1;
}

static void rstp_fill_mac_llc(uint8_t *frame, PORT_ID port, uint16_t payload_len)
{
    uint16_t tlen = htons(payload_len);

    (void)port;
    memcpy(frame, rstp_group_da, 6);
    /* INTERFACE_NODE.mac is never filled; SONiC uses one base MAC for all
     * ports (same as stp_intf_get_mac()). */
    memcpy(frame + 6, g_stp_base_mac, 6);
    memcpy(frame + 12, &tlen, 2);
    frame[14] = LSAP_BRIDGE_SPANNING_TREE_PROTOCOL;
    frame[15] = LSAP_BRIDGE_SPANNING_TREE_PROTOCOL;
    frame[16] = UNNUMBERED_INFORMATION;
}

void rstp_bpdu_tx_rstp(PORT_ID port)
{
    RstpBridge *br = rstp_bridge();
    RstpPort *p = rstp_port(port);
    uint8_t frame[17 + RSTP_SIZEOF_BPDU];
    uint8_t *b;
    uint32_t rpc;

    if (!br || !p || p->txCount >= br->txHoldCount)
        return;

    memset(frame, 0, sizeof(frame));
    rstp_fill_mac_llc(frame, port, 3 + RSTP_SIZEOF_BPDU);
    b = frame + 17;
    b[2] = RSTP_VERSION_ID;
    b[3] = RSTP_BPDU_TYPE;
    b[4] = rstp_build_flags(p);
    rstp_put_bridge_id(b + 5, &p->designatedPriority.root);
    rpc = htonl(p->designatedPriority.root_path_cost);
    memcpy(b + 13, &rpc, 4);
    rstp_put_bridge_id(b + 17, &p->designatedPriority.designated);
    {
        uint16_t pid = htons(p->designatedPriority.designated_port);
        memcpy(b + 25, &pid, 2);
    }
    {
        uint16_t ma = rstp_sec_to_wire(p->designatedTimes.message_age);
        uint16_t mx = rstp_sec_to_wire(p->designatedTimes.max_age);
        uint16_t he = rstp_sec_to_wire(p->designatedTimes.hello_time);
        uint16_t fd = rstp_sec_to_wire(p->designatedTimes.forward_delay);
        memcpy(b + 27, &ma, 2);
        memcpy(b + 29, &mx, 2);
        memcpy(b + 31, &he, 2);
        memcpy(b + 33, &fd, 2);
    }
    b[35] = 0;

    if (rstp_tx_frame(port, frame, sizeof(frame))) {
        p->txCount++;
        p->tx_bpdu++;
        p->newInfo = false;
        p->tcAck = false;
    }
}

void rstp_bpdu_tx_config(PORT_ID port)
{
    RstpBridge *br = rstp_bridge();
    RstpPort *p = rstp_port(port);
    uint8_t frame[17 + 35];
    uint8_t *b;
    uint32_t rpc;
    uint8_t flags = 0;

    if (!br || !p || p->txCount >= br->txHoldCount)
        return;

    memset(frame, 0, sizeof(frame));
    rstp_fill_mac_llc(frame, port, 3 + 35);
    b = frame + 17;
    b[2] = STP_VERSION_ID;
    b[3] = CONFIG_BPDU_TYPE;
    if (p->tcWhile)
        flags |= RSTP_FLAG_TC;
    if (p->tcAck)
        flags |= RSTP_FLAG_TCA;
    b[4] = flags;
    rstp_put_bridge_id(b + 5, &p->designatedPriority.root);
    rpc = htonl(p->designatedPriority.root_path_cost);
    memcpy(b + 13, &rpc, 4);
    rstp_put_bridge_id(b + 17, &p->designatedPriority.designated);
    {
        uint16_t pid = htons(p->designatedPriority.designated_port);
        memcpy(b + 25, &pid, 2);
    }
    {
        uint16_t ma = rstp_sec_to_wire(p->designatedTimes.message_age);
        uint16_t mx = rstp_sec_to_wire(p->designatedTimes.max_age);
        uint16_t he = rstp_sec_to_wire(p->designatedTimes.hello_time);
        uint16_t fd = rstp_sec_to_wire(p->designatedTimes.forward_delay);
        memcpy(b + 27, &ma, 2);
        memcpy(b + 29, &mx, 2);
        memcpy(b + 31, &he, 2);
        memcpy(b + 33, &fd, 2);
    }

    if (rstp_tx_frame(port, frame, sizeof(frame))) {
        p->txCount++;
        p->tx_bpdu++;
        p->newInfo = false;
        p->tcAck = false;
    }
}

void rstp_bpdu_tx_tcn(PORT_ID port)
{
    RstpPort *p = rstp_port(port);
    uint8_t frame[17 + STP_SIZEOF_TCN_BPDU];
    uint8_t *b;

    if (!p)
        return;
    memset(frame, 0, sizeof(frame));
    /* IEEE TCN is 4 octets; 802.3 Length is LLC(3)+TCN(4). Ethernet pad is
     * the driver's job. */
    rstp_fill_mac_llc(frame, port, 3 + STP_SIZEOF_TCN_BPDU);
    b = frame + 17;
    b[2] = STP_VERSION_ID;
    b[3] = TCN_BPDU_TYPE;
    if (rstp_tx_frame(port, frame, sizeof(frame))) {
        p->txCount++;
        p->tx_bpdu++;
        p->newInfo = false;
    }
}

bool rstp_bpdu_parse(const uint8_t *frame, uint32_t len, uint8_t *type, uint8_t *version,
                     uint8_t *flags, RstpPrioVector *vec, RstpTimes *times)
{
    const uint8_t *b;
    uint16_t proto, pid, ma, mx, he, fd;
    uint32_t rpc;

    if (!frame || len < 17 + STP_SIZEOF_TCN_BPDU)
        return false;
    if (memcmp(frame, rstp_group_da, 6) != 0)
        return false;
    if (frame[14] != LSAP_BRIDGE_SPANNING_TREE_PROTOCOL ||
        frame[15] != LSAP_BRIDGE_SPANNING_TREE_PROTOCOL ||
        frame[16] != UNNUMBERED_INFORMATION)
        return false;

    b = frame + 17;
    memcpy(&proto, b, 2);
    if (ntohs(proto) != 0)
        return false;

    if (type)
        *type = b[3];
    if (version)
        *version = b[2];
    if (flags)
        *flags = 0;

    if (b[3] == TCN_BPDU_TYPE)
        return true;

    if (len < 17 + 35)
        return false;
    if (b[3] != CONFIG_BPDU_TYPE && b[3] != RSTP_BPDU_TYPE)
        return false;
    if (flags)
        *flags = b[4];
    if (vec) {
        memset(vec, 0, sizeof(*vec));
        rstp_get_bridge_id(&vec->root, b + 5);
        memcpy(&rpc, b + 13, 4);
        vec->root_path_cost = ntohl(rpc);
        rstp_get_bridge_id(&vec->designated, b + 17);
        memcpy(&pid, b + 25, 2);
        vec->designated_port = ntohs(pid);
        vec->bridge_port = vec->designated_port;
    }
    if (times) {
        memcpy(&ma, b + 27, 2);
        memcpy(&mx, b + 29, 2);
        memcpy(&he, b + 31, 2);
        memcpy(&fd, b + 33, 2);
        times->message_age = rstp_wire_to_sec(ma);
        times->max_age = rstp_wire_to_sec(mx);
        times->hello_time = rstp_wire_to_sec(he);
        times->forward_delay = rstp_wire_to_sec(fd);
    }
    return true;
}
