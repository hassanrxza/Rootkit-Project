/* Sample the controlled CPU workload's cumulative operation counter. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct sample {
	long pid;
	long tick;
	unsigned long long operations;
};

static int read_sample(const char *directory, struct sample *sample)
{
	char path[PATH_MAX];
	FILE *file;
	int parsed;

	if (snprintf(path, sizeof(path), "%s/heartbeat.txt", directory) >=
	    (int)sizeof(path))
		return -1;
	file = fopen(path, "r");
	if (!file)
		return -1;
	parsed = fscanf(file, "pid=%ld tick=%ld ops=%llu", &sample->pid,
			&sample->tick, &sample->operations);
	fclose(file);
	return parsed == 3 ? 0 : -1;
}

static int read_sample_retry(const char *directory, struct sample *sample)
{
	struct timespec retry = { .tv_nsec = 10000000 };
	int attempt;

	for (attempt = 0; attempt < 10; attempt++) {
		if (!read_sample(directory, sample))
			return 0;
		nanosleep(&retry, NULL);
	}
	return -1;
}

static long long ns(const struct timespec *time)
{
	return (long long)time->tv_sec * 1000000000LL + time->tv_nsec;
}

int main(int argc, char **argv)
{
	struct sample first, last;
	struct timespec start, finish, pause;
	char *end;
	long seconds;
	long long elapsed;
	unsigned long long delta;

	if (argc != 4) {
		fprintf(stderr, "Usage: %s STATE LAB_DIRECTORY SECONDS\n", argv[0]);
		return 2;
	}
	errno = 0;
	seconds = strtol(argv[3], &end, 10);
	if (errno || *end || seconds < 1 || seconds > 300)
		return 2;
	if (read_sample_retry(argv[2], &first)) {
		fprintf(stderr, "CPU workload heartbeat unavailable\n");
		return 1;
	}
	clock_gettime(CLOCK_MONOTONIC_RAW, &start);
	pause.tv_sec = seconds;
	pause.tv_nsec = 0;
	while (nanosleep(&pause, &pause) && errno == EINTR)
		;
	clock_gettime(CLOCK_MONOTONIC_RAW, &finish);
	if (read_sample_retry(argv[2], &last) || last.pid != first.pid ||
	    last.operations < first.operations) {
		fprintf(stderr, "workload changed during sample\n");
		return 1;
	}
	elapsed = ns(&finish) - ns(&start);
	delta = last.operations - first.operations;
	puts("state,pid,elapsed_ns,operations,operations_per_second");
	printf("%s,%ld,%lld,%llu,%.0f\n", argv[1], first.pid, elapsed,
	       delta, delta * 1e9 / elapsed);
	return 0;
}
