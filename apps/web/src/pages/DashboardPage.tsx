import { ArrowRight, Cable, Check, FlaskConical, RotateCcw, Unplug, Usb, Wifi } from 'lucide-react';
import { useCallback, useEffect, useMemo, useState } from 'react';
import { Link, useLocation } from 'react-router-dom';
import { DevicePairingCard } from '../components/DevicePairingCard';
import { GloveAudioPanel } from '../components/GloveAudioPanel';
import { useToast } from '../components/ToastContainer';
import { Button } from '../components/ui/button';
import { Notice, PageHeader, Panel, ProgressBar, StatusBadge } from '../components/ui/mitten-ui';
import { useAuth } from '../context/AuthContext';
import { useDevice, type DeviceMode } from '../context/DeviceContext';
import { getGestureAudioInfo, getGestures } from '../services/api';
import type { Gesture } from '../types';
import {
  getConnectionLabel,
  getFirmwareStateDescription,
  getFirmwareStateLabel,
  isWebSerialSupported,
} from '../utils/devicePresentation';

export function DashboardPage() {
  const { user } = useAuth();
  const { showToast } = useToast();
  const location = useLocation();
  const {
    isConnected,
    connectionStatus,
    deviceInfo,
    firmwareState,
    activeProfile,
    syncIsComplete,
    connect,
    disconnect,
    getStatus,
    deviceMode,
    setDeviceMode,
    isDemoMode,
    isRelayMode,
    restartDemoDevice,
    simulateRecognition,
    lastRecognition,
  } = useDevice();

  const [gestures, setGestures] = useState<Gesture[]>([]);
  const [audioByGestureId, setAudioByGestureId] = useState<Map<number, boolean>>(() => new Map());
  const [isLoadingLibrary, setIsLoadingLibrary] = useState(true);
  const [libraryError, setLibraryError] = useState<string | null>(null);
  const [gloveTracks, setGloveTracks] = useState<Map<number, number> | null>(null);

  const loadLibrary = useCallback(async () => {
    setIsLoadingLibrary(true);
    setLibraryError(null);
    try {
      const { gestures: fetched } = await getGestures();
      const audioStates = await Promise.allSettled(fetched.map((gesture) => getGestureAudioInfo(gesture.id)));
      const nextAudio = new Map<number, boolean>();
      fetched.forEach((gesture, index) => {
        const result = audioStates[index];
        nextAudio.set(gesture.id, result?.status === 'fulfilled' && Boolean(result.value.filePath));
      });
      setGestures(fetched);
      setAudioByGestureId(nextAudio);
    } catch (error) {
      setLibraryError(error instanceof Error ? error.message : 'No se pudo consultar tu biblioteca.');
    } finally {
      setIsLoadingLibrary(false);
    }
  }, []);

  useEffect(() => {
    void loadLibrary();
  }, [loadLibrary]);

  useEffect(() => {
    if (!isConnected) {
      setGloveTracks(null);
    }
  }, [isConnected]);

  useEffect(() => {
    if (location.hash === '#audio-guante' && isConnected) {
      document.getElementById('audio-guante')?.scrollIntoView({ behavior: 'smooth' });
    }
  }, [isConnected, location.hash]);

  const preloadedLibrary = useMemo(
    () => ({ gestures, audioByGestureId }),
    [gestures, audioByGestureId],
  );

  const gestureCount = gestures.length;
  const audioReadyCount = useMemo(
    () => gestures.filter((gesture) => audioByGestureId.get(gesture.id)).length,
    [gestures, audioByGestureId],
  );

  const isConnecting = connectionStatus === 'connecting' || connectionStatus === 'handshake';
  const modeLocked = isConnected || isConnecting;
  const usbSupported = isWebSerialSupported();
  const missingAudioCount = Math.max(gestureCount - audioReadyCount, 0);
  const profileSynced = syncIsComplete || Boolean(activeProfile && gestureCount > 0 && activeProfile.gestureCount === gestureCount);
  const tracksOnGloveCount = useMemo(() => {
    if (!gloveTracks) return 0;
    return gestures.filter((gesture) => gloveTracks.has(gesture.audioTrack)).length;
  }, [gestures, gloveTracks]);
  const missingOnGloveCount = Math.max(audioReadyCount - tracksOnGloveCount, 0);
  const allOnGlove = Boolean(isConnected && gloveTracks && gestureCount > 0 && missingAudioCount === 0 && missingOnGloveCount === 0);

  const handleModeChange = (mode: DeviceMode) => {
    try {
      setDeviceMode(mode);
    } catch (error) {
      showToast({
        type: 'warning',
        message: error instanceof Error ? error.message : 'Desconectá el guante antes de cambiar de modo.',
      });
    }
  };

  const handleConnect = async () => {
    try {
      await connect();
    } catch (error) {
      showToast({
        type: 'error',
        message: error instanceof Error ? error.message : 'No se pudo conectar con MITTEN.',
      });
    }
  };

  const handleRestartDemo = async () => {
    try {
      await restartDemoDevice();
    } catch (error) {
      showToast({
        type: 'error',
        message: error instanceof Error ? error.message : 'No se pudo reiniciar el dispositivo simulado.',
      });
    }
  };

  const handleSimulateRecognition = async () => {
    try {
      await simulateRecognition();
    } catch (error) {
      showToast({
        type: 'error',
        message: error instanceof Error ? error.message : 'No se pudo simular el reconocimiento.',
      });
    }
  };

  const nextStep = !isConnected
    ? {
        title: isDemoMode ? 'Iniciá el MITTEN simulado' : isRelayMode ? 'Conectá MITTEN por Wi-Fi' : 'Conectá MITTEN por USB',
        description: isDemoMode
          ? 'La demo usa el mismo protocolo, sin comunicarse con hardware real.'
          : isRelayMode
            ? 'Encendé el guante, verificá que esté vinculado a tu cuenta (código abajo si es la primera vez) y conectalo.'
            : 'Usá el cable USB en Chrome o Edge de escritorio y seleccioná su puerto para comenzar.',
        action: isDemoMode ? 'Iniciar simulador' : isRelayMode ? 'Conectar por Wi-Fi' : 'Conectar por USB',
        kind: 'connect' as const,
      }
    : gestureCount === 0
      ? { title: 'Creá tu primer gesto', description: 'Registrá un movimiento y escribí la frase que MITTEN pronunciará.', action: 'Crear gesto', href: '/gestures/new' }
      : missingAudioCount > 0
        ? {
            title: 'Prepará las frases de audio',
            description: `${missingAudioCount} ${missingAudioCount === 1 ? 'gesto necesita' : 'gestos necesitan'} generar su voz MP3 antes del uso autónomo.`,
            action: 'Revisar biblioteca',
            href: '/gestures',
          }
        : !profileSynced
          ? {
              title: 'Sincronizá el perfil',
              description: 'Enviá tu biblioteca al ESP32 para que reconozca estos gestos localmente.',
              action: 'Ir a sincronizar',
              href: '/sync',
            }
          : gloveTracks !== null && missingOnGloveCount > 0
            ? {
                title: 'Subí las voces a la microSD',
                description: `${missingOnGloveCount} ${missingOnGloveCount === 1 ? 'pista falta' : 'pistas faltan'} cargar en la tarjeta del guante para que pueda hablar solo.`,
                action: 'Ir a Audio en el guante',
                href: '#audio-guante',
              }
            : allOnGlove
              ? {
                  title: '¡MITTEN está listo para usar sin PC!',
                  description: 'Tu perfil y todas las voces ya están guardados en el guante. Podés cerrar esta página y probar tus gestos en cualquier momento.',
                  action: 'Enseñar otro gesto',
                  href: '/gestures/new',
                }
              : { title: 'Sincronizá el perfil', description: 'Enviá la biblioteca completa al guante y después verificá la microSD.', action: 'Ir a sincronizar', href: '/sync' };

  const journey = [
    {
      label: 'Conectar',
      detail: isConnected ? (isDemoMode ? 'Simulador conectado' : isRelayMode ? 'Conectado por Wi-Fi' : 'Conectado por USB') : 'Pendiente',
      done: isConnected,
      href: undefined as string | undefined,
      linkLabel: undefined as string | undefined,
    },
    {
      label: 'Enseñar gestos',
      detail: isLoadingLibrary ? 'Consultando…' : libraryError ? 'Error al consultar' : `${gestureCount} ${gestureCount === 1 ? 'gesto' : 'gestos'}`,
      done: !libraryError && gestureCount > 0,
      href: '/gestures',
      linkLabel: 'Abrir biblioteca',
    },
    {
      label: 'Preparar audio',
      detail: isLoadingLibrary ? 'Consultando…' : libraryError ? 'Error al consultar' : gestureCount > 0 ? `${audioReadyCount} de ${gestureCount}` : 'Sin gestos',
      done: !libraryError && gestureCount > 0 && missingAudioCount === 0,
      href: '/gestures',
      linkLabel: 'Ver voces',
    },
    {
      label: 'Sincronizar',
      detail: profileSynced ? 'Perfil actualizado' : activeProfile ? `${activeProfile.gestureCount} en MITTEN` : 'Pendiente',
      done: profileSynced,
      href: '/sync',
      linkLabel: 'Ir a sincronizar',
    },
    {
      label: 'Subir audios al guante',
      detail: !isConnected
        ? 'Conectá el guante'
        : libraryError
          ? 'Esperando biblioteca'
          : gestureCount === 0
            ? 'Sin gestos'
            : gloveTracks === null
              ? 'Consultando microSD…'
              : `${tracksOnGloveCount} de ${gestureCount} en microSD`,
      done: allOnGlove,
      href: isConnected ? '#audio-guante' : undefined,
      linkLabel: isConnected ? 'Ver pistas' : undefined,
    },
  ];

  const completedSteps = journey.filter((step) => step.done).length;
  const activeStepIndex = journey.findIndex((step) => !step.done);

  const matchedRecognition = lastRecognition
    ? gestures.find((g) => g.id === lastRecognition.gestureId || g.audioTrack === lastRecognition.audioTrack)
    : null;

  return (
    <div className="mx-auto max-w-5xl space-y-6">
      <PageHeader
        eyebrow="Panel de preparación"
        title="Prepará MITTEN para hablar"
        description={<>Hola, {user?.email}. Completá los cinco pasos una vez y después vas a poder usar el guante sin mantener esta página abierta.</>}
        actions={
          <Button asChild variant="outline" size="sm">
            <Link to="/#paso-a-paso">Cómo usar el guante</Link>
          </Button>
        }
      />

      <section className="app-panel p-5" aria-labelledby="device-mode-title">
        <div className="flex flex-col gap-4 lg:flex-row lg:items-center lg:justify-between">
          <div>
            <h2 id="device-mode-title" className="text-lg font-bold text-text">Tipo de conexión</h2>
            <p className="mt-1 text-sm text-text-muted">Conectá MITTEN por Wi-Fi desde cualquier dispositivo, usá USB como respaldo local con cable o ensayá el recorrido en Modo demostración.</p>
            {modeLocked ? (
              <p className="mt-1.5 text-xs text-text-muted">Desconectá el guante para cambiar el tipo de conexión.</p>
            ) : null}
          </div>
          <div className="grid shrink-0 grid-cols-1 gap-1 rounded-xl border border-border bg-mist p-1 sm:inline-flex sm:flex-nowrap" role="group" aria-label="Tipo de conexión">
            <button
              type="button"
              aria-pressed={deviceMode === 'relay'}
              disabled={modeLocked}
              onClick={() => handleModeChange('relay')}
              className={`inline-flex min-h-11 items-center justify-center gap-2 rounded-lg px-4 text-sm font-semibold whitespace-nowrap transition-all ${deviceMode === 'relay' ? 'bg-surface-elevated text-signal shadow-sm ring-1 ring-signal/30' : 'text-text-muted hover:text-text'} disabled:opacity-50`}
            >
              <Wifi className="size-4 shrink-0" aria-hidden="true" />
              Guante por Wi-Fi
            </button>
            <button
              type="button"
              aria-pressed={deviceMode === 'hardware'}
              disabled={modeLocked}
              onClick={() => handleModeChange('hardware')}
              className={`inline-flex min-h-11 items-center justify-center gap-2 rounded-lg px-4 text-sm font-semibold whitespace-nowrap transition-all ${deviceMode === 'hardware' ? 'bg-surface-elevated text-signal shadow-sm ring-1 ring-signal/30' : 'text-text-muted hover:text-text'} disabled:opacity-50`}
            >
              <Usb className="size-4 shrink-0" aria-hidden="true" />
              Guante por USB
            </button>
            <button
              type="button"
              aria-pressed={deviceMode === 'demo'}
              disabled={modeLocked}
              onClick={() => handleModeChange('demo')}
              className={`inline-flex min-h-11 items-center justify-center gap-2 rounded-lg px-4 text-sm font-semibold whitespace-nowrap transition-all ${deviceMode === 'demo' ? 'bg-surface-elevated text-signal shadow-sm ring-1 ring-signal/30' : 'text-text-muted hover:text-text'} disabled:opacity-50`}
            >
              <FlaskConical className="size-4 shrink-0" aria-hidden="true" />
              Modo demostración
            </button>
          </div>
        </div>
        {isDemoMode ? (
          <Notice tone="warning" title="Simulación activa" className="mt-4">
            <strong>No hay un guante físico conectado.</strong> Las muestras, el reinicio y el reconocimiento son generados por software para ensayar el recorrido.
          </Notice>
        ) : null}
        {deviceMode === 'hardware' && !isConnected && !usbSupported ? (
          <Notice
            tone="warning"
            title="Este navegador no admite Web Serial por USB"
            className="mt-4"
            actions={
              <div className="flex flex-wrap gap-2">
                <Button type="button" variant="outline" size="sm" onClick={() => handleModeChange('relay')}>
                  Usar Guante por Wi-Fi
                </Button>
                <Button type="button" variant="outline" size="sm" onClick={() => handleModeChange('demo')}>
                  Probar Modo demostración
                </Button>
              </div>
            }
          >
            Para conectar por USB necesitás Chrome o Edge en HTTPS o localhost. Podés conectarte por Wi-Fi o ensayar en Modo demostración.
          </Notice>
        ) : null}
      </section>

      {libraryError ? (
        <Notice
          tone="error"
          title="No pudimos cargar tu biblioteca"
          actions={
            <Button type="button" variant="outline" size="sm" onClick={() => void loadLibrary()}>
              <RotateCcw aria-hidden="true" />
              Reintentar
            </Button>
          }
        >
          {libraryError}
        </Notice>
      ) : null}

      <section className="app-next-step relative overflow-hidden rounded-2xl px-6 py-7 sm:px-8" aria-labelledby="next-step-title">
        <div className="pointer-events-none absolute inset-y-0 right-0 w-2/5 bg-[radial-gradient(circle_at_center,rgb(0_211_221_/_0.2),transparent_66%)]" aria-hidden="true" />
        <div className="relative flex flex-col gap-6 md:flex-row md:items-center md:justify-between">
          <div className="max-w-2xl">
            <h2 id="next-step-title" className="text-xl font-bold tracking-[-0.02em] text-text">Siguiente paso: {nextStep.title}</h2>
            <p className="mt-2 text-text-muted">{nextStep.description}</p>
          </div>
          {'kind' in nextStep ? (
            <Button type="button" onClick={() => void handleConnect()} disabled={isConnecting} className="shrink-0">
              <Cable aria-hidden="true" />
              {isConnecting ? 'Conectando…' : nextStep.action}
            </Button>
          ) : nextStep.href.startsWith('#') ? (
            <Button asChild className="shrink-0">
              <a href={nextStep.href}>
                {nextStep.action}
                <ArrowRight aria-hidden="true" />
              </a>
            </Button>
          ) : (
            <Button asChild className="shrink-0">
              <Link to={nextStep.href}>
                {nextStep.action}
                <ArrowRight aria-hidden="true" />
              </Link>
            </Button>
          )}
        </div>
      </section>

      <Panel className="p-5 sm:p-6" aria-labelledby="journey-title">
        <div className="flex flex-col gap-3 border-b border-border pb-5 sm:flex-row sm:items-end sm:justify-between">
          <div className="flex-1">
            <h2 id="journey-title" className="text-lg font-bold text-text">Camino al uso autónomo</h2>
            <p className="mt-1 text-sm text-text-muted">Un gesto pasa de tu mano a una frase guardada en el guante.</p>
          </div>
          <div className="flex flex-wrap items-center gap-3">
            <span className="font-mono text-xs font-semibold text-text-muted tabular-nums">
              {completedSteps} de {journey.length} pasos
            </span>
            {allOnGlove ? (
              <StatusBadge tone="success">
                <Check aria-hidden="true" />
                Listo para usar sin PC
              </StatusBadge>
            ) : syncIsComplete ? (
              <StatusBadge tone="success">
                <Check aria-hidden="true" />
                Perfil actualizado
              </StatusBadge>
            ) : null}
          </div>
        </div>
        <div className="mt-4">
          <ProgressBar
            value={completedSteps}
            max={journey.length}
            label={`Progreso de configuración: ${completedSteps} de ${journey.length} pasos completados`}
          />
        </div>
        <ol className="mt-4 grid grid-cols-1 gap-3 md:grid-cols-5">
          {journey.map((step, index) => {
            const isCurrent = index === activeStepIndex;
            return (
              <li
                key={step.label}
                className={`flex gap-3 rounded-xl border p-4 transition-colors md:block ${
                  step.done
                    ? 'border-success/25 bg-success-light/30'
                    : isCurrent
                      ? 'border-signal/40 bg-primary-light/50 shadow-[inset_0_1px_0_rgb(0_211_221_/_0.15)]'
                      : 'border-border/80 bg-mist/40'
                }`}
              >
                <span
                  className={`grid size-8 shrink-0 place-items-center rounded-full text-sm font-bold ${
                    step.done
                      ? 'bg-success text-background'
                      : isCurrent
                        ? 'border border-signal bg-primary-light text-signal shadow-[0_0_0_4px_rgb(0_211_221_/_0.14)]'
                        : 'border border-border bg-mist text-text-muted'
                  }`}
                  aria-hidden="true"
                >
                  {step.done ? <Check className="size-4" /> : index + 1}
                </span>
                <div className="min-w-0 md:mt-3">
                  <p className="font-semibold text-text">{step.label}</p>
                  <p className="mt-0.5 text-sm text-text-muted">{step.detail}</p>
                  {step.href && step.linkLabel ? (
                    step.href.startsWith('#') ? (
                      <a href={step.href} className="mt-2 inline-flex items-center gap-1 text-xs font-semibold text-primary-text hover:underline">
                        {step.linkLabel} →
                      </a>
                    ) : (
                      <Link to={step.href} className="mt-2 inline-flex items-center gap-1 text-xs font-semibold text-primary-text hover:underline">
                        {step.linkLabel} →
                      </Link>
                    )
                  ) : null}
                </div>
              </li>
            );
          })}
        </ol>
        <Notice tone="warning" title="Antes de usar MITTEN de forma autónoma" className="mt-5">
          Primero sincronizá el perfil para guardar los movimientos en el ESP32 y después enviá las pistas WAV desde «Audio en el guante» hacia <code className="font-mono">/mitten_audio/audio/NNNN.wav</code> en la microSD.
        </Notice>
      </Panel>

      <Panel className="p-5 sm:p-6" aria-labelledby="device-title">
        <div className="flex flex-col gap-4 sm:flex-row sm:items-start sm:justify-between">
          <div className="max-w-2xl">
            <h2 id="device-title" className="text-lg font-bold text-text">Estado de MITTEN</h2>
            <div className="mt-3 flex flex-wrap items-center gap-2" role="status" aria-live="polite">
              <StatusBadge tone={isConnected ? 'success' : 'neutral'}>{getConnectionLabel(connectionStatus)}</StatusBadge>
              {isConnected ? <StatusBadge tone="primary">{getFirmwareStateLabel(firmwareState)}</StatusBadge> : null}
            </div>
            <p className="mt-3 text-sm leading-6 text-text-muted">
              {isConnected ? getFirmwareStateDescription(firmwareState) : 'Conectá el guante para capturar gestos, consultar su perfil o sincronizar.'}
            </p>
          </div>
          {isConnected ? (
            <div className="flex flex-wrap gap-2">
              <Button type="button" variant="outline" size="sm" onClick={() => getStatus().catch(() => undefined)}>
                <RotateCcw aria-hidden="true" />
                Actualizar
              </Button>
              <Button type="button" variant="destructive" size="sm" onClick={() => disconnect()}>
                <Unplug aria-hidden="true" />
                Desconectar
              </Button>
            </div>
          ) : null}
        </div>
        {isConnected && deviceInfo ? (
          <details className="mt-5 border-t border-border pt-5">
            <summary className="flex min-h-11 cursor-pointer items-center py-2 font-semibold text-text hover:text-primary-text">
              Detalles técnicos del dispositivo
            </summary>
            <dl className="mt-4 grid grid-cols-1 gap-4 text-sm sm:grid-cols-2 lg:grid-cols-4">
              <div>
                <dt className="text-text-muted">Firmware</dt>
                <dd className="mt-1 font-mono">v{deviceInfo.firmwareVersion}</dd>
              </div>
              <div>
                <dt className="text-text-muted">Protocolo</dt>
                <dd className="mt-1 font-mono">v{deviceInfo.protocolVersion}</dd>
              </div>
              <div>
                <dt className="text-text-muted">Capacidad</dt>
                <dd className="mt-1 tabular-nums">{deviceInfo.capabilities.maxGestures} gestos</dd>
              </div>
              <div>
                <dt className="text-text-muted">Mensaje máximo</dt>
                <dd className="mt-1 tabular-nums">{deviceInfo.capabilities.maxMessageBytes.toLocaleString()} bytes</dd>
              </div>
            </dl>
          </details>
        ) : null}
        {isConnected && !isDemoMode && lastRecognition ? (
          <Notice
            tone="success"
            title={`Último gesto reconocido: «${matchedRecognition ? matchedRecognition.name : `Gesto ${lastRecognition.gestureId}`}»`}
            className="mt-4"
            live
          >
            Pista de audio {lastRecognition.audioTrack} activada en el guante. Para volver a dispararla, relajá la mano o cambiá de postura.
          </Notice>
        ) : null}
        {isConnected && isDemoMode ? (
          <div className="mt-5 flex flex-col gap-3 border-t border-border pt-5 sm:flex-row sm:flex-wrap sm:items-center">
            <Button type="button" variant="outline" onClick={() => void handleRestartDemo()}>
              Reiniciar dispositivo simulado
            </Button>
            <Button type="button" variant="outline" onClick={() => void handleSimulateRecognition()} disabled={!activeProfile?.gestureCount}>
              Simular reconocimiento
            </Button>
            {lastRecognition ? (
              <p className="text-sm text-success" role="status">
                Reconocimiento simulado: «{matchedRecognition ? matchedRecognition.name : `gesto ${lastRecognition.gestureId}`}» (pista {lastRecognition.audioTrack}).
              </p>
            ) : !activeProfile?.gestureCount ? (
              <p className="text-sm text-text-muted">Sincronizá al menos un gesto antes de simular el reconocimiento.</p>
            ) : (
              <p className="text-sm text-text-muted">Probá cómo responde la interfaz al reconocer un gesto sincronizado.</p>
            )}
          </div>
        ) : null}
      </Panel>

      {isRelayMode && !isConnected ? <DevicePairingCard /> : null}
      {isConnected ? (
        <GloveAudioPanel
          id="audio-guante"
          preloadedLibrary={preloadedLibrary}
          isLoadingLibrary={isLoadingLibrary}
          libraryError={libraryError}
          onLibraryRefresh={loadLibrary}
          onGloveTracksChange={setGloveTracks}
        />
      ) : null}
    </div>
  );
}
