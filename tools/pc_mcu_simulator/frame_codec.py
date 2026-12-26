"""9-byte fixed UART protocol codec (0xA0...0xAF) for ESP32 <-> Main MCU."""

from __future__ import annotations

from dataclasses import dataclass
from enum import IntEnum
from typing import Union

UART_FRAME_LEN: int = 9
UART_HDR_BYTE: int = 0xA0
UART_TAIL_BYTE: int = 0xAF


class Direction(IntEnum):
    """UART frame direction byte (Byte 1)."""

    MCU_TO_ESP = 0x01
    ESP_TO_MCU = 0x02


class Command(IntEnum):
    """UART frame command / data-group byte (Byte 2)."""

    STATUS_GROUP1 = 0x11
    CONTROL = 0x12
    TEMP_LEVELS = 0x13
    TDS_VALUES = 0x14
    VOL_LEVELS = 0x15
    FILTER_LIFE = 0x16
    WATER_TOTAL = 0x17
    WIFI_RESET_REQ = 0x21
    QUERY_OR_ACK = 0x22


VALID_MCU_TO_ESP_CMDS: frozenset[int] = frozenset({
    Command.STATUS_GROUP1,
    Command.TEMP_LEVELS,
    Command.TDS_VALUES,
    Command.VOL_LEVELS,
    Command.FILTER_LIFE,
    Command.WATER_TOTAL,
    Command.WIFI_RESET_REQ,
})

VALID_ESP_TO_MCU_CMDS: frozenset[int] = frozenset({
    Command.CONTROL,
    Command.QUERY_OR_ACK,
})


class ControlSubCmd(IntEnum):
    """Sub-command byte D0 for CMD 0x12 (ESP32 -> Main MCU)."""

    SWITCH_HOT = 0x01
    SWITCH_COLD = 0x02
    CHILD_LOCK = 0x03
    WASH = 0x04
    TEMP_LEVEL = 0x05
    PH_POWER_LEVEL = 0x06
    RESET_FILTER = 0x07
    VOL_LEVEL = 0x08


class QuerySubCmd(IntEnum):
    """Sub-command byte D0 for CMD 0x22 (ESP32 -> Main MCU)."""

    QUERY_ALL = 0x00
    ACK_WIFI_RESET = 0x21


class WifiResetMode(IntEnum):
    """Pairing mode byte D0 for CMD 0x21 (Main MCU -> ESP32)."""

    BLE_PAIRING = 0x00
    AP_MODE = 0x01


class StatusFlagBit(IntEnum):
    """Bitmasks for Byte D0 (FLAGS) in CMD 0x11."""

    SWITCH_HOT = 0x01
    SWITCH_COLD = 0x02
    CHILD_LOCK = 0x04
    WASH = 0x08


class FaultBit(IntEnum):
    """16-bit fault bitmap (DP 23) carried in CMD 0x11 D2..D3 (Big-Endian)."""

    E0_BOARD_COMM = 0x0001
    E1_WATER_OVERFLOW = 0x0002
    E2_LOW_FLOW = 0x0004
    E3_TEMP_SENSOR = 0x0008
    E4_NO_HEATING = 0x0010
    E5_OVERHEAT_STEAM = 0x0020
    E6_ELECTRO_SHORT = 0x0040
    E7_ELECTRO_OPEN = 0x0080
    MCU_COMM_LOST = 0x0100


# Faults E0..E5 (Bit 0..5) forbid turning on the instant-heating system.
HEATING_BLOCK_FAULT_MASK: int = (
    FaultBit.E0_BOARD_COMM
    | FaultBit.E1_WATER_OVERFLOW
    | FaultBit.E2_LOW_FLOW
    | FaultBit.E3_TEMP_SENSOR
    | FaultBit.E4_NO_HEATING
    | FaultBit.E5_OVERHEAT_STEAM
)

FAULT_LABELS: tuple[tuple[int, str], ...] = (
    (FaultBit.E0_BOARD_COMM, "E0:board_comm"),
    (FaultBit.E1_WATER_OVERFLOW, "E1:overflow"),
    (FaultBit.E2_LOW_FLOW, "E2:low_flow"),
    (FaultBit.E3_TEMP_SENSOR, "E3:temp_sensor"),
    (FaultBit.E4_NO_HEATING, "E4:no_heating"),
    (FaultBit.E5_OVERHEAT_STEAM, "E5:overheat"),
    (FaultBit.E6_ELECTRO_SHORT, "E6:electro_short"),
    (FaultBit.E7_ELECTRO_OPEN, "E7:electro_open"),
    (FaultBit.MCU_COMM_LOST, "B8:mcu_comm_lost"),
)

TEMP_MIN_C: int = 40
TEMP_MAX_C: int = 95
TEMP_STEP_C: int = 5

VOL_MIN_ML: int = 150
VOL_MAX_ML: int = 1000
VOL_STEP_ML: int = 50
VOL_UART_SCALE: int = 10

PH_MIN_LEVEL: int = 1
PH_MAX_LEVEL: int = 6

TDS_IN_MAX_PPM: int = 2000
TDS_OUT_MAX_PPM: int = 1000
WATER_TOTAL_MAX_L: int = 65535


@dataclass(frozen=True)
class StatusGroup1Frame:
    """Decoded CMD 0x11 frame (FLAGS, ph_power_level, fault)."""

    switch_hot: bool
    switch_cold: bool
    child_lock: bool
    wash: bool
    ph_power_level: int
    fault: int


@dataclass(frozen=True)
class TempLevelsFrame:
    """Decoded CMD 0x13 frame (4 instant-heating temperature levels in °C)."""

    levels_c: tuple[int, int, int, int]


@dataclass(frozen=True)
class TdsFrame:
    """Decoded CMD 0x14 frame (tds_in, tds_out in ppm)."""

    tds_in: int
    tds_out: int


@dataclass(frozen=True)
class VolLevelsFrame:
    """Decoded CMD 0x15 frame (4 instant-heating volume levels in mL)."""

    levels_ml: tuple[int, int, int, int]


@dataclass(frozen=True)
class FilterLifeFrame:
    """Decoded CMD 0x16 frame (4 filter remaining life percentages 0..100%)."""

    levels_pct: tuple[int, int, int, int]


@dataclass(frozen=True)
class WaterTotalFrame:
    """Decoded CMD 0x17 frame (accumulated purified water in Liters)."""

    water_total_l: int


@dataclass(frozen=True)
class WifiResetReqFrame:
    """Decoded CMD 0x21 frame (Wi-Fi reset request from Main MCU)."""

    mode: WifiResetMode


@dataclass(frozen=True)
class ControlFrame:
    """Decoded CMD 0x12 frame (ESP32 -> Main MCU control/setting command)."""

    sub_cmd: ControlSubCmd
    d1: int
    d2: int
    d3: int


@dataclass(frozen=True)
class QueryOrAckFrame:
    """Decoded CMD 0x22 frame (Query all 6 groups or ACK Wi-Fi reset)."""

    sub_cmd: QuerySubCmd


DecodedFrame = Union[
    StatusGroup1Frame,
    TempLevelsFrame,
    TdsFrame,
    VolLevelsFrame,
    FilterLifeFrame,
    WaterTotalFrame,
    WifiResetReqFrame,
    ControlFrame,
    QueryOrAckFrame,
]


def is_valid_temp_c(temp_c: int) -> bool:
    """Return True if temperature is within [40, 95] °C and divisible by 5."""
    return TEMP_MIN_C <= temp_c <= TEMP_MAX_C and (temp_c % TEMP_STEP_C == 0)


def is_valid_vol_uart(vol_uart: int) -> bool:
    """Return True if UART-scaled volume (mL / 10) is in [15, 100] and divisible by 5."""
    return 15 <= vol_uart <= 100 and (vol_uart % 5 == 0)


def is_valid_vol_ml(vol_ml: int) -> bool:
    """Return True if volume is within [150, 1000] mL and divisible by 50."""
    return VOL_MIN_ML <= vol_ml <= VOL_MAX_ML and (vol_ml % VOL_STEP_ML == 0)


def is_valid_ph_level(level: int) -> bool:
    """Return True if pH power level is in [1, 6]."""
    return PH_MIN_LEVEL <= level <= PH_MAX_LEVEL


def calc_checksum(data: bytes) -> int:
    """Calculate UART checksum = Sum(DIR..D3) & 0xFF.

    Accepts either a full 9-byte frame (sums bytes[1:7]) or the 6-byte body
    [DIR, CMD, D0, D1, D2, D3].
    """
    if len(data) == UART_FRAME_LEN:
        body = data[1:7]
    elif len(data) == 6:
        body = data
    else:
        raise ValueError(f"Expected 6 or 9 bytes for checksum, got {len(data)}")
    return sum(body) & 0xFF


def build_frame(
    direction: Direction,
    cmd: int,
    d0: int = 0,
    d1: int = 0,
    d2: int = 0,
    d3: int = 0,
) -> bytes:
    """Build a 9-byte UART frame with header 0xA0, checksum, and tail 0xAF."""
    fields = (int(direction), int(cmd), d0, d1, d2, d3)
    for val in fields:
        if not (0 <= val <= 0xFF):
            raise ValueError(f"Byte value out of range 0..255: {val}")
    chk = sum(fields) & 0xFF
    return bytes((UART_HDR_BYTE, *fields, chk, UART_TAIL_BYTE))


def validate_frame(frame: bytes, expected_dir: Direction | None = None) -> bool:
    """Verify all 4 protocol integrity conditions on a 9-byte frame."""
    if len(frame) != UART_FRAME_LEN:
        return False
    if frame[0] != UART_HDR_BYTE or frame[8] != UART_TAIL_BYTE:
        return False

    direction = frame[1]
    if expected_dir is not None and direction != int(expected_dir):
        return False

    cmd = frame[2]
    if direction == Direction.MCU_TO_ESP:
        if cmd not in VALID_MCU_TO_ESP_CMDS:
            return False
    elif direction == Direction.ESP_TO_MCU:
        if cmd not in VALID_ESP_TO_MCU_CMDS:
            return False
    else:
        return False

    return frame[7] == calc_checksum(frame)


def encode_status_group1(
    switch_hot: bool,
    switch_cold: bool,
    child_lock: bool,
    wash: bool,
    ph_power_level: int,
    fault: int,
) -> bytes:
    """Encode CMD 0x11 (Group 1: FLAGS, ph_power_level, 16-bit fault)."""
    if not is_valid_ph_level(ph_power_level):
        raise ValueError(f"Invalid pH power level {ph_power_level}; expected 1..6")
    if not (0 <= fault <= 0xFFFF):
        raise ValueError(f"Invalid 16-bit fault mask: {fault}")

    flags = 0
    if switch_hot:
        flags |= StatusFlagBit.SWITCH_HOT
    if switch_cold:
        flags |= StatusFlagBit.SWITCH_COLD
    if child_lock:
        flags |= StatusFlagBit.CHILD_LOCK
    if wash:
        flags |= StatusFlagBit.WASH

    fault_hi = (fault >> 8) & 0xFF
    fault_lo = fault & 0xFF
    return build_frame(
        Direction.MCU_TO_ESP,
        Command.STATUS_GROUP1,
        flags,
        ph_power_level,
        fault_hi,
        fault_lo,
    )


def encode_temp_levels(t1: int, t2: int, t3: int, t4: int) -> bytes:
    """Encode CMD 0x13 (Group 2: 4 instant-heating temperature levels in °C)."""
    levels = (t1, t2, t3, t4)
    for t in levels:
        if not is_valid_temp_c(t):
            raise ValueError(f"Invalid temperature level {t}°C; expected 40..95 step 5")
    return build_frame(Direction.MCU_TO_ESP, Command.TEMP_LEVELS, *levels)


def encode_tds(tds_in: int, tds_out: int) -> bytes:
    """Encode CMD 0x14 (Group 3: tds_in and tds_out in ppm, Big-Endian)."""
    if not (0 <= tds_in <= TDS_IN_MAX_PPM):
        raise ValueError(f"Invalid tds_in {tds_in}; expected 0..{TDS_IN_MAX_PPM}")
    if not (0 <= tds_out <= TDS_OUT_MAX_PPM):
        raise ValueError(f"Invalid tds_out {tds_out}; expected 0..{TDS_OUT_MAX_PPM}")
    return build_frame(
        Direction.MCU_TO_ESP,
        Command.TDS_VALUES,
        (tds_in >> 8) & 0xFF,
        tds_in & 0xFF,
        (tds_out >> 8) & 0xFF,
        tds_out & 0xFF,
    )


def encode_vol_levels(v1_ml: int, v2_ml: int, v3_ml: int, v4_ml: int) -> bytes:
    """Encode CMD 0x15 (Group 4: 4 volume levels encoded as mL // 10)."""
    scaled: list[int] = []
    for vol_ml in (v1_ml, v2_ml, v3_ml, v4_ml):
        if not is_valid_vol_ml(vol_ml):
            raise ValueError(f"Invalid volume {vol_ml} mL; expected 150..1000 step 50")
        scaled.append(vol_ml // VOL_UART_SCALE)
    return build_frame(Direction.MCU_TO_ESP, Command.VOL_LEVELS, *scaled)


def encode_filter_life(f1_pct: int, f2_pct: int, f3_pct: int, f4_pct: int) -> bytes:
    """Encode CMD 0x16 (Group 5: 4 filter life percentages 0..100%)."""
    values = (f1_pct, f2_pct, f3_pct, f4_pct)
    for pct in values:
        if not (0 <= pct <= 100):
            raise ValueError(f"Invalid filter life {pct}%; expected 0..100")
    return build_frame(Direction.MCU_TO_ESP, Command.FILTER_LIFE, *values)


def encode_water_total(water_total_l: int) -> bytes:
    """Encode CMD 0x17 (Group 6: accumulated water total in L, Big-Endian)."""
    if not (0 <= water_total_l <= WATER_TOTAL_MAX_L):
        raise ValueError(f"Invalid water_total {water_total_l}; expected 0..{WATER_TOTAL_MAX_L}")
    return build_frame(
        Direction.MCU_TO_ESP,
        Command.WATER_TOTAL,
        (water_total_l >> 8) & 0xFF,
        water_total_l & 0xFF,
        0,
        0,
    )


def encode_wifi_reset_req(mode: WifiResetMode = WifiResetMode.BLE_PAIRING) -> bytes:
    """Encode CMD 0x21 (Main MCU -> ESP32 Wi-Fi reset request)."""
    return build_frame(Direction.MCU_TO_ESP, Command.WIFI_RESET_REQ, int(mode), 0, 0, 0)


def encode_control(sub_cmd: ControlSubCmd, d1: int = 0, d2: int = 0, d3: int = 0) -> bytes:
    """Encode CMD 0x12 (ESP32 -> Main MCU control/setting command)."""
    return build_frame(Direction.ESP_TO_MCU, Command.CONTROL, int(sub_cmd), d1, d2, d3)


def encode_control_switch_hot(on: bool) -> bytes:
    """Encode CMD 0x12 D0=0x01 (switch_hot)."""
    return encode_control(ControlSubCmd.SWITCH_HOT, 1 if on else 0)


def encode_control_switch_cold(on: bool) -> bytes:
    """Encode CMD 0x12 D0=0x02 (switch_cold)."""
    return encode_control(ControlSubCmd.SWITCH_COLD, 1 if on else 0)


def encode_control_child_lock(on: bool) -> bytes:
    """Encode CMD 0x12 D0=0x03 (child_lock)."""
    return encode_control(ControlSubCmd.CHILD_LOCK, 1 if on else 0)


def encode_control_wash(on: bool) -> bytes:
    """Encode CMD 0x12 D0=0x04 (auto_clean / wash)."""
    return encode_control(ControlSubCmd.WASH, 1 if on else 0)


def encode_control_temp(level_idx: int, temp_c: int) -> bytes:
    """Encode CMD 0x12 D0=0x05 (set instant-heating temperature level 1..4)."""
    if not (1 <= level_idx <= 4):
        raise ValueError(f"Invalid temp level index {level_idx}; expected 1..4")
    if not is_valid_temp_c(temp_c):
        raise ValueError(f"Invalid temperature {temp_c}°C; expected 40..95 step 5")
    return encode_control(ControlSubCmd.TEMP_LEVEL, level_idx, temp_c)


def encode_control_ph(level: int) -> bytes:
    """Encode CMD 0x12 D0=0x06 (set pH power level 1..6)."""
    if not is_valid_ph_level(level):
        raise ValueError(f"Invalid pH level {level}; expected 1..6")
    return encode_control(ControlSubCmd.PH_POWER_LEVEL, level)


def encode_control_reset_filter(filter_idx: int) -> bytes:
    """Encode CMD 0x12 D0=0x07 (reset filter 1..4)."""
    if not (1 <= filter_idx <= 4):
        raise ValueError(f"Invalid filter index {filter_idx}; expected 1..4")
    return encode_control(ControlSubCmd.RESET_FILTER, filter_idx)


def encode_control_vol(level_idx: int, vol_ml: int) -> bytes:
    """Encode CMD 0x12 D0=0x08 (set instant-heating volume level 1..4 in mL)."""
    if not (1 <= level_idx <= 4):
        raise ValueError(f"Invalid volume level index {level_idx}; expected 1..4")
    if not is_valid_vol_ml(vol_ml):
        raise ValueError(f"Invalid volume {vol_ml} mL; expected 150..1000 step 50")
    return encode_control(ControlSubCmd.VOL_LEVEL, level_idx, vol_ml // VOL_UART_SCALE)


def encode_query_all() -> bytes:
    """Encode CMD 0x22 D0=0x00 (Query all 6 status groups)."""
    return build_frame(Direction.ESP_TO_MCU, Command.QUERY_OR_ACK, QuerySubCmd.QUERY_ALL, 0, 0, 0)


def encode_ack_wifi_reset() -> bytes:
    """Encode CMD 0x22 D0=0x21 (ACK Wi-Fi reset)."""
    return build_frame(Direction.ESP_TO_MCU, Command.QUERY_OR_ACK, QuerySubCmd.ACK_WIFI_RESET, 0, 0, 0)


def decode_frame(frame: bytes) -> DecodedFrame:
    """Decode a validated 9-byte UART frame into its typed dataclass."""
    if not validate_frame(frame):
        raise ValueError(f"Invalid 9-byte UART frame: {frame.hex(' ').upper()}")

    cmd = frame[2]
    d0, d1, d2, d3 = frame[3], frame[4], frame[5], frame[6]

    if cmd == Command.STATUS_GROUP1:
        fault = (d2 << 8) | d3
        return StatusGroup1Frame(
            switch_hot=bool(d0 & StatusFlagBit.SWITCH_HOT),
            switch_cold=bool(d0 & StatusFlagBit.SWITCH_COLD),
            child_lock=bool(d0 & StatusFlagBit.CHILD_LOCK),
            wash=bool(d0 & StatusFlagBit.WASH),
            ph_power_level=d1,
            fault=fault,
        )

    if cmd == Command.TEMP_LEVELS:
        return TempLevelsFrame(levels_c=(d0, d1, d2, d3))

    if cmd == Command.TDS_VALUES:
        return TdsFrame(tds_in=(d0 << 8) | d1, tds_out=(d2 << 8) | d3)

    if cmd == Command.VOL_LEVELS:
        return VolLevelsFrame(
            levels_ml=(
                d0 * VOL_UART_SCALE,
                d1 * VOL_UART_SCALE,
                d2 * VOL_UART_SCALE,
                d3 * VOL_UART_SCALE,
            )
        )

    if cmd == Command.FILTER_LIFE:
        return FilterLifeFrame(levels_pct=(d0, d1, d2, d3))

    if cmd == Command.WATER_TOTAL:
        return WaterTotalFrame(water_total_l=(d0 << 8) | d1)

    if cmd == Command.WIFI_RESET_REQ:
        return WifiResetReqFrame(mode=WifiResetMode(d0))

    if cmd == Command.CONTROL:
        return ControlFrame(sub_cmd=ControlSubCmd(d0), d1=d1, d2=d2, d3=d3)

    if cmd == Command.QUERY_OR_ACK:
        return QueryOrAckFrame(sub_cmd=QuerySubCmd(d0))

    raise ValueError(f"Unsupported CMD: 0x{cmd:02X}")


def format_fault_bits(fault: int) -> str:
    """Format 16-bit fault bitmap into a compact human-readable label list."""
    if fault == 0:
        return "none"
    active = [label for bit, label in FAULT_LABELS if fault & bit]
    known_mask = 0
    for bit, _ in FAULT_LABELS:
        known_mask |= bit
    unknown = fault & ~known_mask
    if unknown:
        active.append(f"reserved:0x{unknown:04X}")
    return ",".join(active)


def format_hex(frame: bytes) -> str:
    """Format bytes as uppercase space-separated hex string."""
    return " ".join(f"{b:02X}" for b in frame)


def describe_frame(frame: bytes) -> str:
    """Return a concise decoded summary of a 9-byte frame for sniffer logs."""
    try:
        decoded = decode_frame(frame)
    except ValueError as exc:
        return f"INVALID ({exc})"

    if isinstance(decoded, StatusGroup1Frame):
        return (
            f"[0x11] hot={'ON' if decoded.switch_hot else 'OFF'} "
            f"cold={'ON' if decoded.switch_cold else 'OFF'} "
            f"lock={'ON' if decoded.child_lock else 'OFF'} "
            f"wash={'ON' if decoded.wash else 'OFF'} "
            f"pH={decoded.ph_power_level} "
            f"fault=0x{decoded.fault:04X}({format_fault_bits(decoded.fault)})"
        )
    if isinstance(decoded, TempLevelsFrame):
        return f"[0x13] temp_levels={list(decoded.levels_c)} °C"
    if isinstance(decoded, TdsFrame):
        return f"[0x14] tds_in={decoded.tds_in} ppm, tds_out={decoded.tds_out} ppm"
    if isinstance(decoded, VolLevelsFrame):
        return f"[0x15] vol_levels={list(decoded.levels_ml)} mL"
    if isinstance(decoded, FilterLifeFrame):
        return (
            f"[0x16] filters(PP/RO/CTO/CBPA)="
            f"{list(decoded.levels_pct)}%"
        )
    if isinstance(decoded, WaterTotalFrame):
        return f"[0x17] water_total={decoded.water_total_l} L"
    if isinstance(decoded, WifiResetReqFrame):
        mode_str = "BLE" if decoded.mode == WifiResetMode.BLE_PAIRING else "AP"
        return f"[0x21] wifi_reset_req mode={mode_str}"
    if isinstance(decoded, ControlFrame):
        return _describe_control(decoded)
    if isinstance(decoded, QueryOrAckFrame):
        label = "QUERY_ALL" if decoded.sub_cmd == QuerySubCmd.QUERY_ALL else "ACK_WIFI_RESET"
        return f"[0x22] {label}"
    return f"[0x{frame[2]:02X}]"


def _describe_control(ctrl: ControlFrame) -> str:
    names = {
        ControlSubCmd.SWITCH_HOT: "switch_hot",
        ControlSubCmd.SWITCH_COLD: "switch_cold",
        ControlSubCmd.CHILD_LOCK: "child_lock",
        ControlSubCmd.WASH: "wash",
    }
    if ctrl.sub_cmd in names:
        return f"[0x12] {names[ctrl.sub_cmd]}={'ON' if ctrl.d1 else 'OFF'}"
    if ctrl.sub_cmd == ControlSubCmd.TEMP_LEVEL:
        return f"[0x12] set temp_level_{ctrl.d1}={ctrl.d2} °C"
    if ctrl.sub_cmd == ControlSubCmd.PH_POWER_LEVEL:
        return f"[0x12] set ph_power_level={ctrl.d1}"
    if ctrl.sub_cmd == ControlSubCmd.RESET_FILTER:
        return f"[0x12] reset_filter L{ctrl.d1}"
    if ctrl.sub_cmd == ControlSubCmd.VOL_LEVEL:
        return f"[0x12] set vol_level_{ctrl.d1}={ctrl.d2 * VOL_UART_SCALE} mL"
    return f"[0x12] sub=0x{int(ctrl.sub_cmd):02X} d1={ctrl.d1} d2={ctrl.d2} d3={ctrl.d3}"
