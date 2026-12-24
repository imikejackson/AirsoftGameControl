"""King of the Hill (Hardpoint): one flag at a time is the live hardpoint.

The referee sets the plan: an ordered list of flags, each with its own time
(a flag may appear more than once). The game clock is the plan's total. Each
flag is live for its time; whoever holds it when its time ends wins it, then
the next flag in the plan goes live, starting neutral. The side that won the
most hardpoints wins the game (a hardpoint nobody held counts for no one).

The flags stay mode-agnostic: each one gets a retained role on
airsoft/flag/<id>/rush (the per-node role topic Rush already uses):
  live              the current hardpoint, plays normally
  next              the next one, in the last HP_WARN_S of the current: locked,
                    blinking yellow
  hold:<side>       already played: locked, showing who won it (side = red,
                    blue, green or none; a repeated flag shows its latest)
  pending           not played yet (or not in the plan): locked, standby
  off               no Hardpoint round in progress
Slots are timed from the game clock (elapsed = duration - remaining), so
pausing pauses the hardpoint too.
"""
from flask import jsonify

from .. import audio, config, hub, settings
from . import owners
from .koth import SIDES, KothBase

HP_DEFAULT_S = 180      # a new plan entry's time (5 flags x 3 min = 15 min)
HP_MIN_S, HP_MAX_S = 15, 30 * 60
HP_MAX_SLOTS = 20
HP_WARN_S = 15          # the next flag blinks, and is announced, this long ahead
HP_FIRST_CALL_S = 2     # announce the first hardpoint after "Game on"


def _clean_plan(raw):
    """Validate a referee-sent plan -> [{"id": str, "s": int}] or None."""
    if not isinstance(raw, list) or len(raw) > HP_MAX_SLOTS:
        return None
    plan = []
    for e in raw:
        if not isinstance(e, dict):
            return None
        fid = str(e.get("id", "")).strip()
        try:
            s = int(round(float(e.get("s", HP_DEFAULT_S))))
        except (TypeError, ValueError):
            return None
        if not fid or len(fid) > 32 or not fid.replace("_", "").replace("-", "").isalnum():
            return None
        plan.append({"id": fid, "s": max(HP_MIN_S, min(HP_MAX_S, s))})
    return plan


def _ends(plan):
    """Cumulative end time (s into the game) of each slot."""
    out, t = [], 0
    for e in plan:
        t += e["s"]
        out.append(t)
    return out


class KothHardpoint(KothBase):
    name = "koth_hardpoint"
    label = "King of the Hill (Hardpoint)"

    def __init__(self):
        self._last_roles = {}      # flag id -> role last published (retained)

    def init(self, game):
        super().init(game)
        game["hp_plan"] = _clean_plan(settings.load().get("hardpoint", {}).get("plan")) or []
        game["hp"] = None
        # Round state while a Hardpoint round is set up, else None:
        # {plan, slot, results[], done, left_s, roles{}, called, warned}

    def on_select(self, game):
        game["hp"] = None

    def on_start(self, game, active):
        if not active:
            game["hp"] = None
            return
        plan = [dict(e) for e in game["hp_plan"]]
        if not plan:                    # nothing to play: an ordinary clock
            game["hp"] = None
            return
        game["duration_s"] = sum(e["s"] for e in plan)   # the clock is the plan
        game["remaining_s"] = float(game["duration_s"])
        game["hp"] = {"plan": plan, "slot": 0, "results": [None] * len(plan),
                      "done": False, "left_s": plan[0]["s"], "roles": {},
                      "called": -1, "warned": -1}
        self._count(game)

    def on_reset_all(self, game):
        if game["mode"] == self.name:
            self._count(game)           # resetting flags doesn't undo results

    def _count(self, game):
        hp = game.get("hp")
        k = {"red": 0, "blue": 0, "green": 0, "neutral": 0}
        for r in (hp["results"] if hp else []):
            if r is not None:
                k[r if r in SIDES else "neutral"] += 1
        game["koth"] = k

    def tick(self, now, dt):
        own = owners("flag")            # read boxes first (lock order)
        say, resets = [], []
        with hub.game_lock:
            g = hub.game
            if not g["hp_plan"] and own:   # first run: every known flag, by name
                ids = sorted(own, key=lambda i: config.NODE_LABELS.get(i, i))
                g["hp_plan"] = [{"id": i, "s": HP_DEFAULT_S} for i in ids]
            hp = g.get("hp")
            if hp is None or hp["done"]:
                return
            plan, n = hp["plan"], len(hp["plan"])
            ends = _ends(plan)
            elapsed = g["duration_s"] - g["remaining_s"]
            # Close every slot whose time is up: its flag's owner right now wins it.
            while hp["slot"] < n and elapsed >= ends[hp["slot"]] - 1e-6:
                i = hp["slot"]
                o = own.get(plan[i]["id"], "none")
                hp["results"][i] = o if o in SIDES else "none"
                hp["slot"] = i + 1
                if hp["slot"] < n:
                    resets.append(plan[hp["slot"]]["id"])   # the new one starts neutral
                    say.append("hp_won_" + hp["results"][i])
                else:
                    hp["done"] = True       # the end callout names the winner
            self._count(g)
            if hp["done"]:
                hp["left_s"], hp["roles"] = 0, {}
                return
            i = hp["slot"]
            left = max(0.0, ends[i] - elapsed)
            hp["left_s"] = int(round(left))
            live = plan[i]["id"]
            nxt = plan[i + 1]["id"] if i + 1 < n and left <= HP_WARN_S else None
            roles = {}
            for j in range(i):          # played slots, latest result per flag
                roles[plan[j]["id"]] = "hold:" + hp["results"][j]
            for fid in set(own) | {e["id"] for e in plan}:
                roles.setdefault(fid, "pending")
            if nxt is not None:
                roles[nxt] = "next"
            roles[live] = "live"
            hp["roles"] = roles
            # Field-speaker calls: each hardpoint as it goes live, and a warning.
            if hp["called"] != i and (i > 0 or elapsed >= HP_FIRST_CALL_S):
                hp["called"] = i
                say.append("hp_live_" + live)
            if nxt is not None and hp["warned"] != i:
                hp["warned"] = i
                say.append("hp_next_" + nxt)
        for fid in resets:
            hub.publish(f"airsoft/flag/{fid}/command", "reset")
        for clip in say:
            audio.play(clip)

    def after_tick(self):
        """Publish each flag's retained role (only on a change)."""
        ids = set(owners("flag"))
        with hub.game_lock:
            g = hub.game
            hp = g.get("hp")
            on = g["mode"] == self.name and hp is not None and not hp["done"]
            roles = dict(hp["roles"]) if on else {}
        want = {fid: roles.get(fid, "pending" if on else "off")
                for fid in ids | set(roles) | set(self._last_roles)}
        changed = {fid: r for fid, r in want.items() if self._last_roles.get(fid) != r}
        if not changed or hub.client is None:
            return
        for fid, r in changed.items():
            hub.publish(f"airsoft/flag/{fid}/rush", r, retain=True)
        self._last_roles.update(changed)
        print(f"[dash] hardpoint roles -> {changed}")

    def payload(self, game):
        p = super().payload(game)
        p["hp_plan"] = [dict(e) for e in game["hp_plan"]]
        hp = game.get("hp")
        if hp is not None:
            p["hp"] = {"plan": [dict(e) for e in hp["plan"]], "slot": hp["slot"],
                       "results": list(hp["results"]), "done": hp["done"],
                       "left_s": hp["left_s"], "roles": dict(hp["roles"]),
                       "warn_s": HP_WARN_S}
        return p

    def signature(self, game):
        hp = game.get("hp")
        return super().signature(game) + (
            tuple((e["id"], e["s"]) for e in game["hp_plan"]),
            (hp["slot"], hp["done"], tuple(hp["results"]),
             tuple(sorted(hp["roles"].items()))) if hp else None)

    def command(self, action, body):
        if action == "sethpplan":       # referee's flag order + times (idle only)
            plan = _clean_plan(body.get("plan"))
            if plan is None:
                return jsonify(ok=False, error="bad plan"), 400
            with hub.game_lock:
                if hub.game["running"] and hub.game["mode"] == self.name:
                    return jsonify(ok=False, error="stop the round first"), 409
                hub.game["hp_plan"] = plan
            settings.save("hardpoint", {"plan": plan})
            hub.publish_game()
            return jsonify(ok=True)
        return super().command(action, body)
