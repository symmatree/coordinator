# Coordinator node setup and maintenance

Blank SD card to a running coordinator (Pi 4B), and what to do after each kind of change. The
campod (Pi Zero 2 W) counterpart is [campod.md](campod.md); the order across devices is
[fleet-bringup.md](fleet-bringup.md). What provision and deploy each do is
[deployment-model.md](deployment-model.md); what each role does is in its own
`host/ansible/roles/<role>/tasks/main.yml` header.

## Constraints that shape everything below

- **The image owns `/boot/firmware`; Ansible does not write it.** The FC UART, the
  Bluetooth trade, and the front-panel I2C *controller* all arrive in the flashed image
  ([#234](https://github.com/symmatree/coordinator/issues/234),
  [dotfiles-symm#38](https://github.com/symmatree/dotfiles-symm/pull/38)). A change to any
  of them is a **reflash**, not a playbook run.
- **Device tree comes from the image; loading modules is Ansible's half.** These are two
  separate jobs and each subsystem needs both. `dtparam=i2c_arm=on` binds the I2C
  controller but `i2c-dev` is what creates `/dev/i2c-1`; on the campod,
  `dtoverlay=dwc2` is device tree but `g_ether` is a module. A subsystem with only its
  image half looks present in `config.txt` and absent in `/dev`.
- **There is no serial console.** The FC owns the primary UART (GPIO14/15) at 1.5 Mbaud, so
  the image strips `console=serial0,*` from `cmdline.txt` rather than sharing that line.
  **HDMI is the diagnostic** for a boot that does not come up. (The campod is the opposite:
  serial is its primary console.)
- **The stack definition comes from git.** `/opt/stacks/coordinator` is a symlink into the
  device's checkout and the units in `/etc/containers/systemd` are copies a deploy makes;
  nothing on the box is hand-edited ([deployment-model.md](deployment-model.md)).

## One-time: blank card to a running node

1. **Flash** the coordinator image with its identity. The images are generic and secret-free;
   identity (hostname, account, SSH key, WiFi) is injected at flash time by `Flash-Card.ps1`:
   dotfiles-symm [`pi-image/provision/README.md`](https://github.com/symmatree/dotfiles-symm/blob/main/pi-image/provision/README.md).
2. **First boot.** cloud-init applies the identity from the boot partition and writes the WiFi
   NetworkManager keyfile; expect one boot. `cloud-init status` reports `degraded` on every
   card (the same README says why), so judge by reachability.
3. **Provision**, `POST /nodes/coordinator/provision` on fleet-control (`site.yaml`), then
   **reboot**, `POST /nodes/coordinator/reboot`, which applies what provision wrote.
4. **Check the host:**

   ```bash
   cat /etc/fleet-image   # which image this card came from
   coord status           # the stack's units
   ls /dev/i2c-1          # front-panel bus (needs i2c-dev)
   ls -l /dev/serial0     # -> ttyAMA0, the PL011 (disable-bt, from the image)
   ```

## After a change

| What changed | What to run |
|---|---|
| A unit in `stacks/coordinator/`, a device CLI, a deploy role, or a new image on `main` | converge, `POST /nodes/coordinator/converge` (`deploy.yaml`). It leaves the stack stopped; `coord start` or a power cycle brings it up |
| A provision role (udev, module loads, the bridge, gettys) | provision, then reboot |
| Anything in `config.txt` / `cmdline.txt`, or the OS packages | **reflash** -- the image owns them |

**Never build on the Pi.** CI builds arm64 and the Pi pulls.

## Troubleshooting

| Symptom | Check |
|---|---|
| Never appears on the network | HDMI: still booting, wrong WiFi, or a failed first boot |
| `exec format error` | 32-bit OS; the fleet images are arm64 |
| `coord: no stack installed under /opt/stacks` | No deploy has run: `/opt/stacks/coordinator` is a symlink into the checkout a deploy creates |
| FC link silent or garbled | `ls -l /dev/serial0` should be `ttyAMA0`; mini-UART garbles because `arm_boost=1` moves the VPU clock |
| MAVLink stream corrupt on an unknown card | `cat /proc/cmdline` -- `console=serial0` together with `enable_uart=1` puts console bytes on the FC's port. The current image makes this combination impossible |
| A converge fails at `git fetch` on a certificate that is not yet valid | The clock. With the DS3234 not answering, the coordinator boots at the image's build epoch and chrony serves that to the pods ([time-base.md](time-base.md)) |
| Node is set up but not at head | `coord version` -- config converges over SSH, but the image only changes by reflashing |
| `sh1106-display` will not start | `ls /dev/i2c-1`. If absent, `i2c-dev` is not loaded: the image's `dtparam=i2c_arm=on` binds the controller but not the char-device interface. The unit's `AddDevice=/dev/i2c-1` fails the container when the node is missing, so this presents as a broken display service. Provision loads it (`roles/coordinator-hardware`) |

## Related

- [campod.md](campod.md) -- the Pi Zero counterpart
- [deployment-model.md](deployment-model.md) -- why config is git-authoritative with no on-box override
- [power-loss-filesystem.md](power-loss-filesystem.md) -- the btrfs substrate the image lays down
- [architecture.md](architecture.md) -- what runs, host vs container, runtime paths
- [coordinator-network.md](coordinator-network.md) -- WiFi, the gadget network, headless recovery
- dotfiles-symm `pi-image/` -- the image build; `provision/` -- per-unit identity injection
