# coordinator

On-vehicle software for rekon10: the Raspberry Pi 4B payload computer (**coordinator**), the
Pi Zero 2 W camera pods (**campod**), and the FLIR Blackfly pod (**blackfly**), plus the
fleet-control service that converges and collects from them
([symmatree/coordinator](https://github.com/symmatree/coordinator)). The devices share one
set of Ansible roles and one CLI.

## Layout

| Path | Role |
|------|------|
| `stacks/<role>/` | The podman quadlet units (`*.container`) and `<role>-stack.target` a device of that role runs; `/opt/stacks/<role>` on the device |
| `containers/` | The image sources; build strategy in [containers/README.md](containers/README.md) |
| `device-sw/cli/` | The device CLIs, `coord` among them, installed to `/usr/local/bin` |
| `host/ansible/` | `provision.yaml` (once per card), `deploy.yaml` (the routine converge), `site.yaml` (both, for a fresh card), `reimage.yaml` |
| `containers/fleet-control/` | The service that runs those playbooks, stops and reboots devices, and collects flights |
| `ardupilot/` | The FC's parameter fragments |
| `docs/` | Design and runbooks |

## What runs on a device

`stacks/<role>/*.container` is the list: a converge installs exactly those units. What each
one is for: [docs/architecture.md](docs/architecture.md).

## Building and converging a device

- The disk image is built in dotfiles-symm `pi-image/`
  ([PIPELINE.md](https://github.com/symmatree/dotfiles-symm/blob/main/pi-image/PIPELINE.md)).
- A converge is fleet-control's `POST /nodes/<node>/converge` (`deploy.yaml`); a fresh card is
  `POST /nodes/<node>/provision` (`site.yaml`). See
  [containers/fleet-control/README.md](containers/fleet-control/README.md).
- What each play does and the model behind it: [docs/deployment-model.md](docs/deployment-model.md).
- The order across devices for a set of fresh cards: [docs/fleet-bringup.md](docs/fleet-bringup.md).

## Operator CLI

`coord` drives the device's one stack through its systemd target and takes no service
argument. Its commands and environment are the usage text in `device-sw/cli/coord`
(`coord help`).
