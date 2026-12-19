"""FastAPI control app for the OfficeSign.

FastAPI + uvicorn (not Flask) because bleak's BLE client is asyncio-only:
running everything -- HTTP handling and the BLE client -- on one event loop
means a route handler can just `await sign.send(...)` directly, instead of
marshalling calls across a thread boundary into a separate BLE event loop.
"""

import asyncio
import contextlib
import logging
import re
import time
from contextlib import asynccontextmanager
from pathlib import Path

from fastapi import FastAPI, HTTPException
from fastapi.responses import HTMLResponse
from fastapi.staticfiles import StaticFiles
from fastapi.templating import Jinja2Templates
from pydantic import BaseModel, Field
from starlette.requests import Request

from ..ble.reconnector import keep_connected
from ..calendar_source.eventkit_source import next_meeting
from ..orchestrator import AppState, keep_fresh, refresh_weather, run_startup_sequence
from ..protocol import messages
from ..protocol.constants import MeetingStyle, WeatherCondition

logging.basicConfig(level=logging.INFO)
logger = logging.getLogger(__name__)

BASE_DIR = Path(__file__).resolve().parent
templates = Jinja2Templates(directory=str(BASE_DIR / "templates"))

state = AppState()


async def _connect_and_stay_connected() -> None:
    # Runs in the background so the page is up at once, even while the first
    # scan for the sign (up to 15 s) is still going.
    await run_startup_sequence(state)
    # Keeps the sign connected for the life of the process -- reconnects
    # automatically after laptop sleep, walking out of BLE range, or the
    # sign power-cycling, without anyone needing to notice and hit
    # /api/connect by hand. No-ops (just waits) if run_startup_sequence
    # already connected successfully.
    await keep_connected(state)


@asynccontextmanager
async def lifespan(_app: FastAPI):
    state.reconnect_task = asyncio.create_task(_connect_and_stay_connected())
    state.refresh_task = asyncio.create_task(keep_fresh(state))
    yield
    for task in (state.reconnect_task, state.refresh_task):
        task.cancel()
        with contextlib.suppress(asyncio.CancelledError):
            await task
    await state.sign.disconnect()


app = FastAPI(title="OfficeSign", lifespan=lifespan)
app.mount("/static", StaticFiles(directory=str(BASE_DIR / "static")), name="static")


class MeetingModeRequest(BaseModel):
    duration_minutes: int = Field(ge=1, le=600)
    participant_name: str = Field(min_length=1)
    tz_offset_minutes: int = 0
    style: MeetingStyle = MeetingStyle.SERIOUS


class WeatherRequest(BaseModel):
    condition: WeatherCondition
    current_f: int
    high_f: int
    low_f: int


class CommandRequest(BaseModel):
    line: str


class ClockModeRequest(BaseModel):
    show_weather: bool = True


async def _send_or_502(payload: bytes) -> dict:
    try:
        await state.sign.send(payload)
    except Exception as exc:
        raise HTTPException(status_code=502, detail=str(exc)) from exc
    return {"ok": True}


@app.get("/", response_class=HTMLResponse)
async def index(request: Request):
    return templates.TemplateResponse(request, "index.html")


# Lines of the sign's S (status) output that the page shows.
_BUILD_RE = re.compile(r"^OfficeSign build (\S+) \((.*)\)$", re.M)
_MODE_RE = re.compile(r"^Mode: (\w+), brightness (\d+)$", re.M)
_TIME_RE = re.compile(r"^Time: (\S+ \S+), (.*)$", re.M)
_WIFI_RE = re.compile(r"^WiFi: (.*)$", re.M)


def parse_sign_status(text: str) -> dict:
    """Picks the mode, brightness, clock and build out of the sign's S
    output. Anything missing (older firmware) is just left out."""
    out: dict = {}
    if m := _MODE_RE.search(text):
        out["mode"] = m.group(1)
        out["brightness"] = int(m.group(2))
    if m := _TIME_RE.search(text):
        out["time"] = m.group(1)
        out["clock"] = m.group(2)
    if m := _BUILD_RE.search(text):
        out["build"] = m.group(1)
        out["build_date"] = m.group(2)
    if m := _WIFI_RE.search(text):
        out["wifi"] = m.group(1)
    return out


def _weather_json() -> dict | None:
    if state.last_weather is None:
        return None
    w = dict(state.last_weather)
    w["condition"] = int(w["condition"])
    w["fetched_at"] = state.last_weather_at
    w["source"] = state.last_weather_from
    return w


@app.get("/api/status")
async def api_status(sign: bool = False):
    """The app's view of things. With ?sign=1 it also asks the sign for its
    status (S over Bluetooth) and includes the mode, brightness and clock."""
    result: dict = {
        "connected": state.sign.is_connected,
        "searching": state.sign.searching,
        "has_commands": state.sign.is_connected and state.sign.has_commands,
        "last_weather": _weather_json(),
        "laptop_time": time.strftime("%Y-%m-%d %H:%M:%S"),
        "sign": None,
    }
    if sign and result["has_commands"]:
        try:
            result["sign"] = parse_sign_status(await state.sign.command("S", timeout=5.0))
        except Exception as exc:
            logger.warning("Couldn't read the sign's status: %s", exc)
    return result


@app.post("/api/connect")
async def api_connect():
    try:
        await state.sign.connect()
    except Exception as exc:
        raise HTTPException(status_code=502, detail=str(exc)) from exc
    return {"ok": True}


@app.post("/api/messages/set-time")
async def api_set_time():
    return await _send_or_502(messages.encode_set_time())


@app.post("/api/messages/meeting-mode")
async def api_meeting_mode(body: MeetingModeRequest):
    return await _send_or_502(
        messages.encode_meeting_mode(
            body.duration_minutes, body.participant_name, body.tz_offset_minutes, body.style
        )
    )


@app.post("/api/messages/weather")
async def api_weather(body: WeatherRequest):
    payload = messages.encode_weather(body.condition, body.current_f, body.high_f, body.low_f)
    result = await _send_or_502(payload)
    state.set_weather(body.model_dump(), "typed in")
    return result


@app.post("/api/weather/refresh")
async def api_weather_refresh():
    """Fetches the weather from weather.gov now and sends it to the sign
    (if it's connected)."""
    try:
        await refresh_weather(state)
    except Exception as exc:
        raise HTTPException(status_code=502, detail=str(exc) or type(exc).__name__) from exc
    return {"ok": True, "weather": _weather_json(), "sent": state.sign.is_connected}


@app.post("/api/messages/clock-mode")
async def api_clock_mode(body: ClockModeRequest):
    return await _send_or_502(messages.encode_clock_mode(body.show_weather))


@app.post("/api/messages/vibe-mode")
async def api_vibe_mode():
    return await _send_or_502(messages.encode_vibe_mode())


@app.post("/api/messages/go-dark")
async def api_go_dark():
    return await _send_or_502(messages.encode_go_dark())


@app.post("/api/command")
async def api_command(body: CommandRequest):
    """Runs a console command on the sign over Bluetooth and returns its
    output. officesign.cmd uses this, so commands work while the app holds
    the sign's one Bluetooth connection."""
    try:
        output = await state.sign.command(body.line)
    except ValueError as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc
    except Exception as exc:
        raise HTTPException(status_code=502, detail=str(exc) or type(exc).__name__) from exc
    return {"ok": True, "output": output}


@app.get("/api/calendar/next-meeting")
async def api_next_meeting():
    # EventKit blocks (up to 30 s the first time, waiting on the Calendar
    # permission prompt); off the event loop so Bluetooth keeps going.
    return await asyncio.to_thread(next_meeting)
