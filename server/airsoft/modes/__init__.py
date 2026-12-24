"""Game modes. Each mode is a Mode subclass in its own module.

Adding a mode: subclass Mode in a new module, override the hooks it needs,
and add an instance to ALL below. Every mode keeps its own state as keys in
hub.game (always under hub.game_lock unless a hook says otherwise).
"""


class Mode:
    name = ""        # id used in commands and payloads ("domination", ...)
    label = ""       # shown to people
    # Node types that play in this mode. The rest stand by (rainbow, buttons
    # off) and are hidden on the dashboard. Sent to nodes as "active".
    active_types = ("controlpoint",)
    # Show each point's per-team hold time on the dashboard tiles. Off = the
    # tile shows only the point's name and who holds it.
    show_hold_time = True
    # Offer the King of the Hill Contractor switch (a third side, green).
    offers_contractor = False

    def init(self, game):
        """Add this mode's default keys to the game dict (at startup)."""

    def on_select(self, game):
        """The referee switched modes (any mode, idle only): reset round state."""

    def on_start(self, game, active):
        """A new round started. active = this is the selected mode."""

    def on_reset_all(self, game):
        """The referee pressed Reset All."""

    def on_time_up(self, game):
        """The countdown reached 0 in this mode. Return True to keep running."""
        return False

    def tick(self, now, dt):
        """Called every clock tick while this mode is selected. No lock held:
        read boxes first (hub.nodes_lock), then update under hub.game_lock."""

    def after_tick(self):
        """Called every clock tick for EVERY mode (no lock held)."""

    def payload(self, game):
        """Extra fields for the browser game payload (always, any mode)."""
        return {}

    def score(self, game):
        """(red, blue) team scores for a mode with a red-vs-blue result, or
        (red, blue, green) when the Contractor is a third side, else None.
        Drives the winner callout, the dashboard result and score_red /
        score_blue (/ score_green) in airsoft/game/state."""
        return None

    def winner(self, game):
        """'red', 'blue', 'green' or 'tie' from score(), or None for modes
        without one. A tie for the lead is a tie."""
        s = self.score(game)
        if s is None:
            return None
        top = max(s)
        leaders = [side for side, v in zip(("red", "blue", "green"), s) if v == top]
        return leaders[0] if len(leaders) == 1 else "tie"

    def end_clip(self, game):
        """Field-speaker clip when the clock runs out (None = say nothing)."""
        w = self.winner(game)
        return f"over_{w}" if w else None

    def node_fields(self, p):
        """Extra fields for airsoft/game/state while this mode is selected.
        p is the browser payload."""
        return {}

    def signature(self, game):
        """Values whose change should republish the game state."""
        return ()

    def command(self, action, body):
        """Handle a referee command for this mode. Return a Flask response
        (or (response, status)), or None if the action isn't this mode's."""
        return None


def owners(node_type):
    """{node id: owner} for every node of node_type the server has heard from,
    each at its last reported owner ('red' / 'blue' / 'green' / 'none')."""
    from .. import hub
    with hub.nodes_lock:
        return {n.get("id"): n.get("owner", "none") for n in hub.nodes.values()
                if n.get("type") == node_type}


from .domination import Domination  # noqa: E402
from .hardpoint import KothHardpoint  # noqa: E402
from .koth import KothClassic       # noqa: E402
from .rush import Rush              # noqa: E402
from .timer import Timer            # noqa: E402

ALL = [Domination(), Rush(), KothClassic(), KothHardpoint(), Timer()]   # menu order
BY_NAME = {m.name: m for m in ALL}


def _init():
    from .. import hub
    with hub.game_lock:
        for m in ALL:
            m.init(hub.game)


_init()


def current(name):
    return BY_NAME.get(name, ALL[0])
