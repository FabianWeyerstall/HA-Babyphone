"""Schickt Mitteilungen über die Home-Assistant-App."""

import asyncio
from collections.abc import Callable
from functools import partial
from inspect import signature

from homeassistant.components import mobile_app
from homeassistant.components.mobile_app import notify as mobile_notify
from homeassistant.components.mobile_app.const import DATA_CONFIG_ENTRIES, DATA_PUSH_CHANNEL
from homeassistant.components.mobile_app.push_notification import PushChannel
from homeassistant.components.mobile_app.util import get_notify_service, webhook_id_from_device_id
from homeassistant.core import HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.aiohttp_client import async_get_clientsession

RETRY = 10  # so lange bis zum nächsten Versuch


@callback
def notify_service(hass: HomeAssistant, phone: str) -> str | None:
    """None, wenn das Handy keine Mitteilungen bekommen kann oder ein anderes denselben Namen hat."""
    try:
        webhook = webhook_id_from_device_id(hass, phone)
        return get_notify_service(hass, webhook) if webhook else None
    except KeyError:  # mobile_app ist noch nicht oder nicht mehr geladen
        return None


def _prepare(hass: HomeAssistant, phone: str, message: dict) -> tuple[Callable, PushChannel | None]:
    """Der Weg über den Server von Home Assistant und, falls gerade offen, der direkte zum Handy im WLAN.

    Der Dienst notify.mobile_app_... schreibt Fehler nur ins Protokoll. Ein Alarm muss sie aber kennen.
    """
    data = hass.data[mobile_app.DOMAIN]
    webhook = webhook_id_from_device_id(hass, phone)
    entry = data[DATA_CONFIG_ENTRIES][webhook]
    push = partial(
        mobile_notify._send_message,  # noqa: SLF001
        async_get_clientsession(hass),
        entry.title,
        entry.data,
    )
    signature(push).bind(message)  # TypeError, wenn Home Assistant das Innenleben geändert hat
    return push, data[DATA_PUSH_CHANNEL].get(webhook)


async def send(
    hass: HomeAssistant,
    phone: str,
    title: str | None,
    text: str,
    data: dict,
    current: Callable[[], bool] = lambda: True,
    late: Callable[[str | None], bool] = lambda _problem: False,
) -> str | None:
    """Ergibt None, wenn die Mitteilung angenommen wurde, sonst den Grund.

    Im WLAN zeigt sich erst nach 10 Sekunden, dass das Handy nicht antwortet. Dann erfährt `late`, was der
    Versuch über den Server ergab, und entscheidet, ob es noch einmal versucht wird. Gilt `current` nicht mehr,
    geht nichts mehr hinaus: Alle Mitteilungen einer Art ersetzen einander, die letzte bleibt stehen.
    """
    if (service := notify_service(hass, phone)) is None:
        return "Das Handy ist nicht für Mitteilungen angemeldet."
    message = {"message": text, "data": data} | ({"title": title} if title else {})
    try:
        push, channel = _prepare(hass, phone, message)
    except (AttributeError, KeyError, TypeError):
        push = channel = None

    async def deliver(body: dict) -> str | None:
        try:
            if push:
                await push(body)
            else:
                await hass.services.async_call("notify", service, body, blocking=True)
        except HomeAssistantError as err:
            return str(err)
        except Exception as err:  # Kein Fehler darf die Überwachung beenden
            return repr(err)
        return None

    if not channel:
        return await deliver(message)

    async def by_server(body: dict) -> None:
        while current() and late(await deliver(body)):
            await asyncio.sleep(RETRY)

    async def fallback(body: dict) -> None:
        hass.async_create_background_task(by_server(body), "babyphone push")

    try:
        channel.async_send_notification(message, fallback)
    except Exception:  # Kein Fehler darf die Überwachung beenden
        return await deliver(message)
    return None
