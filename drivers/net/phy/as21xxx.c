// SPDX-License-Identifier: GPL-2.0
/*
 * Aeonsemi AS21XXxX PHY Driver
 *
 * Author: Christian Marangi <ansuelsmth@gmail.com>
 */

#include <linux/bitfield.h>
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/hwmon.h>
#include <linux/jiffies.h>
#include <linux/kstrtox.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/phy.h>
#include <linux/sysfs.h>

#define VEND1_GLB_REG_CPU_RESET_ADDR_LO_BASEADDR 0x3
#define VEND1_GLB_REG_CPU_RESET_ADDR_HI_BASEADDR 0x4

#define VEND1_GLB_REG_CPU_CTRL		0xe
#define   VEND1_GLB_CPU_CTRL_MASK	GENMASK(4, 0)

#define VEND1_FW_START_ADDR		0x100

#define VEND1_GLB_REG_MDIO_INDIRECT_ADDRCMD 0x101
#define VEND1_GLB_REG_MDIO_INDIRECT_LOAD 0x102

#define VEND1_GLB_REG_MDIO_INDIRECT_STATUS 0x103

#define VEND1_PTP_CLK			0x142
#define   VEND1_PTP_CLK_EN		BIT(6)

#define VEND1_SPEED_STATUS		0x4002
#define   VEND1_SPEED_MASK		GENMASK(7, 0)
#define   VEND1_SPEED_10000		FIELD_PREP_CONST(VEND1_SPEED_MASK, 0x3)
#define   VEND1_SPEED_5000		FIELD_PREP_CONST(VEND1_SPEED_MASK, 0x5)
#define   VEND1_SPEED_2500		FIELD_PREP_CONST(VEND1_SPEED_MASK, 0x9)
#define   VEND1_SPEED_1000		FIELD_PREP_CONST(VEND1_SPEED_MASK, 0x10)
#define   VEND1_SPEED_100		FIELD_PREP_CONST(VEND1_SPEED_MASK, 0x20)
#define   VEND1_SPEED_10		FIELD_PREP_CONST(VEND1_SPEED_MASK, 0x0)

#define VEND1_IPC_CMD			0x5801
#define   AEON_IPC_CMD_PARITY		BIT(15)
#define   AEON_IPC_CMD_SIZE		GENMASK(10, 6)
#define   AEON_IPC_CMD_OPCODE		GENMASK(5, 0)

#define IPC_CMD_NOOP			0x0  /* Do nothing */
#define IPC_CMD_INFO			0x1  /* Get Firmware Version */
#define IPC_CMD_SYS_CPU			0x2  /* SYS_CPU */
#define IPC_CMD_BULK_DATA		0xa  /* Pass bulk data in ipc registers. */
#define IPC_CMD_BULK_WRITE		0xc  /* Write bulk data to memory */
#define IPC_CMD_CFG_PARAM		0x1a /* Write config parameters to memory */
#define IPC_CMD_NG_TESTMODE		0x1b /* Set NG test mode and tone */
#define IPC_CMD_TEMP_MON		0x15 /* Temperature monitoring function */
#define IPC_CMD_SET_LED			0x23 /* Set led */

#define VEND1_IPC_STS			0x5802
#define   AEON_IPC_STS_PARITY		BIT(15)
#define   AEON_IPC_STS_SIZE		GENMASK(14, 10)
#define   AEON_IPC_STS_OPCODE		GENMASK(9, 4)
#define   AEON_IPC_STS_STATUS		GENMASK(3, 0)
#define   AEON_IPC_STS_STATUS_RCVD	FIELD_PREP_CONST(AEON_IPC_STS_STATUS, 0x1)
#define   AEON_IPC_STS_STATUS_PROCESS	FIELD_PREP_CONST(AEON_IPC_STS_STATUS, 0x2)
#define   AEON_IPC_STS_STATUS_SUCCESS	FIELD_PREP_CONST(AEON_IPC_STS_STATUS, 0x4)
#define   AEON_IPC_STS_STATUS_ERROR	FIELD_PREP_CONST(AEON_IPC_STS_STATUS, 0x8)
#define   AEON_IPC_STS_STATUS_BUSY	FIELD_PREP_CONST(AEON_IPC_STS_STATUS, 0xe)
#define   AEON_IPC_STS_STATUS_READY	FIELD_PREP_CONST(AEON_IPC_STS_STATUS, 0xf)

#define VEND1_IPC_DATA0			0x5808
#define VEND1_IPC_DATA1			0x5809
#define VEND1_IPC_DATA2			0x580a
#define VEND1_IPC_DATA3			0x580b
#define VEND1_IPC_DATA4			0x580c
#define VEND1_IPC_DATA5			0x580d
#define VEND1_IPC_DATA6			0x580e
#define VEND1_IPC_DATA7			0x580f
#define VEND1_IPC_DATA(_n)		(VEND1_IPC_DATA0 + (_n))

/* Sub command of CMD_INFO */
#define IPC_INFO_VERSION		0x1

/* Sub command of CMD_SYS_CPU */
#define IPC_SYS_CPU_REBOOT		0x3
#define IPC_SYS_CPU_IMAGE_OFST		0x4
#define IPC_SYS_CPU_IMAGE_CHECK		0x5
#define IPC_SYS_CPU_PHY_ENABLE		0x6

/* Sub command of CMD_CFG_PARAM */
#define IPC_CFG_PARAM_DIRECT		0x4

/* CFG DIRECT sub command */
#define IPC_CFG_PARAM_DIRECT_NG_PHYCTRL	0x1
#define IPC_CFG_PARAM_DIRECT_CU_AN	0x2
#define IPC_CFG_PARAM_DIRECT_SDS_PCS	0x3
#define IPC_CFG_PARAM_DIRECT_AUTO_EEE	0x4
#define IPC_CFG_PARAM_DIRECT_SDS_PMA	0x5
#define IPC_CFG_PARAM_DIRECT_DPC_RA	0x6
#define IPC_CFG_PARAM_DIRECT_DPC_PKT_CHK 0x7
#define IPC_CFG_PARAM_DIRECT_DPC_SDS_WAIT_ETH 0x8
#define IPC_CFG_PARAM_DIRECT_WDT	0x9
#define IPC_CFG_PARAM_DIRECT_SDS_RESTART_AN 0xa
#define IPC_CFG_PARAM_DIRECT_TEMP_MON	0xb
#define IPC_CFG_PARAM_DIRECT_WOL	0xc

/* Sub command of CMD_TEMP_MON */
#define IPC_CMD_TEMP_MON_START		0x1
#define IPC_CMD_TEMP_MON_CFG		0x3
#define IPC_CMD_TEMP_MON_GET		0x4
#define IPC_CMD_TEMP_MON_CONTINUOUS	0x1

#define AS21XXX_MDIO_AN_C22		0xffe0
#define AS21XXX_AN_STATES1		0x8005
#define   AS21XXX_AN_STATES1_ARB_MASK	GENMASK(15, 12)
#define   AS21XXX_AN_STATE_LINK_GOOD	9

#define PHY_ID_AS21XXX			0x75009410
/* AS21xxx ID Legend
 * AS21x1xxB1
 *     ^ ^^
 *     | |J: Supports SyncE/PTP
 *     | |P: No SyncE/PTP support
 *     | 1: Supports 2nd Serdes
 *     | 2: Not 2nd Serdes support
 *     0: 10G, 5G, 2.5G
 *     5: 5G, 2.5G
 *     2: 2.5G
 */
#define PHY_ID_AS21011JB1		0x75009402
#define PHY_ID_AS21011PB1		0x75009412
#define PHY_ID_AS21010JB1		0x75009422
#define PHY_ID_AS21010PB1		0x75009432
#define PHY_ID_AS21511JB1		0x75009442
#define PHY_ID_AS21511PB1		0x75009452
#define PHY_ID_AS21510JB1		0x75009462
#define PHY_ID_AS21510PB1		0x75009472
#define PHY_ID_AS21210JB1		0x75009482
#define PHY_ID_AS21210PB1		0x75009492
#define PHY_VENDOR_AEONSEMI		0x75009400

#define AEON_MAX_LEDS			5
#define AEON_IPC_DELAY			10000
#define AEON_IPC_TIMEOUT		(AEON_IPC_DELAY * 100)
#define AEON_ID_DELAY			10000
#define AEON_ID_TIMEOUT			(AEON_ID_DELAY * 100)
#define AEON_IPC_DATA_NUM_REGISTERS	8
#define AEON_IPC_DATA_MAX		(AEON_IPC_DATA_NUM_REGISTERS * sizeof(u16))

#define AEON_BOOT_ADDR			0x1000
#define AEON_CPU_BOOT_ADDR		0x2000
#define AEON_CPU_CTRL_FW_LOAD		(BIT(4) | BIT(2) | BIT(1) | BIT(0))
#define AEON_CPU_CTRL_FW_START		BIT(0)

/* LED modes of IPC_CMD_SET_LED, in the firmware's numbering. The firmware
 * keeps one mode per LED and writes the LED registers (VEND1 0x1800 + 0x10 * n)
 * from it on every link change and from its link check, about once a second,
 * so a value the driver writes there is lost. With the link down the firmware
 * turns every LED off, whatever its mode.
 * FE: Fast-Ethernet (10/100)
 * GE: Gigabit-Ethernet (1000)
 * NG: New-Generation (2500/5000/10000)
 */
enum as21xxx_led_mode {
	AS21XXX_LED_MODE_OFF = 0,
	AS21XXX_LED_MODE_ON_NG_BLINK_ACT,
	AS21XXX_LED_MODE_ON_FE_GE_BLINK_ACT,
	AS21XXX_LED_MODE_ON_LINK,
	AS21XXX_LED_MODE_BLINK_ACT,
	AS21XXX_LED_MODE_ON_LINK_BLINK_ACT,
	AS21XXX_LED_MODE_ON_NG_BLINK_FE_GE,
	AS21XXX_LED_MODE_ON_FE_GE,
	AS21XXX_LED_MODE_ON_NG,
	AS21XXX_LED_MODE_ON_FULL_DUPLEX,
	AS21XXX_LED_MODE_ON_COLLISION,
	AS21XXX_LED_MODE_BLINK_TX,
	AS21XXX_LED_MODE_BLINK_RX,
	AS21XXX_LED_MODE_ON_2500,
	AS21XXX_LED_MODE_ON_1000,
	AS21XXX_LED_MODE_ON_5000,
	AS21XXX_LED_MODE_ON_LINK_BLINK_RX,
	AS21XXX_LED_MODE_ON_100,
	AS21XXX_LED_MODE_ON_10,
	AS21XXX_LED_MODE_ON_10000,
	AS21XXX_LED_MODE_ON_FD_BLINK_COLLISION,
	AS21XXX_LED_MODE_ON,
};

/* Blink rate of IPC_CMD_SET_LED, for every LED:
 * 1 15.625 Hz, 2 7.8125 Hz, 3 3.9063 Hz, 4 1.9531 Hz, 5 0.97656 Hz,
 * 6 0.48828 Hz
 */
#define AS21XXX_LED_BLINK_RATE		3

struct as21xxx_led_pattern_info {
	unsigned int pattern;
	u8 mode;
};

#define AS21XXX_WD_SNAP_LEN		256
#define AS21XXX_WD_RELOAD_MAX_S		1800

struct as21xxx_priv {
	bool parity_status;
	/* Protect concurrent IPC access */
	struct mutex ipc_lock;

	/* LED modes and active-low mask, sent with IPC_CMD_SET_LED */
	u8 led_mode[AEON_MAX_LEDS];
	u8 led_active_low;

	/* Link watchdog state, under phydev->lock (see as21xxx_link_wd()) */
	bool wd_down;
	bool wd_acted;
	unsigned long wd_down_since;
	unsigned int wd_next;
	unsigned int wd_reload_at;
	unsigned int wd_step;
	unsigned int wd_episodes;
	unsigned int wd_restarts;
	unsigned int wd_reloads;
	unsigned int wd_ipc_failures;
	unsigned int wd_requests;
	char wd_at_drop[AS21XXX_WD_SNAP_LEN];
	char wd_last[AS21XXX_WD_SNAP_LEN];
};

static unsigned int link_watchdog_restart_s = 120;
module_param(link_watchdog_restart_s, uint, 0644);
MODULE_PARM_DESC(link_watchdog_restart_s,
		 "Seconds a link has to be down before the link watchdog acts (0: watchdog off)");

static unsigned int link_watchdog_reload_s = 300;
module_param(link_watchdog_reload_s, uint, 0644);
MODULE_PARM_DESC(link_watchdog_reload_s,
		 "Seconds a link has to be down before the watchdog reloads the firmware, doubled after each reload up to 1800 (0: never reload)");

static struct as21xxx_led_pattern_info as21xxx_led_supported_pattern[] = {
	{
		.pattern = BIT(TRIGGER_NETDEV_LINK_10),
		.mode = AS21XXX_LED_MODE_ON_10
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_LINK_100),
		.mode = AS21XXX_LED_MODE_ON_100
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_LINK_1000),
		.mode = AS21XXX_LED_MODE_ON_1000
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_LINK_2500),
		.mode = AS21XXX_LED_MODE_ON_2500
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_LINK_5000),
		.mode = AS21XXX_LED_MODE_ON_5000
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_LINK_10000),
		.mode = AS21XXX_LED_MODE_ON_10000
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_LINK),
		.mode = AS21XXX_LED_MODE_ON_LINK
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_LINK) |
			   BIT(TRIGGER_NETDEV_TX) |
			   BIT(TRIGGER_NETDEV_RX),
		.mode = AS21XXX_LED_MODE_ON_LINK_BLINK_ACT
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_LINK) |
			   BIT(TRIGGER_NETDEV_RX),
		.mode = AS21XXX_LED_MODE_ON_LINK_BLINK_RX
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_LINK_10) |
			   BIT(TRIGGER_NETDEV_LINK_100) |
			   BIT(TRIGGER_NETDEV_LINK_1000),
		.mode = AS21XXX_LED_MODE_ON_FE_GE
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_LINK_2500) |
			   BIT(TRIGGER_NETDEV_LINK_5000) |
			   BIT(TRIGGER_NETDEV_LINK_10000),
		.mode = AS21XXX_LED_MODE_ON_NG
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_FULL_DUPLEX),
		.mode = AS21XXX_LED_MODE_ON_FULL_DUPLEX
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_TX),
		.mode = AS21XXX_LED_MODE_BLINK_TX
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_RX),
		.mode = AS21XXX_LED_MODE_BLINK_RX
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_TX) |
			   BIT(TRIGGER_NETDEV_RX),
		.mode = AS21XXX_LED_MODE_BLINK_ACT
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_LINK_10) |
			   BIT(TRIGGER_NETDEV_LINK_100) |
			   BIT(TRIGGER_NETDEV_LINK_1000) |
			   BIT(TRIGGER_NETDEV_LINK_2500) |
			   BIT(TRIGGER_NETDEV_LINK_5000) |
			   BIT(TRIGGER_NETDEV_LINK_10000),
		.mode = AS21XXX_LED_MODE_ON_LINK
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_LINK_10) |
			   BIT(TRIGGER_NETDEV_LINK_100) |
			   BIT(TRIGGER_NETDEV_LINK_1000) |
			   BIT(TRIGGER_NETDEV_LINK_2500) |
			   BIT(TRIGGER_NETDEV_LINK_5000) |
			   BIT(TRIGGER_NETDEV_LINK_10000) |
			   BIT(TRIGGER_NETDEV_TX) |
			   BIT(TRIGGER_NETDEV_RX),
		.mode = AS21XXX_LED_MODE_ON_LINK_BLINK_ACT
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_LINK_10) |
			   BIT(TRIGGER_NETDEV_LINK_100) |
			   BIT(TRIGGER_NETDEV_LINK_1000) |
			   BIT(TRIGGER_NETDEV_LINK_2500) |
			   BIT(TRIGGER_NETDEV_LINK_5000) |
			   BIT(TRIGGER_NETDEV_LINK_10000) |
			   BIT(TRIGGER_NETDEV_RX),
		.mode = AS21XXX_LED_MODE_ON_LINK_BLINK_RX
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_LINK_10) |
			   BIT(TRIGGER_NETDEV_LINK_100) |
			   BIT(TRIGGER_NETDEV_LINK_1000) |
			   BIT(TRIGGER_NETDEV_TX) |
			   BIT(TRIGGER_NETDEV_RX),
		.mode = AS21XXX_LED_MODE_ON_FE_GE_BLINK_ACT
	},
	{
		.pattern = BIT(TRIGGER_NETDEV_LINK_2500) |
			   BIT(TRIGGER_NETDEV_LINK_5000) |
			   BIT(TRIGGER_NETDEV_LINK_10000) |
			   BIT(TRIGGER_NETDEV_TX) |
			   BIT(TRIGGER_NETDEV_RX),
		.mode = AS21XXX_LED_MODE_ON_NG_BLINK_ACT
	}
};

static int aeon_firmware_boot(struct phy_device *phydev, const u8 *data,
			      size_t size)
{
	int i, ret;
	u16 val;

	ret = phy_modify_mmd(phydev, MDIO_MMD_VEND1, VEND1_GLB_REG_CPU_CTRL,
			     VEND1_GLB_CPU_CTRL_MASK, AEON_CPU_CTRL_FW_LOAD);
	if (ret)
		return ret;

	ret = phy_write_mmd(phydev, MDIO_MMD_VEND1, VEND1_FW_START_ADDR,
			    AEON_BOOT_ADDR);
	if (ret)
		return ret;

	ret = phy_modify_mmd(phydev, MDIO_MMD_VEND1,
			     VEND1_GLB_REG_MDIO_INDIRECT_ADDRCMD,
			     0x3ffc, 0xc000);
	if (ret)
		return ret;

	val = phy_read_mmd(phydev, MDIO_MMD_VEND1,
			   VEND1_GLB_REG_MDIO_INDIRECT_STATUS);
	if (val > 1) {
		phydev_err(phydev, "wrong origin mdio_indirect_status: %x\n", val);
		return -EINVAL;
	}

	/* Firmware should be u16 aligned, zero-pad a trailing odd byte */
	for (i = 0; i < size; i += 2) {
		val = data[i];
		if (i + 1 < size)
			val |= data[i + 1] << 8;

		ret = phy_write_mmd(phydev, MDIO_MMD_VEND1,
				    VEND1_GLB_REG_MDIO_INDIRECT_LOAD, val);
		if (ret)
			return ret;
	}

	ret = phy_write_mmd(phydev, MDIO_MMD_VEND1,
			    VEND1_GLB_REG_CPU_RESET_ADDR_LO_BASEADDR,
			    lower_16_bits(AEON_CPU_BOOT_ADDR));
	if (ret)
		return ret;

	ret = phy_write_mmd(phydev, MDIO_MMD_VEND1,
			    VEND1_GLB_REG_CPU_RESET_ADDR_HI_BASEADDR,
			    upper_16_bits(AEON_CPU_BOOT_ADDR));
	if (ret)
		return ret;

	return phy_modify_mmd(phydev, MDIO_MMD_VEND1, VEND1_GLB_REG_CPU_CTRL,
			      VEND1_GLB_CPU_CTRL_MASK, AEON_CPU_CTRL_FW_START);
}

static int aeon_firmware_load(struct phy_device *phydev)
{
	struct device *dev = &phydev->mdio.dev;
	const struct firmware *fw;
	const char *fw_name;
	int ret;

	ret = of_property_read_string(dev->of_node, "firmware-name",
				      &fw_name);
	if (ret)
		return ret;

	ret = request_firmware(&fw, fw_name, dev);
	if (ret) {
		phydev_err(phydev, "failed to find FW file %s (%d)\n",
			   fw_name, ret);
		return ret;
	}

	ret = aeon_firmware_boot(phydev, fw->data, fw->size);

	release_firmware(fw);

	return ret;
}

static bool aeon_ipc_ready(u16 val, bool parity_status)
{
	u16 status;

	if (FIELD_GET(AEON_IPC_STS_PARITY, val) != parity_status)
		return false;

	status = val & AEON_IPC_STS_STATUS;

	return status != AEON_IPC_STS_STATUS_RCVD &&
	       status != AEON_IPC_STS_STATUS_PROCESS &&
	       status != AEON_IPC_STS_STATUS_BUSY;
}

static int aeon_ipc_wait_cmd(struct phy_device *phydev, bool parity_status)
{
	u16 val;

	/* Exit condition logic:
	 * - Wait for parity bit equal
	 * - Wait for status success, error OR ready
	 */
	return phy_read_mmd_poll_timeout(phydev, MDIO_MMD_VEND1, VEND1_IPC_STS, val,
					 aeon_ipc_ready(val, parity_status),
					 AEON_IPC_DELAY, AEON_IPC_TIMEOUT, false);
}

static int aeon_ipc_send_cmd(struct phy_device *phydev,
			     struct as21xxx_priv *priv,
			     u16 cmd, u16 *ret_sts)
{
	bool curr_parity;
	int ret, sts;

	/* The IPC sync by using a single parity bit.
	 * Each CMD have alternately this bit set or clear
	 * to understand correct flow and packet order.
	 */
	curr_parity = priv->parity_status;
	if (priv->parity_status)
		cmd |= AEON_IPC_CMD_PARITY;

	/* Always update parity for next packet */
	priv->parity_status = !priv->parity_status;

	ret = phy_write_mmd(phydev, MDIO_MMD_VEND1, VEND1_IPC_CMD, cmd);
	if (ret)
		return ret;

	/* Wait for packet to be processed */
	usleep_range(AEON_IPC_DELAY, AEON_IPC_DELAY + 5000);

	/* With no ret_sts, ignore waiting for packet completion
	 * (ipc parity bit sync)
	 */
	if (!ret_sts)
		return 0;

	ret = aeon_ipc_wait_cmd(phydev, curr_parity);
	if (ret) {
		sts = phy_read_mmd(phydev, MDIO_MMD_VEND1, VEND1_IPC_STS);
		phydev_err(phydev, "IPC cmd %#06x not answered, status %#06x\n",
			   cmd, sts < 0 ? 0xffff : sts);
		return ret;
	}

	ret = phy_read_mmd(phydev, MDIO_MMD_VEND1, VEND1_IPC_STS);
	if (ret < 0)
		return ret;

	*ret_sts = ret;
	if ((*ret_sts & AEON_IPC_STS_STATUS) != AEON_IPC_STS_STATUS_SUCCESS)
		return -EINVAL;

	return 0;
}

/* If data is NULL, return 0 or negative error.
 * If data not NULL, return number of Bytes received from IPC or
 * a negative error.
 */
static int aeon_ipc_send_msg(struct phy_device *phydev,
			     u16 opcode, u16 *data, unsigned int data_len,
			     u16 *ret_data)
{
	struct as21xxx_priv *priv = phydev->priv;
	unsigned int ret_size;
	u16 cmd, ret_sts;
	int ret;
	int i;

	/* IPC have a max of 8 register to transfer data,
	 * make sure we never exceed this.
	 */
	if (data_len > AEON_IPC_DATA_MAX)
		return -EINVAL;

	for (i = 0; i < data_len / sizeof(u16); i++)
		phy_write_mmd(phydev, MDIO_MMD_VEND1, VEND1_IPC_DATA(i),
			      data[i]);

	cmd = FIELD_PREP(AEON_IPC_CMD_SIZE, data_len) |
	      FIELD_PREP(AEON_IPC_CMD_OPCODE, opcode);

	mutex_lock(&priv->ipc_lock);

	ret = aeon_ipc_send_cmd(phydev, priv, cmd, &ret_sts);
	if (ret) {
		phydev_err(phydev, "failed to send ipc msg for %x: %d\n",
			   opcode, ret);
		goto out;
	}

	if (!data)
		goto out;

	if ((ret_sts & AEON_IPC_STS_STATUS) == AEON_IPC_STS_STATUS_ERROR) {
		ret = -EINVAL;
		goto out;
	}

	/* Prevent IPC from stack smashing the kernel.
	 * We can't trust IPC to return a good value and we always
	 * preallocate space for 16 Bytes.
	 */
	ret_size = FIELD_GET(AEON_IPC_STS_SIZE, ret_sts);
	if (ret_size > AEON_IPC_DATA_MAX) {
		ret = -EINVAL;
		goto out;
	}

	/* Read data from IPC data register for ret_size value from IPC */
	for (i = 0; i < DIV_ROUND_UP(ret_size, sizeof(u16)); i++) {
		ret = phy_read_mmd(phydev, MDIO_MMD_VEND1, VEND1_IPC_DATA(i));
		if (ret < 0)
			goto out;

		ret_data[i] = ret;
	}

	ret = ret_size;

out:
	mutex_unlock(&priv->ipc_lock);

	return ret;
}

static int aeon_ipc_noop(struct phy_device *phydev,
			 struct as21xxx_priv *priv, u16 *ret_sts)
{
	u16 cmd;

	cmd = FIELD_PREP(AEON_IPC_CMD_SIZE, 0) |
	      FIELD_PREP(AEON_IPC_CMD_OPCODE, IPC_CMD_NOOP);

	return aeon_ipc_send_cmd(phydev, priv, cmd, ret_sts);
}

/* Logic to sync parity bit with IPC.
 * We send 2 NOP cmd with same partity and we wait for IPC
 * to handle the packet only for the second one. This way
 * we make sure we are sync for every next cmd.
 */
static int aeon_ipc_sync_parity(struct phy_device *phydev,
				struct as21xxx_priv *priv)
{
	u16 ret_sts;
	int ret;

	mutex_lock(&priv->ipc_lock);

	/* Send NOP with no parity */
	aeon_ipc_noop(phydev, priv, NULL);

	/* Reset packet parity */
	priv->parity_status = false;

	/* Send second NOP with no parity */
	ret = aeon_ipc_noop(phydev, priv, &ret_sts);

	mutex_unlock(&priv->ipc_lock);

	/* We expect to return -EINVAL */
	if (ret != -EINVAL)
		return ret;

	if ((ret_sts & AEON_IPC_STS_STATUS) != AEON_IPC_STS_STATUS_READY) {
		phydev_err(phydev, "Invalid IPC status on sync parity: %x\n",
			   ret_sts);
		return -EINVAL;
	}

	return 0;
}

static int aeon_ipc_get_fw_version(struct phy_device *phydev)
{
	u16 ret_data[AEON_IPC_DATA_NUM_REGISTERS], data[1];
	char fw_version[AEON_IPC_DATA_MAX + 1];
	int ret;

	data[0] = IPC_INFO_VERSION;

	ret = aeon_ipc_send_msg(phydev, IPC_CMD_INFO, data,
				sizeof(data), ret_data);
	if (ret < 0)
		return ret;

	/* Make sure FW version is NULL terminated */
	memcpy(fw_version, ret_data, ret);
	fw_version[ret] = '\0';

	phydev_info(phydev, "Firmware Version: %s\n", fw_version);

	return 0;
}

static int aeon_dpc_ra_enable(struct phy_device *phydev)
{
	u16 data[2];

	data[0] = IPC_CFG_PARAM_DIRECT;
	data[1] = IPC_CFG_PARAM_DIRECT_DPC_RA;

	return aeon_ipc_send_msg(phydev, IPC_CMD_CFG_PARAM, data,
				 sizeof(data), NULL);
}

/* Deployment knob for pinning the 10GBASE-T timing-master role from
 * udev (ATTR{force_master}="1" on the mdio_bus add/bind event), without
 * a helper process. Writing 1 latches MASTER_SLAVE_CFG_MASTER_FORCE in
 * phydev->master_slave_set, which config_aneg() re-applies to the
 * manual configuration bits (7.32) ahead of every autonegotiation,
 * including after a firmware reload. Writing 0 stops asserting the
 * role (existing manual 7.32 state is left untouched until the next
 * firmware reload).
 */
static ssize_t force_master_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	struct phy_device *phydev = to_phy_device(dev);

	return sysfs_emit(buf, "%d\n",
			  phydev->master_slave_set ==
				MASTER_SLAVE_CFG_MASTER_FORCE);
}

static ssize_t force_master_store(struct device *dev,
				  struct device_attribute *attr,
				  const char *buf, size_t count)
{
	struct phy_device *phydev = to_phy_device(dev);
	bool en;
	int ret;

	ret = kstrtobool(buf, &en);
	if (ret)
		return ret;

	mutex_lock(&phydev->lock);
	phydev->master_slave_set = en ? MASTER_SLAVE_CFG_MASTER_FORCE :
					MASTER_SLAVE_CFG_UNKNOWN;
	mutex_unlock(&phydev->lock);

	/* Apply immediately on a running PHY; otherwise config_aneg
	 * picks the setting up ahead of the first autonegotiation when
	 * the interface comes up.  Called without phydev->lock held:
	 * phy_start_aneg() takes it itself.
	 */
	if (phy_is_started(phydev))
		phy_start_aneg(phydev);

	return count;
}
static DEVICE_ATTR_RW(force_master);

/* Read-only view of the link watchdog: what it did, and the registers it
 * saw when the link dropped and at its last action.
 */
static ssize_t link_watchdog_show(struct device *dev,
				  struct device_attribute *attr, char *buf)
{
	struct phy_device *phydev = to_phy_device(dev);
	struct as21xxx_priv *priv = phydev->priv;
	unsigned int down_s = 0;
	ssize_t len;

	mutex_lock(&phydev->lock);
	if (priv->wd_down)
		down_s = (jiffies - priv->wd_down_since) / HZ;
	len = sysfs_emit(buf,
			 "episodes %u restarts %u reloads %u ipc_failures %u down_s %u requests %u\n"
			 "at_drop %s\nlast %s\n",
			 priv->wd_episodes, priv->wd_restarts, priv->wd_reloads,
			 priv->wd_ipc_failures, down_s, priv->wd_requests,
			 priv->wd_at_drop[0] ? priv->wd_at_drop : "-",
			 priv->wd_last[0] ? priv->wd_last : "-");
	mutex_unlock(&phydev->lock);

	return len;
}
static DEVICE_ATTR_RO(link_watchdog);

static void as21xxx_wd_snapshot(struct phy_device *phydev, char *buf);
static int as21xxx_wd_reload(struct phy_device *phydev);

/* Reset the PHY and reload its firmware on request, with the link up or
 * down: the recovery the watchdog uses for a copper side that stopped
 * negotiating, for a PHY that keeps its link but stops passing frames,
 * which the PHY itself cannot see.  Root only; writing 1 reloads.
 */
static ssize_t link_watchdog_reload_store(struct device *dev,
					  struct device_attribute *attr,
					  const char *buf, size_t count)
{
	struct phy_device *phydev = to_phy_device(dev);
	struct as21xxx_priv *priv = phydev->priv;
	bool en;
	int ret;

	ret = kstrtobool(buf, &en);
	if (ret)
		return ret;
	if (!en)
		return -EINVAL;

	mutex_lock(&phydev->lock);
	ret = as21xxx_wd_reload(phydev);
	priv->wd_reloads++;
	priv->wd_requests++;
	as21xxx_wd_snapshot(phydev, priv->wd_last);
	phydev_warn(phydev, "link watchdog: firmware reloaded on request (%d): %s\n",
		    ret, priv->wd_last);
	mutex_unlock(&phydev->lock);

	if (phy_is_started(phydev))
		phy_trigger_machine(phydev);

	return ret ? ret : count;
}
static DEVICE_ATTR_WO(link_watchdog_reload);

static struct attribute *as21xxx_phy_attrs[] = {
	&dev_attr_force_master.attr,
	&dev_attr_link_watchdog.attr,
	&dev_attr_link_watchdog_reload.attr,
	NULL
};

static const struct attribute_group as21xxx_phy_group = {
	.attrs = as21xxx_phy_attrs,
};

#if IS_ENABLED(CONFIG_HWMON)
static int aeon_temp_monitor_cmd(struct phy_device *phydev, u16 sub_cmd,
				 u16 param, u16 *ret_data)
{
	u16 data[4];

	data[0] = IPC_CFG_PARAM_DIRECT;
	data[1] = IPC_CFG_PARAM_DIRECT_TEMP_MON;
	data[2] = sub_cmd;
	data[3] = param;

	return aeon_ipc_send_msg(phydev, IPC_CMD_CFG_PARAM, data,
				 sizeof(data), ret_data);
}

/* The monitor is a firmware function, so it has to be started again after
 * every firmware load: at probe, on IPC recovery and on a watchdog reload.
 */
static void aeon_temp_monitor_enable(struct phy_device *phydev)
{
	/* aeon_ipc_send_msg() stores any reply in ret_data */
	u16 ret_data[AEON_IPC_DATA_NUM_REGISTERS];
	int ret;

	ret = aeon_temp_monitor_cmd(phydev, IPC_CMD_TEMP_MON_CFG,
				    IPC_CMD_TEMP_MON_CONTINUOUS, ret_data);
	if (ret >= 0)
		ret = aeon_temp_monitor_cmd(phydev, IPC_CMD_TEMP_MON_START, 0,
					    ret_data);
	if (ret < 0)
		phydev_warn(phydev,
			    "failed to enable temperature monitor: %d\n", ret);
}

static int aeon_get_temperature(struct phy_device *phydev, long *temp)
{
	u16 ret_data[AEON_IPC_DATA_NUM_REGISTERS] = { 0 };
	s32 temp_fixed;
	int ret;

	ret = aeon_temp_monitor_cmd(phydev, IPC_CMD_TEMP_MON_GET, 0, ret_data);
	if (ret < 0)
		return ret;
	if (ret < 3 * sizeof(u16))
		return -ENODATA;

	/* Signed 16.16 fixed point degrees Celsius in words 1 and 2 */
	temp_fixed = (s32)((u32)ret_data[1] | ((u32)ret_data[2] << 16));
	*temp = ((s64)temp_fixed * 1000) / 65536;

	return 0;
}

static int as21xxx_hwmon_read(struct device *dev,
			      enum hwmon_sensor_types type,
			      u32 attr, int channel, long *value)
{
	struct phy_device *phydev = dev_get_drvdata(dev);
	int ret;

	if (type != hwmon_temp || attr != hwmon_temp_input)
		return -EOPNOTSUPP;

	/* Keep out of a watchdog or on-request firmware reload, which run
	 * under phydev->lock.
	 */
	mutex_lock(&phydev->lock);
	ret = aeon_get_temperature(phydev, value);
	mutex_unlock(&phydev->lock);

	return ret;
}

static umode_t as21xxx_hwmon_is_visible(const void *data,
					enum hwmon_sensor_types type,
					u32 attr, int channel)
{
	if (type == hwmon_temp && attr == hwmon_temp_input)
		return 0444;

	return 0;
}

static const struct hwmon_channel_info * const as21xxx_hwmon_info[] = {
	HWMON_CHANNEL_INFO(temp, HWMON_T_INPUT),
	NULL
};

static const struct hwmon_ops as21xxx_hwmon_ops = {
	.is_visible	= as21xxx_hwmon_is_visible,
	.read		= as21xxx_hwmon_read,
};

static const struct hwmon_chip_info as21xxx_hwmon_chip_info = {
	.ops		= &as21xxx_hwmon_ops,
	.info		= as21xxx_hwmon_info,
};

static int as21xxx_hwmon_probe(struct phy_device *phydev)
{
	struct device *hwmon_dev;

	hwmon_dev = devm_hwmon_device_register_with_info(&phydev->mdio.dev,
							 NULL, phydev,
							 &as21xxx_hwmon_chip_info,
							 NULL);

	return PTR_ERR_OR_ZERO(hwmon_dev);
}
#else
static void aeon_temp_monitor_enable(struct phy_device *phydev)
{
}

static int as21xxx_hwmon_probe(struct phy_device *phydev)
{
	return 0;
}
#endif

static int as21xxx_ipc_init(struct phy_device *phydev,
			    struct as21xxx_priv *priv)
{
	int ret;

	ret = aeon_ipc_sync_parity(phydev, priv);
	if (ret)
		return ret;

	ret = aeon_ipc_get_fw_version(phydev);
	if (ret)
		return ret;

	aeon_temp_monitor_enable(phydev);

	return 0;
}

/* The firmware answered the IPC when match_phy_device() loaded it, but
 * it can stop answering by the time probe() talks to it.  A probe
 * failure is final: phy_probe() re-asserts the reset line, so the
 * matcher cannot read a PHY ID any more and nothing can bind to the
 * device again short of re-registering the MDIO bus.  Recover in
 * place instead, with the sequence phylib and the matcher already run
 * at boot: pulse the reset line and reload the firmware.
 */
static int as21xxx_ipc_recover(struct phy_device *phydev,
			       struct as21xxx_priv *priv)
{
	int ret;

	phydev_warn(phydev,
		    "IPC not answering, resetting and reloading the firmware\n");

	phy_device_reset(phydev, 1);
	phy_device_reset(phydev, 0);

	ret = aeon_firmware_load(phydev);
	if (ret)
		return ret;

	return as21xxx_ipc_init(phydev, priv);
}

static int as21xxx_probe(struct phy_device *phydev)
{
	struct as21xxx_priv *priv;
	int ret;

	priv = devm_kzalloc(&phydev->mdio.dev,
			    sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;
	phydev->priv = priv;

	ret = devm_mutex_init(&phydev->mdio.dev,
			      &priv->ipc_lock);
	if (ret)
		return ret;

	/* LED0 on with link and blinking on activity, LED1 on with link.
	 * config_init() sends them, the others stay off.
	 */
	priv->led_mode[0] = AS21XXX_LED_MODE_ON_LINK_BLINK_ACT;
	priv->led_mode[1] = AS21XXX_LED_MODE_ON_LINK;

	/* Even if PHY declare support for Clause 22 register,
	 * Clause 45 register should be used for ANEG configuration
	 * and restart. Clear the C22 bit for devices_in_package to
	 * force C45 generic OPs in generic PHY ANGE OPs.
	 */
	phydev->c45_ids.devices_in_package &= ~BIT(0);

	/* master_slave_get keeps its allocation default of
	 * MASTER_SLAVE_CFG_UNSUPPORTED until the first read_status()
	 * poll, which only happens once the PHY is started, and
	 * ethnl_update_linkmodes() refuses to configure the role while
	 * UNSUPPORTED is reported.  Report UNKNOWN from probe so the
	 * role can be set at any point after it, including before the
	 * first interface up -- ahead of the first autonegotiation,
	 * which is where pinning it matters most.
	 */
	phydev->master_slave_get = MASTER_SLAVE_CFG_UNKNOWN;
	phydev->master_slave_state = MASTER_SLAVE_STATE_UNKNOWN;

	ret = as21xxx_ipc_init(phydev, priv);
	if (ret)
		ret = as21xxx_ipc_recover(phydev, priv);
	if (ret)
		return ret;

	/* Enable PTP clk if not already Enabled */
	ret = phy_set_bits_mmd(phydev, MDIO_MMD_VEND1, VEND1_PTP_CLK,
			       VEND1_PTP_CLK_EN);
	if (ret)
		return ret;

	ret = as21xxx_hwmon_probe(phydev);
	if (ret)
		return ret;

	return devm_device_add_group(&phydev->mdio.dev, &as21xxx_phy_group);
}

static int as21xxx_led_apply(struct phy_device *phydev)
{
	struct as21xxx_priv *priv = phydev->priv;
	u16 ret_data[AEON_IPC_DATA_NUM_REGISTERS];
	u16 data[AEON_MAX_LEDS + 2];
	int i, ret;

	for (i = 0; i < AEON_MAX_LEDS; i++)
		data[i] = priv->led_mode[i];
	data[AEON_MAX_LEDS] = priv->led_active_low;
	data[AEON_MAX_LEDS + 1] = AS21XXX_LED_BLINK_RATE;

	ret = aeon_ipc_send_msg(phydev, IPC_CMD_SET_LED, data, sizeof(data),
				ret_data);

	return ret < 0 ? ret : 0;
}

static int as21xxx_config_init(struct phy_device *phydev)
{
	int ret;

	/* Also after a firmware reload, which starts with every LED off */
	ret = as21xxx_led_apply(phydev);
	if (ret)
		return ret;

	if (phydev->interface == PHY_INTERFACE_MODE_USXGMII)
		return aeon_dpc_ra_enable(phydev);

	return 0;
}

static int as21xxx_setup_master_slave(struct phy_device *phydev)
{
	u16 ctl = 0;

	switch (phydev->master_slave_set) {
	case MASTER_SLAVE_CFG_MASTER_FORCE:
		ctl |= MDIO_AN_10GBT_CTRL_MS_VALUE;
		fallthrough;
	case MASTER_SLAVE_CFG_SLAVE_FORCE:
		ctl |= MDIO_AN_10GBT_CTRL_MS_ENABLE;
		break;
	case MASTER_SLAVE_CFG_MASTER_PREFERRED:
	case MASTER_SLAVE_CFG_SLAVE_PREFERRED:
		/* Only forcing has been established to take effect on
		 * this firmware, see as21xxx_apply_master_slave().
		 */
		return -EOPNOTSUPP;
	case MASTER_SLAVE_CFG_UNKNOWN:
	case MASTER_SLAVE_CFG_UNSUPPORTED:
		/* Leave any existing manual configuration untouched */
		return 0;
	default:
		phydev_warn(phydev, "Unsupported Master/Slave mode\n");
		return -EOPNOTSUPP;
	}

	return phy_modify_mmd_changed(phydev, MDIO_MMD_AN, MDIO_AN_10GBT_CTRL,
				      MDIO_AN_10GBT_CTRL_MS_ENABLE |
				      MDIO_AN_10GBT_CTRL_MS_VALUE, ctl);
}

/* Apply the manual 10GBASE-T master/slave configuration as the LAST
 * register write of config_aneg, ahead of the autonegotiation restart
 * through the register (7.0.9).  The firmware owns MDIO_AN_10GBT_CTRL:
 * when it renegotiates on its own it starts from firmware-internal
 * configuration and then mirrors the *outcome* back into the register
 * (enable + resolved role).  Only bits that are latched when the
 * firmware begins autonegotiation are honored, and a register-level
 * restart re-latches them.
 *
 * Returns 1 when autonegotiation has to be restarted, 0 when not, or a
 * negative error.
 */
static int as21xxx_apply_master_slave(struct phy_device *phydev)
{
	bool want_master;
	int ret;

	ret = as21xxx_setup_master_slave(phydev);
	if (ret)
		return ret;

	/* Self-correct a live link that negotiated its role before the
	 * manual bits were latched: bits already set (no change above),
	 * but the resolved role contradicts a forced one.  Skip when
	 * the link is down (the latched bits cover the next AN anyway)
	 * and on a config fault (restarting cannot resolve both ends
	 * forcing the same role).
	 */
	if (!phydev->link ||
	    (phydev->master_slave_set != MASTER_SLAVE_CFG_MASTER_FORCE &&
	     phydev->master_slave_set != MASTER_SLAVE_CFG_SLAVE_FORCE))
		return 0;

	want_master = phydev->master_slave_set == MASTER_SLAVE_CFG_MASTER_FORCE;

	ret = phy_read_mmd(phydev, MDIO_MMD_AN, MDIO_AN_10GBT_STAT);
	if (ret < 0)
		return ret;

	return !(ret & MDIO_AN_10GBT_STAT_MS_FAULT) &&
	       !!(ret & MDIO_AN_10GBT_STAT_MS_RES) != want_master;
}

static int as21xxx_config_aneg(struct phy_device *phydev)
{
	bool changed = false;
	u16 ctl = 0;
	int ret;

	if (phydev->autoneg == AUTONEG_DISABLE)
		return genphy_c45_pma_setup_forced(phydev);

	ret = genphy_c45_an_config_aneg(phydev);
	if (ret < 0)
		return ret;
	if (ret > 0)
		changed = true;

	switch (phydev->master_slave_set) {
	case MASTER_SLAVE_CFG_MASTER_PREFERRED:
		ctl |= CTL1000_PREFER_MASTER;
		break;
	case MASTER_SLAVE_CFG_SLAVE_PREFERRED:
		break;
	case MASTER_SLAVE_CFG_MASTER_FORCE:
		ctl |= CTL1000_AS_MASTER;
		fallthrough;
	case MASTER_SLAVE_CFG_SLAVE_FORCE:
		ctl |= CTL1000_ENABLE_MASTER;
		break;
	case MASTER_SLAVE_CFG_UNKNOWN:
	case MASTER_SLAVE_CFG_UNSUPPORTED:
		break;
	default:
		phydev_warn(phydev, "Unsupported Master/Slave mode\n");
		return -EOPNOTSUPP;
	}

	ctl |= linkmode_adv_to_mii_ctrl1000_t(phydev->advertising);

	ret = phy_modify_mmd_changed(phydev, MDIO_MMD_AN,
				     AS21XXX_MDIO_AN_C22 + MII_CTRL1000,
				     ADVERTISE_1000FULL | ADVERTISE_1000HALF |
				     CTL1000_ENABLE_MASTER | CTL1000_AS_MASTER |
				     CTL1000_PREFER_MASTER, ctl);
	if (ret < 0)
		return ret;
	if (ret > 0)
		changed = true;

	/* The 10GBASE-T role has to be the last thing written before the
	 * restart, see as21xxx_apply_master_slave().
	 */
	ret = as21xxx_apply_master_slave(phydev);
	if (ret < 0)
		return ret;
	if (ret > 0)
		changed = true;

	return genphy_c45_check_and_restart_aneg(phydev, changed);
}

static int as21xxx_read_link(struct phy_device *phydev, int *bmcr)
{
	int status;

	/* Normal C22 BMCR report inconsistent data, use
	 * the mapped C22 in C45 to have more consistent link info.
	 */
	*bmcr = phy_read_mmd(phydev, MDIO_MMD_AN,
			     AS21XXX_MDIO_AN_C22 + MII_BMCR);
	if (*bmcr < 0)
		return *bmcr;

	status = phy_read_mmd(phydev, MDIO_MMD_AN, AS21XXX_AN_STATES1);
	if (status < 0)
		return status;

	phydev->link = FIELD_GET(AS21XXX_AN_STATES1_ARB_MASK, status) ==
			 AS21XXX_AN_STATE_LINK_GOOD;

	/* The AN arbiter state is not latched: a link drop shorter than
	 * the polling interval leaves no trace in it, and frames lost
	 * during such an event disappear without any observable state
	 * change.  The AN status link bit (7.1.2) is latched low, so a
	 * single read per poll reports any drop since the previous poll;
	 * require both, making momentary drops surface as one link-down
	 * poll cycle.
	 */
	status = phy_read_mmd(phydev, MDIO_MMD_AN, MDIO_STAT1);
	if (status < 0)
		return status;
	if (!(status & MDIO_STAT1_LSTATUS))
		phydev->link = 0;

	phydev->autoneg_complete = phydev->link;

	return 0;
}

static int as21xxx_read_c22_lpa(struct phy_device *phydev)
{
	int lpagb, lpa;

	/* MII_STAT1000 are only filled in the mapped C22
	 * in C45, use that to fill lpagb values and check.
	 */
	lpagb = phy_read_mmd(phydev, MDIO_MMD_AN,
			     AS21XXX_MDIO_AN_C22 + MII_STAT1000);
	if (lpagb < 0)
		return lpagb;

	if (lpagb & LPA_1000MSFAIL) {
		int adv = phy_read_mmd(phydev, MDIO_MMD_AN,
				       AS21XXX_MDIO_AN_C22 + MII_CTRL1000);

		if (adv < 0)
			return adv;

		if (adv & CTL1000_ENABLE_MASTER)
			phydev_err(phydev, "Master/Slave resolution failed, maybe conflicting manual settings?\n");
		else
			phydev_err(phydev, "Master/Slave resolution failed\n");
		return -ENOLINK;
	}

	mii_stat1000_mod_linkmode_lpa_t(phydev->lp_advertising,
					lpagb);

	lpa = phy_read_mmd(phydev, MDIO_MMD_AN,
			   AS21XXX_MDIO_AN_C22 + MII_LPA);
	if (lpa < 0)
		return lpa;

	mii_lpa_mod_linkmode_lpa_t(phydev->lp_advertising, lpa);

	return 0;
}

/* The mapped C22 registers stop at 1000BASE-T, the multi-gigabit abilities of
 * the link partner are only reported in the C45 10GBASE-T AN status register.
 * The firmware runs autonegotiation on its own and leaves LOCOK clear there,
 * so decode the ability bits directly instead of using
 * mii_10gbt_stat_mod_linkmode_lpa_t(), which discards the whole word unless
 * both LOCOK and REMOK are set.
 */
static int as21xxx_read_ng_lpa(struct phy_device *phydev)
{
	int lpa;

	lpa = phy_read_mmd(phydev, MDIO_MMD_AN, MDIO_AN_10GBT_STAT);
	if (lpa < 0)
		return lpa;

	linkmode_mod_bit(ETHTOOL_LINK_MODE_2500baseT_Full_BIT,
			 phydev->lp_advertising,
			 lpa & MDIO_AN_10GBT_STAT_LP2_5G);
	linkmode_mod_bit(ETHTOOL_LINK_MODE_5000baseT_Full_BIT,
			 phydev->lp_advertising,
			 lpa & MDIO_AN_10GBT_STAT_LP5G);
	linkmode_mod_bit(ETHTOOL_LINK_MODE_10000baseT_Full_BIT,
			 phydev->lp_advertising,
			 lpa & MDIO_AN_10GBT_STAT_LP10G);

	return 0;
}

static int as21xxx_read_master_slave(struct phy_device *phydev)
{
	int ctl, stat;

	phydev->master_slave_get = MASTER_SLAVE_CFG_UNKNOWN;
	phydev->master_slave_state = MASTER_SLAVE_STATE_UNKNOWN;

	ctl = phy_read_mmd(phydev, MDIO_MMD_AN, MDIO_AN_10GBT_CTRL);
	if (ctl < 0)
		return ctl;

	if (ctl & MDIO_AN_10GBT_CTRL_MS_ENABLE)
		phydev->master_slave_get = (ctl & MDIO_AN_10GBT_CTRL_MS_VALUE) ?
			MASTER_SLAVE_CFG_MASTER_FORCE :
			MASTER_SLAVE_CFG_SLAVE_FORCE;

	if (!phydev->link)
		return 0;

	stat = phy_read_mmd(phydev, MDIO_MMD_AN, MDIO_AN_10GBT_STAT);
	if (stat < 0)
		return stat;

	if (stat & MDIO_AN_10GBT_STAT_MS_FAULT)
		phydev->master_slave_state = MASTER_SLAVE_STATE_ERR;
	else
		phydev->master_slave_state = (stat & MDIO_AN_10GBT_STAT_MS_RES) ?
			MASTER_SLAVE_STATE_MASTER : MASTER_SLAVE_STATE_SLAVE;

	return 0;
}

static void as21xxx_link_wd(struct phy_device *phydev);

static int as21xxx_read_status(struct phy_device *phydev)
{
	int bmcr, old_link = phydev->link;
	int speed;
	int ret;

	ret = as21xxx_read_link(phydev, &bmcr);
	if (ret)
		return ret;

	as21xxx_link_wd(phydev);

	/* Refresh master/slave cfg/state on every poll, before the
	 * early return below: the firmware rewrites MDIO_AN_10GBT_CTRL
	 * on its own autonegotiation events, so a value cached at the
	 * last link transition goes stale while the link is up.
	 */
	ret = as21xxx_read_master_slave(phydev);
	if (ret < 0)
		return ret;

	/* why bother the PHY if nothing can have changed */
	if (phydev->autoneg == AUTONEG_ENABLE && old_link && phydev->link)
		return 0;

	phydev->speed = SPEED_UNKNOWN;
	phydev->duplex = DUPLEX_UNKNOWN;
	phydev->pause = 0;
	phydev->asym_pause = 0;

	if (!phydev->link)
		return 0;

	if (phydev->autoneg == AUTONEG_ENABLE) {
		if (!phydev->autoneg_complete) {
			mii_stat1000_mod_linkmode_lpa_t(phydev->lp_advertising,
							0);
			mii_lpa_mod_linkmode_lpa_t(phydev->lp_advertising, 0);
			mii_10gbt_stat_mod_linkmode_lpa_t(phydev->lp_advertising, 0);
			return 0;
		}

		ret = as21xxx_read_c22_lpa(phydev);
		if (ret)
			return ret;

		ret = as21xxx_read_ng_lpa(phydev);
		if (ret)
			return ret;
	} else {
		linkmode_zero(phydev->lp_advertising);
	}

	if (phydev->autoneg == AUTONEG_ENABLE && phydev->autoneg_complete) {
		int adv = phy_read_mmd(phydev, MDIO_MMD_AN, MDIO_AN_ADVERTISE);

		if (adv < 0)
			return adv;
		/* The firmware owns the base-page pause bits: report the
		 * advertisement actually on the wire, so the pause
		 * resolution below reflects reality rather than a
		 * configuration the firmware may have overwritten.
		 */
		linkmode_mod_bit(ETHTOOL_LINK_MODE_Pause_BIT,
				 phydev->advertising,
				 adv & ADVERTISE_PAUSE_CAP);
		linkmode_mod_bit(ETHTOOL_LINK_MODE_Asym_Pause_BIT,
				 phydev->advertising,
				 adv & ADVERTISE_PAUSE_ASYM);

		phy_resolve_aneg_linkmode(phydev);
	} else if (phydev->autoneg == AUTONEG_DISABLE) {
		ret = genphy_read_status_fixed(phydev);
		if (ret < 0)
			return ret;
	}

	speed = phy_read_mmd(phydev, MDIO_MMD_VEND1,
			     VEND1_SPEED_STATUS);
	if (speed < 0)
		return speed;

	switch (speed & VEND1_SPEED_MASK) {
	case VEND1_SPEED_10000:
		phydev->speed = SPEED_10000;
		phydev->duplex = DUPLEX_FULL;
		break;
	case VEND1_SPEED_5000:
		phydev->speed = SPEED_5000;
		phydev->duplex = DUPLEX_FULL;
		break;
	case VEND1_SPEED_2500:
		phydev->speed = SPEED_2500;
		phydev->duplex = DUPLEX_FULL;
		break;
	case VEND1_SPEED_1000:
	case VEND1_SPEED_100:
	case VEND1_SPEED_10:
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static int as21xxx_led_brightness_set(struct phy_device *phydev,
				      u8 index, enum led_brightness value)
{
	struct as21xxx_priv *priv = phydev->priv;

	if (index >= AEON_MAX_LEDS)
		return -EINVAL;

	priv->led_mode[index] = value ? AS21XXX_LED_MODE_ON :
					AS21XXX_LED_MODE_OFF;

	return as21xxx_led_apply(phydev);
}

static int as21xxx_led_hw_is_supported(struct phy_device *phydev, u8 index,
				       unsigned long rules)
{
	int i;

	if (index >= AEON_MAX_LEDS)
		return -EINVAL;

	for (i = 0; i < ARRAY_SIZE(as21xxx_led_supported_pattern); i++)
		if (rules == as21xxx_led_supported_pattern[i].pattern)
			return 0;

	return -EOPNOTSUPP;
}

static int as21xxx_led_hw_control_get(struct phy_device *phydev, u8 index,
				      unsigned long *rules)
{
	struct as21xxx_priv *priv = phydev->priv;
	int i;

	if (index >= AEON_MAX_LEDS)
		return -EINVAL;

	for (i = 0; i < ARRAY_SIZE(as21xxx_led_supported_pattern); i++)
		if (priv->led_mode[index] ==
		    as21xxx_led_supported_pattern[i].mode) {
			*rules = as21xxx_led_supported_pattern[i].pattern;
			return 0;
		}

	/* On, off and modes without a netdev rule */
	return -EINVAL;
}

static int as21xxx_led_hw_control_set(struct phy_device *phydev, u8 index,
				      unsigned long rules)
{
	struct as21xxx_priv *priv = phydev->priv;
	int i;

	if (index >= AEON_MAX_LEDS)
		return -EINVAL;

	for (i = 0; i < ARRAY_SIZE(as21xxx_led_supported_pattern); i++)
		if (rules == as21xxx_led_supported_pattern[i].pattern) {
			priv->led_mode[index] =
				as21xxx_led_supported_pattern[i].mode;
			return as21xxx_led_apply(phydev);
		}

	return -EOPNOTSUPP;
}

static int as21xxx_led_polarity_set(struct phy_device *phydev, int index,
				    unsigned long modes)
{
	struct as21xxx_priv *priv = phydev->priv;
	bool led_active_low = false;
	u32 mode;

	if (index >= AEON_MAX_LEDS)
		return -EINVAL;

	for_each_set_bit(mode, &modes, __PHY_LED_MODES_NUM) {
		switch (mode) {
		case PHY_LED_ACTIVE_LOW:
			led_active_low = true;
			break;
		case PHY_LED_ACTIVE_HIGH: /* default mode */
			led_active_low = false;
			break;
		default:
			return -EINVAL;
		}
	}

	if (led_active_low)
		priv->led_active_low |= BIT(index);
	else
		priv->led_active_low &= ~BIT(index);

	return as21xxx_led_apply(phydev);
}

/* phydev->drv is not assigned while match_phy_device() is running, so
 * phy_read_mmd() cannot dispatch to the AS21xxx read workaround.
 */
static int as21xxx_read_mmd(struct phy_device *phydev, int devad,
			    u16 regnum);

static int as21xxx_get_features(struct phy_device *phydev)
{
	linkmode_copy(phydev->supported, phy_10gbit_features);
	linkmode_clear_bit(ETHTOOL_LINK_MODE_10baseT_Half_BIT,
			   phydev->supported);
	linkmode_clear_bit(ETHTOOL_LINK_MODE_10baseT_Full_BIT,
			   phydev->supported);
	linkmode_clear_bit(ETHTOOL_LINK_MODE_100baseT_Half_BIT,
			   phydev->supported);
	linkmode_clear_bit(ETHTOOL_LINK_MODE_1000baseT_Half_BIT,
			   phydev->supported);
	linkmode_set_bit(ETHTOOL_LINK_MODE_2500baseT_Full_BIT,
			 phydev->supported);
	linkmode_set_bit(ETHTOOL_LINK_MODE_5000baseT_Full_BIT,
			 phydev->supported);

	return 0;
}

/* Phylib pulses the reset line right before matching, and the PHY does
 * not answer MDIO until its internal initialisation has completed.
 * The reset-deassert delay in the device tree is an estimate of that
 * time, and a read that lands early returns the bus idle value or a
 * value assembled from two half-reads on either side of the
 * transition.  Wait for an ID that two consecutive reads agree on.
 * Returns -ETIMEDOUT when the PHY never answers, with the last value
 * read in *phy_id.
 */
static int as21xxx_match_wait_id(struct phy_device *phydev, u32 *phy_id)
{
	unsigned long timeout = jiffies + usecs_to_jiffies(AEON_ID_TIMEOUT);
	u32 prev = 0, id;
	int ret;

	for (;;) {
		phy_lock_mdio_bus(phydev);
		ret = as21xxx_read_mmd(phydev, MDIO_MMD_PCS, MII_PHYSID1);
		if (ret >= 0) {
			id = ret << 16;
			ret = as21xxx_read_mmd(phydev, MDIO_MMD_PCS,
					       MII_PHYSID2);
			id |= ret;
		}
		phy_unlock_mdio_bus(phydev);
		if (ret < 0)
			return ret;

		*phy_id = id;
		if (id == prev && id != 0 && id != 0xffffffff)
			return 0;

		if (time_after(jiffies, timeout))
			return -ETIMEDOUT;

		prev = id;
		usleep_range(AEON_ID_DELAY, AEON_ID_DELAY * 2);
	}
}

/* Registers the link watchdog records: PMA status, 10GBASE-T status and
 * the SNR margin of the four pairs, PCS status, AN control and status,
 * the 10GBASE-T role registers, the vendor AN arbiter state, the speed
 * status and the IPC status.  1.1, 3.1, 3.33 and 7.1 hold latched bits
 * that these reads clear; the link is down whenever this runs (a reload
 * on request has just reset the PHY), and as21xxx_read_link() only needs
 * the latched link bit to see drops of a link that is up.
 */
static const struct {
	u8 devad;
	u16 reg;
} as21xxx_wd_regs[] = {
	{ MDIO_MMD_PMAPMD, MDIO_STAT1 },
	{ MDIO_MMD_PMAPMD, 129 },
	{ MDIO_MMD_PMAPMD, MDIO_PMA_10GBT_SNR },
	{ MDIO_MMD_PMAPMD, MDIO_PMA_10GBT_SNR + 1 },
	{ MDIO_MMD_PMAPMD, MDIO_PMA_10GBT_SNR + 2 },
	{ MDIO_MMD_PMAPMD, MDIO_PMA_10GBT_SNR + 3 },
	{ MDIO_MMD_PCS, MDIO_STAT1 },
	{ MDIO_MMD_PCS, MDIO_PCS_10GBRT_STAT1 },
	{ MDIO_MMD_PCS, MDIO_PCS_10GBRT_STAT2 },
	{ MDIO_MMD_AN, MDIO_CTRL1 },
	{ MDIO_MMD_AN, MDIO_STAT1 },
	{ MDIO_MMD_AN, MDIO_AN_10GBT_CTRL },
	{ MDIO_MMD_AN, MDIO_AN_10GBT_STAT },
	{ MDIO_MMD_AN, AS21XXX_AN_STATES1 },
	{ MDIO_MMD_VEND1, VEND1_SPEED_STATUS },
	{ MDIO_MMD_VEND1, VEND1_IPC_STS },
};

static void as21xxx_wd_snapshot(struct phy_device *phydev, char *buf)
{
	unsigned int i, len = 0;
	int val;

	for (i = 0; i < ARRAY_SIZE(as21xxx_wd_regs); i++) {
		val = phy_read_mmd(phydev, as21xxx_wd_regs[i].devad,
				   as21xxx_wd_regs[i].reg);
		if (val < 0)
			len += scnprintf(buf + len, AS21XXX_WD_SNAP_LEN - len,
					 "%s%u.%#x=err%d", i ? " " : "",
					 as21xxx_wd_regs[i].devad,
					 as21xxx_wd_regs[i].reg, val);
		else
			len += scnprintf(buf + len, AS21XXX_WD_SNAP_LEN - len,
					 "%s%u.%#x=%04x", i ? " " : "",
					 as21xxx_wd_regs[i].devad,
					 as21xxx_wd_regs[i].reg, val);
	}
}

/* Reset the PHY and bring it back the way boot does: the reset pulse and
 * the settled-ID wait of the matcher, the firmware load, the IPC set-up
 * and the PTP clock of probe, then config_init() and config_aneg(), so
 * the LED defaults, rate adaptation and the 10GBASE-T role are restored.
 * Each AS21xxx has its own reset line, so no other PHY is touched.
 */
static int as21xxx_wd_reload(struct phy_device *phydev)
{
	struct as21xxx_priv *priv = phydev->priv;
	u32 phy_id;
	int ret;

	phy_device_reset(phydev, 1);
	phy_device_reset(phydev, 0);

	ret = as21xxx_match_wait_id(phydev, &phy_id);
	if (ret)
		return ret;

	ret = aeon_firmware_load(phydev);
	if (ret)
		return ret;

	ret = as21xxx_ipc_init(phydev, priv);
	if (ret)
		return ret;

	ret = phy_set_bits_mmd(phydev, MDIO_MMD_VEND1, VEND1_PTP_CLK,
			       VEND1_PTP_CLK_EN);
	if (ret)
		return ret;

	ret = as21xxx_config_init(phydev);
	if (ret)
		return ret;

	return as21xxx_config_aneg(phydev);
}

/* Link watchdog.  While the link is down the driver only polls, and the
 * firmware is loaded only at match/probe, so a firmware whose copper side
 * stops negotiating stays like that until the next boot, with no link
 * at any speed, while a firmware reload clears it at once.  An
 * interface down/up does not help, since config_aneg() restarts
 * autonegotiation only when the configuration has changed.
 *
 * Runs from read_status(), under phydev->lock, once per poll.  It keeps
 * the registers of the first down poll, and once the link has been down
 * for link_watchdog_restart_s it logs them with the current ones, asks
 * the firmware for its version over the IPC, and then either restarts
 * autonegotiation or, when the IPC does not answer or the link has been
 * down for link_watchdog_reload_s, resets the PHY and reloads the
 * firmware.  Later reloads follow at doubling intervals up to 30 min, so
 * a port with no partner at all costs one reload per half hour.  The
 * first link-up after an action is logged with the registers.
 */
static void as21xxx_link_wd(struct phy_device *phydev)
{
	unsigned int restart_s = READ_ONCE(link_watchdog_restart_s);
	unsigned int reload_s = READ_ONCE(link_watchdog_reload_s);
	struct as21xxx_priv *priv = phydev->priv;
	unsigned int down_s;
	int ipc, ret;

	if (phydev->link) {
		if (priv->wd_down && priv->wd_acted) {
			as21xxx_wd_snapshot(phydev, priv->wd_last);
			phydev_info(phydev,
				    "link watchdog: link up after %lus down: %s\n",
				    (jiffies - priv->wd_down_since) / HZ,
				    priv->wd_last);
		}
		priv->wd_down = false;
		return;
	}

	if (!restart_s || phydev->autoneg != AUTONEG_ENABLE)
		return;

	if (!priv->wd_down) {
		priv->wd_down = true;
		priv->wd_acted = false;
		priv->wd_down_since = jiffies;
		priv->wd_next = restart_s;
		priv->wd_step = reload_s;
		priv->wd_reload_at = reload_s ? max(reload_s, restart_s) : UINT_MAX;
		as21xxx_wd_snapshot(phydev, priv->wd_at_drop);
		return;
	}

	down_s = (jiffies - priv->wd_down_since) / HZ;
	if (down_s < priv->wd_next)
		return;

	if (!priv->wd_acted) {
		priv->wd_acted = true;
		priv->wd_episodes++;
		phydev_warn(phydev, "link watchdog: no link for %us, at the drop: %s\n",
			    down_s, priv->wd_at_drop);
	}

	as21xxx_wd_snapshot(phydev, priv->wd_last);
	ipc = aeon_ipc_get_fw_version(phydev);
	if (ipc)
		priv->wd_ipc_failures++;
	phydev_warn(phydev, "link watchdog: no link for %us, ipc %d, now: %s\n",
		    down_s, ipc, priv->wd_last);

	if (reload_s && (ipc || down_s >= priv->wd_reload_at)) {
		ret = as21xxx_wd_reload(phydev);
		priv->wd_reloads++;
		phydev_warn(phydev, "link watchdog: firmware reloaded (%d)\n", ret);
		priv->wd_step = min_t(unsigned int, priv->wd_step * 2,
				     AS21XXX_WD_RELOAD_MAX_S);
		priv->wd_reload_at = down_s + priv->wd_step;
		priv->wd_next = priv->wd_reload_at;
	} else {
		ret = genphy_c45_restart_aneg(phydev);
		priv->wd_restarts++;
		phydev_warn(phydev, "link watchdog: autonegotiation restarted (%d)\n",
			    ret);
		priv->wd_next = reload_s ? priv->wd_reload_at :
				down_s + AS21XXX_WD_RELOAD_MAX_S;
	}
}

/* The cached ID comes from the bus scan, a single read pair that lands
 * right after phylib released the reset.  Refresh it with the same wait
 * the main ID read uses, so a PHY that was still initialising during the
 * scan is not skipped on the strength of that one read.
 */
static int as21xxx_match_refresh_pcs_id(struct phy_device *phydev)
{
	u32 phy_id;
	int ret;

	ret = as21xxx_match_wait_id(phydev, &phy_id);
	if (ret == -ETIMEDOUT) {
		phydev_err(phydev, "no usable PHY ID at scan, last read %08x\n",
			   phy_id);
		return 0;
	}
	if (ret < 0)
		return ret;

	phydev->c45_ids.device_ids[MDIO_MMD_PCS] = phy_id;

	return 0;
}

static int as21xxx_match_phy_device(struct phy_device *phydev,
				    const struct phy_driver *phydrv)
{
	struct as21xxx_priv *priv;
	u16 ret_sts;
	const char *fw_name;
	u32 phy_id;
	u32 shifted_phy_id;
	int ret;

	if (!phy_id_compare_vendor(
			phydev->c45_ids.device_ids[MDIO_MMD_PCS],
			PHY_VENDOR_AEONSEMI) &&
	    !of_property_read_string(phydev->mdio.dev.of_node, "firmware-name",
				     &fw_name)) {
		ret = as21xxx_match_refresh_pcs_id(phydev);
		if (ret < 0)
			return ret;

		if (phy_id_compare_vendor(
				phydev->c45_ids.device_ids[MDIO_MMD_PCS],
				PHY_VENDOR_AEONSEMI))
			phydev_info(phydev,
				    "Aeonsemi recovery: stale cached PCS ID refreshed to %08x\n",
				    phydev->c45_ids.device_ids[MDIO_MMD_PCS]);
	}

	/* Skip PHY that are not AS21xxx */
	if (!phy_id_compare_vendor(phydev->c45_ids.device_ids[MDIO_MMD_PCS],
				   PHY_VENDOR_AEONSEMI)) {
		shifted_phy_id =
			phydev->c45_ids.device_ids[MDIO_MMD_PMAPMD] << 16 |
			phydev->c45_ids.device_ids[MDIO_MMD_PCS] >> 16;

		if (!phy_id_compare_vendor(shifted_phy_id,
					   PHY_VENDOR_AEONSEMI))
			return genphy_match_phy_device(phydev, phydrv);

		phydev_warn(phydev,
			    "Aeonsemi recovery: shifted C45 PHY ID %08x, refreshing PCS ID\n",
			    shifted_phy_id);

		ret = as21xxx_match_refresh_pcs_id(phydev);
		if (ret < 0)
			return ret;

		if (!phy_id_compare_vendor(
				phydev->c45_ids.device_ids[MDIO_MMD_PCS],
				PHY_VENDOR_AEONSEMI))
			return genphy_match_phy_device(phydev, phydrv);

		phydev_info(phydev,
			    "Aeonsemi recovery: shifted C45 ID refreshed to %08x\n",
			    phydev->c45_ids.device_ids[MDIO_MMD_PCS]);
	}

	/* Read PHY ID to handle firmware loaded or HW reset.  The PHY is
	 * known to be an AS21xxx, so an ID that never settles or settles
	 * on a foreign value is a fault to report.  Do not abort the
	 * search on it: each remaining entry gets another chance to read
	 * the ID, and the values logged along the way say what the PHY
	 * answered.
	 */
	ret = as21xxx_match_wait_id(phydev, &phy_id);
	if (ret == -ETIMEDOUT ||
	    (!ret && !phy_id_compare_vendor(phy_id, PHY_VENDOR_AEONSEMI))) {
		phydev_err(phydev, "no usable PHY ID, last read %08x\n",
			   phy_id);
		return 0;
	}
	if (ret < 0)
		return ret;

	/* With PHY ID not the generic AS21xxx one assume
	 * the firmware just loaded
	 */
	if (phy_id != PHY_ID_AS21XXX)
		return phy_id == phydrv->phy_id;

	/* Allocate temp priv and load the firmware */
	priv = kzalloc_obj(*priv);
	if (!priv)
		return -ENOMEM;

	mutex_init(&priv->ipc_lock);

	ret = aeon_firmware_load(phydev);
	if (ret)
		goto out;

	/* Sync parity... */
	ret = aeon_ipc_sync_parity(phydev, priv);
	if (ret)
		goto out;

	/* ...and send a third NOOP cmd to wait for firmware finish loading */
	ret = aeon_ipc_noop(phydev, priv, &ret_sts);
	if (ret)
		goto out;

out:
	mutex_destroy(&priv->ipc_lock);
	kfree(priv);

	/* Return can either be 0 or a negative error code.
	 * Returning 0 here means THIS is NOT a suitable PHY.
	 *
	 * For the specific case of the generic Aeonsemi PHY ID that
	 * needs the firmware the be loaded first to have a correct PHY ID,
	 * this is OK as a matching PHY ID will be found right after.
	 * This relies on the driver probe order where the first PHY driver
	 * probed is the generic one.
	 */
	return ret;
}

static int as21xxx_read_mmd(struct phy_device *phydev, int devad,
			    u16 regnum)
{
	struct mii_bus *bus = phydev->mdio.bus;
	int val;

	/* The first C45 response belongs to the preceding transaction. */
	__mdiobus_c45_read(bus, phydev->mdio.addr, devad, regnum);

	__mdiobus_write(bus, 0x0, MII_BMSR, 0x1);

	val = __mdiobus_c45_read(bus, phydev->mdio.addr, devad, regnum);

	__mdiobus_write(bus, 0x0, MII_BMSR, 0x1);

	return val;
}

static struct phy_driver as21xxx_drivers[] = {
	{
		/* PHY expose in C45 as 0x7500 0x9410
		 * before firmware is loaded.
		 * This driver entry must be attempted first to load
		 * the firmware and thus update the ID registers.
		 */
		PHY_ID_MATCH_EXACT(PHY_ID_AS21XXX),
		.name		= "Aeonsemi AS21xxx",
		.match_phy_device = as21xxx_match_phy_device,
	},
	{
		PHY_ID_MATCH_EXACT(PHY_ID_AS21011JB1),
		.name		= "Aeonsemi AS21011JB1",
		.probe		= as21xxx_probe,
		.get_features	= as21xxx_get_features,
		.config_init	= as21xxx_config_init,
		.match_phy_device = as21xxx_match_phy_device,
		.config_aneg	= as21xxx_config_aneg,
		.read_status	= as21xxx_read_status,
		.read_mmd	= as21xxx_read_mmd,
		.led_brightness_set = as21xxx_led_brightness_set,
		.led_hw_is_supported = as21xxx_led_hw_is_supported,
		.led_hw_control_set = as21xxx_led_hw_control_set,
		.led_hw_control_get = as21xxx_led_hw_control_get,
		.led_polarity_set = as21xxx_led_polarity_set,
		.flags = PHY_DETACH_NO_HW_RESET,
	},
	{
		PHY_ID_MATCH_EXACT(PHY_ID_AS21011PB1),
		.name		= "Aeonsemi AS21011PB1",
		.probe		= as21xxx_probe,
		.get_features	= as21xxx_get_features,
		.config_init	= as21xxx_config_init,
		.match_phy_device = as21xxx_match_phy_device,
		.config_aneg	= as21xxx_config_aneg,
		.read_status	= as21xxx_read_status,
		.read_mmd	= as21xxx_read_mmd,
		.led_brightness_set = as21xxx_led_brightness_set,
		.led_hw_is_supported = as21xxx_led_hw_is_supported,
		.led_hw_control_set = as21xxx_led_hw_control_set,
		.led_hw_control_get = as21xxx_led_hw_control_get,
		.led_polarity_set = as21xxx_led_polarity_set,
		.flags = PHY_DETACH_NO_HW_RESET,
	},
	{
		PHY_ID_MATCH_EXACT(PHY_ID_AS21010PB1),
		.name		= "Aeonsemi AS21010PB1",
		.probe		= as21xxx_probe,
		.get_features	= as21xxx_get_features,
		.config_init	= as21xxx_config_init,
		.match_phy_device = as21xxx_match_phy_device,
		.config_aneg	= as21xxx_config_aneg,
		.read_status	= as21xxx_read_status,
		.read_mmd	= as21xxx_read_mmd,
		.led_brightness_set = as21xxx_led_brightness_set,
		.led_hw_is_supported = as21xxx_led_hw_is_supported,
		.led_hw_control_set = as21xxx_led_hw_control_set,
		.led_hw_control_get = as21xxx_led_hw_control_get,
		.led_polarity_set = as21xxx_led_polarity_set,
		.flags = PHY_DETACH_NO_HW_RESET,
	},
	{
		PHY_ID_MATCH_EXACT(PHY_ID_AS21010JB1),
		.name		= "Aeonsemi AS21010JB1",
		.probe		= as21xxx_probe,
		.get_features	= as21xxx_get_features,
		.config_init	= as21xxx_config_init,
		.match_phy_device = as21xxx_match_phy_device,
		.config_aneg	= as21xxx_config_aneg,
		.read_status	= as21xxx_read_status,
		.read_mmd	= as21xxx_read_mmd,
		.led_brightness_set = as21xxx_led_brightness_set,
		.led_hw_is_supported = as21xxx_led_hw_is_supported,
		.led_hw_control_set = as21xxx_led_hw_control_set,
		.led_hw_control_get = as21xxx_led_hw_control_get,
		.led_polarity_set = as21xxx_led_polarity_set,
		.flags = PHY_DETACH_NO_HW_RESET,
	},
	{
		PHY_ID_MATCH_EXACT(PHY_ID_AS21210PB1),
		.name		= "Aeonsemi AS21210PB1",
		.probe		= as21xxx_probe,
		.config_init	= as21xxx_config_init,
		.match_phy_device = as21xxx_match_phy_device,
		.config_aneg	= as21xxx_config_aneg,
		.read_status	= as21xxx_read_status,
		.read_mmd	= as21xxx_read_mmd,
		.led_brightness_set = as21xxx_led_brightness_set,
		.led_hw_is_supported = as21xxx_led_hw_is_supported,
		.led_hw_control_set = as21xxx_led_hw_control_set,
		.led_hw_control_get = as21xxx_led_hw_control_get,
		.led_polarity_set = as21xxx_led_polarity_set,
		.flags = PHY_DETACH_NO_HW_RESET,
	},
	{
		PHY_ID_MATCH_EXACT(PHY_ID_AS21510JB1),
		.name		= "Aeonsemi AS21510JB1",
		.probe		= as21xxx_probe,
		.config_init	= as21xxx_config_init,
		.match_phy_device = as21xxx_match_phy_device,
		.config_aneg	= as21xxx_config_aneg,
		.read_status	= as21xxx_read_status,
		.read_mmd	= as21xxx_read_mmd,
		.led_brightness_set = as21xxx_led_brightness_set,
		.led_hw_is_supported = as21xxx_led_hw_is_supported,
		.led_hw_control_set = as21xxx_led_hw_control_set,
		.led_hw_control_get = as21xxx_led_hw_control_get,
		.led_polarity_set = as21xxx_led_polarity_set,
		.flags = PHY_DETACH_NO_HW_RESET,
	},
	{
		PHY_ID_MATCH_EXACT(PHY_ID_AS21510PB1),
		.name		= "Aeonsemi AS21510PB1",
		.probe		= as21xxx_probe,
		.config_init	= as21xxx_config_init,
		.match_phy_device = as21xxx_match_phy_device,
		.config_aneg	= as21xxx_config_aneg,
		.read_status	= as21xxx_read_status,
		.read_mmd	= as21xxx_read_mmd,
		.led_brightness_set = as21xxx_led_brightness_set,
		.led_hw_is_supported = as21xxx_led_hw_is_supported,
		.led_hw_control_set = as21xxx_led_hw_control_set,
		.led_hw_control_get = as21xxx_led_hw_control_get,
		.led_polarity_set = as21xxx_led_polarity_set,
		.flags = PHY_DETACH_NO_HW_RESET,
	},
	{
		PHY_ID_MATCH_EXACT(PHY_ID_AS21511JB1),
		.name		= "Aeonsemi AS21511JB1",
		.probe		= as21xxx_probe,
		.config_init	= as21xxx_config_init,
		.match_phy_device = as21xxx_match_phy_device,
		.config_aneg	= as21xxx_config_aneg,
		.read_status	= as21xxx_read_status,
		.read_mmd	= as21xxx_read_mmd,
		.led_brightness_set = as21xxx_led_brightness_set,
		.led_hw_is_supported = as21xxx_led_hw_is_supported,
		.led_hw_control_set = as21xxx_led_hw_control_set,
		.led_hw_control_get = as21xxx_led_hw_control_get,
		.led_polarity_set = as21xxx_led_polarity_set,
		.flags = PHY_DETACH_NO_HW_RESET,
	},
	{
		PHY_ID_MATCH_EXACT(PHY_ID_AS21210JB1),
		.name		= "Aeonsemi AS21210JB1",
		.probe		= as21xxx_probe,
		.config_init	= as21xxx_config_init,
		.match_phy_device = as21xxx_match_phy_device,
		.config_aneg	= as21xxx_config_aneg,
		.read_status	= as21xxx_read_status,
		.read_mmd	= as21xxx_read_mmd,
		.led_brightness_set = as21xxx_led_brightness_set,
		.led_hw_is_supported = as21xxx_led_hw_is_supported,
		.led_hw_control_set = as21xxx_led_hw_control_set,
		.led_hw_control_get = as21xxx_led_hw_control_get,
		.led_polarity_set = as21xxx_led_polarity_set,
		.flags = PHY_DETACH_NO_HW_RESET,
	},
	{
		PHY_ID_MATCH_EXACT(PHY_ID_AS21511PB1),
		.name		= "Aeonsemi AS21511PB1",
		.probe		= as21xxx_probe,
		.config_init	= as21xxx_config_init,
		.match_phy_device = as21xxx_match_phy_device,
		.config_aneg	= as21xxx_config_aneg,
		.read_status	= as21xxx_read_status,
		.read_mmd	= as21xxx_read_mmd,
		.led_brightness_set = as21xxx_led_brightness_set,
		.led_hw_is_supported = as21xxx_led_hw_is_supported,
		.led_hw_control_set = as21xxx_led_hw_control_set,
		.led_hw_control_get = as21xxx_led_hw_control_get,
		.led_polarity_set = as21xxx_led_polarity_set,
		.flags = PHY_DETACH_NO_HW_RESET,
	},
};
module_phy_driver(as21xxx_drivers);

static struct mdio_device_id __maybe_unused as21xxx_tbl[] = {
	{ PHY_ID_MATCH_VENDOR(PHY_VENDOR_AEONSEMI) },
	{ }
};
MODULE_DEVICE_TABLE(mdio, as21xxx_tbl);

MODULE_DESCRIPTION("Aeonsemi AS21xxx PHY driver");
MODULE_AUTHOR("Christian Marangi <ansuelsmth@gmail.com>");
MODULE_LICENSE("GPL");
