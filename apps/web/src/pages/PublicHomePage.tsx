import {
  ArrowRight,
  ArrowUp,
  BookOpen,
  CheckCircle2,
  FlaskConical,
  Hand,
  HardDriveUpload,
  Info,
  KeyRound,
  Menu,
  RefreshCw,
  ShieldCheck,
  Sparkles,
  Usb,
  Volume2,
  Wifi,
  X,
} from 'lucide-react';
import { useEffect, useState } from 'react';
import { Link } from 'react-router-dom';
import { BrandMark } from '../components/BrandMark';
import { ContactComposer } from '../components/ContactComposer';
import { ProjectDemo } from '../components/ProjectDemo';
import { Button } from '../components/ui/button';
import { StatusBadge } from '../components/ui/mitten-ui';
import { useOptionalAuth } from '../context/AuthContext';
import { isWebSerialSupported } from '../utils/devicePresentation';

const contactEmail = import.meta.env.VITE_CONTACT_EMAIL?.trim();

const processSteps = [
  {
    title: 'La mano realiza un gesto',
    text: 'Cinco sensores flex registran la posición de los dedos y el MPU6050 mide la inclinación de la mano (7 dimensiones por muestra).',
  },
  {
    title: 'MITTEN interpreta el movimiento',
    text: 'El firmware nativo en C++ del ESP32 compara la postura en tiempo real con el perfil de hasta 50 gestos guardado en LittleFS.',
  },
  {
    title: 'El guante reproduce la frase',
    text: 'Al entrar en el gesto, reproduce una sola vez la pista WAV (16 kHz mono a -6 dB) desde la microSD vía MAX98357A y se rearma al relajar la mano.',
  },
];

const setupSteps = [
  {
    number: '01',
    icon: Wifi,
    title: 'Encendé el guante y abrí su red Wi-Fi',
    text: 'Si el guante todavía no tiene Wi-Fi guardado, crea la red MITTEN-XXXX (contraseña mitten1234) y abre http://192.168.4.1. Para cambiar de red o cuenta más adelante, mantené presionado el botón BOOT del ESP32 durante 3 segundos.',
    badge: 'Red MITTEN-XXXX · BOOT 3s',
  },
  {
    number: '02',
    icon: KeyRound,
    title: 'Vinculá el guante con tu cuenta',
    text: 'Ingresá al Panel de la aplicación y tocá «Generar código de vinculación» (6 dígitos válidos por 10 minutos). En el portal del guante elegí tu Wi-Fi de 2,4 GHz, poné tu contraseña y pegá ese código.',
    badge: 'Wi-Fi 2,4 GHz + código',
  },
  {
    number: '03',
    icon: Hand,
    title: 'Conectá y enseñá tus gestos',
    text: 'Tocá «Conectar por Wi-Fi» (o usá USB / Modo demostración). Entrá a Gestos → Nuevo gesto, tocá «Iniciar captura», sostené la postura ~1,2 segundos (50 muestras) y escribí la frase hablada.',
    badge: '50 muestras · 7 dimensiones',
  },
  {
    number: '04',
    icon: Volume2,
    title: 'Generá la voz hablada (TTS)',
    text: 'En la ficha del gesto recién guardado, tocá «Generar audio» para crear su frase de voz en español y escuchala al instante desde la web.',
    badge: 'Síntesis TTS',
  },
  {
    number: '05',
    icon: RefreshCw,
    title: 'Sincronizá tu perfil en el ESP32',
    text: 'Andá a Sincronizar para guardar tu biblioteca completa en la memoria interna del guante (LittleFS). Al hacerlo, el firmware limpia automáticamente las pistas viejas de gestos borrados.',
    badge: 'Hasta 50 gestos locales',
  },
  {
    number: '06',
    icon: HardDriveUpload,
    title: 'Subí las voces a la microSD y usalo sin PC',
    text: 'En el Panel («Audio en el guante»), tocá «Enviar los que faltan». Tu navegador convierte cada MP3 a WAV y lo sube en bloques rápidos de 3 KB (~7–9 s) sin sacar la tarjeta. ¡Listo para usar sin computadora ni Internet!',
    badge: 'Uso 100% autónomo',
  },
];

const hardwarePinout = [
  { subsystem: 'Microcontrolador', component: 'ESP32-WROOM-32 (Firmware C++ PlatformIO)', pins: 'Wi-Fi 2,4 GHz · LittleFS · >200 KB RAM libre' },
  { subsystem: '5 Sensores Flex', component: 'Lectura de dedos Flex 1 a Flex 5 (ADC 12-bit)', pins: 'GPIO 36, 34, 35, 32, 33' },
  { subsystem: 'Sensor de movimiento', component: 'MPU6050 (orientación roll / pitch I²C)', pins: 'SDA GPIO 21 · SCL GPIO 22 · Dir. 0x68' },
  { subsystem: 'Almacenamiento de voz', component: 'Lector microSD SPI (/mitten_audio/audio/NNNN.wav)', pins: 'SCK 18 · MISO 19 · MOSI 23 · CS 13' },
  { subsystem: 'Salida de audio', component: 'Amplificador I²S MAX98357A + parlante (-6 dB)', pins: 'LRC 25 · BCLK 26 · DIN 27 · SD/EN GPIO 14' },
  { subsystem: 'Configuración Wi-Fi', component: 'Botón BOOT para abrir portal cautivo', pins: 'GPIO 0 (mantener 3 segundos)' },
];

const connectionModes = [
  {
    name: 'Guante por Wi-Fi',
    tag: 'Principal',
    tone: 'primary' as const,
    icon: Wifi,
    recommended: true,
    text: 'Modo recomendado para el uso diario. Se vincula a tu cuenta con un código de un solo uso y funciona desde celular o computadora en cualquier navegador moderno.',
  },
  {
    name: 'Guante por USB',
    tag: 'Respaldo local',
    tone: 'neutral' as const,
    icon: Usb,
    recommended: false,
    text: 'Conexión directa por cable mediante Web Serial en Chrome o Edge de escritorio. Útil en aulas, ferias o entornos sin Wi-Fi 2.4 GHz ni acceso a Internet.',
  },
  {
    name: 'Modo demostración',
    tag: 'Sin hardware',
    tone: 'warning' as const,
    icon: FlaskConical,
    recommended: false,
    text: 'Simulador integrado del ESP32 con el mismo protocolo V2 para probar captura, sincronización, carga de audio y reconocimiento sin placa física.',
  },
];

const capabilityItems = [
  { icon: BookOpen, title: 'Biblioteca personal', text: 'Creá, editá, buscá y eliminá gestos propios.' },
  { icon: Hand, title: 'Captura guiada', text: 'Registrá el movimiento directamente desde el guante por Wi-Fi o USB.' },
  { icon: Volume2, title: 'Voces directas a la microSD', text: 'Generá frases por TTS, convertilas a WAV en tu navegador y subilas al guante sin retirar la tarjeta (con respaldo ZIP).' },
  { icon: RefreshCw, title: 'Sincronización segura', text: 'Reemplaza el perfil completo de forma transaccional sin perder el anterior ante un fallo.' },
  { icon: KeyRound, title: 'Guantes vinculados por cuenta', text: 'Vinculá el guante por Wi-Fi con códigos de un solo uso y revocá el acceso cuando quieras desde tu cuenta.' },
  { icon: Sparkles, title: 'Simulador integrado', text: 'Ensayá todo el recorrido en Modo demostración antes de conectar un guante físico.' },
];

const faqs = [
  {
    question: '¿MITTEN necesita una computadora o Internet para funcionar?',
    answer: 'La aplicación web —desde el celular por Wi-Fi o desde una computadora— solo se usa para configurar, capturar, enviar audios y sincronizar. Después, el reconocimiento y la reproducción de voz ocurren localmente en el guante sin Internet ni PC.',
  },
  {
    question: '¿Todos deben aprender los mismos gestos?',
    answer: 'No. Cada persona construye su propia biblioteca y decide qué movimientos y frases quiere conservar.',
  },
  {
    question: '¿Cómo se conecta el guante y en qué navegadores funciona?',
    answer: 'Por defecto se conecta mediante Guante por Wi-Fi, que usa WebSocket estándar y funciona en cualquier navegador moderno, incluidos celulares. Si no tenés Wi-Fi 2.4 GHz o conexión a Internet, podés usar el respaldo Guante por USB (Web Serial en Chrome o Edge de escritorio por HTTPS) o ensayar en Modo demostración.',
  },
  {
    question: '¿Cómo se cargan las voces en la microSD del guante?',
    answer: 'Cada gesto genera su frase con síntesis de voz (TTS). Desde el panel «Audio en el guante», tu navegador la convierte automáticamente a WAV PCM 16 kHz mono y la envía al guante sin sacar la microSD; también podés descargar un respaldo ZIP.',
  },
  {
    question: '¿Cómo vinculo el guante a mi Wi-Fi por primera vez o si cambio de red?',
    answer: 'Al encender sin Wi-Fi guardado, el guante abre la red MITTEN-XXXX (contraseña mitten1234). Conectate desde tu celular o PC, entrá a http://192.168.4.1, elegí tu red Wi-Fi de 2,4 GHz e ingresá el código de 6 dígitos generado en el Panel. Si más adelante querés cambiar de red o de cuenta, mantené apretado el botón BOOT del ESP32 durante 3 segundos.',
  },
  {
    question: '¿Por qué dice la frase una sola vez aunque mantenga el gesto hecho?',
    answer: 'MITTEN dispara el audio una única vez cuando detecta que entraste en la postura, para evitar que repita la misma palabra en bucle. Apenas relajás la mano o cambiás de posición, el detector vuelve a armarse automáticamente.',
  },
  {
    question: '¿Qué pasa si borro o reemplazo un gesto que ya tenía audio en la microSD?',
    answer: 'Al presionar «Sincronizar», el firmware C++ actualiza el perfil en LittleFS y borra automáticamente de la microSD los archivos WAV de pistas eliminadas o reasignadas. Si solo regeneraste la voz de un gesto existente, usá «Reenviar» en el panel Audio en el guante.',
  },
  {
    question: '¿Es un dispositivo médico?',
    answer: 'No. MITTEN V2.1 es un prototipo funcional educativo. Su efectividad clínica todavía no fue establecida.',
  },
];

const sectionLinks = [
  { href: '#funcionamiento', label: 'Cómo funciona' },
  { href: '#paso-a-paso', label: 'Paso a paso' },
  { href: '#tecnologia', label: 'Cómo se hizo' },
  { href: '#demostracion', label: 'Demostración' },
  { href: '#contacto', label: 'Contacto' },
] as const;

function HeroSystemDiagram() {
  return (
    <div className="hero-system" aria-label="Recorrido de una señal: mano, sensores, ESP32 y audio">
      <svg className="hero-system__art" viewBox="0 0 520 430" role="img" aria-labelledby="hero-diagram-title hero-diagram-description">
        <title id="hero-diagram-title">Cómo MITTEN convierte un gesto en audio</title>
        <desc id="hero-diagram-description">Una mano equipada con sensores envía datos al ESP32, que activa una pista de audio.</desc>
        <path id="hero-orbit-path" className="hero-system__orbit" d="M71 320C154 369 277 377 376 318C446 276 475 193 437 120" />
        <path id="hero-conn-1" className="hero-system__connector" d="M262 163C307 151 321 104 355 101" />
        <path id="hero-conn-2" className="hero-system__connector" d="M262 217C314 217 318 213 355 213" />
        <path id="hero-conn-3" className="hero-system__connector" d="M251 280C303 294 316 326 355 326" />

        <circle className="hero-system__signal" r="5.5">
          <animateMotion dur="4.2s" repeatCount="indefinite" rotate="auto">
            <mpath href="#hero-orbit-path" />
          </animateMotion>
        </circle>
        <circle className="hero-system__signal" r="4">
          <animateMotion dur="2.6s" repeatCount="indefinite">
            <mpath href="#hero-conn-1" />
          </animateMotion>
        </circle>
        <circle className="hero-system__signal" r="4">
          <animateMotion dur="2.6s" begin="0.8s" repeatCount="indefinite">
            <mpath href="#hero-conn-2" />
          </animateMotion>
        </circle>
        <circle className="hero-system__signal" r="4">
          <animateMotion dur="2.6s" begin="1.6s" repeatCount="indefinite">
            <mpath href="#hero-conn-3" />
          </animateMotion>
        </circle>

        <g className="hero-system__brand">
          <image href="/brand/06_isotipo_gradiente.svg" x="82" y="126" width="190" height="173" />
        </g>

        <g className="hero-system__node" transform="translate(355 64)">
          <rect width="122" height="72" rx="16" />
          <text x="61" y="32">7 dimensiones</text>
          <text x="61" y="52">capturadas</text>
        </g>
        <g className="hero-system__node" transform="translate(355 177)">
          <rect width="122" height="72" rx="16" />
          <text x="61" y="32">ESP32</text>
          <text x="61" y="52">reconoce</text>
        </g>
        <g className="hero-system__node hero-system__node--audio" transform="translate(355 290)">
          <rect width="122" height="72" rx="16" />
          <text x="61" y="32">Audio I²S</text>
          <text x="61" y="52">reproduce</text>
        </g>
      </svg>
      <div className="flex justify-center sm:justify-end">
        <div className="hero-system__caption">
          <span className="status-dot" aria-hidden="true" />
          Procesamiento local después de sincronizar
        </div>
      </div>
    </div>
  );
}

export function PublicHomePage() {
  const auth = useOptionalAuth();
  const [mobileMenuOpen, setMobileMenuOpen] = useState(false);
  const [activeSection, setActiveSection] = useState<string>('');
  const [showBackToTop, setShowBackToTop] = useState(false);
  const browserReady = isWebSerialSupported();
  const isAuthenticated = Boolean(auth?.isAuthenticated);
  const appPath = isAuthenticated ? '/app' : '/login';
  const appActionLabel = isAuthenticated ? 'Ir al panel' : 'Abrir la aplicación';

  useEffect(() => {
    const handleScroll = () => {
      setShowBackToTop(window.scrollY > 640);
    };
    window.addEventListener('scroll', handleScroll, { passive: true });
    handleScroll();
    return () => window.removeEventListener('scroll', handleScroll);
  }, []);

  useEffect(() => {
    if (typeof IntersectionObserver === 'undefined') return undefined;
    const ids = sectionLinks.map((item) => item.href.slice(1));
    const elements = ids
      .map((id) => document.getElementById(id))
      .filter((el): el is HTMLElement => Boolean(el));
    if (elements.length === 0) return undefined;

    const observer = new IntersectionObserver(
      (entries) => {
        const visible = entries
          .filter((entry) => entry.isIntersecting)
          .sort((a, b) => b.intersectionRatio - a.intersectionRatio)[0];
        if (visible?.target.id) {
          setActiveSection(`#${visible.target.id}`);
        }
      },
      { rootMargin: '-25% 0px -55% 0px', threshold: [0.1, 0.35, 0.6] },
    );

    elements.forEach((el) => observer.observe(el));
    return () => observer.disconnect();
  }, []);

  return (
    <div className="public-site">
      <a className="skip-link" href="#contenido">Saltar al contenido</a>

      <header className="public-header">
        <div className="public-container public-header__inner">
          <BrandMark />
          <nav className="public-nav" aria-label="Navegación del proyecto">
            {sectionLinks.map((item) => (
              <a
                key={item.href}
                href={item.href}
                className={activeSection === item.href ? 'is-active' : undefined}
              >
                {item.label}
              </a>
            ))}
          </nav>
          <div className="flex items-center gap-2">
            <Button asChild variant="outline" size="sm">
              <Link to={appPath}>{appActionLabel}</Link>
            </Button>
            <Button
              type="button"
              variant="ghost"
              size="icon"
              className="min-[901px]:hidden"
              aria-expanded={mobileMenuOpen}
              aria-controls="public-mobile-nav"
              aria-label={mobileMenuOpen ? 'Cerrar menú' : 'Abrir menú'}
              onClick={() => setMobileMenuOpen((prev) => !prev)}
            >
              {mobileMenuOpen ? <X aria-hidden="true" /> : <Menu aria-hidden="true" />}
            </Button>
          </div>
        </div>
        {mobileMenuOpen ? (
          <nav
            id="public-mobile-nav"
            aria-label="Menú móvil del proyecto"
            className="border-t border-border bg-surface px-4 py-3 min-[901px]:hidden"
          >
            <div className="flex flex-col gap-1">
              {sectionLinks.map((item) => (
                <a
                  key={item.href}
                  href={item.href}
                  onClick={() => setMobileMenuOpen(false)}
                  className="flex min-h-11 items-center rounded-lg px-3 text-sm font-semibold text-text hover:bg-mist"
                >
                  {item.label}
                </a>
              ))}
            </div>
          </nav>
        ) : null}
      </header>

      <main id="contenido">
        <section className="hero-section">
          <div className="public-container hero-grid">
            <div className="hero-copy">
              <h1>Cada gesto tiene algo que decir.</h1>
              <p className="hero-lead">MITTEN es un guante inteligente de comunicación que reconoce gestos configurados y reproduce sus mensajes de voz sin depender de una computadora durante el uso cotidiano.</p>
              <div className="hero-actions">
                <Button asChild size="lg">
                  <Link to={appPath}>
                    {isAuthenticated ? 'Ir al panel' : 'Configurar mi guante'}
                    <ArrowRight aria-hidden="true" />
                  </Link>
                </Button>
                <Button asChild variant="outline" size="lg">
                  <a href="#funcionamiento">Descubrir MITTEN</a>
                </Button>
              </div>
              <p className="hero-note">
                <span className="status-dot" aria-hidden="true" />
                Prototipo funcional educativo · MITTEN V2.1
              </p>
            </div>
            <HeroSystemDiagram />
          </div>
          <div className="public-container fact-rail" aria-label="Características principales">
            <div><strong>5</strong><span>sensores flex</span></div>
            <div><strong>7</strong><span>dimensiones por muestra</span></div>
            <div><strong>50</strong><span>gestos por perfil</span></div>
            <div><strong>Local</strong><span>reconocimiento y audio</span></div>
          </div>
          <div className="public-container browser-check" role="status">
            <span className={`browser-check__icon ${browserReady ? 'browser-check__icon--ready' : ''}`} aria-hidden="true">
              {browserReady ? <CheckCircle2 className="size-4" /> : <Info className="size-4" />}
            </span>
            <div>
              <strong>{browserReady ? 'Este navegador admite Wi-Fi y respaldo por USB' : 'Listo para conectar por Wi-Fi · USB requiere navegador compatible'}</strong>
              <span>
                {browserReady
                  ? 'Podés configurar MITTEN por Wi-Fi desde cualquier dispositivo o conectarlo por cable USB mediante Web Serial.'
                  : 'Podés usar Guante por Wi-Fi y Modo demostración desde este navegador (incluido celular). El respaldo por cable USB requiere Chrome o Edge en escritorio por HTTPS.'}
              </span>
            </div>
          </div>
        </section>

        <section className="public-section story-section" id="alcance" aria-labelledby="purpose-title">
          <div className="public-container story-grid">
            <div className="section-heading">
              <h2 id="purpose-title">Tecnología para expresar una intención de forma directa.</h2>
            </div>
            <div className="story-copy">
              <p className="story-copy__lead">MITTEN busca transformar gestos configurados por cada persona en audio comprensible, mediante un dispositivo portable y autónomo después de su preparación.</p>
              <div className="scope-list">
                <article>
                  <h3>Lo que hace</h3>
                  <p>Captura gestos, mantiene una biblioteca personal, prepara sus frases de audio y sincroniza el perfil completo con el guante.</p>
                </article>
                <article>
                  <h3>Lo que no promete</h3>
                  <p>No interpreta una lengua de señas completa ni se presenta como dispositivo médico. Es un prototipo escolar en evolución.</p>
                </article>
              </div>
            </div>
          </div>
        </section>

        <section className="public-section process-section" id="funcionamiento" aria-labelledby="process-title">
          <div className="public-container">
            <div className="section-heading section-heading--horizontal">
              <div>
                <h2 id="process-title">De la mano al parlante, en tres momentos.</h2>
              </div>
              <p>La web prepara el perfil. El guante realiza el reconocimiento y reproduce la frase de manera local.</p>
            </div>
            <ol className="process-list">
              {processSteps.map((step, index) => (
                <li key={step.title}>
                  <span className="process-number" aria-hidden="true">{index + 1}</span>
                  <div><h3>{step.title}</h3><p>{step.text}</p></div>
                </li>
              ))}
            </ol>

            <div className="mt-8 grid grid-cols-1 gap-4 md:grid-cols-2">
              <article className="rounded-2xl border border-border bg-surface p-5 shadow-[inset_0_1px_0_rgb(255_255_255_/_0.05)]">
                <div className="flex items-center gap-2.5">
                  <span className="grid size-9 shrink-0 place-items-center rounded-lg bg-primary-light text-signal" aria-hidden="true">
                    <Volume2 className="size-4" />
                  </span>
                  <h3 className="text-base font-bold text-text">Suena una sola vez por postura</h3>
                </div>
                <p className="mt-2.5 text-sm leading-6 text-text-muted">
                  Cuando mantenés un gesto, MITTEN reproduce la frase una vez y espera a que relajes la mano o cambies de postura antes de volver a activarse, evitando repeticiones continuas.
                </p>
              </article>
              <article className="rounded-2xl border border-border bg-surface p-5 shadow-[inset_0_1px_0_rgb(255_255_255_/_0.05)]">
                <div className="flex items-center gap-2.5">
                  <span className="grid size-9 shrink-0 place-items-center rounded-lg bg-primary-light text-signal" aria-hidden="true">
                    <ShieldCheck className="size-4" />
                  </span>
                  <h3 className="text-base font-bold text-text">Limpieza automática de audios viejos</h3>
                </div>
                <p className="mt-2.5 text-sm leading-6 text-text-muted">
                  Al sincronizar tu perfil actualizado, el firmware borra de la microSD las pistas que pertenecían a gestos eliminados o reasignados para que no suene una frase anterior por error.
                </p>
              </article>
            </div>

            <div className="mt-10 border-t border-border pt-8">
              <h3 className="text-lg font-bold text-text">Tres formas de conectar el guante</h3>
              <div className="mt-4 grid grid-cols-1 gap-4 md:grid-cols-3">
                {connectionModes.map((mode) => {
                  const ModeIcon = mode.icon;
                  return (
                    <article
                      key={mode.name}
                      className={`rounded-2xl border p-5 transition-colors ${
                        mode.recommended
                          ? 'border-signal/35 bg-surface-elevated/75 shadow-[inset_0_1px_0_rgb(0_211_221_/_0.12)]'
                          : 'border-border bg-surface shadow-[inset_0_1px_0_rgb(255_255_255_/_0.04)]'
                      }`}
                    >
                      <div className="flex flex-wrap items-center justify-between gap-2">
                        <div className="flex items-center gap-2.5">
                          <span
                            className={`grid size-8 shrink-0 place-items-center rounded-lg ${
                              mode.recommended ? 'bg-primary-light text-signal' : 'bg-mist text-text-muted'
                            }`}
                            aria-hidden="true"
                          >
                            <ModeIcon className="size-4" />
                          </span>
                          <h4 className="text-base font-bold text-text">{mode.name}</h4>
                        </div>
                        <StatusBadge tone={mode.tone}>{mode.tag}</StatusBadge>
                      </div>
                      <p className="mt-3 text-sm leading-6 text-text-muted">{mode.text}</p>
                    </article>
                  );
                })}
              </div>
            </div>
          </div>
        </section>

        <section className="public-section guide-section" id="paso-a-paso" aria-labelledby="setup-guide-title">
          <div className="public-container">
            <div className="section-heading section-heading--horizontal">
              <div>
                <h2 id="setup-guide-title">Cómo usar MITTEN paso a paso.</h2>
              </div>
              <p>Configurás tu biblioteca una sola vez desde el navegador. Después podés apagar la computadora y usar el guante de forma totalmente autónoma.</p>
            </div>
            <ol className="guide-steps-grid">
              {setupSteps.map((step) => {
                const StepIcon = step.icon;
                return (
                  <li key={step.number} className="guide-step-card">
                    <div className="guide-step-card__head">
                      <div className="flex items-center gap-2.5">
                        <span className="process-number" aria-hidden="true">{step.number}</span>
                        <StepIcon className="size-4 text-primary-text" aria-hidden="true" />
                      </div>
                      <span className="guide-step-card__badge">{step.badge}</span>
                    </div>
                    <h3>{step.title}</h3>
                    <p>{step.text}</p>
                  </li>
                );
              })}
            </ol>
            <div className="guide-cta-strip">
              <div>
                <p className="font-bold text-text">¿Listo para probar el recorrido completo?</p>
                <p className="mt-1 text-sm text-text-muted">
                  Podés vincular un guante físico por Wi-Fi o USB, o ensayar ahora mismo en Modo demostración sin hardware.
                </p>
              </div>
              <Button asChild size="lg" className="shrink-0">
                <Link to={appPath}>
                  {isAuthenticated ? 'Ir al panel' : 'Empezar ahora'}
                  <ArrowRight aria-hidden="true" />
                </Link>
              </Button>
            </div>
          </div>
        </section>

        <section className="public-section technology-section" id="tecnologia" aria-labelledby="technology-title">
          <div className="public-container">
            <div className="section-heading section-heading--horizontal">
              <div>
                <h2 id="technology-title">Una arquitectura pequeña, comprensible y mantenible.</h2>
              </div>
              <p>Cada pieza tiene una responsabilidad concreta. La nube no participa del reconocimiento cotidiano.</p>
            </div>

            <div className="technology-board">
              <article className="technology-column">
                <div className="technology-icon" aria-hidden="true">
                  <svg viewBox="0 0 24 24"><path d="M7 3v3M12 3v3M17 3v3M7 18v3M12 18v3M17 18v3M3 7h3M3 12h3M3 17h3M18 7h3M18 12h3M18 17h3M7 7h10v10H7z" /></svg>
                </div>
                <h3>Dentro del guante</h3>
                <ul>
                  <li><span>ESP32-WROOM-32</span><small>Firmware C++ nativo y reconocimiento L1</small></li>
                  <li><span>5 sensores flex</span><small>Flexión de dedos (GPIO 36, 34, 35, 32, 33)</small></li>
                  <li><span>MPU6050</span><small>Orientación I²C roll/pitch (GPIO 21 / 22)</small></li>
                  <li><span>MAX98357A + parlante</span><small>Audio I²S WAV 16 kHz a -6 dB (25/26/27 + SD 14)</small></li>
                  <li><span>microSD SPI + BOOT</span><small>Pistas locales sin PC (18/19/23/13) y portal (GPIO 0)</small></li>
                </ul>
              </article>

              <div className="technology-spine" aria-hidden="true"><span /><span /><span /></div>

              <article className="technology-column">
                <div className="technology-icon" aria-hidden="true">
                  <svg viewBox="0 0 24 24"><path d="M4 5h16v11H4zM8 20h8M12 16v4M8 9l-2 2 2 2M16 9l2 2-2 2M13.5 8l-3 6" /></svg>
                </div>
                <h3>En la aplicación</h3>
                <ul>
                  <li><span>React + TypeScript</span><small>Interfaz, WebSocket relay y Web Serial</small></li>
                  <li><span>Node.js + Express</span><small>API REST, relay Wi-Fi y síntesis TTS</small></li>
                  <li><span>SQLite / PostgreSQL</span><small>Cuentas, guantes vinculados y bibliotecas</small></li>
                  <li><span>Conversión WAV local</span><small>MP3 a WAV PCM 16 kHz en bloques de 3 KB</small></li>
                  <li><span>C++ (PlatformIO) + Protocolo V2</span><small>Firmware nativo (&gt;200 KB RAM) y NDJSON transaccional</small></li>
                </ul>
              </article>
            </div>

            <div className="evolution-card">
              <div>
                <h3>Cómo se hizo y por qué migramos el firmware a C++</h3>
                <p>
                  La primera etapa del firmware funcionaba en MicroPython, pero al sostener Wi-Fi y TLS al mismo tiempo la memoria RAM libre caía a unos ~3 KB. Migrar el código completo a <strong>C++ nativo con PlatformIO</strong> liberó más de <strong>200 KB de RAM</strong>, permitió guardar hasta 50 gestos cómodamente, recibir bloques WebSocket de 3 KB para subir audios en pocos segundos, vaciar el buffer I²S sin cortes al final de cada frase y validar la lógica con pruebas unitarias automatizadas.
                </p>
                <div className="evolution-metrics" aria-label="Mejoras técnicas del firmware C++">
                  <div>
                    <strong>~3 KB → &gt;200 KB</strong>
                    <span>RAM libre con Wi-Fi + TLS activos</span>
                  </div>
                  <div>
                    <strong>50 gestos</strong>
                    <span>Guardados localmente en LittleFS</span>
                  </div>
                  <div>
                    <strong>Bloques de 3 KB</strong>
                    <span>Carga rápida WAV por WebSocket</span>
                  </div>
                </div>
              </div>
              <details className="pinout-details">
                <summary>Ver mapa completo de componentes y pines del ESP32</summary>
                <div className="pinout-table-wrap">
                  <table className="pinout-table">
                    <thead>
                      <tr>
                        <th>Subsistema</th>
                        <th>Componente y función</th>
                        <th>Conexión / Pines</th>
                      </tr>
                    </thead>
                    <tbody>
                      {hardwarePinout.map((item) => (
                        <tr key={item.subsystem}>
                          <td><strong>{item.subsystem}</strong></td>
                          <td>{item.component}</td>
                          <td className="font-mono text-xs">{item.pins}</td>
                        </tr>
                      ))}
                    </tbody>
                  </table>
                </div>
              </details>
            </div>
          </div>
        </section>

        <ProjectDemo />

        <section className="public-section capability-section" aria-labelledby="capability-title">
          <div className="public-container capability-grid">
            <div className="section-heading">
              <h2 id="capability-title">Preparar el guante sin ocultar lo importante.</h2>
              <p>La interfaz acompaña la conexión, el aprendizaje y la sincronización, mostrando siempre el estado real de MITTEN.</p>
              <Link className="text-link" to={appPath}>
                {isAuthenticated ? 'Ir al panel de configuración' : 'Entrar al panel de configuración'}
              </Link>
            </div>
            <ul className="capability-list">
              {capabilityItems.map((item) => {
                const CapIcon = item.icon;
                return (
                  <li key={item.title}>
                    <div className="flex items-start gap-2.5">
                      <CapIcon className="mt-1 size-4 shrink-0 text-signal" aria-hidden="true" />
                      <strong>{item.title}</strong>
                    </div>
                    <span>{item.text}</span>
                  </li>
                );
              })}
            </ul>
          </div>
        </section>

        <section className="public-section faq-section" aria-labelledby="faq-title">
          <div className="public-container faq-grid">
            <div className="section-heading">
              <h2 id="faq-title">Lo esencial, antes de conectar el guante.</h2>
            </div>
            <div className="faq-list">
              {faqs.map((item, index) => (
                <details key={item.question} open={index === 0}>
                  <summary>{item.question}</summary>
                  <p>{item.answer}</p>
                </details>
              ))}
            </div>
          </div>
        </section>

        <section className="contact-section" id="contacto" aria-labelledby="contact-title">
          <div className={`public-container contact-panel ${contactEmail ? 'contact-panel--form' : ''}`}>
            <div>
              <h2 id="contact-title">Conversemos sobre MITTEN.</h2>
              <p>Consultas sobre el proyecto, demostraciones educativas y posibilidades de colaboración.</p>
            </div>
            {contactEmail ? (
              <ContactComposer email={contactEmail} />
            ) : (
              <div className="contact-pending" role="note">
                <strong>Canal en preparación</strong>
                <span>El equipo publicará aquí su canal oficial de contacto.</span>
              </div>
            )}
          </div>
        </section>
      </main>

      <footer className="public-footer">
        <div className="public-container public-footer__inner">
          <BrandMark />
          <p>MITTEN V2.1 · Prototipo funcional educativo.</p>
          <div className="public-footer__links">
            <a href="https://github.com/erosciceri-ai/mitten-v2" target="_blank" rel="noreferrer">
              GitHub
            </a>
            <Link to="/privacidad">Privacidad</Link>
            <Link to={appPath}>{isAuthenticated ? 'Ir al panel' : 'Acceder a la aplicación'}</Link>
          </div>
        </div>
      </footer>

      {showBackToTop ? (
        <button
          type="button"
          className="back-to-top"
          aria-label="Volver arriba"
          onClick={() => window.scrollTo({ top: 0, behavior: 'smooth' })}
        >
          <ArrowUp className="size-4" aria-hidden="true" />
        </button>
      ) : null}
    </div>
  );
}
