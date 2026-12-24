#!/usr/bin/env python3
"""Print the IPv4 addresses that announce an SSH server (mDNS) on this computer's real network interfaces; tunnels are left out."""
import json, socket, struct, subprocess, time

QUERY = struct.pack('>6H', 0, 0, 1, 0, 0, 0) + b'\x04_ssh\x04_tcp\x05local\x00' + struct.pack('>HH', 12, 0x8001)
found = set()
for link in json.loads(subprocess.check_output(['ip', '-j', '-4', 'addr', 'show', 'up'])):
    if {'LOOPBACK', 'POINTOPOINT'} & set(link['flags']) or link['ifname'].startswith(('docker', 'veth', 'br-', 'xray', 'tun')):
        continue
    for address in (a['local'] for a in link['addr_info']):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            try:
                s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(address))
                s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 255)
                s.bind((address, 0))
                for _ in range(2):
                    s.sendto(QUERY, ('224.0.0.251', 5353))
                    end = time.monotonic() + 1.5
                    while (left := end - time.monotonic()) > 0:
                        s.settimeout(left)
                        try:
                            data, peer = s.recvfrom(9000)
                        except TimeoutError:
                            break
                        if b'_ssh' in data:
                            found.add(peer[0])
            except OSError:
                pass
print('\n'.join(sorted(found)))
