#include <Wire.h>
#include <Adafruit_PWMServoDriver.h>
#include <DFRobotDFPlayerMini.h>
#include <Adafruit_NeoPixel.h>

// ---------------- PCA9685 ----------------
Adafruit_PWMServoDriver pca = Adafruit_PWMServoDriver(0x40);

// ---------------- DFPLAYER MINI ----------------
// DFPlayer TX  -> GPIO 16 ESP32
// GPIO 17 ESP32 -> resistencia 1kΩ -> RX DFPlayer
#define DFPLAYER_RX 16
#define DFPLAYER_TX 17

HardwareSerial dfSerial(2);
DFRobotDFPlayerMini dfPlayer;
bool dfplayerListo = false;

// ---------------- PINES ESP32 ----------------
#define SDA_PIN 21
#define SCL_PIN 22

#define PIN_TOUCH 27
#define PIN_TRIG 5
#define PIN_ECHO 18
#define PIN_PIR 19

#define SERVO_FREQ 50

// ---------------- NEOPIXEL / OJOS ----------------
#define PIN_NEOPIXEL 13
#define NUM_NEOPIXELS 16   // 2 anillos de 8 LEDs. Si usas solo 1 anillo, cambia a 8.

Adafruit_NeoPixel ojos(NUM_NEOPIXELS, PIN_NEOPIXEL, NEO_GRB + NEO_KHZ800);

// ---------------- CANALES PCA9685 ----------------
const int SERVO_CABEZA = 0;      // Servo 180° posicional
const int SERVO_ALA_DER = 1;     // Servo 360° continuo
const int SERVO_ALA_IZQ = 2;     // Servo 360° continuo

// ---------------- CABEZA 180° ----------------
int SERVO_MIN_US = 600;
int SERVO_MAX_US = 2400;

// ---------------- ALAS 360° ----------------
// Ajusta estos valores de 5 en 5 si un servo no se detiene bien.
int STOP_ALA_DER = 1525;
int STOP_ALA_IZQ = 1525;

// Giro de alas.
// Si una ala gira en sentido contrario visualmente, cambia su valor
// por uno menor a su STOP, por ejemplo 1350.
int GIRO_ALA_DER = 1700;
int GIRO_ALA_IZQ = 1700;

int TIEMPO_ALETEO_MS = 3500;

// ---------------- DISTANCIAS ----------------
float DISTANCIA_ACTIVACION_CM = 25.0;  // HC activa si está cerca
float DISTANCIA_REARME_CM = 45.0;      // Debe alejarse para rearmar HC/PIR

// ---------------- TIEMPOS ----------------
const unsigned long TIEMPO_ENTRE_ACTIVACIONES = 5000;
const unsigned long TIEMPO_DESPIERTO = 12000;
const unsigned long TIEMPO_ALEJADO_REARME = 2000;

unsigned long ultimaActivacion = 0;
unsigned long tiempoDespiertoInicio = 0;
unsigned long tiempoAlejadoInicio = 0;
unsigned long ultimoToqueManual = 0;

const unsigned long TIEMPO_ANTIRREBOTE_TOUCH = 800;

// ---------------- ESTADOS ----------------
enum EstadoBuho {
  REPOSO,
  DESPIERTO,
  ESPERANDO_ALEJAMIENTO
};

EstadoBuho estado = REPOSO;

bool animando = false;
bool toqueAnterior = false;
bool pirAnterior = false;

// ---------------- FUNCIONES BASE ----------------

int usToPulse(int microseconds) {
  return (int)((microseconds * 4096.0 * SERVO_FREQ) / 1000000.0);
}

void setServoUS(int canal, int microseconds) {
  pca.setPWM(canal, 0, usToPulse(microseconds));
}

int anguloAPulsoUS(int angulo) {
  angulo = constrain(angulo, 0, 180);
  return map(angulo, 0, 180, SERVO_MIN_US, SERVO_MAX_US);
}

void moverServoPosicional(int canal, int angulo) {
  setServoUS(canal, anguloAPulsoUS(angulo));
}

void moverServoSuave(int canal, int desde, int hasta, int velocidadMs) {
  desde = constrain(desde, 0, 180);
  hasta = constrain(hasta, 0, 180);

  if (desde < hasta) {
    for (int angulo = desde; angulo <= hasta; angulo++) {
      moverServoPosicional(canal, angulo);
      delay(velocidadMs);
    }
  } else {
    for (int angulo = desde; angulo >= hasta; angulo--) {
      moverServoPosicional(canal, angulo);
      delay(velocidadMs);
    }
  }
}

// ---------------- DFPLAYER ----------------

void reproducirSonido(int numero) {
  if (dfplayerListo) {
    Serial.print("Reproduciendo sonido: ");
    Serial.println(numero);

    dfPlayer.stop();
    delay(100);

    // Archivos esperados en la microSD:
    // 001.mp3, 002.mp3, 003.mp3
    dfPlayer.play(numero);
  } else {
    Serial.println("DFPlayer no disponible. Audio omitido.");
  }
}

// ---------------- NEOPIXEL / OJOS ----------------

void ojosApagados() {
  ojos.clear();
  ojos.show();
}

void ojosColor(uint8_t r, uint8_t g, uint8_t b) {
  for (int i = 0; i < NUM_NEOPIXELS; i++) {
    ojos.setPixelColor(i, ojos.Color(r, g, b));
  }
  ojos.show();
}

// Estado normal de reposo
void ojosReposo() {
  ojos.setBrightness(25);
  ojosColor(255, 70, 0);   // naranja tenue
}

// Animación cuando se activa el PIR
void animacionOjosPIR() {
  Serial.println("Animacion NeoPixel: PIR");

  // Encendido progresivo
  for (int brillo = 5; brillo <= 60; brillo += 5) {
    ojos.setBrightness(brillo);
    ojosColor(255, 70, 0);   // naranja
    delay(50);
  }

  // Parpadeo visual corto
  for (int i = 0; i < 2; i++) {
    ojosApagados();
    delay(120);

    ojos.setBrightness(50);
    ojosColor(255, 90, 0);
    delay(180);
  }

  ojosReposo();
}

// Animación cuando se activa el HC-SR04
void animacionOjosHC() {
  Serial.println("Animacion NeoPixel: HC-SR04");

  // Barrido rojo por ambos ojos
  for (int vuelta = 0; vuelta < 3; vuelta++) {
    for (int i = 0; i < 8; i++) {
      ojos.clear();
      ojos.setBrightness(60);

      // Primer ojo: LEDs 0 a 7
      ojos.setPixelColor(i, ojos.Color(255, 0, 0));

      // Segundo ojo: LEDs 8 a 15
      if (NUM_NEOPIXELS >= 16) {
        ojos.setPixelColor(i + 8, ojos.Color(255, 0, 0));
      }

      ojos.show();
      delay(55);
    }
  }

  // Alerta final naranja fuerte
  ojos.setBrightness(55);
  ojosColor(255, 120, 0);
  delay(300);
}

// Animación cuando se activa el TTP223
void animacionOjosTouch() {
  Serial.println("Animacion NeoPixel: TTP223");

  // Cambio azul/violeta
  for (int i = 0; i < 3; i++) {
    ojos.setBrightness(50);
    ojosColor(0, 80, 255);   // azul
    delay(180);

    ojos.setBrightness(50);
    ojosColor(120, 0, 255);  // violeta
    delay(180);
  }

  // Parpadeo final
  ojosApagados();
  delay(120);

  ojos.setBrightness(45);
  ojosColor(0, 120, 255);
  delay(400);

  ojosReposo();
}

// ---------------- CABEZA ----------------

void moverCabeza(int angulo) {
  moverServoPosicional(SERVO_CABEZA, angulo);
}

void animacionCabezaCompleta() {
  moverServoSuave(SERVO_CABEZA, 90, 0, 15);
  delay(400);

  moverServoSuave(SERVO_CABEZA, 0, 90, 15);
  delay(400);

  moverServoSuave(SERVO_CABEZA, 90, 180, 15);
  delay(400);

  moverServoSuave(SERVO_CABEZA, 180, 90, 15);
  delay(600);
}

void despertarBuho() {
  animando = true;

  Serial.println("PIR detecto movimiento: buho despierta");

  // Animación de ojos para PIR
  animacionOjosPIR();

  // Sonido 003.mp3 para PIR
  reproducirSonido(3);

  moverServoSuave(SERVO_CABEZA, 90, 70, 15);
  delay(300);

  moverServoSuave(SERVO_CABEZA, 70, 110, 15);
  delay(300);

  moverServoSuave(SERVO_CABEZA, 110, 90, 15);

  estado = DESPIERTO;
  tiempoDespiertoInicio = millis();

  animando = false;
}

// ---------------- ALAS 360° ----------------

void detenerAlas() {
  setServoUS(SERVO_ALA_DER, STOP_ALA_DER);
  setServoUS(SERVO_ALA_IZQ, STOP_ALA_IZQ);
}

void aletear() {
  Serial.println("Aleteando con dos servos 360");

  setServoUS(SERVO_ALA_DER, GIRO_ALA_DER);
  setServoUS(SERVO_ALA_IZQ, GIRO_ALA_IZQ);

  delay(TIEMPO_ALETEO_MS);

  detenerAlas();
}

// ---------------- HC-SR04 ----------------

float leerDistancia() {
  digitalWrite(PIN_TRIG, LOW);
  delayMicroseconds(5);

  digitalWrite(PIN_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);

  long duracion = pulseIn(PIN_ECHO, HIGH, 50000);

  if (duracion == 0) {
    return -1;
  }

  return duracion * 0.0343 / 2.0;
}

// ---------------- MOVIMIENTOS GENERALES ----------------

void posicionInicial() {
  moverCabeza(90);
  detenerAlas();
  ojosReposo();
}

void ejecutarMovimientoCompleto() {
  animacionCabezaCompleta();

  aletear();
  delay(500);

  animacionCabezaCompleta();

  posicionInicial();
}

// Animación automática por HC-SR04.
// Esta sí obliga a alejarse más de 45 cm para volver a activar HC/PIR.
void animacionHC() {
  animando = true;

  Serial.println("Animacion activada por HC-SR04");

  // Animación de ojos para HC-SR04
  animacionOjosHC();

  // Sonido 001.mp3
  reproducirSonido(1);

  ejecutarMovimientoCompleto();

  ultimaActivacion = millis();

  estado = ESPERANDO_ALEJAMIENTO;
  tiempoAlejadoInicio = 0;

  Serial.println("Animacion HC finalizada. Esperando alejamiento mayor a 45 cm.");

  animando = false;
}

// Animación manual por touch.
// Esta NO exige alejamiento para volver a funcionar.
void animacionTouch() {
  animando = true;

  Serial.println("Animacion activada por toque de cabeza");

  // Animación de ojos para TTP223
  animacionOjosTouch();

  // Sonido 002.mp3
  reproducirSonido(2);

  ejecutarMovimientoCompleto();

  Serial.println("Animacion touch finalizada. Touch disponible nuevamente.");

  animando = false;
}

// ---------------- SETUP ----------------

void setup() {
  Serial.begin(115200);
  delay(1000);

  // Iniciar NeoPixel
  ojos.begin();
  ojos.setBrightness(25);
  ojos.clear();
  ojos.show();

  pinMode(PIN_TOUCH, INPUT);
  pinMode(PIN_PIR, INPUT);
  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);

  Wire.begin(SDA_PIN, SCL_PIN);

  pca.begin();
  pca.setPWMFreq(SERVO_FREQ);

  delay(1000);

  posicionInicial();

  Serial.println("Iniciando DFPlayer Mini...");
  dfSerial.begin(9600, SERIAL_8N1, DFPLAYER_RX, DFPLAYER_TX);

  if (dfPlayer.begin(dfSerial)) {
    dfplayerListo = true;
    dfPlayer.volume(22); // Volumen de 0 a 30
    Serial.println("DFPlayer iniciado correctamente.");
  } else {
    dfplayerListo = false;
    Serial.println("No se pudo iniciar el DFPlayer.");
    Serial.println("Revisa microSD, archivos, VCC, GND, TX/RX.");
  }

  Serial.println("Sistema listo");
  Serial.println("PIR -> sonido 003 + despierta + ojos naranja");
  Serial.println("HC-SR04 -> sonido 001 + animacion completa + ojos alerta");
  Serial.println("TTP223 -> sonido 002 + animacion completa + ojos azul/violeta");
  Serial.println("HC/PIR esperan alejamiento mayor a 45 cm");
  Serial.println("Touch NO necesita alejamiento");
}

// ---------------- LOOP ----------------

void loop() {
  int toque = digitalRead(PIN_TOUCH);
  int pir = digitalRead(PIN_PIR);
  float distancia = leerDistancia();

  bool toqueEvento = (toque == HIGH && toqueAnterior == LOW);
  toqueAnterior = toque;

  bool pirEvento = (pir == HIGH && pirAnterior == LOW);
  pirAnterior = pir;

  bool puedeActivarAuto = !animando && (millis() - ultimaActivacion > TIEMPO_ENTRE_ACTIVACIONES);
  bool puedeActivarTouch = !animando && (millis() - ultimoToqueManual > TIEMPO_ANTIRREBOTE_TOUCH);

  Serial.print("Estado: ");
  if (estado == REPOSO) Serial.print("REPOSO");
  if (estado == DESPIERTO) Serial.print("DESPIERTO");
  if (estado == ESPERANDO_ALEJAMIENTO) Serial.print("ESPERANDO_ALEJAMIENTO");

  Serial.print(" | PIR: ");
  Serial.print(pir);

  Serial.print(" | TOQUE: ");
  Serial.print(toque);

  Serial.print(" | DISTANCIA: ");
  if (distancia == -1) {
    Serial.println("Sin lectura");
  } else {
    Serial.print(distancia);
    Serial.println(" cm");
  }

  // ---------------- TOUCH ----------------
  // El touch funciona siempre que no haya una animación ejecutándose.
  // No necesita que la persona se aleje 45 cm.
  if (puedeActivarTouch && toqueEvento) {
    ultimoToqueManual = millis();
    animacionTouch();
    delay(300);
    return;
  }

  // ---------------- REPOSO ----------------
  // En reposo, el PIR despierta al búho.
  // Se usa pirEvento para evitar repeticiones si el PIR queda en HIGH.
  if (estado == REPOSO) {
    if (puedeActivarAuto && pirEvento) {
      despertarBuho();
    }
  }

  // ---------------- DESPIERTO ----------------
  // Si el búho despertó por PIR y alguien se acerca, activa HC.
  if (estado == DESPIERTO) {
    if (puedeActivarAuto && distancia > 0 && distancia <= DISTANCIA_ACTIVACION_CM) {
      animacionHC();
      delay(300);
      return;
    }

    if (millis() - tiempoDespiertoInicio > TIEMPO_DESPIERTO) {
      Serial.println("No hubo acercamiento. Buho vuelve a reposo.");
      estado = REPOSO;
      posicionInicial();
    }
  }

  // ---------------- ESPERANDO ALEJAMIENTO ----------------
  // Aquí se bloquean PIR y HC-SR04.
  // El touch sigue funcionando porque se revisa arriba.
  if (estado == ESPERANDO_ALEJAMIENTO) {
    if (distancia == -1 || distancia >= DISTANCIA_REARME_CM) {
      if (tiempoAlejadoInicio == 0) {
        tiempoAlejadoInicio = millis();
      }

      if (millis() - tiempoAlejadoInicio > TIEMPO_ALEJADO_REARME) {
        Serial.println("Persona alejada. Sistema rearmado para PIR y HC.");
        estado = REPOSO;
        tiempoAlejadoInicio = 0;
        posicionInicial();
      }
    } else {
      tiempoAlejadoInicio = 0;
    }
  }

  delay(300);
}