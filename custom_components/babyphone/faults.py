"""Entscheidet, wann eine Störung eine Mitteilung wert ist. Kennt nur Zeiten, kein Home Assistant."""

# So lange muss ein Zustand anhalten, bis er zählt. Beim Start von Home Assistant und nach kurzen Aussetzern
# verbindet sich das Babyphone von selbst wieder, danach melden sich die Sensoren nacheinander.
SETTLE = {"offline": 15, "mic": 2, None: 10}
# Die Home-Assistant-App erlaubt 500 Mitteilungen am Tag. Eine Störung darf sie nicht aufbrauchen.
PAUSES = (60, 300, 900)  # danach immer die letzte
CALM = 60  # so lange muss es wieder laufen, bis die Störung vorbei ist

# Fällt es immer wieder aus, kommt dafür nur eine Mitteilung
WINDOW = 1800  # Ausfälle in dieser Zeit gehören zusammen
DROPS = 4  # so viele auch noch so kurze Aussetzer ...
DROPS_WINDOW = 600  # ... in dieser Zeit sind ebenfalls eine Störung
LOST = 300  # so lange am Stück weg ist wieder eine eigene Mitteilung wert
LOST_PAUSE = 600  # auch dann nicht öfter, wenn es dazwischen kurz da war
DOWN = 900  # so lange insgesamt weg, dann wird daran erinnert
DOWN_ACCEPTED = 3600  # ... nach "Verstanden" viel seltener

TEXTS = {
    "offline": "Keine Verbindung zum Babyphone. Home Assistant kann dich gerade nicht warnen, wenn dein Kind weint.",
    "mic": "Das Mikrofon liefert keinen Ton. Bitte Babyphone prüfen.",
}
# Statt "offline", wenn Home Assistant es noch über Bluetooth empfängt
NO_WIFI = "Das Babyphone hat Strom, kommt aber nicht ins WLAN. Home Assistant kann dich gerade nicht warnen, wenn dein Kind weint."
UNSTABLE = {
    "offline": "Verbindung instabil: Sie bricht immer wieder ab. Home Assistant kann dich nur zeitweise warnen, wenn dein Kind weint.",
    "mic": "Das Mikrofon setzt immer wieder aus. Home Assistant kann dich nur zeitweise warnen, wenn dein Kind weint.",
}
BACK_UNSTABLE = "Das Babyphone ist wieder da, die Verbindung war aber mehrmals weg."
BACK = "Das Babyphone läuft wieder."


class Faults:
    """Eine Störung reicht vom ersten Ausfall, bis das Babyphone länger wieder läuft."""

    def __init__(self) -> None:
        self.raw: str | None = None  # wie es gerade aussieht
        self._since = 0.0
        self._fault: str | None = None  # was davon lange genug anhielt
        self._outages: list[float] = []
        self._drops: list[float] = []
        self._told = float("-inf")  # zuletzt als weg gemeldet
        self._reset()

    def _reset(self) -> None:
        self.open = False  # auf dem Handy steht eine Störung
        self._unstable = False
        self._accepted = False  # "Verstanden" zu "instabil"
        self._long = False  # während "instabil" auch als weg gemeldet
        self._down = 0.0
        self._new_outage()

    def _new_outage(self) -> None:
        self._confirmed: set[str] = set()
        self._sent: dict[str, int] = {}
        self._due: dict[str, float] = {}

    def see(self, fault: str | None, now: float) -> None:
        """Bei jeder Änderung aufrufen: None, "offline" oder "mic"."""
        if fault == self.raw:
            return
        if self.raw:
            self._down += now - self._since
        # Nach dem Wiederverbinden meldet sich ein totes Mikrofon etwas später. Das ist kein neuer Aussetzer.
        if fault == "offline" or (fault and not self.raw and now - self._since >= SETTLE[None]):
            self._drops = [t for t in self._drops if now - t < DROPS_WINDOW] + [now]
        if fault and not self.raw and fault in self._confirmed:
            # War kurz da und ist wieder weg: "Verstanden" galt dem Ausfall davor
            self._confirmed.discard(fault)
            self._due[fault] = self._lost_at(now)
        self.raw, self._since = fault, now

    def _lost_at(self, since: float) -> float:
        """Wann ein weiterer Ausfall wieder eine eigene Mitteilung wert ist."""
        return max(since + LOST, self._told + LOST_PAUSE)

    def confirm(self) -> None:
        """"Verstanden" gilt für das, was gemeldet wurde, nicht für spätere Ausfälle."""
        if self._fault in self._sent:
            self._confirmed.add(self._fault)
        self._accepted = self._unstable

    def next(self, now: float) -> tuple[str, bool] | float | None:
        """Die fällige Mitteilung und ob sie leise ist, sonst die Sekunden bis zum nächsten Blick."""
        waits: list[float] = []

        def reached(at: float) -> bool:
            if now >= at:
                return True
            waits.append(at - now)
            return False

        if self.raw != self._fault and reached(self._since + SETTLE[self.raw]):
            self._take(now)
        if self.raw and not self._unstable and (
            len(self._drops) >= DROPS or len(self._outages) > 1
        ):
            self._unstable = True
            if self._fault:  # Steht "instabil" da, zählt erst ein längerer Ausfall wieder
                self._due[self._fault] = self._lost_at(now)
            return self._tell(UNSTABLE[self.raw], now)
        if self.raw and self.raw == self._fault and self._fault not in self._confirmed:
            if reached(self._due[self._fault]):
                sent = self._sent.get(self._fault, 0)
                self._sent[self._fault] = sent + 1
                pause = PAUSES[-1] if self._unstable else PAUSES[min(sent, len(PAUSES) - 1)]
                self._due[self._fault] = now + pause
                self._long = self._unstable
                self._told = now
                return self._tell(TEXTS[self._fault], now)
        if self.raw and self._unstable and self.raw not in self._confirmed:
            if reached(self._since + (DOWN_ACCEPTED if self._accepted else DOWN) - self._down):
                return self._tell(UNSTABLE[self.raw], now)
        if self.raw is None and self._fault is None and self.open:
            if reached(self._since + (WINDOW if self._unstable else CALM)):
                self._reset()
                return BACK, True
            if self._long and reached(self._since + CALM):
                self._long = False
                return BACK_UNSTABLE, True
        return min(waits, default=None)

    def _tell(self, text: str, now: float) -> tuple[str, bool]:
        self.open = True
        self._down = self._since - now  # zählt ab jetzt
        return text, False

    def _take(self, now: float) -> None:
        """Übernimmt einen Zustand, der lange genug anhielt."""
        before, self._fault = self._fault, self.raw
        if self._fault is None:
            return
        if before is None:
            self._new_outage()
        if before is None or self._fault == "offline":
            self._outages = [t for t in self._outages if now - t < WINDOW] + [now]
            self._confirmed.discard(self._fault)
            self._sent.pop(self._fault, None)
            self._due.pop(self._fault, None)
        self._due.setdefault(self._fault, self._lost_at(self._since) if self._unstable else now)
