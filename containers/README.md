# Container images -- build & layer-cache strategy

How the images in this directory are built so that a normal code change re-pulls **kilobytes,
not the whole image**, on the offline-first Pi. This is the container half of the appliance
model in [../docs/deployment-model.md](../docs/deployment-model.md); the measured problem and
decision are [#145](https://github.com/symmatree/coordinator/issues/145).

## The strategy (three parts)

1. **Pin every base image by digest.** `FROM <image>:<tag>@sha256:...` in every Dockerfile
   (and the `BASE_IMAGE` defaults in `campod-camera` and `pod-link`). The readable tag stays
   for humans; the digest makes the base layer immutable, so a Debian point release does not
   re-pull the fleet. A base move is a **deliberate, reviewed** digest bump.
2. **Factor the heavy, stable content into pinned base images**, built on their own cadence and
   consumed **by digest**. Then an app-source change rebuilds only its small layer; the heavy
   layers keep their digests and are not re-pulled. Such bases exist per heavy dependency (below).
3. **Keep the digests fresh with Renovate** ([`renovate.json5`](../renovate.json5)), which
   opens a PR when a base's tag moves to a new digest -- and for new tags, `upstream.lock`
   pins and the other dependencies. So freshness (security updates) and reproducibility
   (stable digests) coexist: `apt` re-runs when the **base pin bumps**, not on every build.

## The base images

| Base | Arch | Carries | Consumed by | Ships to the Pi? |
|------|------|---------|-------------|------------------|
| [`vio-tracker-base`](vio-tracker-base/) | arm64 | Debian + C++ toolchain + a built **depthai-core** at `/opt/depthai` | `vio-tracker` **builder** stage | no (build-only) |
| [`oak-capture-base`](oak-capture-base/) | arm64 | Debian trixie + gcc 14/CMake/Ninja + a built **depthai-core v3** at `/opt/depthai` | `oak-capture` **builder** stage (its runtime copies `/opt/depthai/lib`) | no (build-only) |
| [`vio-runtime-base`](vio-runtime-base/) | arm64 + amd64 | Debian + the **OpenCV runtime** + libs common to both VIO runtime stages | `vio-tracker` + `vio-estimator` **runtime** stages | only inside the VIO images, which no stack runs |

The two `vio-*` bases and their images are VIO, which is in no stack
([#313](https://github.com/symmatree/coordinator/issues/313)).

Each base rebuilds only when **its own** directory changes (a base-digest bump or its dep list),
and is consumed downstream by digest -- so a base rebuild is a reviewed `FROM ...@sha256:` bump in
the app images, never an implicit move.

## How it applies per image

| Image | Arch | Builder base | Runtime base | Notes |
|-------|------|--------------|--------------|-------|
| `vio-tracker` | arm64 | `vio-tracker-base@digest` | `vio-runtime-base@digest` | depthai from the build base, OpenCV from the runtime base; only `feature_tracker` + the small tracker-only libs build here |
| `vio-estimator` | arm64 + amd64 | `debian@digest` (own Ceres/OpenCV-dev toolchain) | `vio-runtime-base@digest` | a dedicated build base is a possible future CI-time win; the runtime OpenCV is the layer that ships, and it comes from the shared base |
| `sh1106-display` | arm64 | -- | `debian@digest` | small; no heavy shared content |
| `coordinator-mavlink` | arm64 | -- | `debian@digest` | small; no heavy shared content |
| `oak-capture` | arm64 | `oak-capture-base@digest` | `debian@digest` (same as coordinator-mavlink) | the runtime adds depthai's two shared libraries, ~23 MB |
| `campod-camera` | arm64 | -- | `debian@digest` (via `BASE_IMAGE`) | small; adds the Raspberry Pi apt suite for matched `libcamera`/`picamera2` |
| `flir-camera` | arm64 | -- | `debian@digest` | small; Debian's own Aravis and PyGObject, plus one hash-pinned `simplejpeg` wheel |
| `pod-link` | arm64 | `golang@digest` (cross-compiles on the builder) | `debian@digest` (via `BASE_IMAGE`) | small; a static binary plus `dumb-init`. Its deps are pinned by `go.sum`, and `go vet`/`go test` run in the build stage -- including an end-to-end test against an in-process `mochi-mqtt`, so a wire-level regression fails the build rather than a flight |
| `fleet-control` | amd64 | `node@digest` | `node@digest` | runs in the cluster, not on a device |

The rule of thumb: **factor a base only for content that is both heavy and shared/expensive to
rebuild** (the C++ depthai build; the OpenCV runtime). Small images, or ones on a self-contained
dependency path (pip wheels), just pin Debian -- a base would be carrying cost for no pull saving.

## Adding or changing an image

- **New heavy image sharing OpenCV/depthai?** `FROM` the relevant base by digest; keep only the
  image-specific layers in its own Dockerfile.
- **New small image?** Just `FROM debian:trixie-slim`; Renovate pins the digest and keeps it
  fresh. The `vio-*` images and their bases are on `bookworm-slim`.
- **Bumping a pinned upstream** (depthai, a base): Renovate edits the relevant `upstream.lock`
  or `FROM` line. Once the base rebuilds on `main`, Renovate bumps the consuming images'
  `FROM ...@sha256:` to its new digest.
- The images in `.github/components.json` build from the one matrix workflow,
  `.github/workflows/build-containers.yaml`; the `vio-*` images and the three bases
  (`oak-capture-base`, `vio-tracker-base`, `vio-runtime-base`) each have their own
  `build-<name>.yaml`. How the matrix works: [../docs/build-and-provenance.md](../docs/build-and-provenance.md).
