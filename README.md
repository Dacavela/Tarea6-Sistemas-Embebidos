# Tarea 6 — ESP32: Gestión de Energía

Implementación de dos modos de ahorro energético del ESP32 —**Modem Sleep** y
**Light Sleep**— con despertar por temporizador RTC y por pin externo (EXT0),
señalización mediante LED RGB y trazas por puerto serie.

**Asignatura:** Sistemas Embebidos — ESPOL
**Autor:** David Castillo
**Plataforma:** ESP32 DevKit V1 · PlatformIO · framework Arduino
**Simulación:** Wokwi

---

## Descripción

El sistema recorre cíclicamente tres estados de consumo decreciente, mostrando
en cada transición el estado actual por LED RGB y por consola serie.

| Fase | Estado | CPU | Radio Wi-Fi | LED | Consumo de referencia |
|------|--------|-----|-------------|-----|----------------------|
| 1 | Activo con RF | 240 MHz | Asociada, escuchando continuo | Verde | Máximo (Tabla 5-4) |
| 2 | Modem Sleep | 80 MHz | **Asociada**, duerme entre balizas DTIM | Azul | 20 – 31 mA |
| 3 | Light Sleep | En pausa | Detenida | Amarillo → apagado | 0.8 mA |

Los valores de consumo provienen de la tabla de modos de alimentación del
datasheet del ESP32.

Al despertar de Light Sleep, el color indica la causa:

| Causa | LED |
|-------|-----|
| Temporizador RTC | Azul |
| Pulsador EXT0 (GPIO 33) | Morado |

---

## Modos implementados

### Modem Sleep

> *La CPU está operativa y el reloj es configurable. La banda base
> Wi-Fi/Bluetooth y la radio están desactivadas.*

Conviene precisar qué significa aquí "desactivadas". Según Espressif, Modem
Sleep **comienza cuando la estación está asociada al AP y termina cuando se
desconecta**: el ahorro consiste en apagar la radio *entre balizas DTIM* y
reactivarla periódicamente para conservar la asociación. No es un apagado
permanente.

Se implementan las dos condiciones de la definición:

1. **Ahorro del modem** — `esp_wifi_set_ps(WIFI_PS_MAX_MODEM)`, manteniendo la
   asociación con el punto de acceso.
2. **Reloj reducido** — `setCpuFrequencyMhz(80)`, bajando desde 240 MHz.

> **Nota:** llamar a `WiFi.disconnect()` o `WiFi.mode(WIFI_OFF)` en esta fase
> terminaría el Modem Sleep en lugar de demostrarlo. El apagado del Wi-Fi se
> realiza al inicio de la Fase 3, donde sí corresponde como preparación para
> Light Sleep.

Durante esta fase la CPU **ejecuta una carga de trabajo real** (una suma
acumulada cuyo checksum se imprime cada segundo) y se imprime además el estado
de asociación y el RSSI. Lo primero evidencia que la CPU no está detenida; lo
segundo, que la estación sigue conectada —y que por tanto esto es Modem Sleep
y no un simple apagado de la radio.

### Light Sleep

> *La CPU está en pausa. La memoria RTC y los periféricos RTC, así como el
> coprocesador ULP, están en funcionamiento. Cualquier evento de activación
> […] activará el chip.*

La ejecución se detiene en `esp_light_sleep_start()` y **continúa en la
instrucción siguiente** al despertar, conservando toda la RAM. Se configuran
dos fuentes de activación simultáneas: temporizador RTC y pin externo EXT0.

---

## Requisitos técnicos cubiertos

| Requisito | Dónde |
|-----------|-------|
| Configuración explícita del modo de ahorro | `faseModemSleep()`, `faseLightSleep()` |
| `esp_sleep_enable_timer_wakeup()` | `configurarFuentesDespertar()` |
| `esp_sleep_enable_ext0_wakeup()` | `configurarFuentesDespertar()` |
| Señalización por LED RGB y mensajes seriales | `establecerColor()`, `imprimir()` |
| Código estructurado en funciones | Todo el archivo |
| Análisis del comportamiento | `ANALISIS.md` |

---

## Hardware / esquema

| Componente | Conexión |
|------------|----------|
| LED RGB (cátodo común) — R | GPIO 25 → resistencia 220 Ω |
| LED RGB (cátodo común) — G | GPIO 26 → resistencia 220 Ω |
| LED RGB (cátodo común) — B | GPIO 27 → resistencia 220 Ω |
| LED RGB — COM | GND |
| Pulsador | GPIO 33 ↔ 3.3 V |
| Resistencia pull-down | GPIO 33 → GND, 10 kΩ |

Lógica del pulsador: **reposo = LOW, presionado = HIGH**. Por eso EXT0 se
configura con nivel de activación `1`.

El archivo `diagram.json` contiene el esquema completo para Wokwi.

---

## Compilación y ejecución

### PlatformIO (VS Code)

```bash
git clone <URL-DEL-REPOSITORIO>
cd <carpeta-del-proyecto>

pio run                 # compilar
pio run --target upload # cargar en la placa
pio device monitor      # abrir el monitor serie
```

`platformio.ini`:

```ini
[env:esp32doit-devkit-v1]
platform = espressif32
board = esp32doit-devkit-v1
framework = arduino
monitor_speed = 115200
```

### Simulación en Wokwi

1. Crear un proyecto ESP32 en [wokwi.com](https://wokwi.com).
2. Pegar el contenido de `diagram.json` en la pestaña del mismo nombre.
3. Pegar `src/main.cpp` en el editor.
4. Pulsar **Run** y observar el monitor serie a 115200 baudios.

La conexión Wi-Fi usa la red abierta `Wokwi-GUEST` en el canal 6. Si no
conecta, el programa continúa igualmente: la demostración de los modos de
ahorro no depende de la red.

---

## Uso

El ciclo es automático. Para probar el despertar por pin externo, **presionar
el pulsador durante la fase de Light Sleep** (LED apagado, consola mostrando
`Durmiendo...`). El sistema despertará de inmediato y encenderá el LED en
morado en lugar de azul.

EXT0 es sensible a **nivel**, no a flanco: conviene mantener el pulsador
presionado un instante. Si sigue presionado al momento de dormir, el programa
espera a que se suelte para evitar un ciclo de dormir/despertar inmediato.

---

## Nota sobre Deep Sleep

Este proyecto implementa Modem Sleep y Light Sleep. Se descartó Deep Sleep tras
comprobar experimentalmente que el emulador Wokwi no reproduce su entrada,
generando reinicios espurios del watchdog de hardware (`TG1WDT_SYS_RESET`).

El procedimiento de diagnóstico, los datos obtenidos y la justificación técnica
están documentados en **`ANALISIS.md`**, junto con el análisis comparativo entre
simulación y hardware real que solicita el enunciado.

---