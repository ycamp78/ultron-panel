@echo off
setlocal
title Altheon firmware installer {{VERSION}}
cd /d "%~dp0"
color 0B
echo.
echo   ============================================
echo     ALTHEON firmware installer  {{VERSION}}
echo   ============================================
echo.
echo   1. Plug the panel into this PC with a USB-C data cable,
echo      using the port marked USB TO UART.
echo   2. Press any key to start. It takes about 2 minutes.
echo      Your settings (Wi-Fi, keys, people) are kept.
echo.
pause >nul
echo   Looking for the panel and installing...
echo.
"%~dp0esptool.exe" --chip esp32s3 --baud 921600 --before default_reset --after hard_reset write_flash @flash_args
if errorlevel 1 goto retry
goto done

:retry
echo.
echo   Trying again at a safer speed...
"%~dp0esptool.exe" --chip esp32s3 --baud 115200 --before default_reset --after hard_reset write_flash @flash_args
if errorlevel 1 goto failed

:done
color 0A
echo.
echo   ============================================
echo     Done! Altheon is restarting.
echo   ============================================
echo.
echo   On your phone, join the Wi-Fi "Altheon-Setup".
echo   The setup page opens by itself (or go to 192.168.4.1).
echo.
pause
exit /b 0

:failed
color 0C
echo.
echo   The panel was not found or the install stopped.
echo.
echo   - Use a USB-C DATA cable (some cables only charge).
echo   - Use the port marked USB TO UART on the panel.
echo   - Older Windows: install the CH343 driver from
echo     https://www.wch-ic.com/downloads/CH343SER_ZIP.html
echo   - Still stuck: hold BOOT, tap RESET, release BOOT, run this again.
echo.
pause
exit /b 1
