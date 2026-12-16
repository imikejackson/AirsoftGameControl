"""King of the Hill (Classic): flags only. The team holding the most flags
when time runs out wins; hold time doesn't matter.

Counted HERE from flag ownership (the flags stay mode-agnostic sensors). Each
flag counts at its last reported owner, even if it has dropped off WiFi,
because that is the color it still shows on the field. The count freezes when
time runs out, so a late message can't change the result.
"""
from .. import hub
from . import Mode, owners


def tally():
    t = {"red": 0, "blue": 0, "neutral": 0}
    for owner in owners("flag").values():
        t[owner if owner in ("red", "blue") else "neutral"] += 1
    return t


class KothClassic(Mode):
    name = "koth_classic"
    label = "King of the Hill (Classic)"
    active_types = ("flag",)
    show_hold_time = False          # only who holds each flag matters

    def init(self, game):
        game["koth"] = {"red": 0, "blue": 0, "neutral": 0}

    def on_reset_all(self, game):
        game["koth"] = {"red": 0, "blue": 0, "neutral": len(owners("flag"))}

    def tick(self, now, dt):
        t = tally()
        with hub.game_lock:
            g = hub.game
            if not g["running"] and g["remaining_s"] == 0:
                return                      # time's up: keep the final count
            g["koth"] = t

    def payload(self, game):
        return {"koth": dict(game["koth"])}

    def score(self, game):
        return game["koth"]["red"], game["koth"]["blue"]

    def signature(self, game):
        k = game["koth"]
        return (k["red"], k["blue"], k["neutral"])
