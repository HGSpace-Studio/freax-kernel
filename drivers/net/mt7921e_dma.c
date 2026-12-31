// SPDX-License-Identifier: BSD-3-Clause-Clear
/*
 * MediaTek MT7922 (14c3:0616) WFDMA ring and MCU DMA transport for Freax.
 *
 * Ported from Linux drivers/net/wireless/mediatek/mt76:
 *   dma.c (mt76_dma_alloc_queue / mt76_dma_queue_reset / add_buf / kick /
 *          tx_queue_skb_raw / rx_fill / rx_process)
 *   mt792x_dma.c (mt792x_dma_disable / enable / prefetch)
 *   mt7921/pci.c (mt7921_dma_init ring layout)
 *
 * Milestone scope: MCU firmware-download and control rings only (TX WM,
 * TX FWDL, RX event ring0 and RX MCU-WA ring4).  Data TX/RX queues are not
 * initialized yet; no 802.11 frames are sent or received.
 *
 * Copyright (C) 2016 Felix Fietkau <nbd@nbd.name>
 * Copyright (C) 2020-2023 MediaTek Inc.
 */
#include <freax/types.h>
#include <freax/mm.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/time.h>
#include <asm/cpu.h>
#include <asm/pgtable.h>

#include "mt7921e.h"
#include "mt7921e_regs.h"

#define MT7922_DMA_ADDR_LIMIT 0x100000000ull

static bool mt7922_phys32_ok(u64 phys, u64 len)
{
    return phys < MT7922_DMA_ADDR_LIMIT &&
           len <= MT7922_DMA_ADDR_LIMIT - phys;
}

static u32 mt7922_queue_reg(struct mt7922_dev *dev, struct mt7922_queue *q,
                            u32 field)
{
    return mt7922_rr(dev, q->reg_ofs + field);
}

static void mt7922_queue_reg_wr(struct mt7922_dev *dev,
                                struct mt7922_queue *q, u32 field, u32 val)
{
    mt7922_wr(dev, q->reg_ofs + field, val);
}

static int mt7922_alloc_desc_ring(struct mt7922_dev *dev,
                                  struct mt7922_queue *q, u32 ndesc,
                                  u32 reg_ofs, u32 buf_size, bool rx,
                                  bool tx)
{
    u64 bytes = (u64)ndesc * sizeof(struct mt7922_desc);
    u32 order = 0;
    struct page *page;
    u8 *va;
    u64 phys;

    if (!ndesc || ndesc > MT7922_RX_MAX_DESC)
        return -EINVAL;
    while ((PAGE_SIZE << order) < bytes) {
        order++;
        if (order > MAX_ORDER)
            return -ENOMEM;
    }
    page = alloc_pages(order, MIGRATE_UNMOVABLE);
    if (!page)
        return -ENOMEM;
    va = page_address(page);
    memset(va, 0, PAGE_SIZE << order);
    phys = __pa(va);
    if (!mt7922_phys32_ok(phys, PAGE_SIZE << order)) {
        free_pages(page, order);
        return -ERANGE;
    }

    q->desc_page = page;
    q->desc_order = order;
    q->desc = (struct mt7922_desc *)va;
    q->desc_phys = phys;
    q->ndesc = ndesc;
    q->reg_ofs = reg_ofs;
    q->buf_size = buf_size;
    q->head = 0;
    q->tail = 0;
    q->queued = 0;

    if (rx) {
        for (u32 i = 0; i < ndesc; i++) {
            struct page *bp = alloc_pages(0, MIGRATE_UNMOVABLE);
            u64 bpa;

            if (!bp)
                return -ENOMEM;
            bpa = __pa(page_address(bp));
            if (!mt7922_phys32_ok(bpa, PAGE_SIZE)) {
                free_pages(bp, 0);
                return -ERANGE;
            }
            q->rx_pages[i] = bp;
        }
    }

    if (tx) {
        struct page *tp = alloc_pages(0, MIGRATE_UNMOVABLE);
        u8 *tva;
        u64 tpa;

        if (!tp)
            return -ENOMEM;
        tva = page_address(tp);
        memset(tva, 0, PAGE_SIZE);
        tpa = __pa(tva);
        if (!mt7922_phys32_ok(tpa, PAGE_SIZE)) {
            free_pages(tp, 0);
            return -ERANGE;
        }
        q->tx_page = tp;
        q->tx_phys = tpa;
        q->tx_buf = tva;
    }

    return 0;
}

static void mt7922_ring_reset(struct mt7922_dev *dev,
                              struct mt7922_queue *q)
{
    u32 dma_idx;

    for (u32 i = 0; i < q->ndesc; i++) {
        q->desc[i].buf0 = 0;
        q->desc[i].buf1 = 0;
        q->desc[i].info = 0;
        q->desc[i].ctrl = MT_DMA_CTL_DMA_DONE;
    }
    mt7922_queue_reg_wr(dev, q, MT_RING_REG_CPU_IDX, 0);
    mt7922_queue_reg_wr(dev, q, MT_RING_REG_DMA_IDX, 0);
    mt7922_queue_reg_wr(dev, q, MT_RING_REG_SIZE, q->ndesc);
    mt7922_queue_reg_wr(dev, q, MT_RING_REG_DESC_BASE,
                        (u32)q->desc_phys);
    __sync_synchronize();

    dma_idx = mt7922_queue_reg(dev, q, MT_RING_REG_DMA_IDX);
    if (dma_idx >= q->ndesc)
        dma_idx = 0;
    q->head = dma_idx;
    q->tail = dma_idx;
    q->queued = 0;
}

static void mt7922_rx_fill(struct mt7922_dev *dev, struct mt7922_queue *q)
{
    while (q->queued < q->ndesc - 1) {
        u32 idx = q->head;
        struct mt7922_desc *d = &q->desc[idx];
        u64 pa = __pa(page_address(q->rx_pages[idx]));

        d->buf0 = (u32)pa;
        d->buf1 = 0;
        d->info = 0;
        __sync_synchronize();
        d->ctrl = q->buf_size << MT_DMA_CTL_SD_LEN0_SHIFT;
        q->head = (idx + 1) % q->ndesc;
        q->queued++;
    }
    __sync_synchronize();
    mt7922_queue_reg_wr(dev, q, MT_RING_REG_CPU_IDX, q->head);
}

void mt7922_dma_cleanup(struct mt7922_dev *dev)
{
    struct mt7922_queue *qs[5] = {
        &dev->tx_wm, &dev->tx_fwdl, &dev->rx_evt, &dev->rx_wa,
        &dev->rx_data,
    };

    /* Stop DMA before freeing any descriptor/buffer pages. */
    if (dev->mmio)
        mt7922_rmw(dev, MT_WFDMA0_GLO_CFG,
                   MT_WFDMA0_GLO_CFG_TX_DMA_EN |
                   MT_WFDMA0_GLO_CFG_RX_DMA_EN, 0);

    for (u32 k = 0; k < 5; k++) {
        struct mt7922_queue *q = qs[k];

        for (u32 i = 0; i < q->ndesc && i < MT7922_RX_MAX_DESC; i++) {
            if (q->rx_pages[i]) {
                free_pages(q->rx_pages[i], 0);
                q->rx_pages[i] = NULL;
            }
        }
        if (q->desc_page) {
            free_pages(q->desc_page, q->desc_order);
            q->desc_page = NULL;
        }
        if (q->tx_page) {
            free_pages(q->tx_page, 0);
            q->tx_page = NULL;
        }
        memset(q, 0, sizeof(*q));
    }
}

static int mt7922_dma_disable(struct mt7922_dev *dev, bool force)
{
    u32 glo_clear = MT_WFDMA0_GLO_CFG_TX_DMA_EN |
                    MT_WFDMA0_GLO_CFG_RX_DMA_EN |
                    MT_WFDMA0_GLO_CFG_CSR_DISP_BASE_PTR_CHAIN_EN |
                    MT_WFDMA0_GLO_CFG_OMIT_TX_INFO |
                    MT_WFDMA0_GLO_CFG_OMIT_RX_INFO |
                    MT_WFDMA0_GLO_CFG_OMIT_RX_INFO_PFET2;

    mt7922_rmw(dev, MT_WFDMA0_GLO_CFG, glo_clear, 0);

    if (!mt7922_reg_poll(dev, MT_WFDMA0_GLO_CFG,
                         MT_WFDMA0_GLO_CFG_TX_DMA_BUSY |
                         MT_WFDMA0_GLO_CFG_RX_DMA_BUSY,
                         0, 100))
        return -ETIMEDOUT;

    mt7922_rmw(dev, MT_WFDMA0_GLO_CFG_EXT0,
               MT_WFDMA0_GLO_CFG_EXT0_CSR_TX_DMASHDL_EN, 0);
    mt7922_rmw(dev, MT_DMASHDL_SW_CONTROL, 0,
               MT_DMASHDL_DMASHDL_BYPASS);

    if (force) {
        u32 rst = MT_WFDMA0_RST_DMASHDL_ALL_RST |
                  MT_WFDMA0_RST_LOGIC_RST;

        mt7922_rmw(dev, MT_WFDMA0_RST, rst, 0);
        mt7922_rmw(dev, MT_WFDMA0_RST, rst, rst);
    }
    return 0;
}

static void mt7922_dma_prefetch(struct mt7922_dev *dev)
{
    /* MT7921/MT7922 layout (mt792x_dma_prefetch default branch). */
    mt7922_wr(dev, MT_WFDMA0_RX_RING0_EXT_CTRL, (0x000u << 16) | 0x4);
    mt7922_wr(dev, MT_WFDMA0_RX_RING2_EXT_CTRL, (0x040u << 16) | 0x4);
    mt7922_wr(dev, MT_WFDMA0_RX_RING3_EXT_CTRL, (0x080u << 16) | 0x4);
    mt7922_wr(dev, MT_WFDMA0_RX_RING4_EXT_CTRL, (0x0c0u << 16) | 0x4);
    mt7922_wr(dev, MT_WFDMA0_RX_RING5_EXT_CTRL, (0x100u << 16) | 0x4);

    mt7922_wr(dev, MT_WFDMA0_TX_RING0_EXT_CTRL, (0x140u << 16) | 0x4);
    mt7922_wr(dev, MT_WFDMA0_TX_RING1_EXT_CTRL, (0x180u << 16) | 0x4);
    mt7922_wr(dev, MT_WFDMA0_TX_RING2_EXT_CTRL, (0x1c0u << 16) | 0x4);
    mt7922_wr(dev, MT_WFDMA0_TX_RING3_EXT_CTRL, (0x200u << 16) | 0x4);
    mt7922_wr(dev, MT_WFDMA0_TX_RING4_EXT_CTRL, (0x240u << 16) | 0x4);
    mt7922_wr(dev, MT_WFDMA0_TX_RING5_EXT_CTRL, (0x280u << 16) | 0x4);
    mt7922_wr(dev, MT_WFDMA0_TX_RING6_EXT_CTRL, (0x2c0u << 16) | 0x4);
    mt7922_wr(dev, MT_WFDMA0_TX_RING16_EXT_CTRL, (0x340u << 16) | 0x4);
    mt7922_wr(dev, MT_WFDMA0_TX_RING17_EXT_CTRL, (0x380u << 16) | 0x4);
}

static int mt7922_dma_enable(struct mt7922_dev *dev)
{
    u32 glo = MT_WFDMA0_GLO_CFG_TX_WB_DDONE |
              MT_WFDMA0_GLO_CFG_FIFO_LITTLE_ENDIAN |
              MT_WFDMA0_GLO_CFG_CLK_GAT_DIS |
              MT_WFDMA0_GLO_CFG_OMIT_TX_INFO |
              MT_WFDMA0_GLO_CFG_DMA_SIZE_3 |
              MT_WFDMA0_GLO_CFG_FIFO_DIS_CHECK |
              MT_WFDMA0_GLO_CFG_RX_WB_DDONE |
              MT_WFDMA0_GLO_CFG_CSR_DISP_BASE_PTR_CHAIN_EN |
              MT_WFDMA0_GLO_CFG_OMIT_RX_INFO_PFET2;

    mt7922_dma_prefetch(dev);
    mt7922_wr(dev, MT_WFDMA0_RST_DTX_PTR, ~0u);
    mt7922_wr(dev, MT_WFDMA0_PRI_DLY_INT_CFG0, 0);

    mt7922_rmw(dev, MT_WFDMA0_GLO_CFG, 0, glo);
    mt7922_rmw(dev, MT_WFDMA0_GLO_CFG, 0,
               MT_WFDMA0_GLO_CFG_TX_DMA_EN |
               MT_WFDMA0_GLO_CFG_RX_DMA_EN);
    mt7922_rmw(dev, MT_WFDMA_DUMMY_CR, 0, MT_WFDMA_NEED_REINIT);

    /* Interrupts stay masked: this milestone polls the rings directly. */
    mt7922_wr(dev, MT_WFDMA0_HOST_INT_ENA, 0);
    return 0;
}

int mt7922_dma_init(struct mt7922_dev *dev)
{
    struct mt7922_queue *qs[5] = {
        &dev->tx_wm, &dev->tx_fwdl, &dev->rx_evt, &dev->rx_wa,
        &dev->rx_data,
    };
    int ret;

    for (u32 k = 0; k < 5; k++) {
        memset(qs[k], 0, sizeof(*qs[k]));
    }

    ret = mt7922_dma_disable(dev, true);
    if (ret) {
        pr_err("[mt7921e] dma disable timeout\n");
        return ret;
    }

    /* MCU command to WM: ring 17 of the TX ring table. */
    ret = mt7922_alloc_desc_ring(dev, &dev->tx_wm,
                                 MT7921_TX_MCU_RING_SIZE,
                                 MT_TX_RING_BASE +
                                     MT7921_TXQ_MCU_WM * MT_RING_STRIDE,
                                 0, false, true);
    if (ret)
        goto fail;
    /* Firmware download (FW_SCATTER) queue: ring 16. */
    ret = mt7922_alloc_desc_ring(dev, &dev->tx_fwdl,
                                 MT7921_TX_FWDL_RING_SIZE,
                                 MT_TX_RING_BASE +
                                     MT7921_TXQ_FWDL * MT_RING_STRIDE,
                                 0, false, true);
    if (ret)
        goto fail;
    /* Event ring before/around firmware download: ring 0. */
    ret = mt7922_alloc_desc_ring(dev, &dev->rx_evt,
                                 MT7921_RX_MCU_RING_SIZE,
                                 MT_RX_EVENT_RING_BASE, MT_RX_BUF_SIZE,
                                 true, false);
    if (ret)
        goto fail;
    /* Event ring used after firmware download: ring 4 (0x540). */
    ret = mt7922_alloc_desc_ring(dev, &dev->rx_wa,
                                 MT7921_RX_MCU_WA_RING_SIZE,
                                 MT_RX_MCU_WA_RING_BASE, MT_RX_BUF_SIZE,
                                 true, false);
    if (ret)
        goto fail;
    /* RX data ring (band0, ring base 0x520): beacons/probe responses and
     * later associated 802.11 data frames are delivered here. */
    ret = mt7922_alloc_desc_ring(dev, &dev->rx_data,
                                 MT7922_RX_DATA_RING_SIZE,
                                 MT_RX_DATA_RING_BASE, MT_RX_BUF_SIZE,
                                 true, false);
    if (ret)
        goto fail;

    mt7922_ring_reset(dev, &dev->tx_wm);
    mt7922_ring_reset(dev, &dev->tx_fwdl);
    mt7922_ring_reset(dev, &dev->rx_evt);
    mt7922_rx_fill(dev, &dev->rx_evt);
    mt7922_ring_reset(dev, &dev->rx_wa);
    mt7922_rx_fill(dev, &dev->rx_wa);
    mt7922_ring_reset(dev, &dev->rx_data);
    mt7922_rx_fill(dev, &dev->rx_data);

    ret = mt7922_dma_enable(dev);
    if (ret)
        goto fail;
    return 0;

fail:
    mt7922_dma_cleanup(dev);
    return ret;
}

static bool mt7922_wait_dma_idx(struct mt7922_dev *dev,
                                struct mt7922_queue *q, u32 timeout_ms)
{
    u64 deadline = time_uptime_ms() + timeout_ms;

    for (;;) {
        u32 idx = mt7922_queue_reg(dev, q, MT_RING_REG_DMA_IDX);

        if (idx == q->head)
            return true;
        if (time_uptime_ms() >= deadline)
            return false;
        cpu_relax();
    }
}

int mt7922_tx_send(struct mt7922_dev *dev, struct mt7922_queue *q,
                   const void *data, u32 len)
{
    u32 idx;
    struct mt7922_desc *d;

    if (!q || !q->desc || !q->tx_page || !q->tx_buf)
        return -EINVAL;
    if (!len || len > PAGE_SIZE)
        return -EINVAL;

    /* Serialized transport: wait until any previous descriptor is done. */
    if (q->queued) {
        if (!mt7922_wait_dma_idx(dev, q, 2000))
            return -ETIMEDOUT;
        q->tail = q->head;
        q->queued = 0;
    }

    memcpy(q->tx_buf, data, len);
    __sync_synchronize();

    idx = q->head;
    d = &q->desc[idx];
    d->buf0 = (u32)q->tx_phys;
    d->buf1 = 0;
    d->info = 0;
    __sync_synchronize();
    d->ctrl = (len << MT_DMA_CTL_SD_LEN0_SHIFT) |
              MT_DMA_CTL_LAST_SEC0;
    q->head = (idx + 1) % q->ndesc;
    q->queued++;
    __sync_synchronize();
    mt7922_queue_reg_wr(dev, q, MT_RING_REG_CPU_IDX, q->head);

    if (!mt7922_wait_dma_idx(dev, q, 2000)) {
        pr_err("[mt7921e] tx ring timeout reg=0x%x\n", q->reg_ofs);
        return -ETIMEDOUT;
    }
    q->tail = q->head;
    q->queued = 0;
    return 0;
}

static u32 mt7922_rx_process(struct mt7922_dev *dev, struct mt7922_queue *q,
                             void (*cb)(void *ctx, const u8 *data, u32 len),
                             void *ctx)
{
    u32 done = 0;

    while (q->queued > 0) {
        u32 idx = q->tail;
        struct mt7922_desc *d = &q->desc[idx];
        u32 ctrl = *(volatile u32 *)&d->ctrl;
        u32 len;
        const u8 *data;
        u32 hidx;
        struct mt7922_desc *hd;
        struct page *pg;

        if (!(ctrl & MT_DMA_CTL_DMA_DONE))
            break;
        len = (ctrl >> MT_DMA_CTL_SD_LEN0_SHIFT) &
              MT_DMA_CTL_SD_LEN0_MASK;
        if (len > q->buf_size)
            len = q->buf_size;
        __sync_synchronize();
        data = (const u8 *)page_address(q->rx_pages[idx]);
        cb(ctx, data, len);

        q->tail = (idx + 1) % q->ndesc;
        q->queued--;

        /* Refill the spare descriptor slot at head with its own buffer. */
        hidx = q->head;
        hd = &q->desc[hidx];
        pg = q->rx_pages[hidx];
        hd->buf0 = (u32)__pa(page_address(pg));
        hd->buf1 = 0;
        hd->info = 0;
        __sync_synchronize();
        hd->ctrl = q->buf_size << MT_DMA_CTL_SD_LEN0_SHIFT;
        q->head = (hidx + 1) % q->ndesc;
        q->queued++;
        __sync_synchronize();
        mt7922_queue_reg_wr(dev, q, MT_RING_REG_CPU_IDX, q->head);
        done++;
    }
    return done;
}

int mt7922_pump_rx(struct mt7922_dev *dev,
                   void (*cb)(void *ctx, const u8 *data, u32 len), void *ctx)
{
    u32 n = 0;

    if (dev->rx_evt.desc)
        n += mt7922_rx_process(dev, &dev->rx_evt, cb, ctx);
    if (dev->rx_wa.desc)
        n += mt7922_rx_process(dev, &dev->rx_wa, cb, ctx);
    if (dev->rx_data.desc)
        n += mt7922_rx_process(dev, &dev->rx_data, cb, ctx);
    return (int)n;
}
