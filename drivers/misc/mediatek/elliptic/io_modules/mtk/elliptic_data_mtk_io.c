// SPDX-License-Identifier: GPL-2.0

/*
 * Copyright (c) 2014-2020, Elliptic Laboratories AS. All rights reserved.
 * Elliptic Labs Linux driver
 */

#include <linux/delay.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/kfifo.h>
#include <linux/module.h>
#include <linux/mutex.h>

#include "elliptic_data_io.h"
#include "elliptic_device.h"
#include "elliptic_mixer_controls.h"
#include "elliptic_data_mtk_io.h"
#include "scp_rv.h"

#define ELLIPTIC_DRAM_PAYLOAD_MAX_OFFSET ((uint16_t) 64)
#define ELLIPTIC_SCP_IPI_RETRY_TIMES 1000

static elliptic_ipi_scp_to_host_message_t usnd_ipi_receive;
static struct scp_elliptic_reserved_mem_t debug_segment;
static DECLARE_KFIFO_PTR(ipi_fifo, elliptic_ipi_scp_to_host_message_t);
static struct tasklet_struct ipi_tasklet;
static int ipi_irq;

int32_t elliptic_debug_io_open(void)
{
	if (!debug_segment.virt)
		return -ENODEV;

	smp_store_release(&debug_segment.reserved, 1);
	return elliptic_data_io_write(ELLIPTIC_INIT_DEBUG_SEGMENT,
				(const char *)&debug_segment,
				sizeof(debug_segment));
}

int32_t elliptic_debug_io_close(void)
{
	pr_info("[ELUS] %s()", __func__);
	return 0;
}

int elliptic_io_open_port(int portid) {
	return 0;
}


int elliptic_io_close_port(int portid) {
	return 0;
}

static void copy_to_local_ap_cache(
	const char *name, uint32_t shared_object_id, size_t shared_object_size,
	elliptic_scp_to_host_message_header_t *msg_header, void *payload)
{
	if (msg_header->data_size == shared_object_size) {
		struct elliptic_shared_data_block *data_block =
		    elliptic_get_shared_obj(shared_object_id);
		memcpy(data_block->buffer, payload, shared_object_size);
		pr_info("[ELUS] %s copied to local AP cache, size: %u",
			       name, msg_header->data_size);
	} else {
		pr_debug("[ELUS] %s - illegal size: %u",
			name, msg_header->data_size);
	}
}
static elliptic_scp_to_host_message_header_t *get_header(
	elliptic_dram_payload_t *dram_payload, uint16_t header_id)
{
	size_t i;

	if (dram_payload == NULL)
		return NULL;
	for (i = 0; i < ELLIPTIC_DRAM_PAYLOAD_MAX_OFFSET; ++i) {
		elliptic_scp_to_host_message_header_t *header =
			(elliptic_scp_to_host_message_header_t *)
			(dram_payload + i);
		if (header->dram_payload_offset == header_id)
			return header;
	}
	return NULL;
}

static elliptic_dram_payload_t temp_buffer[ELLIPTIC_DRAM_PAYLOAD_MAX_OFFSET]
	__aligned(__alignof__(elliptic_scp_to_host_message_header_t));
static uint16_t current_ipi_counter;

static void elliptic_data_io_ipi_handle_task(unsigned long unused)
{
	elliptic_ipi_scp_to_host_message_t msg;

	while (kfifo_get(&ipi_fifo, &msg)) {
		elliptic_dram_payload_t *dram_payload = NULL;
		uint16_t target = msg.header.dram_payload_offset;

		if ((uint16_t)(target - current_ipi_counter) > ARRAY_SIZE(temp_buffer))
			current_ipi_counter = target - ARRAY_SIZE(temp_buffer);

		if (smp_load_acquire(&debug_segment.reserved)) {
			memcpy_fromio(temp_buffer, (void __iomem *)debug_segment.virt,
				      sizeof(temp_buffer));
			dram_payload = temp_buffer;
		}

		while (current_ipi_counter != target) {
			elliptic_scp_to_host_message_header_t *header;
			void *payload;
			int ret;

			header = get_header(dram_payload, ++current_ipi_counter);
			if (header && header->data_size <= sizeof(*temp_buffer) - sizeof(*header)) {
				payload = header + 1;
			} else if (current_ipi_counter == target &&
				   msg.header.data_size <= sizeof(msg.data)) {
				header = &msg.header;
				payload = msg.data;
			} else {
				pr_debug("[ELUS] Missing payload %u\n", current_ipi_counter);
				continue;
			}
			switch (header->parameter_id) {
			case ELLIPTIC_ULTRASOUND_PARAM_ID_ENGINE_VERSION:
				copy_to_local_ap_cache("engine_version",
							ELLIPTIC_OBJ_ID_VERSION_INFO,
							ELLIPTIC_VERSION_INFO_SIZE,
							header, payload);
				break;
			case ELLIPTIC_ULTRASOUND_PARAM_ID_BUILD_BRANCH:
				copy_to_local_ap_cache("build_branch",
							ELLIPTIC_OBJ_ID_BRANCH_INFO,
							ELLIPTIC_BRANCH_INFO_SIZE,
							header, payload);
				break;
			case ELLIPTIC_ULTRASOUND_PARAM_ID_TAG:
				copy_to_local_ap_cache("tag", ELLIPTIC_OBJ_ID_TAG_INFO,
							ELLIPTIC_TAG_INFO_SIZE, header,
							payload);
				break;
			case ELLIPTIC_ULTRASOUND_PARAM_ID_CALIBRATION_DATA:
				copy_to_local_ap_cache("calib_data",
							ELLIPTIC_OBJ_ID_CALIBRATION_DATA,
							ELLIPTIC_CALIBRATION_DATA_SIZE,
							header, payload);
				break;
			case ELLIPTIC_ULTRASOUND_PARAM_ID_CALIBRATION_V2_DATA:
				copy_to_local_ap_cache("calib_v2_data",
							ELLIPTIC_OBJ_ID_CALIBRATION_V2_DATA,
							ELLIPTIC_CALIBRATION_V2_DATA_SIZE,
							header, payload);
				break;
			case ELLIPTIC_ULTRASOUND_PARAM_ID_DIAGNOSTICS_DATA:
				copy_to_local_ap_cache("diag_data",
							ELLIPTIC_OBJ_ID_DIAGNOSTICS_DATA,
							ELLIPTIC_DIAGNOSTICS_DATA_SIZE,
							header, payload);
				break;
			case ELLIPTIC_ULTRASOUND_PARAM_ID_GRYO_FREQ:
				copy_to_local_ap_cache("gyro_freq",
							ELLIPTIC_OBJ_ID_GYRO_FREQ,
							ELLIPTIC_GYRO_FREQ_SIZE,
							header, payload);
				break;
			case ELLIPTIC_ULTRASOUND_PARAM_ID_ENGINE_DATA:
				ret = elliptic_data_push(
					ELLIPTIC_ALL_DEVICES,
					payload,
					header->data_size,
					ELLIPTIC_DATA_PUSH_FROM_KERNEL);

				if (ret != 0)
					pr_err("[ELUS] failed to push payload to elliptic device");
				break;
			default:
				pr_warn("[ELUS] illegal param id: %u",
					header->parameter_id);
				break;
			}
		}
	}
}

static int elliptic_data_io_ipi_handler(unsigned int id, void *prdata,
				       void *data, unsigned int len)
{
	elliptic_ipi_scp_to_host_message_t *msg = data;

	if (len != sizeof(*msg))
		return -EINVAL;

	if (!kfifo_put(&ipi_fifo, *msg))
		return -ENOSPC;

	tasklet_hi_schedule(&ipi_tasklet);
	return 0;
}

int elliptic_data_io_initialize(void)
{
	struct mtk_mbox_pin_recv *pin;
	int ret;

	if (!scp_ipidev.ipi_inited)
		return -ENODEV;

	pin = scp_ipidev.table[IPI_IN_ELLIPTIC_ULTRA_0].pin_recv;
	if (!pin || pin->msg_size * MBOX_SLOT_SIZE != sizeof(usnd_ipi_receive) ||
	    pin->cb_ctx_opt != MBOX_CB_IN_ISR)
		return -EINVAL;

	ipi_irq = scp_ipidev.mbdev->info_table[pin->mbox].irq_num;
	if (ipi_irq <= 0)
		return -ENODEV;

	debug_segment.phys = scp_get_reserve_mem_phys(SCP_ELLIPTIC_DEBUG_MEM);
	debug_segment.size = scp_get_reserve_mem_size(SCP_ELLIPTIC_DEBUG_MEM);
	if (debug_segment.size >= sizeof(temp_buffer))
		debug_segment.virt = scp_get_reserve_mem_virt(SCP_ELLIPTIC_DEBUG_MEM);

	ret = kfifo_alloc(&ipi_fifo, ELLIPTIC_SCP_IPI_MSG_FIFO_NUM, GFP_KERNEL);
	if (ret)
		return ret;

	tasklet_init(&ipi_tasklet, elliptic_data_io_ipi_handle_task, 0);

	/* Serialize changes to the receive buffer and callback against the ISR. */
	disable_irq(ipi_irq);
	ret = mtk_ipi_register(&scp_ipidev, IPI_IN_ELLIPTIC_ULTRA_0,
			       elliptic_data_io_ipi_handler, NULL, &usnd_ipi_receive);
	enable_irq(ipi_irq);
	if (ret != IPI_ACTION_DONE) {
		kfifo_free(&ipi_fifo);
		return -EIO;
	}

	return 0;
}

static DEFINE_MUTEX(ipi_send_mutex);
int32_t elliptic_data_io_write(uint32_t message_id, const char *data,
	size_t data_size)
{
	static elliptic_ipi_host_to_scp_message_t host_message /*= {0}*/;
	int ipi_result;
	int retry = 0;

	pr_debug("[ELUS] %s,", __func__);
	mutex_lock(&ipi_send_mutex);
	pr_debug("[ELUS] %s, get lock\n", __func__);
	/* clear send buffer */
	memset(&host_message, 0, sizeof(host_message));

	host_message.header.elliptic_ipi_message_id = message_id;

	host_message.header.data_size =
		min_t(size_t, data_size, sizeof(host_message.data));
	memcpy(host_message.data, data, host_message.header.data_size);

	if (data_size > sizeof(host_message.data)) {
		// pr_err("[ELUS] %s() failed to send (%zu > %zu)\n",
			// __func__, data_size, sizeof(host_message.data));
		pr_err("[ELUS] %s(%d) failed to send (%zu > %zu)\n",
		       __func__, message_id, data_size, sizeof(host_message.data));
		mutex_unlock(&ipi_send_mutex);
		return -1;
	}


	do {
		ipi_result = mtk_ipi_send(&scp_ipidev,
					IPI_OUT_ELLIPTIC_ULTRA_0,
					0,
					&host_message,
					PIN_OUT_SIZE_ELLIPTIC_ULTRA_0,
					0);
		if (ipi_result == IPI_PIN_BUSY) {
			if (retry++ == ELLIPTIC_SCP_IPI_RETRY_TIMES) {
				pr_err("%s: [ELUS] retry fail\n", __func__);
				break;
			}
			if (retry % 100 == 0)
				usleep_range(1000, 2000);
		}
	} while (ipi_result == IPI_PIN_BUSY);

	if (ipi_result != IPI_ACTION_DONE) {
		pr_err("[ELUS] %s failed to send %d \n", __func__, ipi_result);
		mutex_unlock(&ipi_send_mutex);
		return 0;
	}

	mutex_unlock(&ipi_send_mutex);
	pr_debug("[ELUS] %s success\n", __func__);
	return ipi_result != IPI_ACTION_DONE;
}


int elliptic_data_io_cleanup(void)
{
	disable_irq(ipi_irq);
	mtk_ipi_unregister(&scp_ipidev, IPI_IN_ELLIPTIC_ULTRA_0);
	enable_irq(ipi_irq);

	tasklet_kill(&ipi_tasklet);
	kfifo_free(&ipi_fifo);
	return 0;
}
