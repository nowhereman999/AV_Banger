#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Start unprivileged. Feed only the isolated test into the child shell.
set -euo pipefail
if (( EUID == 0 )); then
    echo "Run without sudo." >&2
    exit 1
fi
unshare -Urn bash -s <<'ISOLATED_AVB_NETWORK'
set -euo pipefail
# Must be launched in a new empty user + network namespace.
[[ $(ip -o link show |wc -l) -eq 1 && $(id -u) == 0 ]]
unshare -n sleep 40 &
peer=$!
trap 'kill "$peer" 2>/dev/null || true' EXIT
ip link add avb0 type veth peer name avb1
ip link set avb1 netns "$peer"
client() { nsenter -t "$peer" -n "$@"; }
ip link set avb0 up
client ip link set avb1 up
ip addr add 192.168.44.1/24 dev avb0
client ip addr add 192.168.44.2/24 dev avb1
ip addr add 192.0.2.1/24 dev avb0
client ip addr add 192.0.2.2/24 dev avb1
ip -6 addr add fd42::1/64 dev avb0 nodad
client ip -6 addr add fd42::2/64 dev avb1 nodad
python3 - <<'PY' &
import socket,time
socks=[]
for port in (22,445,15151):
 s=socket.socket(socket.AF_INET6)
 s.setsockopt(socket.IPPROTO_IPV6,socket.IPV6_V6ONLY,0)
 s.bind(('::',port))
 s.listen(20)
 socks.append(s)
time.sleep(30)
PY
server=$!
trap 'kill "$server" "$peer" 2>/dev/null || true' EXIT
sleep 1
run_checks() {
 client python3 - "$1" <<'PY'
import sys,socket
for host,port,allowed in [('192.168.44.1',22,True),('192.168.44.1',445,True),('192.168.44.1',15151,False),('192.0.2.1',445,False),('192.0.2.1',22,False),('fd42::1',445,True),('fd42::1',15151,False)]:
 try:
  socket.create_connection((host,port),timeout=1).close()
  ok=True
 except TimeoutError: ok=False
 assert ok==(allowed or sys.argv[1]=='before'),(host,port,ok)
 print(sys.argv[1],host,port,'accepted' if ok else 'dropped')
PY
}
run_checks before
/usr/sbin/nft -f /etc/avb-firewall.nft
/usr/sbin/nft -f /etc/avb-firewall.nft
run_checks after
ISOLATED_AVB_NETWORK
