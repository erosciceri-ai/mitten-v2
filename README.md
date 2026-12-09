# MITTEN V2

Guante electrónico wearable que traduce gestos de mano a audio hablado.

[![CI](https://github.com/erosciceri-ai/mitten-v2/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/erosciceri-ai/mitten-v2/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![Live Demo](https://img.shields.io/badge/Demo-mitten--v2.pages.dev-2ea44f)](https://mitten-v2.pages.dev/)

**Demo en vivo (sin hardware requerido):** https://mitten-v2.pages.dev/

Una vez configurado y sincronizado, MITTEN puede reconocer gestos y reproducir el audio asociado sin depender de la PC, el navegador, el frontend ni el backend.

La aplicación web se comunica con el ESP32 mediante el transporte por defecto **Wi-Fi relay (`wss://`)** a través de la API backend, o mediante conexión directa por **Web Serial API** (USB) usando el protocolo MITTEN V2.

- 5 sensores flex para medir la flexión de los dedos
- MPU6050 para orientación y movimiento de la mano
- ESP32 con firmware nativo en **C++ (PlatformIO)** (>200 KB RAM libre, hasta 50 gestos)
- MicroSD por SPI y MAX98357A por I²S para reproducción WAV autónoma (16 kHz mono a `-6 dB`, validado en placa real)
- Carga de audio desde el navegador (`audio.*` con conversión MP3→WAV) y portal de provisión Wi-Fi
- Aplicación web (React + Vite + TypeScript)
- API backend (Node.js + Express + TypeScript + SQLite/PostgreSQL), TTS y relay WebSocket (`/ws/web`, `/ws/device`)

## Estructura del repositorio

```text
mitten/
├── .github/             # CI y actualizaciones automatizadas
├── apps/
│   ├── web/           # React + Vite + TypeScript
│   └── api/           # Node.js + Express + TypeScript + SQLite / PostgreSQL
├── firmware/
│   └── esp32/         # C++ (PlatformIO) + tests Unity
├── packages/
│   └── contracts/      # Implementación compartida de tipos, contratos y validaciones
├── tools/
│   └── esp32-simulator/  # Simulador ESP32 (stdin/stdout NDJSON)
├── docs/
│   ├── requirements.md
│   ├── architecture.md
│   ├── protocol.md
│   ├── gesture-format.md
│   ├── synchronization.md
│   ├── audio-transfer.md
│   ├── audio-storage.md
│   ├── persistence.md
│   ├── firmware-audio-migration.md
│   ├── deployment.md
│   ├── deployment/
│   │   └── phase5.md
│   ├── development.md
│   └── README.md
├── CONTRIBUTING.md
├── SECURITY.md
├── LICENSE
├── AGENTS.md
└── README.md
```

## Estado de la demostración

MITTEN V2.1 puede demostrarse por software sin el guante físico:

- La portada pública explica el objetivo, alcance, hardware, software, guía paso a paso de puesta en marcha, migración a C++ y recorrido del gesto.
- La aplicación permite registro, autenticación, biblioteca de gestos, captura, carga directa de WAV al guante y sincronización.
- La suite integral recorre registro, captura simulada, persistencia, sincronización, reinicio,
  reconocimiento y solicitud de la pista WAV correspondiente del reproductor SPI/I²S. El [plan de migración](docs/firmware-audio-migration.md) y [`docs/audio-transfer.md`](docs/audio-transfer.md) describen la arquitectura de audio y su verificación.

El simulador oficial usa NDJSON por `stdin/stdout`. No se conecta directamente a la interfaz web
ni reemplaza Web Serial. La demostración conceptual de la portada tampoco mide precisión real.

## Primeros pasos

### Requisitos

- Node.js >= 20.17.0
- npm
- PlatformIO (`pio`), para compilar y probar el firmware C++ del ESP32

### Instalación

```bash
npm ci
```

### Configuración local

Copiá los ejemplos antes de iniciar los servicios:

```powershell
Copy-Item apps/api/.env.example apps/api/.env
Copy-Item apps/web/.env.example apps/web/.env.local
```

En Linux o macOS:

```bash
cp apps/api/.env.example apps/api/.env
cp apps/web/.env.example apps/web/.env.local
```

Generá un `JWT_SECRET` local de al menos 32 caracteres y guardalo sólo en `apps/api/.env`:

```bash
node -e "console.log(require('crypto').randomBytes(32).toString('hex'))"
```

Los archivos `.env` reales están ignorados por Git. La dirección pública de contacto se documenta
en `apps/web/.env.example`; las credenciales y claves externas nunca deben commitearse.

### Iniciar la aplicación

Iniciá API y web desde una sola terminal. El comando espera el readiness de la API antes de abrir
la web y cierra ambos procesos al terminar:

```bash
npm run dev
```

Para verla desde un celular conectado al mismo Wi-Fi:

```bash
npm run dev --workspace=apps/web -- --host 0.0.0.0
```

La API debe permanecer en la PC. El acceso por IP local sirve para revisar la interfaz; Web Serial
puede requerir HTTPS fuera de `localhost`.

### Comandos

```bash
npm test          # Contratos, API, web y simulador
npm run build     # Compilar todos los workspaces
pio test -d firmware/esp32 -e native -v   # Pruebas unitarias C++ del firmware
pio run -d firmware/esp32 -e esp32dev     # Compilación del firmware para ESP32
npm run simulator # Iniciar el simulador CLI después de compilar
npm run test:e2e   # Recorrido completo de navegador con simulador y MP3 fixture
```

## Integraciones opcionales

- **Google:** el botón sólo aparece cuando el mismo Client ID se configura como
  `VITE_GOOGLE_CLIENT_ID` en la web y `GOOGLE_CLIENT_ID` en la API. Ver
  `docs/google-authentication.md`.
- **Audio:** `TTS_PROVIDER=mock` devuelve un estado explícito de audio no disponible y nunca fabrica
  un MP3. Para voz argentina local, ejecutá `npm run tts:setup`; consulta
  [`docs/demo-software-mp3.md`](docs/demo-software-mp3.md). ElevenLabs sigue disponible como
  adaptador opcional.
- **Hardware:** el recorrido físico debe validarse en el ESP32, sensores, MPU6050, microSD SPI, MAX98357A por I²S,
  microSD y parlante reales antes de afirmar que el prototipo completo está certificado.

## Privacidad y datos locales

SQLite, MP3 generados, perfiles del firmware, tokens, claves y archivos `.env` quedan fuera del
repositorio. La cuenta puede exportar sus datos públicos desde la aplicación; el formulario de
contacto abre el cliente de correo del visitante y MITTEN no almacena el mensaje.

## Documentación

Consulta `docs/README.md` para la jerarquía documental.
Documentos principales:
- `docs/protocol.md`: protocolo serie y relay V2.
- `docs/gesture-format.md`: formato canónico de los datos de gestos.
- `docs/synchronization.md`: sincronización transaccional y persistencia atómica.
- `docs/audio-transfer.md`: transferencia de audio (`audio.*`), conversión MP3→WAV y verificación en microSD.
- `docs/persistence.md`: capa de persistencia backend dual SQLite / PostgreSQL.
- `docs/audio-storage.md`: almacenamiento de audio local o en S3 compatible (`AudioStorage`).
- `docs/firmware-audio-migration.md`: arquitectura de audio SPI/I²S en firmware y validación física pendiente.
- `docs/deployment.md`: topología de despliegue (Cloudflare Pages, Render, Neon, S3) y variables de entorno.
- `docs/deployment/phase5.md`: runbook operativo de puesta en marcha y smoke tests de Fase 5.
- `docs/requirements.md`: requisitos funcionales y criterios de aceptación.
- `docs/architecture.md`: arquitectura general del sistema.
- `docs/software-validation.md`: alcance y evidencia de la validación sin hardware.
- `docs/google-authentication.md`: configuración y límites de Google Identity Services.
- `docs/development.md`: preparación, ejecución local y validaciones para contribuir.

Las contribuciones se describen en `CONTRIBUTING.md` y los reportes de seguridad en `SECURITY.md`.

## Licencia

[MIT](LICENSE) © 2026 Eros Ciceri
