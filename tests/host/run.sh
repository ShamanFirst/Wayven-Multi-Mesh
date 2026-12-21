#!/bin/zsh
# Tests of the storage, of the radio's commands and of the LoRa receivers on this computer: tests/host/run.sh
cd "${0:A:h}/../.."; T=$(mktemp -d); M=firmware/components/mesh
F=(-g -O1 -fsanitize=address,undefined -Wall -Wno-unused -I tests/host/stub -I $M -I firmware/components/lora -I firmware/components/lr2021)
cc $F -o $T/flog tests/host/flog_test.c $M/flog.c && $T/flog && cc $F -o $T/store tests/host/store_test.c $M/mesh_store.c $M/flog.c && $T/store || exit 1

# The commands of the LR2021, byte by byte, with a bus that fails at every step.
cc -std=c17 -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Werror -I tests/host/stub-lr2021 -I firmware/components/lr2021 \
   -o $T/ctl tests/host/lr2021_ctl_test.c firmware/components/lr2021/lr2021_ctl.c && $T/ctl || exit 1

# The receivers on simulated packets: each profile alone, then every two profiles and MeshCore at once.
cc -std=c17 -O2 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Werror -I firmware/components/lora \
   -o $T/lora tests/host/lora_test.c firmware/components/lora/lora_phy.c -lm && $T/lora
