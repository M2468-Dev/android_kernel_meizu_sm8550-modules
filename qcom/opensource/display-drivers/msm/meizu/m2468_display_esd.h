/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _M2468_DISPLAY_ESD_H_
#define _M2468_DISPLAY_ESD_H_

struct dsi_ctrl;
struct dsi_display;

int m2468_display_check_esd(struct dsi_display *display, struct dsi_ctrl *ctrl);

#endif
