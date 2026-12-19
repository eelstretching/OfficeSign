"""Startup sequence: fetch weather, connect to the sign, then seed it with
the current time/weather/clock mode. Runs once at web server startup.

Failures here are logged, not fatal -- the web UI stays usable so the user
can retry manually (e.g. if the sign wasn't powered on yet when the laptop
app started).
"""

import asyncio
import contextlib
import logging
import time

from .ble.client import SignClient
from .protocol import messages
from .weather.nws import fetch_burlington_weather

logger = logging.getLogger(__name__)


class AppState:
    """Shared, mutable state the web routes read/update."""

    def __init__(self) -> None:
        self.sign = SignClient()
        self.last_weather: dict | None = None
        # When last_weather was fetched or typed in (time.time()), and where
        # it came from ("weather.gov" or "typed in"), for the web page.
        self.last_weather_at: float | None = None
        self.last_weather_from: str | None = None
        # Set once web/app.py's lifespan starts the background reconnect
        # loop (ble/reconnector.py), so it can be cancelled cleanly on
        # shutdown.
        self.reconnect_task: asyncio.Task | None = None
        self.refresh_task: asyncio.Task | None = None

    def set_weather(self, weather: dict, source: str) -> None:
        self.last_weather = weather
        self.last_weather_at = time.time()
        self.last_weather_from = source


# How often to resend the time (also picks up daylight saving changes, since
# the sign shows whatever local time it's sent) and refetch the weather.
TIME_EVERY_S = 60 * 60
WEATHER_EVERY_S = 30 * 60


async def refresh_weather(state: AppState) -> None:
    """Fetches the weather (in a thread: requests blocks) and sends it to the
    sign if it's connected."""
    try:
        state.set_weather(await asyncio.to_thread(fetch_burlington_weather), "weather.gov")
        logger.info("Fetched weather: %s", state.last_weather)
    except Exception:
        logger.exception("Failed to fetch the weather")
        raise
    if state.sign.is_connected:
        w = state.last_weather
        await state.sign.send(
            messages.encode_weather(w["condition"], w["current_f"], w["high_f"], w["low_f"])
        )


async def keep_fresh(state: AppState) -> None:
    """Runs for the life of the app: resends the time hourly and the weather
    every half hour, so neither goes stale while the laptop stays connected
    for days (the reconnector only sends them on a reconnect)."""
    loop = asyncio.get_running_loop()
    last_time = last_weather = loop.time()
    while True:
        await asyncio.sleep(60)
        now = loop.time()
        try:
            if now - last_weather >= WEATHER_EVERY_S:
                last_weather = now
                with contextlib.suppress(Exception):
                    await refresh_weather(state)  # Already logged.
            if now - last_time >= TIME_EVERY_S and state.sign.is_connected:
                last_time = now
                await state.sign.send(messages.encode_set_time())
        except Exception:
            logger.exception("Periodic refresh failed; will try again")


async def run_startup_sequence(state: AppState) -> None:
    try:
        state.set_weather(await asyncio.to_thread(fetch_burlington_weather), "weather.gov")
        logger.info("Fetched weather: %s", state.last_weather)
    except Exception:
        logger.exception("Failed to fetch weather at startup")

    try:
        await state.sign.connect()
    except Exception:
        logger.exception("Failed to connect to OfficeSign at startup")
        return

    try:
        await state.sign.send(messages.encode_set_time())
        if state.last_weather is not None:
            await state.sign.send(
                messages.encode_weather(
                    state.last_weather["condition"],
                    state.last_weather["current_f"],
                    state.last_weather["high_f"],
                    state.last_weather["low_f"],
                )
            )
        await state.sign.send(messages.encode_clock_mode(show_weather=state.last_weather is not None))
        logger.info("Startup sequence complete: sign set to Clock Mode")
    except Exception:
        logger.exception("Failed to seed OfficeSign with time/weather/clock mode at startup")
