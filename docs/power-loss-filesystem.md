# Power-loss-tolerant filesystem and capture

The payload devices are powered from the avionics 5 V rail, so **every normal power-down is a
yank** (disarm, then unplug the XT60) and crashes and brownouts cut them mid-write. This doc
is the design of the on-card layout and of the write path that survives that. How the image
that carries the layout is built is dotfiles-symm `pi-image/`
([PIPELINE.md](https://github.com/symmatree/dotfiles-symm/blob/main/pi-image/PIPELINE.md),
[README.md](https://github.com/symmatree/dotfiles-symm/blob/main/pi-image/README.md)). The
shared pattern behind it is `facts/topics/power-unstable-pi.md` in the private `facts` repo,
and the decision record is [#41](https://github.com/symmatree/coordinator/issues/41).

## The layout: btrfs subvolumes, no overlay

btrfs with **granular per-subvolume ro/rw**, rather than a read-only base with an overlay:
a tmpfs-upper overlay costs RAM the 512 MB Zero 2 W campods cannot spare, and a disk-upper
overlay with conditional reset needs a custom initramfs hook. Subvolumes give read-only where
it matters, copy-on-write crash consistency, checksums (which catch SD FTL rot that ext4
serves silently) and snapshots, with only standard btrfs-root boot config.

The layout is the same on every role. One btrfs filesystem (`mkfs.btrfs -m single` on SD:
single metadata, no DUP), one UUID; `subvol=` in `/etc/fstab` differentiates the mounts, and
every subvolume is `noatime`.

| Subvolume | Mount | Contents / why |
|-----------|-------|----------------|
| `@` | `/` | root |
| `@usr` | `/usr`, **`ro`** (a mount option, not the btrfs ro property) | the OS binaries and libraries, which cannot be corrupted by a cut while read-only. A play writes under `/usr` through the hatch in [deployment-model.md](deployment-model.md#the-usr-hatch), and only a boot restores `ro` |
| `@var` | `/var` | journald, the podman image store (`/var/lib/containers`, `chattr +C`), spool |
| `@home` | `/home` | operator home and the device's checkout |
| `@data` | `/var/lib/<role>` (`DATA_MOUNT` in the role's image env) | captures and config -- the data that matters. Nests under `/var`, so it mounts after `@var` |
| `@scratch` | `/scratch` (`chattr +C`) | ephemeral write-heavy scratch; ships empty |
| `@snapshots` | `/.snapshots` | the snapshot store. Whether a disarm takes a read-only snapshot of `@data` is [#251](https://github.com/symmatree/coordinator/issues/251) |
| FAT | `/boot/firmware` (**`rw`**) | firmware, and the staging area a reflash writes its image into (#312). `rw` because cloud-init reads its seed from here and a reflash stages into it. No `nofail`: that dropped the mount's `Before=local-fs.target` ordering and let first-boot provisioning race an empty mountpoint ([dotfiles-symm#41](https://github.com/symmatree/dotfiles-symm/pull/41)) |
| `/tmp`, `/run` | tmpfs | the only ramdisks |

`ro` on `/usr` holds on the fleet's SD units: `findmnt /usr` reports `ro` and writes are
refused. [#202](https://github.com/symmatree/coordinator/pull/202) records an earlier report
of it unenforced on the pocketterm (Pi 5, NVMe).

**Anything btrfs-specific is a property of the filesystem or of an inode, never of an fstab
line.** btrfs applies most mount options per filesystem, from the first subvolume mounted,
which is always `@`; a later line's `compress` or `nodatacow` is discarded without a word.
So nodatacow is `chattr +C` on the directory, and compression is off on every line
([dotfiles-symm#52](https://github.com/symmatree/dotfiles-symm/pull/52)). `noatime`, `nodev`
and `ro` are per-mount VFS flags. The detail is in PIPELINE.md and `assemble-btrfs.sh`.

## The write path is the safety mechanism

No disarm fires on an uncontrolled power loss, so crash survival rides on how files are
written, not on a flush at disarm
([#89](https://github.com/symmatree/coordinator/issues/89)).

- **One file per frame: tmp, `fsync`, rename, then `fsync` the directory.** That bounds the
  loss to the file in flight. `containers/capture-common/durable_writer.hpp` is that writer.
- **An append-only framed stream loses only its torn final record**, so its reader has to
  tolerate one.

A plain write with no `fsync` sits in the page cache for up to ~30 s (the default
`dirty_expire`) before writeback, so a cut loses that whole window and ext4's delayed
allocation leaves those files at 0 bytes. That is the failure #89 was measured on; the
writeup is on [#41](https://github.com/symmatree/coordinator/issues/41).

The journal is persistent, so a crash leaves a forensic trail (`roles/power-resilience`,
[#100](https://github.com/symmatree/coordinator/issues/100)).

## Related

- [deployment-model.md](deployment-model.md) -- the management layer on top of this, and the `/usr` hatch
- [architecture.md](architecture.md) -- runtime paths under `/var/lib/coordinator`
