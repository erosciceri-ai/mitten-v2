import { Eye, EyeOff } from 'lucide-react';
import { useCallback, useState } from 'react';
import { Link, useLocation, useNavigate } from 'react-router-dom';
import { useAuth } from '../context/AuthContext';
import { useToast } from '../components/ToastContainer';
import type { FormErrors } from '../types';
import { BrandMark } from '../components/BrandMark';
import { GoogleSignInButton, isGoogleSignInConfigured } from '../components/GoogleSignInButton';
import { Button } from '../components/ui/button';
import { FormField } from '../components/ui/field';

function getSafeReturnPath(state: unknown): string {
  const candidate = (state as { returnTo?: string } | null)?.returnTo;
  if (typeof candidate === 'string' && candidate.startsWith('/') && !candidate.startsWith('//')) {
    return candidate;
  }
  return '/app';
}

export function LoginPage() {
  const { login, loginWithGoogle, isLoading } = useAuth();
  const { showToast } = useToast();
  const navigate = useNavigate();
  const location = useLocation();
  const [email, setEmail] = useState('');
  const [password, setPassword] = useState('');
  const [showPassword, setShowPassword] = useState(false);
  const [errors, setErrors] = useState<FormErrors>({});
  const [isSubmitting, setIsSubmitting] = useState(false);

  const destination = getSafeReturnPath(location.state);

  const handleGoogleCredential = useCallback(async (credential: string) => {
    setIsSubmitting(true);
    try {
      await loginWithGoogle(credential);
      showToast({ type: 'success', message: 'Bienvenido a MITTEN V2.1' });
      navigate(destination, { replace: true });
    } finally {
      setIsSubmitting(false);
    }
  }, [destination, loginWithGoogle, navigate, showToast]);

  const validate = () => {
    const newErrors: FormErrors = {};
    if (!email.trim()) newErrors.email = 'El correo electrónico es requerido';
    else if (!/^[^\s@]+@[^\s@]+\.[^\s@]+$/.test(email.trim())) newErrors.email = 'Ingresá un correo electrónico válido';
    if (!password) newErrors.password = 'La contraseña es requerida';
    setErrors(newErrors);
    return Object.keys(newErrors).length === 0;
  };

  const handleSubmit = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!validate()) return;

    setIsSubmitting(true);
    try {
      await login({ email: email.trim(), password });
      showToast({ type: 'success', message: 'Bienvenido a MITTEN V2.1' });
      navigate(destination, { replace: true });
    } catch (error) {
      const message = error instanceof Error ? error.message : 'Error al iniciar sesión';
      if (message.includes('Validation')) {
        setErrors({ form: message });
      } else {
        showToast({ type: 'error', message });
      }
    } finally {
      setIsSubmitting(false);
    }
  };

  return (
    <main id="main-content" className="auth-shell min-h-screen flex items-center justify-center px-4 py-10">
      <div className="w-full max-w-md">
        <div className="auth-panel bg-surface rounded-xl border border-border p-7 sm:p-8">
          <div className="text-center mb-8">
            <div className="flex justify-center mb-5"><BrandMark /></div>
            <h1 className="text-2xl font-bold text-text">Iniciar sesión</h1>
            <p className="text-text-muted mt-2">Accedé a tu biblioteca de gestos MITTEN</p>
          </div>

          {isGoogleSignInConfigured && (
            <>
              <GoogleSignInButton
                onCredential={handleGoogleCredential}
                onError={message => showToast({ type: 'error', message })}
                text="signin_with"
              />
              <div className="auth-divider"><span>o ingresá con correo</span></div>
            </>
          )}

          <form onSubmit={handleSubmit} noValidate className="space-y-5">
            {errors.form && (
              <div className="p-3 rounded-md bg-error-light border border-error text-error text-sm" role="alert">
                {errors.form}
              </div>
            )}

            <FormField id="login-email" label="Email" error={errors.email}>
              <input
                id="login-email"
                name="email"
                type="email"
                value={email}
                onChange={(e) => setEmail(e.target.value)}
                className="app-field"
                placeholder="usuario@ejemplo.com"
                disabled={isSubmitting}
                autoComplete="email"
                aria-invalid={Boolean(errors.email)}
                aria-describedby={errors.email ? 'login-email-error' : undefined}
              />
            </FormField>

            <FormField id="login-password" label="Contraseña" error={errors.password}>
              <div className="relative">
                <input
                  id="login-password"
                  name="password"
                  type={showPassword ? 'text' : 'password'}
                  value={password}
                  onChange={(e) => setPassword(e.target.value)}
                  className="app-field app-field-password"
                  placeholder="••••••••"
                  disabled={isSubmitting}
                  autoComplete="current-password"
                  aria-invalid={Boolean(errors.password)}
                  aria-describedby={errors.password ? 'login-password-error' : undefined}
                />
                <button
                  type="button"
                  onClick={() => setShowPassword((prev) => !prev)}
                  disabled={isSubmitting}
                  aria-label={showPassword ? 'Ocultar contraseña' : 'Mostrar contraseña'}
                  className="absolute right-1.5 top-1/2 grid size-9 -translate-y-1/2 place-items-center rounded-md text-text-muted transition-colors hover:bg-mist hover:text-text"
                >
                  {showPassword ? <EyeOff className="size-4" aria-hidden="true" /> : <Eye className="size-4" aria-hidden="true" />}
                </button>
              </div>
            </FormField>

            <Button
              type="submit"
              disabled={isSubmitting || isLoading}
              className="w-full"
              size="lg"
            >
              {isSubmitting ? 'Iniciando sesión…' : 'Iniciar sesión'}
            </Button>
          </form>

          <div className="mt-6 text-center">
            <p className="text-text-muted">
              ¿No tenés cuenta?{' '}
              <Link to="/register" className="inline-flex min-h-11 items-center font-medium text-primary-text hover:underline">
                Registrate
              </Link>
            </p>
          </div>
        </div>

        <div className="mt-6 flex items-center justify-center gap-3 text-sm text-text-muted">
          <Link to="/" className="inline-flex min-h-11 items-center px-2 text-primary-text hover:underline">Conocer el proyecto</Link>
          <span aria-hidden="true">·</span>
          <Link to="/privacidad" className="inline-flex min-h-11 items-center px-2 text-primary-text hover:underline">Privacidad</Link>
        </div>
      </div>
    </main>
  );
}
