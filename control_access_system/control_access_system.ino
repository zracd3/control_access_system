/**
 * @file control_access_system.ino
 * @brief Control de ingreso con sensor de huella, RTC y sincronizacion por WiFi (Nextion + ESP32)
 * @version MVP 1.0
 * @date Noviembre 2026
 *
 * ---------------------------------------------------------------------------
 * CORRECCIONES DE LOGICA APLICADAS EN ESTA VERSION (MVP)
 * ---------------------------------------------------------------------------
 *  [1]  getIndexUser() eliminado: mapeaba IDs de huella en grupos de 3, lo que
 *       producia un indice de trabajador incorrecto.
 *  [2]  Busqueda de trabajador por idWorker (coincidencia exacta) en lugar de
 *       asumir que fingerID - 1 es el indice de la tabla. Ademas, una huella
 *       NO registrada ahora se rechaza explicitamente (ACCESO DENEGADO).
 *  [3]  Validacion de rango antes de indexar namesTableServer[] (evita
 *       desbordamiento con IDs 0 o > MAX_WORKERS).
 *  [4]  Entrada/Salida ahora es POR TRABAJADOR (antes un unico flag global
 *       alternaba con cada huella de cualquier persona).
 *  [5]  Alta de huellas: se procesan uno o dos IDs (condicion OR y salto de
 *       slots vacios). Antes exigia que AMBOS addId[] estuvieran seteados.
 *  [6]  deserializeServerFlags(): bounds check de addId[2]/deleteId[2] y
 *       limpieza previa de los arreglos (evita datos obsoletos y overflow).
 *  [7]  sendEventToServer(): el campo "tipo" enviaba la HORA. Ahora envia el
 *       tipo de evento real (ENT/SAL) y la hora va en su propio campo.
 *  [8]  Prototipo de getFingerprintEnroll(int id) corregido (no compilaba:
 *       declarado sin parametros, definido con parametro).
 *  [9]  workerRegister.events: copia con strncpy + terminacion nula forzada.
 *  [10] popEvent(): reescrito sin malloc() (evita fragmentacion de heap) usando
 *       archivo temporal + rename.
 *  [11] initEventQueue(): ya no reporta SUCCESS cuando el montaje falla.
 *  [12] setupWifiModule(): timeout de 15 s y reporte de error si no hay
 *       credenciales (antes fallaba en silencio o esperaba infinitamente).
 *  [13] HTTPClient: timeout configurado para no bloquear el loop.
 *  [14] enrrollUserMain()/deleteUserMain(): limite de intentos y valor de
 *       retorno real (antes while infinito y siempre return true).
 *  [15] Variables y funciones muertas eliminadas (idStatus, id1, PIN_BOTON,
 *       workersNames, postWorkerEvent, cleanWorkersDataOnEEPROM,
 *       postWorkersTableToServer, adminMenu, getIndexUser, readnumber).
 *  [16] Envio a Nextion centralizado en nextionCmd()/nextionSetText().
 * ---------------------------------------------------------------------------
 */

//============================================
// 1. LIBRERIAS
//============================================
#include <Adafruit_Fingerprint.h>
#include <ArduinoJson.h>
#include <FS.h>
#include <HardwareSerial.h>
#include <HTTPClient.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <RTClib.h>
#include "time.h"
#include <Wire.h>
#include <WiFi.h>

//============================================
// 2. CONSTANTES Y DEFINICIONES
//============================================
// --- Pines ---
#define RX2_GPIO 16
#define TX2_GPIO 17
#define SDA_GPIO 21
#define SCL_GPIO 22

// --- Sensor de huella ---
#define FINGER_BAUD 57600
#define FINGER_MIN_ID 1
#define FINGER_MAX_ID 127

// --- Almacenamiento ---
#define QUEUE_FILE "/queue_events.bin"
#define QUEUE_TMP_FILE "/queue_events.tmp"
#define MAX_EVENTS 1000
#define QUEUE_COPY_CHUNK 128

// --- Tabla de trabajadores ---
#define MAX_WORKERS 51
#define MAX_CHARS_NAME 30

// --- Tamano de campos del evento ---
#define EVENTS_FIELD_SIZE 8   // "HH:MM," + nulo
#define EVENT_TYPE_SIZE 4     // "ENT"/"SAL" + nulo

// --- Politica de acceso ---
// 1 = una huella que no pertenece a un trabajador sincronizado se RECHAZA
//     (recomendado para control de acceso).
// 0 = se registra el evento de todos modos, con el nombre "(sin sincronizar)".
//     Util si el servidor no esta disponible al arrancar el equipo.
#define REQUIRE_SYNCED_WORKER 1

// --- Opciones enviadas por la Nextion (un solo caracter) ---
#define CHECK 'C'
#define REFRESH 'R'
#define YES 'Y'
#define NO 'N'

// --- Colores de estado (Nextion, RGB565) ---
#define COL_SUCCESS 2032
#define COL_ERROR 63488
#define COL_INPROGRESS 65504

// --- Comandos de la Nextion ---
#define NEXTION_END 0xFF

// --- Depuracion ---
// La Nextion comparte UART0 con el monitor serie, por lo que el texto de
// depuracion tambien llega a la pantalla. Poner en 0 para produccion y evitar
// que la Nextion interprete texto arbitrario como comandos.
#define DEBUG_ENABLED 1
#if DEBUG_ENABLED
  #define DBG(...)    Serial.print(__VA_ARGS__)
  #define DBGLN(...)  Serial.println(__VA_ARGS__)
#else
  #define DBG(...)    ((void)0)
  #define DBGLN(...)  ((void)0)
#endif

// --- Red ---
const char* serverIP = "192.168.3.203";
const int serverPort = 8000;
const char* ntpServer = "pool.ntp.org";
const long gmtOffset_sec = -6 * 3600;   // GMT-6
const int daylightOffset_sec = 0;
#define WIFI_TIMEOUT_MS 15000
#define HTTP_TIMEOUT_MS 5000

// --- Intentos maximos en sincronizacion ---
#define SYNC_MAX_ATTEMPTS 20
#define ENROLL_MAX_ATTEMPTS 3

// --- Tipos de evento ---
#define EVENT_TYPE_ENTRADA "ENT"
#define EVENT_TYPE_SALIDA "SAL"

// ==========================================
// 3. ESTRUCTURAS DE DATOS
// ==========================================
// Registro binario almacenado en la cola de LittleFS.
// Se usan tipos de ancho fijo para que el layout sea identico entre escritura
// y lectura, independientemente del padding del compilador (16 bytes).
struct workerRegister {
  int32_t id;
  char events[EVENTS_FIELD_SIZE];
  char eventType[EVENT_TYPE_SIZE];
};

struct workersNameServer {
  int idWorker;
  char workerName[MAX_CHARS_NAME];
};

// ==========================================
// 4. VARIABLES GLOBALES
// ==========================================
uint8_t totalWorkersSynced = 0;
int addId[2] = {0, 0};
int deleteId[2] = {0, 0};
unsigned long previousMillisRtc = 0;

String ssid;
String password;

workersNameServer namesTableServer[MAX_WORKERS];
// Estado por trabajador para alternar entrada/salida de forma individual.
bool lastEventWasEntrada[MAX_WORKERS];

Preferences preferences;

RTC_DS3231 rtc;
const char* daysOfTheWeek[7] = {"Dom", "Lun", "Mar", "Mie", "Jue", "Vie", "Sab"};
const char* monthsOfTheYear[12] = {"Ene", "Feb", "Mar", "Abr", "May", "Jun",
                                   "Jul", "Ago", "Sep", "Oct", "Nov", "Dic"};

HardwareSerial fingerSerial(2);
Adafruit_Fingerprint finger = Adafruit_Fingerprint(&fingerSerial);

// ==========================================
// 5. PROTOTIPOS
// ==========================================
// --- Nextion ---
void nextionCmd(const char* cmd);
void nextionSetText(const char* obj, const char* value);
void nextionSetColor(const char* obj, uint16_t color);
void nextionPage(uint8_t page);

// --- Cola de eventos ---
void initEventQueue();
bool pushEvent(int id, const char* timeEvent, const char* eventType);
bool peekEvent(workerRegister &out);
bool popEvent();
size_t getQueueSize();
void syncQueueWithServer();
bool sendEventToServer(const workerRegister &evt);

// --- Flujo principal ---
void registerFingerprintEvent(int fingerId);
void optionsMenu(char userOption);
void enrrollConfirmationMenu(char userOption);

// --- Modulos ---
void setupRTCModule();
void setupFingerPrintSensor();
void setupWifiModule();
void printRtcData();
void syncTimeFromNTP();
void syncServerData();
void checkFlags();

// --- Sensor ---
bool scanFingerprint(int &matchedId);
uint8_t getFingerprintEnroll(int id);
uint8_t deleteFingerprint(uint8_t id);

// --- Tabla de trabajadores ---
int findWorkerIndexById(int idWorker);
uint8_t syncWorkersNames();
bool deserializeWorkersNamesList(const String &rawJSON);
bool deserializeServerFlags(const String &jsonPayload);
bool enrrollUserMain(int id);
bool deleteUserMain(int id);

// ==========================================
// 6. HELPERS NEXTION
// ==========================================
/** Envia un comando crudo a la Nextion (agrega el terminador 0xFF 0xFF 0xFF). */
void nextionCmd(const char* cmd) {
  Serial.print(cmd);
  Serial.write(NEXTION_END); Serial.write(NEXTION_END); Serial.write(NEXTION_END);
}

/** Asigna el texto de un objeto Nextion: obj.txt="valor". */
void nextionSetText(const char* obj, const char* value) {
  Serial.print(obj);
  Serial.print(".txt=\"");
  Serial.print(value);
  Serial.print("\"");
  Serial.write(NEXTION_END); Serial.write(NEXTION_END); Serial.write(NEXTION_END);
}

/** Asigna el color de fondo de un objeto Nextion. */
void nextionSetColor(const char* obj, uint16_t color) {
  Serial.print(obj);
  Serial.print(".bco=");
  Serial.print(color);
  Serial.write(NEXTION_END); Serial.write(NEXTION_END); Serial.write(NEXTION_END);
}

/** Cambia la pagina activa de la Nextion. */
void nextionPage(uint8_t page) {
  Serial.print("page ");
  Serial.print(page);
  Serial.write(NEXTION_END); Serial.write(NEXTION_END); Serial.write(NEXTION_END);
  delay(10);
}

// ==========================================
// 7. SETUP
// ==========================================
void setup() {
  Serial.begin(115200);

  // No bloquear indefinidamente si no hay monitor serie conectado.
  unsigned long serialWait = millis();
  while (!Serial && (millis() - serialWait) < 3000) {
    delay(10);
  }
  delay(100);
  Serial.write(NEXTION_END); Serial.write(NEXTION_END); Serial.write(NEXTION_END);

  initEventQueue();
  setupRTCModule();
  setupFingerPrintSensor();
  setupWifiModule();
  syncServerData();
  syncTimeFromNTP();
  syncQueueWithServer();

  delay(1000);  // esperar que la pantalla cargue
  nextionPage(1);
}

// ==========================================
// 8. LOOP PRINCIPAL
// ==========================================
void loop() {
  char userOption = ' ';
  unsigned long currentMillis = millis();

  // Refrescar el reloj de la Nextion cada segundo.
  if ((currentMillis - previousMillisRtc) >= 1000) {
    previousMillisRtc = currentMillis;
    printRtcData();
  }

  int matchedId = 0;
  if (scanFingerprint(matchedId)) {
    registerFingerprintEvent(matchedId);
  } else {
    // Sin huella valida: atender comandos de la pantalla.
    if (Serial.available() > 0) {
      userOption = (char)Serial.read();
    }
    optionsMenu(userOption);
  }
}

// ==========================================
// 9. LECTURA DEL SENSOR DE HUELLA
// ==========================================
/**
 * @brief Intenta leer y verificar una huella.
 * @param matchedId [out] ID de huella reconocido (solo si retorna true).
 * @return true si se encontro una huella registrada en el sensor.
 */
bool scanFingerprint(int &matchedId) {
  uint8_t p = finger.getImage();
  if (p != FINGERPRINT_OK) return false;

  p = finger.image2Tz();
  if (p != FINGERPRINT_OK) return false;

  p = finger.fingerSearch();
  if (p != FINGERPRINT_OK) return false;

  matchedId = finger.fingerID;
  return true;
}

// ==========================================
// 10. REGISTRO DE EVENTO (ENTRADA / SALIDA)
// ==========================================
void registerFingerprintEvent(int fingerId) {
  // [2][3] Buscar al trabajador dueno de la huella por coincidencia exacta.
  int workerIndex = findWorkerIndexById(fingerId);

  if (workerIndex < 0) {
#if REQUIRE_SYNCED_WORKER
    DBG("Huella no registrada. ID: ");
    DBGLN(fingerId);
    nextionSetText("txt1id", "---");
    nextionSetText("txt1name", "ACCESO DENEGADO");
    nextionSetColor("txt1name", COL_ERROR);
    delay(2000);
    nextionSetText("txt1id", "");
    nextionSetText("txt1name", "");
    nextionSetColor("txt1name", COL_SUCCESS);
    return;
#else
    DBG("Huella sin trabajador sincronizado. ID: ");
    DBGLN(fingerId);
#endif
  }

  char idBuffer[8];
  snprintf(idBuffer, sizeof(idBuffer), "%d", fingerId);
  nextionSetText("txt1id", idBuffer);

  // [4] Entrada/salida alternada POR TRABAJADOR.
  // El primer evento de cada trabajador es ENTRADA; luego se alterna.
  bool isEntradaEvent;
  if (workerIndex >= 0) {
    nextionSetText("txt1name", namesTableServer[workerIndex].workerName);
    isEntradaEvent = !lastEventWasEntrada[workerIndex];
    lastEventWasEntrada[workerIndex] = isEntradaEvent;
  } else {
    // Sin trabajador asociado no hay estado previo que alternar.
    nextionSetText("txt1name", "(sin sincronizar)");
    isEntradaEvent = true;
  }

  const char* eventType = isEntradaEvent ? EVENT_TYPE_ENTRADA : EVENT_TYPE_SALIDA;

  // Verde para ENTRADA, ambar para SALIDA.
  nextionSetColor("txt1name", isEntradaEvent ? COL_SUCCESS : COL_INPROGRESS);

  // Hora actual desde el RTC.
  DateTime now = rtc.now();
  char workerActualTime[EVENTS_FIELD_SIZE];
  snprintf(workerActualTime, sizeof(workerActualTime), "%02d:%02d,", now.hour(), now.minute());

  // Encolar el evento y tratar de sincronizar.
  if (!pushEvent(fingerId, workerActualTime, eventType)) {
    DBGLN("No se pudo guardar el evento en la cola (llena o error de FS).");
  }
  syncQueueWithServer();

  delay(2000);

  nextionSetText("txt1id", "");
  nextionSetText("txt1name", "");
  nextionSetColor("txt1name", COL_SUCCESS);
  delay(100);
}

// ==========================================
// 11. MENU DE OPCIONES (comandos Nextion)
// ==========================================
void optionsMenu(char userOption) {
  switch (userOption) {
    case CHECK:
      // La pantalla de verificacion se refresca sola en el loop.
      break;

    case REFRESH:
      nextionPage(2);

      setupWifiModule();
      syncServerData();
      syncTimeFromNTP();
      checkFlags();
      delay(1000);

      // [5] Bajas: procesar cada ID valido de forma independiente.
      for (int i = 0; i < 2; i++) {
        if (deleteId[i] > 0) {
          deleteUserMain(deleteId[i]);
        }
      }

      // [5] Altas: basta con un ID valido (condicion OR).
      if (addId[0] > 0 || addId[1] > 0) {
        nextionPage(4);

        userOption = ' ';
        while (userOption != YES && userOption != NO) {
          if (Serial.available() > 0) {
            userOption = (char)Serial.read();
          }
          delay(10);
        }
        enrrollConfirmationMenu(userOption);
      }

      delay(1000);
      nextionPage(1);

      memset(addId, 0, sizeof(addId));
      memset(deleteId, 0, sizeof(deleteId));
      break;

    default:
      break;
  }
}

// ==========================================
// 12. CONFIRMACION DE ALTA DE HUELLAS
// ==========================================
void enrrollConfirmationMenu(char userOption) {
  if (userOption != YES) return;

  for (int i = 0; i < 2; i++) {
    if (addId[i] <= 0) continue;  // [5] saltar slots vacios

    nextionPage(3);
    Serial.print("id.val=");
    Serial.print(addId[i]);
    Serial.write(NEXTION_END); Serial.write(NEXTION_END); Serial.write(NEXTION_END);

    bool ok = enrrollUserMain(addId[i]);
    nextionSetColor("id", ok ? COL_SUCCESS : COL_ERROR);

    delay(3000);  // pausa entre huella y huella
  }
}

// ==========================================
// 13. ALTA / BAJA DE HUELLAS
// ==========================================
bool enrrollUserMain(int id) {
  if (id < FINGER_MIN_ID || id > FINGER_MAX_ID) {
    DBGLN("ID de huella fuera de rango.");
    return false;
  }

  // [14] Limite de intentos para no quedar atrapado en un while infinito.
  for (int attempt = 1; attempt <= ENROLL_MAX_ATTEMPTS; attempt++) {
    DBG("Intento de enrolamiento ");
    DBG(attempt);
    DBG("/");
    DBG(ENROLL_MAX_ATTEMPTS);
    DBG(" - ID #");
    DBGLN(id);

    if (getFingerprintEnroll(id) == FINGERPRINT_OK) {
      return true;
    }
    delay(1000);
  }

  DBGLN("No se pudo enrolar la huella.");
  return false;
}

bool deleteUserMain(int id) {
  if (id < FINGER_MIN_ID || id > FINGER_MAX_ID) {
    DBGLN("ID de huella fuera de rango.");
    return false;
  }

  DBG("Eliminando huella ID #");
  DBGLN(id);

  // [14] Retornar el resultado real en lugar de true siempre.
  return deleteFingerprint((uint8_t)id) == FINGERPRINT_OK;
}

// ==========================================
// 14. SENSOR: ENROLAMIENTO Y BORRADO
// ==========================================
uint8_t getFingerprintEnroll(int id) {
  uint8_t p = finger.getImage();
  unsigned long startWait = millis();

  // --- Primera captura ---
  while (p != FINGERPRINT_OK) {
    if (millis() - startWait > 30000) {
      DBGLN("Tiempo de espera agotado (primera captura).");
      return p;
    }
    p = finger.getImage();
    if (p == FINGERPRINT_NOFINGER) {
      DBG(".");
      delay(100);
    }
  }
  DBGLN();
  p = finger.image2Tz(1);
  if (p != FINGERPRINT_OK) {
    DBGLN("Error al convertir la primera imagen.");
    return p;
  }

  // --- Retirar el dedo ---
  DBGLN("Retire el dedo...");
  delay(1000);
  startWait = millis();
  while (finger.getImage() != FINGERPRINT_NOFINGER) {
    if (millis() - startWait > 10000) {
      DBGLN("El dedo no se retiro a tiempo.");
      return FINGERPRINT_IMAGEFAIL;
    }
    delay(50);
  }

  // --- Segunda captura ---
  DBGLN("Coloque el mismo dedo otra vez...");
  p = finger.getImage();
  startWait = millis();
  while (p != FINGERPRINT_OK) {
    if (millis() - startWait > 30000) {
      DBGLN("Tiempo de espera agotado (segunda captura).");
      return p;
    }
    p = finger.getImage();
    if (p == FINGERPRINT_NOFINGER) {
      DBG(".");
      delay(100);
    }
  }
  DBGLN();
  p = finger.image2Tz(2);
  if (p != FINGERPRINT_OK) {
    DBGLN("Error al convertir la segunda imagen.");
    return p;
  }

  // --- Crear modelo ---
  p = finger.createModel();
  if (p != FINGERPRINT_OK) {
    DBGLN(p == FINGERPRINT_ENROLLMISMATCH
                     ? "Las huellas no coinciden."
                     : "Error al crear el modelo.");
    return p;
  }

  // --- Guardar modelo ---
  p = finger.storeModel(id);
  if (p == FINGERPRINT_OK) {
    DBG("Huella guardada con exito en el ID #");
    DBGLN(id);
  } else {
    DBGLN("Error al guardar la huella en el sensor.");
  }
  return p;
}

uint8_t deleteFingerprint(uint8_t id) {
  uint8_t p = finger.deleteModel(id);
  DBGLN(p == FINGERPRINT_OK ? "Huella borrada." : "Error al borrar la huella.");
  return p;
}

// ==========================================
// 15. RTC
// ==========================================
void printRtcData() {
  DateTime now = rtc.now();

  char bufferDate[24];
  char bufferHour[4];
  char bufferMinute[4];

  snprintf(bufferDate, sizeof(bufferDate), "%s, %02d %s %d",
           daysOfTheWeek[now.dayOfTheWeek()], now.day(),
           monthsOfTheYear[now.month() - 1], now.year());
  snprintf(bufferHour, sizeof(bufferHour), "%02d", now.hour());
  snprintf(bufferMinute, sizeof(bufferMinute), "%02d", now.minute());

  nextionSetText("date", bufferDate);
  nextionSetText("hour", bufferHour);
  nextionSetText("minute", bufferMinute);
}

void setupRTCModule() {
  Wire.begin(SDA_GPIO, SCL_GPIO);

  if (!rtc.begin()) {
    DBGLN("RTC no detectada.");
    nextionSetColor("rtcState", COL_ERROR);
    return;  // [fix] continuar en lugar de bloquear el arranque con while(1)
  }
  nextionSetColor("rtcState", COL_SUCCESS);
}

// ==========================================
// 16. SENSOR DE HUELLA - SETUP
// ==========================================
void setupFingerPrintSensor() {
  fingerSerial.begin(FINGER_BAUD, SERIAL_8N1, RX2_GPIO, TX2_GPIO);
  finger.begin(FINGER_BAUD);
  delay(5);

  if (finger.verifyPassword()) {
    DBGLN("Sensor de huella detectado.");
    nextionSetColor("sensorState", COL_SUCCESS);
  } else {
    DBGLN("Sensor de huella NO detectado.");
    nextionSetColor("sensorState", COL_ERROR);
  }
}

// ==========================================
// 17. WIFI
// ==========================================
void setupWifiModule() {
  preferences.begin("credentials", true);  // true = solo lectura
  ssid = preferences.getString("ssid", "");
  password = preferences.getString("password", "");
  preferences.end();

  // [12] Reportar el problema en lugar de fallar en silencio.
  if (ssid.isEmpty() || password.isEmpty()) {
    DBGLN("Credenciales WiFi no configuradas en Preferences.");
    nextionSetColor("wifiState", COL_ERROR);
    return;
  }

  if (WiFi.status() == WL_CONNECTED) {
    nextionSetColor("wifiState", COL_SUCCESS);
    return;
  }

  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid.c_str(), password.c_str());

  // [12] Timeout finito en lugar de espera infinita.
  unsigned long startAttempt = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - startAttempt) < WIFI_TIMEOUT_MS) {
    nextionSetColor("wifiState", COL_INPROGRESS);
    delay(500);
  }

  if (WiFi.status() == WL_CONNECTED) {
    DBG("WiFi conectado. IP: ");
    DBGLN(WiFi.localIP());
    nextionSetColor("wifiState", COL_SUCCESS);
  } else {
    DBGLN("No se pudo conectar al WiFi (timeout).");
    nextionSetColor("wifiState", COL_ERROR);
  }
}

// ==========================================
// 18. TABLA DE TRABAJADORES
// ==========================================
/** @return indice en namesTableServer cuyo idWorker coincide, o -1 si no existe. */
int findWorkerIndexById(int idWorker) {
  for (int i = 0; i < totalWorkersSynced; i++) {
    if (namesTableServer[i].idWorker == idWorker) {
      return i;
    }
  }
  return -1;
}

/**
 * @brief Descarga la lista de trabajadores desde el servidor.
 * @return codigo HTTP de la peticion (200 = exito).
 */
uint8_t syncWorkersNames() {
  if (WiFi.status() != WL_CONNECTED) {
    return 0;
  }

  HTTPClient http;
  char urlBuffer[100];
  snprintf(urlBuffer, sizeof(urlBuffer), "http://%s:%d/api/sincronizar", serverIP, serverPort);

  http.begin(urlBuffer);
  http.setTimeout(HTTP_TIMEOUT_MS);  // [13]
  int httpResponseCode = http.GET();

  if (httpResponseCode == 200) {
    String payload = http.getString();
    if (!deserializeWorkersNamesList(payload)) {
      DBGLN("Error al parsear la lista de trabajadores.");
    }
  } else {
    DBG("GET /api/sincronizar fallo. Codigo: ");
    DBGLN(httpResponseCode);
  }

  http.end();
  return (uint8_t)httpResponseCode;
}

/** @brief Llena namesTableServer[] a partir del JSON del servidor. */
bool deserializeWorkersNamesList(const String &rawJSON) {
  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, rawJSON);

  if (error) {
    DBG("Error de deserializacion JSON: ");
    DBGLN(error.c_str());
    return false;
  }

  JsonArray arr = doc.as<JsonArray>();
  if (arr.isNull()) {
    DBGLN("El JSON recibido no es un arreglo.");
    return false;
  }

  int cantidadRecibida = arr.size();
  totalWorkersSynced = (cantidadRecibida > MAX_WORKERS) ? MAX_WORKERS : cantidadRecibida;

  for (int i = 0; i < totalWorkersSynced; i++) {
    JsonObject objectWorker = arr[i];

    const char* nam = objectWorker["nombre"] | "Desconocido";
    int index = objectWorker["id"] | 0;

    strlcpy(namesTableServer[i].workerName, nam, sizeof(namesTableServer[i].workerName));
    namesTableServer[i].idWorker = index;
    lastEventWasEntrada[i] = false;  // el primer evento de cada trabajador es ENTRADA
  }

  // Limpiar entradas sobrantes de una sincronizacion anterior.
  for (int i = totalWorkersSynced; i < MAX_WORKERS; i++) {
    namesTableServer[i].idWorker = 0;
    namesTableServer[i].workerName[0] = '\0';
    lastEventWasEntrada[i] = false;
  }

  DBG("Trabajadores sincronizados: ");
  DBGLN(totalWorkersSynced);
  return true;
}

void syncServerData() {
  int tryCounter = 0;
  int code = 0;

  while ((code = syncWorkersNames()) != 200 && tryCounter < SYNC_MAX_ATTEMPTS) {
    nextionSetColor("serverState", COL_INPROGRESS);
    delay(500);
    tryCounter++;
  }

  nextionSetColor("serverState", (code == 200) ? COL_SUCCESS : COL_ERROR);
}

// ==========================================
// 19. BANDERAS DEL SERVIDOR (altas/bajas remotas)
// ==========================================
void checkFlags() {
  if (WiFi.status() != WL_CONNECTED) return;

  HTTPClient http;
  char url[120];
  snprintf(url, sizeof(url), "http://%s:%d/api/sincronizarBanderas", serverIP, serverPort);

  http.begin(url);
  http.setTimeout(HTTP_TIMEOUT_MS);
  int httpCode = http.GET();

  if (httpCode == 200) {
    String payload = http.getString();
    deserializeServerFlags(payload);
  } else {
    DBG("GET /api/sincronizarBanderas fallo. Codigo: ");
    DBGLN(httpCode);
  }
  http.end();
}

bool deserializeServerFlags(const String &jsonPayload) {
  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, jsonPayload);

  if (error) {
    DBG("Error de deserializacion de banderas: ");
    DBGLN(error.c_str());
    return false;
  }

  // [6] Limpiar antes de llenar para no arrastrar datos de la ronda anterior.
  memset(addId, 0, sizeof(addId));
  memset(deleteId, 0, sizeof(deleteId));

  JsonArray addArray = doc["addId"];
  JsonArray deleteArray = doc["deleteId"];

  // [6] Bounds check: nunca escribir mas alla de addId[2] / deleteId[2].
  int indexAdd = 0;
  for (JsonVariant v : addArray) {
    if (indexAdd >= 2) break;
    int idValue = v.as<int>();
    if (idValue > 0) {
      addId[indexAdd++] = idValue;
      nextionSetColor("addFlag", COL_SUCCESS);
    }
  }

  int indexDel = 0;
  for (JsonVariant v : deleteArray) {
    if (indexDel >= 2) break;
    int idValue = v.as<int>();
    if (idValue > 0) {
      deleteId[indexDel++] = idValue;
      nextionSetColor("deleteFlag", COL_SUCCESS);
    }
  }

  return true;
}

// ==========================================
// 20. NTP
// ==========================================
void syncTimeFromNTP() {
  configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);

  struct tm timeinfo;
  int tryCounter = 0;
  bool timeOk = false;

  while (tryCounter < SYNC_MAX_ATTEMPTS) {
    if (getLocalTime(&timeinfo, 1000)) {  // 1 s por intento
      timeOk = true;
      break;
    }
    nextionSetColor("ntpState", COL_INPROGRESS);
    tryCounter++;
  }

  if (!timeOk) {
    DBGLN("No se pudo sincronizar la hora por NTP.");
    nextionSetColor("ntpState", COL_ERROR);
    if (rtc.lostPower()) {
      // Fecha de arranque conocida para que los eventos no queden sin fecha.
      rtc.adjust(DateTime(2000, 1, 1, 0, 0, 0));
    }
    return;
  }

  rtc.adjust(DateTime(1900 + timeinfo.tm_year,
                      1 + timeinfo.tm_mon,
                      timeinfo.tm_mday,
                      timeinfo.tm_hour,
                      timeinfo.tm_min,
                      timeinfo.tm_sec));
  nextionSetColor("ntpState", COL_SUCCESS);
}

// ==========================================
// 21. COLA DE EVENTOS EN LITTLEFS (FIFO)
// ==========================================
void initEventQueue() {
  // [11] No reportar exito si el montaje falla.
  if (!LittleFS.begin(true)) {
    DBGLN("Error montando LittleFS.");
    nextionSetColor("lfsState", COL_ERROR);
    return;
  }
  nextionSetColor("lfsState", COL_SUCCESS);
}

/** @brief Agrega un evento al final de la cola. */
bool pushEvent(int id, const char* timeEvent, const char* eventType) {
  if (getQueueSize() >= MAX_EVENTS) {
    DBGLN("Cola de eventos llena (limite alcanzado).");
    return false;
  }

  File file = LittleFS.open(QUEUE_FILE, FILE_APPEND);
  if (!file) {
    DBGLN("No se pudo abrir la cola para escritura.");
    return false;
  }

  workerRegister record;
  memset(&record, 0, sizeof(record));  // [9] limpiar para garantizar nulos
  record.id = id;
  strncpy(record.events, timeEvent, sizeof(record.events) - 1);
  strncpy(record.eventType, eventType, sizeof(record.eventType) - 1);

  size_t written = file.write((const uint8_t*)&record, sizeof(record));
  file.close();

  if (written != sizeof(record)) {
    DBGLN("Escritura incompleta en la cola.");
    return false;
  }

  DBG("Evento en cola -> ID: ");
  DBG(id);
  DBG(" | ");
  DBG(timeEvent);
  DBGLN(eventType);
  return true;
}

/** @brief Lee el primer evento de la cola sin eliminarlo. */
bool peekEvent(workerRegister &out) {
  if (!LittleFS.exists(QUEUE_FILE)) return false;

  File file = LittleFS.open(QUEUE_FILE, FILE_READ);
  if (!file) return false;

  if (file.size() < sizeof(workerRegister)) {
    file.close();
    return false;
  }

  size_t readBytes = file.read((uint8_t*)&out, sizeof(workerRegister));
  file.close();
  return readBytes == sizeof(workerRegister);
}

/**
 * @brief Elimina el primer evento de la cola.
 * [10] Reescrito sin malloc(): copia el resto a un archivo temporal por
 * bloques y luego reemplaza el original.
 */
bool popEvent() {
  if (!LittleFS.exists(QUEUE_FILE)) return false;

  File src = LittleFS.open(QUEUE_FILE, FILE_READ);
  if (!src) return false;

  size_t totalBytes = src.size();
  size_t recordSize = sizeof(workerRegister);

  if (totalBytes < recordSize) {
    src.close();
    LittleFS.remove(QUEUE_FILE);
    return true;
  }

  // Si era el unico evento, basta con borrar el archivo.
  if (totalBytes == recordSize) {
    src.close();
    return LittleFS.remove(QUEUE_FILE);
  }

  // Copiar los eventos restantes a un archivo temporal.
  File tmp = LittleFS.open(QUEUE_TMP_FILE, FILE_WRITE);
  if (!tmp) {
    src.close();
    DBGLN("No se pudo crear el archivo temporal de la cola.");
    return false;
  }

  src.seek(recordSize);

  uint8_t buffer[QUEUE_COPY_CHUNK];
  while (src.available()) {
    size_t n = src.read(buffer, sizeof(buffer));
    if (n == 0) break;
    if (tmp.write(buffer, n) != n) {
      src.close();
      tmp.close();
      LittleFS.remove(QUEUE_TMP_FILE);
      DBGLN("Error copiando la cola al archivo temporal.");
      return false;
    }
  }

  src.close();
  tmp.close();

  // Reemplazar el original.
  LittleFS.remove(QUEUE_FILE);
  if (!LittleFS.rename(QUEUE_TMP_FILE, QUEUE_FILE)) {
    DBGLN("Error al reemplazar la cola.");
    return false;
  }
  return true;
}

/** @return cantidad de eventos almacenados en la cola. */
size_t getQueueSize() {
  if (!LittleFS.exists(QUEUE_FILE)) return 0;

  File file = LittleFS.open(QUEUE_FILE, FILE_READ);
  if (!file) return 0;

  size_t count = file.size() / sizeof(workerRegister);
  file.close();
  return count;
}

// ==========================================
// 22. SINCRONIZACION DE LA COLA CON EL SERVIDOR
// ==========================================
void syncQueueWithServer() {
  size_t pendientes = getQueueSize();
  if (pendientes == 0) return;

  DBG("Vaciando cola (");
  DBG(pendientes);
  DBGLN(" eventos)...");

  workerRegister record;
  while (peekEvent(record)) {
    if (!sendEventToServer(record)) {
      DBGLN("Envio fallido. Se reintentara mas tarde.");
      break;  // detener el vaciado y reintentar despues
    }

    DBG("Evento enviado (ID: ");
    DBG(record.id);
    DBGLN("). Eliminando de la cola...");
    popEvent();
  }
}

bool sendEventToServer(const workerRegister &evt) {
  if (WiFi.status() != WL_CONNECTED) return false;

  HTTPClient http;
  char url[120];
  snprintf(url, sizeof(url), "http://%s:%d/api/asistencia", serverIP, serverPort);

  http.begin(url);
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.addHeader("Content-Type", "application/json");

  // [7] Enviar tipo de evento real y la hora en campos separados.
  JsonDocument doc;
  doc["huella_id"] = evt.id;
  doc["tipo"] = evt.eventType;
  doc["hora"] = evt.events;

  String jsonString;
  serializeJson(doc, jsonString);

  int httpResponseCode = http.POST(jsonString);
  http.end();

  if (httpResponseCode == 200 || httpResponseCode == 201) {
    return true;
  }

  DBG("POST /api/asistencia fallo. Codigo: ");
  DBGLN(httpResponseCode);
  return false;
}
