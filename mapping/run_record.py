"""Capture what a cluster run did, as the services reported it, for run-record.ipynb to read.

    python3 -m mapping.run_record <workflow> <out dir> [--namespace mapping]

Writes, under <out dir>, the raw answers and nothing derived from them:

- `workflow.json` -- the Argo Workflow object: its steps, their pods, nodes, phases and times.
- `metrics.json` -- Mimir `query_range` responses, each beside its expression and window: CPU,
  memory, disk and network per pod of the workflow, and CPU and memory of every pod on the nodes
  those pods ran on, so what else was running is on record.
- `logs/<pod>.json` -- Loki `query_range` responses for each pod's `main` container, page by page.
- `capture.json` -- when, from where, and with which code this capture was made.

Run inside the workflow (its exit handler) or afterwards, as long as Mimir and Loki still hold the
window. A response is stored as received, so another rendering can be made from it later.
"""

from __future__ import annotations

import argparse
import datetime as dt
import json
import pathlib
import subprocess
import time
import urllib.parse
import urllib.request

MIMIR = "http://mimir-gateway.mimir.svc/prometheus/api/v1"
LOKI = "http://loki.loki.svc:3100/loki/api/v1"
TENANT = "tiles"
LOKI_PAGE = 5000  # Loki's default maximum entries per query
STEPS_PER_WINDOW = 2000  # query_range step: window / this, at least 15 s (cadvisor scrapes about once a minute)


def get(url: str, params: dict, headers: dict | None = None) -> dict:
    req = urllib.request.Request(url + "?" + urllib.parse.urlencode(params), headers={"X-Scope-OrgID": TENANT, **(headers or {})})
    with urllib.request.urlopen(req, timeout=120) as r:
        body = json.load(r)
    assert body["status"] == "success", body
    return body


def workflow_object(name: str, namespace: str) -> dict:
    """The Workflow as the cluster has it: the pod's service account inside the cluster, else kubeconfig."""
    from kubernetes import client, config

    try:
        config.load_incluster_config()
    except config.ConfigException:
        config.load_kube_config()
    return client.CustomObjectsApi().get_namespaced_custom_object("argoproj.io", "v1alpha1", namespace, "workflows", name)


def window(wf: dict) -> tuple[dt.datetime, dt.datetime]:
    parse = lambda s: dt.datetime.fromisoformat(s.replace("Z", "+00:00"))
    status = wf.get("status", {})
    start = parse(status.get("startedAt") or wf["metadata"]["creationTimestamp"])
    end = parse(status["finishedAt"]) if status.get("finishedAt") else dt.datetime.now(dt.timezone.utc)
    return start, end


def pod_nodes(wf: dict) -> dict[str, str]:
    """pod name -> node, for each pod the workflow ran. Argo names a step's pod <workflow>-<template>-<node id hash>."""
    name = wf["metadata"]["name"]
    out = {}
    for node_id, node in wf.get("status", {}).get("nodes", {}).items():
        if node.get("type") != "Pod" or not node.get("hostNodeName"):
            continue
        out[f"{name}-{node['templateName']}-{node_id.rsplit('-', 1)[-1]}"] = node["hostNodeName"]
    return out


def metrics(wf: dict, namespace: str, start: dt.datetime, end: dt.datetime) -> dict:
    name = wf["metadata"]["name"]
    nodes = sorted(set(pod_nodes(wf).values()))
    step = max(15, int((end - start).total_seconds() / STEPS_PER_WINDOW))
    pods = f'namespace="{namespace}", pod=~"{name}-.*", container!="", container!="POD"'
    on_nodes = f'node=~"{"|".join(nodes)}", container!="", container!="POD"'
    exprs = {
        # The workflow's own pods, per container.
        "cpu_cores": f"sum by (pod, container) (rate(container_cpu_usage_seconds_total{{{pods}}}[2m]))",
        "memory_working_set_bytes": f"max by (pod, container) (container_memory_working_set_bytes{{{pods}}})",
        "memory_rss_bytes": f"max by (pod, container) (container_memory_rss{{{pods}}})",
        "fs_read_bytes_per_s": f"sum by (pod, container) (rate(container_fs_reads_bytes_total{{{pods}}}[2m]))",
        "fs_write_bytes_per_s": f"sum by (pod, container) (rate(container_fs_writes_bytes_total{{{pods}}}[2m]))",
        "network_receive_bytes_per_s": f'sum by (pod) (rate(container_network_receive_bytes_total{{namespace="{namespace}", pod=~"{name}-.*"}}[2m]))',
        "network_transmit_bytes_per_s": f'sum by (pod) (rate(container_network_transmit_bytes_total{{namespace="{namespace}", pod=~"{name}-.*"}}[2m]))',
        "memory_limit_bytes": f'max by (pod, container) (kube_pod_container_resource_limits{{namespace="{namespace}", pod=~"{name}-.*", resource="memory"}})',
        "memory_request_bytes": f'max by (pod, container) (kube_pod_container_resource_requests{{namespace="{namespace}", pod=~"{name}-.*", resource="memory"}})',
        "cpu_request_cores": f'max by (pod, container) (kube_pod_container_resource_requests{{namespace="{namespace}", pod=~"{name}-.*", resource="cpu"}})',
        # Everything else on the same nodes over the same window.
        "node_pods_cpu_cores": f"sum by (node, namespace, pod) (rate(container_cpu_usage_seconds_total{{{on_nodes}}}[2m]))",
        "node_pods_memory_working_set_bytes": f"sum by (node, namespace, pod) (container_memory_working_set_bytes{{{on_nodes}}})",
    }
    out = {}
    for key, expr in exprs.items():
        params = {"query": expr, "start": start.timestamp(), "end": end.timestamp(), "step": step}
        out[key] = {"expr": expr, "start": start.isoformat(), "end": end.isoformat(), "step_s": step, "response": get(f"{MIMIR}/query_range", params)}
    return out


def logs(pod: str, namespace: str, start: dt.datetime, end: dt.datetime) -> list[dict]:
    """Every line of the pod's main container, forward in time, as the Loki responses that held them."""
    query = f'{{namespace="{namespace}", container="main"}} | pod="{pod}"'
    pages, after = [], int(start.timestamp() * 1e9)
    end_ns = int(end.timestamp() * 1e9) + 1
    while True:
        params = {"query": query, "start": after, "end": end_ns, "limit": LOKI_PAGE, "direction": "forward"}
        body = get(f"{LOKI}/query_range", params, {"X-Loki-Response-Encoding-Flags": "categorize-labels"})
        pages.append({"query": query, "start_ns": after, "end_ns": end_ns, "response": body})
        stamps = [int(v[0]) for s in body["data"]["result"] for v in s["values"]]
        if len(stamps) < LOKI_PAGE:
            return pages
        # Lines sharing the last timestamp are asked for again; the reader drops repeats.
        after = max(stamps)


def git_commit() -> str:
    here = pathlib.Path(__file__).resolve().parent
    return subprocess.run(["git", "-C", str(here), "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()


def capture(name: str, out: pathlib.Path, namespace: str) -> None:
    out.mkdir(parents=True, exist_ok=True)
    wf = workflow_object(name, namespace)
    (out / "workflow.json").write_text(json.dumps(wf, indent=1, default=str))
    start, end = window(wf)
    (out / "metrics.json").write_text(json.dumps(metrics(wf, namespace, start, end), indent=1))
    (out / "logs").mkdir(exist_ok=True)
    for pod in pod_nodes(wf):
        (out / "logs" / f"{pod}.json").write_text(json.dumps(logs(pod, namespace, start, end)))
    (out / "capture.json").write_text(json.dumps({
        "workflow": name, "namespace": namespace, "window": {"start": start.isoformat(), "end": end.isoformat()},
        "captured_utc": dt.datetime.now(dt.timezone.utc).isoformat(), "coordinator_commit": git_commit(),
        "mimir": MIMIR, "loki": LOKI, "tenant": TENANT,
    }, indent=1))
    print(f"{out}: workflow {name}, {start.isoformat()} to {end.isoformat()}, {len(pod_nodes(wf))} pods")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("workflow")
    ap.add_argument("out", type=pathlib.Path)
    ap.add_argument("--namespace", default="mapping")
    ap.add_argument("--settle-s", type=float, default=0, help="wait first, so the last scrape of a just-finished pod lands")
    a = ap.parse_args()
    time.sleep(a.settle_s)
    capture(a.workflow, a.out, a.namespace)


if __name__ == "__main__":
    main()
