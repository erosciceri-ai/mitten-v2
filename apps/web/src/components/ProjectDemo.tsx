import { lazy, Suspense, type CSSProperties, useEffect, useState } from 'react';
import { Play, RotateCcw, Volume2 } from 'lucide-react';
import { Button } from './ui/button';

const SignalWaves = lazy(() => import('./react-bits/Waves/Waves'));

type DemoStage = 'idle' | 'sensing' | 'matching' | 'speaking';

const stages: Record<DemoStage, { label: string; detail: string }> = {
  idle: {
    label: 'Listo para demostrar',
    detail: 'Iniciá la secuencia para recorrer el procesamiento local de un gesto.',
  },
  sensing: {
    label: 'Leyendo sensores',
    detail: 'Los cinco sensores flex y el MPU6050 forman una muestra de siete dimensiones.',
  },
  matching: {
    label: 'Comparando el gesto',
    detail: 'El firmware en C++ del ESP32 contrasta la muestra con el perfil guardado en LittleFS.',
  },
  speaking: {
    label: 'Frase reconocida',
    detail: 'Reproduce la pista WAV (16 kHz a -6 dB) desde la microSD por MAX98357A y espera a que relajes la mano.',
  },
};

const demoPresets = [
  {
    id: 'ayuda',
    label: 'Necesito ayuda',
    phrase: '“Necesito ayuda”',
    sensors: [72, 41, 84, 56, 35],
    imu: 'Roll +12° · Pitch -6°',
    track: '0001.wav',
  },
  {
    id: 'agua',
    label: 'Quiero agua',
    phrase: '“Quiero agua”',
    sensors: [28, 86, 88, 74, 30],
    imu: 'Roll -8° · Pitch +14°',
    track: '0002.wav',
  },
  {
    id: 'gracias',
    label: 'Muchas gracias',
    phrase: '“Muchas gracias”',
    sensors: [64, 62, 60, 58, 52],
    imu: 'Roll +4° · Pitch +2°',
    track: '0003.wav',
  },
] as const;

export function ProjectDemo() {
  const [stage, setStage] = useState<DemoStage>('idle');
  const [presetIndex, setPresetIndex] = useState(0);
  const currentPreset = demoPresets[presetIndex];

  useEffect(() => {
    if (stage === 'idle' || stage === 'speaking') return undefined;

    const timer = window.setTimeout(() => {
      setStage(stage === 'sensing' ? 'matching' : 'speaking');
    }, 1100);

    return () => window.clearTimeout(timer);
  }, [stage]);

  const running = stage === 'sensing' || stage === 'matching';

  const handleSelectPreset = (index: number) => {
    setPresetIndex(index);
    if (!running) {
      setStage('sensing');
    }
  };

  return (
    <section className="public-section demo-section" id="demostracion" aria-labelledby="demo-title">
      <div className="public-container demo-grid">
        <div className="section-heading demo-copy">
          <h2 id="demo-title">Seguí una señal mientras se convierte en voz.</h2>
          <p>
            Esta secuencia explica el recorrido de los datos. No simula la precisión del reconocimiento
            ni sustituye una prueba con el guante físico.
          </p>

          <div className="demo-presets" role="group" aria-label="Elegí un gesto de ejemplo">
            {demoPresets.map((preset, index) => (
              <button
                key={preset.id}
                type="button"
                disabled={running}
                aria-pressed={presetIndex === index}
                onClick={() => handleSelectPreset(index)}
                className={`demo-preset-btn ${presetIndex === index ? 'is-selected' : ''}`}
              >
                {preset.label}
              </button>
            ))}
          </div>

          <Button
            type="button"
            size="lg"
            disabled={running}
            onClick={() => setStage('sensing')}
          >
            {stage === 'speaking' ? (
              <RotateCcw aria-hidden="true" />
            ) : (
              <Play aria-hidden="true" />
            )}
            {stage === 'speaking' ? 'Repetir demostración' : running ? 'Procesando…' : 'Simular un gesto'}
          </Button>
        </div>

        <div className={`signal-console signal-console--${stage}`}>
          <Suspense fallback={null}>
            <SignalWaves className="signal-console__waves" lineColor="#00D3DD" backgroundColor="transparent" waveAmpX={18} waveAmpY={8} xGap={18} yGap={42} maxCursorMove={24} />
          </Suspense>
          <div className="signal-console__topline">
            <span>MITTEN / recorrido local</span>
            <span className="signal-console__state" aria-live="polite">{stages[stage].label}</span>
          </div>

          <div className="signal-console__sensors" aria-label="Lecturas conceptuales de los cinco sensores flex">
            {currentPreset.sensors.map((value, index) => (
              <div className="sensor-channel" key={`${currentPreset.id}-${index}`}>
                <span>F{index + 1}</span>
                <div aria-hidden="true"><i style={{ '--sensor-scale': value / 100 } as CSSProperties} /></div>
                <strong>{stage === 'idle' ? '—' : value}</strong>
              </div>
            ))}
          </div>

          <div className="flex flex-wrap items-center justify-between gap-2 border-t border-white/10 px-6 py-2.5 font-mono text-[0.72rem] text-[#9cb2c5]">
            <span>MPU6050: {stage === 'idle' ? 'Esperando postura' : currentPreset.imu}</span>
            <span>Pista: {stage === 'speaking' ? currentPreset.track : '—'}</span>
          </div>

          <div className="signal-console__route" aria-label="Etapas de la demostración">
            <div className={stage !== 'idle' ? 'is-active' : ''}><span>01</span><strong>Sensores</strong></div>
            <i aria-hidden="true" />
            <div className={stage === 'matching' || stage === 'speaking' ? 'is-active' : ''}><span>02</span><strong>ESP32</strong></div>
            <i aria-hidden="true" />
            <div className={stage === 'speaking' ? 'is-active' : ''}><span>03</span><strong>Audio</strong></div>
          </div>

          <div className="signal-console__result">
            <span className="inline-flex items-center gap-1.5">
              {stage === 'speaking' ? <Volume2 className="size-3.5 text-signal" aria-hidden="true" /> : null}
              {stage === 'speaking' ? 'Salida preparada' : 'Estado del proceso'}
            </span>
            <strong>{stage === 'speaking' ? currentPreset.phrase : stages[stage].detail}</strong>
          </div>
        </div>
      </div>
    </section>
  );
}
