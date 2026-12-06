// SPDX-License-Identifier: GPL-2.0-only

#include <video/mipi_display.h>

#include "../dsi/dsi_display.h"
#include "m2468_display_esd.h"

static int m2468_esd_transfer(struct dsi_display *display, struct dsi_ctrl *ctrl,
			      const u8 *tx, size_t len, u8 *rx)
{
	struct dsi_cmd_desc cmd = {
		.msg = {
			.channel = display->panel->mipi_device.channel,
			.type = rx ? MIPI_DSI_DCS_READ : MIPI_DSI_DCS_LONG_WRITE,
			.flags = MIPI_DSI_MSG_UNICAST_COMMAND,
			.tx_buf = tx,
			.tx_len = len,
			.rx_buf = rx,
			.rx_len = rx ? 1 : 0,
		},
		.ctrl_flags = rx ? DSI_CTRL_CMD_READ : 0,
	};
	int rc;

	dsi_display_set_cmd_tx_ctrl_flags(display, &cmd);
	cmd.ctrl_flags &= ~DSI_CTRL_CMD_ASYNC_WAIT;
	rc = dsi_ctrl_transfer_prepare(ctrl, cmd.ctrl_flags);
	if (rc)
		return rc;

	rc = dsi_ctrl_cmd_transfer(ctrl, &cmd);
	dsi_ctrl_transfer_unprepare(ctrl, cmd.ctrl_flags);
	if (rc < 0)
		return rc;
	if (rx && rc != 1)
		return -EIO;

	return 0;
}

int m2468_display_check_esd(struct dsi_display *display, struct dsi_ctrl *ctrl)
{
	static const u8 page0[] = { 0xff, 0x08, 0x38, 0x00 };
	static const u8 page20[] = { 0xff, 0x08, 0x38, 0x20 };
	const u8 power_reg = MIPI_DCS_GET_POWER_MODE;
	const u8 fault_reg = 0xb0;
	u8 power, fault;
	int rc, restore_rc;

	lockdep_assert_held(&display->panel->panel_lock);
	if (!ctrl)
		return -EINVAL;
	if (!dsi_ctrl_validate_host_state(ctrl))
		return 1;

	rc = m2468_esd_transfer(display, ctrl, page0, sizeof(page0), NULL);
	if (rc)
		goto restore_page;
	rc = m2468_esd_transfer(display, ctrl, &power_reg, 1, &power);
	if (rc)
		goto restore_page;
	rc = m2468_esd_transfer(display, ctrl, page20, sizeof(page20), NULL);
	if (rc)
		goto restore_page;
	rc = m2468_esd_transfer(display, ctrl, &fault_reg, 1, &fault);

restore_page:
	restore_rc = m2468_esd_transfer(display, ctrl, page0, sizeof(page0), NULL);
	if (rc)
		return rc;
	if (restore_rc)
		return restore_rc;

	if (power != 0x9c || fault == 0x05 || fault == 0x0f) {
		DSI_ERR("ILI7838E ESD check failed: 0x0a=%#x 0xb0=%#x\n", power, fault);
		return -EIO;
	}

	return 1;
}
