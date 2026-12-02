# Coordinator networking, WiFi provisioning, and headless recovery

How the coordinator (Pi 4B) and the pods are networked: WiFi for bring-up, the USB gadget
network in operation, and how to recover a device headless. Each device runs its role's image
from dotfiles-symm `pi-image/`, flashed as in [host-setup.md](host-setup.md).

## Network stack: NetworkManager

The network stack is **NetworkManager**, *not* `dhcpcd` + `wpa_supplicant`. `wpa_supplicant`
still runs underneath as NM's 802.11 backend, but the control surface is:

- `nmtui` -- curses UI, easiest with a keyboard on the console
- `nmcli` -- CLI (`nmcli device status`, `nmcli device wifi list`, `nmcli device wifi connect "<SSID>" password "<PW>"`, `nmcli connection show`)
- logs: `journalctl -b -u NetworkManager`

Saved connections live as keyfiles in `/etc/NetworkManager/system-connections/<name>.nmconnection`.

## WiFi provisioning

**WiFi is a NetworkManager keyfile**, written by cloud-init's `write_files` at first boot, not
a cloud-init `network-config`. cloud-init renders `network-config` through netplan, and on
these images that translation is broken: `cloud-init status --long` reports `degraded` with
`Could not find module named cc_netplan_nm_patch`, the generated `/etc/netplan/90-NM-*.yaml`
files are 0 bytes, and the network never becomes a persistent NM profile -- it may associate
once but has nothing to reconnect to. The mechanism is in dotfiles-symm
[`pi-image/provision/README.md`](https://github.com/symmatree/dotfiles-symm/blob/main/pi-image/provision/README.md).

By hand, `nmtui` or `nmcli` writes the same kind of keyfile (autoconnect on by default), which
survives reboots:

```bash
sudo nmtui                                        # Activate a connection / add WiFi
# or
nmcli device wifi connect "<SSID>" password "<PW>"
```

## Headless recovery runbook

If it won't come up on the network, attach a **micro-HDMI** display + keyboard and:

1. Log in; a console proves it booted.
2. Bring WiFi up: `sudo nmtui` -> activate/add your network.
3. Diagnostics, in order:
   ```bash
   vcgencmd get_throttled                       # 0x0 = clean; bit0/bit16 = undervoltage
   ip -br addr show wlan0                        # does the interface exist / have an IP?
   nmcli device status                          # is wlan0 connected, and to what?
   nmcli connection show                        # what profiles exist (is the intended one missing?)
   journalctl -b -u NetworkManager | tail -40   # association-level failures
   sudo dmesg | grep -i brcmf                    # radio/firmware init
   ```
4. Ensure SSH is enabled (separate from WiFi): `sudo systemctl enable --now ssh`.
5. Grab the address: `nmcli -g IP4.ADDRESS device show wlan0` (or `hostname -I`).

## SSH access from the dev machine (WSL)

The Pi's SSH key lives in the **1Password SSH agent on Windows**, so connect with the **Windows** client from WSL:

```bash
ssh.exe pi@coordinator.local.symmatree.com
```

1Password prompts for approval on first key use per parent shell (subsequent connections in that shell reuse it). WSL-native `ssh` does not see the 1Password agent.

## USB gadget network (coordinator <-> campods)

Each pod presents itself as a USB Ethernet device; the coordinator bridges them all onto one
L2 segment and holds a single address.

```
campod  usb0 (g_ether)  --micro-USB--> hub --> coordinator usbN (cdc_ether) --> br0
        10.55.0.13/24                                                          10.55.0.1/24
```

| | |
|---|---|
| subnet | `10.55.0.0/24`, **static on both ends, no DHCP** |
| coordinator | `10.55.0.1` on `br0` |
| campods | `.11` ne, `.12` se, `.13` sw, `.14` nw |
| blackfly | `.21` |
| measured | ~0.35 ms RTT, MTU 1500 |
| throughput, one pod | 24.9 MB/s (199 Mbit/s) |
| throughput, two pods at once | 17.1 + 16.2 MB/s, **aggregate 30.2 MB/s** (241 Mbit/s) |
| same pair over WiFi, for comparison | 5.0-5.3 MB/s (40-42 Mbit/s) |
| contract | `host/ansible/vars/gadget-net.yml` -- one file both roles read |

Static rather than DHCP (#211): nothing has to run on the coordinator, and a campod's
address does not depend on a lease. The MACs are derived from the hostname
(`02:` + five bytes of `sha256("campod-dev:"<hostname>)`, and `campod-host:` for the other
end) and pinned as `g_ether` module parameters, so a pod's identity on the wire is stable
across reboots without a per-pod profile. The blackfly builds a CDC ECM gadget in configfs
with the same hostname-derived MACs instead of loading `g_ether` (`roles/campod-hardware`
says why).

Measured with `nc` and `dd`, 150 MB per transfer, 2026-09-20. A single pod does not
saturate the USB 2.0 bus -- running two pods concurrently raised the aggregate from 199 to
241 Mbit/s while each pod's share fell, so the per-pod ceiling is somewhere other than the
bus. Four pods concurrently has not been measured. The WiFi row is the same two machines
over their WiFi addresses, as a reference point.

### Which layer owns which half

- **Image** -- `dtoverlay=dwc2,dr_mode=peripheral` on the campod only. Device tree, so it
  has to come from the image. The coordinator is the USB *host* and needs nothing.
- **Ansible, campod** -- load `dwc2`/`g_ether`, pin the MACs, the `campod-gadget`
  NetworkManager profile carrying the static address, and the udev rule below.
- **Ansible, coordinator** -- `br0`, and one `campod-bridge-port` profile with
  `multi-connect=3` that enslaves every matching interface as it appears. It matches on
  **driver**, not interface name: the primary name of a USB NIC here is path-based
  (`enp1s0u1u2...`), which identifies the hub port rather than the campod.

### Two things that make this not work

Both fail **silently** and each one alone is enough to leave the link dead; the roles handle
both (coordinator [#354](https://github.com/symmatree/coordinator/pull/354)).

**NetworkManager will not manage a USB gadget interface.** It ships
`/usr/lib/udev/rules.d/85-nm-unmanaged.rules` containing
`ENV{DEVTYPE}=="gadget", ENV{NM_UNMANAGED}="1"`, and NM does not apply a profile to a device
it does not manage -- so a perfectly correct campod keyfile is inert and `usb0` stays DOWN
with no address and no error. The fix is a `90-` udev rule clearing the property, ordered
before the module load. An NM `conf.d` `managed=1` block does **not** work, and reloading
udev does not help a live interface: NM caches the managed state from when the device
appeared.

**NM keyfile list properties are `;`-separated.** `match.driver` written as
`cdc_ether rndis_host cdc_subset` is one pattern, not three, and matches nothing. On disk it
looks right; during autoconnect NM silently falls back to a default `Wired connection N`
profile and runs DHCP against nothing. Asking by hand is what says it plainly:
`device does not satisfy match.driver property`.

These were coupled, which is what made it confusing: because the gadget end never came up,
the host end never saw carrier, so the coordinator's bridge port never activated either --
one campod-side rule disabled both halves.

### Closed network as the operating state

A capture device's operating state is reachable over the gadget link and nothing else;
WiFi is a bench mode. The network is a source of external influence and this is an embedded
system: a link that reaches only the coordinator cannot carry unexpected traffic in either
direction, so anomalies stop having "was something else happening?" attached to them.

WiFi is how a device gets there. The gadget link exists only after a provision and a reboot,
and the provision arrives over WiFi, so the sequence is flash, provision, reboot, verify the
gadget link, then go closed ([fleet-bringup.md](fleet-bringup.md)).

```bash
coord radio            # report, as TOML
coord radio closed     # disable WiFi; refuses unless it can reach the coordinator first
coord radio open       # enable WiFi
```

`closed` is gated on reaching the coordinator over the gadget segment, because that is the
way back in. On the coordinator it refuses for a different reason: no gadget interface, and
its own closed-network path is a wired uplink that is not fitted.

WiFi off is the state, and NetworkManager persists it (`WirelessEnabled` in
`/var/lib/NetworkManager/NetworkManager.state`). Nothing turns it back on by itself.

The reason is not reachability -- there is physical access to these machines. It is that
remote access existing at all is what stops agents leaving a flying vehicle alone, and that
calling binaries is not free: invoking docker was enough to make a campod unusable through
page-cache refaults. So `coord radio` is for a window where capture is stopped; it runs
`nmcli`, `ip` and `ping`.

**Bench recovery is deliberately not designed.** The coordinator has wired ethernet needing
no switch, and reaches the campods from there. A campod booted and not answering is a
second-order case whose answer is a card pull or an agreed physical mechanism -- to be
settled when it matters, not pre-empted here.

### Reaching a campod through the coordinator

The route that does not depend on the campod's own WiFi; it works with the campod's radio off:

```bash
ssh -o "ProxyCommand=ssh -i ~/.ssh/KEY -W %h:%p pi@<coordinator>" -i ~/.ssh/KEY pi@10.55.0.12
```

**`ssh -J` alone does not work here.** `-i` applies to the target connection and is not
inherited by the jump hop, so `-J pi@<coordinator>` fails with `Permission denied (publickey)`
against the coordinator while the same key works for a direct connection. An explicit
`ProxyCommand` carrying `-i` on both hops is what succeeds. Nothing needs a key on the
coordinator: it only forwards TCP, and the campod authenticates the operator's key directly.

Today the coordinator itself is reached over WiFi. Once it has a wired address the same route
works with no radio anywhere in the path.

### Checking it

```bash
# campod
ip -br addr show usb0            # UP, 10.55.0.x/24
nmcli -g GENERAL.CONNECTION device show usb0   # campod-gadget
# coordinator
ls /sys/class/net/br0/brif/      # the usbN interfaces currently enslaved
ping -c3 10.55.0.13
```

`/sys/class/udc/` being non-empty on a campod shows the image's half took effect; the claim
check in `dotfiles-symm/pi-image` asserts that.

### A wedged host end

With a campod's `usb0` DOWN (the udev rule above missing) while the coordinator has
enumerated the gadget, bound `cdc_ether` and is bridging to it, `g_ether` does not service
its OUT endpoint, so the host's transmits have nowhere to land:
`NETDEV WATCHDOG: transmit queue 0 timed out`, tx_errors, and eventually control transfers
returning `-ETIMEDOUT` so the driver cannot rebind. Recovery is
`modprobe -r g_ether && modprobe g_ether` **on the campod** -- an NM reconnect and a driver
unbind on the coordinator both fail. It follows from one end being misconfigured, not from
the link.

## Related

- [host-setup.md](host-setup.md) -- flashing and provisioning the coordinator
- [fleet-bringup.md](fleet-bringup.md) -- the order across devices
- [power-loss-filesystem.md](power-loss-filesystem.md) -- filesystem robustness against ungraceful power loss
- [time-base.md](time-base.md) -- time sync and the RTC
