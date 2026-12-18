#!/bin/zsh
# Tests of the storage on this computer: tests/host/run.sh
cd "${0:A:h}/../.."; T=$(mktemp -d); M=firmware/components/mesh
F=(-g -O1 -fsanitize=address,undefined -Wall -Wno-unused -I tests/host/stub -I $M -I firmware/components/lora -I firmware/components/lr2021)
cc $F -o $T/flog tests/host/flog_test.c $M/flog.c && $T/flog && cc $F -o $T/store tests/host/store_test.c $M/mesh_store.c $M/flog.c && $T/store
