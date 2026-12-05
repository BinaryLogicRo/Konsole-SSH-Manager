## Host reachability

The host sidebar shows whether hosts on a local or private network answer ping. A small bullet sits over the bottom-left corner of the host's icon in the tree: green when the host answers, red when it doesn't.

### Which hosts are pinged

- Only hosts whose own entry gives a literal private IP address: its `HostName`, or its alias when it has no `HostName`. The app never resolves host names.
- Private addresses: `10.0.0.0/8`, `172.16.0.0/12`, `192.168.0.0/16`, `100.64.0.0/10`, `169.254.0.0/16`, `fc00::/7`, and `fe80::/10`. An IPv6 link-local address is pinged only with a scope, such as `fe80::1%eth0`.
- Never hosts that use `ProxyJump` or `ProxyCommand`: their address is reachable only from the jump host, so the result would be wrong.
- Never wildcard patterns or `Match` blocks.
- Several hosts with the same address share one ping.

### When and how

- One round of pings goes out every 3 seconds, and never more often than once a second, because some firewalls block hosts that ping too often.
- Pinging runs while the window is on screen, whether or not it has the focus. It stops while the window is hidden or minimized, and a round goes out as soon as the window is back.
- A host is reachable when it answers within 1 second. It becomes unreachable only after 2 unanswered rounds in a row, so a single lost reply doesn't make the bullet flicker. Until then, it shows no bullet.
- The host's tooltip says whether it answers ping, with the round-trip time.
- The Settings menu turns pinging on or off. It is on by default, and the choice is remembered. Turning it off removes the bullets.

### Implementation notes

- Send ICMP and ICMPv6 echo requests on the kernel's unprivileged ping sockets (`SOCK_DGRAM` with `IPPROTO_ICMP` or `IPPROTO_ICMPV6`). They need no root access and no extra program. Never run `ping` or any other program for this, and never connect to the SSH port or any other port.
- Everything runs in the main event loop: a timer starts each round, and a socket notifier reads the replies. Nothing blocks the UI, so no thread is needed.
- If the system doesn't allow ping sockets (`net.ipv4.ping_group_range` doesn't include the user's group), show no bullets and log one warning. Debian 12 and 13 allow them by default.
- Keep choosing addresses, building and reading ICMP messages, and tracking the status separate from the UI code, and make them testable without a display. Tests may ping only the loopback address.
- Draw the bullet in the host tree's item delegate, with the color scheme's positive and negative text colors, so it follows the light and dark switch.

---

**Related specs:**

- [Features](02-features.md)
- [Security](10-security.md)
- [Testing and CI](11-testing.md)
- [UI specifications](15-ui-specifications.md)
- [Repository layout](06-repository-layout.md)
