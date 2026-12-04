# coordinator-pod-link: carries capture intent from the coordinator to the campods.
#
# ONE IMAGE, BOTH ROLES. The coordinator runs it as publisher and each campod as
# subscriber, selected by POD_LINK_ROLE. Two images would be two things to keep in
# step for one wire protocol.
#
# Go, and static, because the campod is the constraint: 417 MiB with no swap,
# where a resident process costs its RSS once and an invoked binary costs a
# page-cache eviction every time.

ARG BASE_IMAGE=debian:trixie-slim@sha256:8aa5a7bf5a1955bddbe7d74fcdd0b91ab30e74362a8b73af672b0481b35b44a0

# --platform=$BUILDPLATFORM so the compile and the tests run natively on the
# builder rather than under QEMU; only the output is arm64. Same shape as the
# accel reader's stage in campod-camera.
FROM --platform=$BUILDPLATFORM golang:1.27-trixie@sha256:0265811751813d84b20ece57dc7af6c2f9832595c5e8dc3d138f05aca9f9bf28 AS build
WORKDIR /src
COPY go.mod go.sum ./
# Pinned by go.sum, so a moved upstream fails the build rather than silently
# changing what ships -- the same reason the base images are digest-pinned (#145).
RUN go mod download
# Build stage only: radio_test.go runs a private dbus-daemon, because NetworkManager's
# Properties.Set takes a variant and only a real bus shows what goes on the wire.
RUN apt-get update && apt-get install -y --no-install-recommends dbus-daemon \
 && rm -rf /var/lib/apt/lists/*
COPY *.go ./
# Hardware-free, but NOT broker-free any more: link_test.go runs mochi-mqtt
# in-process -- the same implementation stacks/coordinator/compose.yaml deploys --
# and drives arm file -> publisher -> broker -> subscriber -> capture flag. Retained
# delivery to a late subscriber and per-pod addressing are broker behaviour, so
# asserting them against a mock would prove nothing. The rest covers the gate's
# failure direction (absent and unreadable must mean paused, matching capture.py),
# the atomic write, the reconciler, and the /proc walk that finds sibling inits.
#
# -race because the end-to-end test is concurrent by nature and found a real bug in
# the publisher the first time it ran: `last` was shared between paho's on-connect
# goroutine and the publish loop, and losing that write means intent is never
# republished after a broker restart -- every pod holding `disarmed` through a
# flight. Cheap here, and the kind of fault that does not reproduce on demand.
RUN go vet ./... && go test -race ./...
ARG TARGETARCH
ARG GIT_SHA=""
RUN CGO_ENABLED=0 GOOS=linux GOARCH=${TARGETARCH} \
      go build -trimpath -ldflags="-s -w -X main.buildSHA=${GIT_SHA}" -o /out/pod-link .

FROM ${BASE_IMAGE}
ARG DEBIAN_FRONTEND=noninteractive
# dumb-init because `coord stop` and the ansible quiesce both select container
# inits with `pkill -x dumb-init`. An image that skips it is an image the fleet's
# one stop mechanism cannot stop.
RUN apt-get update && apt-get install -y --no-install-recommends dumb-init \
  && rm -rf /var/lib/apt/lists/*

ARG GIT_SHA=""
ARG GIT_REF=""
RUN printf '%s\n' \
      "# pod-link build manifest, written by its Dockerfile." \
      "ORG_OPENCONTAINERS_IMAGE_SOURCE=\"https://github.com/symmatree/coordinator\"" \
      "ORG_OPENCONTAINERS_IMAGE_REVISION=\"${GIT_SHA}\"" \
      "FLEET_SOURCE_REF=\"${GIT_REF}\"" \
      "FLEET_UNIT=\"pod-link\"" \
      > /etc/container-image

COPY --from=build /out/pod-link /usr/local/bin/pod-link
ENTRYPOINT ["/usr/bin/dumb-init", "--"]
CMD ["/usr/local/bin/pod-link"]
