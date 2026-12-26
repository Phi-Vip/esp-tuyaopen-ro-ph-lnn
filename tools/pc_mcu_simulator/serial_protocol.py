"""Serial COM transport and non-blocking 9-byte UART stream parser."""

from __future__ import annotations

import threading
from typing import Callable

import serial
import serial.tools.list_ports

from frame_codec import (
    UART_FRAME_LEN,
    UART_HDR_BYTE,
    Direction,
    validate_frame,
)


class FrameParser:
    """Streaming 9-byte frame parser with 1-byte sliding resync on noise."""

    def __init__(self, expected_dir: Direction | None = Direction.ESP_TO_MCU) -> None:
        self.expected_dir: Direction | None = expected_dir
        self._buf: bytearray = bytearray()
        self.frames_ok: int = 0
        self.resync_drops: int = 0

    def reset(self) -> None:
        """Clear buffered bytes and counters."""
        self._buf.clear()
        self.frames_ok = 0
        self.resync_drops = 0

    def feed(self, data: bytes) -> list[bytes]:
        """Feed raw bytes from UART and return all valid 9-byte frames found."""
        if data:
            self._buf.extend(data)

        frames: list[bytes] = []
        while len(self._buf) >= UART_FRAME_LEN:
            if self._buf[0] != UART_HDR_BYTE:
                del self._buf[0]
                self.resync_drops += 1
                continue

            candidate = bytes(self._buf[:UART_FRAME_LEN])
            if validate_frame(candidate, expected_dir=self.expected_dir):
                frames.append(candidate)
                del self._buf[:UART_FRAME_LEN]
                self.frames_ok += 1
            else:
                # Drop only 1 byte (fake 0xA0) so a real frame overlapping it is preserved.
                del self._buf[0]
                self.resync_drops += 1

        return frames


def list_serial_ports() -> list[str]:
    """Return sorted list of available serial port device names."""
    return sorted(port.device for port in serial.tools.list_ports.comports())


class SerialTransport:
    """Threaded pyserial driver for 115200 bps 8-N-1 fixed 9-byte frames."""

    def __init__(
        self,
        expected_dir: Direction | None = Direction.ESP_TO_MCU,
        on_frame: Callable[[bytes], None] | None = None,
        on_error: Callable[[str], None] | None = None,
    ) -> None:
        self._parser = FrameParser(expected_dir=expected_dir)
        self._on_frame = on_frame
        self._on_error = on_error
        self._serial: serial.Serial | None = None
        self._tx_lock = threading.Lock()
        self._stop_event = threading.Event()
        self._rx_thread: threading.Thread | None = None

    @property
    def is_open(self) -> bool:
        """Return True if serial port is currently open."""
        return self._serial is not None and self._serial.is_open

    @property
    def parser(self) -> FrameParser:
        """Expose underlying FrameParser stats and configuration."""
        return self._parser

    def set_expected_dir(self, expected_dir: Direction | None) -> None:
        """Update expected incoming frame direction (None accepts both 0x01 and 0x02)."""
        self._parser.expected_dir = expected_dir

    def open(self, port: str, baudrate: int = 115200) -> None:
        """Open COM port and start background RX reader thread."""
        self.close()
        self._parser.reset()
        self._serial = serial.Serial(
            port=port,
            baudrate=baudrate,
            bytesize=serial.EIGHTBITS,
            parity=serial.PARITY_NONE,
            stopbits=serial.STOPBITS_ONE,
            timeout=0.05,
        )
        self._stop_event.clear()
        self._rx_thread = threading.Thread(
            target=self._read_loop,
            name="uart9_rx_thread",
            daemon=True,
        )
        self._rx_thread.start()

    def close(self) -> None:
        """Stop RX thread and close serial port safely."""
        self._stop_event.set()
        if self._rx_thread is not None and self._rx_thread.is_alive():
            self._rx_thread.join(timeout=0.5)
        self._rx_thread = None

        if self._serial is not None:
            try:
                if self._serial.is_open:
                    self._serial.close()
            finally:
                self._serial = None

    def send_frame(self, frame: bytes) -> None:
        """Send a 9-byte frame atomically over UART."""
        if len(frame) != UART_FRAME_LEN:
            raise ValueError(f"Frame must be {UART_FRAME_LEN} bytes, got {len(frame)}")
        self.send_raw(frame)

    def send_raw(self, data: bytes) -> None:
        """Gửi chuỗi byte thô bất kỳ độ dài qua UART (dùng cho test phân mảnh và bơm nhiễu Parser)."""
        if not data:
            raise ValueError("Raw payload must not be empty")
        with self._tx_lock:
            if not self.is_open or self._serial is None:
                raise RuntimeError("Serial port is not open")
            self._serial.write(data)
            self._serial.flush()

    def _read_loop(self) -> None:
        while not self._stop_event.is_set():
            ser = self._serial
            if ser is None or not ser.is_open:
                break
            try:
                waiting = ser.in_waiting
                chunk = ser.read(waiting if waiting > 0 else 1)
                if chunk:
                    for frame in self._parser.feed(chunk):
                        if self._on_frame is not None:
                            self._on_frame(frame)
            except (serial.SerialException, OSError) as exc:
                if not self._stop_event.is_set() and self._on_error is not None:
                    self._on_error(str(exc))
                break
