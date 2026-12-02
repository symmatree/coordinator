# Host provisioning

Ansible for the payload devices, driven from another machine over SSH -- in normal use by
fleet-control ([containers/fleet-control/README.md](../containers/fleet-control/README.md)).
There is nothing to install on a device first: `python3`, passwordless `sudo` and sshd ship in
the image. One set of roles serves every device; `-e device_role=coordinator|campod|blackfly`
selects which apply.

| Playbook | What | fleet-control |
|----------|------|---------------|
| `ansible/provision.yaml` | once per card: hardware wiring and fixed plumbing | -- |
| `ansible/deploy.yaml` | the routine converge: checkout, CLIs, config, stack units, image pulls | `POST /nodes/<node>/converge` |
| `ansible/site.yaml` | provision then deploy, for a fresh card | `POST /nodes/<node>/provision` |
| `ansible/reimage.yaml` | stage an image and arm the flasher ([#312](https://github.com/symmatree/coordinator/issues/312)) | -- |

Each playbook's header gives its command line and what it leaves undone (neither provision nor
deploy reboots or starts the stack); its `roles:` list is the order the roles run, and each
role's `tasks/main.yml` header says what that role does. The model behind the split -- what
is image, what is provision, what is deploy, and the `/usr` hatch -- is
[docs/deployment-model.md](../docs/deployment-model.md).
