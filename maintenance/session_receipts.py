"""Check local MCP receipts. A trace cannot authenticate its origin or identify a DSH operator."""
import json
import re
from collections import Counter
from pathlib import Path

ACTIONS = {"auto_research": ("set_domain_control", "area", "enabled", "other_areas_preserved"),
           "set_system_restriction": ("set_domain_control", "system_id", "restricted", "other_restrictions_preserved"),
           "set_home_base": ("order_military_action", "fleet_id", "starbase_id", "manual_template_unchanged")}

def require(ok):
    if not ok: raise ValueError("Incomplete or inconsistent single-player receipt chain")

def records(path):
    limit = 64 << 20
    require(path.is_file() and path.stat().st_size <= limit)
    with path.open("rb") as stream:
        for line in iter(lambda: stream.readline((2 << 20) + 1), b""):
            limit -= len(line)
            require(len(line) <= 2 << 20 and limit >= 0)
            row = json.loads(line)
            yield row["tool"].removeprefix("ai_player_"), row["arguments"], row["reply"]

def completed(d):
    return d.get("operation_phase") == "completed" and d.get("operation_confirmed") is True and d.get("readback_confirmed") is True

def summarize(trace: Path, session_id: str, build: str) -> dict:
    require(isinstance(session_id, str) and session_id.startswith("sp-") and isinstance(build, str) and build)
    listed, tokens, verified, orders = set(), set(), set(), {}
    player = grant = start = release = generation = crossed = None
    reads = waits = returns = 0
    try:
        for tool, a, r in records(trace):
            if r.get("session_id") != session_id or r.get("status") not in ("ok", "completed") or "data" not in r:
                continue
            d, day, country = r["data"], r["game_date"], r.get("country_id")
            wait = tool == "wait_for_update"
            require(d.get("build_id", build if wait else None) == build and not a.get("p0") and not d.get("is_multiplayer"))
            require(re.fullmatch(r"[0-9]{4,6}\.(0[1-9]|1[0-2])\.(0[1-9]|[12][0-9]|30)", day))
            if tool in ("session", "get_session"):
                require(d["mode"] == "singleplayer" and d["is_multiplayer"] is False)
                generation = generation or d["session_generation"]
            require(generation and d["session_generation"] == generation and a.get("session_id", session_id) == session_id)
            if tool == "list_empires" and a.get("session_id") == session_id:
                listed.update(e["country_id"] for e in d["empires"] if e["is_human_controlled"] is False and e["can_observe"] is True)
            if tool == "observe_empire":
                require(not player and type(country) is int and country in listed and a["country_id"] == country and d["bound"] is True)
                require(d["writes_allowed"] is True and d["is_human_controlled"] is False and r["player_id"])
                player, actor = r["player_id"], country
            if not player: continue
            if tool == "clear_observation": break
            require(type(country) is int and country == actor and not d.get("is_human_controlled") and r["player_id"] == a.get("player_id", player) == player)
            require(wait or tool in ("observe_empire", "session", "get_session") or (a["session_id"], a["player_id"]) == (session_id, player))
            oid, action, f = a.get("operation_id"), a.get("action"), d.get("full_strategy", {})
            if tool == "set_empire_control_mode" and a.get("mode") == "full_control":
                require(not grant and oid and oid == d["operation_id"] and completed(d) and a["confirm"] is True and d["mode"] == "full_control")
                require(a["scope"] == f["scope"] == "full_strategy" and a["country_id"] == f["country_id"] == actor)
                require(d["native_ai_suppressed"] is True and f["active"] is True and f["new_orders_allowed_by_strategy"] is True and str(f["generation"]) == generation)
                grant, start, version = oid, day, f["solo_control_version"]
            if grant and not release:
                reads += bool(d.get({"get_research":"areas", "fleet":"arguments", "space":"systems", "get_star_systems":"systems"}.get(tool)))
                if wait and d["level"] == "L0" and not d.get("response_retry") and d["resync_required"] is False:
                    require(a.get("wait_token") in tokens or a.get("player_id") == player)
                    waits += 1
                if action in ACTIONS and tool == ACTIONS[action][0]:
                    method, target, setting, preserved = ACTIONS[action]
                    require(reads and isinstance(oid, str) and oid and oid == d["operation_id"] and d["action"] == action and d["country_id"] == actor)
                    require(completed(d) and d["submitted"] is True and d["completion_confirmed"] is True and d[preserved] is True)
                    require(a[target] == d[target] and a[setting] == d[setting] and (d["home_starbase_id"] == a[setting]
                            if action == "set_home_base" else a["commit"] is True and d["previous_"+setting] is (not a[setting])))
                    require(type(a[setting]) is (int if action == "set_home_base" else bool) and oid != grant and oid not in orders)
                    orders[oid] = method, action, a[target], a[setting]
                if token := (d.get("next_wait") or {}).get("wait_token"): tokens.add(token)
            if grant and tool in ("control", "get_control_state") and a.get("op", "state") == "state":
                if f.get("active") is True and f["solo_control_version"] == version and day[:-3] > start[:-3]:
                    crossed = f["country_id"] == actor and str(f["generation"]) == generation
                for op in d.get("operations", []):
                    key = op.get("operation_id")
                    if not key or not completed(op): continue
                    if key in orders:
                        _, target, setting, preserved = ACTIONS[orders[key][1]]
                        require((op["method"], op["action"], op[target], op[setting]) == orders[key])
                        require(type(op[setting]) is type(orders[key][3]) and op[preserved] is True)
                        if setting != "starbase_id":
                            require(op["previous_" + setting] is (not op[setting]))
                        require(op["country_id"] == actor and op["completion_confirmed"] is True and op["submitted"] is True)
                        verified.add(key)
                    elif op["method"] == "set_empire_control_mode" and op.get("mode") == "native" and key != grant:
                        h = op["full_strategy"]
                        if h["solo_control_version"] == version + 1 and h["country_id"] == actor and str(h["generation"]) == generation:
                            require(h["owner"] == "native" and h["active"] is False and op["native_ai_suppressed"] is False)
                            release = release or day
                if release and f.get("owner") == "native" and f["active"] is False and f["solo_control_version"] == version + 1:
                    require(f["country_id"] == actor and str(f["generation"]) == generation and d["native_ai_suppressed"] is False)
                    returns, last = f["native_daily_returns_after_release"], day
        require(orders and orders.keys() == verified and waits and crossed and release and release[:-3] > start[:-3] and type(returns) is int and returns > 0)
    except (OSError, KeyError, TypeError, AttributeError, RecursionError, ValueError):
        raise ValueError("Missing, malformed or incomplete local single-player evidence") from None
    return dict(source="local_mcp_receipts_only", start_date=start, release_observed=release, last_date=last,
                observations=reads, waits=waits, completed_orders=len(orders), verified_orders=len(verified),
                methods=dict(Counter(v[0] for v in orders.values())), actions=dict(Counter(v[1] for v in orders.values())),
                native_daily_returns_after_release=returns)
