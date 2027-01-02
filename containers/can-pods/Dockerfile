# can-pods: the coordinator's end of the P4 pods' CAN bus. README.md.

FROM debian:trixie-slim@sha256:faa19aad47c2bab02ff384beff2e98af8a452d6a089015a639b502e123d48979

ARG DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates \
    dumb-init \
    python3 \
    python3-venv \
  && rm -rf /var/lib/apt/lists/*

ENV VIRTUAL_ENV=/opt/venv
ENV PATH="/opt/venv/bin:${PATH}"
ENV PYTHONUNBUFFERED=1

COPY requirements.txt /opt/can-pods/requirements.txt
RUN python3 -m venv "${VIRTUAL_ENV}" \
  && pip install --no-cache-dir -r /opt/can-pods/requirements.txt

WORKDIR /opt/can-pods
COPY can_pods.py test_can_pods.py /opt/can-pods/
RUN python3 test_can_pods.py

ENTRYPOINT ["/usr/bin/dumb-init", "--", "python3", "/opt/can-pods/can_pods.py"]
