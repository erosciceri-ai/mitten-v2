# MITTEN V2 — Firmware ESP32 (C++ / PlatformIO)

Firmware nativo en C++ (Arduino + ESP-IDF) para el guante inteligente MITTEN V2, compatible al 100% con el **Protocolo MITTEN V2** (`apps/web` y `apps/api`).

## Por que C++ en lugar de MicroPython

En ESP32 WROOM sin PSRAM (~320 KB de DRAM interna), MicroPython consumia ~155 KB solo para el runtime y modulos, dejando margen insuficiente cuando Wi-Fi/TLS, I2S DMA y microSD operaban al mismo tiempo. En C++ nativo quedan **> 160 KB de RAM libre** incluso con Wi-Fi + `wss://` TLS + microSD + I2S activos simultaneamente, permitiendo almacenar hasta **50 gestos** y recibir chunks de audio completos (`3072 B`) en pocos segundos.

## Pineado por defecto (`include/hardware_config.h`)

- **Sensores flex (ADC12, 11 dB):** GPIO `36, 34, 35, 32, 33`
- **IMU MPU6050 (I2C):** `SDA = 21`, `SCL = 22`, direccion `0x68`
- **microSD (SPI VSPI):** `SCK = 18`, `MISO = 19`, `MOSI = 23`, `CS = 13`
- **Amplificador I2S MAX98357A:** `BCLK = 26`, `LRC = 25`, `DIN = 27`, `SD = 14` (ganancia `-6 dB` mediante `sample >> 1`)
- **Portal Wi-Fi (boton BOOT):** mantener `GPIO 0` presionado `3 s` para abrir el AP `MITTEN-XXXX` (clave por defecto `mitten1234`, servidor HTTP en `192.168.4.1`)

Para ajustar pines, offsets del MPU6050 o credenciales AP locales sin subirlos a Git, crea `include/hardware_config.local.h` (ignorado por `.gitignore`).

## Compilar y flashear (PlatformIO)

```bash
# Instalar PlatformIO CLI (sin permisos de administrador)
python -m pip install --user platformio

# Ejecutar tests unitarios del nucleo C++ (entorno nativo)
pio test -d firmware/esp32 -e native

# Compilar firmware para ESP32
pio run -d firmware/esp32 -e esp32dev

# Flashear al ESP32 conectado por USB
pio run -d firmware/esp32 -e esp32dev -t upload

# (Opcional) Subir archivos iniciales a LittleFS (/wifi.json, /relay.json, /gestures.json en data/)
pio run -d firmware/esp32 -e esp32dev -t uploadfs
```

## Estructura

- `lib/mitten_core/`: Nucleo independiente del hardware (NDJSON framing, sobres, maquina de estados, validacion V1, reconocimiento L1, captura de 50 muestras, sync transaccional y almacenamiento de audio WAV/CRC32).
- `src/`: Adaptadores ESP32 (`SensorsEsp32`, `SdAudioFS`, `AudioPlayerEsp32`, `LittleFsStorage`, `WifiPortal`, `RelayClient`) y bucle principal.
- `test/test_mitten_core/`: Suite Unity sobre `mitten_core` ejecutada en CI (`pio test -e native`).
