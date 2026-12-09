import { Hand, Home, LogOut, RefreshCw, UserRound } from 'lucide-react';
import { Link, useLocation } from 'react-router-dom';
import { useAuth } from '../context/AuthContext';
import { useDevice } from '../context/DeviceContext';
import { getConnectionLabel, getFirmwareStateLabel } from '../utils/devicePresentation';
import { BrandMark } from './BrandMark';
import { StatusBadge } from './ui/mitten-ui';

const navItems = [
  { path: '/app', label: 'Panel', icon: Home },
  { path: '/gestures', label: 'Gestos', icon: Hand },
  { path: '/sync', label: 'Sincronizar', icon: RefreshCw },
] as const;

function isCurrentPath(currentPath: string, target: string) {
  return target === '/gestures' ? currentPath.startsWith('/gestures') : currentPath === target;
}

export function Layout({ children }: { children: React.ReactNode }) {
  const { user, logout, isAuthenticated } = useAuth();
  const { firmwareState, isConnected, connectionStatus, deviceInfo, isDemoMode } = useDevice();
  const location = useLocation();
  const connectionTone = connectionStatus === 'connected'
    ? 'success'
    : connectionStatus === 'error'
      ? 'error'
      : connectionStatus === 'connecting' || connectionStatus === 'handshake'
        ? 'warning'
        : 'neutral';

  const firmwareTone = firmwareState === 'SYNCING' || firmwareState === 'CAPTURING' ? 'syncing' : 'primary';

  return (
    <div className="app-shell flex min-h-screen flex-col">
      <a className="skip-link" href="#main-content">Saltar al contenido</a>

      <header className="app-header sticky top-0 z-40 border-b border-border">
        <div className="mx-auto flex h-[4.25rem] max-w-7xl items-center justify-between gap-2 px-3 sm:gap-4 sm:px-5">
          <BrandMark to="/app" />

          <nav className="hidden items-center gap-1 md:flex" aria-label="Navegación principal">
            {navItems.map(({ path, label, icon: Icon }) => {
              const current = isCurrentPath(location.pathname, path);
              return (
                <Link
                  key={path}
                  to={path}
                  aria-current={current ? 'page' : undefined}
                  className={`flex min-h-10 items-center gap-2 rounded-lg border px-3.5 text-sm font-semibold transition-all ${
                    current
                      ? 'border-signal/30 bg-primary-light/90 text-primary-text shadow-[inset_0_1px_0_rgb(255_255_255_/_0.07)]'
                      : 'border-transparent text-text-muted hover:bg-mist hover:text-text'
                  }`}
                >
                  <Icon className="size-4" aria-hidden="true" />
                  {label}
                </Link>
              );
            })}
          </nav>

          <div className="flex min-w-0 items-center gap-1.5 sm:gap-2">
            {isAuthenticated ? (
              <div className="flex items-center gap-1.5" role="status" aria-live="polite">
                {isDemoMode && isConnected ? (
                  <StatusBadge tone="warning">
                    <span className="sm:hidden">Demo</span>
                    <span className="hidden sm:inline">Modo demostración</span>
                  </StatusBadge>
                ) : null}
                <StatusBadge tone={connectionTone}>{getConnectionLabel(connectionStatus)}</StatusBadge>
                {isConnected && deviceInfo ? (
                  <StatusBadge tone={firmwareTone} className="hidden lg:inline-flex">
                    {getFirmwareStateLabel(firmwareState)}
                  </StatusBadge>
                ) : null}
              </div>
            ) : null}
            {isAuthenticated && user ? (
              <>
                <Link
                  to="/account"
                  className={`flex min-h-11 min-w-11 items-center justify-center gap-2 rounded-lg px-2 text-sm font-semibold transition-colors sm:px-2.5 ${
                    location.pathname === '/account'
                      ? 'bg-primary-light text-primary-text'
                      : 'text-text-muted hover:bg-mist hover:text-primary-text'
                  }`}
                  aria-current={location.pathname === '/account' ? 'page' : undefined}
                  aria-label={`Cuenta de ${user.email}`}
                >
                  <UserRound className="size-4 shrink-0" aria-hidden="true" />
                  <span className="hidden max-w-44 truncate xl:block">{user.email}</span>
                </Link>
                <button
                  type="button"
                  onClick={logout}
                  className="flex min-h-11 min-w-11 items-center justify-center gap-2 rounded-lg px-2 text-sm font-semibold text-text-muted transition-colors hover:bg-mist hover:text-text sm:px-2.5"
                  aria-label="Salir de la cuenta"
                >
                  <LogOut className="size-4 shrink-0" aria-hidden="true" />
                  <span className="hidden lg:inline">Salir</span>
                </button>
              </>
            ) : null}
          </div>
        </div>
      </header>

      <div className="flex-1">{children}</div>

      <nav className="app-mobile-nav fixed inset-x-0 bottom-0 z-50 border-t border-border px-3 pt-2 md:hidden" aria-label="Navegación móvil">
        <div className="mx-auto flex max-w-md items-center justify-around gap-1">
          {navItems.map(({ path, label, icon: Icon }) => {
            const current = isCurrentPath(location.pathname, path);
            return (
              <Link
                key={path}
                to={path}
                aria-current={current ? 'page' : undefined}
                className={`relative flex min-h-11 flex-col items-center justify-center gap-1 rounded-lg border px-3 text-[0.75rem] font-semibold transition-all ${
                  current
                    ? 'border-signal/25 bg-primary-light/90 text-primary-text'
                    : 'border-transparent text-text-muted hover:bg-mist hover:text-text'
                }`}
              >
                {current ? (
                  <span className="absolute inset-x-4 top-0 h-0.5 rounded-full bg-signal" aria-hidden="true" />
                ) : null}
                <Icon className="size-[1.15rem]" aria-hidden="true" />
                {label}
              </Link>
            );
          })}
        </div>
      </nav>

      <footer className="mt-auto border-t border-border bg-surface pt-4 pb-24 md:py-4">
        <div className="mx-auto flex max-w-7xl flex-col items-start justify-between gap-3 px-4 text-sm text-text-muted sm:flex-row sm:items-center sm:px-5">
          <span>Configurá el perfil. MITTEN se comunica de forma autónoma después de sincronizar.</span>
          <div className="flex flex-wrap items-center gap-4">
            <Link to="/#paso-a-paso" className="inline-flex min-h-11 items-center font-semibold text-primary-text hover:underline">
              Cómo usar MITTEN
            </Link>
            <Link to="/privacidad" className="inline-flex min-h-11 items-center font-semibold text-primary-text hover:underline">
              Privacidad
            </Link>
            <Link to="/" className="inline-flex min-h-11 items-center font-semibold text-primary-text hover:underline">
              Conocer el proyecto
            </Link>
          </div>
        </div>
      </footer>
    </div>
  );
}
