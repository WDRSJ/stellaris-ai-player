"""Reconcile a single version of the automatic Host archive, read only.

    python -B m56/current/paired_report.py logs/paired/RUN-Host-v2.json

Accepts either the Host control record or its separate numbered report.
Results remain scoped to the compact Steam projection. Run provenance, gameplay
effects, natural decisions and OOS need independent evidence.
"""
import argparse
import json
from pathlib import Path
import re
import sys

# Transport envelope only. Compare each endpoint against its exact archive,
# not against the other endpoint's potentially shorter capability prefix.
PROFILE_PREFIX_WORDS = 4
PROFILE_WIRE_WORDS = 32


def check(value, reason):
    if not value:
        raise ValueError(reason)


def distinct(pairs):
    row = dict(pairs)
    check(len(pairs) == len(row), "duplicate evidence field")
    return row


def read(path):
    check(not path.is_symlink() and path.is_file(), "missing regular archive file")
    with path.open("rb") as stream:
        raw = stream.read(8 * 1024 * 1024 + 1)
    check(len(raw) <= 8 * 1024 * 1024, "archive too large")
    row = json.loads(raw.decode("utf-8-sig"), object_pairs_hook=distinct,
                     parse_constant=lambda _: check(False, "nonfinite evidence value"))
    check(type(row) is dict, "archive must contain one object")
    return row


def integer(value, minimum=0):
    return type(value) == int and minimum <= value < 2 ** 64


def validate(row, origin, proof, build, expected=None):
    check(row["origin"] == origin and row["build"] == build and row["receipt"] == proof
          and row["control_version"] == proof["version"] and row["control_released"] is True
          and row["release_confirmed"] is True, "receipt identity mismatch")
    host, peer = row["host"], row["peer"]
    for name, actor, other in (("host",host,peer), ("peer",peer,host)):
        check(actor["host"] is (name == "host") and actor["build"] == build and actor["run"] == proof["run"]
              and actor["boot"] and actor["boot"] == other["echo"] and integer(actor["epoch"],1)
              and integer(actor["beat"],1) and integer(actor["echo_beat"],1), "role or echo mismatch")
        if "site_choices" in actor or "site_choices" in other:
            check(type(actor.get("site_choices")) is bool, "invalid site_choices")
        if "action_profiles" in actor or "action_profiles" in other:
            profiles = actor.get("action_profiles")
            check(type(profiles) is list and PROFILE_PREFIX_WORDS <= len(profiles) <= PROFILE_WIRE_WORDS
                  and all(integer(n) and n < 2**32 for n in profiles), "invalid action_profiles")
        check(all(actor[key] == proof[key] for key in ("mask","version","hold","release")),
              "control version or operation mismatch")
        check(actor["ids"] == other["ids"] and len(set(actor["ids"])) == len(actor["ids"]) == 3
              and all(integer(n) and n < 0xffffffff for n in actor["ids"])
              and actor["ids"][2] == proof["country_id"] and actor["members"] == other["members"]
              and len(set(actor["members"])) == len(actor["members"]) == 2, "roster mismatch")
        boundary = actor["boundary"]
        check(boundary["scope"] == "full_strategy" and boundary["phase"] == 5
              and integer(boundary["applied_turn"],1)
              and boundary["effective_turn"] == boundary["applied_turn"] < proof["step"]
              and boundary["release_turn"] == boundary["released_turn"] == proof["step"]
              and len(boundary["witness"]) == 11 and boundary["witness"][10] == proof["step"],
              "missing Execute-return witness")
        for k in ("witness","applied_turn","released_turn"):
            check(boundary[k] == other["boundary"][k], "divergent execution records")
        if expected:
            for key in ("epoch","boot","echo","members","ids","site_choices","action_profiles"):
                check(actor.get(key) == expected[name].get(key), "different binding " + key)
            for key in ("witness","applied_turn","released_turn"):
                check(boundary[key] == expected[name]["boundary"][key], "different boundary " + key)
    local = row[origin.lower()]
    check(row["world_id"] == f'{proof["run"]}.{local["epoch"]}', "world mismatch")


def window(row, tail):
    doc = row["window"]
    check(row["delivery_scope"] == "steam_numbered_projection"
          and doc["complete"] is True and doc["gaps"] == 0
          and row["host"]["boundary"]["tail_turn"] == row["peer"]["boundary"]["tail_turn"]
          == doc["tail_turn"] == tail, "missing common tail")
    check(0 < len(doc["rows"]) == doc["offered"] <= 8192, "row count mismatch")
    for i,item in enumerate(doc["rows"],1):
        check(integer(item["capture_seq"],1) and item["capture_seq"] == i and item["stage"]
              and integer(item["monotonic_ms"]) and type(item["state"]) == dict,
              f"gap or malformed record at {i}")
    return len(doc["rows"])


def reconcile(path):
    match = re.fullmatch(r"([A-Za-z0-9_-]+)-Host-v([1-9]\d*)(?:-(?:ack|peer|peer-tail|tail|incomplete|report))?\.json", path.name)
    check(match, "expected RUN-Host-vVERSION.json")
    run, version = match[1], int(match[2])
    name = f"{run}-Host-v{version}"
    def load(suffix):
        return read(path.with_name(name + suffix + ".json"))
    control = load("")
    proof, build = control["receipt"], control["build"]
    check(build and proof["run"] == run and proof["version"] == version and not version % 2
          and proof["hold"] and proof["release"] and proof["hold"] != proof["release"]
          and proof["mask"] == 0 and integer(proof["step"],1), "wrong control scope")
    validate(control, "Host", proof, build)
    result = dict(build=build, receipt=proof, control_released=True, release_confirmed=True,
                  control_archive_saved=True, peer_receipt_archived=False, peer_archive_saved=False,
                  common_tail_verified=False, diagnostic_rows_omitted=False, report_verified=False,
                  delivery_scope="steam_numbered_projection", sealed_delivery=False,
                  two_machines_verified=False, gameplay_verified=False, oos_verified=False, issues=[])
    def omissions(row, label):
        if "omitted_rows" in row or "evidence_error" in row:
            result["diagnostic_rows_omitted"] = True
            result["issues"].append({"part": label, "error":"diagnostic_rows_omitted",
                                     "omitted_rows":row.get("omitted_rows")})
    omissions(control, "control")
    if path.with_name(name+"-incomplete.json").exists():
        try:
            partial = load("-incomplete")
            validate(partial, "Host", proof, build, control)
            omissions(partial, "-incomplete")
            doc = partial["window"]
            check(doc["complete"] is False and doc["tail_turn"] == 0, "unexpected complete window")
            result["incomplete_window"] = dict(reason=partial["reason"], rows=len(doc["rows"]),
                                               offered=doc["offered"], gaps=doc["gaps"])
            result["issues"].append({"part":"-incomplete","error":"window_closed_without_common_tail"})
        except (OSError, ValueError, KeyError, TypeError, IndexError) as e:
            result["issues"].append({"part":"-incomplete","error":str(e)})
    # A changing process summary is useful for recovery, never evidence of
    # durable delivery. Only show the row for this same binding and version.
    live = path.with_name(run+"-Host.json")
    if live.exists():
        try:
            latest = read(live)
            if latest["build"] == build and latest["run"] == run and latest["host"] is True and \
                    latest["world_id"] == control["world_id"]:
                progress = latest["archive_progress"]
                row = next((r for r in progress["versions"] if r["version"] == version), None)
                result["last_summary"] = dict(clock_ms=latest["clock_ms"], session_ended=latest["session_ended"],
                                              connection_verified=latest.get("connection_verified"),
                                              pending_evicted=progress.get("pending_evicted"), version=row)
        except (OSError, ValueError, KeyError, TypeError, IndexError):
            result["last_summary_unavailable"] = True
    for part in ("-ack","-peer","-tail","-peer-tail","-report"):
        try:
            data = load(part)
            check(data["receipt"] == proof and data["build"] == build and data["control_version"] == version,
                  "receipt mismatch")
            omissions(data, part)
            if part == "-ack":
                check(data["host"] is True and data["run"] == run and data["paired_proof"] == name+".json"
                      and data["peer_receipt_received"] is True, "peer receipt missing")
                result["peer_receipt_archived"] = True
            elif part == "-report":
                check(data["host"] is True and data["run"] == run and data["sealed_delivery"] is True
                      and data["delivery_scope"] == result["delivery_scope"] and data["delivery_report"] is True
                      and data["tail_turn"] == result.get("tail_turn") and data["local_rows"] == result.get("host_rows"),
                      "report scope or row count mismatch")
                for key,suffix in {"local_proof":"","local_projection":"-tail","peer_receipt":"-ack",
                                   "peer_projection":"-peer-tail","peer_archive":"-peer"}.items():
                    check(data[key] == name+suffix+".json", "association mismatch " + key)
                transfer = data["peer_window"]
                check(transfer["saved_or_acknowledged"] is True and transfer["conflict"] is False
                      and transfer["offset"] == transfer["bytes"]
                      == path.with_name(name+"-peer-tail.json").stat().st_size, "incomplete transfer")
                if "peer_release" in data:
                    release = data["peer_release"]
                    check(release["saved_or_acknowledged"] is True and release["conflict"] is False
                          and release["offset"] == release["bytes"]
                          == path.with_name(name+"-peer.json").stat().st_size, "incomplete release transfer")
                result["report_verified"] = True
            else:
                origin = "Host" if part == "-tail" else "Peer"
                validate(data, origin, proof, build, control)
                if part == "-peer":
                    result["peer_archive_saved"] = True
                if part.endswith("-tail"):
                    tail = data["window"]["tail_turn"]
                    check(integer(tail) and tail >= proof["step"]+2, "tail lacks two later steps")
                    result[origin.lower()+"_rows"] = window(data, result.setdefault("tail_turn",tail))
        except (OSError, ValueError, KeyError, TypeError, IndexError) as e:
            result["issues"].append({"part":part,"error":str(e)})
    result["common_tail_verified"] = bool(result.get("host_rows") and result.get("peer_rows"))
    result["sealed_delivery"] = not result["issues"]
    result["delivery_stage"] = (
        "numbered_delivery_sealed" if result["sealed_delivery"] else
        "diagnostic_rows_omitted" if result["diagnostic_rows_omitted"] else
        "window_closed_without_common_tail" if "incomplete_window" in result else
        "peer_receipt_pending" if not result["peer_receipt_archived"] else
        "peer_release_transfer_pending" if not result["peer_archive_saved"] else
        "local_projection_pending" if "host_rows" not in result else
        "peer_projection_pending" if "peer_rows" not in result else "delivery_report_unverified")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("path", type=Path)
    try:
        result = reconcile(parser.parse_args().path)
    except (OSError, ValueError, KeyError, TypeError, IndexError) as e:
        print(json.dumps(dict(control_released=None, release_confirmed=None, sealed_delivery=False, error=str(e))))
        sys.exit(2)
    print(json.dumps(result, indent=2))
    sys.exit(0 if result["sealed_delivery"] else 1)
