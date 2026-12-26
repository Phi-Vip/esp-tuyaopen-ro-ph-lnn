"""Automated pytest suite for Phase 2 (9-Byte UART Protocol & PC Main MCU Simulator)."""

from __future__ import annotations

import ast
from pathlib import Path
import random
import sys

import pytest

SIM_DIR = Path(__file__).resolve().parents[1]
if str(SIM_DIR) not in sys.path:
    sys.path.insert(0, str(SIM_DIR))

from frame_codec import (  # noqa: E402
    Command,
    ControlFrame,
    ControlSubCmd,
    Direction,
    FaultBit,
    FilterLifeFrame,
    QueryOrAckFrame,
    QuerySubCmd,
    StatusGroup1Frame,
    TdsFrame,
    TempLevelsFrame,
    VolLevelsFrame,
    WaterTotalFrame,
    WifiResetMode,
    WifiResetReqFrame,
    calc_checksum,
    decode_frame,
    describe_frame,
    encode_ack_wifi_reset,
    encode_control_child_lock,
    encode_control_ph,
    encode_control_reset_filter,
    encode_control_switch_cold,
    encode_control_switch_hot,
    encode_control_temp,
    encode_control_vol,
    encode_control_wash,
    encode_filter_life,
    encode_query_all,
    encode_status_group1,
    encode_tds,
    encode_temp_levels,
    encode_vol_levels,
    encode_water_total,
    encode_wifi_reset_req,
    validate_frame,
)
from serial_protocol import FrameParser  # noqa: E402
from virtual_purifier import VirtualPurifier  # noqa: E402


# ---------------------------------------------------------------------------
# Headless constraint check (code-style-and-safety.md Section 4)
# ---------------------------------------------------------------------------

def test_headless_modules_do_not_import_tkinter() -> None:
    """serial_protocol.py, frame_codec.py, virtual_purifier.py must remain headless."""
    for mod_name in ("serial_protocol.py", "frame_codec.py", "virtual_purifier.py"):
        tree = ast.parse((SIM_DIR / mod_name).read_text(encoding="utf-8"))
        for node in ast.walk(tree):
            if isinstance(node, ast.Import):
                for alias in node.names:
                    assert not alias.name.startswith("tkinter"), f"{mod_name} imports tkinter"
            elif isinstance(node, ast.ImportFrom) and node.module:
                assert not node.module.startswith("tkinter"), f"{mod_name} imports tkinter"


# ---------------------------------------------------------------------------
# TC-2.1: 9-Byte Parser & Resync Robustness
# ---------------------------------------------------------------------------

def test_tc2_1_parser_valid_and_fragmented() -> None:
    """Parser must reassemble frames fragmented across arbitrary byte boundaries."""
    parser = FrameParser(expected_dir=Direction.ESP_TO_MCU)
    f1 = bytes.fromhex("A0 02 12 01 01 00 00 16 AF")
    f2 = bytes.fromhex("A0 02 22 00 00 00 00 24 AF")
    stream = f1 + f2

    collected: list[bytes] = []
    for byte in stream:
        collected.extend(parser.feed(bytes([byte])))

    assert collected == [f1, f2]
    assert parser.frames_ok == 2
    assert parser.resync_drops == 0


def test_tc2_1_parser_resync_over_noise_and_fake_header() -> None:
    """Parser must slide by 1 byte past garbage containing fake 0xA0 bytes."""
    parser = FrameParser(expected_dir=Direction.ESP_TO_MCU)
    valid = bytes.fromhex("A0 02 12 05 03 4B 00 67 AF")
    # Fake 0xA0 followed by 2 garbage bytes, immediately followed by real frame.
    noise_with_fake_hdr = bytes([0x55, 0xA0, 0x99, 0x12])
    out = parser.feed(noise_with_fake_hdr + valid + bytes([0xFF, 0x00]))

    assert out == [valid]
    assert parser.frames_ok == 1
    assert parser.resync_drops == len(noise_with_fake_hdr)


def test_tc2_1_parser_rejects_bad_checksum_tail_dir_cmd() -> None:
    """Parser rejects bad CHK, bad tail 0xAF, wrong DIR, and invalid CMD."""
    parser = FrameParser(expected_dir=Direction.ESP_TO_MCU)
    valid = bytes.fromhex("A0 02 12 01 01 00 00 16 AF")

    bad_chk = bytearray(valid)
    bad_chk[7] ^= 0x01

    bad_tail = bytearray(valid)
    bad_tail[8] = 0xFE

    wrong_dir = bytes.fromhex("A0 01 11 00 04 00 04 1A AF")

    bad_cmd = bytearray(bytes.fromhex("A0 02 99 00 00 00 00 00 AF"))
    bad_cmd[7] = calc_checksum(bytes(bad_cmd))

    out = parser.feed(bytes(bad_chk) + bytes(bad_tail) + wrong_dir + bytes(bad_cmd) + valid)
    assert out == [valid]
    assert parser.frames_ok == 1


# ---------------------------------------------------------------------------
# TC-2.2: All 13 Golden Test Vectors (14 Hex Sequences) Bit-by-Bit
# ---------------------------------------------------------------------------

def test_tc2_2_all_13_golden_test_vectors() -> None:
    """Encode and decode must match all 13 Golden Test Vectors in Spec Section 6."""
    # Vector 1: switch_hot = ON
    v1 = encode_control_switch_hot(True)
    assert v1 == bytes.fromhex("A0 02 12 01 01 00 00 16 AF")
    assert decode_frame(v1) == ControlFrame(ControlSubCmd.SWITCH_HOT, 1, 0, 0)

    # Vector 2: temp_level_3 = 75°C
    v2 = encode_control_temp(3, 75)
    assert v2 == bytes.fromhex("A0 02 12 05 03 4B 00 67 AF")
    assert decode_frame(v2) == ControlFrame(ControlSubCmd.TEMP_LEVEL, 3, 75, 0)

    # Vector 3: vol_level_2 = 250 mL (25 * 10 mL)
    v3 = encode_control_vol(2, 250)
    assert v3 == bytes.fromhex("A0 02 12 08 02 19 00 37 AF")
    assert decode_frame(v3) == ControlFrame(ControlSubCmd.VOL_LEVEL, 2, 25, 0)

    # Vector 4: ph_power_level = 5
    v4 = encode_control_ph(5)
    assert v4 == bytes.fromhex("A0 02 12 06 05 00 00 1F AF")
    assert decode_frame(v4) == ControlFrame(ControlSubCmd.PH_POWER_LEVEL, 5, 0, 0)

    # Vector 5: reset filter 2 (RO)
    v5 = encode_control_reset_filter(2)
    assert v5 == bytes.fromhex("A0 02 12 07 02 00 00 1D AF")
    assert decode_frame(v5) == ControlFrame(ControlSubCmd.RESET_FILTER, 2, 0, 0)

    # Vector 6: Query All 6 groups
    v6 = encode_query_all()
    assert v6 == bytes.fromhex("A0 02 22 00 00 00 00 24 AF")
    assert decode_frame(v6) == QueryOrAckFrame(QuerySubCmd.QUERY_ALL)

    # Vector 7: Safety Override status (FLAGS=0x00, pH=4, fault=0x0004 E2)
    v7 = encode_status_group1(False, False, False, False, 4, FaultBit.E2_LOW_FLOW)
    assert v7 == bytes.fromhex("A0 01 11 00 04 00 04 1A AF")
    assert decode_frame(v7) == StatusGroup1Frame(False, False, False, False, 4, 0x0004)

    # Vector 8: 4 temp levels [45, 55, 75, 95]
    v8 = encode_temp_levels(45, 55, 75, 95)
    assert v8 == bytes.fromhex("A0 01 13 2D 37 4B 5F 22 AF")
    assert decode_frame(v8) == TempLevelsFrame((45, 55, 75, 95))

    # Vector 9: tds_in=300, tds_out=18
    v9 = encode_tds(300, 18)
    assert v9 == bytes.fromhex("A0 01 14 01 2C 00 12 54 AF")
    assert decode_frame(v9) == TdsFrame(300, 18)

    # Vector 10: 4 vol levels [150, 250, 500, 1000]
    v10 = encode_vol_levels(150, 250, 500, 1000)
    assert v10 == bytes.fromhex("A0 01 15 0F 19 32 64 D4 AF")
    assert decode_frame(v10) == VolLevelsFrame((150, 250, 500, 1000))

    # Vector 11: 4 filter levels [90, 100, 85, 70]
    v11 = encode_filter_life(90, 100, 85, 70)
    assert v11 == bytes.fromhex("A0 01 16 5A 64 55 46 70 AF")
    assert decode_frame(v11) == FilterLifeFrame((90, 100, 85, 70))

    # Vector 12: water_total = 125 L
    v12 = encode_water_total(125)
    assert v12 == bytes.fromhex("A0 01 17 00 7D 00 00 95 AF")
    assert decode_frame(v12) == WaterTotalFrame(125)

    # Vector 13: Reset Wi-Fi BLE & ACK
    v13_mcu = encode_wifi_reset_req(WifiResetMode.BLE_PAIRING)
    v13_esp = encode_ack_wifi_reset()
    assert v13_mcu == bytes.fromhex("A0 01 21 00 00 00 00 22 AF")
    assert v13_esp == bytes.fromhex("A0 02 22 21 00 00 00 45 AF")
    assert decode_frame(v13_mcu) == WifiResetReqFrame(WifiResetMode.BLE_PAIRING)
    assert decode_frame(v13_esp) == QueryOrAckFrame(QuerySubCmd.ACK_WIFI_RESET)


def test_codec_switch_and_describe_helpers() -> None:
    """Verify remaining control helpers and human-readable sniffer formatting."""
    for frame in (
        encode_control_switch_cold(True),
        encode_control_child_lock(True),
        encode_control_wash(True),
    ):
        assert validate_frame(frame, Direction.ESP_TO_MCU)
        assert "[0x12]" in describe_frame(frame)


# ---------------------------------------------------------------------------
# TC-2.3: VirtualPurifier, Safety Override, Validation & Fault Injection
# ---------------------------------------------------------------------------

def test_tc2_3_query_all_returns_6_groups_and_no_heartbeat() -> None:
    """0x22 D0=0x00 must return exactly 6 frames: 0x11, 0x13, 0x14, 0x15, 0x16, 0x17."""
    sim = VirtualPurifier()
    responses = sim.process_frame(encode_query_all())
    assert len(responses) == 6
    assert [r[2] for r in responses] == [
        Command.STATUS_GROUP1,
        Command.TEMP_LEVELS,
        Command.TDS_VALUES,
        Command.VOL_LEVELS,
        Command.FILTER_LIFE,
        Command.WATER_TOTAL,
    ]
    assert sim.state.ph_power_level == 4
    assert sim.state.temp_levels_c == [45, 55, 75, 95]
    assert sim.state.vol_levels_ml == [150, 250, 500, 1000]


@pytest.mark.parametrize(
    "fault_bit",
    [
        FaultBit.E0_BOARD_COMM,
        FaultBit.E1_WATER_OVERFLOW,
        FaultBit.E2_LOW_FLOW,
        FaultBit.E3_TEMP_SENSOR,
        FaultBit.E4_NO_HEATING,
        FaultBit.E5_OVERHEAT_STEAM,
    ],
)
def test_tc2_3_safety_override_blocks_heating_for_e0_to_e5(fault_bit: FaultBit) -> None:
    """Fault bits E0..E5 must reject switch_hot=ON and immediately return 0x11."""
    sim = VirtualPurifier()
    sim.set_fault_bit(int(fault_bit), True)

    rsp = sim.process_frame(bytes.fromhex("A0 02 12 01 01 00 00 16 AF"))
    assert len(rsp) == 1
    assert sim.last_safety_override is True
    assert sim.state.switch_hot is False

    decoded = decode_frame(rsp[0])
    assert isinstance(decoded, StatusGroup1Frame)
    assert decoded.switch_hot is False
    assert decoded.fault == int(fault_bit)

    if fault_bit == FaultBit.E2_LOW_FLOW:
        assert rsp[0] == bytes.fromhex("A0 01 11 00 04 00 04 1A AF")


def test_tc2_3_parameter_validation_and_updates() -> None:
    """Invalid temp/vol/pH must be rejected preserving old values; valid values update."""
    sim = VirtualPurifier()

    # Invalid temperature step (43°C) -> rejected, returns old 0x13
    bad_temp = bytes.fromhex("A0 02 12 05 01 2B 00 45 AF")
    assert validate_frame(bad_temp, Direction.ESP_TO_MCU)
    rsp_temp = sim.process_frame(bad_temp)
    assert len(rsp_temp) == 1
    assert decode_frame(rsp_temp[0]) == TempLevelsFrame((45, 55, 75, 95))

    # Valid volume level 2 = 250 mL -> accepted, returns updated 0x15
    rsp_vol = sim.process_frame(encode_control_vol(2, 250))
    assert len(rsp_vol) == 1
    assert decode_frame(rsp_vol[0]) == VolLevelsFrame((150, 250, 500, 1000))

    # Invalid volume step (230 mL -> 23) -> rejected
    bad_vol = bytes.fromhex("A0 02 12 08 01 17 00 34 AF")
    assert validate_frame(bad_vol, Direction.ESP_TO_MCU)
    rsp_bad_vol = sim.process_frame(bad_vol)
    assert decode_frame(rsp_bad_vol[0]) == VolLevelsFrame((150, 250, 500, 1000))

    # Valid pH = 5 -> accepted; invalid pH = 7 -> rejected
    rsp_ph = sim.process_frame(encode_control_ph(5))
    assert decode_frame(rsp_ph[0]).ph_power_level == 5  # type: ignore[union-attr]
    bad_ph = bytes.fromhex("A0 02 12 06 07 00 00 21 AF")
    assert validate_frame(bad_ph, Direction.ESP_TO_MCU)
    rsp_bad_ph = sim.process_frame(bad_ph)
    assert decode_frame(rsp_bad_ph[0]).ph_power_level == 5  # type: ignore[union-attr]

    # Filter reset L2 (RO)
    sim.state.filter_life_pct = [90, 12, 85, 70]
    rsp_flt = sim.process_frame(encode_control_reset_filter(2))
    assert decode_frame(rsp_flt[0]) == FilterLifeFrame((90, 100, 85, 70))

    # Water total saturation at 65535 (no wrap-around)
    sim.state.water_total_l = 65530
    assert sim.add_water_total(20) == 65535


def test_tc2_3_fault_injection_noise_and_mute() -> None:
    """Noise generator oscillates ±1..2 ppm; Mute UART suppresses all replies."""
    sim = VirtualPurifier()
    base_in, base_out = sim.state.tds_in, sim.state.tds_out
    for _ in range(50):
        frame = sim.generate_noise_tds_frame()
        decoded = decode_frame(frame)
        assert isinstance(decoded, TdsFrame)
        assert 1 <= abs(decoded.tds_in - base_in) <= 2
        assert 1 <= abs(decoded.tds_out - base_out) <= 2

    sim.mute_uart = True
    assert sim.process_frame(encode_query_all()) == []
    assert sim.process_frame(encode_control_switch_cold(True)) == []
    assert sim.state.switch_cold is False

    sim.mute_uart = False
    rsp = sim.process_frame(encode_ack_wifi_reset())
    assert rsp == []
    assert sim.wifi_reset_ack_count == 1


# ---------------------------------------------------------------------------
# TC-2.4: 100-Frame Loopback Integrity
# ---------------------------------------------------------------------------

def test_tc2_4_loopback_100_frames_integrity() -> None:
    """Loopback 100 mixed 9-byte frames across chunked stream must yield 100/100 intact."""
    sim = VirtualPurifier()
    base_frames = sim.build_all_6_groups() + [
        encode_control_switch_hot(True),
        encode_control_temp(1, 50),
        encode_control_vol(3, 500),
        encode_query_all(),
    ]
    tx_frames = [base_frames[i % len(base_frames)] for i in range(100)]
    raw_stream = b"".join(tx_frames)

    parser = FrameParser(expected_dir=None)
    rng = random.Random(42)
    rx_frames: list[bytes] = []
    idx = 0
    while idx < len(raw_stream):
        step = rng.randint(1, 7)
        rx_frames.extend(parser.feed(raw_stream[idx : idx + step]))
        idx += step

    assert len(rx_frames) == 100
    assert rx_frames == tx_frames
    assert parser.frames_ok == 100
    assert parser.resync_drops == 0


def test_inject_noise_and_split_frame_resync() -> None:
    """Chuỗi nhiễu 0xA0 giả kèm gói 0x14 cắt đôi phải được Parser lọc sạch và khôi phục đúng 1 khung."""
    noise = bytes.fromhex("FF 00 A0 55 11 A0 01 11 00 04 00 00 FF 5A A0 02 12 FF")
    tds_frame = encode_tds(888, 18)

    parser = FrameParser(expected_dir=Direction.MCU_TO_ESP)
    assert parser.feed(noise) == []
    assert parser.feed(tds_frame[:4]) == []
    recovered = parser.feed(tds_frame[4:])
    assert recovered == [tds_frame]
    assert parser.frames_ok == 1
    assert parser.resync_drops > 0
