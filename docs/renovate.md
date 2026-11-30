# Renovate

Dependency updates are opened by self-hosted [Renovate](https://docs.renovatebot.com/),
the same setup as tiles: the CLI runs on an Actions runner, authenticated as the GitHub
App described in tiles [`docs/renovate.md`](https://github.com/symmatree/tiles/blob/main/docs/renovate.md),
which also covers running it locally and reading its logs.

- [`renovate.json5`](../renovate.json5) -- which managers are enabled, grouping, custom
  managers.
- [`.github/workflows/renovate.yaml`](../.github/workflows/renovate.yaml) -- runs the CLI
  nightly (1000 UTC) and on `workflow_dispatch`. It reads the app's credentials from the
  `tiles-secrets` vault with `ONEPASSWORD_SA_TOKEN`, the only workflow here that does. The
  app's installation on this repository and the secret are Terraform in tiles
  `tf/bootstrap`.

`group:allNonMajor`, plus a package rule for digests, puts every minor, patch, digest and
digest-pin update into one PR (`renovate/all-minor-patch`); each major update and each
vulnerability fix gets its own PR. The Dependency Dashboard issue lists pending and ignored
updates.

The workflow installs the tools Renovate runs to update lock files: Node and npm for
`package-lock.json`, Go (from `containers/pod-link/go.mod`) for `go.sum`, and `hashin`
(pinned in `.github/renovate-requirements.txt`) for `--hash` requirements. A tool missing
from the runner is an artifact error, and while the newest release in a branch is under
two hours old Renovate aborts the whole run on one; see tiles `docs/renovate.md`.

## What it updates

| Manager | Files |
| --- | --- |
| `dockerfile` | every `Dockerfile`; `docker:pinDigests` pins each base by digest and keeps the digest current |
| `pip_requirements` | `requirements*.txt`, including the hashed one in `containers/flir-camera` |
| `npm` | `containers/fleet-control/package.json` and its lock file |
| `gomod` | `go.mod` and `go.sum` under `containers/` |
| `github-actions` | `.github/workflows/`, `.github/actions/` |
| `pre-commit` | `.pre-commit-config.yaml` |
| `custom.regex` | the pins below |

The `custom.regex` managers cover:

- **An annotated pin** in a `Dockerfile` or `upstream.lock`: a
  `# renovate: datasource=<datasource> depName=<depName>` comment on the line above
  `NAME=<version>` or `ARG NAME=<version>`. When the next line is `NAME_SHA=<commit>`,
  Renovate updates that commit with the version. That covers depthai-core, the VINS and
  `oak_d_vins_cpp` branches, and kubectl.
- **The Raspberry Pi archive keyring**, by the version in its `RPI_KEYRING_DEB` pool path,
  from the trixie suite of `archive.raspberrypi.com`.
- **`BASE_IMAGE=` in an `upstream.lock`**, which the build passes as a build-arg over the
  Dockerfile's default, pinned by digest like a `FROM` line.
- **`RENOVATE_VERSION`** in the workflow.

The Python that `analysis/`, `harness/` and `test.sh` run on is the tiles notebook image,
`ghcr.io/symmatree/tiles/datascience-notebook-ssh:main`; its packages are updated in tiles.

To add a pin that no manager reads, annotate it as above.
