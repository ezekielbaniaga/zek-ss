/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 Ezekiel Edmund O. Baniaga */

#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>
#include "ss.h"

struct host host;

static char temp_path[64];

/* Prefer the CPU's own sensor (k10temp on AMD, coretemp on Intel). */
static void find_temp(void)
{
	static const char *names[] = { "k10temp", "coretemp", "acpitz" };
	char path[64], name[32];

	for (int n = 0; n < 3; n++) {
		for (int i = 0; i < 16; i++) {
			FILE *f;

			snprintf(path, sizeof path, "/sys/class/hwmon/hwmon%d/name", i);
			if (!(f = fopen(path, "r")))
				continue;
			if (fscanf(f, "%31s", name) == 1 && !strcmp(name, names[n])) {
				snprintf(temp_path, sizeof temp_path,
					 "/sys/class/hwmon/hwmon%d/temp1_input", i);
				strcpy(host.temp_label, n == 0 ? "Tctl" : n == 1 ? "Tpkg" : "temp");
				fclose(f);
				return;
			}
			fclose(f);
		}
	}
	strcpy(host.temp_label, "temp");
}

void host_update(void)
{
	char key[64];
	unsigned long v, total = 0, avail = 0;
	FILE *f;

	if (!host.kernel[0]) {
		struct utsname u;

		if (uname(&u) == 0)
			snprintf(host.kernel, sizeof host.kernel, "%s", u.release);
		find_temp();
	}
	if ((f = fopen("/proc/uptime", "r"))) {
		if (fscanf(f, "%lf", &host.uptime) != 1)
			host.uptime = 0;
		fclose(f);
	}
	if ((f = fopen("/proc/loadavg", "r"))) {
		if (fscanf(f, "%lf %lf %lf %d/%d", &host.load[0], &host.load[1], &host.load[2],
			   &host.running, &host.procs) != 5)
			host.procs = 0;
		fclose(f);
	}
	if ((f = fopen("/proc/meminfo", "r"))) {
		while (fscanf(f, "%63s %lu kB", key, &v) == 2) {
			if (!strcmp(key, "MemTotal:"))
				total = v;
			else if (!strcmp(key, "MemAvailable:"))
				avail = v;
		}
		fclose(f);
		host.mem_total = total / 1048576.0;
		host.mem_used = (total - avail) / 1048576.0;
	}
	host.temp = 0;
	if (temp_path[0] && (f = fopen(temp_path, "r"))) {
		int milli;

		if (fscanf(f, "%d", &milli) == 1)
			host.temp = milli / 1000.0;
		fclose(f);
	}
}
