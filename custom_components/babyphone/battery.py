"""Akkus der Displays, die am Babyphone hängen. Entscheidet, wann sie eine Mitteilung wert sind, kennt kein Home Assistant."""

from collections.abc import Callable
from dataclasses import dataclass
import json

LOW = 20  # fast leer
EMPTY = 10  # jetzt ans Ladegerät
FULL_ENOUGH = LOW + 5  # erst darüber gilt es als erledigt, sonst käme die Warnung bei schwankender Messung doppelt
KINDS = {"rund": "Elternstation (rundes Display)", "quer": "Elternstation (T-Display)"}


@dataclass(frozen=True)
class Battery:
    key: str  # "own" ist das Babyphone selbst
    kind: str
    percent: int  # -1: gerade nicht messbar
    power: str  # "battery", "charging" oder "missing"

    def stage(self, old: int) -> int:
        """Wovor gewarnt sein soll: 0 nichts, 1 fast leer, 2 ans Ladegerät."""
        if self.power == "charging" or self.percent >= FULL_ENOUGH:
            return 0
        if self.power != "battery" or self.percent < 0:
            return old
        return max(old, 2 if self.percent <= EMPTY else 1 if self.percent <= LOW else 0)

    def message(self, stage: int, babyphone: str) -> tuple[str, str]:
        device = babyphone if self.key == "own" else KINDS[self.kind]
        if stage == 1:
            return f"Akku fast leer: {device}", f"Noch {self.percent} %. Denk bald ans Ladegerät."
        return f"Jetzt laden: {device}", f"Nur noch {self.percent} %. Häng das Gerät ans Ladegerät, sonst geht es bald aus."


def parse(text: str) -> list[Battery]:
    """Der Wert der Entität "Akkus". Alles Unlesbare zählt als kein Akku."""
    try:
        return [
            Battery(str(b["id"]), b["kind"] if b["kind"] in KINDS else "rund", int(b["pct"]), str(b["pw"]))
            for b in json.loads(text)
        ]
    except (ValueError, TypeError, KeyError):
        return []


class Batteries:
    """Merkt sich je Akku, wovor gewarnt wurde. `told` überlebt das Neuladen, damit nichts doppelt kommt."""

    def __init__(self, told: dict[str, int]) -> None:
        self._told = told

    def due(self, found: list[Battery]) -> tuple[Battery, int, Callable[[], None]] | None:
        """Der nächste Akku, für den sich etwas ändert, und was nach dem Senden aufzurufen ist."""
        for battery in found:
            old = self._told.get(battery.key, 0)
            if (stage := battery.stage(old)) != old:
                return battery, stage, lambda key=battery.key, new=stage: self._told.__setitem__(key, new)
        return None
