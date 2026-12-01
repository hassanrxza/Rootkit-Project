KDIR ?= /lib/modules/$(shell uname -r)/build
PWD := $(shell pwd)
CC ?= gcc
CFLAGS := -O2 -Wall -Wextra -Werror -std=gnu11

.PHONY: all clean module

all: osrkctl osrk_workload osrk_bench osrk_report osrk_throughput module

module:
	$(MAKE) -C $(KDIR) M=$(PWD)/module modules

osrkctl: src/osrkctl.c
	$(CC) $(CFLAGS) -o $@ $<

osrk_workload: src/osrk_workload.c
	$(CC) $(CFLAGS) -o $@ $<

osrk_bench: src/osrk_bench.c
	$(CC) $(CFLAGS) -o $@ $<

osrk_report: src/osrk_report.c
	$(CC) $(CFLAGS) -o $@ $<

osrk_throughput: src/osrk_throughput.c
	$(CC) $(CFLAGS) -o $@ $<

clean:
	$(MAKE) -C $(KDIR) M=$(PWD)/module clean
	rm -f osrkctl osrk_workload osrk_bench osrk_report osrk_throughput
