/* Repeated directory-enumeration latency measurements. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static long long ns(const struct timespec *time)
{
	return (long long)time->tv_sec * 1000000000LL + time->tv_nsec;
}

int main(int argc, char **argv)
{
	char *end;
	long repetitions, iteration;
	const char *label, *directory;
	struct timespec start, finish;
	struct dirent *entry;
	DIR *stream;
	int entries;

	if (argc != 4) {
		fprintf(stderr, "Usage: %s STATE DIRECTORY REPETITIONS\n", argv[0]);
		return 2;
	}
	label = argv[1];
	directory = argv[2];
	errno = 0;
	repetitions = strtol(argv[3], &end, 10);
	if (errno || *end || repetitions < 1 || repetitions > 10000)
		return 2;
	puts("state,directory,iteration,entries,latency_ns");
	for (iteration = 0; iteration < repetitions; iteration++) {
		clock_gettime(CLOCK_MONOTONIC_RAW, &start);
		stream = opendir(directory);
		if (!stream) {
			perror(directory);
			return 1;
		}
		entries = 0;
		errno = 0;
		while ((entry = readdir(stream)))
			entries++;
		if (errno) {
			perror("readdir");
			closedir(stream);
			return 1;
		}
		closedir(stream);
		clock_gettime(CLOCK_MONOTONIC_RAW, &finish);
		printf("%s,%s,%ld,%d,%lld\n", label, directory, iteration,
		       entries, ns(&finish) - ns(&start));
	}
	return 0;
}
