"""King of the Hill: flags only. The side holding the most flags when time runs
out wins; hold time doesn't matter.

Counted HERE from flag ownership (the flags stay mode-agnostic sensors). Each
flag counts at its last reported owner, even if it has dropped off WiFi,
because that is the color it still shows on the field. The count freezes when
time runs out, so a late message can't change the result.

Contractor (every King of the Hill mode, referee switch): a third side. On a
flag, pressing red and blue together captures it for the Contractor (owner
"green"; the flags get "contractor": true in airsoft/game/state). Contractor
flags are counted like a team's, so the Contractor can win the round.
"""
from flask import jsonify

from .. import hub
from . import Mode, owners

SIDES = ("red", "blue", "green")


def tally():
    t = {"red": 0, "blue": 0, "green": 0, "neutral": 0}
    for owner in owners("flag").values():
        t[owner if owner in SIDES else "neutral"] += 1
    return t


class KothBase(Mode):
    """What every King of the Hill mode shares: flags only, no hold times, the
    flag count, and the Contractor switch. A new KotH variant subclasses this."""
    active_types = ("flag",)
    show_hold_time = False          # only who holds each flag matters
    offers_contractor = True

    def init(self, game):
        game["koth"] = {"red": 0, "blue": 0, "green": 0, "neutral": 0}
        game.setdefault("contractor", False)

    def on_reset_all(self, game):
        if game["mode"] != self.name:     # "koth" is shared by the KotH modes
            return
        game["koth"] = {"red": 0, "blue": 0, "green": 0,
                        "neutral": len(owners("flag"))}

    def tick(self, now, dt):
        t = tally()
        with hub.game_lock:
            g = hub.game
            if not g["running"] and g["remaining_s"] == 0:
                return                      # time's up: keep the final count
            g["koth"] = t

    def payload(self, game):
        return {"koth": dict(game["koth"]), "contractor": game["contractor"]}

    def node_fields(self, p):
        return {"contractor": bool(p.get("contractor"))}

    def score(self, game):
        k = game["koth"]
        # A third score only when the Contractor is in this round (switched on,
        # or still holding flags after it was switched off).
        if game["contractor"] or k["green"]:
            return k["red"], k["blue"], k["green"]
        return k["red"], k["blue"]

    def signature(self, game):
        k = game["koth"]
        return (k["red"], k["blue"], k["green"], k["neutral"], game["contractor"])

    def command(self, action, body):
        if action == "setcontractor":     # allowed mid-round, like catch-up
            with hub.game_lock:
                hub.game["contractor"] = bool(body.get("on"))
            hub.publish_game()
            return jsonify(ok=True)
        return None


class KothClassic(KothBase):
    name = "koth_classic"
    label = "King of the Hill (Classic)"
