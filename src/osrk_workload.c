/* Controlled process and files for the CS2006 demonstration. */
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stop;

static void on_signal(int signal_number)
{
	(void)signal_number;
	stop = 1;
}

static int write_text(const char *dir, const char *name, const char *text)
{
	char path[PATH_MAX];
	FILE *file;

	if (snprintf(path, sizeof(path), "%s/%s", dir, name) >= (int)sizeof(path))
		return -1;
	file = fopen(path, "w");
	if (!file)
		return -1;
	fputs(text, file);
	return fclose(file);
}

int main(int argc, char **argv)
{
	char text[128];
	long seconds = 60, tick;
	unsigned long long total_ops = 0;
	volatile unsigned long accumulator = 1;
	int cpu_mode;
	char *end;
	struct timespec pause = { .tv_sec = 1 };

	if (argc < 2 || argc > 4) {
		fprintf(stderr, "Usage: %s LAB_DIRECTORY [SECONDS] [--cpu]\n", argv[0]);
		return 2;
	}
	cpu_mode = argc == 4 && !strcmp(argv[3], "--cpu");
	if (argc == 4 && !cpu_mode)
		return 2;
	if (argc >= 3) {
		errno = 0;
		seconds = strtol(argv[2], &end, 10);
		if (errno || *end || seconds < 1 || seconds > 3600)
			return 2;
	}
	if (mkdir(argv[1], 0755) && errno != EEXIST) {
		perror("mkdir");
		return 1;
	}
	if (write_text(argv[1], "target.txt", "controlled target\n") ||
	    write_text(argv[1], "control.txt", "unrelated control\n")) {
		perror("test files");
		return 1;
	}
	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	printf("workload_pid=%ld\n", (long)getpid());
	fflush(stdout);
	for (tick = 0; tick < seconds && !stop; tick++) {
		if (cpu_mode) {
			struct timespec start, current;
			long long elapsed;

			clock_gettime(CLOCK_MONOTONIC, &start);
			do {
				int iteration;

				for (iteration = 0; iteration < 1000; iteration++)
					accumulator = accumulator * 1664525UL + 1013904223UL;
				total_ops += 1000;
				clock_gettime(CLOCK_MONOTONIC, &current);
				elapsed = (current.tv_sec - start.tv_sec) * 1000000000LL +
					(current.tv_nsec - start.tv_nsec);
			} while (elapsed < 1000000000LL && !stop);
		}
		snprintf(text, sizeof(text), "pid=%ld tick=%ld ops=%llu\n",
			 (long)getpid(), tick, total_ops);
		if (write_text(argv[1], "heartbeat.txt", text)) {
			perror("heartbeat");
			return 1;
		}
		if (!cpu_mode)
			nanosleep(&pause, NULL);
	}
	(void)accumulator;
	return 0;
}
