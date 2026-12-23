#!/usr/bin/env bash
# param-ui with stand-ins for ssh, getent and the program.
set -eu
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
mkdir "$t/build" "$t/bin"; cp "$1" "$t/param-ui"
printf '#!/bin/sh\necho "RUN args=$* domain=$ROS_DOMAIN_ID peer=${ROS_STATIC_PEERS:-}"\n' > "$t/build/param_ui"
printf '#!/bin/sh\nif [ "$1" = -G ]; then echo "hostname $2"; else case "$*" in *pa09.local*) echo noise; echo domain=65; echo domain=8;; *) exit 255;; esac; fi\n' > "$t/bin/ssh"
printf '#!/bin/sh\ncase $2 in pa09.local) echo "10.0.0.9 STREAM";; pa06) echo "10.0.0.6 STREAM";; *) exit 2;; esac\n' > "$t/bin/getent"
chmod +x "$t"/bin/* "$t/build/param_ui"
export PATH=$t/bin:$PATH ROS_DOMAIN_ID=5 AMENT_PREFIX_PATH=x; unset ROS_STATIC_PEERS
is() { local want=$1 got; shift; got=$("$t/param-ui" "$@" 2>&1 | tail -n 1); [ "$got" = "$want" ] || { echo "param-ui $*: got '$got', want '$want'"; exit 1; }; }
is 'RUN args= domain=5 peer='
is 'RUN args= domain=77 peer=' 77
is 'RUN args=pa09.local domain=65 peer=10.0.0.9' pa09
is 'RUN args=pa09.local domain=8 peer=10.0.0.9' pa09 8
is 'RUN args=pa06 domain=63 peer=10.0.0.6' pa06 63
is 'param-ui: cannot ask pa06 for its domain over ssh; give it: param-ui pa06 <domain>' pa06
is 'param-ui: nope not found on the network (is it on, same Wi-Fi?)' nope
is 'param-ui: not a domain number: x' pa09 x
