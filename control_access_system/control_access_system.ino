/**
  * @file SensorHuellaConRTC.ino
  * @brief Prueba general del sensor de huella y RTC para un control de ingreso
  * @date Junio 2026
  * @todo Ciclo de intentos para enviar lista de asistencia al servidor 26/06/26
          Funcion para solicitar la eliminacion del conjunto de huellas perteneciente a un empleado dado (ESP32 y FASTAPI) 26/06/26
          Diagrama de flujo sobre el funcionamiento del porgrama 26/06/26

          GITHUB

*/

//============================================
// 1. LIBRERIAS
//============================================
//#include <Arduino.h> //solo si el código funciona fuera del .ino
#include <Adafruit_Fingerprint.h>
#include <ArduinoJson.h> // Asegúrate de tener esta librería instalada
#include <FS.h>
#include <HardwareSerial.h> //Sensor de huellas y NextionDisplay
#include <HTTPClient.h>
#include <LittleFS.h>
#include <Preferences.h> //EEPROM
#include <RTClib.h>
#include "time.h"
#include <Wire.h>   //Necesario para RTC
#include <WiFi.h> 

//============================================
// 2. CONSTANTES Y DEFINICIONES
//============================================
//PINES
#define RX2_GPIO 16
#define TX2_GPIO 17
#define SDA_GPIO 21
#define SCL_GPIO 22
#define FINGER_BAUD 57600
//CONSTANTES
#define ADMIN_ID 1
#define NAMESPACE "workersReg"
#define KEY "attendance"
#define QUEUE_FILE "/queue_events.bin"
//OPCIONES
#define ADD 'A'
#define DELETE 'B' //sin uso (borrar hasta el final)________________________________________
#define CHECK 'C'
#define ADMIN 'D'
#define OUT 'O'
#define MENU 'M'
#define REFRESH 'R'
#define YES 'Y'
#define NO 'N'
//LIMITES DE CARACTERES
#define MAX_WORKERS 51
#define MAX_CHARS_ID 12   //Ej. CURP
#define MAX_CHARS_TIME_EVENTS 40    //Ej. HH:MM, *6
#define MAX_CHARS_TIME 8
#define MAX_CHARS_NAME 30
#define MAX_EVENTS 1000
//ESTADOS DE LEDS
#define SUCCESS 2032
#define ERROR 63488
#define INPROGRESS 65504

// ==========================================
// 3. ESTRUCTURAS DE DATOS (Structs)
// ==========================================
struct workerRegister{
  int id;
  char events[6] = "";
};

struct workersNameServer{
  int idWorker;
  char workerName[MAX_CHARS_NAME];
};

// ==========================================
// 4. VARIABLES GLOBALES E INSTANCIAS
// ==========================================
uint8_t id;
uint8_t lastIdRegistered = 255;
uint8_t totalWorkersSynced = 0;
int addId[2] = {0, 0};
int deleteId[2] = {0, 0};
bool idStatus; 
bool id1 = 0; //1: entrada 0:salida
unsigned long previousMillis = 0;
String workersNames = " ";

//Datos de red en EEPROM
String ssid;
String password;
//const char* serverIP = "192.168.3.14"; //PC ESCRITORIO
const char* serverIP = "192.168.3.203";//LAPTOP
const int PIN_BOTON = 0; //Boton de BOOT

//CONFIGURACION DE NTC
const char* ntpServer = "pool.ntp.org";
const long gmtOffset_sec = -6*3600; //-6 horas en segundos GMT-6
const int daylightOffset_sec = 0;


//INSTANCIA DE TABLA DE DATOS
workerRegister workerEvent;
workersNameServer namesTableServer[MAX_WORKERS];

//INSTANCIA DE EEPROM
Preferences preferences;

//SETUP DEL RTC
RTC_DS3231 rtc;
char daysOfTheWeek[7][4] = {"Dom", "Lun", "Mar", "Mie", "Jue", "Vie", "Sab"};
char monthsOfTheYear[12][4] = {"Ene", "Feb", "Mar", "Abr", "May", "Jun", "Jul", "Ago", "Sep", "Oct", "Nov", "Dic"};

//SETUP DEL SENSOR DE HUELLA
HardwareSerial fingerSerial(2);
Adafruit_Fingerprint finger = Adafruit_Fingerprint(&fingerSerial);

// ==========================================
// 5. PROTOTIPOS DE FUNCIONES (Declaraciones)
// ==========================================
char readSerialData();
int getIndexUser(uint8_t lastIdRegistered);

uint8_t readnumber(void);
uint8_t getFingerprintEnroll();
uint8_t deleteFingerprint(uint8_t id);
uint8_t getFingerprintID();
uint8_t syncWorkersNames();

//void addWorkerEvents(int IndexUser);
void initEventQueue();
bool pushEvent(int id, const char* timeEvent);
bool peekEvent(workerRegister &workerEvent);
bool popEvent();
size_t getQueueSize();
void syncQueueWithServer();
bool sendEventToServer(const workerRegister &workerEvent);

void adminMenu();
void writeTableOnEEPROM();
void printRtcData();
void optionsMenu(char userOption);
void setupRTCModule();
void setupFingerPrintSensor();
// void loadDataFromFlashMemory();
void setupWifiModule();
void syncServerData();
void syncTimeFromNTP();
void checkFlags();
void enrrollConfirmationMenu(char userOption);

bool deserializeWorkersNamesList(String rawJSON);
bool deserializeServerFlags(String JsonPayload);
bool cleanWorkersDataOnEEPROM(int IndexUser);
bool postWorkersTableToServer();
bool enrrollUserMain(int id);
bool deleteUserMain(int id);

void setup() {
  Serial.begin(115200);
   
  //mantener INICIO
  while (!Serial); // wait for serial port to connect. Needed for native USB
  delay(100);
  Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF); //Reiniciar la lectura de comandos para la Nextion
  //mantener FIN

  initEventQueue();
  setupRTCModule();
  setupFingerPrintSensor();
  setupWifiModule();
  syncServerData();
  syncTimeFromNTP();

  syncQueueWithServer();
  
  delay(1000); //Esperar que la pantalla cargue y el buffer del serial se descargue

  Serial.print("page 1");
  Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
  delay(10);
}

void loop() {
  char userOption = ' ';
  int IndexUser = 0;  
  unsigned long currentMillis = millis();

  if ((currentMillis - previousMillis) >= 1000){
    previousMillis = currentMillis;
    printRtcData();
  }
  
  if(getFingerprintID() != true){
    if (Serial.available() > 0){
      userOption = Serial.read();
    }
    optionsMenu(userOption);
  }
  else{
    //IndexUser = getIndexUser(lastIdRegistered);
    //addWorkerEvents(IndexUser);
    
    delay(50); // Esperar que la pantalla cargue y el buffer del serial se descargue
    
    Serial.print("txt1id.txt=\"");
    Serial.print(lastIdRegistered);
    Serial.print("\"");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);

    Serial.print("txt1name.txt=\"");
    Serial.print(namesTableServer[lastIdRegistered-1].workerName);
    Serial.print("\"");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);

    DateTime now = rtc.now();
    char workerActualTime[MAX_CHARS_TIME] = "";
    snprintf(workerActualTime, sizeof(workerActualTime),"%02d:%02d", now.hour(), now.minute());

    pushEvent(lastIdRegistered, workerActualTime);
    syncQueueWithServer();
    //if (!postWorkersTableToServer())
    //  writeTableOnEEPROM();
      
    delay(2000);

    //Limpiar datos
    Serial.print("txt1id.txt=\" \"");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);

    Serial.print("txt1name.txt=\" \"");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    delay(100);
  }
}

void optionsMenu(char userOption){
  switch(userOption){
    case CHECK:
      //userOption = readSerialData();    
      break;
    case ADMIN:
    /*
      //Serial.println("Entrando al menu de Administrador...");
      Serial.print("txt1.txt=\"Coloque su huella para verificar acceso\"");
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      while(getFingerprintID() != true){
        delay(100);
      }
      IndexUser = getIndexUser(lastIdRegistered);
      if (IndexUser == 1){
        Serial.println("Acceso aprobado...");
        adminMenu();
      }
      else{
        Serial.println("Acceso denegado...");
      }
      break;
    case ADD:
      getFingerprintEnroll();
    */
      break;
    case REFRESH:
      /*Serial.print("date.bco=");
      Serial.print(SUCCESS);
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      delay(500);
      Serial.print("date.bco=");
      Serial.print(65535); //BLANCO(DEFAULT)
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      delay(1000);*/

      Serial.print("page 2");
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      //---SINCRONIZAR/ACTUALIZAR DATOS---
      setupWifiModule();
      syncServerData();
      syncTimeFromNTP();
      checkFlags();
      delay(1000);
      
      if (deleteId[0] > 0 && deleteId[1] > 0){
        for (int i=0; i<2; i++){
          deleteUserMain(deleteId[i]);
        }
      }

      if (addId[0] > 0 && addId[1] > 0){
        Serial.print("page 4");
        Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
        userOption = ' ';
        while (userOption != YES && userOption != NO){
          if (Serial.available() > 0){
            userOption = Serial.read();
          }
        }
        enrrollConfirmationMenu(userOption);
      }
      delay(1000);
      //---Al finalizar volver a la pantalla de check
      Serial.print("page 1");
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      delay(10);
      memset(addId, 0, sizeof(addId));
      memset(deleteId, 0, sizeof(deleteId));
      //userOption = ' ';
      break;
    default:
      //Serial.print("Opcion invalida o dato basura!");
      //Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      break;
  }
} 

void enrrollConfirmationMenu(char userOption){
  switch(userOption){
    case YES:
      for (int i=0; i<2; i++){       
        Serial.print("page 3");
        Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
        Serial.print("id.val=");Serial.print(addId[i]);
        Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
        //CORREGIR EL BOTON DE ATRAS ---------------------- CAMBIAR POR UNA CONFIRMACIÓN ANTES, SI SÍ, SE PROSIGUE A AÑADIR HUELAS
                                                                                              //SI NO, SE REGRESA AL MENU CHECK
        if (enrrollUserMain(addId[i]) != true){
          Serial.print("id.bco=");
          Serial.print(ERROR);
          Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
        }
        else{
          Serial.print("id.bco=");
          Serial.print(SUCCESS);
          Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
        }
        delay(3000); //Esperar 3 segundos entre huella y huella 
      }  
      break;
    case NO:
        //No hace nada
      break;
    default:
        //Serial.print("Opcion invalida o dato basura!");
        //Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      break;
  }
}

//FUNCION PARA OBTENER ID DEL SENSOR DE HUELLA
uint8_t getFingerprintID() {
  uint8_t p = finger.getImage();
  switch (p) {
  case FINGERPRINT_OK:
    //Serial.println("Imagen tomada");
    break;
  case FINGERPRINT_NOFINGER:
    //Serial.println("No se detecta huella");
    return p;
  case FINGERPRINT_PACKETRECIEVEERR:
    //Serial.println("Error de comunicacion");
    return p;
  case FINGERPRINT_IMAGEFAIL:
    //Serial.println("Error de imagen");
    return p;
  default:
    //Serial.println("Error desconocido");
    return p;
  }

  // OK success!

  p = finger.image2Tz();
  switch (p) {
  case FINGERPRINT_OK:
    //Serial.println("Imagen convertida");
    break;
  case FINGERPRINT_IMAGEMESS:
    //Serial.println("Imagen muy borrosa");
    return p;
  case FINGERPRINT_PACKETRECIEVEERR:
    //Serial.println("Error de comunicacion");
    return p;
  case FINGERPRINT_FEATUREFAIL:
    //Serial.println("No se reconocen caracteristicas dactilares");
    return p;
  case FINGERPRINT_INVALIDIMAGE:
    //Serial.println("No se reconocen caracteristicas dactilares");
    return p;
  default:
    //Serial.println("Error desconocido");
    return p;
  }

  // OK converted!
  p = finger.fingerSearch();
  if (p == FINGERPRINT_OK) {
    //Serial.println("\nCoincidencia encontrada!");
  } else if (p == FINGERPRINT_PACKETRECIEVEERR) {
    //Serial.println("Error de comunicacion");
    return p;
  } else if (p == FINGERPRINT_NOTFOUND) {
    //Serial.println("No se encontro coincidencia");
    return p;
  } else {
    //Serial.println("Error desconocido");
    return p;
  }
  /*
  // found a match!
  Serial.print("Se encontro ID#");
  Serial.print(finger.fingerID);
  Serial.print(" con una confianza de ");
  Serial.println(finger.confidence);*/

  lastIdRegistered = finger.fingerID;

  return true;
}

//LECTURA DE UN SOLO DATO CHAR EN SERIAL
char readSerialData(){
  while(Serial.available() == 0){
    delay(10);
  }
  char userInput = Serial.read();

  while(Serial.available() > 0) {   
  Serial.read(); // Vacía cualquier residuo como el salto de línea
  }
  return userInput;
}

//CICLO DE EJECUCION PAAR INSCRIBIR UN NUEVO USUARIO
bool enrrollUserMain(int id){
  /*Serial.println("Listo para el registro de huella!");
  Serial.println("Por favor, ingrese el ID # (del 1 hasta 127) con el que desea GUARDAR"
                 " la huella");*/
  //id = readnumber();
  if (id == 0) { // ID #0 not allowed, try again!
    return false;
  }
  Serial.print("Enrolling ID #");
  Serial.print(id);
  Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);

  while (!getFingerprintEnroll(id))
    ;
  return true;
}

//FUNCION PARA ELIMINAR UNA HUELLA (ID)
bool deleteUserMain(int id){
  //Serial.println("\nEliminar huella...");
  //Serial.println("Por favor, ingresa el ID # (del 1 hasta 127) que desea ELIMINAR");

  //Agregar comprobación de usuario retornado el nombre de a quién le pertenece la id

  //id = readnumber();
  if (id == 0) { // ID #0 not allowed, try again!
    return false;
  }
  Serial.print("ELIMINANDO huella con ID #");
  Serial.print(id);
  Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);

  deleteFingerprint(id);
  return true;
}

/*
//AGREGAR DATOS A TABLA DE ASISTENCIA
void addWorkerEvents(int IndexUser = 0){
  DateTime now = rtc.now();
  char* workerId = workersTable[IndexUser-1].id;  
  char* workerEvents = workersTable[IndexUser-1].events;
  char workerActualTime[MAX_CHARS_TIME] = "";
  
  snprintf(workerId, sizeof(workerId), "%02d", IndexUser);
  snprintf(workerActualTime, sizeof(workerActualTime),"%02d:%02d,", now.hour(), now.minute());
 
  // workersTable[lastIdRegistered-1].events += now.hour();
  // workersTable[lastIdRegistered-1].events += ':';
  // workersTable[lastIdRegistered-1].events += now.minute();
  // workersTable[lastIdRegistered-1].events += ',';

  strncat(workerEvents, workerActualTime, MAX_CHARS_TIME_EVENTS - strlen(workerEvents) - 1);
  // Serial.print("Huella con ID #");
  // Serial.print(lastIdRegistered);
  // Serial.print(" correspondiente al trabajador #");
  // Serial.print(IndexUser);
  // Serial.print(" - ");
  // Serial.print(namesTableServer[IndexUser-1].workerName);
  // Serial.print(" registra evento a las ");
  // Serial.print(workerActualTime);
  // Serial.println(" horas");
  // Serial.print("Registro total de eventos del trabajador: ");
  // Serial.println(workerEvents);
}*/

/*
//ESCRIBIR TABLA DE ASISTENCIA EN MEMORIA FLASH
void writeTableOnEEPROM(){
  preferences.begin(NAMESPACE, false);
  preferences.putBytes(KEY, &workersTable, sizeof(workersTable));
  preferences.end();

  //Serial.println("Tabla de asistencia completa respaldada en Flash con exito!");
}*/

//FUNCION PARA RELACIONAR LAS HUELLAS CON EL PERSONAL CORRECTO
int getIndexUser(uint8_t lastIdRegistered){
  int userIndex = 0;
  for (int i=1; i < 300; i+=3){
    userIndex += 1;
    if (lastIdRegistered >= i && lastIdRegistered < i+3 ){
      break; 
    }
  }
  return userIndex;  
}

//LECTURA DE UN SOLO NUMERO EN SERIAL
uint8_t readnumber(void) {
  uint8_t num = 0;

  while (num == 0) {
    while (!Serial.available())
      ;
    num = Serial.parseInt();
  }
  while(Serial.available() > 0) {   
  Serial.read(); // Vacía cualquier residuo como el salto de línea
  }
  
  return num;
}

//AGREGAR NUEVA HUELLA (ID)
uint8_t getFingerprintEnroll(int id) {

  int p = -1;
  Serial.print("Esperando una huella valida para registrar como #");
  Serial.println(id);
  Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
  while (p != FINGERPRINT_OK) {
    p = finger.getImage();
    switch (p) {
    case FINGERPRINT_OK:
      Serial.println("Imagen tomada");
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      break;
    case FINGERPRINT_NOFINGER:
      Serial.print(".");
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      break;
    case FINGERPRINT_PACKETRECIEVEERR:
      Serial.println("Error de comunicacion");
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      break;
    case FINGERPRINT_IMAGEFAIL:
      Serial.println("Error de imagen");
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      break;
    default:
      Serial.println("Error desconocido");
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      break;
    }
  }

  // OK success!

  p = finger.image2Tz(1);
  switch (p) {
  case FINGERPRINT_OK:
    Serial.println("Imagen convertida");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    break;
  case FINGERPRINT_IMAGEMESS:
    Serial.println("Imagen muy borrosa");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  case FINGERPRINT_PACKETRECIEVEERR:
    Serial.println("Error de comunicacion");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  case FINGERPRINT_FEATUREFAIL:
    Serial.println("No se reconocen caracteristicas dactilares");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  case FINGERPRINT_INVALIDIMAGE:
    Serial.println("No se reconocen caracteristicas dactilares");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  default:
    Serial.println("Error desconocido");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  }

  Serial.println("Retirar dedo");
  Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
  delay(2000);
  p = 0;
  while (p != FINGERPRINT_NOFINGER) {
    p = finger.getImage();
  }
  Serial.print("ID ");
  Serial.println(id);
  Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
  p = -1;
  Serial.println("Coloca el mismo dedo otra vez");
  Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
  while (p != FINGERPRINT_OK) {
    p = finger.getImage();
    switch (p) {
    case FINGERPRINT_OK:
      Serial.println("Imagen tomada");
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      break;
    case FINGERPRINT_NOFINGER:
      Serial.print(".");
      break;
    case FINGERPRINT_PACKETRECIEVEERR:
      Serial.println("Error de comunicacion");
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      break;
    case FINGERPRINT_IMAGEFAIL:
      Serial.println("Error de imagen");
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      break;
    default:
      Serial.println("Error desconocido");
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      break;
    }
  }

  // OK success!

  p = finger.image2Tz(2);
  switch (p) {
  case FINGERPRINT_OK:
    Serial.println("Imagen convertida");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    break;
  case FINGERPRINT_IMAGEMESS:
    Serial.println("Imagen muy borrosa");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  case FINGERPRINT_PACKETRECIEVEERR:
    Serial.println("Error de comunicacion");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  case FINGERPRINT_FEATUREFAIL:
    Serial.println("No se reconocen caracteristicas dactilares");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  case FINGERPRINT_INVALIDIMAGE:
    Serial.println("No se reconocen caracteristicas dactilares");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  default:
    Serial.println("Error desconocido");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  }

  // OK converted!
  Serial.print("Creando modelo para #");
  Serial.println(id);
  Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);

  p = finger.createModel();
  if (p == FINGERPRINT_OK) {
    Serial.println("Coincidencia encontrada!");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
  } else if (p == FINGERPRINT_PACKETRECIEVEERR) {
    Serial.println("Error de comunicacion");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  } else if (p == FINGERPRINT_ENROLLMISMATCH) {
    Serial.println("La huella no coincide");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  } else {
    Serial.println("Error desconocida");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  }

  Serial.print("ID ");
  Serial.println(id);
  Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
  p = finger.storeModel(id);
  if (p == FINGERPRINT_OK) {
    Serial.println("Guardado!");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
  } else if (p == FINGERPRINT_PACKETRECIEVEERR) {
    Serial.println("Error de comunicacion");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  } else if (p == FINGERPRINT_BADLOCATION) {
    Serial.println("No se puede guardar en ese ubicacion");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  } else if (p == FINGERPRINT_FLASHERR) {
    Serial.println("Error escribiendo en flash");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  } else {
    Serial.println("Error desconocido");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return p;
  }

  return true;
}

//ELIMINAR HUELLA (ID)
uint8_t deleteFingerprint(uint8_t id) {
  uint8_t p = -1;

  p = finger.deleteModel(id);

  if (p == FINGERPRINT_OK) {
    Serial.println("Borrado!");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
  } else if (p == FINGERPRINT_PACKETRECIEVEERR) {
    Serial.println("Error de comunicacion");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
  } else if (p == FINGERPRINT_BADLOCATION) {
    Serial.println("No se puede borrar en esa ubicacion");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
  } else if (p == FINGERPRINT_FLASHERR) {
    Serial.println("Error escribriendo en flash");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
  } else {
    Serial.print("Error desconocido: 0x");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    Serial.println(p, HEX);
  }

  return p;
}

//MENU PARA ADMINISTRAR HUELLAS (SOLO ADMIN)
void adminMenu(){
  char adminOption = ' ';
  while(adminOption != OUT){
    //adminOption = readSerialData();
    //adminOption = Serial.read();
    switch(adminOption){
      case ADD:
        Serial.println("REGISTRO DE NUEVA HUELLA...");
        //AGREGAR FUNCIONES PARA AGREGAR HUELLA
        //enrrollUserMain();
        break;

      case DELETE:
        Serial.println("ELIMINAR REGISTRO DE HUELLA...");
        //deleteUserMain();
        break;

      case OUT:
        Serial.println("REGRESANDO A MENU PRINCIPAL...");
        break;

      default:
        Serial.println("Opcion invalida, intente de nuevo");
        break;
    }
  }
}

//IMPRIMIR HORA Y FECHA
void printRtcData(){
  char bufferDate[16];
  char bufferHour[4];
  char bufferMinute[4];

  DateTime now = rtc.now();
  int day = now.day();
  int month = now.month();
  int year = now.year();
  int hour = now.hour();
  int minute = now.minute();

  Serial.print("date.txt=\"");
  Serial.print(daysOfTheWeek[now.dayOfTheWeek()]);
  Serial.print(", ");

  snprintf(bufferDate, sizeof(bufferDate), "%02d %s %d", day, monthsOfTheYear[month-1], year);
  Serial.print(bufferDate);
  Serial.print("\"");
  Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);

  Serial.print("hour.txt=\"");
  snprintf(bufferHour, sizeof(bufferHour), "%02d", hour);
  Serial.print(bufferHour);
  Serial.print("\"");
  Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);

  Serial.print("minute.txt=\"");
  snprintf(bufferMinute, sizeof(bufferMinute), "%02d", minute);
  Serial.print(bufferMinute);
  Serial.print("\"");
  Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
}

//DESCARGAR LISTA DE NOMBRES DE TRABAJADORES
uint8_t syncWorkersNames(){
  int httpResponseCode = -1;
  if (WiFi.status() == WL_CONNECTED) {
    HTTPClient http;
    char urlBuffer[100];
    //concatenar URL de forma segura
    snprintf(urlBuffer, sizeof(urlBuffer), "http://%s:8000/api/sincronizar", serverIP);

    // AGREGA ESTAS LÍNEAS PARA DEPURAR:
    /*Serial.print("[DEBUG] IP cruda en la variable: '"); Serial.print(serverIP); Serial.println("'");
    Serial.print("[DEBUG] URL final armada: '"); Serial.print(urlBuffer); Serial.println("'");
    Serial.print("[DEBUG] Tamaño real de la URL armada: "); Serial.println(strlen(urlBuffer));
    
    Serial.println("\nIntentando Sincronización (GET)...");*/
    http.begin(urlBuffer);
    
    httpResponseCode = http.GET();
    
    if (httpResponseCode == 200) {
      workersNames = http.getString();
      //Serial.println("Respuesta del servidor recibida:");
      //Serial.println(workersNames);
      
      // Aquí el ESP32 parsearía el JSON para llenar su Struct interno
      deserializeWorkersNamesList(workersNames);
      //Serial.println("¡Sincronización exitosa!");
    } else {
      delay(1);
      //Serial.print("Error en GET. Código: ");
      //Serial.println(httpResponseCode);
    }
    http.end();
  }
  else{
    delay(1);
    //Serial.println("Sin conexion con el servidor");
  }
  return httpResponseCode;
}

//DESERIALIZACION DE LOS DATOS
/**
 * @brief Toma el JSON del servidor y lo convierte en estructuras dentro de serverSyncTable
 * @param jsonCrudo El String que contiene el JSON recibido del servidor
 * @return true si se deserializó correctamente, false si hubo un error
 */
bool deserializeWorkersNamesList(String rawJSON) {
  
  // 1. Reservar memoria RAM para el documento JSON. 
  // Para 50 trabajadores, un tamaño de 4096 a 8192 bytes en el ESP32 es ideal.
  JsonDocument doc;

  // 2. Deserializar el string crudo
  DeserializationError error = deserializeJson(doc, rawJSON);

  // Validar si el JSON venía corrupto o mal formado
  if (error) {
    //Serial.print("[JSON] Error de deserializacion: ");
    //Serial.println(error.f_str());
    return false;
  }

  // 3. Convertir el documento a un Arreglo de JSON válido
  JsonArray arr = doc.as<JsonArray>();
  
  // Calcular cuántos elementos llegaron, sin exceder el límite físico de nuestra RAM
  int cantidadRecibida = arr.size();
  totalWorkersSynced = (cantidadRecibida > MAX_WORKERS) ? MAX_WORKERS : cantidadRecibida;

  /*Serial.print("[SINC] Procesando ");
  Serial.print(totalWorkersSynced);
  Serial.println(" trabajadores hacia la RAM...");*/

  // 4. Bucle secuencial para vaciar los datos en la tabla
  for (int i = 0; i < totalWorkersSynced; i++) {
    JsonObject objectWorker = arr[i];

    // Extraer los datos seguros del JSON
    //const char* idWork = objectWorker["id_empleado"] | "N/A";
    const char* nam = objectWorker["nombre"] | "Desconocido";
    int index = objectWorker["id"] | 0;

    // Copiar de forma segura las cadenas de caracteres (evita desbordar la memoria)
    //strlcpy(namesTableServer[i].idWorker, index, sizeof(namesTableServer[i].idWorker)); //char
    strlcpy(namesTableServer[i].workerName, nam, sizeof(namesTableServer[i].workerName));
    namesTableServer[i].idWorker = index;
    
    // Opcional: Imprimir en el monitor serie para verificar la carga
    //Serial.print(" -> RAM ["); Serial.print(i); Serial.print("] Cargado: ");
    //Serial.print(namesTableServer[i].idWorker); Serial.print(" - ");
    //Serial.println(namesTableServer[i].workerName);
  }

  //Serial.println("[EXITO] serverSyncTable actualizada en RAM.");
  return true;
}

bool cleanWorkersDataOnEEPROM(int IndexUser){
  char intBuffer[5];
  itoa(IndexUser, intBuffer, 10);
  preferences.begin(NAMESPACE,"true");
  //preferences.remove();
  preferences.end();
  //Serial.println("Registro en EEPROM del trabajador #");
  //Serial.println(intBuffer);
  //Serial.println(" ha sido eliminado");
  
  return true; 
}

bool postWorkerEvent(int idHuella, const char* tipoEvento) {
  if (WiFi.status() != WL_CONNECTED) {
    return false;
  }
  HTTPClient http;
  String url = "http://" + String(serverIP) + ":8000/api/asistencia";
  
  http.begin(url);
  http.addHeader("Content-Type", "application/json");
  
  // Creamos el JSON
  StaticJsonDocument<200> doc;
  doc["huella_id"] = idHuella;
  doc["tipo"] = tipoEvento;
  
  String jsonString;
  serializeJson(doc, jsonString);
  
  Serial.println("Enviando JSON al servidor...");
  int httpResponseCode = http.POST(jsonString);
  
  if (httpResponseCode == 200) {
    String payload = http.getString();
    Serial.print("Servidor dice: ");
    Serial.println(payload);
  } else {
    Serial.print("Error al enviar POST. Código: ");
    Serial.println(httpResponseCode);
  }
  http.end();
  
  return true;
}


/*bool postWorkersTableToServer(){
  if (WiFi.status() != WL_CONNECTED) {
    //Serial.println("No hay conexión Wi-Fi para enviar el POST.");
    return false;
  }

  // 1. Reservar memoria para el JSON (Aproximadamente 4KB a 8KB para 50 trabajadores)
  JsonDocument doc;
  
  // Crear el nodo raíz como un arreglo JSON [ ]
  JsonArray arrayJson = doc.to<JsonArray>();

  // 2. Empaquetar secuencialmente solo los trabajadores que tengan un ID válido
  for (int i = 0; i < MAX_WORKERS; i++) {
    // Si el ID está vacío, saltamos este registro para ahorrar ancho de banda
    if (strlen(workersTable[i].id) == 0) continue;

    // Crear un objeto { } para este trabajador específico
    JsonObject objetoTrabajador = arrayJson.createNestedObject();
    objetoTrabajador["id_empleado"] = workersTable[i].id;
    objetoTrabajador["events"] = workersTable[i].events; 
  }

  // 3. Convertir el JSON de la RAM a un String de texto plano
  String jsonOutput;
  serializeJson(doc, jsonOutput);

  // 4. Preparar la petición HTTP POST
  HTTPClient http;
  //char urlBuffer[100] = "http://192.168.3.203:8000/api/asistencia/sincronizar_todo";
  char urlBuffer[100];
  snprintf(urlBuffer, sizeof(urlBuffer), "http://%s:8000/api/asistencia/sincronizar_todo", serverIP);

  //Serial.print("[DEBUG POST] URL armada: ");
  //Serial.println(urlBuffer);
  //Serial.print("[DEBUG POST] Tamaño del JSON a enviar: ");
  //Serial.println(jsonOutput.length());
  
  http.begin(urlBuffer);
  // Es crítico indicar al servidor que le estás enviando un JSON legítimo
  http.addHeader("Content-Type", "application/json");

  //Serial.println("\nEnviando tabla completa de eventos (POST)...");
  int httpResponseCode = http.POST(jsonOutput);

  // 5. Evaluar la respuesta del servidor
  if (httpResponseCode == 200) {
    String response = http.getString();
    //Serial.println("¡Servidor sincronizado exitosamente!");
    //Serial.println(response);
    
    // Opcional: Aquí podrías limpiar los eventos locales de la RAM si el servidor ya los guardó
  } else {
    //Serial.print("Error al enviar POST. Código HTTP: ");
    //Serial.println(httpResponseCode);
    http.end();
    return false;
  }

  http.end();
  return true;
}*/

void setupRTCModule(){
  Wire.begin(SDA_GPIO, SCL_GPIO);
  //TEST DE RTC
  if (! rtc.begin()) {
    //Serial.println("RTC no encontrada");
    //Serial.flush();
    Serial.print("rtcState.bco=");
    Serial.print(ERROR);
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    while (1) delay(10);
  }

  Serial.print("rtcState.bco=");
  Serial.print(SUCCESS);
  Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
}

void setupFingerPrintSensor(){
  fingerSerial.begin(FINGER_BAUD, SERIAL_8N1, RX2_GPIO, TX2_GPIO);
  //TEST DE SENSOR DE HUELLA
  finger.begin(57600);
  delay(5);
  if (finger.verifyPassword()) {
    Serial.print("sensorState.bco=");
    Serial.print(SUCCESS);
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    //Serial.println("Sensor de huella detectado!");
  } else {
    //Serial.println("No se detecto sensor de huella :(");
    Serial.print("sensorState.bco=");
    Serial.print(ERROR);
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    while (1) {
      delay(1);
    }
  }
}

/*
void loadDataFromFlashMemory(){
  //RECUPERAR TABLA DE ASISTENCIA EN CASO DE APAGON
  preferences.begin(NAMESPACE, true);
  if (preferences.isKey(KEY)){
    preferences.getBytes(KEY, &workersTable, sizeof(workersTable));
    //Serial.println("Datos de asistencia cargados con exitosamente desde memoria Flash!");
  }
  else{
    //Serial.println("No se encontraron registros previos. Inicializando tabla vacia...");
    memset(workersTable, 0, sizeof(workersTable));
  }
  preferences.end();    
}*/

void setupWifiModule(){
  //CONEXION A IP DEL SERVIDOR
  //Serial.print("Conectando a Wi-Fi");
  preferences.begin("credentials", false); //Busca en Flash el namespace "credentials"
  ssid = preferences.getString("ssid", ""); //Obtiene el ssid desde la Flash
  password = preferences.getString("password", "");  //Obtiene la contrasenia desde la Flash

  if (ssid == "" || password == ""){
    delay(1);
    //Serial.println("No values saved for ssid or password");
  }
  else{
    WiFi.begin(ssid, password);
    while (WiFi.status() != WL_CONNECTED) {
      Serial.print("wifiState.bco=");
      Serial.print(INPROGRESS);
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      delay(500);
      //Serial.print(".");
    }
    Serial.print("wifiState.bco=");
    Serial.print(SUCCESS);
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);    
    /*
    Serial.println("\n¡Conectado a la red local!");
    Serial.print("IP del ESP32: ");
    Serial.println(WiFi.localIP());*/
  }
}

void syncServerData(){
  //SINCRONIZACION DE LISTA DE NOMBRES DE TRABAJADORES CON EL SERVIDOR
  int tryCounter = 0;
  int syncWorkersHTTPCode = 0;
  while ((syncWorkersHTTPCode = syncWorkersNames()) != 200 && tryCounter < 20) {
    Serial.print("serverState.bco=");
    Serial.print(INPROGRESS);
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF); 
    //Serial.print("\nIntentando sincronizacion #");
    //Serial.println(counter++);
    delay(500);
  }
  if (syncWorkersHTTPCode != 200){
    Serial.print("serverState.bco=");
    Serial.print(ERROR);
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
  }
  else{
    Serial.print("serverState.bco=");
    Serial.print(SUCCESS);
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
  }
}

void syncTimeFromNTP(){
  int tryCounter = 0;
  // Init and get the time
  configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);
  struct tm timeinfo;

  while(!getLocalTime(&timeinfo) && tryCounter < 20) {
    delay(500);
    Serial.print("ntpState.bco=");
    Serial.print(INPROGRESS);
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    tryCounter++;
  }
  if(!getLocalTime(&timeinfo)){
    //Serial.println("Failed to obtain time");
    Serial.print("ntpState.bco=");
    Serial.print(ERROR);
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    if (rtc.lostPower()) {
      rtc.adjust(DateTime(2000, 1, 1, 3, 0, 0));
    }
    //return;
  }
  else{
    int second = timeinfo.tm_sec; //(0-61)
    int minute = timeinfo.tm_min; //(0-59)
    int hour = timeinfo.tm_hour; //(0-23)
    int dayOfMonth = timeinfo.tm_mday; //dia (1-31)
    int month = 1+timeinfo.tm_mon; //meses desde enero (0-11)
    int year = 1900+timeinfo.tm_year; //anios desde 1900
  
    rtc.adjust(DateTime(year, month, dayOfMonth, hour, minute, second));
    Serial.print("ntpState.bco=");
    Serial.print(SUCCESS);
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
  }
}

void checkFlags(){
  if (WiFi.status() == WL_CONNECTED) {
    HTTPClient http;
    char url[120];
    snprintf(url, sizeof(url), "http://%s:8000/api/sincronizarBanderas", serverIP);
    
    http.begin(url);
    int httpCode = http.GET();
    
    if (httpCode == 200) {
      String payload = http.getString();
      // Llamamos a nuestra función de deserialización
      deserializeServerFlags(payload);
      
    } else {
      //Serial.printf("Error al conectar banderas: %d\n", httpCode);
    }
    http.end();
  }
}

bool deserializeServerFlags(String jsonPayload) { 
  // 1. Creamos el documento JSON
  // Para el JSON que manejamos, 256 o 384 bytes de buffer es más que suficient
  JsonDocument doc;

  // 2. Deserializar el string crudo
  DeserializationError error = deserializeJson(doc, jsonPayload);

  // Validar si el JSON venía corrupto o mal formado
  if (error) {
    //Serial.print("[JSON] Error de deserializacion: ");
    //Serial.println(error.f_str());
    return false;
  }
  // 3. Extraer los arreglos desde el JSON
  JsonArray addArray = doc["addId"];
  JsonArray deleteArray = doc["deleteId"];

  // 4. Bucle secuencial para vaciar los datos en la tabla
  // --- PROCESAR IDS PARA AGREGAR ---
  int indexAdd = 0;
  for (JsonVariant v : addArray) { // Iterador óptimo de ArduinoJson
    int id = v.as<int>(); // Convertimos el nodo JSON a un entero de C++
    
    // Si el ID es diferente de 0, significa que hay que ejecutar una acción
    if (id != 0) {
      //Serial.printf("Flag Detectada: Agregar huella ID %d\n", id);
      
      // Opción A: Guardarlo en tu arreglo nativo para usarlo después
      addId[indexAdd] = id;
      indexAdd++;

      Serial.print("addFlag.bco=");
      Serial.print(SUCCESS);
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);

      // Opción B: Ejecutar la acción inmediatamente aquí mismo
      // iniciarRutinaEnrolar(id);
    }
    else{
      Serial.print("addFlag.bco=");
      Serial.print(ERROR);
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    }
  }

  // --- PROCESAR IDS PARA ELIMINAR ---
  int indexDel = 0;
  for (JsonVariant v : deleteArray) { //
    int id = v.as<int>(); //
    
    if (id != 0) {
      //Serial.printf("Flag Detectada: Eliminar huella ID %d\n", id);
      
      // Opción A: Guardarlo en tu arreglo nativo para usarlo después
      deleteId[indexDel] = id;
      indexDel++;

      Serial.print("deleteFlag.bco=");
      Serial.print(SUCCESS);
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);

      // Opción B: Ejecutar la acción inmediatamente aquí mismo
      // iniciarRutinaEliminar(id);
    }
    else{
      Serial.print("deleteFlag.bco=");
      Serial.print(ERROR);
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    }
  }
  
  return true;
}
// ============================================================================
//                       LÓGICA DE LA COLA EN FLASH (FIFO)
// ============================================================================

void initEventQueue() {
  if (!LittleFS.begin(true)) { // true = Formatear si falla el montaje
    //Serial.println("Error montando LittleFS");
    Serial.print("lfsState.bco=");
    Serial.print(ERROR);
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
  }
  Serial.print("lfsState.bco=");
  Serial.print(SUCCESS);
  Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
}

// 1. ENCOLAR EVENTO (Guardar al final del archivo)
bool pushEvent(int id, const char* timeEvent) {
  // Verificar si se alcanzó el límite máximo de 1000 eventos
  if (getQueueSize() >= MAX_EVENTS) {
    //Serial.println("Alerta: Cola de eventos llena (Límite 1000 alcanzado).");
    return false; 
  }

  File file = LittleFS.open(QUEUE_FILE, FILE_APPEND);
  if (!file) {
    Serial.println("Error al abrir archivo para escribir evento");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return false;
  }

  workerRegister workerEvent;
  workerEvent.id = id;
  // Copia segura de los 6 caracteres de la hora
  memset(workerEvent.events, 0, sizeof(workerEvent.events));
  strncpy(workerEvent.events, timeEvent, 5);

  // Escribimos la estructura binaria directa (10 bytes)
  size_t bytesEscritos = file.write((uint8_t*)&workerEvent, sizeof(workerRegister));
  file.close();

  if (bytesEscritos == sizeof(workerRegister)) {
    Serial.printf("Evento guardado en Flash -> ID: %d | Hora: %.5s\n", id, timeEvent);
    return true;
  }
  return false;
}

// 2. INSPECCIONAR EL PRIMER EVENTO DE LA COLA (Sin borrarlo)
bool peekEvent(workerRegister &workerEvent) {
  if (!LittleFS.exists(QUEUE_FILE)) return false;

  File file = LittleFS.open(QUEUE_FILE, FILE_READ);
  if (!file || file.size() < sizeof(workerRegister)) {
    if (file) file.close();
    return false; // Cola vacía
  }

  // Leemos únicamente el primer registro (los primeros 10 bytes)
  file.read((uint8_t*)&workerEvent, sizeof(workerRegister));
  file.close();
  return true;
}

// 3. DESENCOLAR (Eliminar el evento más antiguo tras enviarlo con éxito)
bool popEvent() {
  if (!LittleFS.exists(QUEUE_FILE)) return false;

  File file = LittleFS.open(QUEUE_FILE, FILE_READ);
  if (!file) return false;

  size_t totalBytes = file.size();
  size_t structSize = sizeof(workerRegister);

  if (totalBytes < structSize) {
    file.close();
    LittleFS.remove(QUEUE_FILE); // Si era el último, borramos el archivo
    return true;
  }

  // Si solo hay 1 evento en el archivo, simplemente lo eliminamos
  if (totalBytes == structSize) {
    file.close();
    LittleFS.remove(QUEUE_FILE);
    return true;
  }

  // Si hay más de 1 evento, desplazamos todo el archivo 10 bytes hacia atrás
  size_t remainingBytes = totalBytes - structSize;
  uint8_t *buffer = (uint8_t*)malloc(remainingBytes);
  
  if (!buffer) {
    Serial.println("Error: RAM insuficiente para reestructurar la cola");
    file.close();
    return false;
  }

  file.seek(structSize); // Saltamos los primeros 10 bytes (el evento procesado)
  file.read(buffer, remainingBytes);
  file.close();

  // Reescribimos el archivo sin el primer evento
  file = LittleFS.open(QUEUE_FILE, FILE_WRITE);
  if (file) {
    file.write(buffer, remainingBytes);
    file.close();
  }
  
  free(buffer);
  return true;
}

// 4. OBTENER CANTIDAD DE EVENTOS EN COLA
size_t getQueueSize() {
  if (!LittleFS.exists(QUEUE_FILE)) return 0;
  File file = LittleFS.open(QUEUE_FILE, FILE_READ);
  if (!file) return 0;
  
  size_t count = file.size() / sizeof(workerRegister);
  file.close();
  return count;
}

// ============================================================================
//                   LÓGICA DE SINCRONIZACIÓN CON EL SERVIDOR
// ============================================================================

void syncQueueWithServer() {
  size_t pendientes = getQueueSize();
  if (pendientes == 0) {
    Serial.println("No hay eventos pendientes por enviar.");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return;
  }

  Serial.printf("Iniciando vaciado de cola (%d eventos)...\n", pendientes);
  Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);

  //workerRegister workerEvent;
  while (peekEvent(workerEvent)) {
    // Intentamos enviar al servidor HTTP o WebSocket
    if (sendEventToServer(workerEvent)) {
      Serial.printf("Evento enviado con éxito (ID: %d). Eliminando de Flash...\n", workerEvent.id);
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      popEvent(); // Se elimina de la memoria Flash solo si el servidor respondió OK
    } else {
      Serial.println("Falló el envío al servidor. Agregando eventos a cola.");
      Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
      //pushEvent(lastIdRegistered, workerEvent.events);
      break; // Interrumpimos el vaciado para reintentar después
    }
  }
}

// Función simulada de tu petición HTTP/POST
bool sendEventToServer(const workerRegister &workerEvent) {
  if (WiFi.status() == WL_CONNECTED) {
    HTTPClient http;
    String url = "http://" + String(serverIP) + ":8000/api/asistencia";
    
    http.begin(url);
    http.addHeader("Content-Type", "application/json");

    JsonDocument doc;
    doc["huella_id"] = workerEvent.id;
    doc["tipo"] = workerEvent.events;

    String jsonString;
    serializeJson(doc, jsonString);

    int httpResponseCode = http.POST(jsonString);
    Serial.print("Hay conexion");
    Serial.print(httpResponseCode);
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return (httpResponseCode == 200);
  }
  else {
    Serial.print("NO hay conexion");
    Serial.write(0xFF);Serial.write(0xFF);Serial.write(0xFF);
    return false;
  }
}

/*3. La Estrategia Profesional: Crear un "Buffer de Cola" (Queue)
Para que tu sistema sea robusto, soporte apagones y no destruya la memoria del ESP32, la práctica estándar en la industria no es reescribir la tabla de personal, sino manejar un Buffer Circular de Eventos Pendientes.

En lugar de guardar los eventos dentro del struct de cada empleado, creas un struct exclusivo para los "mensajes que no han salido al servidor":

C++
struct EventoPendiente {
  char id_empleado[10];
  char hora[10];
  char tipo[10];
};

