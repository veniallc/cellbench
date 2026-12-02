CC = gcc
SPU = /opt/cellbench/toolchain/bin/spu-gcc
CB_VERSION := $(shell cat VERSION)
CFLAGS = -O2 -mcpu=cell -std=gnu11 -Wall -Wextra -Werror -pthread -DCB_VERSION=\"$(CB_VERSION)\"
INCLUDES = -I/opt/cellbench/harness/include -I/opt/cellbench/harness/ppe -I/opt/cellbench/libspe2/include
LIBS = -L/opt/cellbench/libspe2/lib -Wl,-rpath,/opt/cellbench/libspe2/lib -Wl,-export-dynamic -lspe2 -lm
PPE = ppe/cb_harness.c ppe/cb_rec.c ppe/cb_spe.c ppe/cb_rng.c ppe/cb_json.c ppe/cb_check.c ppe/cb_inputs.c ppe/cb_ref.c ppe/baseline_b0.c

.PHONY: all
all: /opt/cellbench/bin/cb-harness /opt/cellbench/harness/spu/cb_spu_main.o

/opt/cellbench/bin/cb-harness: $(PPE) ppe/cb_extra.c ppe/baseline_b1.c include/cb_ctrl.h include/cb_rec.h include/cb_bs.h
	mkdir -p /opt/cellbench/bin
	$(CC) $(CFLAGS) $(INCLUDES) -c ppe/baseline_b1.c -o ppe/baseline_b1.o -O3 -mcpu=cell -maltivec
	$(CC) $(CFLAGS) $(INCLUDES) -maltivec -c ppe/cb_extra.c -o ppe/cb_extra.o
	$(CC) $(CFLAGS) $(INCLUDES) -maltivec $(PPE) ppe/cb_extra.o ppe/baseline_b1.o -o $@ $(LIBS)

/opt/cellbench/harness/spu/cb_spu_main.o: spu/cb_spu_main.c
	$(SPU) -O3 -std=gnu11 -Wall -I/opt/cellbench/harness/include -I/opt/cellbench/harness/spu/include -c spu/cb_spu_main.c -o $@
