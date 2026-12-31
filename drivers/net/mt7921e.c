// SPDX-License-Identifier: BSD-3-Clause-Clear
/*
 * MediaTek MT7922 (14c3:0616) Wi-Fi 6E PCIe bring-up driver for Freax.
 *
 * Ported from the Linux mt76 driver (BSD-3-Clause-Clear):
 *   mt7921/pci.c     register map, probe sequence, chip id
 *   mt7921/pci_mcu.c MCU init / driver own
 *   mt792x_core.c    fw/driver own pmctrl, wfsys reset, load_firmware
 *   mt792x_dma.c     wfsys reset, WFDMA enable/disable (see mt7921e_dma.c)
 *   mt76_connac_mcu.c firmware patch/RAM download protocol, MCU TXD
 *   mt7921/mcu.c     response parsing, NIC capability/MAC query
 *
 * Milestone implemented here: PCIe register map, MCU power/driver-own,
 * WFSYS reset, WFDMA MCU ring init, patch + RAM firmware download via
 * FW_SCATTER/FW_START_REQ, firmware N9 ready poll and the GET_NIC_CAPAB
 * MCU command (with response ACK matching) to read the MAC address.
 *
 * Scan/MCU-event milestone added on top:
 *   - generalized MCU TX supporting both legacy mt76_connac2_mcu_txd and
 *     mt76_connac2_mcu_uni_txd (UNI commands, payloads up to 1216 bytes) with
 *     UNI event status/cid response validation;
 *   - WFDMA RX event dispatch following mt7921_mcu_rx_event(): response vs
 *     unsolicited classification, SCAN_DONE (0x0d) and UNI SCAN_DONE (0x0e)
 *     event handling, coredump/other event counters;
 *   - staged radio prepare (EXT MAC_INIT_CTRL, CE SET_CHAN_DOMAIN,
 *     CE SET_RX_FILTER, EXT ID_RADIO_ON_OFF_CTRL) and passive full-channel
 *     scan request using CE START_HW_SCAN (0x03 | CE) with the real
 *     mt76_connac_hw_scan_req layout (MT7922 is connac2; MCU_UNI_CMD_SCAN_REQ
 *     belongs to connac3/MT7925);
 *   - 802.11 beacon/probe-response scan-result parser (RXD groups + IEs:
 *     SSID, DS channel, RSN/WPA security, RCPI RSSI) feeding wifi_scan_note();
 *   - mt7922_scan_start()/mt7922_scan_cancel()/mt7922_connect() staged API.
 *     wifi_radio_ops are registered only when probe reaches MCU_READY; connect
 *     is a safe skeleton returning -ENOTSUP (no MCU commands sent).
 *
 * Still NOT implemented (requires real MT7922 hardware validation and more
 * work): EEPROM/CLC/SKU TX-power/calibration init, BSS/STA MCU config,
 * 802.11 auth/association, WPA 4-way handshake, data TX/RX rings (ring2 and
 * TX ring0), TX/RX RATE/PN9 paths and actual scan-result delivery (results
 * arrive as beacon/probe-response frames on the RX data ring, which is not
 * initialized yet).  Channel/radio bring-up commands are ported from mt76
 * but unverified on silicon.  Without hardware the driver stays absent and
 * does not log or register radio ops.
 *
 * Copyright (C) 2020-2023 MediaTek Inc.
 * Copyright (C) 2019 Lorenzo Bianconi <lorenzo.bianconi83@gmail.com>
 */
#include <freax/types.h>
#include <freax/wifi.h>
#include <freax/mm.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/time.h>
#include <asm/io.h>
#include <asm/cpu.h>

#include "mt7921e.h"
#include "mt7921e_regs.h"

/* ------------------------------------------------------------------ */
/* Little/big endian helpers (x86_64 little endian; unaligned safe).  */

static u16 mt7922_get_le16(const u8 *p)
{
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}

static u32 mt7922_get_le32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) |
           ((u32)p[3] << 24);
}

static u32 mt7922_get_be32(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) |
           (u32)p[3];
}

static void mt7922_put_le16(u8 *p, u16 v)
{
    p[0] = (u8)(v & 0xff);
    p[1] = (u8)((v >> 8) & 0xff);
}

static void mt7922_put_le32(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xff);
    p[1] = (u8)((v >> 8) & 0xff);
    p[2] = (u8)((v >> 16) & 0xff);
    p[3] = (u8)((v >> 24) & 0xff);
}

/* ------------------------------------------------------------------ */
/* Register mapping: __mt7921_reg_addr fixed map + L1 remap window.    */

struct mt7922_reg_map {
    u32 phys;
    u32 maps;
    u32 size;
};

static const struct mt7922_reg_map mt7922_fixed_map[] = {
    { 0x820d0000, 0x30000, 0x10000 }, /* WF_LMAC_TOP (WF_WTBLON) */
    { 0x820ed000, 0x24800, 0x00800 }, /* WF_LMAC_TOP BN0 (WF_MIB) */
    { 0x820e4000, 0x21000, 0x00400 }, /* WF_LMAC_TOP BN0 (WF_TMAC) */
    { 0x820e7000, 0x21e00, 0x00200 }, /* WF_LMAC_TOP BN0 (WF_DMA) */
    { 0x820eb000, 0x24200, 0x00400 }, /* WF_LMAC_TOP BN0 (WF_LPON) */
    { 0x820e2000, 0x20800, 0x00400 }, /* WF_LMAC_TOP BN0 (WF_AGG) */
    { 0x820e3000, 0x20c00, 0x00400 }, /* WF_LMAC_TOP BN0 (WF_ARB) */
    { 0x820e5000, 0x21400, 0x00800 }, /* WF_LMAC_TOP BN0 (WF_RMAC) */
    { 0x00400000, 0x80000, 0x10000 }, /* WF_MCU_SYSRAM */
    { 0x00410000, 0x90000, 0x10000 }, /* WF_MCU_SYSRAM (cfg) */
    { 0x40000000, 0x70000, 0x10000 }, /* WF_UMAC_SYSRAM */
    { 0x54000000, 0x02000, 0x01000 }, /* WFDMA PCIE0 MCU DMA0 */
    { 0x55000000, 0x03000, 0x01000 }, /* WFDMA PCIE0 MCU DMA1 */
    { 0x58000000, 0x06000, 0x01000 }, /* WFDMA PCIE1 MCU DMA0 */
    { 0x59000000, 0x07000, 0x01000 }, /* WFDMA PCIE1 MCU DMA1 */
    { 0x7c000000, 0xf0000, 0x10000 }, /* CONN_INFRA */
    { 0x7c020000, 0xd0000, 0x10000 }, /* CONN_INFRA, WFDMA */
    { 0x7c060000, 0xe0000, 0x10000 }, /* CONN_INFRA, conn_host_csr_top */
    { 0x80020000, 0xb0000, 0x10000 }, /* WF_TOP_MISC_OFF */
    { 0x81020000, 0xc0000, 0x10000 }, /* WF_TOP_MISC_ON */
    { 0x820c0000, 0x08000, 0x04000 }, /* WF_UMAC_TOP (PLE) */
    { 0x820c8000, 0x0c000, 0x02000 }, /* WF_UMAC_TOP (PSE) */
    { 0x820cc000, 0x0e000, 0x01000 }, /* WF_UMAC_TOP (PP) */
    { 0x820cd000, 0x0f000, 0x01000 }, /* WF_MDP_TOP */
    { 0x74030000, 0x10000, 0x10000 }, /* PCIE_MAC_IREG */
    { 0x820ce000, 0x21c00, 0x00200 }, /* WF_LMAC_TOP (WF_SEC) */
    { 0x820cf000, 0x22000, 0x01000 }, /* WF_LMAC_TOP (WF_PF) */
    { 0x820e0000, 0x20000, 0x00400 }, /* WF_LMAC_TOP BN0 (WF_CFG) */
    { 0x820e1000, 0x20400, 0x00200 }, /* WF_LMAC_TOP BN0 (WF_TRB) */
    { 0x820e9000, 0x23400, 0x00200 }, /* WF_LMAC_TOP BN0 (WF_WTBLOFF) */
    { 0x820ea000, 0x24000, 0x00200 }, /* WF_LMAC_TOP BN0 (WF_ETBF) */
    { 0x820ec000, 0x24600, 0x00200 }, /* WF_LMAC_TOP BN0 (WF_INT) */
    { 0x820f0000, 0xa0000, 0x00400 }, /* WF_LMAC_TOP BN1 (WF_CFG) */
    { 0x820f1000, 0xa0600, 0x00200 }, /* WF_LMAC_TOP BN1 (WF_TRB) */
    { 0x820f2000, 0xa0800, 0x00400 }, /* WF_LMAC_TOP BN1 (WF_AGG) */
    { 0x820f3000, 0xa0c00, 0x00400 }, /* WF_LMAC_TOP BN1 (WF_ARB) */
    { 0x820f4000, 0xa1000, 0x00400 }, /* WF_LMAC_TOP BN1 (WF_TMAC) */
    { 0x820f5000, 0xa1400, 0x00800 }, /* WF_LMAC_TOP BN1 (WF_RMAC) */
    { 0x820f7000, 0xa1e00, 0x00200 }, /* WF_LMAC_TOP BN1 (WF_DMA) */
    { 0x820f9000, 0xa3400, 0x00200 }, /* WF_LMAC_TOP BN1 (WF_WTBLOFF) */
    { 0x820fa000, 0xa4000, 0x00200 }, /* WF_LMAC_TOP BN1 (WF_ETBF) */
    { 0x820fb000, 0xa4200, 0x00400 }, /* WF_LMAC_TOP BN1 (WF_LPON) */
    { 0x820fc000, 0xa4600, 0x00200 }, /* WF_LMAC_TOP BN1 (WF_INT) */
    { 0x820fd000, 0xa4800, 0x00800 }, /* WF_LMAC_TOP BN1 (WF_MIB) */
};

static u32 mt7922_rmw_field(struct mt7922_dev *dev, u32 addr, u32 mask,
                            u32 val)
{
    u32 shift = (u32)__builtin_ctz(mask);

    return mt7922_rmw(dev, addr, mask, (val << shift) & mask);
}

static u32 mt7922_reg_map_l1(struct mt7922_dev *dev, u32 addr)
{
    u32 offset = addr & MT_HIF_REMAP_L1_OFFSET_MASK;
    u32 base = (addr & MT_HIF_REMAP_L1_BASE_MASK) >> 16;

    mt7922_rmw_field(dev, MT_HIF_REMAP_L1, MT_HIF_REMAP_L1_MASK, base);
    /* Use a read to push the write before accessing the window. */
    (void)mt7922_rr(dev, MT_HIF_REMAP_L1);
    return MT_HIF_REMAP_BASE_L1 + offset;
}

static u32 mt7922_reg_addr(struct mt7922_dev *dev, u32 addr)
{
    int i;

    if (addr < 0x100000)
        return addr;

    for (i = 0; i < (int)ARRAY_SIZE(mt7922_fixed_map); i++) {
        u32 ofs;

        if (addr < mt7922_fixed_map[i].phys)
            continue;
        ofs = addr - mt7922_fixed_map[i].phys;
        if (ofs > mt7922_fixed_map[i].size)
            continue;
        return mt7922_fixed_map[i].maps + ofs;
    }

    if ((addr >= 0x18000000 && addr < 0x18c00000) ||
        (addr >= 0x70000000 && addr < 0x78000000) ||
        (addr >= 0x7c000000 && addr < 0x7c400000))
        return mt7922_reg_map_l1(dev, addr);
    return 0;
}

u32 mt7922_rr(struct mt7922_dev *dev, u32 addr)
{
    u32 ofs;

    if (!dev || !dev->mmio)
        return 0xffffffffu;
    ofs = mt7922_reg_addr(dev, addr);
    return mmio_read32(dev->mmio + ofs);
}

void mt7922_wr(struct mt7922_dev *dev, u32 addr, u32 val)
{
    u32 ofs;

    if (!dev || !dev->mmio)
        return;
    ofs = mt7922_reg_addr(dev, addr);
    mmio_write32(dev->mmio + ofs, val);
}

u32 mt7922_rmw(struct mt7922_dev *dev, u32 addr, u32 mask, u32 val)
{
    u32 ofs;
    u32 cur;

    if (!dev || !dev->mmio)
        return 0;
    ofs = mt7922_reg_addr(dev, addr);
    cur = mmio_read32(dev->mmio + ofs);
    cur = (cur & ~mask) | (val & mask);
    mmio_write32(dev->mmio + ofs, cur);
    return cur;
}

static u32 mt7922_l1_rr(struct mt7922_dev *dev, u32 addr)
{
    u32 reg = mt7922_reg_map_l1(dev, addr);

    return mt7922_rr(dev, reg);
}

void mt7922_delay_ms(u32 ms)
{
    u64 end = time_uptime_ms() + ms;

    while (time_uptime_ms() < end)
        cpu_relax();
}

bool mt7922_reg_poll(struct mt7922_dev *dev, u32 addr, u32 mask, u32 val,
                     u32 timeout_ms)
{
    u64 deadline = time_uptime_ms() + timeout_ms;

    for (;;) {
        if ((mt7922_rr(dev, addr) & mask) == val)
            return true;
        if (time_uptime_ms() >= deadline)
            return false;
        cpu_relax();
    }
}

/* ------------------------------------------------------------------ */
/* MCU command TXD / response handling.                                */

struct mt7922_mcu_txd {
    u32 txd[8];
    u16 len;
    u16 pq_id;
    u8 cid;
    u8 pkt_type;
    u8 set_query;
    u8 seq;
    u8 uc_d2b0_rev;
    u8 ext_cid;
    u8 s2d_index;
    u8 ext_cid_ack;
    u32 rsv[5];
} __attribute__((packed, aligned(4)));

/* struct mt76_connac2_mcu_uni_txd (connac2/connac3 unified command TXD). */
struct mt7922_mcu_uni_txd {
    u32 txd[8];
    u16 len;
    u16 cid;
    u8 rsv;
    u8 pkt_type;
    u8 frag_n;
    u8 seq;
    u16 checksum;
    u8 s2d_index;
    u8 option;
    u8 rsv1[4];
} __attribute__((packed, aligned(4)));

#define MT7922_MCU_TXD_SIZE 64
#define MT7922_MCU_UNI_TXD_SIZE 48
#define MT7922_MCU_CMD_WAIT_MS 3000

_Static_assert(sizeof(struct mt7922_mcu_txd) == MT7922_MCU_TXD_SIZE,
               "mt7922 mcu txd size");
_Static_assert(sizeof(struct mt7922_mcu_uni_txd) == MT7922_MCU_UNI_TXD_SIZE,
               "mt7922 mcu uni txd size");

/* Fields from mt76_connac2_mac.h / mt76_connac_mcu.h */
#define MT_TXD0_TX_BYTES_MASK	0x0000ffffu
#define MT_TXD0_PKT_FMT_CMD	(2u << 23)  /* MT_TX_TYPE_CMD */
#define MT_TXD0_Q_IDX_MCU_Q0	(0x20u << 25) /* MT_TX_MCU_PORT_RX_Q0 */
#define MT_TXD1_LONG_FORMAT	(1u << 31)
#define MT_TXD1_HDR_FORMAT_CMD	(1u << 16)
#define MT_MCU_PKT_ID		0xa0u
#define MT_MCU_PQ_ID		((1u << 15) | (0x20u << 10))
#define MT_MCU_S2D_H2N		0u
#define MT_MCU_S2D_H2C		2u
#define MT_MCU_Q_QUERY		0u
#define MT_MCU_Q_SET		1u
#define MT_MCU_Q_NA		3u

/* struct mt76_connac_mcu_scan_ssid / _scan_channel / _hw_scan_req.
 * Layout copied from mt76_connac_mcu.h (packed); size checked above. */
struct mt7922_mcu_scan_ssid {
    u32 ssid_len;
    u8 ssid[32];
} __attribute__((packed));

struct mt7922_mcu_scan_channel {
    u8 band; /* 1: 2.4GHz, 2: 5GHz, 3: 6GHz */
    u8 channel_num;
} __attribute__((packed));

struct mt7922_hw_scan_req {
    u8 seq_num;
    u8 bss_idx;
    u8 scan_type; /* 0: passive, 1: active */
    u8 ssid_type;
    u8 ssids_num;
    u8 probe_req_num;
    u8 scan_func;
    u8 version;
    struct mt7922_mcu_scan_ssid ssids[4];
    u16 probe_delay_time;
    u16 channel_dwell_time;
    u16 timeout_value;
    u8 channel_type; /* 0: full channels, 4: specified channels */
    u8 channels_num;
    struct mt7922_mcu_scan_channel channels[32];
    u16 ies_len;
    u8 ies[600]; /* MT76_CONNAC_SCAN_IE_LEN */
    u8 ext_channels_num;
    u8 ext_ssids_num;
    u16 channel_min_dwell_time;
    struct mt7922_mcu_scan_channel ext_channels[32];
    struct mt7922_mcu_scan_ssid ext_ssids[6];
    u8 bssid[6];
    u8 random_mac[6];
    u8 pad[63];
    u8 ssid_type_ext;
} __attribute__((packed));

_Static_assert(sizeof(struct mt7922_hw_scan_req) == MT7922_SCAN_REQ_SIZE,
               "mt7922 hw scan req size");

static u8 mt7922_next_seq(struct mt7922_dev *dev)
{
    u8 seq = (u8)(++dev->msg_seq & 0xf);

    if (!seq)
        seq = (u8)(++dev->msg_seq & 0xf);
    return seq;
}

/* ------------------------------------------------------------------ */
/* WFDMA RX event dispatch (mt7921_mcu_rx_event + mt7921_queue_rx_skb). */

/* Parse 802.11 beacon/probe-response IEs: SSID (0), DS channel (3),
 * RSN (48) and WPA vendor IE (221) security marker. */
static bool mt7922_parse_beacon_ies(const u8 *ies, u32 ies_len,
                                    char ssid[WIFI_SSID_MAX + 1],
                                    u8 *ssid_len, u8 *channel, u8 *security)
{
    u32 off = 0;
    bool have_ssid = false;

    while (off + 2 <= ies_len) {
        u8 tag = ies[off];
        u8 tlen = ies[off + 1];
        const u8 *val = ies + off + 2;

        if (off + 2 + tlen > ies_len)
            break;
        if (tag == 0) { /* SSID */
            if (tlen <= WIFI_SSID_MAX) {
                memcpy(ssid, val, tlen);
                ssid[tlen] = 0;
                *ssid_len = tlen;
                have_ssid = true;
            }
        } else if (tag == 3 && tlen >= 1) { /* DS parameter set */
            *channel = val[0];
        } else if (tag == 48) { /* RSN */
            *security = 1;
        } else if (tag == 221 && tlen >= 4 &&
                   val[0] == 0x00 && val[1] == 0x50 && val[2] == 0xf2 &&
                   val[3] == 0x01) { /* WPA vendor IE */
            *security = 1;
        }
        off += 2 + tlen;
    }
    return have_ssid && *ssid_len > 0;
}

/* Scan-result carrier for MT7922: beacon/probe-response frames delivered on
 * the RX data ring (ring2) as PKT_TYPE_NORMAL/NORMAL_MCU.  The RXD header
 * groups follow mt7921_mac_fill_rx() in mt7921/mac.c.  MT7922 scan requests
 * are issued by firmware; results are expected here.  NOTE: the RX data ring
 * is not initialized yet in this milestone, so this parser only runs for
 * NORMAL frames that arrive on the MCU event rings. */
static void mt7922_rx_mgmt_frame(struct mt7922_dev *dev, const u8 *data,
                                 u32 len)
{
    u32 rxd1, rxd2, rxd3;
    u32 off;
    u32 hdr_gap;
    const u8 *frame;
    u16 fc;
    u8 subtype;
    char ssid[WIFI_SSID_MAX + 1];
    u8 ssid_len = 0;
    u8 channel = 0;
    u8 security = 0;
    s8 rssi = 0;
    bool have_rssi = false;
    u32 chfreq;
    u8 band;

    if (len < 24)
        return;
    rxd1 = mt7922_get_le32(data + 4);
    rxd2 = mt7922_get_le32(data + 8);
    rxd3 = mt7922_get_le32(data + 12);
    if (rxd1 & (1u << 27)) /* MT_RXD1_NORMAL_FCS_ERR */
        return;
    off = 24;
    if (rxd1 & MT7922_RXD1_GROUP_4) { /* frame control / seq / qos */
        if (off + 16 > len)
            return;
        off += 16;
    }
    if (rxd1 & MT7922_RXD1_GROUP_1) { /* IV / security header */
        if (off + 16 > len)
            return;
        off += 16;
    }
    if (rxd1 & MT7922_RXD1_GROUP_2) { /* timestamp */
        if (off + 8 > len)
            return;
        off += 8;
    }
    if (rxd1 & MT7922_RXD1_GROUP_3) { /* P-RXV with RCPI per chain */
        u32 rxv_off = off;
        u32 v1;

        if (off + 8 > len)
            return;
        off += 8;
        if (rxd1 & MT7922_RXD1_GROUP_5) {
            if (off + 24 > len)
                return;
            rxv_off = off + 24;
            if (rxv_off + 4 > len)
                return;
            v1 = mt7922_get_le32(data + rxv_off);
            off = rxv_off + 48;
            if (off > len)
                return;
        } else {
            v1 = mt7922_get_le32(data + rxv_off + 4);
        }
        {
            int best = -128;

            for (u32 i = 0; i < MT7922_PRXV_RCPI_BYTES; i++) {
                u32 rcpi = (v1 >> (i * 8)) & 0xffu;
                int r;

                if (!rcpi)
                    continue;
                r = ((int)rcpi - 220) / 2; /* mt7921.h to_rssi() */
                if (r > best)
                    best = r;
            }
            if (best > -128) {
                rssi = (s8)best;
                have_rssi = true;
            }
        }
    }
    hdr_gap = off +
              ((rxd2 >> MT7922_RXD2_HDR_OFFSET_SHIFT) &
               MT7922_RXD2_HDR_OFFSET_MASK) * 2;
    if (hdr_gap >= len)
        return;
    frame = data + hdr_gap;
    len -= hdr_gap;
    if (len < 36)
        return;
    fc = (u16)(frame[0] | ((u16)frame[1] << 8));
    if (((fc >> 2) & 0x3u) != 0) /* management only */
        return;
    subtype = (u8)((fc >> 4) & 0xf);
    if (subtype != 5 && subtype != 8) /* probe response / beacon */
        return;

    chfreq = (rxd3 >> MT7922_RXD3_CH_FREQ_SHIFT) &
             MT7922_RXD3_CH_FREQ_MASK;
    if (chfreq > 180) {
        band = 3;
        channel = (u8)((chfreq - 181) * 4 + 1);
    } else if (chfreq > 14) {
        band = 2;
        channel = (u8)chfreq;
    } else {
        band = 1;
        channel = (u8)chfreq;
    }
    if (!mt7922_parse_beacon_ies(frame + 36, len - 36, ssid, &ssid_len,
                                 &channel, &security))
        return;
    if (!have_rssi)
        rssi = 0;
    dev->scan_results++;
    wifi_scan_note(ssid, rssi, security);
    if (dev->scan_results <= 8)
        pr_info("[mt7921e] scan result ch=%u band=%u rssi=%d sec=%u "
                "bssid=%02x:%02x:%02x\n", (unsigned)channel,
                (unsigned)band, (int)rssi, (unsigned)security,
                (unsigned)frame[16], (unsigned)frame[17],
                (unsigned)frame[18]);
}

static void mt7922_scan_complete(struct mt7922_dev *dev, bool ok)
{
    if (!dev->scan_active)
        return;
    dev->scan_active = false;
    dev->scan_state = ok ? MT7922_SCAN_DONE : MT7922_SCAN_FAILED;
    wifi_scan_finished();
    pr_info("[mt7921e] scan complete results=%u state=%s\n",
            (unsigned)dev->scan_results, ok ? "done" : "failed");
}

static void mt7922_rx_scan_done_event(struct mt7922_dev *dev, const u8 *ev,
                                      u32 len)
{
    dev->rx_scan_done++;
    /* mt76_connac_hw_scan_done: seq_num[0], complete_channel_num[4],
     * beacon_scan_num[8..11], alpha2[17..19]. */
    if (len >= 20) {
        dev->scan_last_event_seq = ev[0];
        dev->scan_last_chan = ev[4];
        dev->scan_alpha2[0] = ev[17];
        dev->scan_alpha2[1] = ev[18];
        dev->scan_alpha2[2] = ev[19];
        dev->scan_alpha2[3] = 0;
        pr_info("[mt7921e] scan done event seq=%u chans=%u alpha2=%02x%02x\n",
                (unsigned)ev[0], (unsigned)ev[4], (unsigned)ev[17],
                (unsigned)ev[18]);
    } else {
        pr_info("[mt7921e] scan done event short len=%u\n", (unsigned)len);
    }
    mt7922_scan_complete(dev, true);
}

static void mt7922_rx_unsolicited(struct mt7922_dev *dev, const u8 *data,
                                  u32 len, bool uni)
{
    u8 eid = data[28];
    const u8 *ev = data + 36;
    u32 evlen = len - 36;

    dev->rx_unsolicited++;
    if (uni) {
        switch (eid) {
        case MCU_UNI_EVENT_SCAN_DONE:
            dev->rx_scan_done++;
            pr_info("[mt7921e] uni scan done event len=%u\n",
                    (unsigned)evlen);
            mt7922_scan_complete(dev, true);
            break;
        case MCU_UNI_EVENT_COREDUMP:
            dev->rx_coredump++;
            pr_err("[mt7921e] firmware uni coredump event len=%u\n",
                   (unsigned)evlen);
            break;
        default:
            dev->rx_other++;
            break;
        }
        return;
    }
    switch (eid) {
    case MCU_EVENT_SCAN_DONE:
        mt7922_rx_scan_done_event(dev, ev, evlen);
        break;
    case MCU_EVENT_COREDUMP:
        dev->rx_coredump++;
        pr_err("[mt7921e] firmware coredump event len=%u\n",
               (unsigned)evlen);
        break;
    case MCU_EVENT_SCHED_SCAN_DONE:
    case MCU_EVENT_BSS_BEACON_LOSS:
    case MCU_EVENT_DBG_MSG:
    case MCU_EVENT_LP_INFO:
    case MCU_EVENT_TX_DONE:
    case MCU_EVENT_RSSI_NOTIFY:
    default:
        dev->rx_other++;
        break;
    }
}

static void mt7922_rx_cb(void *ctx, const u8 *data, u32 len)
{
    struct mt7922_dev *dev = (struct mt7922_dev *)ctx;
    u32 d0;
    u32 type;
    u32 flag;
    u8 eid;
    u8 seq;
    u8 option;
    u8 ext_eid;
    u32 copy;

    if (!dev || len < 8) {
        if (dev)
            dev->rx_bad++;
        return;
    }
    d0 = mt7922_get_le32(data);
    type = (d0 >> 27) & 0x1f;
    flag = (d0 >> 16) & 0xf;
    if (type == MT7922_PKT_TYPE_RX_EVENT && flag == 1)
        type = MT7922_PKT_TYPE_NORMAL_MCU;
    if (type == MT7922_PKT_TYPE_NORMAL ||
        type == MT7922_PKT_TYPE_NORMAL_MCU) {
        dev->rx_data_frames++;
        if (dev->scan_active)
            mt7922_rx_mgmt_frame(dev, data, len);
        return;
    }
    if (type != MT7922_PKT_TYPE_RX_EVENT) {
        dev->rx_other++;
        return;
    }
    dev->rx_events++;
    if (len < 36) {
        dev->rx_bad++;
        return;
    }
    eid = data[28];
    seq = data[29];
    option = data[30];
    ext_eid = data[32];

    if (option & MCU_EVENT_OPT_UNSOLICITED) {
        mt7922_rx_unsolicited(dev, data, len, true);
        return;
    }
    if (eid != 0x6 && /* MCU_UNI_EVENT_ACCESS_REG: response channel */
        (ext_eid == MCU_EXT_EVENT_RATE_REPORT ||
         eid == MCU_EVENT_BSS_BEACON_LOSS || eid == MCU_EVENT_SCAN_DONE ||
         eid == MCU_EVENT_SCHED_SCAN_DONE || eid == MCU_EVENT_TX_DONE ||
         eid == MCU_EVENT_DBG_MSG || eid == MCU_EVENT_COREDUMP ||
         eid == MCU_EVENT_LP_INFO || eid == MCU_EVENT_RSSI_NOTIFY ||
         !seq)) {
        mt7922_rx_unsolicited(dev, data, len, false);
        return;
    }
    if (!dev->waiting || seq != dev->pending_seq || dev->resp_ready) {
        dev->rx_other++;
        return;
    }
    copy = len < MT7922_RESP_MAX ? len : MT7922_RESP_MAX;
    memcpy(dev->resp, data, copy);
    dev->resp_len = copy;
    dev->resp_ready = true;
    dev->rx_resp++;
}

/* UNI commands in mt7921_mcu_parse_response() return a
 * mt76_connac_mcu_uni_event { u8 cid; pad[3]; le32 status; } after the
 * 36-byte MCU RXD header. */
static bool mt7922_mcu_uni_has_status(u32 cmd)
{
    switch (cmd & 0xffu) {
    case MCU_UNI_CMD_DEV_INFO_UPDATE:
    case MCU_UNI_CMD_BSS_INFO_UPDATE:
    case MCU_UNI_CMD_STA_REC_UPDATE:
    case MCU_UNI_CMD_HIF_CTRL:
    case MCU_UNI_CMD_OFFLOAD:
    case MCU_UNI_CMD_SUSPEND:
    case MCU_UNI_CMD_SCAN_REQ:
        return true;
    default:
        return false;
    }
}

static int mt7922_mcu_parse_uni_resp(struct mt7922_dev *dev, u32 cmd)
{
    const u8 *p = dev->resp;
    u32 len = dev->resp_len;
    u8 cid;
    u32 status;

    if (len < 36 + 8)
        return -EIO;
    if (!mt7922_mcu_uni_has_status(cmd))
        return 0;
    cid = p[36];
    status = mt7922_get_le32(p + 40);
    if (cid != (u8)(cmd & 0xffu)) {
        pr_err("[mt7921e] uni cmd 0x%x cid mismatch event_cid=0x%x\n",
               (unsigned)cmd, (unsigned)cid);
        return -EAGAIN;
    }
    if (status) {
        pr_err("[mt7921e] uni cmd 0x%x failed status=%u\n", (unsigned)cmd,
               (unsigned)status);
        return -EIO;
    }
    return 0;
}

static int mt7922_mcu_send_cmd(struct mt7922_dev *dev, u32 cmd,
                               const void *payload, u32 len, bool wait_resp,
                               u32 timeout_ms)
{
    u8 *pkt;
    bool uni;
    u32 txd_len;
    u32 total_len;
    u32 ext_cid;
    u8 seq;
    int ret;

    if (!dev)
        return -ENODEV;
    if (len > MT7922_MCU_PAYLOAD_MAX)
        return -E2BIG;
    if (!dev->tx_wm.desc)
        return -ENODEV;
    pkt = dev->mcu_pkt;
    uni = (cmd & MCU_CMD_FIELD_UNI) != 0;
    txd_len = uni ? MT7922_MCU_UNI_TXD_SIZE : MT7922_MCU_TXD_SIZE;
    seq = mt7922_next_seq(dev);

    memset(pkt, 0, txd_len + len);
    total_len = txd_len + len;
    if (uni) {
        struct mt7922_mcu_uni_txd *utxd =
            (struct mt7922_mcu_uni_txd *)pkt;

        utxd->txd[0] = (total_len & MT_TXD0_TX_BYTES_MASK) |
                       MT_TXD0_PKT_FMT_CMD | MT_TXD0_Q_IDX_MCU_Q0;
        utxd->txd[1] = MT_TXD1_LONG_FORMAT | MT_TXD1_HDR_FORMAT_CMD;
        utxd->len = (u16)(total_len - 32u);
        utxd->cid = (u16)(cmd & 0xffu);
        utxd->pkt_type = MT_MCU_PKT_ID;
        utxd->seq = seq;
        utxd->s2d_index = MT_MCU_S2D_H2N;
        utxd->option = MCU_CMD_UNI_EXT_ACK;
    } else {
        struct mt7922_mcu_txd *txd = (struct mt7922_mcu_txd *)pkt;

        txd->txd[0] = (total_len & MT_TXD0_TX_BYTES_MASK) |
                      MT_TXD0_PKT_FMT_CMD | MT_TXD0_Q_IDX_MCU_Q0;
        txd->txd[1] = MT_TXD1_LONG_FORMAT | MT_TXD1_HDR_FORMAT_CMD;
        txd->len = (u16)(total_len - 32u);
        txd->pq_id = (u16)MT_MCU_PQ_ID;
        txd->cid = (u8)(cmd & 0xffu);
        txd->pkt_type = MT_MCU_PKT_ID;
        ext_cid = (cmd >> 8) & 0xffu;
        if (ext_cid || (cmd & MCU_CMD_FIELD_CE)) {
            txd->set_query = (cmd & MCU_CMD_FIELD_QUERY) ? MT_MCU_Q_QUERY :
                                                           MT_MCU_Q_SET;
            txd->ext_cid_ack = ext_cid ? 1 : 0;
        } else {
            txd->set_query = MT_MCU_Q_NA;
            txd->ext_cid_ack = 0;
        }
        txd->seq = seq;
        txd->ext_cid = (u8)ext_cid;
        txd->s2d_index = (cmd & MCU_CMD_FIELD_WA) ? MT_MCU_S2D_H2C :
                                                     MT_MCU_S2D_H2N;
    }
    if (len && payload)
        memcpy(pkt + txd_len, payload, len);
    __sync_synchronize();

    dev->mcu_cmds++;
    if (uni)
        dev->mcu_uni_cmds++;
    dev->waiting = wait_resp;
    dev->pending_seq = seq;
    dev->resp_ready = false;
    dev->resp_len = 0;
    __sync_synchronize();

    ret = mt7922_tx_send(dev, &dev->tx_wm, pkt, total_len);
    if (ret) {
        dev->waiting = false;
        return ret;
    }
    if (!wait_resp)
        return 0;

    {
        u64 deadline = time_uptime_ms() + (timeout_ms ? timeout_ms :
                                           MT7922_MCU_CMD_WAIT_MS);

        for (;;) {
            mt7922_pump_rx(dev, mt7922_rx_cb, dev);
            if (dev->resp_ready)
                break;
            if (time_uptime_ms() >= deadline) {
                dev->waiting = false;
                dev->mcu_timeouts++;
                pr_err("[mt7921e] mcu cmd=0x%x seq=%u timeout\n",
                       (unsigned)cmd, (unsigned)seq);
                return -ETIMEDOUT;
            }
            cpu_relax();
        }
    }
    dev->waiting = false;
    if (uni)
        return mt7922_mcu_parse_uni_resp(dev, cmd);
    return 0;
}

static int mt7922_mcu_scatter(struct mt7922_dev *dev, const u8 *data,
                              u32 len)
{
    while (len) {
        u32 cur = len > PAGE_SIZE ? PAGE_SIZE : len;
        int ret;

        (void)mt7922_next_seq(dev);
        ret = mt7922_tx_send(dev, &dev->tx_fwdl, data, cur);
        if (ret) {
            pr_err("[mt7921e] fw scatter failed len=%u ret=%d\n", cur, ret);
            return ret;
        }
        mt7922_pump_rx(dev, mt7922_rx_cb, dev);
        data += cur;
        len -= cur;
    }
    return 0;
}

static int mt7922_mcu_init_download(struct mt7922_dev *dev, u32 addr,
                                    u32 len, u32 mode)
{
    u8 req[12];
    u32 cmd;

    mt7922_put_le32(req, addr);
    mt7922_put_le32(req + 4, len);
    mt7922_put_le32(req + 8, mode);

    if (addr == 0x900000 || addr == 0x200000)
        cmd = MCU_CMD_PATCH_START_REQ;
    else
        cmd = MCU_CMD_TARGET_ADDRESS_LEN_REQ;
    return mt7922_mcu_send_cmd(dev, cmd, req, sizeof(req), true,
                               MT7922_MCU_CMD_WAIT_MS);
}

static int mt7922_mcu_start_firmware(struct mt7922_dev *dev, u32 addr,
                                     u32 option)
{
    u8 req[8];

    mt7922_put_le32(req, option);
    mt7922_put_le32(req + 4, addr);
    return mt7922_mcu_send_cmd(dev, MCU_CMD_FW_START_REQ, req, sizeof(req),
                               true, MT7922_MCU_CMD_WAIT_MS);
}

static int mt7922_patch_sem_ctrl(struct mt7922_dev *dev, bool get, u8 *value)
{
    u8 req[4];
    int ret;

    mt7922_put_le32(req, get ? 1u : 0u);
    ret = mt7922_mcu_send_cmd(dev, MCU_CMD_PATCH_SEM_CONTROL, req,
                              sizeof(req), true, MT7922_MCU_CMD_WAIT_MS);
    if (ret)
        return ret;
    if (dev->resp_len <= 32)
        return -EIO;
    *value = dev->resp[32];
    return 0;
}

static int mt7922_start_patch(struct mt7922_dev *dev, u8 *value)
{
    u8 req[4] = { 0, 0, 0, 0 };
    int ret;

    ret = mt7922_mcu_send_cmd(dev, MCU_CMD_PATCH_FINISH_REQ, req,
                              sizeof(req), true, MT7922_MCU_CMD_WAIT_MS);
    if (ret)
        return ret;
    if (dev->resp_len <= 32)
        return -EIO;
    *value = dev->resp[32];
    return 0;
}

static u32 mt7922_patch_data_mode(u32 info)
{
    u32 mode = 0x80000000u; /* DL_MODE_NEED_RSP */

    if (info == 0xffffffffu)
        return mode;
    switch ((info >> 24) & 0xff) {
    case 0x00: /* PLAIN */
        break;
    case 0x01: /* AES */
        mode |= (1u << 0);        /* DL_MODE_ENCRYPT */
        mode |= (info & 0xff) & 0x6u; /* DL_MODE_KEY_IDX bits 2:1 */
        mode |= (1u << 3);        /* DL_MODE_RESET_SEC_IV */
        break;
    case 0x02: /* SCRAMBLE */
        mode |= (1u << 0);
        mode |= (1u << 6);        /* DL_CONFIG_ENCRY_MODE_SEL */
        mode |= (1u << 3);
        break;
    default:
        break;
    }
    return mode;
}

static u32 mt7922_gen_dl_mode(u8 feature)
{
    u32 mode = 0x80000000u; /* DL_MODE_NEED_RSP */

    if (feature & 0x01) /* FW_FEATURE_SET_ENCRYPT */
        mode |= (1u << 0) | (1u << 3);
    if (feature & 0x10) /* FW_FEATURE_ENCRY_MODE */
        mode |= (1u << 6);
    mode |= ((u32)((feature >> 1) & 0x3)) << 1; /* DL_MODE_KEY_IDX */
    return mode;
}

/* ------------------------------------------------------------------ */
/* Firmware patch + RAM download (mt76_connac2_load_patch/load_ram).   */

static int mt7922_load_patch(struct mt7922_dev *dev)
{
    const u8 *p;
    void *fw = NULL;
    usize fw_len = 0;
    u8 sem = 0;
    u8 rel = 0;
    int ret;
    char build[17];

    ret = mt7922_patch_sem_ctrl(dev, true, &sem);
    if (ret)
        return ret;
    if (sem == 1) { /* PATCH_IS_DL */
        pr_info("[mt7921e] patch already downloaded by bootloader\n");
        return 0;
    }
    if (sem != 2) { /* PATCH_NOT_DL_SEM_SUCCESS */
        pr_err("[mt7921e] patch semaphore failed sem=%u\n", sem);
        return -EAGAIN;
    }

    ret = wifi_firmware_load(MT7922_PATCH_NAME, &fw, &fw_len);
    if (ret) {
        pr_err("[mt7921e] patch firmware load failed rc=%d\n", ret);
        goto out_release;
    }
    p = (const u8 *)fw;
    if (fw_len < 96) {
        ret = -EINVAL;
        goto out_release;
    }
    {
        u32 n_region = mt7922_get_be32(p + 44);
        u32 hw_sw_ver = mt7922_get_be32(p + 20);

        memcpy(build, p, 16);
        build[16] = 0;
        for (int i = 0; i < 16; i++)
            if (build[i] == '\n' || build[i] == '\r')
                build[i] = 0;
        pr_info("[mt7921e] patch hw_sw=0x%08x build=%s\n", hw_sw_ver,
                build);

        if (n_region > 64 ||
            fw_len < 96 + (usize)n_region * 64) {
            ret = -EINVAL;
            goto out_release;
        }

        ret = 0;
        for (u32 i = 0; i < n_region; i++) {
            const u8 *sec = p + 96 + (usize)i * 64;
            u32 type = mt7922_get_be32(sec);
            u32 offs = mt7922_get_be32(sec + 4);
            u32 addr = mt7922_get_be32(sec + 12);
            u32 len = mt7922_get_be32(sec + 16);
            u32 sec_info = mt7922_get_be32(sec + 20);
            u32 mode;

            if ((type & 0xffffu) != 2) { /* PATCH_SEC_TYPE_INFO */
                ret = -EINVAL;
                break;
            }
            if ((usize)offs > fw_len || (usize)len > fw_len - offs) {
                ret = -EINVAL;
                break;
            }
            mode = mt7922_patch_data_mode(sec_info);
            ret = mt7922_mcu_init_download(dev, addr, len, mode);
            if (ret)
                break;
            ret = mt7922_mcu_scatter(dev, p + offs, len);
            if (ret)
                break;
        }
    }

    if (!ret) {
        u8 value = 0;

        ret = mt7922_start_patch(dev, &value);
        if (!ret && value) {
            pr_err("[mt7921e] patch finish failed value=%u\n", value);
            ret = -EIO;
        }
    }

out_release:
    if (fw)
        wifi_firmware_free(fw);
    {
        int rrc = mt7922_patch_sem_ctrl(dev, false, &rel);

        if (rrc) {
            if (!ret)
                ret = rrc;
        } else if (rel != 3) { /* PATCH_REL_SEM_SUCCESS */
            pr_err("[mt7921e] patch sem release failed sem=%u\n", rel);
            if (!ret)
                ret = -EAGAIN;
        }
    }
    return ret;
}

static int mt7922_load_ram(struct mt7922_dev *dev)
{
    const u8 *p;
    const u8 *trailer;
    void *fw = NULL;
    usize fw_len = 0;
    u32 n_region;
    u32 offset = 0;
    u32 override = 0;
    u32 option = 0;
    int ret;

    ret = wifi_firmware_load(MT7922_RAM_NAME, &fw, &fw_len);
    if (ret) {
        pr_err("[mt7921e] RAM firmware load failed rc=%d\n", ret);
        return ret;
    }
    p = (const u8 *)fw;
    if (fw_len < 36) {
        ret = -EINVAL;
        goto out;
    }
    trailer = p + fw_len - 36;
    n_region = trailer[2];
    if (n_region > 32 || fw_len < 36 + (usize)n_region * 40) {
        ret = -EINVAL;
        goto out;
    }
    {
        char fw_ver[11];
        char build[16];

        memcpy(fw_ver, trailer + 7, 10);
        fw_ver[10] = 0;
        memcpy(build, trailer + 17, 15);
        build[15] = 0;
        for (int i = 0; i < 15; i++)
            if (build[i] == '\n' || build[i] == '\r')
                build[i] = 0;
        pr_info("[mt7921e] RAM fw ver=%s build=%s regions=%u\n", fw_ver,
                build, n_region);
    }

    for (u32 i = 0; i < n_region; i++) {
        const u8 *region = trailer - (usize)(n_region - i) * 40;
        u32 addr = mt7922_get_le32(region + 16);
        u32 len = mt7922_get_le32(region + 20);
        u8 feature = region[24];
        u32 mode = mt7922_gen_dl_mode(feature);

        if (feature & 0x40) /* FW_FEATURE_NON_DL */
            goto next;
        if (feature & 0x20) /* FW_FEATURE_OVERRIDE_ADDR */
            override = addr;
        if ((usize)offset > fw_len || (usize)len > fw_len - offset) {
            ret = -EINVAL;
            break;
        }
        ret = mt7922_mcu_init_download(dev, addr, len, mode);
        if (ret)
            break;
        ret = mt7922_mcu_scatter(dev, p + offset, len);
        if (ret)
            break;
next:
        offset += len;
    }
    if (!ret) {
        if (override)
            option |= 1u; /* FW_START_OVERRIDE */
        ret = mt7922_mcu_start_firmware(dev, override, option);
    }

out:
    if (fw)
        wifi_firmware_free(fw);
    return ret;
}

static int mt7922_get_nic_cap(struct mt7922_dev *dev)
{
    const u8 *p;
    u32 len;
    const u8 *q;
    u32 rem;
    u16 n;
    int ret;

    ret = mt7922_mcu_send_cmd(dev, MCU_CMD_FIELD_CE |
                              MCU_CE_CMD_GET_NIC_CAPAB, NULL, 0, true,
                              MT7922_MCU_CMD_WAIT_MS);
    if (ret) {
        pr_err("[mt7921e] GET_NIC_CAPAB failed rc=%d\n", ret);
        return ret;
    }
    p = dev->resp;
    len = dev->resp_len;
    /* 36-byte MCU RXD header + 4-byte capability header. */
    if (len < 40)
        return -EIO;
    n = mt7922_get_le16(p + 36);
    q = p + 40;
    rem = len - 40;
    for (u32 i = 0; i < n && rem >= 8; i++) {
        u32 type = mt7922_get_le32(q);
        u32 tlen = mt7922_get_le32(q + 4);

        q += 8;
        rem -= 8;
        if (tlen > rem)
            break;
        if (type == 7 && tlen >= 6) { /* MT_NIC_CAP_MAC_ADDR */
            memcpy(dev->mac, q, 6);
            dev->mac_valid = true;
        }
        q += tlen;
        rem -= tlen;
    }
    if (!dev->mac_valid)
        pr_warn("[mt7921e] nic cap reply has no MAC TLV (n=%u len=%u)\n",
                (unsigned)n, (unsigned)len);
    return 0;
}

/* ------------------------------------------------------------------ */
/* State/proc reporting.                                               */

static struct mt7922_dev mt7922;

static const char *mt7922_state_name(int state)
{
    switch (state) {
    case MT7922_STATE_ABSENT:
        return "absent";
    case MT7922_STATE_PROBE:
        return "probe";
    case MT7922_STATE_DMA_READY:
        return "dma-ready";
    case MT7922_STATE_FW_LOADED:
        return "fw-loaded";
    case MT7922_STATE_MCU_READY:
        return "mcu-ready";
    case MT7922_STATE_FAILED:
        return "failed";
    default:
        return "probe";
    }
}

static const char *mt7922_scan_state_name(u32 state)
{
    switch (state) {
    case MT7922_SCAN_ABSENT:
        return "absent";
    case MT7922_SCAN_IDLE:
        return "idle";
    case MT7922_SCAN_REQUESTING:
        return "requesting";
    case MT7922_SCAN_ACTIVE:
        return "active";
    case MT7922_SCAN_DONE:
        return "done";
    case MT7922_SCAN_TIMEOUT:
        return "timeout";
    case MT7922_SCAN_FAILED:
        return "failed";
    case MT7922_SCAN_UNAVAILABLE:
        return "unavailable";
    default:
        return "idle";
    }
}

/* ------------------------------------------------------------------ */
/* Staged basic radio control + scan (mt7921/mcu.c + mt76_connac_mcu.c). */

static int mt7922_mcu_set_mac_enable(struct mt7922_dev *dev, u8 band,
                                     bool enable)
{
    u8 req[4];

    req[0] = enable ? 1 : 0;
    req[1] = band;
    req[2] = 0;
    req[3] = 0;
    return mt7922_mcu_send_cmd(dev, MCU_CMD_EXT(MCU_EXT_CMD_MAC_INIT_CTRL),
                               req, sizeof(req), true, MT7922_MCU_CMD_WAIT_MS);
}

/* MCU_CE_CMD(SET_RX_FILTER): mt7921_mcu_set_rxfilter() layout. */
static int mt7922_mcu_set_rx_filter(struct mt7922_dev *dev, u32 fif)
{
    u8 req[68];

    memset(req, 0, sizeof(req));
    req[4] = fif ? 1 : 2; /* mode: 1 = include fif mask, 2 = exclude */
    mt7922_put_le32(req + 8, fif);
    mt7922_put_le32(req + 12, 0); /* bit_map */
    req[16] = 0; /* bit_op */
    return mt7922_mcu_send_cmd(dev, MCU_CMD_FIELD_CE |
                               MCU_CE_CMD_SET_RX_FILTER, req, sizeof(req),
                               false, 0);
}

/* MCU_CE_CMD(SET_CHAN_DOMAIN): mt76_connac_mcu_set_channel_domain(). */
static int mt7922_mcu_set_channel_domain(struct mt7922_dev *dev)
{
    static const u8 ch_2g[] = {
        1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14,
    };
    static const u8 ch_5g[] = {
        36, 40, 44, 48, 52, 56, 60, 64, 100, 104, 108, 112, 116,
        120, 124, 128, 132, 136, 140, 144, 149, 153, 157, 161, 165,
    };
    u8 *p = dev->mcu_payload;
    u32 off = 12;
    u32 n2 = (u32)sizeof(ch_2g);
    u32 n5 = (u32)sizeof(ch_5g);

    if (off + (n2 + n5) * 8 > MT7922_MCU_PAYLOAD_MAX)
        return -E2BIG;
    memset(p, 0, off);
    p[0] = '0'; /* alpha2 "00" (world regulatory domain) */
    p[1] = '0';
    p[4] = 0; /* bw_2g: 20/40 MHz */
    p[5] = 3; /* bw_5g: 20/40/80/160 MHz */
    p[6] = 3; /* bw_6g: 20/40/80/160 MHz */
    p[8] = (u8)n2;
    p[9] = (u8)n5;
    p[10] = 0;
    for (u32 i = 0; i < n2; i++) {
        mt7922_put_le16(p + off, ch_2g[i]);
        mt7922_put_le16(p + off + 2, 0);
        mt7922_put_le32(p + off + 4, 0); /* channel flags */
        off += 8;
    }
    for (u32 i = 0; i < n5; i++) {
        mt7922_put_le16(p + off, ch_5g[i]);
        mt7922_put_le16(p + off + 2, 0);
        mt7922_put_le32(p + off + 4, 0);
        off += 8;
    }
    return mt7922_mcu_send_cmd(dev, MCU_CMD_FIELD_CE |
                               MCU_CE_CMD_SET_CHAN_DOMAIN, p, off, false, 0);
}

/* MCU_EXT_CMD(ID_RADIO_ON_OFF_CTRL): mt7921_mcu_radio_led_ctrl(). */
static int mt7922_mcu_radio_ctrl(struct mt7922_dev *dev, u8 ctrlid)
{
    u8 req[4];

    req[0] = ctrlid;
    req[1] = 0;
    req[2] = 0;
    req[3] = 0;
    return mt7922_mcu_send_cmd(dev, MCU_CMD_EXT(
                                   MCU_EXT_CMD_ID_RADIO_ON_OFF_CTRL),
                               req, sizeof(req), false, 0);
}

static int mt7922_mcu_cancel_scan(struct mt7922_dev *dev)
{
    u8 req[4];

    req[0] = dev->scan_seq;
    req[1] = 0; /* is_ext_channel */
    req[2] = 0;
    req[3] = 0;
    return mt7922_mcu_send_cmd(dev, MCU_CMD_FIELD_CE |
                               MCU_CE_CMD_CANCEL_HW_SCAN, req, sizeof(req),
                               false, 0);
}

/* Staged radio bring-up before the first scan: enable MAC/band0, set the
 * channel domain, enable RX filter for other-BSS beacons/probe responses and
 * turn the radio LED/PA on.  Full radio init (EEPROM/CLC, SKU TX power,
 * calibration) still requires real hardware and is not implemented. */
static int mt7922_radio_prepare(struct mt7922_dev *dev)
{
    int ret;

    if (dev->radio_prepared)
        return 0;
    ret = mt7922_mcu_set_mac_enable(dev, 0, true);
    if (ret) {
        pr_err("[mt7921e] radio prepare mac_enable failed rc=%d\n", ret);
        return ret;
    }
    ret = mt7922_mcu_set_channel_domain(dev);
    if (ret) {
        pr_err("[mt7921e] radio prepare channel_domain failed rc=%d\n", ret);
        return ret;
    }
    ret = mt7922_mcu_set_rx_filter(dev, MT7922_FILTER_ENABLE |
                                   MT7922_FILTER_OTHER_BSS |
                                   MT7922_FILTER_CONTROL);
    if (ret) {
        pr_err("[mt7921e] radio prepare rx_filter failed rc=%d\n", ret);
        return ret;
    }
    ret = mt7922_mcu_radio_ctrl(dev, MT7922_RADIO_LED_CTRL_ENABLE);
    if (ret) {
        pr_err("[mt7921e] radio led enable failed rc=%d\n", ret);
        return ret;
    }
    ret = mt7922_mcu_radio_ctrl(dev, MT7922_RADIO_ON_LED);
    if (ret) {
        pr_err("[mt7921e] radio on failed rc=%d\n", ret);
        return ret;
    }
    dev->radio_prepared = true;
    pr_info("[mt7921e] radio prepared mac/domain/filter/on\n");
    return 0;
}

int mt7922_scan_start(void)
{
    struct mt7922_dev *dev = &mt7922;
    struct mt7922_hw_scan_req *req;
    int ret;

    if (!dev->probed) {
        /* Hardware absent: safe no-op, no log, WiFi core untouched. */
        dev->scan_state = MT7922_SCAN_ABSENT;
        return -ENODEV;
    }
    if (dev->state != MT7922_STATE_MCU_READY) {
        dev->scan_state = MT7922_SCAN_UNAVAILABLE;
        pr_err("[mt7921e] scan skipped state=%s\n",
               mt7922_state_name(dev->state));
        return -EAGAIN;
    }
    if (dev->scan_active)
        return -EBUSY;

    dev->scan_state = MT7922_SCAN_REQUESTING;
    ret = mt7922_radio_prepare(dev);
    if (ret) {
        dev->scan_state = MT7922_SCAN_FAILED;
        return ret;
    }

    /* mt76_connac_mcu_hw_scan(): passive full-channel scan. */
    memset(dev->mcu_payload, 0, MT7922_SCAN_REQ_SIZE);
    req = (struct mt7922_hw_scan_req *)dev->mcu_payload;
    dev->scan_seq = (u8)((dev->scan_seq + 1) & 0x7f);
    req->seq_num = dev->scan_seq;
    req->bss_idx = 0;
    req->scan_type = 0; /* passive */
    req->ssid_type = 0x1; /* wildcard SSID */
    req->ssids_num = 0;
    req->probe_req_num = 0;
    req->scan_func = MT7922_SCAN_FUNC_SPLIT_SCAN;
    req->version = 1;
    req->channel_type = 0; /* full channels */
    req->channels_num = 0;
    req->ext_channels_num = 0;
    req->ext_ssids_num = 0;
    req->ssid_type_ext = 0;

    dev->scan_results = 0;
    ret = mt7922_mcu_send_cmd(dev, MCU_CMD_FIELD_CE |
                               MCU_CE_CMD_START_HW_SCAN, req,
                               MT7922_SCAN_REQ_SIZE, false, 0);
    if (ret) {
        dev->scan_state = MT7922_SCAN_FAILED;
        pr_err("[mt7921e] scan start failed rc=%d\n", ret);
        return ret;
    }
    dev->scan_active = true;
    dev->scan_state = MT7922_SCAN_ACTIVE;
    wifi_scan_started();
    pr_info("[mt7921e] scan request sent seq=%u passive full-channel\n",
            (unsigned)dev->scan_seq);
    return 0;
}

int mt7922_scan_cancel(void)
{
    struct mt7922_dev *dev = &mt7922;

    if (!dev->probed)
        return -ENODEV;
    if (dev->state != MT7922_STATE_MCU_READY)
        return -EAGAIN;
    if (!dev->scan_active)
        return 0;
    (void)mt7922_mcu_cancel_scan(dev);
    dev->scan_active = false;
    dev->scan_state = MT7922_SCAN_DONE;
    wifi_scan_finished();
    pr_info("[mt7921e] scan cancelled seq=%u\n", (unsigned)dev->scan_seq);
    return 0;
}

int mt7922_poll_events(struct mt7922_dev *dev)
{
    if (!dev)
        return 0;
    return mt7922_pump_rx(dev, mt7922_rx_cb, dev);
}

/* WiFi core radio ops. Only registered when probe reached MCU_READY on real
 * hardware. Scan is real (MCU START_HW_SCAN); connect is a safe skeleton
 * that sends no MCU commands until 802.11 association + WPA are implemented. */
static int mt7922_radio_scan(void)
{
    struct mt7922_dev *dev = &mt7922;
    u64 deadline;
    int ret;

    if (!dev->probed)
        return -ENODEV;
    if (dev->state != MT7922_STATE_MCU_READY)
        return -EAGAIN;
    ret = mt7922_scan_start();
    if (ret)
        return ret;
    deadline = time_uptime_ms() + 8000;
    while (dev->scan_active) {
        mt7922_poll_events(dev);
        if (!dev->scan_active)
            break;
        if (time_uptime_ms() >= deadline) {
            dev->scan_active = false;
            dev->scan_state = MT7922_SCAN_TIMEOUT;
            dev->scan_timeouts++;
            mt7922_mcu_cancel_scan(dev);
            wifi_scan_finished();
            pr_warn("[mt7921e] scan timeout seq=%u results=%u\n",
                    (unsigned)dev->scan_seq, (unsigned)dev->scan_results);
            break;
        }
        cpu_relax();
    }
    return 0;
}

int mt7922_connect(const char *ssid, const char *pass, char *err, usize cap)
{
    struct mt7922_dev *dev = &mt7922;

    (void)ssid;
    (void)pass;
    if (!dev->probed) {
        if (err && cap)
            snprintf(err, cap, "MT7922 not present");
        return -ENODEV;
    }
    dev->connect_attempts++;
    if (dev->state != MT7922_STATE_MCU_READY) {
        if (err && cap)
            snprintf(err, cap, "MT7922 not ready");
        return -ENODEV;
    }
    /* Skeleton only: 802.11 auth/assoc, BSS/STA MCU config and WPA 4-way
     * handshake are not implemented yet. No MCU command is sent. */
    pr_info("[mt7921e] connect rejected: 802.11 assoc/WPA not implemented\n");
    if (err && cap)
        snprintf(err, cap, "MT7922 802.11 association/WPA not implemented");
    return -ENOTSUP;
}

static const struct wifi_radio_ops mt7922_radio_ops = {
    .scan = mt7922_radio_scan,
    .connect = mt7922_connect,
    .disconnect = NULL,
};

static void mt7922_mac_hw_init(struct mt7922_dev *dev)
{
    /* mt7921_mac_init(): limit RX length, enable HW de-aggregation and the
     * per-WTBL controlled RX header translation engine. */
    mt7922_rmw(dev, MT_MDP_DCR1, MT_MDP_DCR1_MAX_RX_LEN, 1536u << 3);
    mt7922_rmw(dev, MT_MDP_DCR0,
               MT_MDP_DCR0_DAMSDU_EN | MT_MDP_DCR0_RX_HDR_TRANS_EN,
               MT_MDP_DCR0_DAMSDU_EN | MT_MDP_DCR0_RX_HDR_TRANS_EN);
}

static int mt7922_fail(struct mt7922_dev *dev, const char *stage, int rc)
{
    dev->state = MT7922_STATE_FAILED;
    if (dev->scan_state == MT7922_SCAN_IDLE ||
        dev->scan_state == MT7922_SCAN_REQUESTING ||
        dev->scan_state == MT7922_SCAN_ACTIVE)
        dev->scan_state = MT7922_SCAN_UNAVAILABLE;
    snprintf(dev->err, sizeof(dev->err), "%s", stage ? stage : "error");
    pr_err("[mt7921e] probe failed stage=%s rc=%d\n",
           stage ? stage : "error", rc);
    return rc;
}

int mt7922_probe(u8 bus, u8 slot, u8 func, u64 bar0_mapped, u32 bar0_size)
{
    struct mt7922_dev *dev = &mt7922;
    int ret;
    bool ok;

    if (dev->probed)
        return 0;
    memset(dev, 0, sizeof(*dev));
    dev->probed = true;
    dev->state = MT7922_STATE_PROBE;
    dev->scan_state = MT7922_SCAN_IDLE;
    dev->bus = bus;
    dev->slot = slot;
    dev->func = func;
    dev->mmio = bar0_mapped;
    dev->bar0_size = bar0_size;

    pr_info("[mt7921e] probe %02x:%02x.%u bar0=0x%lx size=0x%x\n",
            (unsigned)bus, (unsigned)slot, (unsigned)func,
            (unsigned long)bar0_mapped, (unsigned)bar0_size);

    if (!bar0_mapped || bar0_size < 0x100000)
        return mt7922_fail(dev, "bar0", -ENODEV);

    /* Claim device: firmware own, then driver own (pci.c probe order). */
    ok = false;
    for (int i = 0; i < 10; i++) {
        mt7922_wr(dev, MT_CONN_ON_LPCTL, PCIE_LPCR_HOST_SET_OWN);
        if (mt7922_reg_poll(dev, MT_CONN_ON_LPCTL,
                            PCIE_LPCR_HOST_OWN_SYNC, 4, 50)) {
            ok = true;
            break;
        }
    }
    if (!ok)
        return mt7922_fail(dev, "fw-own", -EIO);

    ok = false;
    for (int i = 0; i < 10; i++) {
        mt7922_wr(dev, MT_CONN_ON_LPCTL, PCIE_LPCR_HOST_CLR_OWN);
        if (mt7922_reg_poll(dev, MT_CONN_ON_LPCTL,
                            PCIE_LPCR_HOST_OWN_SYNC, 0, 50)) {
            ok = true;
            break;
        }
    }
    if (!ok)
        return mt7922_fail(dev, "drv-own", -EIO);

    dev->chipid = mt7922_l1_rr(dev, MT_HW_CHIPID);
    dev->rev = mt7922_l1_rr(dev, MT_HW_REV) & 0xff;
    if (dev->chipid == 0 || dev->chipid == 0xffffffffu)
        return mt7922_fail(dev, "no-chip", -EIO);
    pr_info("[mt7921e] chipid=0x%04x rev=0x%02x\n",
            (unsigned)(dev->chipid & 0xffff), (unsigned)dev->rev);

    /* WFSYS reset: needs CONN_INFRA config window at 0x18000140. */
    {
        u32 addr = mt7922_reg_map_l1(dev, MT_WFSYS_SW_RST_B);
        u32 val = mt7922_rr(dev, addr);

        mt7922_wr(dev, addr, val & ~WFSYS_SW_RST_B);
        mt7922_delay_ms(50);
        val = mt7922_rr(dev, addr);
        mt7922_wr(dev, addr, val | WFSYS_SW_RST_B);
        if (!mt7922_reg_poll(dev, addr, WFSYS_SW_INIT_DONE,
                             WFSYS_SW_INIT_DONE, 500))
            return mt7922_fail(dev, "wfsys-reset", -ETIMEDOUT);
    }

    /* Keep all interrupts masked; this milestone polls the rings. */
    mt7922_wr(dev, MT_WFDMA0_HOST_INT_ENA, 0);
    mt7922_wr(dev, MT_PCIE_MAC_INT_ENABLE, 0);

    ret = mt7922_dma_init(dev);
    if (ret)
        return mt7922_fail(dev, "dma", ret);
    dev->state = MT7922_STATE_DMA_READY;
    pr_info("[mt7921e] dma-ready txq_wm=%u txq_fwdl=%u rx_evt=%u rx_wa=%u\n",
            MT7921_TX_MCU_RING_SIZE, MT7921_TX_FWDL_RING_SIZE,
            MT7921_RX_MCU_RING_SIZE, MT7921_RX_MCU_WA_RING_SIZE);

    /* Force normal firmware operation mode before download. */
    mt7922_wr(dev, MT_SWDEF_MODE, MT_SWDEF_NORMAL_MODE);

    /* mt7921e_mcu_init: driver own via L1-mapped TOP_LPCR register. */
    {
        u32 reg = mt7922_reg_map_l1(dev, MT_TOP_LPCR_HOST_BAND0);

        mt7922_wr(dev, reg, MT_TOP_LPCR_HOST_DRV_OWN);
        if (!mt7922_reg_poll(dev, reg, MT_TOP_LPCR_HOST_FW_OWN, 0, 500))
            return mt7922_fail(dev, "mcu-own", -EIO);
    }
    mt7922_rmw_field(dev, MT_PCIE_MAC_PM, MT_PCIE_MAC_PM_L0S_DIS, 1);

    /* mt7921_run_firmware / mt792x_load_firmware. */
    {
        u8 req[4] = { 1, 0, 0, 0 }; /* power_mode = 1 */

        ret = mt7922_mcu_send_cmd(dev, MCU_CMD_NIC_POWER_CTRL, req,
                                  sizeof(req), false, 0);
        if (ret)
            return mt7922_fail(dev, "mcu-restart", ret);
    }
    if (!mt7922_reg_poll(dev, MT_CONN_ON_MISC, MT_TOP_MISC_FW_STATE,
                         MT_TOP_MISC2_FW_PWR_ON, 1000))
        pr_warn("[mt7921e] MCU not ready for firmware download\n");

    ret = mt7922_load_patch(dev);
    if (ret)
        return mt7922_fail(dev, "fw-patch", ret);
    ret = mt7922_load_ram(dev);
    if (ret)
        return mt7922_fail(dev, "fw-ram", ret);
    if (!mt7922_reg_poll(dev, MT_CONN_ON_MISC,
                         MT_TOP_MISC2_FW_N9_RDY, MT_TOP_MISC2_FW_N9_RDY,
                         1500))
        return mt7922_fail(dev, "fw-ready", -ETIMEDOUT);

    dev->state = MT7922_STATE_FW_LOADED;
    pr_info("[mt7921e] fw-loaded, MCU firmware running\n");

    ret = mt7922_get_nic_cap(dev);
    if (ret)
        return mt7922_fail(dev, "mcu-cap", ret);
    mt7922_mac_hw_init(dev);

    dev->state = MT7922_STATE_MCU_READY;
    if (dev->mac_valid)
        pr_info("[mt7921e] mcu-ready mac=%02x:%02x:%02x:%02x:%02x:%02x\n",
                (unsigned)dev->mac[0], (unsigned)dev->mac[1],
                (unsigned)dev->mac[2], (unsigned)dev->mac[3],
                (unsigned)dev->mac[4], (unsigned)dev->mac[5]);
    else
        pr_info("[mt7921e] mcu-ready mac=unknown\n");
    /* Only register wifi_radio_ops after real hardware confirmed MCU-ready
     * (firmware uploaded and GET_NIC_CAPAB answered). connect remains a safe
     * skeleton returning -ENOTSUP; full 802.11/WPA is not implemented. */
    if (!wifi_radio_present()) {
        wifi_radio_register("MediaTek MT7922 Wi-Fi 6E", &mt7922_radio_ops);
        dev->radio_ops = wifi_radio_present();
        if (dev->radio_ops)
            pr_info("[mt7921e] radio ops registered scan=1 connect=unsupported\n");
    } else {
        pr_info("[mt7921e] wifi core busy; MT7922 radio ops not registered\n");
    }
    return 0;
}

usize mt7922_proc_dump(char *buf, usize cap)
{
    struct mt7922_dev *dev = &mt7922;
    char mac[24];
    int n;

    if (!buf || !cap)
        return 0;

    if (!dev->probed) {
        n = snprintf(buf, cap,
                     "mt7922_state=absent mt7922_mac=none "
                     "mt7922_err=none mt7922_mcu_ready=0 "
                     "mt7922_radio_ops=0 mt7922_scan_state=absent "
                     "mt7922_scan_active=0 mt7922_scan_seq=0 "
                     "mt7922_scan_results=0 mt7922_scan_done=0 "
                     "mt7922_scan_timeouts=0 mt7922_rx_events=0 "
                     "mt7922_rx_unsolicited=0 mt7922_rx_resp=0 "
                     "mt7922_rx_other=0 mt7922_rx_bad=0 "
                     "mt7922_rx_data=0 "
                     "mt7922_mcu_cmds=0 mt7922_mcu_uni_cmds=0 "
                     "mt7922_connect=unsupported "
                     "mt7922_connect_attempts=0\n");
    } else {
        if (dev->mac_valid)
            snprintf(mac, sizeof(mac), "%02x:%02x:%02x:%02x:%02x:%02x",
                     (unsigned)dev->mac[0], (unsigned)dev->mac[1],
                     (unsigned)dev->mac[2], (unsigned)dev->mac[3],
                     (unsigned)dev->mac[4], (unsigned)dev->mac[5]);
        else
            snprintf(mac, sizeof(mac), "none");
        n = snprintf(buf, cap,
                     "mt7922_state=%s mt7922_chip=0x%04x mt7922_rev=0x%02x "
                     "mt7922_bar0_size=0x%x mt7922_dma_ready=%u "
                     "mt7922_fw_loaded=%u mt7922_mcu_ready=%u "
                     "mt7922_mac=%s mt7922_err=%s mt7922_radio_ops=%u "
                     "mt7922_scan_state=%s mt7922_scan_active=%u "
                     "mt7922_scan_seq=%u mt7922_scan_results=%u "
                     "mt7922_scan_done=%u mt7922_scan_timeouts=%u "
                     "mt7922_scan_alpha2=%02x%02x mt7922_rx_events=%u "
                     "mt7922_rx_unsolicited=%u mt7922_rx_resp=%u "
                     "mt7922_rx_other=%u mt7922_rx_bad=%u "
                     "mt7922_rx_data=%u "
                     "mt7922_rx_coredump=%u mt7922_mcu_cmds=%u "
                     "mt7922_mcu_uni_cmds=%u mt7922_mcu_timeouts=%u "
                     "mt7922_connect=unsupported "
                     "mt7922_connect_attempts=%u\n",
                     mt7922_state_name(dev->state),
                     (unsigned)(dev->chipid & 0xffff),
                     (unsigned)(dev->rev & 0xff),
                     (unsigned)dev->bar0_size,
                     dev->state >= MT7922_STATE_DMA_READY ? 1u : 0u,
                     dev->state >= MT7922_STATE_FW_LOADED ? 1u : 0u,
                     dev->state == MT7922_STATE_MCU_READY ? 1u : 0u,
                     mac, dev->err[0] ? dev->err : "none",
                     dev->radio_ops ? 1u : 0u,
                     mt7922_scan_state_name(dev->scan_state),
                     dev->scan_active ? 1u : 0u,
                     (unsigned)dev->scan_seq,
                     (unsigned)dev->scan_results,
                     (unsigned)dev->rx_scan_done,
                     (unsigned)dev->scan_timeouts,
                     (unsigned)dev->scan_alpha2[0],
                     (unsigned)dev->scan_alpha2[1],
                     (unsigned)dev->rx_events,
                     (unsigned)dev->rx_unsolicited,
                     (unsigned)dev->rx_resp,
                     (unsigned)dev->rx_other, (unsigned)dev->rx_bad,
                     (unsigned)dev->rx_data_frames,
                     (unsigned)dev->rx_coredump,
                     (unsigned)dev->mcu_cmds,
                     (unsigned)dev->mcu_uni_cmds,
                     (unsigned)dev->mcu_timeouts,
                     (unsigned)dev->connect_attempts);
    }
    if (n < 0)
        return 0;
    if ((usize)n >= cap)
        return cap;
    return (usize)n;
}
