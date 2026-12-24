#!/usr/bin/env bash
# param-ui with stand-ins for ssh, getent and the program.
set -eu
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
mkdir "$t/build" "$t/bin"; cp "$1" "$t/param-ui"
printf '#!/bin/sh\necho "RUN args=$* domain=$ROS_DOMAIN_ID peer=${ROS_STATIC_PEERS:-}"\n' > "$t/build/param_ui"
printf '#!/bin/sh\nif [ "$1" = -G ]; then echo "hostname $2"; else case "$*" in *pa09.local*) echo noise; echo "node 65 "; echo "node 65 ~/git/a b"; echo "node 9 ~/x"; echo "shell 8";; *) exit 255;; esac; fi\n' > "$t/bin/ssh"
printf '#!/bin/sh\ncase $2 in pa09.local) echo "10.0.0.9 STREAM";; pa06) echo "10.0.0.6 STREAM";; *) exit 2;; esac\n' > "$t/bin/getent"
printf '#!/bin/sh\n[ "$2" = 10.0.0.9 ] && echo "10.0.0.9	pa09.local"\n' > "$t/bin/avahi-resolve"
chmod +x "$t"/bin/* "$t/build/param_ui"
export PATH=$t/bin:$PATH ROS_DOMAIN_ID=5 AMENT_PREFIX_PATH=x; unset ROS_STATIC_PEERS
is() { local want=$1 got; shift; got=$("$t/param-ui" "$@" 2>&1 | tail -n 1); [ "$got" = "$want" ] || { echo "param-ui $*: got '$got', want '$want'"; exit 1; }; }
is 'RUN args= domain=5 peer='
is 'RUN args= domain=77 peer=' 77
is 'RUN args=pa09.local pa09.local:~/git/a b domain=65 peer=10.0.0.9' pa09
is 'RUN args=pa09.local domain=8 peer=10.0.0.9' pa09 8
is 'RUN args=pa06 domain=63 peer=10.0.0.6' pa06 63
is 'param-ui: cannot ask pa06 for its domain over ssh; give it: param-ui pa06 <domain>' pa06
is 'param-ui: nope not found on the network (is it on, same Wi-Fi?)' nope
is 'param-ui: not a domain number: x' pa09 x
# a shell set up for the robot already: its domain, that robot
export ROS_STATIC_PEERS=10.0.0.9
is 'RUN args=pa09.local domain=5 peer=10.0.0.9'
is 'RUN args= domain=77 peer=10.0.0.9' 77
export ROS_STATIC_PEERS=10.0.0.250
is 'RUN args= domain=5 peer=10.0.0.250'
# what the robot runs: the git repo below an overlay that is none, and an overlay alone
sed -n "/<<'REMOTE'/,/^REMOTE/p" "$1" | sed '1d;$d' > "$t/remote.sh"
mkdir -p "$t/repo/ws/install/a" "$t/over/install/b"; git init -q "$t/repo"
AMENT_PREFIX_PATH=$t/over/install/b:$t/repo/ws/install/a:/opt/ros/x ROS_DOMAIN_ID=91 bash -c 'exec -a "x --ros-args" sleep 20' & one=$!
AMENT_PREFIX_PATH=$t/over/install/b:/opt/ros/x ROS_DOMAIN_ID=92 bash -c 'exec -a "x --ros-args" sleep 20' & two=$!
trap 'kill $one $two; rm -rf "$t"' EXIT
sleep 0.3
got=$(HOME=$t bash "$t/remote.sh" | grep '^node 9[12] ' | sort)
[ "$got" = "node 91 ~/repo
node 92 ~/over" ] || { echo "running from: got '$got'"; exit 1; }
