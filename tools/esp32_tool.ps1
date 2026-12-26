<#
.SYNOPSIS
    Công cụ thao tác nhanh cho Firmware ESP32 (TuyaOpen WSL2 Build, esptool Flash/Erase, Monitor UART0).
.DESCRIPTION
    Được thiết kế để chạy trực tiếp qua VS Code Tasks (không cần gõ lại lệnh dài trong PowerShell).
    Tự động dò cổng USB-UART đang kết nối thật (loại trừ cổng Disconnected) và nhắc chọn khi cắm >= 2 mạch.
#>

[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet("build", "flash-app", "flash-full", "monitor", "erase-flash", "flash-id")]
    [string]$Action,

    [string]$Port = "auto",
    [int]$FlashBaud = 460800,
    [int]$MonitorBaud = 115200
)

$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$DistDir  = Join-Path $RepoRoot "firmware_esp32\dist\ro_smart_tuya_esp32_1.0.0"
$BinQio   = Join-Path $DistDir "ro_smart_tuya_esp32_QIO_1.0.0.bin"
$BinApp   = Join-Path $DistDir "ro_smart_tuya_esp32.bin"

# Tự động dò các cổng COM vật lý đang kết nối (bỏ qua thiết bị báo Disconnected trong Device Manager)
function Get-ActiveSerialPorts {
    $list = New-Object System.Collections.ArrayList
    $items = Get-CimInstance Win32_PnPEntity -ErrorAction SilentlyContinue |
        Where-Object { ($_.Name -match '\((COM\d+)\)') -and ($_.Name -notmatch 'Disconnected') }
    $seen = @{}
    foreach ($item in $items) {
        if ($item.Name -match '\((COM\d+)\)') {
            $portName = $matches[1]
            if (-not $seen.ContainsKey($portName)) {
                $seen[$portName] = $true
                [void]$list.Add([PSCustomObject]@{
                    Port = $portName
                    Name = $item.Name
                })
            }
        }
    }
    # Dùng ArrayList + dấu phẩy `,` để PowerShell 5.1 LUÔN giữ nguyên .Count (0, 1, 2...)
    # và tuyệt đối không pipe kết quả này qua Where-Object (tránh bọc nhầm mảng lồng nhau).
    return ,$list
}

function Resolve-TargetPort([string]$RequestedPort) {
    if ($RequestedPort -and ($RequestedPort -ne "auto")) {
        return $RequestedPort
    }

    $active = Get-ActiveSerialPorts
    if ($active.Count -eq 0) {
        Write-Host "[ERROR] Khong tim thay cong COM nao dang ket noi!" -ForegroundColor Red
        Write-Host "        Hay cam cap USB vao kit ESP32 va thu lai." -ForegroundColor Yellow
        exit 1
    }

    if ($active.Count -eq 1) {
        Write-Host "[PORT] Tu dong chon: $($active[0].Name)" -ForegroundColor Cyan
        return $active[0].Port
    }

    # Khi cam dong thoi ca UART0 (nap/log) va USB-TTL UART2 (Simulator), bat buoc hoi chon dung cong
    Write-Host ""
    Write-Host "Phat hien $($active.Count) cong COM dang cam. Chon cong UART0 cua ESP32:" -ForegroundColor Yellow
    for ($i = 0; $i -lt $active.Count; $i++) {
        Write-Host ("  [{0}] {1}" -f ($i + 1), $active[$i].Name)
    }

    while ($true) {
        $choice = (Read-Host "Nhap so thu tu (1-$($active.Count)) hoac ten cong (VD: COM5)").Trim().ToUpper()
        $idx = 0
        if ([int]::TryParse($choice, [ref]$idx)) {
            if (($idx -ge 1) -and ($idx -le $active.Count)) {
                return $active[$idx - 1].Port
            }
            # Cho phép nhập thẳng số hiệu COM (VD: gõ "5" -> "COM5") nếu có trong danh sách
            $byNum = $active | Where-Object { $_.Port -eq ("COM" + $idx) } | Select-Object -First 1
            if ($null -ne $byNum) {
                return $byNum.Port
            }
        } elseif ($choice -match '^COM\d+$') {
            $byName = $active | Where-Object { $_.Port -eq $choice } | Select-Object -First 1
            if ($null -ne $byName) {
                return $byName.Port
            }
        }
        Write-Host "Lua chon khong hop le, thu lai." -ForegroundColor Red
    }
}

function Ensure-BinaryExists([string]$Path, [string]$Label) {
    if (-not (Test-Path $Path)) {
        Write-Host "[ERROR] Khong thay file $Label tai: $Path" -ForegroundColor Red
        Write-Host "        Hay chay task 'ESP32: Build Firmware (WSL)' truoc." -ForegroundColor Yellow
        exit 1
    }
}

switch ($Action) {
    "build" {
        Write-Host "[BUILD] Dang bien dich firmware_esp32 bang TuyaOpen trong WSL2..." -ForegroundColor Cyan
        Push-Location $RepoRoot
        try {
            & wsl -e bash firmware_esp32/scripts/build_wsl.sh
            if ($LASTEXITCODE -ne 0) {
                exit $LASTEXITCODE
            }
        } finally {
            Pop-Location
        }
    }

    "flash-id" {
        $com = Resolve-TargetPort $Port
        Write-Host "[FLASH-ID] Kiem tra chip & dung luong Flash tren $com..." -ForegroundColor Cyan
        & python -m esptool --chip esp32 --port $com flash-id
        exit $LASTEXITCODE
    }

    "flash-full" {
        Ensure-BinaryExists $BinQio "QIO gop (0x0)"
        $com = Resolve-TargetPort $Port
        Write-Host "[FLASH-FULL] Nap file gop 8MB len $com @ $FlashBaud bps (giu nguyen License & NVS)..." -ForegroundColor Cyan
        & python -m esptool --chip esp32 --port $com --baud $FlashBaud `
            --before default-reset --after hard-reset `
            write-flash --flash-mode dio --flash-freq 40m --flash-size 8MB `
            0x0 $BinQio
        exit $LASTEXITCODE
    }

    "flash-app" {
        Ensure-BinaryExists $BinApp "App binary (0x20000)"
        $com = Resolve-TargetPort $Port
        Write-Host "[FLASH-APP] Nap nhanh vung App (0x20000) len $com @ $FlashBaud bps..." -ForegroundColor Cyan
        & python -m esptool --chip esp32 --port $com --baud $FlashBaud `
            --before default-reset --after hard-reset `
            write-flash 0x20000 $BinApp
        exit $LASTEXITCODE
    }

    "erase-flash" {
        $com = Resolve-TargetPort $Port
        Write-Host ""
        Write-Host "================ CANH BAO NGUY HIEM ================" -ForegroundColor Red
        Write-Host "Lenh 'erase-flash' se XOA TRANG TOAN BO 8 MB Flash tren $com," -ForegroundColor Yellow
        Write-Host "bao gom ca License TuyaOpen (UUID/AuthKey) va Wi-Fi trong NVS!" -ForegroundColor Yellow
        Write-Host "Sau khi xoa trang, ban phai nap lai License qua lenh CLI 'auth <UUID> <AUTHKEY>'." -ForegroundColor Yellow
        Write-Host "====================================================" -ForegroundColor Red
        $confirm = Read-Host "Go chinh xac 'YES' de xac nhan xoa trang Flash"
        if ($confirm -cne "YES") {
            Write-Host "[ABORT] Da huy thao tac xoa Flash." -ForegroundColor Green
            exit 0
        }
        & python -m esptool --chip esp32 --port $com --baud $FlashBaud erase-flash
        exit $LASTEXITCODE
    }

    "monitor" {
        $com = Resolve-TargetPort $Port
        Write-Host "====================================================" -ForegroundColor Cyan
        Write-Host " UART0 Monitor: $com @ $MonitorBaud bps (8-N-1)" -ForegroundColor Cyan
        Write-Host " Phim tat thoat: Ctrl + ]  (nho thoat truoc khi Flash)" -ForegroundColor Yellow
        Write-Host " Lenh CLI nhanh: ro_status | ro_parts | auth-read | ro_netcfg ble" -ForegroundColor Gray
        Write-Host "====================================================" -ForegroundColor Cyan
        & python -m serial.tools.miniterm $com $MonitorBaud --raw
        exit $LASTEXITCODE
    }
}
