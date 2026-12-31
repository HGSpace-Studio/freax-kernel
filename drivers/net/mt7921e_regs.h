/* SPDX-License-Identifier: BSD-3-Clause-Clear */
/* Copyright (C) 2020 MediaTek Inc.
 * Copyright (C) 2023 MediaTek Inc.
 * Ported from Linux drivers/net/wireless/mediatek/mt76:
 *   mt7921/regs.h, mt792x_regs.h, mt792x_dma.c, mt7921/pci.c
 * for the Freax MT7922 (14c3:0616) PCIe bring-up driver.
 */
#ifndef FREAX_MT7921E_REGS_H
#define FREAX_MT7921E_REGS_H

/* WFDMA0 (BAR0 direct window, mapped through the MT7922 register map) */
#define MT_WFDMA0_BASE			0xd4000
#define MT_WFDMA0(ofs)			(MT_WFDMA0_BASE + (ofs))

#define MT_WFDMA0_RST			MT_WFDMA0(0x100)
#define MT_WFDMA0_RST_LOGIC_RST		(1u << 4)
#define MT_WFDMA0_RST_DMASHDL_ALL_RST	(1u << 5)

#define MT_WFDMA0_HOST_INT_STA		MT_WFDMA0(0x200)
#define MT_WFDMA0_HOST_INT_ENA		MT_WFDMA0(0x204)
#define HOST_RX_DONE_INT_ENA0		(1u << 0)
#define HOST_RX_DONE_INT_ENA2		(1u << 2)
#define HOST_RX_DONE_INT_ENA4		(1u << 22)
#define HOST_TX_DONE_INT_ENA16		(1u << 26)
#define HOST_TX_DONE_INT_ENA17		(1u << 27)
#define MT_INT_RX_DONE_DATA		HOST_RX_DONE_INT_ENA2
#define MT_INT_RX_DONE_WM		HOST_RX_DONE_INT_ENA0
#define MT_INT_RX_DONE_WM2		HOST_RX_DONE_INT_ENA4
#define MT_INT_TX_DONE_FWDL		HOST_TX_DONE_INT_ENA16
#define MT_INT_TX_DONE_MCU_WM		HOST_TX_DONE_INT_ENA17

#define MT_WFDMA0_GLO_CFG		MT_WFDMA0(0x208)
#define MT_WFDMA0_GLO_CFG_TX_DMA_EN		(1u << 0)
#define MT_WFDMA0_GLO_CFG_TX_DMA_BUSY		(1u << 1)
#define MT_WFDMA0_GLO_CFG_RX_DMA_EN		(1u << 2)
#define MT_WFDMA0_GLO_CFG_RX_DMA_BUSY		(1u << 3)
#define MT_WFDMA0_GLO_CFG_DMA_SIZE_3		(3u << 4)
#define MT_WFDMA0_GLO_CFG_TX_WB_DDONE		(1u << 6)
#define MT_WFDMA0_GLO_CFG_FIFO_DIS_CHECK	(1u << 11)
#define MT_WFDMA0_GLO_CFG_FIFO_LITTLE_ENDIAN	(1u << 12)
#define MT_WFDMA0_GLO_CFG_RX_WB_DDONE		(1u << 13)
#define MT_WFDMA0_GLO_CFG_CSR_DISP_BASE_PTR_CHAIN_EN (1u << 15)
#define MT_WFDMA0_GLO_CFG_OMIT_RX_INFO_PFET2	(1u << 21)
#define MT_WFDMA0_GLO_CFG_OMIT_RX_INFO		(1u << 27)
#define MT_WFDMA0_GLO_CFG_OMIT_TX_INFO		(1u << 28)
#define MT_WFDMA0_GLO_CFG_CLK_GAT_DIS		(1u << 30)

#define MT_WFDMA0_RST_DTX_PTR		MT_WFDMA0(0x20c)
#define MT_WFDMA0_GLO_CFG_EXT0		MT_WFDMA0(0x2b0)
#define MT_WFDMA0_GLO_CFG_EXT0_CSR_TX_DMASHDL_EN (1u << 6)
#define MT_WFDMA0_PRI_DLY_INT_CFG0	MT_WFDMA0(0x2f0)

#define MT_WFDMA0_TX_RING0_EXT_CTRL	MT_WFDMA0(0x600)
#define MT_WFDMA0_TX_RING1_EXT_CTRL	MT_WFDMA0(0x604)
#define MT_WFDMA0_TX_RING2_EXT_CTRL	MT_WFDMA0(0x608)
#define MT_WFDMA0_TX_RING3_EXT_CTRL	MT_WFDMA0(0x60c)
#define MT_WFDMA0_TX_RING4_EXT_CTRL	MT_WFDMA0(0x610)
#define MT_WFDMA0_TX_RING5_EXT_CTRL	MT_WFDMA0(0x614)
#define MT_WFDMA0_TX_RING6_EXT_CTRL	MT_WFDMA0(0x618)
#define MT_WFDMA0_TX_RING16_EXT_CTRL	MT_WFDMA0(0x640)
#define MT_WFDMA0_TX_RING17_EXT_CTRL	MT_WFDMA0(0x644)

#define MT_WFDMA0_RX_RING0_EXT_CTRL	MT_WFDMA0(0x680)
#define MT_WFDMA0_RX_RING2_EXT_CTRL	MT_WFDMA0(0x688)
#define MT_WFDMA0_RX_RING3_EXT_CTRL	MT_WFDMA0(0x68c)
#define MT_WFDMA0_RX_RING4_EXT_CTRL	MT_WFDMA0(0x690)
#define MT_WFDMA0_RX_RING5_EXT_CTRL	MT_WFDMA0(0x694)

#define MT_TX_RING_BASE			MT_WFDMA0(0x300)
#define MT_RX_EVENT_RING_BASE		MT_WFDMA0(0x500)
#define MT_RX_DATA_RING_BASE		MT_WFDMA0(0x520)
#define MT_RX_MCU_WA_RING_BASE		MT_WFDMA0(0x540)

/* Ring entry layout (struct mt76_queue_regs) */
#define MT_RING_REG_DESC_BASE		0x00
#define MT_RING_REG_SIZE		0x04
#define MT_RING_REG_CPU_IDX		0x08
#define MT_RING_REG_DMA_IDX		0x0c
#define MT_RING_STRIDE			0x10

#define MT_DMA_CTL_SD_LEN0_SHIFT	16
#define MT_DMA_CTL_SD_LEN0_MASK		0x3fffu
#define MT_DMA_CTL_LAST_SEC0		(1u << 30)
#define MT_DMA_CTL_DMA_DONE		(1u << 31)

/* MCU power/own registers */
#define MT_CONN_ON_LPCTL		0x7c060010
#define PCIE_LPCR_HOST_SET_OWN		(1u << 0)
#define PCIE_LPCR_HOST_CLR_OWN		(1u << 1)
#define PCIE_LPCR_HOST_OWN_SYNC		(1u << 2)

#define MT_CONN_ON_MISC			0x7c0600f0
#define MT_TOP_MISC_FW_STATE		0x7u
#define MT_TOP_MISC2_FW_PWR_ON		(1u << 0)
#define MT_TOP_MISC2_FW_N9_RDY		0x3u

#define MT_TOP_LPCR_HOST_BAND0		0x18060010
#define MT_TOP_LPCR_HOST_FW_OWN		(1u << 0)
#define MT_TOP_LPCR_HOST_DRV_OWN	(1u << 1)

#define MT_WFSYS_SW_RST_B		0x18000140
#define WFSYS_SW_RST_B			(1u << 0)
#define WFSYS_SW_INIT_DONE		(1u << 4)

/* L1 remap window */
#define MT_INFRA_CFG_BASE		0xfe000
#define MT_HIF_REMAP_L1			(MT_INFRA_CFG_BASE + 0x24c)
#define MT_HIF_REMAP_L1_MASK		0x0000ffffu
#define MT_HIF_REMAP_L1_OFFSET_MASK	0x0000ffffu
#define MT_HIF_REMAP_L1_BASE_MASK	0xffff0000u
#define MT_HIF_REMAP_BASE_L1		0x40000

/* PCIe MAC */
#define MT_PCIE_MAC_BASE		0x10000
#define MT_PCIE_MAC_INT_ENABLE		(MT_PCIE_MAC_BASE + 0x188)
#define MT_PCIE_MAC_PM			(MT_PCIE_MAC_BASE + 0x194)
#define MT_PCIE_MAC_PM_L0S_DIS		(1u << 8)

/* Chip id */
#define MT_HW_BOUND			0x70010020
#define MT_HW_CHIPID			0x70010200
#define MT_HW_REV			0x70010204

/* MDP (MAC data path) RX configuration */
#define MT_MDP_BASE			0x820cd000
#define MT_MDP(ofs)			(MT_MDP_BASE + (ofs))
#define MT_MDP_DCR0			MT_MDP(0x000)
#define MT_MDP_DCR0_DAMSDU_EN		(1u << 15)
#define MT_MDP_DCR0_RX_HDR_TRANS_EN	(1u << 19)
#define MT_MDP_DCR1			MT_MDP(0x004)
#define MT_MDP_DCR1_MAX_RX_LEN		0x0000fff8u

/* SW define mode */
#define MT_SWDEF_BASE			0x41f200
#define MT_SWDEF_MODE			(MT_SWDEF_BASE + 0x3c)
#define MT_SWDEF_NORMAL_MODE		0

/* DMASHDL */
#define MT_DMA_SHDL(ofs)		(0x7c026000 + (ofs))
#define MT_DMASHDL_SW_CONTROL		MT_DMA_SHDL(0x004)
#define MT_DMASHDL_DMASHDL_BYPASS	(1u << 28)

/* MCU WFDMA dummy register */
#define MT_MCU_WFDMA0_BASE		0x54000000
#define MT_WFDMA_DUMMY_CR		(MT_MCU_WFDMA0_BASE + 0x120)
#define MT_WFDMA_NEED_REINIT		(1u << 1)

/* Queue indices and sizes (mt7921/mt7921.h) */
#define MT7921_TX_RING_SIZE		2048u
#define MT7921_TX_MCU_RING_SIZE		256u
#define MT7921_TX_FWDL_RING_SIZE	128u
#define MT7921_RX_RING_SIZE		1536u
#define MT7921_RX_MCU_RING_SIZE		8u
#define MT7921_RX_MCU_WA_RING_SIZE	512u

#define MT7921_TXQ_BAND0		0u
#define MT7921_TXQ_FWDL			16u
#define MT7921_TXQ_MCU_WM		17u

#define MT_RX_BUF_SIZE			2048u

/* Firmware download / MCU commands (mt76_connac_mcu.h) */
#define MCU_CMD_TARGET_ADDRESS_LEN_REQ	0x01u
#define MCU_CMD_FW_START_REQ		0x02u
#define MCU_CMD_NIC_POWER_CTRL		0x04u
#define MCU_CMD_PATCH_START_REQ		0x05u
#define MCU_CMD_PATCH_FINISH_REQ	0x07u
#define MCU_CMD_PATCH_SEM_CONTROL	0x10u
#define MCU_CMD_EXT_CID			0xedu
#define MCU_CMD_FW_SCATTER		0xeeu
#define MCU_CE_CMD_GET_NIC_CAPAB	0x8au

/* MCU command field encoding (mt76_connac_mcu.h __MCU_CMD_FIELD_*). */
#define MCU_CMD_FIELD_QUERY		(1u << 16)
#define MCU_CMD_FIELD_UNI		(1u << 17)
#define MCU_CMD_FIELD_CE		(1u << 18)
#define MCU_CMD_FIELD_WA		(1u << 19)
#define MCU_CMD_ACK			(1u << 0)
#define MCU_CMD_UNI			(1u << 1)
#define MCU_CMD_SET			(1u << 2)
#define MCU_CMD_UNI_EXT_ACK		(MCU_CMD_ACK | MCU_CMD_UNI | MCU_CMD_SET)
#define MCU_CMD_UNI_QUERY_ACK		(MCU_CMD_ACK | MCU_CMD_UNI)
#define MCU_CMD_EXT(id)			(MCU_CMD_EXT_CID | ((u32)(id) << 8))

/* Offload / CE MCU commands (mt76_connac_mcu.h MCU_CE_CMD_*). */
#define MCU_CE_CMD_START_HW_SCAN	0x03u
#define MCU_CE_CMD_SET_RX_FILTER	0x0au
#define MCU_CE_CMD_SET_CHAN_DOMAIN	0x0fu
#define MCU_CE_CMD_CANCEL_HW_SCAN	0x1bu

/* Extended MCU commands used by the staged basic radio control. */
#define MCU_EXT_CMD_ID_RADIO_ON_OFF_CTRL 0x05u
#define MCU_EXT_CMD_CHANNEL_SWITCH	0x08u
#define MCU_EXT_CMD_MAC_INIT_CTRL	0x46u
#define MCU_EXT_CMD_SET_RX_PATH		0x4eu

/* Unified (UNI) MCU commands (mt76_connac_mcu.h MCU_UNI_CMD_*).
 * Note: MCU_UNI_CMD_SCAN_REQ (0x16) is used by connac3 parts (MT7925+);
 * MT7921/MT7922/MT7920 (connac2) start scans with MCU_CE_CMD_START_HW_SCAN
 * and struct mt76_connac_hw_scan_req, matching mt76_connac_mcu_hw_scan(). */
#define MCU_UNI_CMD_DEV_INFO_UPDATE	0x01u
#define MCU_UNI_CMD_BSS_INFO_UPDATE	0x02u
#define MCU_UNI_CMD_STA_REC_UPDATE	0x03u
#define MCU_UNI_CMD_SUSPEND		0x05u
#define MCU_UNI_CMD_OFFLOAD		0x06u
#define MCU_UNI_CMD_HIF_CTRL		0x07u
#define MCU_UNI_CMD_BAND_CONFIG		0x08u
#define MCU_UNI_CMD_SCAN_REQ		0x16u
#define MCU_UNI_CMD_CHANNEL_SWITCH	0x34u
#define MT7922_UNI_CMD(id)		(MCU_CMD_FIELD_UNI | (u32)(id))

/* Unsolicited MCU event ids (mt76_connac_mcu.h event tables). */
#define MCU_EVENT_LP_INFO		0x07u
#define MCU_EVENT_SCAN_DONE		0x0du
#define MCU_EVENT_TX_DONE		0x0fu
#define MCU_EVENT_BSS_BEACON_LOSS	0x13u
#define MCU_EVENT_SCHED_SCAN_DONE	0x23u
#define MCU_EVENT_DBG_MSG		0x27u
#define MCU_EVENT_RSSI_NOTIFY		0x96u
#define MCU_EVENT_COREDUMP		0xf0u
#define MCU_EXT_EVENT_RATE_REPORT	0x87u

/* Unified event ids. */
#define MCU_UNI_EVENT_RESULT		0x01u
#define MCU_UNI_EVENT_HIF_CTRL		0x03u
#define MCU_UNI_EVENT_COREDUMP		0x0au
#define MCU_UNI_EVENT_BSS_BEACON_LOSS	0x0cu
#define MCU_UNI_EVENT_SCAN_DONE		0x0eu
#define MCU_UNI_EVENT_ROC		0x27u
#define MCU_UNI_EVENT_NIC_CAPAB		0x43u

/* MCU event option bit: unsolicited event (MCU_UNI_CMD_UNSOLICITED_EVENT). */
#define MCU_EVENT_OPT_UNSOLICITED	(1u << 2)

/* Scan filter bits (mt7921/mt7921.h) and scan_func bits. */
#define MT7922_FILTER_FCSFAIL		(1u << 2)
#define MT7922_FILTER_CONTROL		(1u << 5)
#define MT7922_FILTER_OTHER_BSS		(1u << 6)
#define MT7922_FILTER_ENABLE		(1u << 31)
#define MT7922_SCAN_FUNC_RANDOM_MAC	(1u << 0)
#define MT7922_SCAN_FUNC_SPLIT_SCAN	(1u << 5)

/* Radio LED control values (mt7921/mt7921.h EXT_CMD_RADIO_*). */
#define MT7922_RADIO_LED_CTRL_ENABLE	0x1u
#define MT7922_RADIO_ON_LED		0x2u
#define MT7922_RADIO_OFF_LED		0x3u

/* RX packet type / RXD normal header bits used by the scan frame parser. */
#define MT7922_PKT_TYPE_NORMAL		2u
#define MT7922_PKT_TYPE_RX_EVENT	7u
#define MT7922_PKT_TYPE_NORMAL_MCU	8u
#define MT7922_RXD1_GROUP_1		(1u << 11)
#define MT7922_RXD1_GROUP_2		(1u << 12)
#define MT7922_RXD1_GROUP_3		(1u << 13)
#define MT7922_RXD1_GROUP_4		(1u << 14)
#define MT7922_RXD1_GROUP_5		(1u << 15)
#define MT7922_RXD1_BAND_IDX		(1u << 28)
#define MT7922_RXD2_HDR_OFFSET_SHIFT	14
#define MT7922_RXD2_HDR_OFFSET_MASK	0x3u
#define MT7922_RXD3_CH_FREQ_SHIFT	8
#define MT7922_RXD3_CH_FREQ_MASK	0xffu
#define MT7922_PRXV_RCPI_BYTES		4u

#define MT7922_PATCH_NAME "mediatek/WIFI_MT7922_patch_mcu_1_1_hdr.bin"
#define MT7922_RAM_NAME   "mediatek/WIFI_RAM_CODE_MT7922_1.bin"

#endif /* FREAX_MT7921E_REGS_H */
