/*
 * ─────────────────────────────────────────────────────────────────────────────
 * TAREA 6 - SISTEMAS EMBEBIDOS
 * ESP32: Gestion de Energia - Modem Sleep + Light Sleep
 * ─────────────────────────────────────────────────────────────────────────────
 *
 * El sistema recorre ciclicamente tres estados de consumo decreciente:
 *
 *   FASE 1 - ACTIVO CON RF
 *            CPU a 240 MHz, Wi-Fi asociado al AP y radio escuchando de forma
 *            continua (WIFI_PS_NONE). Estado de maximo consumo.
 *            LED: VERDE
 *
 *   FASE 2 - MODEM SLEEP
 *            CPU operativa pero a 80 MHz. La estacion SIGUE ASOCIADA al AP;
 *            la radio se apaga entre balizas DTIM (WIFI_PS_MAX_MODEM).
 *            La CPU no se detiene: continua ejecutando codigo.
 *            LED: AZUL
 *
 *   FASE 3 - LIGHT SLEEP
 *            CPU en pausa. Memoria y perifericos RTC activos.
 *            Despierta por temporizador RTC o por pulsador (EXT0, GPIO 33).
 *            LED: AMARILLO al entrar, apagado durante el reposo.
 *
 * Al despertar, el color del LED indica la causa:
 *            AZUL   -> temporizador RTC
 *            MORADO -> pulsador EXT0
 *
 * ─────────────────────────────────────────────────────────────────────────────
 * NOTA CONCEPTUAL SOBRE MODEM SLEEP  (corregido respecto a la version previa)
 * ─────────────────────────────────────────────────────────────────────────────
 * Modem Sleep NO es "apagar el Wi-Fi". Segun Espressif, Modem Sleep comienza
 * cuando la estacion esta asociada al AP y termina cuando se desconecta: el
 * ahorro consiste en apagar la radio ENTRE balizas DTIM y reactivarla
 * periodicamente para mantener la asociacion.
 *
 * Por tanto, llamar a WiFi.disconnect() / WiFi.mode(WIFI_OFF) durante la
 * Fase 2 habria destruido justamente el modo que se pretende demostrar.
 * En esta version la Fase 2 conserva la conexion y se limita a:
 *
 *     esp_wifi_set_ps(WIFI_PS_MAX_MODEM);   // radio duerme entre DTIM
 *     setCpuFrequencyMhz(80);               // "el reloj es configurable"
 *
 * Para evidenciarlo, la Fase 2 imprime el RSSI y el estado de asociacion en
 * cada iteracion: si siguen disponibles, la estacion continua conectada.
 *
 * El apagado del Wi-Fi se realiza al inicio de la Fase 3, donde si
 * corresponde: es un requisito para entrar en Light Sleep de forma limpia,
 * no una parte de Modem Sleep.
 *
 * ─────────────────────────────────────────────────────────────────────────────
 * DIFERENCIA CLAVE ENTRE AMBOS MODOS
 * ─────────────────────────────────────────────────────────────────────────────
 *   Modem Sleep -> la CPU NUNCA se detiene. Solo duerme la radio y baja el
 *                  reloj. El programa sigue corriendo.
 *
 *   Light Sleep -> la CPU se PAUSA. La ejecucion se detiene en
 *                  esp_light_sleep_start() y continua en la linea siguiente
 *                  al despertar, con toda la RAM intacta.
 *
 * (A diferencia de Deep Sleep, que reinicia la CPU desde setup() y solo
 *  conserva las variables marcadas con RTC_DATA_ATTR.)
 *
 * ─────────────────────────────────────────────────────────────────────────────
 * Autor: David Castillo
 * Plataforma: ESP32 DevKit V1 - PlatformIO / Arduino framework
 * Simulacion: Wokwi
 * ─────────────────────────────────────────────────────────────────────────────
 */

#include <Arduino.h>
#include <WiFi.h>
#include "esp_wifi.h"
#include "esp_sleep.h"

// ─────────────────────────────────────────────────────────────────────────────
// Configuración de pines
// ─────────────────────────────────────────────────────────────────────────────

// LED RGB de cátodo común
constexpr uint8_t PIN_LED_ROJO = 25;
constexpr uint8_t PIN_LED_VERDE = 26;
constexpr uint8_t PIN_LED_AZUL = 27;

// GPIO RTC utilizado para despertar mediante EXT0
constexpr gpio_num_t PIN_DESPERTAR = GPIO_NUM_33;

// ─────────────────────────────────────────────────────────────────────────────
// Configuración de red (Wokwi)
// ─────────────────────────────────────────────────────────────────────────────

/*
 * Wokwi ofrece una red abierta de simulacion. Indicar el canal 6
 * acelera notablemente la conexion.
 */
constexpr char SSID_RED[] = "Wokwi-GUEST";
constexpr char CLAVE_RED[] = "";
constexpr int32_t CANAL_RED = 6;

constexpr uint32_t TIMEOUT_CONEXION_MS = 15000;

// ─────────────────────────────────────────────────────────────────────────────
// Configuración de tiempos y frecuencias
// ─────────────────────────────────────────────────────────────────────────────

constexpr uint64_t MICROSEGUNDOS_POR_SEGUNDO = 1000000ULL;

constexpr uint32_t TIEMPO_FASE_ACTIVA_SEGUNDOS = 6;
constexpr uint32_t TIEMPO_MODEM_SLEEP_SEGUNDOS = 6;
constexpr uint32_t TIEMPO_LIGHT_SLEEP_SEGUNDOS = 10;

/*
 * Frecuencias validas en el ESP32: 240, 160, 80, 40, 20, 10 MHz.
 * Con Wi-Fi activo el minimo admitido es 80 MHz, por lo que en Modem Sleep
 * (donde la estacion sigue asociada) no se puede bajar mas.
 * Ademas, no bajar de 80 MHz evita alterar el reloj APB del que depende la UART.
 */
constexpr uint32_t FRECUENCIA_MAXIMA_MHZ = 240;
constexpr uint32_t FRECUENCIA_AHORRO_MHZ = 80;

// En Light Sleep la RAM se conserva: basta una variable global.
uint32_t contadorCiclos = 0;

// Estado de la conexión, compartido entre las fases del ciclo actual.
bool wifiConectado = false;

// ─────────────────────────────────────────────────────────────────────────────
// Prototipos
// ─────────────────────────────────────────────────────────────────────────────

void imprimir(const char *texto);
void imprimirSeparador();
void configurarPines();
void establecerColor(bool rojo, bool verde, bool azul);
void apagarLed();

bool conectarWiFi();
void apagarWiFi();

void faseActivaConRadio();
void faseModemSleep();
void faseLightSleep();

bool configurarFuentesDespertar();
void esperarLiberacionPulsador();
void mostrarCausaDespertar(esp_sleep_wakeup_cause_t causa);

// ─────────────────────────────────────────────────────────────────────────────
// Utilidades de impresión
// ─────────────────────────────────────────────────────────────────────────────

/*
 * Serial.println() en el ESP32 emite unicamente "\n" (LF), que baja de linea
 * pero no devuelve el cursor al margen izquierdo. Sin "\r" el texto aparece
 * en escalera en los terminales que no traducen LF a CRLF, como el monitor
 * integrado de la extension de Wokwi para VS Code.
 *
 * Enviando "\r\n" desde el propio programa la salida queda alineada en
 * cualquier terminal, sin depender de la opcion convertEol del monitor.
 */
void imprimir(const char *texto)
{
  Serial.print(texto);
  Serial.print("\r\n");
}

void imprimirSeparador()
{
  imprimir("----------------------------------------");
}

// ─────────────────────────────────────────────────────────────────────────────
// setup()
// ─────────────────────────────────────────────────────────────────────────────

void setup()
{
  Serial.begin(115200);
  delay(1000);

  configurarPines();

  imprimir("");
  imprimir("========================================");
  imprimir("  TAREA 6 - GESTION DE ENERGIA ESP32");
  imprimir("  Modos: MODEM SLEEP + LIGHT SLEEP");
  imprimir("========================================");

  Serial.printf("Frecuencia de CPU al arranque: %lu MHz\r\n",
                static_cast<unsigned long>(getCpuFrequencyMhz()));

  imprimir("Estado: ENCENDIDO INICIAL");

  // Blanco: arranque del sistema
  establecerColor(true, true, true);
  delay(2000);
  apagarLed();
}

// ─────────────────────────────────────────────────────────────────────────────
// loop()
// ─────────────────────────────────────────────────────────────────────────────

/*
 * Ni Modem Sleep ni Light Sleep reinician la CPU, por lo que el ciclo completo
 * se expresa de forma natural dentro de loop().
 */
void loop()
{
  contadorCiclos++;

  imprimir("");
  imprimir("========================================");
  Serial.printf("  CICLO NUMERO %lu\r\n",
                static_cast<unsigned long>(contadorCiclos));
  imprimir("========================================");

  faseActivaConRadio();
  faseModemSleep();
  faseLightSleep();
}

// ─────────────────────────────────────────────────────────────────────────────
// Configuración de GPIO
// ─────────────────────────────────────────────────────────────────────────────

void configurarPines()
{
  pinMode(PIN_LED_ROJO, OUTPUT);
  pinMode(PIN_LED_VERDE, OUTPUT);
  pinMode(PIN_LED_AZUL, OUTPUT);

  /*
   * GPIO 33: resistencia externa de 10 kOhm hacia GND (pull-down).
   * El pulsador conecta GPIO 33 a 3.3 V al presionarse.
   * Reposo = LOW, presionado = HIGH.
   *
   * Se habilita ademas el pull-down interno como respaldo, para que el pin
   * no quede flotante si el emulador no modela la resistencia externa.
   */
  pinMode(static_cast<uint8_t>(PIN_DESPERTAR), INPUT_PULLDOWN);

  apagarLed();
}

// ─────────────────────────────────────────────────────────────────────────────
// Control del LED RGB
// ─────────────────────────────────────────────────────────────────────────────

void establecerColor(bool rojo, bool verde, bool azul)
{
  // LED RGB de cátodo común: HIGH enciende cada color.
  digitalWrite(PIN_LED_ROJO, rojo ? HIGH : LOW);
  digitalWrite(PIN_LED_VERDE, verde ? HIGH : LOW);
  digitalWrite(PIN_LED_AZUL, azul ? HIGH : LOW);
}

void apagarLed()
{
  establecerColor(false, false, false);
}

// ─────────────────────────────────────────────────────────────────────────────
// Gestión de la conexión Wi-Fi
// ─────────────────────────────────────────────────────────────────────────────

bool conectarWiFi()
{
  imprimir("Encendiendo radio Wi-Fi y asociando al AP...");

  WiFi.mode(WIFI_STA);
  WiFi.begin(SSID_RED, CLAVE_RED, CANAL_RED);

  const uint32_t inicio = millis();

  while (WiFi.status() != WL_CONNECTED)
  {
    if (millis() - inicio > TIMEOUT_CONEXION_MS)
    {
      imprimir("AVISO: no se logro asociar al AP.");
      imprimir("Modem Sleep requiere asociacion activa: esa fase quedara");
      imprimir("solo declarativa. Light Sleep no se ve afectado.");
      return false;
    }

    delay(250);
  }

  Serial.printf("Asociado. Direccion IP: %s\r\n",
                WiFi.localIP().toString().c_str());

  Serial.printf("Potencia de senal (RSSI): %ld dBm\r\n",
                static_cast<long>(WiFi.RSSI()));

  return true;
}

/*
 * Apagado ordenado del subsistema Wi-Fi.
 *
 * IMPORTANTE: esto NO forma parte de Modem Sleep. Se invoca al inicio de la
 * Fase 3 porque entrar en Light Sleep con la radio asociada es problematico:
 * durante el reposo el modem queda sin alimentar y la estacion pierde las
 * balizas del AP, de modo que la asociacion se rompe de forma desordenada.
 *
 * La ruta limpia y reproducible es detener el Wi-Fi antes de dormir y volver
 * a asociarse en la Fase 1 del ciclo siguiente. Esto ademas refleja el patron
 * real de un nodo IoT alimentado por bateria: conectar, transmitir, apagar la
 * radio, dormir.
 */
void apagarWiFi()
{
  if (WiFi.getMode() == WIFI_OFF)
  {
    return;
  }

  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  delay(100);

  wifiConectado = false;
}

// ─────────────────────────────────────────────────────────────────────────────
// FASE 1 - Activo con radio encendida
// ─────────────────────────────────────────────────────────────────────────────

void faseActivaConRadio()
{
  imprimir("");
  imprimirSeparador();
  imprimir("FASE 1: ACTIVO CON RF");
  imprimirSeparador();

  // Verde: sistema en plena actividad
  establecerColor(false, true, false);

  // Asegurar la frecuencia maxima de reloj
  Serial.flush();
  setCpuFrequencyMhz(FRECUENCIA_MAXIMA_MHZ);
  delay(50);

  Serial.printf("Frecuencia de CPU: %lu MHz\r\n",
                static_cast<unsigned long>(getCpuFrequencyMhz()));

  wifiConectado = conectarWiFi();

  /*
   * WIFI_PS_NONE desactiva el ahorro de energia del modem: la radio permanece
   * escuchando de forma continua, sin dormir entre balizas.
   * Es la condicion de referencia de maximo consumo.
   */
  esp_wifi_set_ps(WIFI_PS_NONE);

  imprimir("Power save Wi-Fi: WIFI_PS_NONE (radio escuchando continuo).");
  imprimir("Consumo de referencia: el mas alto del ciclo.");
  imprimir("  (Datasheet ESP32, Tabla 5-4: Active, RF working)");
  imprimir("");
  imprimir("Ejecutando tarea activa...");

  for (uint32_t restante = TIEMPO_FASE_ACTIVA_SEGUNDOS;
       restante > 0;
       restante--)
  {
    if (wifiConectado && WiFi.status() == WL_CONNECTED)
    {
      Serial.printf("  [RF ON] Tarea activa... quedan %lu s | RSSI %ld dBm\r\n",
                    static_cast<unsigned long>(restante),
                    static_cast<long>(WiFi.RSSI()));
    }
    else
    {
      Serial.printf("  [RF ON] Tarea activa... quedan %lu s | sin asociacion\r\n",
                    static_cast<unsigned long>(restante));
    }

    delay(1000);
  }

  imprimir("Fase activa finalizada.");
  apagarLed();
}

// ─────────────────────────────────────────────────────────────────────────────
// FASE 2 - Modem Sleep
// ─────────────────────────────────────────────────────────────────────────────

/*
 * Definicion (enunciado de la tarea):
 *   "En este modo la CPU esta operativa y el reloj es configurable.
 *    La banda base Wi-Fi/Bluetooth y la radio estan desactivadas."
 *
 * Interpretacion correcta segun Espressif: la radio no se apaga de forma
 * permanente, sino que DUERME ENTRE BALIZAS DTIM mientras la estacion
 * permanece asociada al punto de acceso. Modem Sleep comienza cuando la
 * estacion esta conectada y termina cuando se desconecta.
 *
 * Se implementan las dos condiciones de la definicion:
 *   1. Ahorro del modem  -> esp_wifi_set_ps(WIFI_PS_MAX_MODEM)
 *   2. Reloj configurable -> setCpuFrequencyMhz(80), desde 240 MHz
 *
 * La CPU sigue ejecutando el bucle: no hay ninguna pausa. Esa es
 * precisamente la diferencia frente a Light Sleep.
 */
void faseModemSleep()
{
  imprimir("");
  imprimirSeparador();
  imprimir("FASE 2: MODEM SLEEP");
  imprimirSeparador();

  // Azul: modo de ahorro con CPU operativa
  establecerColor(false, false, true);

  // ── Paso 1: activar el ahorro de energía del modem ────────────────────────
  imprimir("Activando ahorro de energia del modem...");

  /*
   * WIFI_PS_MAX_MODEM: maximo ahorro. La estacion mantiene la asociacion con
   * el AP, pero la radio se apaga entre balizas y solo despierta cada
   * listen interval para recibir las balizas necesarias.
   *
   * NO se llama a WiFi.disconnect() ni a WiFi.mode(WIFI_OFF): eso terminaria
   * el Modem Sleep en lugar de demostrarlo.
   */
  const esp_err_t resultadoPs = esp_wifi_set_ps(WIFI_PS_MAX_MODEM);

  if (resultadoPs != ESP_OK)
  {
    Serial.printf("AVISO: esp_wifi_set_ps devolvio %d\r\n",
                  static_cast<int>(resultadoPs));
  }

  delay(100);

  imprimir("Power save Wi-Fi: WIFI_PS_MAX_MODEM.");
  imprimir("La estacion MANTIENE la asociacion con el AP.");
  imprimir("La radio se apaga entre balizas DTIM y despierta periodicamente.");

  // ── Paso 2: reducir la frecuencia de reloj ────────────────────────────────
  Serial.flush();
  setCpuFrequencyMhz(FRECUENCIA_AHORRO_MHZ);
  delay(50);

  Serial.printf("Frecuencia de CPU reducida a: %lu MHz\r\n",
                static_cast<unsigned long>(getCpuFrequencyMhz()));

  imprimir("Consumo de referencia: 20 - 31 mA");
  imprimir("  (Datasheet ESP32: Modem-sleep, 80 MHz, dual core)");
  imprimir("");
  imprimir("La CPU SIGUE EJECUTANDO CODIGO. Solo duerme la radio.");
  imprimir("");

  for (uint32_t restante = TIEMPO_MODEM_SLEEP_SEGUNDOS;
       restante > 0;
       restante--)
  {
    /*
     * Carga de trabajo real: evidencia que la CPU esta operativa,
     * a diferencia de lo que ocurrira en Light Sleep.
     */
    uint32_t acumulado = 0;

    for (uint32_t i = 0; i < 50000; i++)
    {
      acumulado += i;
    }

    /*
     * Se imprime tambien el estado de asociacion y el RSSI: si siguen
     * disponibles, se confirma que la estacion NO se desconecto y que
     * por tanto esto es Modem Sleep y no un simple apagado de la radio.
     */
    if (wifiConectado && WiFi.status() == WL_CONNECTED)
    {
      Serial.printf(
          "  [MODEM PS] CPU procesando... quedan %lu s | checksum %lu | "
          "asociado, RSSI %ld dBm\r\n",
          static_cast<unsigned long>(restante),
          static_cast<unsigned long>(acumulado),
          static_cast<long>(WiFi.RSSI()));
    }
    else
    {
      Serial.printf(
          "  [MODEM PS] CPU procesando... quedan %lu s | checksum %lu | "
          "sin asociacion\r\n",
          static_cast<unsigned long>(restante),
          static_cast<unsigned long>(acumulado));
    }

    delay(1000);
  }

  imprimir("Fase Modem Sleep finalizada.");
  apagarLed();
}

// ─────────────────────────────────────────────────────────────────────────────
// FASE 3 - Light Sleep
// ─────────────────────────────────────────────────────────────────────────────

/*
 * Definicion (enunciado de la tarea):
 *   "En este modo la CPU esta en pausa. La memoria RTC y los perifericos RTC,
 *    asi como el coprocesador ULP, estan en funcionamiento. Cualquier evento
 *    de activacion (MAC, host SDIO, temporizador RTC o interrupciones
 *    externas) activara el chip."
 */
void faseLightSleep()
{
  imprimir("");
  imprimirSeparador();
  imprimir("FASE 3: LIGHT SLEEP");
  imprimirSeparador();

  /*
   * Detener el Wi-Fi ANTES de dormir.
   *
   * Este apagado pertenece a la preparacion de Light Sleep, no a Modem Sleep.
   * Entrar en Light Sleep con la estacion asociada deja el modem sin alimentar
   * durante el reposo, se pierden las balizas del AP y la asociacion se rompe
   * de forma desordenada. Detenerlo explicitamente hace el ciclo reproducible.
   */
  imprimir("Deteniendo Wi-Fi antes de pausar la CPU...");
  apagarWiFi();
  imprimir("Wi-Fi detenido.");

  if (!configurarFuentesDespertar())
  {
    imprimir("ERROR: no fue posible configurar las fuentes de despertar.");

    // Rojo: condición de error
    establecerColor(true, false, false);

    while (true)
    {
      delay(1000);
    }
  }

  esperarLiberacionPulsador();

  // Amarillo: transición hacia el reposo
  imprimir("");
  imprimir("Estado: ENTRANDO EN LIGHT SLEEP");
  establecerColor(true, true, false);
  delay(1500);
  apagarLed();

  Serial.printf("Reposo hasta %lu s, o hasta pulsar el boton (GPIO 33).\r\n",
                static_cast<unsigned long>(TIEMPO_LIGHT_SLEEP_SEGUNDOS));

  imprimir("Consumo de referencia: 0.8 mA  (Datasheet ESP32: Light-sleep)");
  imprimir("La CPU se detiene ahora.");
  imprimir("Durmiendo...");

  // Vaciar la UART antes de pausar la CPU
  Serial.flush();
  delay(50);

  // ── La CPU se detiene aqui ────────────────────────────────────────────────
  const esp_err_t resultadoSleep = esp_light_sleep_start();
  // ── y continua aqui al despertar, con toda la RAM intacta ─────────────────

  delay(50); // margen para que la UART se reestabilice

  imprimir("");

  if (resultadoSleep != ESP_OK)
  {
    /*
     * ESP_ERR_INVALID_STATE indica que el reposo fue rechazado, normalmente
     * porque algun subsistema seguia activo. Se reporta en lugar de ocultarlo:
     * si aparece, la fase no llego a ejecutarse realmente.
     */
    Serial.printf("AVISO: esp_light_sleep_start() devolvio %d.\r\n",
                  static_cast<int>(resultadoSleep));
    imprimir("El reposo fue rechazado; revisar el estado de los perifericos.");
  }
  else
  {
    imprimir("Estado: DESPIERTO. La ejecucion continua donde se detuvo.");
  }

  const esp_sleep_wakeup_cause_t causa = esp_sleep_get_wakeup_cause();
  mostrarCausaDespertar(causa);
}

// ─────────────────────────────────────────────────────────────────────────────
// Configuración de las fuentes de despertar
// ─────────────────────────────────────────────────────────────────────────────

bool configurarFuentesDespertar()
{
  imprimir("Configurando fuentes de despertar...");

  // ── Fuente 1: temporizador RTC ────────────────────────────────────────────
  const uint64_t tiempoMicrosegundos =
      static_cast<uint64_t>(TIEMPO_LIGHT_SLEEP_SEGUNDOS) *
      MICROSEGUNDOS_POR_SEGUNDO;

  const esp_err_t resultadoTemporizador =
      esp_sleep_enable_timer_wakeup(tiempoMicrosegundos);

  if (resultadoTemporizador != ESP_OK)
  {
    Serial.printf("Error configurando el temporizador: %d\r\n",
                  static_cast<int>(resultadoTemporizador));
    return false;
  }

  Serial.printf("  Fuente 1 - Temporizador RTC: %lu segundos.\r\n",
                static_cast<unsigned long>(TIEMPO_LIGHT_SLEEP_SEGUNDOS));

  // ── Fuente 2: pin externo mediante EXT0 ───────────────────────────────────
  /*
   * EXT0 utiliza el periferico RTC_IO, que reside en el dominio de
   * alimentacion RTC_PERIPH.
   *
   * En Deep Sleep, esp_sleep_enable_ext0_wakeup() configura por si sola ese
   * dominio para que permanezca alimentado. En Light Sleep NO lo hace: el
   * gestor de energia decide que dominios apagar y puede apagar RTC_PERIPH.
   * Si eso ocurre, el circuito que vigila GPIO 33 se queda sin alimentacion
   * y el pulsador nunca despierta al chip, mientras que el temporizador si
   * funciona porque reside en otro dominio.
   *
   * Por eso hay que forzarlo explicitamente antes de habilitar EXT0.
   */
  const esp_err_t resultadoDominio =
      esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);

  if (resultadoDominio != ESP_OK)
  {
    Serial.printf("Error forzando el dominio RTC_PERIPH: %d\r\n",
                  static_cast<int>(resultadoDominio));
    return false;
  }

  /*
   * Nivel 1: el chip despierta cuando GPIO 33 pasa a nivel alto,
   * es decir, cuando el pulsador lo conecta a 3.3 V.
   */
  const esp_err_t resultadoExt0 =
      esp_sleep_enable_ext0_wakeup(PIN_DESPERTAR, 1);

  if (resultadoExt0 != ESP_OK)
  {
    Serial.printf("Error configurando EXT0: %d\r\n",
                  static_cast<int>(resultadoExt0));
    return false;
  }

  imprimir("  Fuente 2 - Pulsador EXT0 en GPIO 33, nivel de activacion HIGH.");
  imprimir("  Dominio RTC_PERIPH forzado a ON (necesario para EXT0).");

  return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// Comprobación del pulsador
// ─────────────────────────────────────────────────────────────────────────────

void esperarLiberacionPulsador()
{
  /*
   * EXT0 es sensible a NIVEL, no a flanco. Si el pulsador continua presionado
   * al entrar en reposo, GPIO 33 ya esta en HIGH y el chip despertaria de
   * inmediato, entrando en un bucle de dormir/despertar.
   */
  if (digitalRead(static_cast<uint8_t>(PIN_DESPERTAR)) == HIGH)
  {
    imprimir("");
    imprimir("Suelte el pulsador para poder entrar en reposo.");

    while (digitalRead(static_cast<uint8_t>(PIN_DESPERTAR)) == HIGH)
    {
      delay(50);
    }

    imprimir("Pulsador liberado.");
    delay(100); // antirrebote
  }
}

// ─────────────────────────────────────────────────────────────────────────────
// Identificación del motivo del despertar
// ─────────────────────────────────────────────────────────────────────────────

void mostrarCausaDespertar(esp_sleep_wakeup_cause_t causa)
{
  Serial.print("Causa del despertar: ");

  switch (causa)
  {
  case ESP_SLEEP_WAKEUP_TIMER:
    imprimir("TEMPORIZADOR RTC.");
    establecerColor(false, false, true); // Azul
    break;

  case ESP_SLEEP_WAKEUP_EXT0:
    imprimir("PULSADOR EXTERNO EXT0 (GPIO 33).");
    establecerColor(true, false, true); // Morado
    break;

  case ESP_SLEEP_WAKEUP_EXT1:
    imprimir("fuente externa EXT1.");
    establecerColor(false, true, true); // Celeste
    break;

  case ESP_SLEEP_WAKEUP_GPIO:
    imprimir("interrupcion GPIO.");
    establecerColor(true, false, true); // Morado
    break;

  case ESP_SLEEP_WAKEUP_TOUCHPAD:
    imprimir("sensor tactil.");
    establecerColor(true, true, false); // Amarillo
    break;

  case ESP_SLEEP_WAKEUP_ULP:
    imprimir("coprocesador ULP.");
    establecerColor(true, true, true); // Blanco
    break;

  default:
    Serial.printf("indeterminada (codigo %d).\r\n", static_cast<int>(causa));
    establecerColor(true, true, true); // Blanco
    break;
  }

  delay(2000);
  apagarLed();
}
