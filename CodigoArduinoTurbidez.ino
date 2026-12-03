#include <WiFi.h>
#include <HTTPClient.h>
#include <ESP32Servo.h>
#include "DHT.h"

// ---- WiFi y servidor (XAMPP en la laptop) ----
const char* WIFI_SSID     = "TU red wifi";               // red de 2.4 GHz
const char* WIFI_PASSWORD = "TU Wifi Pasword";
// IP de la laptop con XAMPP 
const char* SERVIDOR_URL  = "http://IP de tu servidor/agua/guardar.php";
const char* CLAVE         = "agua2026";              

#define DHTPIN 21
#define DHTTYPE DHT11
#define PIN_TURBIDEZ 34
#define PIN_SERVO 18

// ---- LEDs (cada uno con resistencia de 220/330 ohm a GND) ----
#define LED_ENCENDIDO  25   // fijo: el circuito tiene energia
#define LED_WIFI       26   // fijo: conectado a la red WiFi
#define LED_BD         27   // fijo: ultimo envio a la base de datos (MySQL) exitoso

// ---- Tiempos (ajustables) ----
const unsigned long INTERVALO = 60000;  // cada cuanto se agita (ms)
const unsigned long T_AGITAR  = 5000;   // duracion de la agitacion (ms)
const unsigned long T_REPOSO  = 3000;   // espera antes de medir (ms)

// ---- Servo ----
const int ANG_REPOSO = 0;    // posicion donde el palo queda lejos de la sonda
const int ANG_MIN = 20;
const int ANG_MAX = 160;
const int PASO = 4;          // grados por movimiento (mas grande = mas rapido)

// ---- Calibracion turbidez ----
float vClaro  = 3.0;
float vTurbio = 0;

DHT dht(DHTPIN, DHTTYPE);
Servo servo;

enum Estado { ESPERA, AGITANDO, REPOSO, MIDIENDO };
Estado estado = ESPERA;

unsigned long tEstado = 0, tServo = 0, tDHT = 0;
int angulo = ANG_MIN;
int direccion = PASO;

float humedad = 0, tempC = 0, voltaje = 0, claridad = 0;
bool dhtValido = false;   // true cuando el DHT11 ya dio al menos una lectura buena
bool bdConectada = false; // true si el ultimo envio a MySQL fue exitoso

void cambiarEstado(Estado nuevo) {
  estado = nuevo;
  tEstado = millis();
}

void medirTurbidez() {
  long suma = 0;
  for (int i = 0; i < 30; i++) {
    suma += analogRead(PIN_TURBIDEZ);
    delay(5);
  }
  voltaje = (suma / 30.0) * 3.3 / 4095.0;
  claridad = (voltaje - vTurbio) * 100.0 / (vClaro - vTurbio);
  claridad = constrain(claridad, 0, 100);
}

// ---- WiFi ----
bool conectarWiFi(unsigned long espera_ms = 10000) {
  if (WiFi.status() == WL_CONNECTED) return true;
  Serial.print("Conectando a WiFi");
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  unsigned long inicio = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - inicio < espera_ms) {
    delay(250);
    digitalWrite(LED_WIFI, !digitalRead(LED_WIFI));  // parpadea mientras intenta conectar
    Serial.print(".");
  }
  if (WiFi.status() == WL_CONNECTED) {
    digitalWrite(LED_WIFI, HIGH);
    Serial.print("\nWiFi conectado. IP: ");
    Serial.println(WiFi.localIP());
    return true;
  }
  digitalWrite(LED_WIFI, LOW);
  Serial.println("\nNo se pudo conectar al WiFi (se reintenta en la siguiente medicion)");
  return false;
}

// ---- Envio a MySQL (a traves de guardar.php en XAMPP) ----
void enviarMySQL() {
  if (!conectarWiFi()) {
    bdConectada = false;   // sin WiFi no hay base de datos
    return;
  }

  // Columna "turbidez" de la tabla = claridad en % (0 = muy turbia, 100 = clara)
  String datos = "clave=" + String(CLAVE);
  datos += "&turbidez=" + String(claridad, 1);
  if (dhtValido) {
    datos += "&humedad=" + String(humedad, 1);
    datos += "&temperatura=" + String(tempC, 1);
  }

  HTTPClient http;
  http.begin(SERVIDOR_URL);
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  http.setTimeout(8000);

  int codigo = http.POST(datos);
  String respuesta = http.getString();
  Serial.print("MySQL <- "); Serial.print(datos);
  Serial.print("  -> HTTP "); Serial.print(codigo);
  Serial.print("  "); Serial.println(respuesta);

  bdConectada = (codigo == 200 && respuesta.startsWith("OK"));
  http.end();
}

// ---- LEDs de estado ----
void actualizarLeds() {
  // WiFi: encendido solo si hay conexion
  digitalWrite(LED_WIFI, WiFi.status() == WL_CONNECTED ? HIGH : LOW);

  // Base de datos: encendido si el ultimo envio fue exitoso y aun hay WiFi
  digitalWrite(LED_BD, (bdConectada && WiFi.status() == WL_CONNECTED) ? HIGH : LOW);
}

void setup() {
  Serial.begin(115200);

  pinMode(LED_ENCENDIDO, OUTPUT);
  pinMode(LED_WIFI, OUTPUT);
  pinMode(LED_BD, OUTPUT);
  digitalWrite(LED_ENCENDIDO, HIGH);   // queda fijo mientras haya energia
  digitalWrite(LED_WIFI, LOW);
  digitalWrite(LED_BD, LOW);

  dht.begin();
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_TURBIDEZ, ADC_11db);

  servo.setPeriodHertz(50);
  servo.attach(PIN_SERVO, 500, 2400);
  servo.write(ANG_REPOSO);

  WiFi.mode(WIFI_STA);
  conectarWiFi(15000);

  Serial.println("Sistema iniciado");
  tEstado = millis();
}

void loop() {
  unsigned long ahora = millis();

  actualizarLeds();

  // DHT11 cada 2 s (en paralelo con todo lo demas)
  if (ahora - tDHT >= 2000) {
    tDHT = ahora;
    float h = dht.readHumidity();
    float t = dht.readTemperature();
    if (!isnan(h) && !isnan(t)) {
      humedad = h;
      tempC = t;
      dhtValido = true;
    }
  }

  switch (estado) {
    case ESPERA:
      if (ahora - tEstado >= INTERVALO) {
        Serial.println(">> Agitando...");
        angulo = ANG_MIN;
        direccion = PASO;
        cambiarEstado(AGITANDO);
      }
      break;

    case AGITANDO:
      if (ahora - tServo >= 15) {          // mueve el servo sin bloquear
        tServo = ahora;
        angulo += direccion;
        if (angulo >= ANG_MAX) { angulo = ANG_MAX; direccion = -PASO; }
        if (angulo <= ANG_MIN) { angulo = ANG_MIN; direccion = PASO; }
        servo.write(angulo);
      }
      if (ahora - tEstado >= T_AGITAR) {
        servo.write(ANG_REPOSO);           // el palo se aparta
        Serial.println(">> Reposo...");
        cambiarEstado(REPOSO);
      }
      break;

    case REPOSO:
      if (ahora - tEstado >= T_REPOSO) {
        cambiarEstado(MIDIENDO);
      }
      break;

    case MIDIENDO:
      medirTurbidez();
      Serial.println("------------------------");
      Serial.print("Temp: ");     Serial.print(tempC);
      Serial.print(" C   Hum: "); Serial.print(humedad);
      Serial.println(" %");
      Serial.print("Turbidez: "); Serial.print(voltaje, 2);
      Serial.print(" V  (claridad ");
      Serial.print(claridad, 0);
      Serial.println(" %)");

      enviarMySQL();                       // actualiza bdConectada
      cambiarEstado(ESPERA);
      break;
  }
}