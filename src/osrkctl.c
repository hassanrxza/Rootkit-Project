/* CS2006 lab controller. All kernel requests remain administrator-only. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CONTROL "/proc/osrk_ctl"
#define STATUS_MAX 32768

static int read_status(char *output, size_t size)
{
	int fd;
	ssize_t n;
	size_t used = 0;

	if (size < 2) {
		errno = EINVAL;
		return -1;
	}
	fd = open(CONTROL, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -1;
	while (used < size - 1) {
		n = read(fd, output + used, size - 1 - used);
		if (n <= 0)
			break;
		used += n;
	}
	close(fd);
	if (n < 0)
		return -1;
	if (used == size - 1) {
		errno = EOVERFLOW;
		return -1;
	}
	output[used] = '\0';
	return 0;
}

static int lab_path(char *output, size_t size)
{
	char status[STATUS_MAX], *start, *end;
	size_t length;

	if (read_status(status, sizeof(status)))
		return -1;
	start = strstr(status, "lab_dir=");
	if (!start)
		return -1;
	start += strlen("lab_dir=");
	end = strchr(start, '\n');
	if (!end)
		return -1;
	length = end - start;
	if (length >= size)
		return -1;
	memcpy(output, start, length);
	output[length] = '\0';
	return 0;
}

static bool registered(const char *kind, const char *value)
{
	char status[STATUS_MAX], line[384];

	if (read_status(status, sizeof(status)) ||
	    snprintf(line, sizeof(line), "%s=%s\n", kind, value) >= (int)sizeof(line))
		return false;
	return strstr(status, line) != NULL;
}

static void log_event(const char *request, int error)
{
	char dir[PATH_MAX], path[PATH_MAX];
	struct timespec now;
	FILE *file;
	const char *cursor;

	if (lab_path(dir, sizeof(dir)) ||
	    snprintf(path, sizeof(path), "%s/experiment.csv", dir) >= (int)sizeof(path))
		return;
	file = fopen(path, "a");
	if (!file)
		return;
	if (ftell(file) == 0)
		fputs("timestamp_unix,request,errno\n", file);
	clock_gettime(CLOCK_REALTIME, &now);
	fprintf(file, "%lld.%09ld,\"", (long long)now.tv_sec, now.tv_nsec);
	for (cursor = request; *cursor; cursor++) {
		if (*cursor == '"')
			fputc('"', file);
		fputc(*cursor, file);
	}
	fprintf(file, "\",%d\n", error);
	fclose(file);
}

static int request(const char *text)
{
	int fd = open(CONTROL, O_WRONLY | O_CLOEXEC);
	ssize_t written;
	int saved;

	if (fd < 0) {
		perror(CONTROL);
		return 1;
	}
	written = write(fd, text, strlen(text));
	saved = errno;
	close(fd);
	if (written < 0) {
		fprintf(stderr, "request '%s': %s\n", text, strerror(saved));
		log_event(text, saved);
		return 1;
	}
	log_event(text, 0);
	printf("accepted: %s\n", text);
	return 0;
}

static int enumerated(const char *dir, const char *name)
{
	DIR *stream = opendir(dir);
	struct dirent *entry;
	int found = 0;

	if (!stream) {
		perror(dir);
		return -1;
	}
	errno = 0;
	while ((entry = readdir(stream))) {
		if (!strcmp(entry->d_name, name)) {
			found = 1;
			break;
		}
	}
	if (!found && errno) {
		perror("readdir");
		closedir(stream);
		return -1;
	}
	closedir(stream);
	return found;
}

static int compare_pid(const char *number)
{
	char path[PATH_MAX], dir[PATH_MAX];
	char *end;
	long pid, heartbeat_pid = -1, heartbeat_tick = -1;
	struct stat st;
	int listed;
	bool direct, alive;
	FILE *heartbeat;

	errno = 0;
	pid = strtol(number, &end, 10);
	if (errno || *end || pid <= 0 || pid > INT_MAX) {
		fprintf(stderr, "invalid PID\n");
		return 1;
	}
	snprintf(path, sizeof(path), "/proc/%ld", pid);
	listed = enumerated("/proc", number);
	if (listed < 0)
		return 1;
	direct = stat(path, &st) == 0;
	alive = kill((pid_t)pid, 0) == 0 || errno == EPERM;
	if (!lab_path(dir, sizeof(dir)) &&
	    snprintf(path, sizeof(path), "%s/heartbeat.txt", dir) < (int)sizeof(path)) {
		heartbeat = fopen(path, "r");
		if (heartbeat) {
			if (fscanf(heartbeat, "pid=%ld tick=%ld", &heartbeat_pid,
				   &heartbeat_tick) != 2)
				heartbeat_pid = -1;
			fclose(heartbeat);
		}
	}
	printf("pid=%ld registered=%d listed=%d direct_path=%d "
	       "process_alive=%d heartbeat_pid_match=%d heartbeat_tick=%ld\n",
		pid, registered("pid", number), listed, direct, alive,
		heartbeat_pid == pid, heartbeat_tick);
	return 0;
}

static int compare_file(const char *name)
{
	char dir[PATH_MAX], path[PATH_MAX];
	struct stat st;
	int listed;
	bool direct;

	if (!*name || strchr(name, '/') || lab_path(dir, sizeof(dir))) {
		fprintf(stderr, "invalid name or unavailable lab directory\n");
		return 1;
	}
	if (snprintf(path, sizeof(path), "%s/%s", dir, name) >= (int)sizeof(path))
		return 1;
	listed = enumerated(dir, name);
	if (listed < 0)
		return 1;
	direct = stat(path, &st) == 0;
	printf("file=%s registered=%d listed=%d direct_path=%d\n",
		name, registered("file", name), listed, direct);
	return 0;
}

static int show_log(void)
{
	char dir[PATH_MAX], path[PATH_MAX], line[512];
	FILE *file;

	if (lab_path(dir, sizeof(dir)) ||
	    snprintf(path, sizeof(path), "%s/experiment.csv", dir) >= (int)sizeof(path))
		return 1;
	file = fopen(path, "r");
	if (!file) {
		perror(path);
		return 1;
	}
	while (fgets(line, sizeof(line), file))
		fputs(line, stdout);
	fclose(file);
	return 0;
}

static int dispatch(int argc, char **argv)
{
	char command[384];
	char status[STATUS_MAX];
	const char *action = argv[0];

	if (argc == 1 && !strcmp(action, "status")) {
		if (read_status(status, sizeof(status))) {
			perror(CONTROL);
			return 1;
		}
		fputs(status, stdout);
		return 0;
	}
	if (argc == 1 && (!strcmp(action, "enable") ||
			  !strcmp(action, "disable") || !strcmp(action, "reset")))
		return request(action);
	if (argc == 1 && !strcmp(action, "log"))
		return show_log();
	if (argc == 3 && (!strcmp(action, "add") || !strcmp(action, "del")) &&
	    (!strcmp(argv[1], "pid") || !strcmp(argv[1], "file"))) {
		if (snprintf(command, sizeof(command), "%s %s %s", action,
			     argv[1], argv[2]) >= (int)sizeof(command))
			return 1;
		return request(command);
	}
	if (argc == 3 && !strcmp(action, "compare")) {
		if (!strcmp(argv[1], "pid"))
			return compare_pid(argv[2]);
		if (!strcmp(argv[1], "file"))
			return compare_file(argv[2]);
	}
	fprintf(stderr, "Usage: osrkctl [status|enable|disable|reset|log|"
		"add pid N|del pid N|add file NAME|del file NAME|"
		"compare pid N|compare file NAME]\n");
	return 2;
}

static int menu(void)
{
	char line[256], arg[256];
	char *args[3];
	int choice;

	for (;;) {
		puts("\n1 Status  2 Add PID  3 Remove PID  4 Add file  5 Remove file");
		puts("6 Enable  7 Disable  8 Compare PID  9 Compare file");
		puts("10 Reset  11 Show log  0 Quit");
		fputs("Choice: ", stdout);
		fflush(stdout);
		if (!fgets(line, sizeof(line), stdin))
			return 0;
		choice = atoi(line);
		if (choice == 0)
			return 0;
		if (choice == 1 || choice == 6 || choice == 7 ||
		    choice == 10 || choice == 11) {
			args[0] = choice == 1 ? "status" : choice == 6 ? "enable" :
				choice == 7 ? "disable" : choice == 10 ? "reset" : "log";
			dispatch(1, args);
			continue;
		}
		if (choice < 2 || choice > 9)
			continue;
		fputs("PID or file basename: ", stdout);
		fflush(stdout);
		if (!fgets(arg, sizeof(arg), stdin))
			return 0;
		arg[strcspn(arg, "\n")] = '\0';
		args[0] = choice == 8 || choice == 9 ? "compare" :
			choice == 2 || choice == 4 ? "add" : "del";
		args[1] = choice == 2 || choice == 3 || choice == 8 ? "pid" : "file";
		args[2] = arg;
		dispatch(3, args);
	}
}

int main(int argc, char **argv)
{
	return argc == 1 ? menu() : dispatch(argc - 1, argv + 1);
}
