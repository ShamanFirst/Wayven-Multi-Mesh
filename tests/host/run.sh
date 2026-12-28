#!/bin/zsh
# Tests of the storage, of the radio's commands and of the LoRa receivers on this computer: tests/host/run.sh
cd "${0:A:h}/../.."; T=$(mktemp -d); M=firmware/components/mesh
F=(-g -O1 -fsanitize=address,undefined -Wall -Wno-unused -I tests/host/stub -I $M -I firmware/components/lora -I firmware/components/lr2021)
cc $F -o $T/flog tests/host/flog_test.c $M/flog.c && $T/flog && cc $F -o $T/store tests/host/store_test.c $M/flog.c $M/mesh_spam.c && $T/store || exit 1

# What the phone app is told about nodes.
cc $F -I firmware/main -o $T/sync tests/host/sync_test.c firmware/main/sync.c && $T/sync || exit 1

# The settings of the device at start, and the packets of strangers.
cc $F -I firmware/main -o $T/cfg tests/host/cfg_test.c firmware/main/dev_cfg.c -lm && $T/cfg || exit 1
cc $F -o $T/proto tests/host/proto_test.c $M/mt_proto.c $M/mc_proto.c -lm && $T/proto || exit 1

# The spam filter: how texts are compared, the owner's list, an attack and ordinary talk.
cc -std=c17 -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Werror -Wno-format-truncation -I $M \
   -o $T/spam tests/host/spam_test.c $M/mesh_spam.c && $T/spam || exit 1

# The commands of the LR2021, byte by byte, with a bus that fails at every step.
cc -std=c17 -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Werror -I tests/host/stub-lr2021 -I firmware/components/lr2021 \
   -o $T/ctl tests/host/lr2021_ctl_test.c firmware/components/lr2021/lr2021_ctl.c && $T/ctl || exit 1

# Which task decodes which profiles.
cc -std=c17 -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Werror -I tests/host/stub -I $M -I firmware/components/lora \
   -I firmware/components/lr2021 -o $T/plan tests/host/plan_test.c $M/mesh_plan.c firmware/components/lora/lora_phy.c -lm && $T/plan || exit 1

# The receivers on simulated packets: each profile alone, then every two profiles and MeshCore at once,
# then the profiles with a channel of their own. Four parts side by side.
cc -std=c17 -O2 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Werror -I firmware/components/lora \
   -o $T/lora tests/host/lora_test.c firmware/components/lora/lora_phy.c firmware/components/lora/lora_limit.c -lm || exit 1
for part in 1 2 3 4; do
    ($T/lora $part > $T/part$part 2>&1; echo $? > $T/end$part) &
done
wait
cat $T/part[1-4]
[[ $(cat $T/end[1-4] | sort -u) == 0 ]] && echo "all passed"
