/*
 * Copyright (c) 2024 BayLibre SAS
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "zephyr/net/net_if.h"
#include "zephyr/sys/printk.h"
#include <stdint.h>
#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(net_ptp_sample, LOG_LEVEL_DBG);

#include <zephyr/kernel.h>

#include <errno.h>
#include <stdlib.h>

#include "ptp/clock.h"
#include "ptp/port.h"

#include <zephyr/drivers/ptp_clock.h>
#include <zephyr/drivers/hwinfo.h>

#include <zephyr/net/sntp.h>

#include <stddef.h>
#include <zephyr/posix/netinet/in.h>
#include <zephyr/posix/sys/socket.h>
#include <zephyr/posix/arpa/inet.h>
#include <zephyr/net/socket.h>
 

static int run_duration = CONFIG_NET_SAMPLE_RUN_DURATION;
static struct k_work_delayable stop_sample;
static struct k_sem quit_lock;

static void stop_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	k_sem_give(&quit_lock);
}


static int get_current_status(void)
{
	struct ptp_port *port;
	sys_slist_t *ports_list = ptp_clock_ports_list();

	if (!ports_list || sys_slist_len(ports_list) == 0) {
		return -EINVAL;
	}

	port = CONTAINER_OF(sys_slist_peek_head(ports_list), struct ptp_port, node);

	if (!port) {
		return -EINVAL;
	}

	switch (ptp_port_state(port)) {
	case PTP_PS_INITIALIZING:
	case PTP_PS_FAULTY:
	case PTP_PS_DISABLED:
	case PTP_PS_LISTENING:
	case PTP_PS_PRE_TIME_TRANSMITTER:
	case PTP_PS_PASSIVE:
	case PTP_PS_UNCALIBRATED:
		printk("FAIL\n");
		return 0;
	case PTP_PS_TIME_RECEIVER:
		printk("TIME RECEIVER\n");
		return 2;
	case PTP_PS_TIME_TRANSMITTER:
	case PTP_PS_GRAND_MASTER:
		printk("TIME TRANSMITTER\n");
		return 1;
	}

	return -1;
}

void init_testing(void)
{
	uint32_t uptime = k_uptime_get_32();
	int ret;

	if (run_duration == 0) {
		return;
	}

	k_sem_init(&quit_lock, 0, K_SEM_MAX_LIMIT);

	k_work_init_delayable(&stop_sample, stop_handler);
	k_work_reschedule(&stop_sample, K_SECONDS(run_duration));

	k_sem_take(&quit_lock, K_FOREVER);

	LOG_INF("Stopping after %u seconds",
		(k_uptime_get_32() - uptime) / 1000);

	/* Try to figure out what is the sync state.
	 * Return:
	 *  <0 - configuration error
	 *   0 - not time sync
	 *   1 - we are TimeTransmitter
	 *   2 - we are TimeReceiver
	 */
	ret = get_current_status();

	exit(ret);
}

// SNTP
struct sntp_ctx ctx;
struct sockaddr_in addr;
struct sntp_time sntp_time;

int main(void){
	init_testing();


	printk("before sntp prepare");
	addr.sin_family = AF_INET;
	addr.sin_port = htons(123);
	inet_pton(AF_INET, "10.2.33.8", &addr.sin_addr);

	uint8_t uuid_buffer[16];
	hwinfo_get_device_id(uuid_buffer, sizeof(uuid_buffer));
	printk("Device UUID: ");
	for (int i = 0; i < sizeof(uuid_buffer); i++) {
		printk("%02x", uuid_buffer[i]);
	}
	printk("\n");
	// UUID: 36363230004d44310000000a0016003b
	// UUID: 36363230004d44310000000a00060023


	uint32_t reset_cause = 0;
	if(hwinfo_get_reset_cause(&reset_cause) == 0) {
		printk("reset cause: %X.\n", reset_cause);
		hwinfo_clear_reset_cause();
	} else {
		printk("no reset cause supported");
	}

	k_sleep(K_SECONDS(5));
	printk("2 before sntp init");
	memset(&ctx, 0, sizeof(ctx));
	sntp_init(&ctx, (struct sockaddr *) &addr,
		       sizeof(struct sockaddr_in));
    k_sleep(K_SECONDS(5));

	uint64_t last_second = 0;
	const struct device *clk = net_eth_get_ptp_clock(net_if_get_by_index(1));
	struct net_ptp_time tm;
	int64_t ptp_utc_ns = 0;
	bool ptp_valid = false;

	while(1) {
		printk("ping.");
		ptp_valid = false;

		if(clk) {
			get_current_status();

			ptp_clock_get(clk, &tm);

			printk("### Current PTP time (TAI): %llu.%09u,   diff: %llu\n", tm.second, tm.nanosecond, tm.second - last_second);
			last_second = tm.second;

			time_t tai_time = (time_t)(tm.second - 37); /* TAI -> UTC: subtract leap seconds */
			struct tm *ptm = gmtime(&tai_time);
			printk("### PTP date/time (UTC):    %04d-%02d-%02d %02d:%02d:%02d.%09u\n",
				ptm->tm_year + 1900, ptm->tm_mon + 1, ptm->tm_mday,
				ptm->tm_hour, ptm->tm_min, ptm->tm_sec, tm.nanosecond);

			ptp_utc_ns = (int64_t)tai_time * 1000000000LL + (int64_t)tm.nanosecond;
			ptp_valid = true;
		} else {
			printk("no PTP clock available\n");
		}

		printk("3 before sntp query");
		if(sntp_query(&ctx, 4 * MSEC_PER_SEC, &sntp_time) >= 0) {
			time_t now = (time_t)sntp_time.seconds;
			struct tm now_tm;
			gmtime_r(&now, &now_tm);
			/* NTP fraction: 2^-32 seconds -> nanoseconds */
			uint32_t ntp_ns = (uint32_t)(((uint64_t)sntp_time.fraction * 1000000000ULL) >> 32);
			printk("### NTP  date/time (UTC):   %04d-%02d-%02d %02d:%02d:%02d.%09u\n",
				now_tm.tm_year + 1900, now_tm.tm_mon + 1, now_tm.tm_mday,
				now_tm.tm_hour, now_tm.tm_min, now_tm.tm_sec, ntp_ns);

			if (ptp_valid) {
				int64_t ntp_utc_ns = (int64_t)sntp_time.seconds * 1000000000LL + (int64_t)ntp_ns;
				int64_t diff_ns = ptp_utc_ns - ntp_utc_ns;
				int64_t diff_ms = diff_ns / 1000000LL;
				printk("### PTP - NTP diff:         %lld ns  (%lld ms)\n", diff_ns, diff_ms);
			}
		} else {
			printk("### error on SNTP\n");
		}

		k_sleep(K_MSEC(5000));
	}

	return 0;
}
