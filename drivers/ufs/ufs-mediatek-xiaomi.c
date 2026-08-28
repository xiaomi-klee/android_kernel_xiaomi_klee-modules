// SPDX-License-Identifier: GPL-2.0
/*
 * Xiaomi UFS compatibility hooks used by the vendor storage diagnostics.
 */

#include <linux/errno.h>
#include <linux/export.h>
#include <linux/kernel.h>
#include <linux/printk.h>
#include <linux/rwsem.h>
#include <linux/stddef.h>

#include <linux/spinlock.h>

#include "ufshcd-priv.h"
#include "ufs-mediatek-xiaomi.h"

static struct ufs_xiaomi ufs_xiaomi = {
	.ufs_xiaomi_comp = COMPLETION_INITIALIZER(ufs_xiaomi.ufs_xiaomi_comp),
};

static DEFINE_SPINLOCK(ufs_xiaomi_lock);
static DECLARE_RWSEM(ufs_xiaomi_host_lock);

static void ufs_xiaomi_report_error(const char *reason)
{
	int i;

	for (i = ARRAY_SIZE(ufs_xiaomi.err_reason) - 1; i > 0; i--)
		memcpy(ufs_xiaomi.err_reason[i], ufs_xiaomi.err_reason[i - 1],
		       sizeof(ufs_xiaomi.err_reason[0]));
	strscpy(ufs_xiaomi.err_reason[0], reason, sizeof(ufs_xiaomi.err_reason[0]));
	ufs_xiaomi.err_state++;
}

static void ufshcd_update_err_state(u32 evt, u32 val)
{
	switch (evt) {
	case UFS_EVT_AUTO_HIBERN8_ERR:
		ufs_xiaomi_report_error("auto_hibern8_err\n");
		break;
	case UFS_EVT_FATAL_ERR:
		ufs_xiaomi_report_error("fatal_err\n");
		break;
	case UFS_EVT_LINK_STARTUP_FAIL:
		if (!val)
			ufs_xiaomi_report_error("link_startup_fail_not_present\n");
		else
			ufs_xiaomi_report_error("link_startup_fail\n");
		break;
	case UFS_EVT_RESUME_ERR:
		ufs_xiaomi_report_error("ufs_resume_fail\n");
		break;
	case UFS_EVT_SUSPEND_ERR:
		ufs_xiaomi_report_error("ufs_suspend_fail\n");
		break;
	case UFS_EVT_WL_SUSP_ERR:
		ufs_xiaomi_report_error("wlun_suspend_fail\n");
		break;
	case UFS_EVT_WL_RES_ERR:
		ufs_xiaomi_report_error("wlun_resume_fail\n");
		break;
	case UFS_EVT_HOST_RESET:
		ufs_xiaomi_report_error("host_reset\n");
		break;
	case UFS_EVT_ABORT:
		ufs_xiaomi_report_error("task_abort\n");
		break;
	case 0x1e:
		ufs_xiaomi_report_error("wait_uic_cmd_fail\n");
		break;
	case 0x1f:
		ufs_xiaomi_report_error("wait_dev_cmd_fail\n");
		break;
	case 0x20:
		ufs_xiaomi_report_error("uic_pwr_ctrl_fail\n");
		break;
	case 0x21:
		ufs_xiaomi_report_error("hibern8_enter_fail\n");
		break;
	case 0x22:
		ufs_xiaomi_report_error("hibern8_exit_fail\n");
		break;
	case 0x23:
		ufs_xiaomi_report_error("change_pwr_mode_fail\n");
		break;
	case 0x24:
		ufs_xiaomi_report_error("err_handler\n");
		break;
	case 0x25:
		ufs_xiaomi_report_error("try_to_abort_task\n");
		break;
	default:
		break;
	}
}

static void ufshcd_update_uic_error_cnt(u32 evt, u32 val)
{
	unsigned long errors;
	unsigned int bit;

	switch (evt) {
	case UFS_EVT_PA_ERR:
		errors = val & 0x1f;
		for_each_set_bit(bit, &errors, 5) {
			ufs_xiaomi.pa_err_cnt_total++;
			if (bit < 4)
				ufs_xiaomi.pa_lane_err_cnt[bit]++;
			else
				ufs_xiaomi.pa_line_reset_err_cnt++;
		}
		break;
	case UFS_EVT_DL_ERR:
		errors = val & 0x7fff;
		for_each_set_bit(bit, &errors, 15) {
			u32 *detail = &ufs_xiaomi.dl_nac_received_err_cnt;

			ufs_xiaomi.dl_err_cnt_total++;
			detail[bit]++;
		}
		break;
	case UFS_EVT_DME_ERR:
		ufs_xiaomi.dme_err_cnt++;
		break;
	default:
		break;
	}
}

void ufs_xiaomi_record_error(struct ufs_hba *hba, u32 evt, u32 val)
{
	unsigned long flags;

	spin_lock_irqsave(&ufs_xiaomi_lock, flags);
	if (ufs_xiaomi.hba == hba) {
		ufshcd_update_err_state(evt, val);
		ufshcd_update_uic_error_cnt(evt, val);
	}
	spin_unlock_irqrestore(&ufs_xiaomi_lock, flags);
}

struct ufs_xiaomi *get_ufs_xiaomi(void)
{
	return &ufs_xiaomi;
}
EXPORT_SYMBOL(get_ufs_xiaomi);

struct ufs_hba *ufs_xiaomi_get_live_hba(void)
{
	struct ufs_hba *hba;

	down_read(&ufs_xiaomi_host_lock);
	hba = READ_ONCE(ufs_xiaomi.hba);
	if (!hba)
		up_read(&ufs_xiaomi_host_lock);
	return hba;
}
EXPORT_SYMBOL_GPL(ufs_xiaomi_get_live_hba);

void ufs_xiaomi_put_live_hba(void)
{
	up_read(&ufs_xiaomi_host_lock);
}
EXPORT_SYMBOL_GPL(ufs_xiaomi_put_live_hba);

void ufs_xiaomi_register_hba(struct ufs_hba *hba)
{
	unsigned long flags;

	down_write(&ufs_xiaomi_host_lock);
	spin_lock_irqsave(&ufs_xiaomi_lock, flags);
	if (!ufs_xiaomi.hba) {
		reinit_completion(&ufs_xiaomi.ufs_xiaomi_comp);
		WRITE_ONCE(ufs_xiaomi.hba, hba);
	}
	spin_unlock_irqrestore(&ufs_xiaomi_lock, flags);
	up_write(&ufs_xiaomi_host_lock);
}

void ufs_xiaomi_unregister_hba(struct ufs_hba *hba)
{
	unsigned long flags;

	down_write(&ufs_xiaomi_host_lock);
	spin_lock_irqsave(&ufs_xiaomi_lock, flags);
	if (ufs_xiaomi.hba == hba)
		WRITE_ONCE(ufs_xiaomi.hba, NULL);
	spin_unlock_irqrestore(&ufs_xiaomi_lock, flags);
	up_write(&ufs_xiaomi_host_lock);
}

void ufs_xiaomi_lun_configured(struct ufs_hba *hba, u64 lun)
{
	unsigned long flags;

	spin_lock_irqsave(&ufs_xiaomi_lock, flags);
	if (lun == 2 && ufs_xiaomi.hba == hba)
		complete_all(&ufs_xiaomi.ufs_xiaomi_comp);
	spin_unlock_irqrestore(&ufs_xiaomi_lock, flags);
}

int ufshcd_query_descriptor_retry_xm(struct ufs_hba *hba,
				     enum query_opcode opcode,
				     enum desc_idn idn, u8 index,
				     u8 selector, u8 *desc_buf,
				     int *buf_len)
{
	return ufshcd_query_descriptor_retry(hba, opcode, idn, index, selector,
					     desc_buf, buf_len);
}
EXPORT_SYMBOL_GPL(ufshcd_query_descriptor_retry_xm);

int ufshcd_read_desc_param_sel(struct ufs_hba *hba, enum desc_idn desc_id,
			       int desc_index, u8 selector,
			       u8 param_offset, u8 *param_read_buf,
			       u8 param_size)
{
	u8 desc_buf[QUERY_DESC_MAX_SIZE];
	int len = sizeof(desc_buf);
	int ret;

	if (desc_id >= QUERY_DESC_IDN_MAX || !param_read_buf || !param_size)
		return -EINVAL;

	ret = ufshcd_query_descriptor_retry_xm(hba,
					      UPIU_QUERY_OPCODE_READ_DESC,
					      desc_id, desc_index, selector,
					      desc_buf, &len);
	if (ret)
		return ret;

	if (len <= QUERY_DESC_DESC_TYPE_OFFSET ||
	    desc_buf[QUERY_DESC_DESC_TYPE_OFFSET] != desc_id)
		return -EINVAL;

	len = min_t(int, len, sizeof(desc_buf));
	len = min_t(int, len, desc_buf[QUERY_DESC_LENGTH_OFFSET]);
	if (param_offset >= len)
		return -EINVAL;

	memcpy(param_read_buf, &desc_buf[param_offset],
	       min_t(int, param_size, len - param_offset));
	return 0;
}
EXPORT_SYMBOL_GPL(ufshcd_read_desc_param_sel);
