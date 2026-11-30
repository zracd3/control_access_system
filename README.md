<!--
  Plantilla de README — estructura reutilizable en cualquier proyecto embebido.
  Al copiarla en un proyecto nuevo:
    1. Reemplaza todo lo que está entre < > .
    2. Borra las secciones que no apliquen (no las dejes vacías).
    3. Mantén el orden: quién eres → qué es → cómo se instala → cómo se usa → cómo se contribuye.
-->

# Control Access System

> Sistema de control de ingreso y registro de asistencia con huella dactilar, reloj de tiempo real y sincronización con servidor, sobre ESP32.

[![Plataforma](https://img.shields.io/badge/plataforma-ESP32-blue)](https://www.espressif.com/en/products/socs/esp32)
[![Firmware](https://img.shields.io/badge/firmware-1.0.0--MVP-orange)](#estado-del-proyecto)
[![Servidor](https://img.shields.io/badge/servidor-FastAPI-009688)](https://fastapi.tiangolo.com/)
[![Estado](https://img.shields.io/badge/estado-en%20validaci%C3%B3n-yellow)](#estado-del-proyecto)
[![Licencia](https://img.shields.io/badge/licencia-por%20definir-lightgrey)](#19-licencia)

---

## Tabla de contenidos

- [Estado del proyecto](#estado-del-proyecto)
- [1. Descripción general](#1-descripción-general)
- [2. Características](#2-características)
- [3. Arquitectura](#3-arquitectura)
- [4. Hardware](#4-hardware)
- [5. Conexiones](#5-conexiones)
- [6. Estructura del repositorio](#6-estructura-del-repositorio)
- [7. Requisitos de software](#7-requisitos-de-software)
- [8. Instalación](#8-instalación)
- [9. Configuración](#9-configuración)
- [10. Uso](#10-uso)
- [11. Interfaz con el servidor](#11-interfaz-con-el-servidor)
- [12. Almacenamiento local](#12-almacenamiento-local)
- [13. Protocolo con la pantalla Nextion](#13-protocolo-con-la-pantalla-nextion)
- [14. Solución de problemas](#14-solución-de-problemas)
- [15. Decisiones de diseño y limitaciones](#15-decisiones-de-diseño-y-limitaciones)
- [16. Hoja de ruta](#16-hoja-de-ruta)
- [17. Flujo de trabajo con Git](#17-flujo-de-trabajo-con-git)
- [18. Contribuir](#18-contribuir)
- [19. Licencia](#19-licencia)
- [20. Autor](#20-autor)
- [21. Referencias](#21-referencias)

---

## Estado del proyecto

| Campo | Valor |
| --- | --- |
| Firmware | `1.0.0-MVP` |
| Estado | Funcional en código, pendiente de prueba en hardware |
| Verificación del firmware | Chequeo de sintaxis/tipos contra el core ESP32 `3.3.0` — sin errores ni advertencias |
| Compilación completa | Pendiente: instalar librerías de terceros (ver [Requisitos de software](#7-requisitos-de-software)) |
| Servidor | FastAPI + SQLite, con panel HTML de monitoreo |
| Verificación del servidor | 22/22 comprobaciones superadas localmente (esquema, migración, contrato y panel). El arnés aún no está versionado |

> [!NOTE]
> El firmware pasó una verificación automática de sintaxis y tipos, pero **todavía no se ha ejecutado en un equipo físico**. El servidor sí está cubierto por pruebas automatizadas.

> [!IMPORTANT]
> Si ya tenías un `asistencia.db` de antes, **no hace falta borrarlo**: al arrancar, el servidor detecta que falta la columna `tipo` y la agrega sola.

---

## 1. Descripción general

El sistema tiene dos mitades que viven en este mismo repositorio:

| Mitad | Archivo | Responsabilidad |
| --- | --- | --- |
| **Terminal** (borde) | `control_access_system/control_access_system.ino` | Leer la huella, decidir el acceso, registrar el evento y encolarlo |
| **Servidor** (central) | `dashboard/dashboard.py` | Administrar el padrón, recibir las marcas y mostrarlas en un panel web |

Flujo del terminal:

1. Lee una **huella dactilar** por UART.
2. Identifica al trabajador contra el padrón descargado del servidor.
3. Determina si corresponde **entrada** o **salida**.
4. Guarda el evento en una **cola local en flash** (tolerante a cortes de red y de energía).
5. Lo envía al servidor por **HTTP**; si falla, lo reintenta más tarde.
6. Refleja todo el estado en una **pantalla táctil Nextion**.

---

## 2. Características

- ✅ Registro de asistencia por huella con marca de tiempo desde RTC.
- ✅ **Cola FIFO persistente** en LittleFS: los eventos sobreviven a cortes de red y reinicios.
- ✅ **Sincronización bidireccional**: descarga el padrón y consulta banderas de altas/bajas.
- ✅ Alternancia **entrada/salida por trabajador** (no un contador global).
- ✅ **Rechazo explícito** de huellas no registradas.
- ✅ Hora sincronizada por **NTP** y respaldada en un **RTC DS3231**.
- ✅ Interfaz de usuario en pantalla Nextion con indicadores de estado por color.
- ✅ Panel web de monitoreo con historial de marcas en SQLite.
- ✅ Sin `malloc()` en rutas críticas: uso de memoria predecible.
- ⚠️ Un solo terminal por instalación (el ID de huella identifica al trabajador, no al punto de acceso).

---

## 3. Arquitectura

### Arranque del terminal

```mermaid
flowchart TD
    A[Encendido] --> B[initEventQueue<br/>monta LittleFS]
    B --> C[setupRTCModule<br/>I2C + DS3231]
    C --> D[setupFingerPrintSensor<br/>UART2 + verificación de contraseña]
    D --> E[setupWifiModule<br/>credenciales desde Preferences]
    E --> F[syncServerData<br/>GET /api/sincronizar]
    F --> G[syncTimeFromNTP<br/>ajusta el RTC]
    G --> H[syncQueueWithServer<br/>vacía eventos pendientes]
    H --> I[Loop principal]
```

### Ciclo de un evento

```mermaid
sequenceDiagram
    participant U as Usuario
    participant S as Sensor
    participant E as ESP32
    participant Q as LittleFS
    participant N as Nextion
    participant A as Servidor

    U->>S: Coloca el dedo
    S->>E: fingerID
    E->>E: findWorkerIndexById(fingerID)
    alt Huella no registrada
        E->>N: "ACCESO DENEGADO" (rojo)
    else Huella válida
        E->>N: Muestra ID y nombre
        E->>E: Alterna ENT/SAL del trabajador
        E->>Q: pushEvent(id, hora, tipo)
        E->>A: POST /api/asistencia
        alt Envío correcto
            E->>Q: popEvent()
        else Envío fallido
            E->>Q: El evento permanece en cola
        end
    end
    E->>N: Limpia la pantalla
```

### Capas del firmware

| Capa | Responsabilidad | Funciones principales |
| --- | --- | --- |
| Presentación | Pantalla Nextion | `nextionCmd`, `nextionSetText`, `nextionSetColor`, `nextionPage` |
| Dominio | Reglas de acceso y eventos | `registerFingerprintEvent`, `findWorkerIndexById` |
| Sensado | Huella y tiempo | `scanFingerprint`, `getFingerprintEnroll`, `printRtcData` |
| Persistencia | Cola FIFO y credenciales | `pushEvent`, `peekEvent`, `popEvent`, `setupWifiModule` |
| Integración | HTTP con el servidor | `syncWorkersNames`, `checkFlags`, `sendEventToServer` |
| Servidor | API y panel web | `dashboard.py`: `sincronizar_empleados`, `registrar_asistencia`, `pagina_monitoreo` |

---

## 4. Hardware

| Componente | Cantidad | Notas |
| --- | --- | --- |
| ESP32 (Dev Module) | 1 | Cualquier variante con al menos 2 UART disponibles |
| Lector de huella dactilar | 1 | Compatible con `Adafruit_Fingerprint`, 57600 baudios, plantillas 1..127 |
| RTC DS3231 | 1 | Bus I2C |
| Pantalla Nextion | 1 | Modelo `<pendiente de documentar>`; requiere 4 páginas |
| Fuente 5 V | 1 | `<pendiente>` capacidad de corriente |
| PC o servidor | 1 | Ejecuta `dashboard.py`; debe estar en la misma red local |

> [!WARNING]
> El lector de huella y la Nextion no comparten bus, pero la Nextion **sí comparte UART0 con el puerto USB de programación**. Ver [Solución de problemas](#14-solución-de-problemas).

---

## 5. Conexiones

| Periférico | Señal | GPIO ESP32 | Configuración |
| --- | --- | --- | --- |
| Lector de huella | RX | `16` (`RX2_GPIO`) | `SERIAL_8N1`, 57600 baudios |
| Lector de huella | TX | `17` (`TX2_GPIO`) | `SERIAL_8N1`, 57600 baudios |
| RTC DS3231 | SDA | `21` (`SDA_GPIO`) | I2C |
| RTC DS3231 | SCL | `22` (`SCL_GPIO`) | I2C |
| Nextion | TX | UART0 (USB) | 115200 baudios |
| Nextion | RX | UART0 (USB) | 115200 baudios |

> [!IMPORTANT]
> Al programar el ESP32, **desconecta la línea TX de la Nextion** o esta recibirá el flujo de grabación. Carga con la pantalla desconectada y vuelve a conectarla al terminar.

---

## 6. Estructura del repositorio

```text
control_access_system/
├── README.md                            # Este documento
├── .gitignore                           # Exclusiones de compilación y temporales
├── control_access_system/
│   └── control_access_system.ino        # Firmware del ESP32 (sketch de Arduino)
└── dashboard/
    └── dashboard.py                     # Servidor FastAPI + panel de monitoreo HTML
```

> [!TIP]
> En Arduino, **la carpeta y el archivo `.ino` deben llamarse igual**. Si renombras el sketch, renombra también su carpeta o el IDE no lo abrirá.

---

## 7. Requisitos de software

### Terminal (firmware)

| Dependencia | Versión | Cómo obtenerla |
| --- | --- | --- |
| Arduino IDE | 2.x | <https://www.arduino.cc/en/software> |
| Core ESP32 | `3.3.0` | Gestor de tarjetas → URL `https://espressif.github.io/arduino-esp32/package_esp32_index.json` |
| Adafruit Fingerprint Sensor Library | `<pendiente>` | Library Manager |
| ArduinoJson | `7.x` | Library Manager — **la v7 es obligatoria** (`JsonDocument`) |
| RTClib | `<pendiente>` | Library Manager |
| Nextion Editor | `<pendiente>` | <https://nextion.tech/nextion-editor/> |

> [!CAUTION]
> Estas tres librerías **no vienen con el core** y deben instalarse aparte: `Adafruit_Fingerprint`, `ArduinoJson` y `RTClib`. Sin ellas el sketch no compila.

### Servidor

| Dependencia | Versión | Instalación |
| --- | --- | --- |
| Python | 3.9+ | <https://www.python.org/downloads/> |
| FastAPI | `<pendiente>` | `pip install fastapi` |
| Uvicorn | `<pendiente>` | `pip install "uvicorn[standard]"` |
| SQLite | Integrado | No requiere instalación (`asistencia.db`) |

---

## 8. Instalación

### 8.1 Terminal (ESP32)

1. **Clona el repositorio**

   ```bash
   git clone https://github.com/zracd3/control_access_system.git
   cd control_access_system
   ```

2. **Instala el core y las librerías** en el Arduino IDE: *Herramientas → Placa → Gestor de tarjetas* (`esp32`) y *Programa → Incluir librería → Gestionar librerías* para las tres dependencias de firmware.

3. **Abre el sketch**

   ```text
   Archivo → Abrir → control_access_system/control_access_system.ino
   ```

4. **Selecciona la placa y el puerto**

   ```text
   Herramientas → Placa → esp32 → ESP32 Dev Module
   Herramientas → Puerto → COM<N>
   ```

5. **Aprovisiona las credenciales WiFi** (ver [Configuración](#9-configuración)).

6. **Compila y carga** con la pantalla Nextion desconectada.

### 8.2 Servidor (FastAPI)

1. **Instala las dependencias**

   ```bash
   pip install fastapi "uvicorn[standard]"
   ```

2. **Arranca el servidor**

   ```bash
   uvicorn dashboard.dashboard:app --host 0.0.0.0 --port 8000 --reload
   ```

   > Usa `--host 0.0.0.0` para que el ESP32 pueda alcanzarlo desde la red local.

3. **Abre el panel de monitoreo**

   ```text
   http://<IP_DEL_PC>:8000/
   ```

4. **Averigua la IP del PC** y cópiala en `serverIP` del firmware:

   ```bash
   ipconfig        # Windows
   ip -4 addr      # Linux
   ```

---

## 9. Configuración

### Constantes del firmware

Todas viven en la sección `2. CONSTANTES Y DEFINICIONES` del sketch.

| Constante | Valor por defecto | Descripción |
| --- | --- | --- |
| `serverIP` | `"192.168.3.203"` | IP del servidor FastAPI |
| `serverPort` | `8000` | Puerto del servidor |
| `ntpServer` | `"pool.ntp.org"` | Servidor de hora |
| `gmtOffset_sec` | `-6 * 3600` | Zona horaria (GMT-6) |
| `MAX_WORKERS` | `51` | Máximo de trabajadores en la tabla en RAM |
| `MAX_EVENTS` | `1000` | Máximo de eventos en la cola local |
| `FINGER_BAUD` | `57600` | Baudios del lector de huella |
| `WIFI_TIMEOUT_MS` | `15000` | Espera máxima de conexión WiFi |
| `HTTP_TIMEOUT_MS` | `5000` | Espera máxima por petición HTTP |
| `SYNC_MAX_ATTEMPTS` | `20` | Reintentos de sincronización |
| `ENROLL_MAX_ATTEMPTS` | `3` | Reintentos de enrolamiento |
| `REQUIRE_SYNCED_WORKER` | `1` | `1`: rechaza huellas desconocidas. `0`: registra sin nombre |
| `DEBUG_ENABLED` | `1` | `1`: mensajes por serial. **Poner en `0` en producción** |

> [!WARNING]
> `DEBUG_ENABLED 1` envía texto de depuración por el mismo UART que la Nextion. En producción déjalo en `0` para que la pantalla no reciba texto que pueda interpretar como comandos.

### Credenciales WiFi

No están en el código: se leen de **Preferences** (namespace `credentials`).

| Clave | Descripción |
| --- | --- |
| `ssid` | Nombre de la red |
| `password` | Contraseña de la red |

Carga un sketch auxiliar para grabarlas una sola vez:

```cpp
#include <Preferences.h>

void setup() {
  Serial.begin(115200);
  Preferences prefs;
  prefs.begin("credentials", false);   // false = lectura/escritura
  prefs.putString("ssid", "<TU_SSID>");
  prefs.putString("password", "<TU_PASSWORD>");
  prefs.end();
  Serial.println("Credenciales guardadas.");
}

void loop() {}
```

> [!NOTE]
> Si `ssid` o `password` están vacíos, el firmware reporta error en `wifiState` y continúa sin red. Los eventos se acumulan en la cola local hasta que haya conexión.

### Padrón de trabajadores (servidor)

Hoy el padrón está **codificado en `dashboard.py`**:

```python
empleados_db = {
    1: "Carlos Gomez",
    2: "Ana Lopez",
    3: "Juan Perez"
}
```

La clave del diccionario es el **ID de huella**. Al agregar personal, asigna el ID con el que se enroló la huella en el sensor.

> [!IMPORTANT]
> El servidor devuelve como `id` la **clave del diccionario**, así que la clave y el ID de huella deben ser el mismo número. Si no lo son, el terminal no encontrará al trabajador y rechazará sus huellas.

### Pantalla Nextion

Debe contener **4 páginas** y los objetos listados en [Protocolo con la pantalla Nextion](#13-protocolo-con-la-pantalla-nextion).

---

## 10. Uso

### Páginas de la pantalla

| Página | Nombre | Cuándo se muestra |
| --- | --- | --- |
| `1` | Verificación | Pantalla de reposo; espera una huella |
| `2` | Sincronización | Mientras se actualizan padrón, hora y banderas |
| `3` | Enrolamiento | Durante el registro de una huella |
| `4` | Confirmación | Pide confirmar antes de enrolar |

### Comandos enviados por la pantalla

Un solo carácter por comando:

| Carácter | Macro | Acción |
| --- | --- | --- |
| `C` | `CHECK` | Sin efecto; la pantalla de verificación se refresca sola |
| `R` | `REFRESH` | Resincroniza padrón, hora y banderas; procesa altas y bajas |
| `Y` | `YES` | Confirma el enrolamiento |
| `N` | `NO` | Cancela el enrolamiento |

### Indicadores de estado

Los objetos `.bco` se pintan con estos colores (RGB565):

| Color | Valor | Significado |
| --- | --- | --- |
| Verde | `2032` | Correcto (`COL_SUCCESS`) |
| Rojo | `63488` | Error (`COL_ERROR`) |
| Ámbar | `65504` | En proceso (`COL_INPROGRESS`) |

| Objeto | Indica |
| --- | --- |
| `rtcState` | Detección del RTC |
| `sensorState` | Detección del lector de huella |
| `wifiState` | Estado de la conexión WiFi |
| `serverState` | Sincronización del padrón |
| `ntpState` | Sincronización de la hora |
| `lfsState` | Montaje del sistema de archivos |
| `addFlag` / `deleteFlag` | Banderas de alta y baja recibidas |

### Semántica de entrada y salida

El **primer** evento de cada trabajador se registra como `ENT`; a partir de ahí se alterna `ENT`/`SAL` de forma individual. El estado se reinicia al reiniciar el equipo (ver [limitaciones](#limitaciones-conocidas)).

### Enrolar y eliminar huellas desde el servidor

1. Coloca el ID a enrolar en `server_flags["addId"]` (o el ID a borrar en `deleteId`).
2. En el terminal, pulsa **Actualizar** (envía `R`).
3. La pantalla pide confirmación; al aceptar, el sensor captura la huella dos veces.

---

## 11. Interfaz con el servidor

Base: `http://<serverIP>:<serverPort>`

| Método | Ruta | Propósito | Éxito |
| --- | --- | --- | --- |
| `GET` | `/api/sincronizar` | Descarga el padrón de trabajadores | `200` |
| `GET` | `/api/sincronizarBanderas` | Consulta altas y bajas pendientes | `200` |
| `POST` | `/api/asistencia` | Envía un evento de asistencia | `200` |
| `POST` | `/api/asistencia/sincronizar_todo` | Carga masiva histórica (**no la usa el firmware actual**) | `200` |
| `GET` | `/` | Panel HTML de monitoreo | `200` |

### `GET /api/sincronizar`

Respuesta del servidor:

```json
[
  { "id": 1, "nombre": "Carlos Gomez", "huella_id": 1 },
  { "id": 2, "nombre": "Ana Lopez",    "huella_id": 2 }
]
```

El firmware usa los campos `id` y `nombre`. Solo se cargan los primeros `MAX_WORKERS` registros.

### `GET /api/sincronizarBanderas`

Respuesta del servidor:

```json
{
  "addId": [0, 0],
  "deleteId": [0, 0]
}
```

| Campo | Descripción |
| --- | --- |
| `addId` | IDs de huella a enrolar (máximo 2 por ciclo) |
| `deleteId` | IDs de huella a eliminar (máximo 2 por ciclo) |

> [!NOTE]
> El firmware solo conserva **2 IDs por arreglo** y descarta los valores `0`. Si necesitas encolar más, hazlo en ciclos sucesivos.

### `POST /api/asistencia`

Cuerpo que envía el firmware:

```json
{
  "huella_id": 2,
  "tipo": "ENT",
  "hora": "08:31,"
}
```

| Campo | Tipo | Descripción |
| --- | --- | --- |
| `huella_id` | entero | ID de huella reconocido |
| `tipo` | texto | `ENT` o `SAL` (lo pone el firmware) |
| `hora` | texto | Hora del evento. Opcional, pero **necesaria** para registrar la hora real de la marca |

Respuesta del servidor:

```json
{ "status": "ok", "guardado": true }
```

#### Normalización de lo recibido

El servidor limpia los datos antes de guardarlos, así que el firmware puede enviarlos con formato laxo:

| Recibido | Se guarda en `tipo` | Se guarda en `hora_esp32` |
| --- | --- | --- |
| `tipo="ENT"`, `hora="08:31,"` | `ENT` | `08:31` |
| `tipo="sal"`, `hora="17:45"` | `SAL` | `17:45` |
| `tipo="08:31,"` *(firmware antiguo)* | *(vacío)* | `08:31` |

Reglas aplicadas: se recorta el espacio en blanco, se elimina la coma final de la hora y el tipo se pasa a mayúsculas.

#### Compatibilidad con firmware antiguo

El firmware original enviaba la hora **dentro** del campo `tipo` (por ejemplo `"08:31,"`) y no mandaba `hora`. El servidor lo detecta con una expresión regular y reubica el valor en `hora_esp32`, de modo que **ambas versiones del firmware funcionan** sin tocar la base de datos ni reflashear equipos.

> [!TIP]
> Si más adelante quieres eliminar esa compatibilidad, borra el bloque `RE_HORA` de `dashboard.py` y anótalo como ruptura de compatibilidad en la [hoja de ruta](#16-hoja-de-ruta).

#### Datos ya guardados

Si capturaste marcas con la versión intermedia del firmware, esas filas pueden tener `ENT`/`SAL` dentro de `hora_esp32`. No se corrigen solas; revísalas con:

```sql
SELECT id, nombre, hora_esp32, tipo FROM marcas WHERE tipo IS NULL OR tipo = '';
```

---

## 12. Almacenamiento local

### Cola de eventos — LittleFS

| Propiedad | Valor |
| --- | --- |
| Archivo | `/queue_events.bin` |
| Temporal | `/queue_events.tmp` |
| Registro | 16 bytes |
| Capacidad | `MAX_EVENTS` × 16 B ≈ 16 KB |
| Política | FIFO: se envía el más antiguo y se elimina solo tras un envío exitoso |

```cpp
struct workerRegister {   // 16 bytes
  int32_t id;                  // ID de huella
  char    events[8];           // "HH:MM," + nulo
  char    eventType[4];        // "ENT" / "SAL" + nulo
};
```

Si el envío falla, el vaciado se **detiene de inmediato** y se reintenta en el siguiente ciclo, conservando el orden cronológico.

### Credenciales — Preferences

| Namespace | Clave | Tipo |
| --- | --- | --- |
| `credentials` | `ssid` | String |
| `credentials` | `password` | String |

### Servidor — SQLite

| Tabla | Contenido |
| --- | --- |
| `marcas` | Una fila por evento recibido (`huella_id`, `nombre`, `fecha_hora`, `hora_esp32`, `tipo`) |
| `marcas_historicas` | Carga masiva del endpoint `/api/asistencia/sincronizar_todo` |

El archivo `asistencia.db` se crea solo al arrancar el servidor y **ya está en `.gitignore`**: es un artefacto de ejecución, no código fuente.

`init_db()` aplica las migraciones necesarias al arrancar. Como `CREATE TABLE IF NOT EXISTS` no modifica tablas ya creadas, comprueba con `PRAGMA table_info` si falta la columna `tipo` y la agrega con `ALTER TABLE`. La migración es idempotente y no pierde filas.

---

## 13. Protocolo con la pantalla Nextion

La Nextion se controla por UART0 a 115200 baudios. **Todo comando termina en `FF FF FF`**, y eso es exactamente lo que agregan los helpers `nextionCmd()`, `nextionSetText()` y `nextionSetColor()`.

### Objetos requeridos

| Objeto | Tipo | Uso |
| --- | --- | --- |
| `date` | Texto | Fecha: `Lun, 27 Nov 2026` |
| `hour` | Texto | Hora `HH` |
| `minute` | Texto | Minutos `MM` |
| `txt1id` | Texto | ID de la huella reconocida |
| `txt1name` | Texto | Nombre del trabajador o mensaje de denegación |
| `id` | Número | ID a enrolar; su `.bco` refleja el resultado |
| `rtcState` | Cualquiera | Indicador de color |
| `sensorState` | Cualquiera | Indicador de color |
| `wifiState` | Cualquiera | Indicador de color |
| `serverState` | Cualquiera | Indicador de color |
| `ntpState` | Cualquiera | Indicador de color |
| `lfsState` | Cualquiera | Indicador de color |
| `addFlag` | Cualquiera | Indicador de color |
| `deleteFlag` | Cualquiera | Indicador de color |

### Formato de los comandos

| Acción | Formato | Ejemplo |
| --- | --- | --- |
| Cambiar de página | `page <n>` | `page 1` |
| Fijar texto | `<obj>.txt="<valor>"` | `txt1name.txt="Ana Lopez"` |
| Fijar color | `<obj>.bco=<rgb565>` | `wifiState.bco=2032` |
| Fijar valor numérico | `<obj>.val=<n>` | `id.val=7` |

> [!IMPORTANT]
> Si agregas objetos en el Nextion Editor, **deben existir con el nombre exacto** que usa el firmware. Un objeto inexistente se ignora en silencio y el indicador simplemente no cambia.

---

## 14. Solución de problemas

| Síntoma | Causa probable | Solución |
| --- | --- | --- |
| `sensorState` en rojo | Mala conexión UART o alimentación insuficiente | Revisar GPIO 16/17, cruzar RX/TX y verificar los 5 V |
| `rtcState` en rojo | DS3231 no detectado en I²C | Revisar GPIO 21/22, pull-ups y dirección `0x68` |
| `wifiState` en rojo | Credenciales ausentes o red fuera de alcance | Regrabar `ssid`/`password` en Preferences |
| `serverState` en rojo | IP/puerto incorrectos, servidor caído | Verificar `serverIP`, y que uvicorn escuche en `0.0.0.0` |
| `ntpState` en rojo | Sin salida a Internet o DNS bloqueado | Probar otro `ntpServer` o ajustar la hora a mano |
| `lfsState` en rojo | Partición LittleFS dañada | El firmware formatea al montar; si persiste, borrar la flash |
| Mensajes basura en la pantalla | `DEBUG_ENABLED` en `1` | Poner `DEBUG_ENABLED 0` |
| La pantalla no responde | TX de la Nextion conectado durante la carga | Desconectar durante la programación |
| El evento no llega al servidor | Endpoint distinto o error 4xx/5xx | Revisar el monitor serie; el evento **permanece** en la cola |
| Huellas rechazadas tras reiniciar | El padrón no se sincronizó al arrancar | Revisar `serverState`; considerar `REQUIRE_SYNCED_WORKER 0` |
| `sqlite3.OperationalError: no such column: tipo` | `asistencia.db` creada antes del cambio de esquema | Actualiza el código: `init_db()` migra sola al arrancar |
| `hora_esp32` vacío en el panel | El firmware no envió `hora` y `tipo` no era una hora | Actualizar el firmware del ESP32 |
| `hora_esp32` muestra `ENT`/`SAL` | Filas capturadas con la versión intermedia del firmware | Ver [Datos ya guardados](#datos-ya-guardados) |
| El tipo de evento no se ve en el panel | Fila antigua con `tipo` vacío | Ver [Datos ya guardados](#datos-ya-guardados) |

### Cómo leer el monitor serie

```bash
arduino-cli monitor -p COM<N> -c baudrate=115200
```

Con `DEBUG_ENABLED 0` el puerto queda **exclusivamente** para la Nextion; para depurar, trabaja con la pantalla desconectada.

---

## 15. Decisiones de diseño y limitaciones

### Decisiones

| Decisión | Motivo |
| --- | --- |
| Búsqueda del trabajador por `idWorker` y no por posición | El ID de huella no tiene por qué coincidir con el índice del arreglo |
| Estado `ENT`/`SAL` por trabajador | Un contador global marcaba salidas falsas con varios empleados |
| Rechazar huellas desconocidas por defecto | Es un control de acceso; lo seguro es denegar |
| Cola FIFO en flash en lugar de reprogramar cada registro | Evita desgaste de flash y pérdidas por apagón |
| Sin `malloc()` al desencolar | Evita fragmentación de heap en ejecución prolongada |
| Archivo temporal + `rename` al desencolar | Mantiene el uso de RAM constante sin importar el tamaño de la cola |
| Migración de esquema en `init_db()` | `CREATE TABLE IF NOT EXISTS` no modifica tablas ya creadas; sin migración el panel fallaría en instalaciones desplegadas |
| Escapado de HTML en el panel | El campo `tipo` llega de un endpoint sin autenticar y se refleja en el HTML |
| Aceptar el formato del firmware antiguo | Permite actualizar el servidor sin reflashear los equipos ya instalados |

### Limitaciones conocidas

1. **Campo `hora` con coma final en el firmware.** Envía `"08:31,"`; el servidor lo normaliza, pero conviene corregirlo en el origen.
2. **`tipo` no se valida.** El endpoint acepta cualquier texto; se escapa en el panel, pero no se restringe a `ENT`/`SAL`.
3. **`huella_id` no se valida contra el padrón.** Un ID desconocido se guarda igual, con el nombre `Desconocido`.
4. **Padrón codificado en el servidor.** `empleados_db` está en el código; no hay base de datos de empleados ni endpoint para administrarlos.
5. **Banderas estáticas.** `server_flags` vive en memoria: se pierde al reiniciar el servidor.
6. **Ventana de pérdida en `popEvent()`.** Si se corta la energía entre `remove()` y `rename()`, se pierde la cola completa.
7. **Estado `ENT`/`SAL` en RAM.** Se reinicia con el equipo; el primer toque tras un reinicio siempre es `ENT`.
8. **Máximo 2 altas y 2 bajas por ciclo.** `addId[2]` y `deleteId[2]` son fijos.
9. **`MAX_WORKERS = 51`.** El padrón en RAM no admite más trabajadores, aunque el sensor soporte 127 plantillas.
10. **Sin autenticación ni TLS.** Todo va en HTTP plano sobre la red local.
11. **IP del servidor fija.** No hay descubrimiento mDNS ni reserva DHCP.
12. **Un solo lector por equipo.** No distingue punto de acceso.

---

## 16. Hoja de ruta

### Completado

- [x] Alinear el contrato de `POST /api/asistencia` entre firmware y servidor.
- [x] Corregir el `SELECT` del panel y agregar la columna `tipo` al esquema.
- [x] Migración automática de bases de datos creadas con el esquema anterior.
- [x] Escapado de HTML en el panel (`tipo` es entrada de cliente sin autenticar).
- [x] Ignorar en Git `asistencia.db`, `__pycache__/` y entornos virtuales.

### Prioridad alta

- [ ] Validar el firmware en hardware real y registrar los resultados.
- [ ] Probar el sistema completo contra un `uvicorn` real, no solo con stubs.

### Prioridad media

- [ ] Normalizar el campo `hora` en el firmware (`HH:MM`, sin coma).
- [ ] Validar `tipo` contra `ENT`/`SAL` y `huella_id` contra el padrón.
- [ ] Persistir `server_flags`: hoy vive en memoria y se pierde al reiniciar.
- [ ] Mover `empleados_db` a SQLite, con endpoints de administración.
- [ ] Recuperación ante cortes de energía en `popEvent()`.
- [ ] Persistir el estado `ENT`/`SAL` en Preferences.

### Prioridad baja

- [ ] Autenticación por token en la API.
- [ ] Descubrimiento del servidor por mDNS.
- [ ] Soporte para más de 2 altas/bajas por ciclo.
- [ ] Diagrama de flujo del programa (heredado del `@todo` original).
- [ ] Promover el arnés de pruebas a un `tests/` versionado.

---

## 17. Flujo de trabajo con Git

Este repositorio sigue un flujo de **commits manuales y atómicos**: cada cambio con intención propia y un mensaje que explique el *por qué*.

### Ciclo habitual

```bash
# 1. Ver qué cambió
git status
git diff

# 2. Preparar solo lo que corresponde a este cambio
git add control_access_system/control_access_system.ino

# 3. Confirmar con un mensaje descriptivo
git commit -m "fix(cola): evita perder eventos al desencolar sin malloc"

# 4. Publicar
git push origin main
```

### Convención de mensajes

Formato `tipo(alcance): descripción en imperativo`:

| Tipo | Cuándo usarlo |
| --- | --- |
| `feat` | Nueva funcionalidad |
| `fix` | Corrección de un error |
| `docs` | Solo documentación |
| `refactor` | Reestructura sin cambiar comportamiento |
| `test` | Pruebas |
| `chore` | Mantenimiento, dependencias, configuración |

### Ramas sugeridas

| Rama | Propósito |
| --- | --- |
| `main` | Versión estable y desplegable |
| `dev` | Integración de trabajo en curso |
| `feat/<tema>` | Una funcionalidad aislada |
| `fix/<tema>` | Una corrección aislada |

### Antes de cada commit

- [ ] El sketch **compila** sin errores ni advertencias.
- [ ] El servidor arranca y el panel responde.
- [ ] `DEBUG_ENABLED` quedó en el valor correcto para la rama.
- [ ] `serverIP` corresponde al entorno de pruebas.
- [ ] No se está versionando `asistencia.db`.
- [ ] El `README.md` sigue describiendo lo que hace el código.

---

## 18. Contribuir

1. Abre un *issue* describiendo el problema o la propuesta antes de escribir código.
2. Crea una rama desde `dev` con el prefijo correspondiente.
3. Mantén los cambios acotados: un commit por intención.
4. Verifica que el sketch compile y que el servidor arranque; describe cómo lo probaste.
5. Abre un *pull request* enlazando el issue.

### Estilo de código

**Firmware**

- Comentarios en español, identificadores en inglés.
- Una función, una responsabilidad.
- Todo texto que se envíe a la Nextion pasa por los helpers `nextion*`.
- Nada de `malloc()` en rutas del `loop()`.
- Credenciales y direcciones IP en constantes, nunca dispersas.

**Servidor**

- Los modelos Pydantic deben reflejar **exactamente** lo que envía el firmware.
- Nada de SQL por concatenación de cadenas: siempre parámetros (`?`).
- El esquema se crea con `CREATE TABLE IF NOT EXISTS`; los cambios de esquema necesitan migración explícita.
- Todo valor que venga del cliente se escapa antes de reflejarse en el HTML.

### Pruebas

**Servidor.** Verificación manual contra el servidor real:

```bash
# Terminal 1
uvicorn dashboard.dashboard:app --host 127.0.0.1 --port 8000

# Terminal 2 — simula un evento del ESP32
curl -X POST http://127.0.0.1:8000/api/asistencia \
     -H "Content-Type: application/json" \
     -d '{"huella_id": 2, "tipo": "ENT", "hora": "08:31,"}'

# Comprueba el padrón y el panel
curl http://127.0.0.1:8000/api/sincronizar
curl http://127.0.0.1:8000/ | grep -o "08:31"
```

La marca debe quedar con `tipo = ENT` y `hora_esp32 = 08:31`. Repite el `POST` **sin** el campo `hora` y con `tipo="08:31,"` para verificar la compatibilidad con el firmware antiguo.

**Migración.** Para probar el camino de migración, crea una base sin la columna y arranca el servidor:

```bash
python -c "import sqlite3; c=sqlite3.connect('asistencia.db'); c.execute('CREATE TABLE marcas (id INTEGER PRIMARY KEY AUTOINCREMENT, huella_id INTEGER, nombre TEXT, fecha_hora TEXT, hora_esp32 TEXT)'); c.commit()"
uvicorn dashboard.dashboard:app --port 8000
python -c "import sqlite3; print([f[1] for f in sqlite3.connect('asistencia.db').execute('PRAGMA table_info(marcas)')])"
```

La última línea debe incluir `tipo`.

**Firmware.** No hay pruebas automatizadas todavía: la verificación es compilar sin advertencias y probar en banco con el monitor serie (ver [Solución de problemas](#14-solución-de-problemas)).

---

## 19. Licencia

`<Por definir — agregar el archivo LICENSE y actualizar esta sección y el badge superior.>`

---

## 20. Autor

**<Nombre del autor>**
Repositorio: <https://github.com/zracd3/control_access_system>

---

## 21. Referencias

- [Documentación del core ESP32 para Arduino](https://docs.espressif.com/projects/arduino-esp32/en/latest/)
- [Adafruit Fingerprint Sensor Library](https://github.com/adafruit/Adafruit-Fingerprint-Sensor-Library)
- [ArduinoJson](https://arduinojson.org/)
- [RTClib](https://github.com/adafruit/RTClib)
- [Nextion Instruction Set](https://nextion.tech/instruction-set/)
- [FastAPI](https://fastapi.tiangolo.com/)
- [Pydantic — modelos y validación](https://docs.pydantic.dev/latest/)
- [SQLite](https://www.sqlite.org/docs.html)
