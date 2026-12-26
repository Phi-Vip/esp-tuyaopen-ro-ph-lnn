"""Tkinter GUI & 9-Byte Packet Sniffer for PC Main MCU Simulator."""

from __future__ import annotations

import csv
from dataclasses import dataclass
from datetime import datetime
import queue
import sys
import threading
import time
import tkinter as tk
from tkinter import filedialog, messagebox, ttk
from typing import Any

from frame_codec import (
    Direction,
    FaultBit,
    WifiResetMode,
    describe_frame,
    format_hex,
    is_valid_ph_level,
    is_valid_temp_c,
    is_valid_vol_ml,
)
from serial_protocol import FrameParser, SerialTransport, list_serial_ports
from virtual_purifier import VirtualPurifier


@dataclass(frozen=True)
class PacketLogEntry:
    """Single RX/TX packet entry for Packet Sniffer display and CSV/LOG export."""

    timestamp: str
    direction_label: str
    hex_str: str
    summary: str


class SimulatorApp:
    """Main Tkinter application for PC Main MCU Simulator."""

    _POLL_INTERVAL_MS = 40
    _NOISE_INTERVAL_MS = 1000
    _QUERY_SPACING_S = 0.05

    def __init__(self, root: tk.Tk) -> None:
        self.root = root
        self.root.title("PC Main MCU Simulator — RO Smart Tuya (UART 9-Byte)")
        self.root.geometry("1220x780")

        self.purifier = VirtualPurifier()
        self._ui_queue: queue.Queue[tuple[str, Any]] = queue.Queue()
        self._tx_pace_lock = threading.Lock()
        self._packet_logs: list[PacketLogEntry] = []
        self._loopback_lock = threading.Lock()
        self._loopback_active = False
        self._loopback_rx: list[bytes] = []

        self.transport = SerialTransport(
            expected_dir=Direction.ESP_TO_MCU,
            on_frame=self._on_serial_frame,
            on_error=self._on_serial_error,
        )

        self._init_tk_vars()
        self._build_ui()
        self._refresh_ports()
        self._sync_vars_from_state()

        self.root.protocol("WM_DELETE_WINDOW", self._on_close)
        self.root.after(self._POLL_INTERVAL_MS, self._poll_ui_queue)
        self.root.after(self._NOISE_INTERVAL_MS, self._noise_timer_tick)

    def _init_tk_vars(self) -> None:
        self.port_var = tk.StringVar(value="")
        self.status_var = tk.StringVar(value="Disconnected")
        self.stats_var = tk.StringVar(value="RX OK: 0 | Resync drops: 0")

        self.hot_var = tk.BooleanVar(value=False)
        self.cold_var = tk.BooleanVar(value=False)
        self.lock_var = tk.BooleanVar(value=False)
        self.wash_var = tk.BooleanVar(value=False)
        self.ph_var = tk.IntVar(value=4)

        self.temp_vars = [tk.IntVar(value=v) for v in (45, 55, 75, 95)]
        self.vol_vars = [tk.IntVar(value=v) for v in (150, 250, 500, 1000)]
        self.tds_in_var = tk.IntVar(value=300)
        self.tds_out_var = tk.IntVar(value=18)
        self.water_total_var = tk.IntVar(value=0)
        self.filter_vars = [tk.IntVar(value=100) for _ in range(4)]

        self.fault_vars: dict[int, tk.BooleanVar] = {
            int(FaultBit.E0_BOARD_COMM): tk.BooleanVar(value=False),
            int(FaultBit.E1_WATER_OVERFLOW): tk.BooleanVar(value=False),
            int(FaultBit.E2_LOW_FLOW): tk.BooleanVar(value=False),
            int(FaultBit.E3_TEMP_SENSOR): tk.BooleanVar(value=False),
            int(FaultBit.E4_NO_HEATING): tk.BooleanVar(value=False),
            int(FaultBit.E5_OVERHEAT_STEAM): tk.BooleanVar(value=False),
            int(FaultBit.E6_ELECTRO_SHORT): tk.BooleanVar(value=False),
            int(FaultBit.E7_ELECTRO_OPEN): tk.BooleanVar(value=False),
            int(FaultBit.MCU_COMM_LOST): tk.BooleanVar(value=False),
        }
        self.noise_var = tk.BooleanVar(value=False)
        self.mute_var = tk.BooleanVar(value=False)

    def _build_ui(self) -> None:
        top = ttk.Frame(self.root, padding=8)
        top.pack(fill=tk.X)

        ttk.Label(top, text="COM Port:").pack(side=tk.LEFT)
        self.port_combo = ttk.Combobox(top, textvariable=self.port_var, width=14, state="readonly")
        self.port_combo.pack(side=tk.LEFT, padx=4)
        ttk.Button(top, text="Refresh", command=self._refresh_ports).pack(side=tk.LEFT, padx=2)
        self.connect_btn = ttk.Button(top, text="Connect (115200)", command=self._toggle_connect)
        self.connect_btn.pack(side=tk.LEFT, padx=4)
        ttk.Button(top, text="Loopback Test (100 Frames)", command=self._run_loopback_test).pack(side=tk.LEFT, padx=4)
        ttk.Button(top, text="Send All 6 Groups", command=self._send_all_groups).pack(side=tk.LEFT, padx=4)

        ttk.Label(top, textvariable=self.status_var, foreground="#0a6").pack(side=tk.RIGHT, padx=6)
        ttk.Label(top, textvariable=self.stats_var).pack(side=tk.RIGHT, padx=10)

        paned = ttk.PanedWindow(self.root, orient=tk.HORIZONTAL)
        paned.pack(fill=tk.BOTH, expand=True, padx=8, pady=(0, 8))

        left = ttk.Frame(paned, padding=4)
        right = ttk.Frame(paned, padding=4)
        paned.add(left, weight=2)
        paned.add(right, weight=3)

        self._build_controls_panel(left)
        self._build_sniffer_panel(right)

    def _build_controls_panel(self, parent: ttk.Frame) -> None:
        # Group 1: Switches & pH
        g1 = ttk.LabelFrame(parent, text="Group 1 (0x11): Switches & pH Level", padding=6)
        g1.pack(fill=tk.X, pady=3)
        ttk.Checkbutton(g1, text="Hot (DP101)", variable=self.hot_var).grid(row=0, column=0, sticky=tk.W)
        ttk.Checkbutton(g1, text="Cold (DP21)", variable=self.cold_var).grid(row=0, column=1, sticky=tk.W)
        ttk.Checkbutton(g1, text="Child Lock (DP15)", variable=self.lock_var).grid(row=0, column=2, sticky=tk.W)
        ttk.Checkbutton(g1, text="Wash (DP30)", variable=self.wash_var).grid(row=0, column=3, sticky=tk.W)

        ttk.Label(g1, text="pH Level (1..6):").grid(row=1, column=0, sticky=tk.W, pady=(4, 0))
        ttk.Spinbox(g1, from_=1, to=6, textvariable=self.ph_var, width=5).grid(row=1, column=1, sticky=tk.W, pady=(4, 0))
        ttk.Button(g1, text="Apply & Send 0x11", command=self._apply_and_send_g1).grid(
            row=1, column=2, columnspan=2, sticky=tk.E, pady=(4, 0)
        )

        # Group 2 & 4: 4 Temp Levels & 4 Vol Levels
        g24 = ttk.LabelFrame(parent, text="Group 2 (0x13) & Group 4 (0x15): Instant Heating", padding=6)
        g24.pack(fill=tk.X, pady=3)
        ttk.Label(g24, text="Temp C1..C4 (40-95, step 5):").grid(row=0, column=0, columnspan=4, sticky=tk.W)
        for idx, var in enumerate(self.temp_vars):
            ttk.Spinbox(g24, from_=40, to=95, increment=5, textvariable=var, width=6).grid(row=1, column=idx, padx=2)
        ttk.Button(g24, text="Send 0x13", command=self._apply_and_send_g2).grid(row=1, column=4, padx=4)

        ttk.Label(g24, text="Vol C1..C4 mL (150-1000, step 50):").grid(row=2, column=0, columnspan=4, sticky=tk.W, pady=(4, 0))
        for idx, var in enumerate(self.vol_vars):
            ttk.Spinbox(g24, from_=150, to=1000, increment=50, textvariable=var, width=6).grid(row=3, column=idx, padx=2)
        ttk.Button(g24, text="Send 0x15", command=self._apply_and_send_g4).grid(row=3, column=4, padx=4)

        # Group 3 & 6: TDS & Water Total
        g36 = ttk.LabelFrame(parent, text="Group 3 (0x14) TDS & Group 6 (0x17) Water Total", padding=6)
        g36.pack(fill=tk.X, pady=3)
        ttk.Label(g36, text="TDS In (0-2000):").grid(row=0, column=0, sticky=tk.W)
        ttk.Scale(g36, from_=0, to=2000, variable=self.tds_in_var, orient=tk.HORIZONTAL,
                  command=lambda v: self.tds_in_var.set(int(float(v)))).grid(row=0, column=1, sticky=tk.EW, padx=4)
        ttk.Spinbox(g36, from_=0, to=2000, textvariable=self.tds_in_var, width=6).grid(row=0, column=2)

        ttk.Label(g36, text="TDS Out (0-1000):").grid(row=1, column=0, sticky=tk.W)
        ttk.Scale(g36, from_=0, to=1000, variable=self.tds_out_var, orient=tk.HORIZONTAL,
                  command=lambda v: self.tds_out_var.set(int(float(v)))).grid(row=1, column=1, sticky=tk.EW, padx=4)
        ttk.Spinbox(g36, from_=0, to=1000, textvariable=self.tds_out_var, width=6).grid(row=1, column=2)
        ttk.Button(g36, text="Send 0x14", command=self._apply_and_send_g3).grid(row=0, column=3, rowspan=2, padx=4)

        ttk.Label(g36, text="Water Total (L):").grid(row=2, column=0, sticky=tk.W, pady=(4, 0))
        ttk.Spinbox(g36, from_=0, to=65535, textvariable=self.water_total_var, width=8).grid(row=2, column=1, sticky=tk.W, padx=4, pady=(4, 0))
        ttk.Button(g36, text="Send 0x17", command=self._apply_and_send_g6).grid(row=2, column=3, padx=4, pady=(4, 0))
        g36.columnconfigure(1, weight=1)

        # Group 5: Filter Life
        g5 = ttk.LabelFrame(parent, text="Group 5 (0x16): 4 Filter Layers (0-100%)", padding=6)
        g5.pack(fill=tk.X, pady=3)
        labels = ("L1 PP (DP3)", "L2 RO (DP5)", "L3 CTO (DP4)", "L4 CBPA (DP6)")
        for idx, name in enumerate(labels):
            ttk.Label(g5, text=name).grid(row=0, column=idx, padx=2)
            ttk.Spinbox(g5, from_=0, to=100, textvariable=self.filter_vars[idx], width=6).grid(row=1, column=idx, padx=2)
        ttk.Button(g5, text="Send 0x16", command=self._apply_and_send_g5).grid(row=1, column=4, padx=4)

        # Fault Injection & Active Commands
        gf = ttk.LabelFrame(parent, text="Fault Injection & Main MCU Triggers", padding=6)
        gf.pack(fill=tk.BOTH, expand=True, pady=3)

        fault_names = (
            (FaultBit.E0_BOARD_COMM, "B0: E0 Comm"),
            (FaultBit.E1_WATER_OVERFLOW, "B1: E1 Overflow"),
            (FaultBit.E2_LOW_FLOW, "B2: E2 Low Flow"),
            (FaultBit.E3_TEMP_SENSOR, "B3: E3 Temp"),
            (FaultBit.E4_NO_HEATING, "B4: E4 No Heat"),
            (FaultBit.E5_OVERHEAT_STEAM, "B5: E5 Overheat"),
            (FaultBit.E6_ELECTRO_SHORT, "B6: E6 Short"),
            (FaultBit.E7_ELECTRO_OPEN, "B7: E7 Open"),
            (FaultBit.MCU_COMM_LOST, "B8: Comm Lost"),
        )
        for idx, (bit, label) in enumerate(fault_names):
            ttk.Checkbutton(
                gf,
                text=label,
                variable=self.fault_vars[int(bit)],
                command=self._on_fault_toggled,
            ).grid(row=idx // 3, column=idx % 3, sticky=tk.W, padx=2)

        ttk.Checkbutton(gf, text="Noise Generator (0x14 ±1-2 ppm / 1s)", variable=self.noise_var,
                        command=self._on_noise_toggled).grid(row=3, column=0, columnspan=2, sticky=tk.W, pady=(6, 0))
        ttk.Checkbutton(gf, text="Mute UART (No Reply)", variable=self.mute_var,
                        command=self._on_mute_toggled).grid(row=3, column=2, sticky=tk.W, pady=(6, 0))

        btn_row = ttk.Frame(gf)
        btn_row.grid(row=4, column=0, columnspan=3, sticky=tk.EW, pady=(6, 0))
        ttk.Button(btn_row, text="Send Reset Wi-Fi BLE (0x21)",
                   command=lambda: self._send_wifi_reset(WifiResetMode.BLE_PAIRING)).pack(side=tk.LEFT, padx=2)
        ttk.Button(btn_row, text="Send Reset Wi-Fi AP (0x21)",
                   command=lambda: self._send_wifi_reset(WifiResetMode.AP_MODE)).pack(side=tk.LEFT, padx=2)

        btn_row2 = ttk.Frame(gf)
        btn_row2.grid(row=5, column=0, columnspan=3, sticky=tk.EW, pady=(4, 0))
        ttk.Button(btn_row2, text="Inject UART Noise (0xA0 + Split 0x14)",
                   command=self._inject_uart_noise).pack(side=tk.LEFT, padx=2)

    def _build_sniffer_panel(self, parent: ttk.Frame) -> None:
        hdr = ttk.Frame(parent)
        hdr.pack(fill=tk.X, pady=(0, 4))
        ttk.Label(hdr, text="9-Byte Packet Sniffer (Hex + Decoded)", font=("Segoe UI", 10, "bold")).pack(side=tk.LEFT)
        ttk.Button(hdr, text="Export .LOG", command=self._export_log).pack(side=tk.RIGHT, padx=2)
        ttk.Button(hdr, text="Export .CSV", command=self._export_csv).pack(side=tk.RIGHT, padx=2)
        ttk.Button(hdr, text="Clear", command=self._clear_sniffer).pack(side=tk.RIGHT, padx=2)

        cols = ("time", "dir", "hex", "decoded")
        self.sniffer = ttk.Treeview(parent, columns=cols, show="headings", height=28)
        self.sniffer.heading("time", text="Timestamp")
        self.sniffer.heading("dir", text="Dir")
        self.sniffer.heading("hex", text="9-Byte Hex")
        self.sniffer.heading("decoded", text="Decoded Summary")
        self.sniffer.column("time", width=95, stretch=False)
        self.sniffer.column("dir", width=48, stretch=False, anchor=tk.CENTER)
        self.sniffer.column("hex", width=215, stretch=False)
        self.sniffer.column("decoded", width=360, stretch=True)

        scroll = ttk.Scrollbar(parent, orient=tk.VERTICAL, command=self.sniffer.yview)
        self.sniffer.configure(yscrollcommand=scroll.set)
        self.sniffer.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        scroll.pack(side=tk.RIGHT, fill=tk.Y)

    def _refresh_ports(self) -> None:
        ports = list_serial_ports()
        self.port_combo["values"] = ports
        if ports and self.port_var.get() not in ports:
            self.port_var.set(ports[0])
        elif not ports:
            self.port_var.set("")

    def _toggle_connect(self) -> None:
        if self.transport.is_open:
            self.transport.close()
            self.connect_btn.config(text="Connect (115200)")
            self.status_var.set("Disconnected")
            return

        port = self.port_var.get()
        if not port:
            messagebox.showwarning("No COM Port", "Please select an available COM port first.")
            return
        try:
            self.transport.open(port, baudrate=115200)
            self.connect_btn.config(text="Disconnect")
            self.status_var.set(f"Connected: {port}")
        except Exception as exc:
            messagebox.showerror("Serial Open Failed", str(exc))

    def _on_serial_frame(self, frame: bytes) -> None:
        with self._loopback_lock:
            if self._loopback_active:
                self._loopback_rx.append(frame)
                return

        self._ui_queue.put(("rx_frame", frame))
        responses = self.purifier.process_frame(frame)
        if responses:
            threading.Thread(
                target=self._send_responses_paced,
                args=(responses,),
                daemon=True,
            ).start()
        self._ui_queue.put(("sync_state", None))

    def _send_responses_paced(self, frames: list[bytes]) -> None:
        with self._tx_pace_lock:
            for idx, rsp in enumerate(frames):
                if idx > 0 and len(frames) > 1:
                    time.sleep(self._QUERY_SPACING_S)
                self._send_tx_frame(rsp)

    def _on_serial_error(self, message: str) -> None:
        self._ui_queue.put(("serial_error", message))

    def _send_tx_frame(self, frame: bytes) -> None:
        if not self.transport.is_open:
            self._ui_queue.put(("tx_preview", frame))
            return
        try:
            self.transport.send_frame(frame)
            self._ui_queue.put(("tx_frame", frame))
        except Exception as exc:
            self._ui_queue.put(("serial_error", str(exc)))

    def _poll_ui_queue(self) -> None:
        while True:
            try:
                kind, payload = self._ui_queue.get_nowait()
            except queue.Empty:
                break

            if kind == "rx_frame":
                self._log_packet("RX", payload)
            elif kind == "tx_frame":
                self._log_packet("TX", payload)
            elif kind == "tx_preview":
                self._log_packet("TX*", payload)
            elif kind == "raw_noise":
                self._log_entry("TX!", format_hex(payload), "Injected UART noise (garbage + fake 0xA0)")
            elif kind == "sync_state":
                self._sync_vars_from_state()
            elif kind == "serial_error":
                self.status_var.set(f"Error: {payload}")
                self.connect_btn.config(text="Connect (115200)")
                self.transport.close()
            elif kind == "loopback_done":
                ok_cnt, total_cnt, err_msg = payload
                if err_msg:
                    messagebox.showerror("Loopback Test", err_msg)
                else:
                    messagebox.showinfo("Loopback Test", f"Loopback result: {ok_cnt}/{total_cnt} frames OK!")

        self.stats_var.set(
            f"RX OK: {self.transport.parser.frames_ok} | Resync drops: {self.transport.parser.resync_drops}"
        )
        self.root.after(self._POLL_INTERVAL_MS, self._poll_ui_queue)

    def _noise_timer_tick(self) -> None:
        if self.purifier.noise_generator_enabled and not self.purifier.mute_uart:
            frame = self.purifier.generate_noise_tds_frame()
            self._send_tx_frame(frame)
        self.root.after(self._NOISE_INTERVAL_MS, self._noise_timer_tick)

    def _sync_vars_from_state(self) -> None:
        snap = self.purifier.snapshot()
        self.hot_var.set(snap.switch_hot)
        self.cold_var.set(snap.switch_cold)
        self.lock_var.set(snap.child_lock)
        self.wash_var.set(snap.wash)
        self.ph_var.set(snap.ph_power_level)
        for idx, var in enumerate(self.temp_vars):
            var.set(snap.temp_levels_c[idx])
        for idx, var in enumerate(self.vol_vars):
            var.set(snap.vol_levels_ml[idx])
        self.tds_in_var.set(snap.tds_in)
        self.tds_out_var.set(snap.tds_out)
        self.water_total_var.set(snap.water_total_l)
        for idx, var in enumerate(self.filter_vars):
            var.set(snap.filter_life_pct[idx])
        for bit, var in self.fault_vars.items():
            var.set(bool(snap.fault & bit))

    def _apply_and_send_g1(self) -> None:
        ph = self.ph_var.get()
        if not is_valid_ph_level(ph):
            messagebox.showwarning("Invalid pH", "pH level must be 1..6")
            return
        with self.purifier._lock:
            self.purifier.state.switch_hot = self.hot_var.get()
            self.purifier.state.switch_cold = self.cold_var.get()
            self.purifier.state.child_lock = self.lock_var.get()
            self.purifier.state.wash = self.wash_var.get()
            self.purifier.state.ph_power_level = ph
        self._send_tx_frame(self.purifier.build_group1_frame())

    def _apply_and_send_g2(self) -> None:
        temps = [v.get() for v in self.temp_vars]
        for t in temps:
            if not is_valid_temp_c(t):
                messagebox.showwarning("Invalid Temp", f"Temp {t}°C invalid; expected 40..95 step 5")
                return
        with self.purifier._lock:
            self.purifier.state.temp_levels_c = temps
        self._send_tx_frame(self.purifier.build_group2_temp_frame())

    def _apply_and_send_g3(self) -> None:
        tds_in = max(0, min(2000, self.tds_in_var.get()))
        tds_out = max(0, min(1000, self.tds_out_var.get()))
        with self.purifier._lock:
            self.purifier.state.tds_in = tds_in
            self.purifier.state.tds_out = tds_out
        self._send_tx_frame(self.purifier.build_group3_tds_frame())

    def _apply_and_send_g4(self) -> None:
        vols = [v.get() for v in self.vol_vars]
        for vol in vols:
            if not is_valid_vol_ml(vol):
                messagebox.showwarning("Invalid Volume", f"Volume {vol} mL invalid; expected 150..1000 step 50")
                return
        with self.purifier._lock:
            self.purifier.state.vol_levels_ml = vols
        self._send_tx_frame(self.purifier.build_group4_vol_frame())

    def _apply_and_send_g5(self) -> None:
        filters = [max(0, min(100, v.get())) for v in self.filter_vars]
        with self.purifier._lock:
            self.purifier.state.filter_life_pct = filters
        self._send_tx_frame(self.purifier.build_group5_filter_frame())

    def _apply_and_send_g6(self) -> None:
        total = max(0, min(65535, self.water_total_var.get()))
        with self.purifier._lock:
            self.purifier.state.water_total_l = total
        self._send_tx_frame(self.purifier.build_group6_water_frame())

    def _on_fault_toggled(self) -> None:
        for bit, var in self.fault_vars.items():
            self.purifier.set_fault_bit(bit, var.get())
        self._send_tx_frame(self.purifier.build_group1_frame())

    def _on_noise_toggled(self) -> None:
        self.purifier.noise_generator_enabled = self.noise_var.get()

    def _on_mute_toggled(self) -> None:
        self.purifier.mute_uart = self.mute_var.get()

    def _send_wifi_reset(self, mode: WifiResetMode) -> None:
        self._send_tx_frame(self.purifier.build_wifi_reset_frame(mode))

    def _inject_uart_noise(self) -> None:
        """Bơm chuỗi byte rác kèm 0xA0 giả và 1 gói 0x14 thật bị xé đôi để kiểm thử resync Parser trên mạch."""
        if not self.transport.is_open:
            messagebox.showwarning("Inject UART Noise", "Connect a COM port first.")
            return

        # Chuỗi nhiễu chứa 0xA0 giả, sai đuôi 0xAF và sai checksum để ép Parser trượt cửa sổ tìm lại đồng bộ
        noise_bytes = bytes.fromhex("FF 00 A0 55 11 A0 01 11 00 04 00 00 FF 5A A0 02 12 FF")
        valid_frame = self.purifier.build_group3_tds_frame()

        def worker() -> None:
            try:
                # Khóa pace TX và đẩy log qua _ui_queue để không chạm trực tiếp widget Tkinter từ worker thread
                with self._tx_pace_lock:
                    self.transport.send_raw(noise_bytes)
                    self._ui_queue.put(("raw_noise", noise_bytes))
                    time.sleep(0.05)
                    # Xé gói 0x14 hợp lệ thành 2 mảnh cách nhau 30 ms để thử cả khả năng ghép mảnh sau nhiễu
                    self.transport.send_raw(valid_frame[:4])
                    time.sleep(0.03)
                    self.transport.send_raw(valid_frame[4:])
                    self._ui_queue.put(("tx_frame", valid_frame))
            except Exception as exc:
                self._ui_queue.put(("serial_error", str(exc)))

        threading.Thread(target=worker, daemon=True).start()

    def _send_all_groups(self) -> None:
        frames = self.purifier.build_all_6_groups()
        threading.Thread(target=self._send_responses_paced, args=(frames,), daemon=True).start()

    def _run_loopback_test(self) -> None:
        if not self.transport.is_open:
            messagebox.showwarning("Loopback Test", "Connect a COM port (TX shorted to RX) first.")
            return

        def worker() -> None:
            sent_frames = [
                self.purifier.build_all_6_groups()[i % 6] for i in range(100)
            ]
            with self._loopback_lock:
                self._loopback_active = True
                self._loopback_rx.clear()
            self.transport.set_expected_dir(None)
            try:
                for frame in sent_frames:
                    self.transport.send_frame(frame)
                    time.sleep(0.005)
                deadline = time.monotonic() + 2.0
                while time.monotonic() < deadline:
                    with self._loopback_lock:
                        if len(self._loopback_rx) >= 100:
                            break
                    time.sleep(0.02)
                with self._loopback_lock:
                    rx_copy = list(self._loopback_rx)
                ok_cnt = sum(1 for s, r in zip(sent_frames, rx_copy) if s == r)
                self._ui_queue.put(("loopback_done", (ok_cnt, 100, "")))
            except Exception as exc:
                self._ui_queue.put(("loopback_done", (0, 100, str(exc))))
            finally:
                with self._loopback_lock:
                    self._loopback_active = False
                self.transport.set_expected_dir(Direction.ESP_TO_MCU)

        threading.Thread(target=worker, daemon=True).start()

    def _log_entry(self, direction_label: str, hex_str: str, summary: str) -> None:
        """Ghi một dòng sự kiện vào danh sách Sniffer và bộ nhớ đệm phục vụ xuất CSV/LOG."""
        entry = PacketLogEntry(
            timestamp=datetime.now().strftime("%H:%M:%S.%f")[:-3],
            direction_label=direction_label,
            hex_str=hex_str,
            summary=summary,
        )
        self._packet_logs.append(entry)
        item_id = self.sniffer.insert(
            "",
            tk.END,
            values=(entry.timestamp, entry.direction_label, entry.hex_str, entry.summary),
        )
        self.sniffer.see(item_id)

    def _log_packet(self, direction_label: str, frame: bytes) -> None:
        self._log_entry(direction_label, format_hex(frame), describe_frame(frame))

    def _clear_sniffer(self) -> None:
        self._packet_logs.clear()
        for item in self.sniffer.get_children():
            self.sniffer.delete(item)

    def _export_csv(self) -> None:
        path = filedialog.asksaveasfilename(
            defaultextension=".csv",
            filetypes=[("CSV files", "*.csv"), ("All files", "*.*")],
        )
        if not path:
            return
        with open(path, "w", newline="", encoding="utf-8") as fh:
            writer = csv.writer(fh)
            writer.writerow(["timestamp", "direction", "hex_9b", "decoded"])
            for entry in self._packet_logs:
                writer.writerow([entry.timestamp, entry.direction_label, entry.hex_str, entry.summary])

    def _export_log(self) -> None:
        path = filedialog.asksaveasfilename(
            defaultextension=".log",
            filetypes=[("Log files", "*.log"), ("All files", "*.*")],
        )
        if not path:
            return
        with open(path, "w", encoding="utf-8") as fh:
            for entry in self._packet_logs:
                fh.write(f"[{entry.timestamp}] {entry.direction_label:<3} {entry.hex_str} | {entry.summary}\n")

    def _on_close(self) -> None:
        self.transport.close()
        self.root.destroy()


def main() -> int:
    """Launch PC Main MCU Simulator Tkinter GUI."""
    root = tk.Tk()
    SimulatorApp(root)
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
