/* Summarize raw latency samples and draw a portable SVG comparison. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SAMPLES 10000
#define MAX_SERIES 16

struct series {
	char state[64];
	char directory[256];
	long long *samples;
	int count;
	int entries_min;
	int entries_max;
	double median;
	double p95;
};

static int compare_ll(const void *left, const void *right)
{
	long long a = *(const long long *)left;
	long long b = *(const long long *)right;
	return (a > b) - (a < b);
}

static int read_series(const char *path, struct series *series)
{
	char line[512], state[64], directory[256];
	int iteration, entries;
	long long latency;
	FILE *file = fopen(path, "r");

	if (!file) {
		perror(path);
		return -1;
	}
	series->samples = calloc(MAX_SAMPLES, sizeof(long long));
	if (!series->samples) {
		fclose(file);
		return -1;
	}
	series->entries_min = 2147483647;
	while (fgets(line, sizeof(line), file)) {
		if (sscanf(line, "%63[^,],%255[^,],%d,%d,%lld", state,
			   directory, &iteration, &entries, &latency) != 5)
			continue;
		if (series->count == MAX_SAMPLES || latency < 0 || entries < 0) {
			fclose(file);
			return -1;
		}
		if (!series->count) {
			strcpy(series->state, state);
			strcpy(series->directory, directory);
		} else if (strcmp(series->state, state) ||
			   strcmp(series->directory, directory)) {
			fclose(file);
			return -1;
		}
		series->samples[series->count++] = latency;
		if (entries < series->entries_min)
			series->entries_min = entries;
		if (entries > series->entries_max)
			series->entries_max = entries;
	}
	fclose(file);
	if (!series->count)
		return -1;
	qsort(series->samples, series->count, sizeof(long long), compare_ll);
	if (series->count & 1)
		series->median = series->samples[series->count / 2];
	else
		series->median = (series->samples[series->count / 2 - 1] +
			series->samples[series->count / 2]) / 2.0;
	series->p95 = series->samples[(95 * series->count + 99) / 100 - 1];
	return 0;
}

static const char *short_directory(const char *directory)
{
	return !strcmp(directory, "/proc") ? "/proc" : "lab directory";
}

static const char *short_state(const char *state)
{
	if (!strcmp(state, "loaded_inactive"))
		return "inactive";
	return state;
}

static void panel(FILE *out, const struct series *series, int count,
		  const char *directory, int top)
{
	static const char *states[] = { "absent", "loaded_inactive", "active" };
	const struct series *chosen[3] = { NULL, NULL, NULL };
	double max = 1;
	int i, j;

	for (i = 0; i < count; i++) {
		if (strcmp(series[i].directory, directory))
			continue;
		for (j = 0; j < 3; j++)
			if (!strcmp(series[i].state, states[j]))
				chosen[j] = &series[i];
		if (series[i].p95 > max)
			max = series[i].p95;
	}
	fprintf(out, "<text x='45' y='%d' class='title'>%s</text>\n", top,
		short_directory(directory));
	fprintf(out, "<text x='45' y='%d' class='small'>Scale: 0–%.0f μs</text>\n",
		top + 22, max / 1000.0);
	fprintf(out, "<line x1='55' y1='%d' x2='880' y2='%d' stroke='#555'/>\n",
		top + 220, top + 220);
	for (j = 0; j < 3; j++) {
		int x = 110 + j * 260;
		int median_height, p95_height;

		if (!chosen[j])
			continue;
		median_height = (int)(165 * chosen[j]->median / max);
		p95_height = (int)(165 * chosen[j]->p95 / max);
		fprintf(out, "<rect x='%d' y='%d' width='60' height='%d' fill='#2563eb'/>\n",
			x, top + 220 - median_height, median_height);
		fprintf(out, "<rect x='%d' y='%d' width='60' height='%d' fill='#ea580c'/>\n",
			x + 70, top + 220 - p95_height, p95_height);
		fprintf(out, "<text x='%d' y='%d' class='label'>%s</text>\n",
			x, top + 242, short_state(states[j]));
		fprintf(out, "<text x='%d' y='%d' class='small'>%.1f / %.1f μs</text>\n",
			x, top + 260, chosen[j]->median / 1000.0,
			chosen[j]->p95 / 1000.0);
	}
}

int main(int argc, char **argv)
{
	struct series series[MAX_SERIES] = { 0 };
	FILE *svg;
	int count = argc - 2, i, j;
	double baseline;

	if (argc < 4 || count > MAX_SERIES) {
		fprintf(stderr, "Usage: %s CSV... OUTPUT.svg\n", argv[0]);
		return 2;
	}
	for (i = 0; i < count; i++) {
		if (read_series(argv[i + 1], &series[i])) {
			fprintf(stderr, "invalid series: %s\n", argv[i + 1]);
			return 1;
		}
	}
	puts("state,directory,repetitions,entries_min,entries_max,median_ns,p95_ns,median_overhead_pct");
	for (i = 0; i < count; i++) {
		baseline = 0;
		for (j = 0; j < count; j++) {
			if (!strcmp(series[j].state, "absent") &&
			    !strcmp(series[j].directory, series[i].directory))
				baseline = series[j].median;
		}
		printf("%s,%s,%d,%d,%d,%.0f,%.0f,%.1f\n",
			series[i].state, series[i].directory, series[i].count,
			series[i].entries_min, series[i].entries_max,
			series[i].median, series[i].p95,
			baseline > 0 ? 100 * (series[i].median / baseline - 1) : 0);
	}
	svg = fopen(argv[argc - 1], "w");
	if (!svg) {
		perror(argv[argc - 1]);
		return 1;
	}
	fputs("<svg xmlns='http://www.w3.org/2000/svg' width='940' height='700' viewBox='0 0 940 700'>\n"
	      "<rect width='940' height='700' fill='white'/>\n"
	      "<style>text{font-family:Arial,sans-serif;fill:#111827}"
	      ".title{font-size:20px;font-weight:bold}.label{font-size:14px}"
	      ".small{font-size:12px;fill:#4b5563}</style>\n"
	      "<text x='45' y='34' class='title'>Directory enumeration latency</text>\n"
	      "<rect x='620' y='18' width='14' height='14' fill='#2563eb'/>"
	      "<text x='641' y='30' class='small'>median</text>"
	      "<rect x='730' y='18' width='14' height='14' fill='#ea580c'/>"
	      "<text x='751' y='30' class='small'>95th percentile</text>\n", svg);
	panel(svg, series, count, "/proc", 75);
	for (i = 0; i < count; i++)
		if (strcmp(series[i].directory, "/proc")) {
			panel(svg, series, count, series[i].directory, 390);
			break;
		}
	fputs("<text x='45' y='686' class='small'>30 samples per state; VM conditions and entry counts are in summary.csv.</text>\n</svg>\n", svg);
	fclose(svg);
	for (i = 0; i < count; i++)
		free(series[i].samples);
	return 0;
}
