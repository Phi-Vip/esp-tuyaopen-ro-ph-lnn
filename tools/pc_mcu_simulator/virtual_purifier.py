"""Virtual RO Instant-Heating & Alkaline Ionizer Main MCU state machine."""

from __future__ import annotations

from dataclasses import dataclass, field
import random
import threading

from frame_codec import (
    HEATING_BLOCK_FAULT_MASK,
    WATER_TOTAL_MAX_L,
    Command,
    ControlFrame,
    ControlSubCmd,
    Direction,
    QueryOrAckFrame,
    QuerySubCmd,
    WifiResetMode,
    decode_frame,
    encode_filter_life,
    encode_status_group1,
    encode_tds,
    encode_temp_levels,
    encode_vol_levels,
    encode_water_total,
    encode_wifi_reset_req,
    is_valid_ph_level,
    is_valid_temp_c,
    is_valid_vol_uart,
    validate_frame,
)


@dataclass
class PurifierState:
    """In-memory state of the simulated Main MCU power board."""

    switch_hot: bool = False
    switch_cold: bool = False
    child_lock: bool = False
    wash: bool = False
    ph_power_level: int = 4
    fault: int = 0
    temp_levels_c: list[int] = field(default_factory=lambda: [45, 55, 75, 95])
    vol_levels_ml: list[int] = field(default_factory=lambda: [150, 250, 500, 1000])
    tds_in: int = 300
    tds_out: int = 18
    filter_life_pct: list[int] = field(default_factory=lambda: [100, 100, 100, 100])
    water_total_l: int = 0


class VirtualPurifier:
    """Simulates Main MCU 9-byte protocol behavior, Safety Override & Fault Injection."""

    def __init__(self, initial_state: PurifierState | None = None) -> None:
        self._lock = threading.RLock()
        self.state: PurifierState = initial_state if initial_state is not None else PurifierState()
        self.mute_uart: bool = False
        self.noise_generator_enabled: bool = False
        self.wifi_reset_ack_count: int = 0
        self.last_safety_override: bool = False
        self._rng = random.Random()

    def snapshot(self) -> PurifierState:
        """Return a deep copy of current purifier state."""
        with self._lock:
            return PurifierState(
                switch_hot=self.state.switch_hot,
                switch_cold=self.state.switch_cold,
                child_lock=self.state.child_lock,
                wash=self.state.wash,
                ph_power_level=self.state.ph_power_level,
                fault=self.state.fault,
                temp_levels_c=list(self.state.temp_levels_c),
                vol_levels_ml=list(self.state.vol_levels_ml),
                tds_in=self.state.tds_in,
                tds_out=self.state.tds_out,
                filter_life_pct=list(self.state.filter_life_pct),
                water_total_l=self.state.water_total_l,
            )

    def set_fault_bit(self, bit_mask: int, enabled: bool) -> None:
        """Enable or clear a fault bit in the 16-bit fault bitmap."""
        with self._lock:
            if enabled:
                self.state.fault = (self.state.fault | bit_mask) & 0xFFFF
            else:
                self.state.fault = (self.state.fault & ~bit_mask) & 0xFFFF

    def add_water_total(self, delta_l: int) -> int:
        """Increment accumulated water total with saturation at 65535 L."""
        with self._lock:
            new_val = self.state.water_total_l + delta_l
            self.state.water_total_l = max(0, min(WATER_TOTAL_MAX_L, new_val))
            return self.state.water_total_l

    def build_group1_frame(self) -> bytes:
        with self._lock:
            return encode_status_group1(
                switch_hot=self.state.switch_hot,
                switch_cold=self.state.switch_cold,
                child_lock=self.state.child_lock,
                wash=self.state.wash,
                ph_power_level=self.state.ph_power_level,
                fault=self.state.fault,
            )

    def build_group2_temp_frame(self) -> bytes:
        with self._lock:
            return encode_temp_levels(*self.state.temp_levels_c)

    def build_group3_tds_frame(self) -> bytes:
        with self._lock:
            return encode_tds(self.state.tds_in, self.state.tds_out)

    def build_group4_vol_frame(self) -> bytes:
        with self._lock:
            return encode_vol_levels(*self.state.vol_levels_ml)

    def build_group5_filter_frame(self) -> bytes:
        with self._lock:
            return encode_filter_life(*self.state.filter_life_pct)

    def build_group6_water_frame(self) -> bytes:
        with self._lock:
            return encode_water_total(self.state.water_total_l)

    def build_all_6_groups(self) -> list[bytes]:
        """Build all 6 status frames (0x11, 0x13, 0x14, 0x15, 0x16, 0x17)."""
        with self._lock:
            return [
                self.build_group1_frame(),
                self.build_group2_temp_frame(),
                self.build_group3_tds_frame(),
                self.build_group4_vol_frame(),
                self.build_group5_filter_frame(),
                self.build_group6_water_frame(),
            ]

    def build_wifi_reset_frame(self, mode: WifiResetMode = WifiResetMode.BLE_PAIRING) -> bytes:
        """Build CMD 0x21 frame to request ESP32 Wi-Fi reset."""
        return encode_wifi_reset_req(mode)

    def generate_noise_tds_frame(self) -> bytes:
        """Generate a 0x14 frame oscillating ±1..2 ppm around base TDS for deadband tests."""
        with self._lock:
            delta_in = self._rng.choice((-2, -1, 1, 2))
            delta_out = self._rng.choice((-2, -1, 1, 2))
            noisy_in = max(0, min(2000, self.state.tds_in + delta_in))
            noisy_out = max(0, min(1000, self.state.tds_out + delta_out))
            return encode_tds(noisy_in, noisy_out)

    def process_frame(self, frame: bytes) -> list[bytes]:
        """Process an incoming ESP32 -> Main MCU 9-byte frame and return responses."""
        if not validate_frame(frame, expected_dir=Direction.ESP_TO_MCU):
            return []

        with self._lock:
            if self.mute_uart:
                return []

            decoded = decode_frame(frame)
            if isinstance(decoded, QueryOrAckFrame):
                return self._handle_query_or_ack(decoded)
            if isinstance(decoded, ControlFrame):
                return self._handle_control(decoded)
            return []

    def _handle_query_or_ack(self, frame: QueryOrAckFrame) -> list[bytes]:
        if frame.sub_cmd == QuerySubCmd.QUERY_ALL:
            return self.build_all_6_groups()
        if frame.sub_cmd == QuerySubCmd.ACK_WIFI_RESET:
            self.wifi_reset_ack_count += 1
            return []
        return []

    def _handle_control(self, ctrl: ControlFrame) -> list[bytes]:
        self.last_safety_override = False
        sub = ctrl.sub_cmd

        if sub == ControlSubCmd.SWITCH_HOT:
            if ctrl.d1 == 1:
                if self.state.fault & HEATING_BLOCK_FAULT_MASK:
                    # Safety Override: deny heating ON when E0..E5 active.
                    self.state.switch_hot = False
                    self.last_safety_override = True
                else:
                    self.state.switch_hot = True
            elif ctrl.d1 == 0:
                self.state.switch_hot = False
            return [self.build_group1_frame()]

        if sub == ControlSubCmd.SWITCH_COLD:
            if ctrl.d1 in (0, 1):
                self.state.switch_cold = bool(ctrl.d1)
            return [self.build_group1_frame()]

        if sub == ControlSubCmd.CHILD_LOCK:
            if ctrl.d1 in (0, 1):
                self.state.child_lock = bool(ctrl.d1)
            return [self.build_group1_frame()]

        if sub == ControlSubCmd.WASH:
            if ctrl.d1 in (0, 1):
                self.state.wash = bool(ctrl.d1)
            return [self.build_group1_frame()]

        if sub == ControlSubCmd.TEMP_LEVEL:
            if 1 <= ctrl.d1 <= 4 and is_valid_temp_c(ctrl.d2):
                self.state.temp_levels_c[ctrl.d1 - 1] = ctrl.d2
            return [self.build_group2_temp_frame()]

        if sub == ControlSubCmd.PH_POWER_LEVEL:
            if is_valid_ph_level(ctrl.d1):
                self.state.ph_power_level = ctrl.d1
            return [self.build_group1_frame()]

        if sub == ControlSubCmd.RESET_FILTER:
            if 1 <= ctrl.d1 <= 4:
                self.state.filter_life_pct[ctrl.d1 - 1] = 100
            return [self.build_group5_filter_frame()]

        if sub == ControlSubCmd.VOL_LEVEL:
            if 1 <= ctrl.d1 <= 4 and is_valid_vol_uart(ctrl.d2):
                self.state.vol_levels_ml[ctrl.d1 - 1] = ctrl.d2 * 10
            return [self.build_group4_vol_frame()]

        return []
