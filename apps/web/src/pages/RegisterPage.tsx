import { Check, Eye, EyeOff } from 'lucide-react';
import { useCallback, useState } from 'react';
import { Link, useNavigate } from 'react-router-dom';
import { useAuth } from '../context/AuthContext';
import { useToast } from '../components/ToastContainer';
import type { FormErrors } from '../types';
import { BrandMark } from '../components/BrandMark';
import { GoogleSignInButton, isGoogleSignInConfigured } from '../components/GoogleSignInButton';
import { Button } from '../components/ui/button';
import { FormField } from '../components/ui/field';

export function RegisterPage() {
  const { register, loginWithGoogle, isLoading } = useAuth();
  const { showToast } = useToast();
  const navigate = useNavigate();
  const [email, setEmail] = useState('');
  const [password, setPassword] = useState('');
  const [confirmPassword, setConfirmPassword] = useState('');
  const [showPassword, setShowPassword] = useState(false);
  const [showConfirmPassword, setShowConfirmPassword] = useState(false);
  const [errors, setErrors] = useState<FormErrors>({});
  const [isSubmitting, setIsSubmitting] = useState(false);

  const handleGoogleCredential = useCallback(async (credential: string) => {
    setIsSubmitting(true);
    try {
      await loginWithGoogle(credential);
      showToast({ type: 'success', message: 'Cuenta creada correctamente' });
      navigate('/app', { replace: true });
    } finally {
      setIsSubmitting(false);
    }
  }, [loginWithGoogle, navigate, showToast]);

  const validate = () => {
    const newErrors: FormErrors = {};
    if (!email.trim()) newErrors.email = 'El correo electrónico es requerido';
    else if (!/^[^\s@]+@[^\s@]+\.[^\s@]+$/.test(email.trim())) newErrors.email = 'Ingresá un correo electrónico válido';
    if (!password) newErrors.password = 'La contraseña es requerida';
    else if (password.length < 8) newErrors.password = 'La contraseña debe tener al menos 8 caracteres';
    if (password !== confirmPassword) newErrors.confirmPassword = 'Las contraseñas no coinciden';
    setErrors(newErrors);
    return Object.keys(newErrors).length === 0;
  };

  const handleSubmit = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!validate()) return;

    setIsSubmitting(true);
    try {
      await register({ email: email.trim(), password });
      showToast({ type: 'success', message: 'Cuenta creada correctamente' });
      navigate('/app', { replace: true });
    } catch (error) {
      const message = error instanceof Error ? error.message : 'Error al registrar';
      if (message.includes('already exists')) {
        setErrors({ email: 'Este email ya está registrado' });
      } else if (message.includes('Validation')) {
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
            <h1 className="text-2xl font-bold text-text">Crear cuenta</h1>
            <p className="text-text-muted mt-2">Sumate a MITTEN V2.1 y administrá tus gestos</p>
          </div>

          {isGoogleSignInConfigured && (
            <>
              <GoogleSignInButton
                onCredential={handleGoogleCredential}
                onError={message => showToast({ type: 'error', message })}
                text="signup_with"
              />
              <div className="auth-divider"><span>o registrate con correo</span></div>
            </>
          )}

          <form onSubmit={handleSubmit} noValidate className="space-y-5">
            {errors.form && (
              <div className="p-3 rounded-md bg-error-light border border-error text-error text-sm" role="alert">
                {errors.form}
              </div>
            )}

            <FormField id="register-email" label="Email" error={errors.email}>
              <input
                id="register-email"
                name="email"
                type="email"
                value={email}
                onChange={(e) => setEmail(e.target.value)}
                className="app-field"
                placeholder="usuario@ejemplo.com"
                disabled={isSubmitting}
                autoComplete="email"
                aria-invalid={Boolean(errors.email)}
                aria-describedby={errors.email ? 'register-email-error' : undefined}
              />
            </FormField>

            <FormField
              id="register-password"
              label="Contraseña"
              error={errors.password}
              helpText={
                password.length >= 8 ? (
                  <span className="inline-flex items-center gap-1 text-success">
                    <Check className="size-3.5" aria-hidden="true" />
                    Longitud válida (8+ caracteres).
                  </span>
                ) : (
                  'Usá al menos 8 caracteres.'
                )
              }
            >
              <div className="relative">
                <input
                  id="register-password"
                  name="password"
                  type={showPassword ? 'text' : 'password'}
                  value={password}
                  onChange={(e) => setPassword(e.target.value)}
                  className="app-field app-field-password"
                  placeholder="Mínimo 8 caracteres"
                  disabled={isSubmitting}
                  autoComplete="new-password"
                  aria-invalid={Boolean(errors.password)}
                  aria-describedby={errors.password ? 'register-password-error' : 'register-password-help'}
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

            <FormField id="register-confirm" label="Confirmar contraseña" error={errors.confirmPassword}>
              <div className="relative">
                <input
                  id="register-confirm"
                  name="confirmPassword"
                  type={showConfirmPassword ? 'text' : 'password'}
                  value={confirmPassword}
                  onChange={(e) => setConfirmPassword(e.target.value)}
                  className="app-field app-field-password"
                  placeholder="Repetí la contraseña"
                  disabled={isSubmitting}
                  autoComplete="new-password"
                  aria-invalid={Boolean(errors.confirmPassword)}
                  aria-describedby={errors.confirmPassword ? 'register-confirm-error' : undefined}
                />
                <button
                  type="button"
                  onClick={() => setShowConfirmPassword((prev) => !prev)}
                  disabled={isSubmitting}
                  aria-label={showConfirmPassword ? 'Ocultar confirmación de contraseña' : 'Mostrar confirmación de contraseña'}
                  className="absolute right-1.5 top-1/2 grid size-9 -translate-y-1/2 place-items-center rounded-md text-text-muted transition-colors hover:bg-mist hover:text-text"
                >
                  {showConfirmPassword ? <EyeOff className="size-4" aria-hidden="true" /> : <Eye className="size-4" aria-hidden="true" />}
                </button>
              </div>
            </FormField>

            <Button
              type="submit"
              disabled={isSubmitting || isLoading}
              className="w-full"
              size="lg"
            >
              {isSubmitting ? 'Creando cuenta…' : 'Crear cuenta'}
            </Button>
          </form>

          <div className="mt-6 text-center">
            <p className="text-text-muted">
              ¿Ya tenés cuenta?{' '}
              <Link to="/login" className="inline-flex min-h-11 items-center font-medium text-primary-text hover:underline">
                Iniciá sesión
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
