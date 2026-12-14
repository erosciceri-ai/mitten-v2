import { useCallback, useEffect, useState } from 'react';
import { LoaderCircle, RefreshCw, Volume2, Wifi } from 'lucide-react';
import { useDevice } from '../context/DeviceContext';
import { useToast } from '../components/ToastContainer';
import { Button } from '../components/ui/button';
import { EmptyState, PageHeader, Panel, StatusBadge } from '../components/ui/mitten-ui';
import { getGestures } from '../services/api';
import type { GestureResponse } from '../types';

export function RemoteControlPage() {
  const { isConnected, connect, playTrack } = useDevice();
  const { showToast } = useToast();
  const [gestures, setGestures] = useState<GestureResponse[]>([]);
  const [loading, setLoading] = useState(true);
  const [playingId, setPlayingId] = useState<number | null>(null);
  const [lastTriggered, setLastTriggered] = useState<string | null>(null);

  const load = useCallback(async () => {
    setLoading(true);
    try {
      const res = await getGestures();
      setGestures(res.gestures as GestureResponse[]);
    } catch {
      showToast({ type: 'error', message: 'No se pudieron cargar los gestos' });
    } finally {
      setLoading(false);
    }
  }, [showToast]);

  useEffect(() => {
    void load();
  }, [load]);

  const handlePlay = async (gesture: GestureResponse) => {
    if (!isConnected) {
      showToast({ type: 'warning', message: 'Conectá el guante primero' });
      return;
    }
    setPlayingId(gesture.id);
    try {
      const res = await playTrack(gesture.audioTrack, gesture.id);
      if (res.played) {
        setLastTriggered(gesture.name);
      } else {
        showToast({ type: 'warning', message: `Sin audio cargado en pista ${gesture.audioTrack}` });
      }
    } catch (err) {
      showToast({ type: 'error', message: err instanceof Error ? err.message : 'Error al reproducir' });
    } finally {
      setPlayingId(null);
    }
  };

  return (
    <div className="space-y-5 max-w-xl mx-auto">
      <PageHeader
        eyebrow="Control remoto"
        title="Disparar gestos en el guante"
        description="Tocá cualquier gesto para reproducir su audio al instante en el parlante del guante."
        actions={
          <div className="flex items-center gap-2">
            <StatusBadge tone={isConnected ? 'success' : 'warning'}>
              {isConnected ? 'Guante conectado' : 'Desconectado'}
            </StatusBadge>
            <Button variant="outline" size="sm" onClick={() => void load()} aria-label="Actualizar gestos">
              <RefreshCw className="size-4" />
            </Button>
          </div>
        }
      />

      {!isConnected && (
        <Panel className="flex items-center justify-between gap-3">
          <p className="text-sm text-muted-foreground">Conectá esta sesión al guante por Wi-Fi para disparar audios.</p>
          <Button onClick={() => void connect()}>
            <Wifi className="size-4 mr-2" />
            Conectar
          </Button>
        </Panel>
      )}

      {loading ? (
        <div className="flex justify-center py-12">
          <LoaderCircle className="size-8 animate-spin text-primary" />
        </div>
      ) : gestures.length === 0 ? (
        <EmptyState
          icon={<Volume2 className="size-6" />}
          title="No tenés gestos guardados"
          description="Grabá tus gestos en la biblioteca y sincronizalos con el guante para controlarlos desde acá."
        />
      ) : (
        <div className="grid grid-cols-1 gap-3">
          {gestures.map((gesture) => {
            const busy = playingId === gesture.id;
            return (
              <button
                key={gesture.id}
                type="button"
                disabled={busy}
                onClick={() => void handlePlay(gesture)}
                className="w-full min-h-[72px] rounded-2xl border border-border bg-card px-5 py-4 flex items-center justify-between text-left shadow-sm transition active:scale-[0.98] hover:border-primary/60 disabled:opacity-60"
              >
                <div>
                  <div className="text-xl font-bold text-foreground">{gesture.name}</div>
                </div>
                <div className="flex items-center gap-2 shrink-0">
                  <span className="text-xs font-semibold px-2.5 py-1 rounded-full bg-muted text-muted-foreground">
                    Pista #{gesture.audioTrack}
                  </span>
                  {busy ? (
                    <LoaderCircle className="size-5 animate-spin text-primary" />
                  ) : (
                    <Volume2 className="size-5 text-primary" />
                  )}
                </div>
              </button>
            );
          })}
        </div>
      )}

      {lastTriggered && (
        <p className="text-center text-xs text-muted-foreground">
          Último disparo enviado: <strong>{lastTriggered}</strong>
        </p>
      )}
    </div>
  );
}
