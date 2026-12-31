/* SPDX-License-Identifier: BSD-3-Clause-Clear */
/* Copyright (C) 2016 Felix Fietkau <nbd@nbd.name>
 * Copyright (C) 2019 Lorenzo Bianconi <lorenzo.bianconi83@gmail.com>
 * Copyright (C) 2020-2023 MediaTek Inc.
 * Derived from Linux drivers/net/wireless/mediatek/mt76:
 *   dma.h, mt76_connac_mcu.h, mt76_connac2_mac.h, mt76.h
 * Freax MT7922 PCIe bring-up internal definitions.
 */
#ifndef FREAX_MT7921E_H
#define FREAX_MT7921E_H

#include <freax/types.h>
#include <freax/mm.h>

#define MT7922_RX_MAX_DESC	512
#define MT7922_RX_DATA_RING_SIZE	256
#define MT7922_RESP_MAX		2048
/* sizeof(struct mt76_connac_hw_scan_req) = 1186 bytes (packed). */
#define MT7922_SCAN_REQ_SIZE	1186
#define MT7922_MCU_PAYLOAD_MAX	1216
#define MT7922_MCU_TX_MAX	(MT7922_MCU_PAYLOAD_MAX + 64)

enum mt7922_state {
    MT7922_STATE_ABSENT = 0,
    MT7922_STATE_PROBE,
    MT7922_STATE_DMA_READY,
    MT7922_STATE_FW_LOADED,
    MT7922_STATE_MCU_READY,
    MT7922_STATE_FAILED,
};

enum mt7922_scan_state {
    MT7922_SCAN_ABSENT = 0,
    MT7922_SCAN_IDLE,
    MT7922_SCAN_REQUESTING,
    MT7922_SCAN_ACTIVE,
    MT7922_SCAN_DONE,
    MT7922_SCAN_TIMEOUT,
    MT7922_SCAN_FAILED,
    MT7922_SCAN_UNAVAILABLE,
};

/* struct mt76_desc */
struct mt7922_desc {
    u32 buf0;
    u32 ctrl;
    u32 buf1;
    u32 info;
} __attribute__((packed, aligned(4)));

struct mt7922_queue {
    struct mt7922_desc *desc;
    u64 desc_phys;
    struct page *desc_page;
    u32 desc_order;
    u32 reg_ofs;
    u32 ndesc;
    u32 buf_size;
    u32 head;
    u32 tail;
    u32 queued;
    /* RX buffers (one page per descriptor slot, 2 KiB used). */
    struct page *rx_pages[MT7922_RX_MAX_DESC];
    /* TX bounce buffer (one page, serialized firmware/MCU sends). */
    struct page *tx_page;
    u64 tx_phys;
    u8 *tx_buf;
};

struct mt7922_dev {
    bool probed;
    int state;
    char err[48];
    u8 bus;
    u8 slot;
    u8 func;
    u32 bar0_size;
    u64 mmio;
    u32 chipid;
    u32 rev;
    u8 mac[6];
    bool mac_valid;
    u8 msg_seq;
    u8 pending_seq;
    bool waiting;
    bool resp_ready;
    u8 resp[MT7922_RESP_MAX];
    u32 resp_len;
    struct mt7922_queue tx_wm;
    struct mt7922_queue tx_fwdl;
    struct mt7922_queue rx_evt;
    struct mt7922_queue rx_wa;
    struct mt7922_queue rx_data;
    /* Scan / MCU event milestone status (also exposed in /proc/net/wifi). */
    u32 mcu_cmds;
    u32 mcu_uni_cmds;
    u32 mcu_timeouts;
    u32 rx_events;
    u32 rx_unsolicited;
    u32 rx_resp;
    u32 rx_other;
    u32 rx_bad;
    u32 rx_data_frames;
    u32 rx_scan_done;
    u32 rx_coredump;
    u32 scan_state;
    u8 scan_seq;
    u8 scan_alpha2[4];
    u8 scan_last_chan;
    u8 scan_last_event_seq;
    u32 scan_results;
    u32 scan_timeouts;
    bool scan_active;
    bool radio_prepared;
    bool radio_ops;
    u32 connect_attempts;
    /* MCU payload scratch and TX packet buffer (single-threaded serialized). */
    u8 mcu_payload[MT7922_MCU_PAYLOAD_MAX];
    u8 mcu_pkt[MT7922_MCU_TX_MAX];
};

/* Register access (mt7921e.c). */
u32 mt7922_rr(struct mt7922_dev *dev, u32 addr);
void mt7922_wr(struct mt7922_dev *dev, u32 addr, u32 val);
u32 mt7922_rmw(struct mt7922_dev *dev, u32 addr, u32 mask, u32 val);
void mt7922_delay_ms(u32 ms);
bool mt7922_reg_poll(struct mt7922_dev *dev, u32 addr, u32 mask, u32 val,
                     u32 timeout_ms);

/* DMA/WFDMA transport (mt7921e_dma.c). */
int mt7922_dma_init(struct mt7922_dev *dev);
void mt7922_dma_cleanup(struct mt7922_dev *dev);
int mt7922_tx_send(struct mt7922_dev *dev, struct mt7922_queue *q,
                   const void *data, u32 len);
int mt7922_pump_rx(struct mt7922_dev *dev,
                   void (*cb)(void *ctx, const u8 *data, u32 len), void *ctx);

/* Staged scan/connect API (mt7921e.c). Usable only after probe reaches
 * MT7922_STATE_MCU_READY; hardware-absent calls return -ENODEV without
 * logging or touching the WiFi core. */
int mt7922_scan_start(void);
int mt7922_scan_cancel(void);
int mt7922_connect(const char *ssid, const char *pass, char *err, usize cap);
int mt7922_poll_events(struct mt7922_dev *dev);

#endif /* FREAX_MT7921E_H */
