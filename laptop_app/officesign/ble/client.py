"""BLE client for the OfficeSign, built on bleak (asyncio, CoreBluetooth on
macOS). Finds the sign by its advertised service UUID rather than by name or
MAC address, and writes messages to its single control characteristic.

This class only manages a single connection attempt/session; it does not
retry on its own. Staying connected across drops (laptop sleep, walking out
of BLE range, the sign power-cycling) is the reconnector's job -- see
ble/reconnector.py -- so that callers who just want to fire a message off
(the web routes) don't need to know anything about retry policy.
"""

import asyncio
import logging

from bleak import BleakClient, BleakScanner
from bleak.backends.device import BLEDevice

from ..protocol.constants import (
    COMMAND_CHARACTERISTIC_UUID,
    COMMAND_END,
    COMMAND_MAX_LEN,
    CONTROL_CHARACTERISTIC_UUID,
    SERVICE_UUID,
)

logger = logging.getLogger(__name__)


class SignClient:
    def __init__(self) -> None:
        self._client: BleakClient | None = None
        # Starts "disconnected" (set) since we begin with no connection.
        # Cleared on a successful connect, set again the moment bleak
        # notices the link drop -- the reconnector waits on this instead of
        # polling is_connected, so it reacts immediately rather than only
        # discovering staleness whenever the next message happens to be sent.
        self.disconnected_event = asyncio.Event()
        self.disconnected_event.set()
        # The reconnector and /api/connect can both try to connect at once;
        # without this they'd each make their own BleakClient.
        self._connect_lock = asyncio.Lock()
        # Console commands go one at a time; their replies arrive as
        # notifications and collect here until the end marker.
        self._command_lock = asyncio.Lock()
        self._reply = bytearray()
        self._reply_done: asyncio.Event | None = None
        self.has_commands = False
        # True while scanning for / connecting to the sign, so the web page
        # can say "looking for the sign" instead of just "not connected".
        self.searching = False

    @property
    def is_connected(self) -> bool:
        return bool(self._client and self._client.is_connected)

    def _on_disconnect(self, _client: BleakClient) -> None:
        logger.warning("OfficeSign disconnected")
        self.disconnected_event.set()

    async def connect(self, timeout: float = 15.0) -> None:
        async with self._connect_lock:
            if self.is_connected:
                return
            self.searching = True
            try:
                await self._connect(timeout)
            finally:
                self.searching = False

    async def _connect(self, timeout: float) -> None:
        logger.info("Scanning for OfficeSign (service %s)", SERVICE_UUID)
        device: BLEDevice | None = await BleakScanner.find_device_by_filter(
            lambda d, adv: SERVICE_UUID in (adv.service_uuids or []),
            timeout=timeout,
        )
        if device is None:
            raise RuntimeError("OfficeSign not found while scanning for BLE devices")

        logger.info("Found OfficeSign at %s, connecting...", device.address)
        self._client = BleakClient(device, disconnected_callback=self._on_disconnect)
        await self._client.connect()
        self.disconnected_event.clear()
        # Firmware before the command characteristic doesn't have it; the
        # rest of the app works the same without it.
        self.has_commands = False
        try:
            await self._client.start_notify(COMMAND_CHARACTERISTIC_UUID, self._on_reply)
            self.has_commands = True
        except Exception as exc:
            logger.warning("Sign has no command characteristic (old firmware?): %s", exc)
        logger.info("Connected to OfficeSign")

    async def disconnect(self) -> None:
        if self._client:
            await self._client.disconnect()
            self._client = None
        self.disconnected_event.set()

    async def send(self, payload: bytes) -> None:
        if not self.is_connected:
            raise RuntimeError("Not connected to OfficeSign")
        assert self._client is not None
        # response=True: write-with-response, so the ATT layer itself acks
        # delivery (this is our only delivery confirmation in v1 -- there's
        # no separate status/notify characteristic).
        await self._client.write_gatt_char(CONTROL_CHARACTERISTIC_UUID, payload, response=True)

    def _on_reply(self, _char, data: bytearray) -> None:
        if self._reply_done is None:
            return  # Not waiting for one.
        if bytes(data) == COMMAND_END:
            self._reply_done.set()
        else:
            self._reply.extend(data)

    async def command(self, line: str, timeout: float = 10.0) -> str:
        """Runs a console command line on the sign (the same as typing it on
        its USB serial port, e.g. "S" or "b 8") and returns its output."""
        if not self.is_connected:
            raise RuntimeError("Not connected to OfficeSign")
        if not self.has_commands:
            raise RuntimeError("The sign's firmware doesn't take commands over Bluetooth")
        payload = line.strip().encode("utf-8")
        if not payload or len(payload) > COMMAND_MAX_LEN:
            raise ValueError(f"A command is 1-{COMMAND_MAX_LEN} bytes")
        assert self._client is not None
        async with self._command_lock:
            self._reply = bytearray()
            self._reply_done = asyncio.Event()
            try:
                await self._client.write_gatt_char(
                    COMMAND_CHARACTERISTIC_UUID, payload, response=True
                )
                await asyncio.wait_for(self._reply_done.wait(), timeout)
            finally:
                self._reply_done = None
            return self._reply.decode("utf-8", errors="replace")
