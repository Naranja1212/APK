#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h>

#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <esp_sleep.h>
#include <driver/gpio.h>
#include <esp_now.h>
#include <WiFi.h>
#include <Preferences.h>
#include <strings.h>
#include <Update.h>

// ==================================================
// MINI FACE BOT V44 - app por Bluetooth, buzzer de bajo consumo y animaciones aleatorias
// ESP32-C3 SuperMini + OLED 128x64
// ==================================================

U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);

#define SDA_PIN 5
#define SCL_PIN 6

#define BTN_PREV 2
#define BTN_NEXT 3
#define BTN_ACTION 4

// SENSOR MPU6050 (mismos pines I2C que la pantalla)
#define MPU_ADDR 0x68                      // 0x69 si AD0 va a 3V3
const float SHAKE_G = 1.3f;                // fuerza minima (menor = mas sensible)
const int SHAKE_ANGRY_AWAKE = 30;          // % de veces que se enfada (en vez de marearse) al agitarlo despierto
const int SHAKE_ANGRY_WOKEN = 60;          // % de veces que se enfada al despertarlo agitandolo
const int SHAKE_HITS = 3;                  // golpes seguidos para contar como agitar
const unsigned long DIZZY_TIME = 3500;     // ms de mareo tras la ultima sacudida
const unsigned long ALARM_TIME = 1000;     // ms de susto al despertar, antes de marearse
const unsigned long WAKE_TIME = 4700;      // ms del despertar al ENCENDER (tres intentos)
const unsigned long WAKE_SHORT_TIME = 2200; // ms del despertar cuando estaba dormido (dos intentos)
const float WAKE_HALF = 0.62f;               // cuanto abre los ojos a medias al despertar (0.66 = la mitad de su tamano abierto)
const unsigned long ANGRY_TIME = 9000;     // ms que dura el enfado
const unsigned long SAD_TIME = 8000;       // ms que dura la tristeza
const unsigned long WINK_TIME = 1900;      // ms del guino
const unsigned long SCREEN_OFF_AFTER = 20000;  // ms boca abajo antes de apagar la pantalla

// ORIENTACION: que eje del sensor apunta a cada lado de la pantalla.
// 1 = X, 2 = Y, 3 = Z (con signo menos = al reves).
// En tu placa: +X del sensor apunta hacia abajo de la pantalla, +Y a la derecha y +Z hacia fuera.
// Si las reacciones salen cambiadas, pon DEBUG_ORIENT a 1, abre el monitor serie
// y mira que numeros salen en cada posicion.
#define MAP_UP -1         // hacia arriba de la pantalla
#define MAP_RIGHT 2      // hacia la derecha de la pantalla
#define MAP_OUT 3         // hacia fuera de la pantalla (hacia quien la mira)
#define DEBUG_ORIENT 0

#define SERVICE_UUID "12345678-1234-1234-1234-123456789000"
#define CHARACTERISTIC_UUID "12345678-1234-1234-1234-123456789001"
#define OTA_UUID "12345678-1234-1234-1234-123456789002"   // por aqui llegan las actualizaciones desde la app

const int FW_VERSION = 44;                     // numero de version que le cuenta a la app
// Clave de actualizacion: EXACTAMENTE 16 caracteres. Tiene que ser la misma que en la app (OtaSender.java).
// Cambiala en los dos sitios para que nadie mas pueda actualizar a tu Troko. OJO: si la cambias en una
// version que luego subes por la app, a partir de ahi la app tendra que llevar la nueva.
const char OTA_SECRET[17] = "MiniTroko-OTA-26";
const size_t OTA_RING = 16384;                 // buffer de llegada (la app nunca manda mas de 12 KB sin confirmacion)
const uint32_t OTA_ACK_EVERY = 4096;           // cada cuantos bytes guardados en flash avisa a la app
const unsigned long OTA_TIMEOUT = 20000;       // ms sin recibir nada y se cancela la actualizacion
const int OTA_MIN_BAT = 25;                    // % minimo de bateria para empezar a actualizar
volatile bool otaActive = false;               // recibiendo una actualizacion ahora mismo
bool otaRebooting = false;                     // actualizacion lista, a punto de reiniciar

BLECharacteristic *characteristic = nullptr;

// ==================================================
// AJUSTES (cambia esto a tu gusto)
// ==================================================

const float STIFFNESS = 230.0f;            // mas alto = mas rapido
const float DAMPING = 17.0f;               // mas bajo = mas rebote
float batVolts = 0;
int batPercent = 100;
const unsigned long SLEEP_AFTER = 90000;   // ms sin tocarlo para dormirse
const int LOW_BAT_SLEEP_PCT = 20;          // boca arriba: con menos bateria que esto, SI se duerme por inactividad
const int LOW_BAT_FRAME_PCT = 25;          // con menos bateria que esto, la pantalla refresca mas despacio
const unsigned long LOW_BAT_FRAME = 50;    // ms por fotograma con poca bateria (unos 20 fps en vez de 33)
const unsigned long PLAY_FADE = 450;       // ms de entrada/salida suave al empezar o dejar de jugar
const unsigned long PONG_SOLO_MAX = 3600000UL; // el pong solo no caduca por tiempo: solo para con un movimiento, un giro o un boton
const unsigned long frameInterval = 30;    // ms (unos 33 fps)

// ---- AHORRO DE BATERIA ----
const int OLED_CONTRAST = 60;                 // brillo de la pantalla (0-255; 255 = maximo)
const int CPU_MHZ = 80;                       // no bajar de 80 (el Bluetooth lo necesita)
const unsigned long IDLE_FRAME = 70;          // ms por fotograma cuando duerme (unos 14 fps)
const unsigned long OFF_FRAME = 25;           // ms entre ciclos con la pantalla apagada
const int OLED_CONTRAST_SLEEP = 12;           // brillo mientras duerme (la cara se ve mas tenue y la pantalla gasta menos)
const int OLED_CONTRAST_LOWBAT = 30;          // brillo maximo con poca bateria
const unsigned long DISPLAY_REFRESH_MS = 2000; // aunque no cambie nada, reenvia la imagen cada tanto por si el bus fallo
const unsigned long MPU_EVERY = 20;           // ms entre lecturas del sensor de movimiento (despierto)
const unsigned long MPU_EVERY_SLEEP = 40;     // ... dormido
const unsigned long MPU_EVERY_OFF = 60;       // ... con la pantalla apagada
const float LOW_BAT_CUT = 3.20f;              // por debajo de esta tension apaga la pantalla
const float LOW_BAT_BACK = 3.40f;             // y vuelve a encenderla al subir de esta
const unsigned long LOW_BAT_PEEK = 4000;      // ms que se enciende al pulsar un boton con pila baja
const float EYE_SCALE = 1.4f;              // ancho de los ojos
const float EYE_SCALE_Y = 1.15f;           // alto de los ojos
const int TOP_MARGIN = 16;                 // franja amarilla: solo se usa para el indicador de bateria
const float GAZE_SCALE = 2.5f;             // recorrido horizontal de la mirada
const unsigned long TROKO_GESTURE_HOLD = 7000; // ms que se queda con cada gesto antes de volver a lo de siempre

// ---- BUZZER (consumo minimo) ----
#define BUZZER_PIN 7                           // GPIO libre del C3 SuperMini (evita 0,2,3,4,5,6 y los de arranque 8 y 9)
#define BUZZER_ACTIVE 0                        // 0 = pasivo (recomendado: suena por PWM) | 1 = activo (solo pitidos ON/OFF)
const uint8_t BUZZ_VOL_DEFAULT = 1;            // 0 = mudo, 1 = suave, 2 = medio, 3 = fuerte
const uint8_t BUZZ_DUTY[4] = {0, 10, 40, 128}; // ciclo de trabajo (sobre 255) de cada volumen: menos ciclo = menos corriente
const unsigned long BUZZ_GAP_AMBIENT = 700;    // ms minimos entre sonidos de ambiente
const unsigned long BUZZ_GAP_TOUCH = 150;      // ms minimos entre sonidos de interaccion (botones, menu)
const float BUZZ_BUDGET_MAX = 2500.0f;         // ms de sonido por minuto como maximo (presupuesto que se recarga solo)
const int BUZZ_MIN_BAT = 20;                   // con menos bateria que esto (%) solo suenan las alarmas

// ---- APP POR BLUETOOTH ----
const unsigned long APP_PET_HOLD = 2500;       // ms que mantiene la cara de caricia desde el ultimo mensaje de la app
const unsigned long APP_PET_TIMEOUT = 1500;    // ms sin mensajes de la app y se entiende que ha soltado
const unsigned long APP_PET_HEARTS_AFTER = 3000; // ms acariciando hasta que le salen corazones
const unsigned long APP_GAZE_HOLD = 2500;      // ms que mantiene la mirada puesta por la app antes de mirar a su aire

enum Effect { NINGUNO, CORAZONES, TEMBLOR, EXCLAMACION, GUINO, ZETAS, ALARMA, MAREO, RECUPERA, DESPIERTA, DESPIERTA_CORTO,
  SUSTO, ROTAR, BALANCEO, CURIOSEA, LLORAR, CONFUSO,
  BALON, MOSCA, MALABAR, PONG,
  ESCUCHA_FX, PENSAR_FX, EXITO_FX, CARINO_FX, COOL_FX, RISA_FX, RISA_OJOS_FX,
  SEGURO_FX, OOPS_FX, VERGUENZA_FX, RISA_APENADA_FX, SHOCK_FX };

// Posicion del robot (cae = hacia donde tira la gravedad)
enum Orient { O_VERTICAL, O_CAE_IZQ, O_CAE_DER, O_INVERTIDO, O_TUMBADO, O_BOCA_ABAJO };

struct Button {
  int pin;
  bool lastReading;
  bool stableState;
  unsigned long lastDebounce;
};

// ==================================================
// EXPRESIONES
// ==================================================

enum Expression {
  NEUTRAL, FELIZ, ENFADADO, SORPRENDIDO,
  TRISTE, CANSADO, SOSPECHA, DORMIDO,
  CURIOSO, SOMNOLIENTO,
  ESCUCHA, PENSANDO, EXITO, CARINO, COOL, RISA, RISA_OJOS, COMPLICIDAD,
  SEGURO, OOPS, VERGUENZA, RISA_APENADA, SHOCK
};

struct Face {
  float width;
  float height;
  float radius;
  float lid;     // parpado superior (0..1)
  float slant;   // + enfadado, - triste (pixeles)
  float happy;   // ojos en arco (0..1)
  float asym;    // diferencia de altura entre ojos
};

const Face faces[] = {
  // ancho alto radio parpado inclin feliz asim
  {  22,   26,   8,    0.00,    0,    0,    0 },  // NEUTRAL
  {  24,   22,  10,    0.00,    0,    1,    0 },  // FELIZ
  {  23,   21,   6,    0.18,   10,    0,    0 },  // ENFADADO
  {  20,   32,  10,    0.00,    0,    0,    0 },  // SORPRENDIDO
  {  21,   22,   8,    0.14,   -9,    0,    0 },  // TRISTE
  {  23,   22,   7,    0.52,   -2,    0,    0 },  // CANSADO
  {  23,   20,   6,    0.28,    3,    0,    7 },  // SOSPECHA
  {  22,    3,   1,    0.00,    0,    0,    0 },  // DORMIDO
  {  21,   30,  10,    0.00,    0,    0,    5 },  // CURIOSO
  {  23,   24,   7,    0.16,   -2,    0,    0 },  // SOMNOLIENTO
  {  22,   25,   8,    0.05,    0,    0,    0 },  // ESCUCHA
  {  21,   27,   8,    0.08,    0,    0,    3 },  // PENSANDO
  {  25,   25,  11,    0.00,    0,    1,    0 },  // EXITO
  {  24,   22,  10,    0.00,    0,    1,    0 },  // CARINO
  {  22,   19,   7,    0.22,    2,    0,    0 },  // COOL
  {  25,   23,  11,    0.00,    0,    1,    0 },  // RISA
  {  23,   20,   9,    0.38,    0,    1,    0 },  // RISA_OJOS
  {  23,   22,   9,    0.06,    0,    1,    4 },  // COMPLICIDAD
  {  24,   22,   7,    0.12,    3,    0,    0 },  // SEGURO
  {  20,   31,  10,    0.00,    0,    0,    0 },  // OOPS
  {  21,   20,   8,    0.32,   -3,    0,    5 },  // VERGUENZA
  {  24,   22,  10,    0.12,   -1,    1,    3 },  // RISA_APENADA
  {  19,   33,  10,    0.00,    0,    0,    0 }   // SHOCK
};

Expression currentExpression = NEUTRAL;

// Nota de un sonido: freq 0 = silencio
struct Note {
  uint16_t freq;
  uint16_t ms;
};

// ---- CATALOGO DE ANIMACIONES ----
// Todas las animaciones de MiniTroko en una sola tabla. Cada una dice en que
// posiciones puede salir sola (aleatoriamente) y cuanto dura (los tiempos de siempre).
#define W_UP 1      // derecho
#define W_SIDE 2    // de lado
#define W_FLAT 4    // boca arriba
#define W_ALL 7
#define AF_GAME 1   // es un juego: se corta con un movimiento o un boton
#define AF_WINK 2   // guino: sin parpadeos mientras dura

enum AnimId {
  AN_REPOSO, AN_ESCUCHA, AN_PENSANDO, AN_EXITO, AN_CARINO, AN_COOL, AN_FELIZ, AN_RISA, AN_RISA_OJOS,
  AN_COMPLICIDAD, AN_SEGURO, AN_OOPS, AN_VERGUENZA, AN_RISA_APENADA, AN_SORPRESA, AN_SHOCK, AN_ENFADO,
  AN_TRISTEZA,                                   // 0..17: los 18 "Gestos Troko" del menu
  AN_CURIOSEA, AN_SOSPECHA, AN_ABURRIDO, AN_BALANCEO, AN_GUINO, AN_SUSTO, AN_SUENO, AN_CONFUSO,
  AN_BALON, AN_MOSCA, AN_MALABAR, AN_PONG, AN_DESCANSO, AN_MAREO,
  AN_COUNT
};

struct Anim {
  const char *name;     // nombre para la app (sin tildes ni espacios)
  Expression expr;
  Effect fx;
  uint32_t ms;
  uint8_t where;        // donde puede salir sola (W_*); 0 = solo si la app (o el menu) lo pide
  uint8_t flags;        // AF_*
};

const Anim ANIMS[AN_COUNT] = {
  // nombre       cara          efecto           duracion (ms)               donde             marcas
  { "reposo",    NEUTRAL,      NINGUNO,         4000,                       0,                0 },
  { "escucha",   ESCUCHA,      ESCUCHA_FX,      TROKO_GESTURE_HOLD,         W_ALL,            0 },
  { "pensando",  PENSANDO,     PENSAR_FX,       TROKO_GESTURE_HOLD + 1000,  W_ALL,            0 },
  { "exito",     EXITO,        EXITO_FX,        TROKO_GESTURE_HOLD,         W_ALL,            0 },
  { "carino",    CARINO,       CARINO_FX,       TROKO_GESTURE_HOLD,         W_ALL,            0 },
  { "cool",      COOL,         COOL_FX,         TROKO_GESTURE_HOLD,         W_ALL,            0 },
  { "feliz",     FELIZ,        CORAZONES,       TROKO_GESTURE_HOLD,         W_ALL,            0 },
  { "risa",      RISA,         RISA_FX,         TROKO_GESTURE_HOLD,         W_ALL,            0 },
  { "risaojos",  RISA_OJOS,    RISA_OJOS_FX,    TROKO_GESTURE_HOLD,         W_ALL,            0 },
  { "complice",  COMPLICIDAD,  GUINO,           WINK_TIME + 5000,           W_ALL,            AF_WINK },
  { "seguro",    SEGURO,       SEGURO_FX,       TROKO_GESTURE_HOLD,         W_ALL,            0 },
  { "oops",      OOPS,         OOPS_FX,         TROKO_GESTURE_HOLD - 1500,  W_ALL,            0 },
  { "verguenza", VERGUENZA,    VERGUENZA_FX,    TROKO_GESTURE_HOLD,         W_ALL,            0 },
  { "risaapen",  RISA_APENADA, RISA_APENADA_FX, TROKO_GESTURE_HOLD,         W_ALL,            0 },
  { "sorpresa",  SORPRENDIDO,  EXCLAMACION,     TROKO_GESTURE_HOLD - 2000,  W_ALL,            0 },
  { "shock",     SHOCK,        SHOCK_FX,        TROKO_GESTURE_HOLD - 1500,  W_ALL,            0 },
  { "enfado",    ENFADADO,     TEMBLOR,         ANGRY_TIME,                 W_ALL,            0 },
  { "triste",    TRISTE,       LLORAR,          SAD_TIME,                   W_ALL,            0 },
  { "curiosea",  CURIOSO,      CURIOSEA,        3200,                       W_ALL,            0 },
  { "sospecha",  SOSPECHA,     NINGUNO,         2200,                       W_ALL,            0 },
  { "aburrido",  CANSADO,      ROTAR,           3500,                       W_ALL,            0 },
  { "balanceo",  FELIZ,        BALANCEO,        2800,                       W_ALL,            0 },
  { "guino",     NEUTRAL,      GUINO,           WINK_TIME,                  W_ALL,            AF_WINK },
  { "susto",     SORPRENDIDO,  SUSTO,           1800,                       W_SIDE,           0 },
  { "sueno",     CANSADO,      ZETAS,           3500,                       W_ALL,            0 },
  { "confuso",   CURIOSO,      CONFUSO,         2800,                       W_ALL,            0 },
  { "pelota",    FELIZ,        BALON,           4200,                       W_UP | W_FLAT,    AF_GAME },
  { "mosca",     CURIOSO,      MOSCA,           3600,                       W_UP | W_FLAT,    AF_GAME },
  { "malabares", FELIZ,        MALABAR,         4500,                       W_UP | W_FLAT,    AF_GAME },
  { "pong",      CURIOSO,      PONG,            PONG_SOLO_MAX,              W_FLAT,           AF_GAME },
  { "descanso",  FELIZ,        NINGUNO,         2200,                       W_UP | W_FLAT,    0 },
  { "mareo",     NEUTRAL,      MAREO,           DIZZY_TIME,                 0,                0 }
};

// ==================================================
// MUELLES: dan el efecto elastico a todo
// ==================================================

struct Spring {
  float value;
  float speed;
  float target;

  void update(float dt, float k, float d) {
    speed += ((target - value) * k - speed * d) * dt;
    value += speed * dt;
  }

  void snap(float v) { value = target = v; speed = 0; }
};

Spring sW, sH, sR, sLid, sSlant, sHappy, sAsym, sX, sY;
enum MultiState { MULTI_OFF, MULTI_SEARCH, MULTI_PLAY };
MultiState multiState = MULTI_OFF;

struct __attribute__((packed)) MultiPacket {
  uint8_t type;   // 0 HOLA (buscando pareja), 1 ESTADO (del anfitrion), 2 PALA (del invitado), 3 ADIOS
  float a, b, c;  // HOLA: sin usar. ESTADO: bola x,y + pala del anfitrion. PALA: mi pala en a.
  uint8_t s1, s2; // ESTADO: puntos del anfitrion, puntos del invitado
};
Spring sDuoFade;   // 0 = ojos normales, 1 = convertidos del todo en pala(s)
// Del reves: las dos bolas de goma intercambian sitio
const unsigned long SWAP_TIME = 750;      // ms de viaje
const unsigned long SWAP_BOUNCE = 550;    // ms del rebote al llegar
const float SWAP_STRETCH = 0.35f;         // cuanto se estiran (35 %)
bool eyesSwapped = false;
unsigned long swapStart = 0;
bool swapAnim = false;
Spring sTX, sTY;   // desplazamiento de los ojos por la gravedad

void setExpression(Expression e) {
  const Face &f = faces[e];

  if (e != currentExpression) {
    sH.speed -= 60;   // pequeno "pop" al cambiar
    sW.speed += 40;
  }

  currentExpression = e;

  sW.target = f.width;
  sH.target = f.height;
  sR.target = f.radius;
  sLid.target = f.lid;
  sSlant.target = f.slant;
  sHappy.target = f.happy;
  sAsym.target = f.asym;
}

// ==================================================
// ESTADO
// ==================================================

Effect effect = NINGUNO;
unsigned long effectStart = 0;

bool reacting = false;
unsigned long reactionEnd = 0;
unsigned long lastTouch = 0;

// Actividades espontaneas cuando MiniTroko lleva un rato sin interaccion.
bool autoActivityActive = false;
uint32_t autoActivityEnd = 0;
uint32_t autoBoredAfter = 60000;

unsigned long nextBlink = 0;
unsigned long blinkStart = 0;
bool blinking = false;
int blinksLeft = 0;
float blinkAmount = 0;

unsigned long nextGaze = 0;
unsigned long nextMood = 0;                 // siguiente gesto espontaneo estando derecho
unsigned long nextTumblePlay = 0;            // espera independiente antes de jugar boca arriba
int lastAnimId = -1;                         // ultima animacion del catalogo que se ha puesto
bool autoAnimations = true;                  // false = no hace gestos ni juegos por su cuenta (lo manda la app)

// App por Bluetooth: caricias y mirada
bool appPetting = false;                     // la app esta acariciandolo (o haciendole cosquillas) ahora mismo
bool appTickle = false;
unsigned long appGazeUntil = 0;              // hasta cuando manda la mirada puesta por la app
int affection = 40;                          // cariño 0..100: sube con las caricias, baja solo poco a poco
unsigned long lastFrame = 0;

void react(Expression e, Effect fx, unsigned long duration) {
  unsigned long now = millis();

  setExpression(e);
  effect = fx;
  effectStart = now;
  reacting = true;
  reactionEnd = now + duration;

  sX.target = 0;
  sY.target = 0;
  soundForEffect(fx);
}

// ==================================================
// PARPADEO (cierra rapido, abre mas lento, a veces doble)
// ==================================================

void updateBlink(unsigned long now) {
  if (multiState == MULTI_PLAY) return;   // las palas no parpadean
  const float CLOSE = 70, HOLD = 35, OPEN = 130;

  if (swapAnim && !blinking) nextBlink = now + 250;   // no parpadea mientras se cruzan
  if (!blinking && (long)(now - nextBlink) >= 0) {
    blinking = true;
    blinkStart = now;
    if (blinksLeft == 0) blinksLeft = (random(100) < 25) ? 2 : 1;
  }

  if (!blinking) return;

  float t = now - blinkStart;

  if (t < CLOSE) {
    blinkAmount = t / CLOSE;
  } else if (t < CLOSE + HOLD) {
    blinkAmount = 1;
  } else if (t < CLOSE + HOLD + OPEN) {
    float p = (t - CLOSE - HOLD) / OPEN;
    blinkAmount = (1 - p) * (1 - p);
  } else {
    blinkAmount = 0;
    blinking = false;
    blinksLeft--;
    nextBlink = now + (blinksLeft > 0 ? 90 : random(1800, 5000));
  }
}

// ==================================================
// SENSOR DE MOVIMIENTO MPU6050
// ==================================================

bool mpuReady = false;
Orient orient = O_VERTICAL;
bool flipSleep = false;   // dormido por ponerlo pantalla abajo
bool sideMode = false;            // reaccion de "estoy de lado" en curso
bool playMode = false;            // jugando boca arriba (se corta con cualquier movimiento o toque)
unsigned long nextSide = 0;       // cuando toca la siguiente reaccion de lado

bool isSide(Orient o) { return o == O_CAE_IZQ || o == O_CAE_DER; }

// Pantalla apagada para ahorrar bateria
bool screenOff = false;
unsigned long faceDownSince = 0;
bool lowBatCut = false;           // pila casi agotada: pantalla apagada
unsigned long lowBatPeekUntil = 0;
bool bleConnected = false;
float tiltR = 0;                      // inclinacion izq/der (de updateMotion); mueve mi pala en el pong a dos

// ==================================================
// BUZZER: sonidos cortos y baratos de energia
//  - Pasivo por PWM con poco ciclo de trabajo: menos corriente que a 50 %.
//  - Nunca bloquea el bucle (secuenciador por tiempo, sin delay ni tone()).
//  - Pausa minima entre sonidos y presupuesto de milisegundos por minuto.
//  - Callado si duerme, con la pantalla apagada o con la pila baja (salvo alarmas).
//  - En reposo el pin se suelta y queda a 0 V: no gasta nada.
// ==================================================
const Note SND_CLICK[]    = {{2600, 8}};
const Note SND_PURR[]     = {{880, 12}, {0, 25}, {880, 12}};
const Note SND_LOVE[]     = {{1319, 50}, {0, 15}, {1760, 50}, {2349, 80}};
const Note SND_WIN[]      = {{1568, 50}, {1976, 50}, {2349, 100}};
const Note SND_COOL[]     = {{1175, 40}, {1568, 70}};
const Note SND_GIGGLE[]   = {{2093, 30}, {0, 25}, {2349, 30}, {0, 25}, {2093, 30}, {0, 25}, {2637, 45}};
const Note SND_ANGRY[]    = {{440, 70}, {0, 30}, {392, 110}};
const Note SND_SAD[]      = {{988, 100}, {784, 110}, {523, 180}};
const Note SND_SURPRISE[] = {{1760, 30}, {2637, 60}};
const Note SND_WINK[]     = {{1760, 25}, {2637, 40}};
const Note SND_DIZZY[]    = {{880, 60}, {1100, 60}, {880, 60}, {1100, 60}};
const Note SND_WAKE[]     = {{523, 60}, {659, 60}, {784, 90}};
const Note SND_THINK[]    = {{1047, 35}, {0, 60}, {1175, 35}};
const Note SND_OOPS[]     = {{988, 45}, {740, 80}};
const Note SND_CONFUSED[] = {{1396, 35}, {1175, 35}, {1396, 35}};
const Note SND_ALERT[]    = {{2093, 80}, {0, 60}, {2093, 80}, {0, 60}, {2637, 150}};

uint8_t buzzVol = BUZZ_VOL_DEFAULT;
const Note *sndSeq = nullptr;
uint8_t sndLen = 0, sndIdx = 0, sndPrio = 0;
bool sndOn = false, sndAttached = false;
unsigned long sndNoteEnd = 0, sndEndedAt = 0, buzzBudgetAt = 0;
float buzzBudget = BUZZ_BUDGET_MAX;

#define SND(seq, prio) soundPlay(seq, (uint8_t)(sizeof(seq) / sizeof(seq[0])), prio)

#if BUZZER_ACTIVE
void bzOn(uint16_t f, uint8_t duty) { (void)f; (void)duty; digitalWrite(BUZZER_PIN, HIGH); }
void bzMute() { digitalWrite(BUZZER_PIN, LOW); }
void bzOff() { pinMode(BUZZER_PIN, OUTPUT); digitalWrite(BUZZER_PIN, LOW); }
#elif ESP_ARDUINO_VERSION_MAJOR >= 3
void bzOn(uint16_t f, uint8_t duty) {
  if (!sndAttached) sndAttached = ledcAttach(BUZZER_PIN, f, 8);
  else ledcChangeFrequency(BUZZER_PIN, f, 8);
  if (sndAttached) ledcWrite(BUZZER_PIN, duty);
}
void bzMute() { if (sndAttached) ledcWrite(BUZZER_PIN, 0); }
void bzOff() {
  if (sndAttached) { ledcWrite(BUZZER_PIN, 0); ledcDetach(BUZZER_PIN); sndAttached = false; }
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
}
#else
void bzOn(uint16_t f, uint8_t duty) {
  if (!sndAttached) { ledcAttachPin(BUZZER_PIN, 3); sndAttached = true; }
  ledcSetup(3, f, 8);
  ledcWrite(3, duty);
}
void bzMute() { if (sndAttached) ledcWrite(3, 0); }
void bzOff() {
  if (sndAttached) { ledcWrite(3, 0); ledcDetachPin(BUZZER_PIN); sndAttached = false; }
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
}
#endif

bool soundBusy() { return sndOn; }

void soundNote(unsigned long now) {
  const Note &n = sndSeq[sndIdx];
  if (n.freq == 0) bzMute();
  else bzOn(n.freq, BUZZ_DUTY[buzzVol > 3 ? 3 : buzzVol]);
  sndNoteEnd = now + n.ms;
}

void soundStop(unsigned long now) {
  bzOff();
  sndOn = false;
  sndSeq = nullptr;
  sndEndedAt = now;
}

// prio 0 = ambiente (reacciones), 1 = interaccion (botones), 2 = alarma (suena aunque duerma)
void soundPlay(const Note *seq, uint8_t len, uint8_t prio) {
  unsigned long now = millis();
  if (buzzVol == 0 || len == 0) return;
  if (prio < 2 && (screenOff || lowBatCut || currentExpression == DORMIDO || batPercent <= BUZZ_MIN_BAT)) return;
  if (sndOn && prio < sndPrio) return;
  if (!sndOn) {
    unsigned long gap = (prio == 0) ? BUZZ_GAP_AMBIENT : (prio == 1 ? BUZZ_GAP_TOUCH : 0);
    if (sndEndedAt != 0 && now - sndEndedAt < gap) return;
  }

  // Presupuesto: se recarga con el tiempo y cada sonido gasta lo que dura
  buzzBudget = fminf(BUZZ_BUDGET_MAX, buzzBudget + (float)(now - buzzBudgetAt) * (BUZZ_BUDGET_MAX / 60000.0f));
  buzzBudgetAt = now;
  float total = 0;
  for (uint8_t i = 0; i < len; i++) total += seq[i].ms;
  if (prio < 2 && buzzBudget < total) return;
  buzzBudget = fmaxf(0.0f, buzzBudget - total);

  sndSeq = seq;
  sndLen = len;
  sndIdx = 0;
  sndPrio = prio;
  sndOn = true;
  soundNote(now);
}

void soundUpdate(unsigned long now) {
  if (!sndOn || (long)(now - sndNoteEnd) < 0) return;
  sndIdx++;
  if (sndIdx >= sndLen) { soundStop(now); return; }
  soundNote(now);
}

void soundClick() { SND(SND_CLICK, 1); }
void soundAlert() { SND(SND_ALERT, 2); }

// Un sonido corto por cada tipo de reaccion (los juegos y gestos tranquilos van en silencio)
void soundForEffect(Effect fx) {
  switch (fx) {
    case CORAZONES: case CARINO_FX: SND(SND_LOVE, 0); break;
    case EXITO_FX: SND(SND_WIN, 0); break;
    case COOL_FX: case SEGURO_FX: SND(SND_COOL, 0); break;
    case RISA_FX: case RISA_OJOS_FX: case RISA_APENADA_FX: SND(SND_GIGGLE, 0); break;
    case TEMBLOR: SND(SND_ANGRY, 0); break;
    case LLORAR: SND(SND_SAD, 0); break;
    case EXCLAMACION: case SUSTO: case SHOCK_FX: case ALARMA: SND(SND_SURPRISE, 0); break;
    case GUINO: SND(SND_WINK, 0); break;
    case MAREO: SND(SND_DIZZY, 0); break;
    case DESPIERTA: case DESPIERTA_CORTO: SND(SND_WAKE, 0); break;
    case PENSAR_FX: SND(SND_THINK, 0); break;
    case OOPS_FX: case VERGUENZA_FX: SND(SND_OOPS, 0); break;
    case CONFUSO: SND(SND_CONFUSED, 0); break;
    default: break;
  }
}

// Solo manda la imagen a la pantalla si ha cambiado algo: cada envio son 1 KB por I2C
// (unos 23 ms con el bus ocupado), y con la cara quieta no hace falta repetirlo.
uint8_t lastShown[1024];
unsigned long lastShownAt = 0;
bool forceShow = true;

void flushDisplay() {
  const size_t n = 8UL * oled.getBufferTileWidth() * oled.getBufferTileHeight();
  const uint8_t *buf = oled.getBufferPtr();
  unsigned long now = millis();
  bool canCompare = n <= sizeof(lastShown);
  if (canCompare && !forceShow && now - lastShownAt < DISPLAY_REFRESH_MS && memcmp(buf, lastShown, n) == 0) return;
  oled.sendBuffer();
  if (canCompare) memcpy(lastShown, buf, n);
  lastShownAt = now;
  forceShow = false;
}

int shownContrast = OLED_CONTRAST;

// Dormido o con poca pila, la pantalla se ve mas tenue
void updateContrast() {
  int want = OLED_CONTRAST;
  if (batPercent <= LOW_BAT_FRAME_PCT) want = min(want, OLED_CONTRAST_LOWBAT);
  if (currentExpression == DORMIDO && !reacting) want = min(want, OLED_CONTRAST_SLEEP);
  if (want != shownContrast) {
    shownContrast = want;
    oled.setContrast(want);
  }
}

void screenPower(bool on) {
  if (screenOff == !on) return;
  screenOff = !on;
  oled.setPowerSave(on ? 0 : 1);
  if (on) forceShow = true;
}

// La enciende y reinicia la cuenta de los 20 s
void wakeScreen(unsigned long now) {
  if (lowBatCut) lowBatPeekUntil = now + LOW_BAT_PEEK;   // con pila baja solo se asoma un momento
  screenPower(true);
  faceDownSince = now;
}

void updateScreenPower(unsigned long now) {
  if (lowBatCut && (long)(now - lowBatPeekUntil) >= 0) {   // pila agotada: pantalla apagada
    screenPower(false);
    return;
  }
  if (orient == O_BOCA_ABAJO) {
    if (faceDownSince == 0) faceDownSince = now;
    if (now - faceDownSince >= SCREEN_OFF_AFTER) screenPower(false);
  } else {
    faceDownSince = 0;
    screenPower(true);
  }
}

bool mpuWrite(uint8_t reg, uint8_t value) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

// Aceleracion en g
bool mpuRead(float &ax, float &ay, float &az) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(MPU_ADDR, 6) != 6) return false;

  int16_t raw[3];
  for (int i = 0; i < 3; i++) {
    uint8_t high = Wire.read();
    uint8_t low = Wire.read();
    raw[i] = (int16_t)((high << 8) | low);
  }

  ax = raw[0] / 4096.0f;
  ay = raw[1] / 4096.0f;
  az = raw[2] / 4096.0f;
  return true;
}

// ==================================================
// MULTIJUGADOR: dos Mini Face Bot juegan al pong entre si.
// Pulsa el boton de WhatsApp en los dos aparatos casi a la vez (con unos
// segundos de margen) y, si se encuentran por ESP-NOW, se ponen a jugar.
// La inclinacion de cada aparato (el MPU6050) mueve su propia pala.
// NOTA: esto esta pensado para cuando tengas un segundo Mini Face Bot;
// con uno solo no hay con quien emparejarse y se queda "buscando".
// ==================================================
const unsigned long MULTI_SEARCH_TIME = 5000;   // ms que busca pareja tras pulsar el boton
const unsigned long MULTI_HELLO_EVERY = 220;    // ms entre avisos mientras busca
const unsigned long MULTI_SEND_EVERY = 60;      // ms entre paquetes del juego ya emparejados
const unsigned long MULTI_TIMEOUT = 1500;       // ms sin noticias del otro: se corta la partida
const int MULTI_WIN_SCORE = 5;                  // puntos para ganar la partida

bool amHost = false;                  // el MAC mas alto hace de "mesa" (lleva la fisica de la bola)
uint8_t peerMac[6] = {0};
bool havePeer = false;
unsigned long multiSearchEnd = 0, nextHello = 0, nextMultiSend = 0, lastPeerPacket = 0;
unsigned long nextDuoStep = 0;             // ritmo fijo de la fisica de la bola (no cada vuelta de loop)
const unsigned long DUO_STEP_EVERY = 33;   // ms entre pasos de la bola (unos 30 por segundo)

float duoMyPaddle = 0.5f, duoPeerPaddle = 0.5f;           // 0 = arriba, 1 = abajo
float duoBallX = 0.5f, duoBallY = 0.5f, duoBallVX = 0, duoBallVY = 0;   // x: 0 = lado del anfitrion
uint8_t duoScoreMe = 0, duoScorePeer = 0;

const uint8_t MULTI_BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// La radio Wi-Fi solo se enciende para buscar pareja o jugar al pong a dos; el resto del tiempo
// esta apagada (encendida y escuchando gasta decenas de mA, mas que todo lo demas junto).
bool radioOn = false;

void multiRadioOn() {
  if (radioOn) return;
  WiFi.mode(WIFI_STA);
  if (esp_now_init() == 0) {
    esp_now_register_recv_cb(onMultiRecv);
    radioOn = true;
  } else {
    Serial.println("ESP-NOW no se pudo iniciar");
    WiFi.mode(WIFI_OFF);
  }
}

void multiRadioOff() {
  if (!radioOn) return;
  esp_now_deinit();
  WiFi.mode(WIFI_OFF);
  radioOn = false;
}

void multiSend(const uint8_t *mac, const MultiPacket &pkt) {
  if (!radioOn) return;
  esp_now_send(mac, (const uint8_t *)&pkt, sizeof(pkt));
}

void duoResetBall(int dir) {
  duoBallX = 0.5f;
  duoBallY = 0.5f;
  duoBallVX = 0.016f * dir;
  duoBallVY = (random(0, 2) ? 1 : -1) * 0.010f;
}

void multiEndMatch() {
  multiState = MULTI_OFF;
  havePeer = false;
  duoScoreMe = duoScorePeer = 0;
}

void multiStartSearch(unsigned long now) {
  if (multiState == MULTI_PLAY) {           // si ya esta jugando, el boton corta la partida
    MultiPacket bye = {3, 0, 0, 0, 0, 0};
    if (havePeer) multiSend(peerMac, bye);
    multiEndMatch();
    return;
  }
  if (multiState == MULTI_SEARCH) return;    // ya esta buscando
  multiRadioOn();
  if (!radioOn) return;
  multiState = MULTI_SEARCH;
  havePeer = false;
  multiSearchEnd = now + MULTI_SEARCH_TIME;
  nextHello = now;
}

void onMultiRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  const uint8_t *mac = info->src_addr;
  if (len != (int)sizeof(MultiPacket)) return;
  MultiPacket pkt;
  memcpy(&pkt, data, sizeof(pkt));
  unsigned long now = millis();

  if (pkt.type == 0) {                                   // HOLA de otro Mini Face Bot
    if (multiState == MULTI_SEARCH && !havePeer) {
      memcpy(peerMac, mac, 6);
      havePeer = true;
      uint8_t myMac[6] = {0};
      WiFi.macAddress(myMac);
      amHost = memcmp(myMac, peerMac, 6) > 0;             // el MAC mas alto es quien lleva la bola
      esp_now_peer_info_t info = {};
      memcpy(info.peer_addr, peerMac, 6);
      info.channel = 0;
      info.encrypt = false;
      esp_now_add_peer(&info);
      multiState = MULTI_PLAY;
      lastPeerPacket = now;
      duoScoreMe = duoScorePeer = 0;
      if (amHost) duoResetBall(random(2) ? 1 : -1);

      // Puede que el otro aun no se haya enterado: le contesto directamente
      // para que tambien se empareje, aunque el suyo ya no me oiga por el aire.
      MultiPacket echo = {0, 0, 0, 0, 0, 0};
      multiSend(peerMac, echo);
    }
    return;
  }

  if (multiState != MULTI_PLAY || !havePeer || memcmp(mac, peerMac, 6) != 0) return;
  lastPeerPacket = now;

  if (pkt.type == 3) {        // el otro ha cortado la partida
    multiEndMatch();
  } else if (amHost && pkt.type == 2) {
    duoPeerPaddle = pkt.a;                                // la pala del invitado
  } else if (!amHost && pkt.type == 1) {
    duoBallX = pkt.a; duoBallY = pkt.b;
    duoPeerPaddle = pkt.c;                                // la pala del anfitrion
    duoScoreMe = pkt.s2;
    duoScorePeer = pkt.s1;
  }
}

// La fisica del partido solo la lleva el anfitrion; el invitado solo manda
// su pala y dibuja lo que le llega.
void multiStep(unsigned long now) {
  if (multiState == MULTI_OFF) {
    multiRadioOff();            // aqui (y no en la funcion de recepcion) para apagarla sin riesgos
    return;
  }

  wakeScreen(now);
  lastTouch = now;

  if (multiState == MULTI_SEARCH) {
    if ((long)(now - multiSearchEnd) >= 0) { multiEndMatch(); return; }
    if ((long)(now - nextHello) >= 0) {
      MultiPacket hello = {0, 0, 0, 0, 0, 0};
      multiSend(MULTI_BCAST, hello);
      nextHello = now + MULTI_HELLO_EVERY;
    }
    return;
  }

  if (now - lastPeerPacket > MULTI_TIMEOUT) {   // se ha perdido al otro aparato
    multiEndMatch();
    return;
  }

  duoMyPaddle = constrain(0.5f - tiltR * 0.6f, 0.08f, 0.92f);

  if (amHost) {
    float hostPaddle = duoMyPaddle, guestPaddle = duoPeerPaddle;

    // La bola avanza a un ritmo fijo (no en cada vuelta del bucle, que es mucho mas seguido)
    if ((long)(now - nextDuoStep) >= 0) {
      nextDuoStep = now + DUO_STEP_EVERY;

      duoBallX += duoBallVX;
      duoBallY += duoBallVY;
      if (duoBallY < 0.04f || duoBallY > 0.96f) duoBallVY = -duoBallVY;

      if (duoBallX < 0.06f) {
        if (fabsf(duoBallY - hostPaddle) < 0.16f) duoBallVX = fabsf(duoBallVX);
        else { duoScorePeer++; duoResetBall(1); }
      } else if (duoBallX > 0.94f) {
        if (fabsf(duoBallY - guestPaddle) < 0.16f) duoBallVX = -fabsf(duoBallVX);
        else { duoScoreMe++; duoResetBall(-1); }
      }
    }

    if ((long)(now - nextMultiSend) >= 0) {
      MultiPacket state = {1, duoBallX, duoBallY, hostPaddle, duoScoreMe, duoScorePeer};
      multiSend(peerMac, state);
      nextMultiSend = now + MULTI_SEND_EVERY;
    }

    if (duoScoreMe >= MULTI_WIN_SCORE || duoScorePeer >= MULTI_WIN_SCORE) {
      MultiPacket bye = {3, 0, 0, 0, 0, 0};
      multiSend(peerMac, bye);
      multiEndMatch();
    }
  } else {
    if ((long)(now - nextMultiSend) >= 0) {
      MultiPacket paddle = {2, duoMyPaddle, 0, 0, 0, 0};
      multiSend(peerMac, paddle);
      nextMultiSend = now + MULTI_SEND_EVERY;
    }
  }
}

// Despierto lee el sensor 50 veces por segundo; dormido o con la pantalla apagada, menos
unsigned long mpuInterval() {
  if (screenOff) return MPU_EVERY_OFF;
  if (currentExpression == DORMIDO && !reacting && multiState != MULTI_PLAY) return MPU_EVERY_SLEEP;
  return MPU_EVERY;
}

void setupMotion() {
  mpuReady = mpuWrite(0x6B, 0x00) &&   // despertar el sensor
             mpuWrite(0x1A, 0x03) &&   // filtro de ruido
             mpuWrite(0x1C, 0x10);     // rango +-8 g
  if (mpuReady) {
    // Solo se usa el acelerometro: giroscopios en reposo (el chip pasa de unos 3,8 mA a unos 0,5 mA),
    // sin sensor de temperatura y con el reloj interno (el de los giroscopios ya no corre).
    mpuWrite(0x6C, 0x07);   // PWR_MGMT_2: STBY_XG | STBY_YG | STBY_ZG
    mpuWrite(0x6B, 0x08);   // PWR_MGMT_1: TEMP_DIS, reloj interno de 8 MHz
  }

  Serial.println(mpuReady ? "MPU6050 listo" : "MPU6050 NO encontrado");
}

bool wakeAngry = false;                    // al terminar el susto del despertar, se enfada en vez de marearse

void onShake(unsigned long now) {
  if (multiState == MULTI_PLAY) return;   // mientras se juega al pong, inclinar es la pala, no una sacudida
  wakeScreen(now);
  lastTouch = now;
  playMode = false;    // cualquier movimiento notable corta el juego
  appPetting = false;
  static unsigned long lastShakeNtf = 0;
  if (now - lastShakeNtf > 2000) { lastShakeNtf = now; notifyApp("EV:SHAKE"); }

  if (currentExpression == DORMIDO) {
    flipSleep = false;
    wakeAngry = random(100) < SHAKE_ANGRY_WOKEN;
    // Despierta como con el boton (ojos que se abren con rebote), con los "!",
    // y cuando termina el susto se marea
    react(SORPRENDIDO, ALARMA, ALARM_TIME);
    blinking = false;
    blinkAmount = 0;
    nextBlink = now + ALARM_TIME + 500;
  } else if (effect == MAREO) {
    reactionEnd = now + DIZZY_TIME;        // sigue agitando: sigue mareado
  } else if (effect == TEMBLOR && currentExpression == ENFADADO) {
    reactionEnd = now + ANGRY_TIME;        // si sigue agitandolo, sigue enfadado
  } else if (effect != ALARMA) {
    if (random(100) < SHAKE_ANGRY_AWAKE) react(ENFADADO, TEMBLOR, ANGRY_TIME);   // a veces se enfada
    else react(NEUTRAL, MAREO, DIZZY_TIME);
  }
}

// ==================================================
// ORIENTACION
// ==================================================

float pick(int map, float a, float b, float c) {
  float v = (map == 1 || map == -1) ? a : (map == 2 || map == -2) ? b : c;
  return map < 0 ? -v : v;
}

// Cara que corresponde a la posicion actual
void applyOrientation(unsigned long now) {
  sX.target = 0;
  sY.target = 0;

  switch (orient) {
    case O_VERTICAL:
      setExpression(NEUTRAL);
      break;
    case O_CAE_IZQ:
    case O_CAE_DER:
      setExpression(NEUTRAL);       // los ojos resbalan hacia abajo; luego viene otra reaccion
      nextSide = now + random(1200, 2600);
      break;
    case O_INVERTIDO:
      setExpression(NEUTRAL);       // los ojos se vuelven dos gotas que se dan la vuelta
      break;
    case O_TUMBADO:
      setExpression(NEUTRAL);       // boca arriba: como si estuviera normal
      break;
    case O_BOCA_ABAJO:              // pantalla contra la mesa: a dormir
      setExpression(DORMIDO);
      effect = ZETAS;
      effectStart = now;
      sY.target = 6;
      flipSleep = true;
      break;
  }
}

void onOrientation(Orient newOrient, unsigned long now) {
  Orient old = orient;
  orient = newOrient;

  if (multiState == MULTI_PLAY) return;   // inclinarlo mueve la pala; no reacciona a la postura

  if (currentExpression == DORMIDO) {
    // Dormido no se despierta por girarlo, salvo que durmiera pantalla abajo
    if (flipSleep && newOrient != O_BOCA_ABAJO) {
      flipSleep = false;
      lastTouch = now;
      react(SOMNOLIENTO, DESPIERTA_CORTO, WAKE_SHORT_TIME);
      blinking = false;
      blinkAmount = 0;
      blinksLeft = 0;
      nextBlink = now + WAKE_SHORT_TIME + 800;
    }
    return;
  }

  lastTouch = now;
  if (newOrient == O_TUMBADO && old != O_TUMBADO) {
    nextTumblePlay = now + random(90000L, 180001L);
  }
  if (newOrient == O_VERTICAL && old != O_VERTICAL) {
    nextMood = now + random(45000L, 100001L);
  }

  // Si cambia de posicion, se corta la reaccion de lado o el juego que estuviera haciendo
  if ((sideMode || playMode) && newOrient != old) {
    bool wasPlaying = playMode;
    sideMode = false;
    playMode = false;
    if (wasPlaying && reacting &&
        (effect == BALON || effect == MOSCA || effect == MALABAR || effect == PONG)) {
      // se incorpora con fluidez: deja que la animacion de juego se desvanezca
      // en vez de cortarla en seco (la propia fluidez de entrada/salida ya
      // existente hace el resto con playFade)
      if ((long)(reactionEnd - now) > (long)PLAY_FADE) reactionEnd = now + PLAY_FADE;
    } else {
      reacting = false;
      effect = NINGUNO;
    }
  }

  if (reacting) return;                // al acabar la reaccion se aplica la posicion

  if (old == O_INVERTIDO && newOrient == O_VERTICAL) {
    react(CANSADO, NINGUNO, 1300);                      // y luego respira aliviado
  } else if (isSide(newOrient)) {
    react(SORPRENDIDO, SUSTO, 1100);                    // "ay, me caigo!"
    sideMode = true;
  } else {
    applyOrientation(now);
    nextBlink = now + 150;
  }
}

void updateMotion(unsigned long now) {
  static unsigned long lastSample = 0, lastHit = 0, lastShake = 0, candSince = 0, lastDebug = 0;
  static float hx = 0, hy = 0, hz = 0;     // direccion del ultimo golpe
  static float gx = 0, gy = 0, gz = 0;     // gravedad (media lenta)
  static bool first = true;
  static int hits = 0;
  static Orient cand = O_VERTICAL;

  if (!mpuReady || now - lastSample < mpuInterval()) return;
  lastSample = now;

  float ax, ay, az;
  if (!mpuRead(ax, ay, az)) return;

  if (first) {
    gx = ax; gy = ay; gz = az;
    first = false;
    return;
  }

  float dx = ax - gx, dy = ay - gy, dz = az - gz;
  float force = sqrtf(dx * dx + dy * dy + dz * dz);

  gx += dx * 0.05f;
  gy += dy * 0.05f;
  gz += dz * 0.05f;

  // Agitar = golpes fuertes que van y vienen (cambian de sentido).
  // Girar el robot de golpe es un solo empujon y no cuenta.
  if (force > SHAKE_G && now - lastHit >= 120) {
    bool newSeries = now - lastHit >= 500;
    bool opposite = dx * hx + dy * hy + dz * hz < 0;

    if (newSeries || opposite) {
      hits = newSeries ? 1 : hits + 1;
      lastHit = now;
      hx = dx; hy = dy; hz = dz;
      if (hits >= 2) lastShake = now;
      if (hits >= SHAKE_HITS) onShake(now);
    }
  }

  // ---- Orientacion (se ignora mientras se agita o esta mareado) ----
  float u = pick(MAP_UP, gx, gy, gz);       // +1 = derecho
  float r = pick(MAP_RIGHT, gx, gy, gz);    // +1 = el lado derecho de la pantalla mira arriba
  float o = pick(MAP_OUT, gx, gy, gz);      // +1 = pantalla mirando al techo

  (void)lastDebug;
#if DEBUG_ORIENT
  if (now - lastDebug > 1000) {
    lastDebug = now;
    Serial.printf("arriba=%.2f derecha=%.2f fuera=%.2f orient=%d\n", u, r, o, (int)orient);
  }
#endif

  bool calm = now - lastShake > 1500 && effect != MAREO && effect != ALARMA && effect != RECUPERA;
  if (!calm) {
    cand = orient;
    return;
  }

  // Sigue en la posicion actual mientras no se aleje mucho (evita parpadeos entre posiciones)
  bool holds = (orient == O_VERTICAL && u > 0.5f) || (orient == O_INVERTIDO && u < -0.5f) ||
               (orient == O_CAE_IZQ && r > 0.5f) || (orient == O_CAE_DER && r < -0.5f) ||
               (orient == O_TUMBADO && o > 0.5f) || (orient == O_BOCA_ABAJO && o < -0.5f);

  Orient want = orient;
  if (!holds) {
    if (u > 0.7f) want = O_VERTICAL;
    else if (u < -0.7f) want = O_INVERTIDO;
    else if (r > 0.7f) want = O_CAE_IZQ;
    else if (r < -0.7f) want = O_CAE_DER;
    else if (o > 0.7f) want = O_TUMBADO;
    else if (o < -0.7f) want = O_BOCA_ABAJO;
  }

  if (want == orient) {
    cand = orient;
  } else if (want != cand) {
    cand = want;
    candSince = now;
  } else if (now - candSince >= 600) {      // tiene que mantenerse 0,6 s
    onOrientation(want, now);
  }

  tiltR = constrain(r, -1.0f, 1.0f);   // para el futuro pong a dos: mueve mi pala

  // Los ojos resbalan hacia donde tira la gravedad
  float tx = 0, ty = 0;
  float rr = tiltR;

  if (currentExpression != DORMIDO) {
    switch (orient) {
      case O_VERTICAL:   tx = -rr * 5; break;
      case O_CAE_IZQ:
      case O_CAE_DER:    tx = -rr * 7; break;
      case O_INVERTIDO:  tx = -rr * 3; break;
      case O_TUMBADO:    tx = -rr * 5; break;
      default: break;
    }
  }

  sTX.target = tx;
  sTY.target = ty;
}

// ==================================================
// COMPORTAMIENTO AUTOMATICO
// ==================================================

// Busca una animacion por numero ("12") o por nombre ("risa"). -1 si no existe.
int findAnim(const char *s) {
  if (s[0] >= '0' && s[0] <= '9') {
    int n = atoi(s);
    return (n >= 0 && n < AN_COUNT) ? n : -1;
  }
  for (int i = 0; i < AN_COUNT; i++) {
    if (strcasecmp(s, ANIMS[i].name) == 0) return i;
  }
  return -1;
}

// Elige al azar entre las animaciones permitidas en esa posicion, sin repetir
// ninguna de las dos ultimas.
int pickRandomAnim(uint8_t where) {
  static int hist[2] = {-1, -1};
  uint8_t cand[AN_COUNT];
  uint8_t n = 0;
  for (int i = 0; i < AN_COUNT; i++) {
    if ((ANIMS[i].where & where) && i != hist[0] && i != hist[1]) cand[n++] = i;
  }
  if (n == 0) return AN_FELIZ;
  int id = cand[random(0, n)];
  hist[1] = hist[0];
  hist[0] = id;
  return id;
}

// Pone una animacion del catalogo. overrideMs = 0 usa su duracion de siempre.
bool playAnim(uint8_t id, uint32_t overrideMs) {
  if (id >= AN_COUNT) return false;
  const Anim &a = ANIMS[id];
  unsigned long now = millis();
  uint32_t ms = overrideMs ? overrideMs : a.ms;

  sideMode = false;
  playMode = (a.flags & AF_GAME) != 0;
  react(a.expr, a.fx, ms);
  if (a.flags & AF_WINK) {
    blinking = false;          // sin parpadeos en mitad del guino
    blinkAmount = 0;
    blinksLeft = 0;
    nextBlink = now + WINK_TIME + 600;
  }
  lastAnimId = id;
  notifyAnim(id);
  return true;
}

// Derecho: gesto o juego aleatorio de los que pueden salir estando de pie
void startRandomMood(unsigned long now) {
  (void)now;
  playAnim(pickRandomAnim(W_UP), 0);
}

// Boca arriba: se entretiene solo con cosas distintas
void startPlayReaction(unsigned long now) {
  (void)now;
  playAnim(pickRandomAnim(W_FLAT), 0);
  playMode = true;       // boca arriba, cualquier movimiento o boton corta lo que haga
}

// Inicia una actividad visual espontanea durante un tiempo aleatorio de 2 a 5 minutos.
void startBoredActivity(uint32_t now) {
  static const uint8_t games[3] = {AN_BALON, AN_MOSCA, AN_MALABAR};
  uint32_t duration = (uint32_t)random(120000L, 300001L);

  autoActivityActive = true;
  autoActivityEnd = now + duration;
  lastTouch = now;  // evita que entre en reposo mientras juega
  playAnim(games[random(0, 3)], duration);
  Serial.printf("MiniTroko: actividad espontanea durante %lu segundos\n", (unsigned long)(duration / 1000UL));
}

// De lado no se queda con una sola cara: encadena reacciones distintas
void startSideReaction(unsigned long now) {
  (void)now;
  playAnim(pickRandomAnim(W_SIDE), 0);
  sideMode = true;
}

void updateBehavior(unsigned long now) {

  if (multiState == MULTI_PLAY) return;   // jugando al pong a dos no hace de las suyas

  // Tras el susto del despertar viene el mareo
  if (effect == ALARMA && (long)(now - reactionEnd) >= 0) {
    if (wakeAngry) react(ENFADADO, TEMBLOR, ANGRY_TIME);   // se despierta de mal humor
    else react(NEUTRAL, MAREO, DIZZY_TIME);
    wakeAngry = false;
    return;
  }

  // Despues del mareo, sacude la cabeza para recuperarse
  if (effect == MAREO && (long)(now - reactionEnd) >= 0) {
    react(CANSADO, RECUPERA, 1500);
    nextBlink = now + 500;
    return;
  }

  if (reacting && (long)(now - reactionEnd) >= 0) {
    reacting = false;
    sideMode = false;
    playMode = false;
    effect = NINGUNO;
    if (autoActivityActive) {
      autoActivityActive = false;
      lastTouch = now;
      autoBoredAfter = random(45000L, 75001L);
      Serial.println("MiniTroko: actividad espontanea terminada");
    }
    applyOrientation(now);
    sX.target = 0;
    sY.target = 0;
    // Pausa amplia y variable entre gestos para que no parezca una sucesion continua.
    nextMood = now + random(45000L, 100001L);       // 45 s a 1 min 40 s
    nextTumblePlay = now + random(90000L, 180001L); // 1 min 30 s a 3 min boca arriba
    nextGaze = now + random(800, 2000);
  }

  if (reacting || currentExpression == DORMIDO) return;

  // Si lleva un rato sin interaccion, se entretiene por su cuenta.
  // Solo inicia actividades estando despierto y en posicion vertical o boca arriba.
  if (autoAnimations && !autoActivityActive && !screenOff && orient == O_VERTICAL &&
      now - lastTouch >= autoBoredAfter) {
    startBoredActivity(now);
    return;
  }

  // Se duerme si nadie lo toca. Boca arriba no se cansa de jugar: solo se
  // duerme asi si le queda poca bateria, para ahorrarla.
  bool mayDoze = (orient != O_TUMBADO) || batPercent <= LOW_BAT_SLEEP_PCT;
  if (mayDoze && now - lastTouch >= SLEEP_AFTER) {
    setExpression(DORMIDO);
    effect = ZETAS;
    effectStart = now;
    sX.target = 0;
    sY.target = 6;
    return;
  }

  // De lado: una reaccion distinta cada pocos segundos
  if (isSide(orient)) {
    if (autoAnimations && (long)(now - nextSide) >= 0) startSideReaction(now);
    return;
  }

  // Boca arriba: espera bastante antes de iniciar otra partida/actividad en solitario.
  // El temporizador es independiente del de los gestos normales.
  if (orient == O_TUMBADO) {
    if (autoAnimations && (long)(now - nextTumblePlay) >= 0) {
      startPlayReaction(now);
    }
    return;
  }

  // Los gestos espontaneos solo aparecen estando derecho.
  if (orient != O_VERTICAL) return;

  // Miradas rapidas hacia los lados
  if ((long)(now - nextGaze) >= 0 && (long)(now - appGazeUntil) >= 0) {
    if (random(100) < 40) {
      sX.target = 0;
      sY.target = 0;
    } else {
      sX.target = random(-6, 7);
      sY.target = random(-5, 6);
    }
    if (random(100) < 20) nextBlink = now;
    nextGaze = now + random(900, 3200);
  }

  // Gestos espontaneos: ahora salen TODAS las animaciones que pueden salir de pie
  // (los 17 gestos Troko, las reacciones de lado y los juegos cortos), sin repetir
  // las anteriores y con la misma pausa larga de siempre entre una y otra.
  if (autoAnimations && (long)(now - nextMood) >= 0) {
    startRandomMood(now);
  }
}

// ==================================================
// JUEGOS (boca arriba): posicion de la pelota / la mosca,
// compartida entre el movimiento de los ojos y el dibujo
// ==================================================
float ballBounceX(unsigned long t) {
  float p = fmodf(t / 1400.0f, 2.0f);
  return (p < 1.0f) ? p : 2.0f - p;              // va y vuelve, de 0 a 1
}
float ballBounceY(unsigned long t) {
  float p = fmodf(t / 700.0f, 1.0f);
  return fabsf(sinf(p * 3.1416f));               // bote: 0 abajo, 1 arriba
}
float flyX(unsigned long t) { return 0.5f + 0.42f * sinf(t * 0.0021f) * cosf(t * 0.0007f + 1.0f); }
float flyY(unsigned long t) { return 0.5f + 0.38f * sinf(t * 0.0033f + 2.0f); }

// Ojos mareados: rebote de lado a lado (triangular, no un simple vaiven suave)
float dizzyBounceX(unsigned long t) {
  float p = fmodf(t * 0.0032f, 2.0f);
  float tri = (p < 1.0f) ? p : 2.0f - p;     // 0 -> 1 -> 0
  return tri * 2.0f - 1.0f;                   // -1 .. 1
}

// Pong de toda la vida: una pelotita rebota entre dos "raquetas" que la siguen solas
float triWave(unsigned long t, float period) {
  float p = fmodf(t / period, 2.0f);
  return (p < 1.0f) ? p : 2.0f - p;              // 0..1..0
}
float pongX(unsigned long t) { return triWave(t, 1700.0f); }
float pongY(unsigned long t) { return triWave(t, 1050.0f); }

// Suaviza el principio y el final de cada reaccion de juego: 0 al entrar/salir, 1 en medio
float playFade(unsigned long t) {
  float in = constrain((float)t / PLAY_FADE, 0.0f, 1.0f);
  float total = (reactionEnd > effectStart) ? (float)(reactionEnd - effectStart) : (float)t + PLAY_FADE;
  float out = constrain((total - (float)t) / PLAY_FADE, 0.0f, 1.0f);
  return min(in, out);
}

// ==================================================
// DIBUJO DE UN OJO
// ==================================================

// Gira 180 grados lo dibujado en la zona azul (filas 16-63) sin tocar las amarillas
static uint8_t rev8(uint8_t v) {
  v = (v >> 4) | (v << 4);
  v = ((v & 0xCC) >> 2) | ((v & 0x33) << 2);
  v = ((v & 0xAA) >> 1) | ((v & 0x55) << 1);
  return v;
}

void flipBlueZone() {
  uint8_t *b = oled.getBufferPtr();            // 8 paginas de 128 bytes; filas 16-63 = paginas 2-7
  for (int p = 2; p <= 4; p++) {
    for (int x = 0; x < 128; x++) {
      uint8_t *a = &b[p * 128 + x];
      uint8_t *c = &b[(9 - p) * 128 + (127 - x)];
      uint8_t ta = *a, tc = *c;
      *a = rev8(tc);
      *c = rev8(ta);
    }
  }
}

// ==================================================
// BATERIA (divisor de 2 resistencias iguales -> GPIO0)
// ==================================================
const int BAT_PIN = 0;                 // punto medio del divisor
const float BAT_DIVIDER = 2.0f;        // 100k + 100k -> la mitad de tension
const float BAT_CAL = 1.00f;           // ajuste fino: tension_real / tension_que_marca
const unsigned long BAT_EVERY = 2000;  // ms entre lecturas

unsigned long nextBat = 0;

int percentFromVolts(float v) {        // curva tipica de una pila de litio
  static const float tv[10] = {3.30f, 3.40f, 3.50f, 3.60f, 3.70f, 3.80f, 3.90f, 4.00f, 4.10f, 4.20f};
  static const float tp[10] = {0, 5, 10, 20, 35, 50, 65, 80, 90, 100};
  if (v <= tv[0]) return 0;
  if (v >= tv[9]) return 100;
  for (int i = 1; i < 10; i++) {
    if (v <= tv[i]) return (int)(tp[i - 1] + (tp[i] - tp[i - 1]) * (v - tv[i - 1]) / (tv[i] - tv[i - 1]) + 0.5f);
  }
  return 100;
}

void updateBattery(unsigned long now, bool force) {
  if (!force && (long)(now - nextBat) < 0) return;
  nextBat = now + BAT_EVERY;

  long sum = 0;
  for (int i = 0; i < 16; i++) sum += analogReadMilliVolts(BAT_PIN);
  float v = (sum / 16.0f) / 1000.0f * BAT_DIVIDER * BAT_CAL;

  batVolts = (force || batVolts < 1.0f) ? v : batVolts * 0.8f + v * 0.2f;   // suaviza
  batPercent = percentFromVolts(batVolts);

  if (batVolts > 2.0f) {                         // (por debajo de 2 V no hay divisor conectado)
    if (!lowBatCut && batVolts < LOW_BAT_CUT) lowBatCut = true;
    else if (lowBatCut && batVolts > LOW_BAT_BACK) lowBatCut = false;
  }
}

// Digitos de 3x5 pixeles (cada fila son 3 bits)
const uint8_t DIG[11][5] = {
  {7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,7,1,7}, {5,5,7,1,1},
  {7,4,7,1,7}, {7,4,7,5,7}, {7,1,1,2,2}, {7,5,7,5,7}, {7,5,7,1,7},
  {5,1,2,4,5}                                   // 10 = signo %
};

void drawGlyph(int x, int y, int g) {            // ampliado x2: 6x10
  for (int row = 0; row < 5; row++)
    for (int col = 0; col < 3; col++)
      if (DIG[g][row] & (4 >> col)) oled.drawBox(x + col * 2, y + row * 2, 2, 2);
}

// Pinta la bateria y el porcentaje en la franja amarilla, a la izquierda
// Lo unico que queda por dibujar aparte: la bola, la pala del OTRO aparato
// (la mia la hacen mis propios ojos) y el marcador. Entra poco a poco con "fade".
void drawDuoOverlay(unsigned long now, float fade) {
  if (fade <= 0.02f) return;

  // El mundo va de 0 (mi lado) a 1 (el lado del otro); se refleja para que cada
  // aparato se vea siempre a si mismo a la izquierda de su pantalla.
  float bxRaw = amHost ? duoBallX : 1.0f - duoBallX;
  float byRaw = duoBallY;
  int bx = lroundf(64 + (6 + bxRaw * 116 - 64) * fade);
  int by = lroundf(40 + (TOP_MARGIN + 5 + byRaw * (62 - TOP_MARGIN - 10) - 40) * fade);
  oled.drawBox(bx - 1, by - 1, 2, 2);

  float peerYRaw = TOP_MARGIN + 5 + duoPeerPaddle * (62 - TOP_MARGIN - 10);
  int peerX = lroundf(64 + (122 - 64) * fade);
  int peerY = lroundf(40 + (peerYRaw - 40) * fade);
  oled.drawBox(peerX, peerY - 6, 2, 12);

  if (fade > 0.6f) {
    drawGlyph(50, 18, duoScoreMe % 10);
    oled.drawVLine(64, 19, 10);
    drawGlyph(72, 18, duoScorePeer % 10);
  }
}

void drawSearching(unsigned long now) {
  if (multiState != MULTI_SEARCH) return;
  if ((now / 300) % 2) return;
  oled.drawFrame(58, 1, 12, 12);
  oled.drawPixel(64, 7);
}


void drawBattery(unsigned long now) {
  bool low = batPercent <= 15;
  if (low && (now / 500) % 2) return;            // parpadea cuando queda poca

  oled.setMaxClipWindow();                       // aqui SI se puede usar la franja amarilla

  oled.drawFrame(2, 3, 22, 10);                  // cuerpo
  oled.drawBox(24, 6, 2, 4);                     // polo
  int fill = (18 * batPercent + 50) / 100;
  if (fill > 0) oled.drawBox(4, 5, fill, 6);     // carga

  char txt[5];
  int n = 0;
  if (batPercent >= 100) txt[n++] = 1;
  if (batPercent >= 10) txt[n++] = (batPercent / 10) % 10;
  txt[n++] = batPercent % 10;
  txt[n++] = 10;                                 // %
  int x = 30;
  for (int i = 0; i < n; i++) { drawGlyph(x, 3, txt[i]); x += 8; }

  oled.setClipWindow(0, TOP_MARGIN, 128, 64);    // y de nuevo sin pisar lo amarillo
}

// Cuadrito en la franja amarilla: solo aparece cuando hay un movil conectado
void drawConnection() {
  if (!bleConnected) return;
  oled.setMaxClipWindow();
  oled.drawBox(122, 1, 6, 6);               // esquina superior derecha
  oled.setClipWindow(0, TOP_MARGIN, 128, 64);
}

// Gira 180 grados la franja amarilla (filas 0-15 = paginas 0-1)
void flipStrip() {
  uint8_t *b = oled.getBufferPtr();
  for (int x = 0; x < 128; x++) {
    uint8_t *a = &b[x];
    uint8_t *c = &b[128 + (127 - x)];
    uint8_t ta = *a, tc = *c;
    *a = rev8(tc);
    *c = rev8(ta);
  }
}

void drawEye(float cx, float cy, float w, float h, bool leftEye) {

  // Nunca invade la franja amarilla
  if (h > 46) h = 46;
  cy = constrain(cy, TOP_MARGIN + h / 2 + 0.5f, 63.5f - h / 2);

  if (w < 4) w = 4;
  if (h < 2) h = 2;

  int x0 = lroundf(cx - w / 2);
  int y0 = lroundf(cy - h / 2);
  int iw = lroundf(w);
  int ih = lroundf(h);

  float r = sR.value * EYE_SCALE;
  if (r > iw / 2.0f) r = iw / 2.0f;
  if (r > ih / 2.0f) r = ih / 2.0f;
  if (r < 0) r = 0;

  float happy = constrain(sHappy.value, 0.0f, 1.0f);

  // Ojos felices, o cualquier ojo que esta casi cerrado: un arco redondeado
  // (base plana abajo), como el parpadeo de Troko, nunca una raya plana
  if (happy > 0.5f || blinkAmount > 0.55f) {
    float rad = iw / 2.0f;
    int base = lroundf(cy + rad / 2);
    float shrink = (happy > 0.5f) ? (1 - blinkAmount)
                                   : constrain((1 - blinkAmount) * 2.2f, 0.0f, 1.0f);

    for (int col = 0; col < iw; col++) {
      float dx = col + 0.5f - rad;
      int alto = lroundf(sqrtf(max(0.0f, rad * rad - dx * dx)) * shrink);
      if (alto < 2) alto = 2;
      oled.drawVLine(x0 + col, base - alto, alto);
    }
    return;
  }

  // Casi cerrado: una raya limpia (si no, los parpados inclinados se comen el ojo)
  if (ih <= 3) {
    for (int col = 0; col < iw; col++) {
      int cut = (col == 0 || col == iw - 1) ? 1 : 0;
      if (ih - 2 * cut > 0) oled.drawVLine(x0 + col, y0 + cut, ih - 2 * cut);
    }
    return;
  }

  for (int col = 0; col < iw; col++) {

    float px = col + 0.5f;

    // Esquinas redondeadas
    float edge = 0;
    float dx = 0;
    if (px < r) dx = r - px;
    else if (px > iw - r) dx = px - (iw - r);
    if (dx > 0) edge = r - sqrtf(max(0.0f, r * r - dx * dx));

    float top = edge;
    float bottom = ih - edge;

    // Parpado superior inclinado
    float inner = leftEye ? px / iw : 1 - px / iw;  // 1 = lado de la nariz
    float s = sSlant.value * EYE_SCALE_Y;
    float lid = sLid.value * ih + (s >= 0 ? s * inner : -s * (1 - inner));
    if (lid > top) top = lid;

    int a = lroundf(top);
    int b = lroundf(bottom);
    if (b > a) oled.drawVLine(x0 + col, y0 + a, b - a);
  }
}

// ==================================================
// GUINO
// ==================================================

float clamp01(float v) { return constrain(v, 0.0f, 1.0f); }

// Llega al final pasandose un poco y volviendo (rebote)
float easeOutBack(float p) {
  p = clamp01(p) - 1;
  return 1 + p * p * (2.7f * p + 1.7f);
}

// Ojo cerrado en forma de arco grueso que vibra al cerrarse
void drawWinkArc(float cx, float cy, float t) {
  float k = t - 240;
  float curve = 9 + 6 * expf(-k / 160.0f) * cosf(k / 42.0f);

  for (int col = 0; col < 34; col++) {
    float n = (col + 0.5f) / 17.0f - 1;
    int top = lroundf(cy - curve / 2 + curve * n * n);
    int grosor = (col == 0 || col == 33) ? 3 : 5;
    oled.drawVLine(lroundf(cx) - 17 + col, top, grosor);
  }
}

// Destello de cuatro puntas
void drawSparkle(int x, int y, int s) {
  if (s < 1) return;
  oled.drawLine(x - s, y, x + s, y);
  oled.drawLine(x, y - s, x, y + s);
  if (s > 3) oled.drawBox(x - 1, y - 1, 3, 3);
}

void drawSparkleAt(int x, int y, int size, long t, long start, long length) {
  if (t < start || t > start + length) return;
  float p = (float)(t - start) / length;
  drawSparkle(x, y, lroundf(sinf(p * 3.1416f) * size));
}

// ==================================================
// EFECTOS
// ==================================================

void drawHeart(int x, int y) {      // 14 x 12 pixeles
  oled.drawBox(x + 2, y, 4, 2);
  oled.drawBox(x + 8, y, 4, 2);
  oled.drawBox(x, y + 2, 14, 4);
  oled.drawBox(x + 2, y + 6, 10, 2);
  oled.drawBox(x + 4, y + 8, 6, 2);
  oled.drawBox(x + 6, y + 10, 2, 2);
}

void drawZ(int x, int y, int s) {
  oled.drawHLine(x, y, s);
  oled.drawLine(x + s - 1, y, x, y + s - 1);
  oled.drawHLine(x, y + s - 1, s);
}

void drawEffects(unsigned long now) {
  unsigned long t = now - effectStart;

  if (effect == CORAZONES) {
    // Corazoncitos que suben flotando a los dos lados, a destiempo
    for (int i = 0; i < 2; i++) {
      long local = (long)t - i * 500;
      if (local < 0) continue;
      float p = fmodf((float)local, 1800.0f) / 1800.0f;
      int yy = lroundf(50 - p * 32);
      if (yy < TOP_MARGIN + 1) continue;      // no invade la franja amarilla
      drawHeart(i == 0 ? 2 : 112, yy);
    }
  }

  if (effect == GUINO) {
    drawSparkleAt(119, 24, 7, t, 300, 600);
    drawSparkleAt(121, 48, 4, t, 560, 500);
    drawSparkleAt(110, 20, 3, t, 850, 450);
  }
  if (effect == ESCUCHA_FX) {
    // Ondas pequeñas que sugieren atención, sin añadir boca ni pupilas.
    if ((t / 420) % 2 == 0) { oled.drawPixel(8, 34); oled.drawPixel(119, 34); }
    if ((t / 420) % 2 == 1) { oled.drawPixel(5, 37); oled.drawPixel(122, 37); }
  }
  if (effect == PENSAR_FX) {
    oled.drawDisc(105, 23 + (int)(2 * sinf(t * 0.004f)), 2);
    oled.drawDisc(112, 18 + (int)(2 * sinf(t * 0.004f + 1)), 1);
    oled.drawDisc(117, 14, 1);
  }
  if (effect == EXITO_FX || effect == COOL_FX || effect == SEGURO_FX) {
    drawSparkleAt(8, 24, 5, t, 0, 550);
    drawSparkleAt(118, 27, 5, t, 260, 650);
  }
  if (effect == CARINO_FX) {
    drawHeart(7, 29 + (int)(2 * sinf(t * 0.006f)));
    drawHeart(116, 29 + (int)(2 * sinf(t * 0.006f + 1)));
  }
  if (effect == OOPS_FX) {
    drawSparkleAt(111, 21, 7, t, 0, 260);
    if (t < 500) oled.drawPixel(9, 25);
  }
  if (effect == VERGUENZA_FX || effect == RISA_APENADA_FX) {
    int dropY = 22 + (int)((t / 35) % 12);
    oled.drawPixel(113, dropY); oled.drawPixel(115, dropY - 2);
  }
  if (effect == SHOCK_FX) {
    if ((t / 180) % 2 == 0) {
      oled.drawLine(8, 20, 13, 25); oled.drawLine(120, 20, 115, 25);
      oled.drawLine(5, 42, 11, 42); oled.drawLine(123, 42, 117, 42);
    }
  }
  if (effect == RISA_FX || effect == RISA_OJOS_FX || effect == RISA_APENADA_FX) {
    drawSparkleAt(10, 22, 4, t, 180, 700);
    drawSparkleAt(117, 23, 4, t, 520, 700);
  }

  if (effect == ALARMA && (t / 150) % 2 == 0) {
    oled.setDrawColor(0);
    oled.drawBox(60, 17, 8, 20);
    oled.setDrawColor(1);
    oled.drawBox(62, 19, 4, 11);
    oled.drawBox(62, 32, 4, 3);
  }

  if ((effect == EXCLAMACION || effect == SUSTO) && t < 900) {
    oled.setDrawColor(0);
    oled.drawBox(60, 17, 8, 20);
    oled.setDrawColor(1);
    oled.drawBox(62, 19, 4, 11);
    oled.drawBox(62, 32, 4, 3);
  }

  if (effect == CONFUSO) {
    // Dos interrogantes que parpadean y una gota de sudor
    static const uint8_t Q[5] = {7, 1, 2, 0, 2};
    for (int i = 0; i < 2; i++) {
      if (((t / 260) + i) % 2) continue;
      int qx = (i == 0) ? 4 : 112, qy = (i == 0) ? 20 : 26;
      for (int row = 0; row < 5; row++)
        for (int col = 0; col < 3; col++)
          if (Q[row] & (4 >> col)) oled.drawBox(qx + col * 2, qy + row * 2, 2, 2);
    }
    float p = (t % 1000) / 1000.0f;
    int dx = 104, dy = 20 + (int)(p * 22);
    oled.drawBox(dx, dy, 3, 3);
    oled.drawPixel(dx + 1, dy - 1);
  }

  if (effect == LLORAR) {
    // Dos lagrimas que caen por turnos
    for (int i = 0; i < 2; i++) {
      long local = (long)t - i * 1100;
      if (local < 0) continue;
      float p = (local % 2600) / 1500.0f;      // cae 1,5 s y descansa
      if (p >= 1) continue;
      int x = (i == 0) ? 24 : 102;
      int y = 53 + (int)(p * p * 9);
      oled.drawBox(x, y, 2, 3);
    }
  }

  if (effect == BALON) {
    float fade = playFade(t);
    float bxRaw = 10 + ballBounceX(t) * 108, byRaw = 58 - ballBounceY(t) * 14;
    int bx = lroundf(64 + (bxRaw - 64) * fade);
    int by = lroundf(51 + (byRaw - 51) * fade);
    oled.drawDisc(bx, by, 4);                          // un poco mas grande que antes
  }

  if (effect == MOSCA) {
    float fade = playFade(t);
    float fxRaw = flyX(t) * 128, fyRaw = TOP_MARGIN + 2 + flyY(t) * (62 - TOP_MARGIN - 2);
    int fx = lroundf(64 + (fxRaw - 64) * fade);
    int fy = lroundf(40 + (fyRaw - 40) * fade);
    oled.drawPixel(fx, fy);
    oled.drawPixel(fx + 2, fy - 1);
    oled.drawPixel(fx - 2, fy - 1);
  }

  if (effect == MALABAR) {
    float fade = playFade(t);
    for (int i = 0; i < 2; i++) {
      float local = t + i * 800.0f;
      bool left = fmodf(local, 1600.0f) < 800.0f;
      float p = fmodf(local, 800.0f) / 800.0f;
      float bxRaw = left ? 30 : 98, byRaw = 60 - sinf(p * 3.1416f) * 20;
      int bx = lroundf(64 + (bxRaw - 64) * fade);
      int by = lroundf(51 + (byRaw - 51) * fade);
      oled.drawDisc(bx, by, 2);
    }
  }

  if (effect == PONG) {
    // Las palas ya son los propios ojos (ver drawFace); aqui solo queda la bolita.
    float fade = playFade(t);
    float bxRaw = 8 + pongX(t) * 112, byRaw = 20 + pongY(t) * 34;
    int bx = lroundf(64 + (bxRaw - 64) * fade);
    int by = lroundf(37 + (byRaw - 37) * fade);
    oled.drawBox(bx - 1, by - 1, 2, 2);
  }

  if (effect == ZETAS) {
    for (int i = 0; i < 3; i++) {
      float p = ((t + i * 800) % 2400) / 2400.0f;
      drawZ(76 + (int)(p * 40), 38 - (int)(p * 20), 5 + (int)(p * 6));
    }
  }
}

// ==================================================
// DESPERTAR: le cuesta abrir los ojos
// ==================================================

// AL ENCENDER (boot = true), tres intentos:
//   1: solo el ojo izquierdo a medias. 2: los dos a medias. 3: se incorpora despacio.
// AL DESPERTAR DORMIDO (boot = false), dos intentos y mas rapido:
//   1: solo el ojo izquierdo a medias. 2: abre los dos del todo.

float wakeRiseStart(bool boot) { return boot ? 3100.0f : 1050.0f; }   // ms a los que empieza a incorporarse
float wakeRiseLen(bool boot) { return boot ? 1200.0f : 800.0f; }      // ms que tarda en incorporarse

// Cuanto abre cada ojo (0 = cerrado, 1 = abierto del todo) segun pasan los ms
float wakeEye(float t, bool left, bool boot) {
  const float H = WAKE_HALF;
  const float bt[14] = {0, 250, 800, 1100, 1400, 1600, 1750, 2300, 2550, 2800, 2950, 3100, 4300, 4500};
  const float bl[14] = {0, 0, H, H, 0.05f, 0, 0, H * 1.1f, H, 0.10f, 0, 0, 1.0f, 1.0f};
  const float br[14] = {0, 0, 0.06f, 0.04f, 0, 0, 0, H * 0.9f, H * 0.85f, 0.08f, 0, 0, 1.0f, 1.0f};
  const float st[8] = {0, 150, 500, 700, 950, 1050, 1850, 2000};
  const float sl[8] = {0, 0, H, H, 0.05f, 0, 1.0f, 1.0f};
  const float sr[8] = {0, 0, 0.06f, 0.04f, 0, 0, 1.0f, 1.0f};

  const int n = boot ? 14 : 8;
  const float *kt = boot ? bt : st;
  const float *kv = boot ? (left ? bl : br) : (left ? sl : sr);

  if (t <= 0) return 0;
  if (t >= kt[n - 1]) return kv[n - 1];

  for (int i = 1; i < n; i++) {
    if (t < kt[i]) {
      float p = (t - kt[i - 1]) / (kt[i] - kt[i - 1]);
      p = p * p * (3 - 2 * p);
      return constrain(kv[i - 1] + (kv[i] - kv[i - 1]) * p, 0.0f, 1.0f);
    }
  }
  return 1;
}

// Al incorporarse la cara pasa poco a poco de "cansado" a normal
void wakeShape(float t, bool boot) {
  float start = wakeRiseStart(boot);
  if (t < start) return;

  float p = clamp01((t - start) / wakeRiseLen(boot));
  p = p * p * (3 - 2 * p);

  const Face &from = faces[SOMNOLIENTO];
  const Face &to = faces[NEUTRAL];

  sW.target = from.width + (to.width - from.width) * p;
  sH.target = from.height + (to.height - from.height) * p;
  sR.target = from.radius + (to.radius - from.radius) * p;
  sLid.target = from.lid + (to.lid - from.lid) * p;
  sSlant.target = from.slant + (to.slant - from.slant) * p;

  currentExpression = NEUTRAL;      // asi no hay salto al terminar
}

// ==================================================
// MAREO: ojos en espiral dando vueltas por la pantalla
// ==================================================

// Mismo estilo que el resto de la cara: una forma solida y rellena (sin
// estela de puntos), una pupila que da vueltas rapido alrededor del ojo
void drawDizzyEye(int cx, int cy, float angle) {
  int x = cx + lroundf(cosf(angle) * 7);
  int y = cy + lroundf(sinf(angle) * 7);
  oled.drawDisc(x, y, 4);
}

void drawDizzy(unsigned long now) {
  float t = now - effectStart;
  // Al final se va calmando
  float calm = constrain((long)(reactionEnd - now) / 1200.0f, 0.0f, 1.0f);

  float faceX = dizzyBounceX((unsigned long)t) * 18 * calm;
  float spin = t * 0.014f;

  int lx = lroundf(36 + faceX + cosf(t * 0.009f) * 3 * calm);
  int rx = lroundf(92 + faceX + cosf(t * 0.009f + 3.14f) * 3 * calm);
  int ly = lroundf(40 + sinf(t * 0.007f) * 8 * calm);
  int ry = lroundf(40 + sinf(t * 0.007f + 2.2f) * 8 * calm);

  drawDizzyEye(lx, ly, spin);
  drawDizzyEye(rx, ry, -spin);

  // Estrellitas girando entre los ojos
  for (int i = 0; i < 2; i++) {
    float a = t * 0.008f + i * 3.14f;
    drawSparkle(lroundf(64 + faceX + cosf(a) * 7),
                lroundf(25 + sinf(a) * 5), 2);
  }
}

// ==================================================
// MENU MINI TROKO (reconstruccion local; no es el firmware original)
// Entrada: mantener GPIO2 + GPIO3 a la vez durante 700 ms.
// Dentro: GPIO2 navegar, GPIO3 seleccionar; pulsacion larga GPIO3 volver.
// ==================================================
Preferences trokoPrefs;
bool menuOpen = false;
uint8_t menuPage = 0;       // 0 inicio, 1 habitos, 2 tareas, 3 recordatorios, 4 temporizador, 5 foco, 6 actividades, 7 ajustes
uint8_t menuCursor = 0;
const char *trokoMenuItems[] = {"Habitos", "Tareas", "Recordatorios", "Temporizador", "Concentracion", "Actividades", "Ajustes", "Gestos Troko"};
const uint8_t TROKO_MENU_COUNT = sizeof(trokoMenuItems) / sizeof(trokoMenuItems[0]);
const char *habitNames[] = {"Beber agua", "Estudiar", "Moverme"};
const char *taskNames[] = {"Revisar tareas", "Ordenar", "Preparar mochila"};
bool habitDone[3] = {false, false, false};
bool taskDone[3] = {false, false, false};
bool reminderEnabled = false;
uint16_t reminderMinutes = 60;
uint32_t reminderStart = 0;
bool reminderAlert = false;
bool timerRunning = false;
uint32_t timerDuration = 5UL * 60UL * 1000UL;
uint32_t trokoTimerEnd = 0;
bool focusRunning = false;
uint32_t focusEnd = 0;
uint16_t focusMinutes = 25;
bool focusBreak = false;
uint32_t lastMenuBeep = 0;

// Debounce y reconocimiento del acorde de entrada. Las pulsaciones individuales
// fuera del menu conservan acariciar/molestar, pero esperan 260 ms para descartar acorde.
bool menuPrevPending = false, menuNextPending = false;
uint32_t menuPrevAt = 0, menuNextAt = 0;
bool menuPrevLong = false, menuNextLong = false;
bool chordConsumed = false;
uint32_t chordStarted = 0;
bool prevRawStable = HIGH, nextRawStable = HIGH;
bool prevRawLast = HIGH, nextRawLast = HIGH;
uint32_t prevRawChanged = 0, nextRawChanged = 0;
const uint32_t MENU_DEBOUNCE = 35;
const uint32_t MENU_CHORD_MS = 700;
const uint32_t MENU_SINGLE_WAIT = 260;
const uint32_t MENU_LONG_MS = 650;

void saveTrokoData() {
  char key[4];
  trokoPrefs.begin("minitroko", false);
  for (int i=0; i<3; i++) {
    snprintf(key, sizeof(key), "h%d", i);
    trokoPrefs.putBool(key, habitDone[i]);
    snprintf(key, sizeof(key), "t%d", i);
    trokoPrefs.putBool(key, taskDone[i]);
  }
  trokoPrefs.putBool("rem", reminderEnabled);
  trokoPrefs.putUShort("remMin", reminderMinutes);
  trokoPrefs.putUChar("vol", buzzVol);
  trokoPrefs.end();
}

void loadTrokoData() {
  char key[4];
  trokoPrefs.begin("minitroko", true);
  for (int i=0; i<3; i++) {
    snprintf(key, sizeof(key), "h%d", i);
    habitDone[i] = trokoPrefs.getBool(key, false);
    snprintf(key, sizeof(key), "t%d", i);
    taskDone[i] = trokoPrefs.getBool(key, false);
  }
  reminderEnabled = trokoPrefs.getBool("rem", false);
  reminderMinutes = trokoPrefs.getUShort("remMin", 60);
  buzzVol = min((uint8_t)3, trokoPrefs.getUChar("vol", BUZZ_VOL_DEFAULT));
  trokoPrefs.end();
}

void openTrokoMenu(uint32_t now) {
  menuOpen = true;
  menuPage = 0;
  menuCursor = 0;
  menuPrevPending = menuNextPending = false;
  chordConsumed = true;
  wakeUp();
  lastTouch = now;
  reacting = false;
  effect = NINGUNO;
  Serial.println("Menu MiniTroko abierto");
}

void closeTrokoMenu() {
  menuOpen = false;
  menuPage = 0;
  menuCursor = 0;
  lastTouch = millis();
  applyOrientation(millis());
  Serial.println("Menu MiniTroko cerrado");
}

uint8_t currentMenuCount() {
  if (menuPage == 0) return TROKO_MENU_COUNT;
  if (menuPage == 1 || menuPage == 2) return 3;
  if (menuPage == 3) return 2;
  if (menuPage == 4) return 3;
  if (menuPage == 5) return 2;
  if (menuPage == 6) return 4;
  if (menuPage == 7) return 3;
  if (menuPage == 8) return 18;
  return 1;
}

// Los 18 gestos del menu son las 18 primeras animaciones del catalogo
void playTrokoGesture(uint8_t gesture) {
  playAnim(gesture < 18 ? gesture : (uint8_t)AN_TRISTEZA, 0);
}

void enterMenuSelection() {
  soundClick();
  switch (menuPage) {
    case 0:
      menuPage = menuCursor + 1;
      menuCursor = 0;
      break;
    case 1:
      habitDone[menuCursor] = !habitDone[menuCursor];
      saveTrokoData();
      break;
    case 2:
      taskDone[menuCursor] = !taskDone[menuCursor];
      saveTrokoData();
      break;
    case 3:
      if (menuCursor == 0) {
        reminderEnabled = !reminderEnabled;
        reminderStart = millis();
        reminderAlert = false;
      } else {
        reminderMinutes = (reminderMinutes == 30) ? 60 : (reminderMinutes == 60 ? 120 : 30);
      }
      saveTrokoData();
      break;
    case 4:
      if (menuCursor == 0) {
        timerDuration = 5UL * 60UL * 1000UL;
        trokoTimerEnd = millis() + timerDuration;
        timerRunning = true;
      } else if (menuCursor == 1) {
        timerDuration = 15UL * 60UL * 1000UL;
        trokoTimerEnd = millis() + timerDuration;
        timerRunning = true;
      } else {
        timerRunning = false;
      }
      break;
    case 5:
      if (menuCursor == 0) {
        focusRunning = true;
        focusBreak = false;
        focusEnd = millis() + (uint32_t)focusMinutes * 60000UL;
      } else {
        focusRunning = false;
      }
      break;
    case 6:
      // Actividades visuales disponibles con los componentes actuales.
      if (menuCursor == 0) { setExpression(FELIZ); react(FELIZ, BALON, 4500); }
      if (menuCursor == 1) { setExpression(CURIOSO); react(CURIOSO, MOSCA, 4500); }
      if (menuCursor == 2) { setExpression(FELIZ); react(FELIZ, MALABAR, 4500); }
      if (menuCursor == 3) { setExpression(CANSADO); react(CANSADO, ZETAS, 4500); }
      menuOpen = false;  // la actividad pasa a ocupar la pantalla completa
      lastTouch = millis();
      break;
    case 7:
      if (menuCursor == 0) reminderMinutes = 30;
      if (menuCursor == 1) reminderMinutes = 60;
      if (menuCursor == 2) reminderMinutes = 120;
      saveTrokoData();
      break;
    case 8:
      playTrokoGesture(menuCursor);
      menuOpen = false;
      lastTouch = millis();
      break;
  }
}

void menuBack() {
  soundClick();
  if (menuPage == 0) closeTrokoMenu();
  else { menuPage = 0; menuCursor = 0; }
}

void drawMenuLine(uint8_t y, const char *label, bool selected, bool checked=false) {
  if (selected) {
    oled.drawRBox(2, y-9, 124, 11, 2);
    oled.setDrawColor(0);
  }
  oled.setFont(u8g2_font_5x8_tf);
  oled.drawStr(7, y, label);
  if (checked) oled.drawStr(112, y, "[x]");
  else if (selected) oled.drawStr(116, y, ">");
  if (selected) oled.setDrawColor(1);
}

void drawTrokoMenu() {
  oled.setClipWindow(0, TOP_MARGIN, 128, 64);
  oled.setDrawColor(1);
  oled.setFont(u8g2_font_5x8_tf);
  const char *heading = "MENU TROKO";
  if (menuPage == 1) heading = "HABITOS";
  if (menuPage == 2) heading = "TAREAS";
  if (menuPage == 3) heading = "RECORDATORIOS";
  if (menuPage == 4) heading = "TEMPORIZADOR";
  if (menuPage == 5) heading = "CONCENTRACION";
  if (menuPage == 6) heading = "ACTIVIDADES";
  if (menuPage == 7) heading = "AJUSTES";
  if (menuPage == 8) heading = "GESTOS TROKO";
  oled.drawStr(4, 25, heading);
  oled.drawHLine(2, 28, 124);

  char line[30];
  uint8_t count = currentMenuCount();
  if (menuPage == 0) {
    // Tres filas visibles; la ventana se desplaza para recorrer los apartados.
    uint8_t first = (menuCursor > 2) ? menuCursor - 2 : 0;
    for (uint8_t row=0; row<3 && first+row<count; row++) {
      uint8_t i = first + row;
      drawMenuLine(39 + row*9, trokoMenuItems[i], i==menuCursor);
    }
  } else if (menuPage == 1 || menuPage == 2) {
    for (uint8_t i=0; i<3; i++) {
      bool done = menuPage == 1 ? habitDone[i] : taskDone[i];
      drawMenuLine(38 + i*8, menuPage == 1 ? habitNames[i] : taskNames[i], i==menuCursor, done);
    }
  } else if (menuPage == 3) {
    snprintf(line, sizeof(line), "Avisos: %s", reminderEnabled ? "ACTIVOS" : "DESACTIVADOS");
    drawMenuLine(40, line, menuCursor==0);
    snprintf(line, sizeof(line), "Intervalo: %u min", reminderMinutes);
    drawMenuLine(50, line, menuCursor==1);
  } else if (menuPage == 4) {
    snprintf(line, sizeof(line), "5 minutos%s", timerRunning && timerDuration==300000UL ? " *" : "");
    drawMenuLine(39, line, menuCursor==0);
    snprintf(line, sizeof(line), "15 minutos%s", timerRunning && timerDuration==900000UL ? " *" : "");
    drawMenuLine(48, line, menuCursor==1);
    drawMenuLine(57, "Detener temporizador", menuCursor==2);
  } else if (menuPage == 5) {
    snprintf(line, sizeof(line), "Iniciar foco %u min", focusMinutes);
    drawMenuLine(42, line, menuCursor==0);
    drawMenuLine(53, "Detener / terminar", menuCursor==1);
    if (focusRunning) {
      uint32_t remain = (long)(focusEnd-millis()) > 0 ? (focusEnd-millis())/60000UL : 0;
      snprintf(line, sizeof(line), "Quedan: %lu min", (unsigned long)remain);
      oled.drawStr(65, 25, line);
    }
  } else if (menuPage == 6) {
    const char *acts[] = {"Pelota", "Mosca", "Malabares", "Descanso"};
    for (uint8_t i=0; i<4; i++) drawMenuLine(37 + i*7, acts[i], i==menuCursor);
  } else if (menuPage == 7) {
    drawMenuLine(39, "Aviso cada 30 min", menuCursor==0);
    drawMenuLine(48, "Aviso cada 60 min", menuCursor==1);
    drawMenuLine(57, "Aviso cada 120 min", menuCursor==2);
  } else if (menuPage == 8) {
    const char *gestures[] = {"Reposo", "Escucha", "Pensando", "Exito", "Carino", "Cool", "Feliz", "Risa", "Risa ojos", "Complicidad", "Seguro", "Oops", "Verguenza", "Risa apenada", "Sorpresa", "Shock", "Enfado", "Tristeza"};
    uint8_t first = (menuCursor > 2) ? menuCursor - 2 : 0;
    for (uint8_t row=0; row<3 && first+row<18; row++) {
      uint8_t i = first + row;
      drawMenuLine(39 + row*9, gestures[i], i==menuCursor);
    }
  }
  oled.setDrawColor(1);
  oled.setFont(u8g2_font_4x6_tf);
  oled.drawStr(3, 63, "2:SIG  3:OK(largo:VOLVER)");
}

void updateTrokoTimers(uint32_t now) {
  if (timerRunning && (long)(now - trokoTimerEnd) >= 0) {
    timerRunning = false;
    reminderAlert = true;
    react(SORPRENDIDO, EXCLAMACION, 1800);
    soundAlert();
    Serial.println("Temporizador terminado");
  }
  if (focusRunning && (long)(now - focusEnd) >= 0) {
    focusRunning = false;
    focusBreak = !focusBreak;
    react(FELIZ, CORAZONES, 2500);
    soundAlert();
    Serial.println("Sesion de concentracion terminada");
  }
  if (reminderEnabled && now - reminderStart >= (uint32_t)reminderMinutes * 60000UL) {
    reminderStart = now;
    reminderAlert = true;
    react(SORPRENDIDO, EXCLAMACION, 1500);
    soundAlert();
    Serial.println("Recordatorio MiniTroko");
  }
}

void handleTrokoButtons(uint32_t now) {
  bool r2 = digitalRead(BTN_PREV);
  bool r3 = digitalRead(BTN_NEXT);
  if (r2 != prevRawLast) { prevRawLast = r2; prevRawChanged = now; }
  if (r3 != nextRawLast) { nextRawLast = r3; nextRawChanged = now; }
  if (now - prevRawChanged >= MENU_DEBOUNCE) prevRawStable = r2;
  if (now - nextRawChanged >= MENU_DEBOUNCE) nextRawStable = r3;

  bool bothDown = (prevRawStable == LOW && nextRawStable == LOW);
  if (bothDown) {
    if (chordStarted == 0) chordStarted = now;
    if (!menuOpen && multiState != MULTI_PLAY && !chordConsumed && now - chordStarted >= MENU_CHORD_MS) {
      openTrokoMenu(now);
    }
    menuPrevPending = menuNextPending = false;
    return;
  }
  if (prevRawStable == HIGH && nextRawStable == HIGH) {
    chordStarted = 0;
    chordConsumed = false;
  }

  // Al salir del acorde, no ejecutar las pulsaciones individuales que lo formaron.
  static bool wasBoth = false;
  if (wasBoth && (prevRawStable == HIGH || nextRawStable == HIGH)) {
    menuPrevPending = menuNextPending = false;
  }
  wasBoth = bothDown;

  static bool prevWasDown = false, nextWasDown = false;
  static uint32_t prevDownAt = 0, nextDownAt = 0;
  if (prevRawStable == LOW && !prevWasDown) { prevWasDown = true; prevDownAt = now; }
  if (prevRawStable == HIGH && prevWasDown) {
    prevWasDown = false;
    if (!chordConsumed) {
      if (menuOpen) { menuCursor = (menuCursor + 1) % currentMenuCount(); soundClick(); }
      else { petMascot(); }
    }
  }
  if (nextRawStable == LOW && !nextWasDown) { nextWasDown = true; nextDownAt = now; menuNextLong = false; }
  if (menuOpen && nextWasDown && !menuNextLong && now - nextDownAt >= MENU_LONG_MS) {
    menuNextLong = true;
    menuBack();
  }
  if (prevRawStable == HIGH && nextRawStable == HIGH) {
    if (nextWasDown) {
      nextWasDown = false;
      if (!menuNextLong && !chordConsumed) {
        if (menuOpen) enterMenuSelection();
        else annoyMascot();
      }
    }
  } else if (nextRawStable == HIGH && nextWasDown) {
    nextWasDown = false;
    if (!menuNextLong && !chordConsumed) {
      if (menuOpen) enterMenuSelection();
      else annoyMascot();
    }
  }
}

// ==================================================
// DIBUJAR CARA
// ==================================================

void drawFace(unsigned long now, float dt) {

  sW.update(dt, STIFFNESS, DAMPING);
  sH.update(dt, STIFFNESS, DAMPING);
  sR.update(dt, STIFFNESS, DAMPING);
  sLid.update(dt, STIFFNESS, DAMPING);
  sSlant.update(dt, STIFFNESS, DAMPING);
  sHappy.update(dt, STIFFNESS, 24);
  sAsym.update(dt, STIFFNESS, DAMPING);
  sX.update(dt, 280, 22);
  sY.update(dt, 280, 22);
  sTX.update(dt, 120, 16);
  sTY.update(dt, 120, 16);

  unsigned long t = now - effectStart;

  float x = sX.value + sTX.value;
  float y = sY.value + sTY.value;

  // Respiracion
  y += sinf(now * (currentExpression == DORMIDO ? 0.0018f : 0.0032f)) *
       (currentExpression == DORMIDO ? 2.0f : 0.9f);

  // Sorpresa: al poner esta cara, los ojos saltan arriba de golpe y se asientan
  if (currentExpression == SORPRENDIDO && t < 380) {
    y -= (1.0f - easeOutBack(t / 380.0f)) * 10.0f;
  }


  // Saltitos de alegria y temblor de enfado
  if (effect == CORAZONES) y -= fabsf(sinf(t * 0.011f)) * 4;
  // Enfado: berrinche al principio y luego refunfuños cada poco
  if (effect == TEMBLOR) {
    float amp = 0;
    if (t < 1200) amp = 2.0f * (1 - t / 1200.0f);
    else if ((t - 1200) % 2600 < 450) amp = 1.2f * (1 - ((t - 1200) % 2600) / 450.0f);
    x += ((t / 40) % 2 ? amp : -amp);
  }

  // El susto del despertar: ya mareado desde el primer "!", los ojos rebotan de lado a lado
  if (effect == ALARMA) {
    x += dizzyBounceX(t) * 8.0f;
    y += fabsf(sinf(t * 0.013f)) * 1.3f;
  }

  // Reacciones de lado
  if (effect == SUSTO && t < 1500) x += ((t / 45) % 2 ? 1.6f : -1.6f);
  if (effect == ROTAR) { x += cosf(t * 0.0045f) * 3.5f; y += sinf(t * 0.0045f) * 2.5f; }
  if (effect == BALANCEO) { x += sinf(t * 0.009f) * 3.0f; y -= fabsf(sinf(t * 0.009f)) * 1.5f; }
  if (effect == CONFUSO && t < 2800) {
    // Estresado: los ojos saltan de un lado a otro sin saber a donde mirar, y le tiembla todo
    static const float dart[6] = {-3.0f, 3.2f, -1.5f, 2.5f, -3.2f, 1.0f};
    x += dart[(t / 230) % 6] + (((t / 35) % 2) ? 0.5f : -0.5f);
    y += sinf(t * 0.012f) * 1.2f;
  }
  if (effect == CURIOSEA) { x += sinf(t * 0.0028f) * 2.5f; y += sinf(t * 0.0021f + 1) * 1.5f; }
  if (effect == ESCUCHA_FX) { y += sinf(t * 0.006f) * 0.8f; }
  if (effect == PENSAR_FX) { x += -2.0f + sinf(t * 0.0024f) * 1.7f; y -= 1.5f; }
  if (effect == EXITO_FX || effect == CARINO_FX) { y -= fabsf(sinf(t * 0.0065f)) * 2.2f; }
  if (effect == COOL_FX) { x += sinf(t * 0.0017f) * 3.2f; y += 0.5f; }
  if (effect == RISA_FX || effect == RISA_APENADA_FX) {
    x += sinf(t * 0.018f) * (effect == RISA_FX ? 2.0f : 1.2f);
    y -= fabsf(sinf(t * 0.012f)) * 2.5f;
  }
  if (effect == RISA_OJOS_FX) {
    float squeeze = 0.45f * (0.5f + 0.5f * sinf(t * 0.008f));
    sLid.target = 0.35f + squeeze;
    y -= fabsf(sinf(t * 0.009f)) * 1.5f;
  }
  if (effect == SEGURO_FX) { x += sinf(t * 0.0018f) * 1.4f; }
  if (effect == OOPS_FX) {
    if (t < 350) y -= (1.0f - easeOutBack(t / 350.0f)) * 5.0f;
    else x += sinf(t * 0.003f) * 2.0f;
  }
  if (effect == VERGUENZA_FX) { x += 2.8f; y += 2.0f + sinf(t * 0.004f) * 0.8f; }
  if (effect == SHOCK_FX) {
    x += ((t / 55) % 2 ? 1.8f : -1.8f);
    y += sinf(t * 0.02f) * 1.2f;
  }

  if (effect == BALON || effect == MOSCA || effect == MALABAR || effect == PONG) {
    float fade = playFade(t);
    float px2 = 0, py2 = 0;
    if (effect == BALON) {
      px2 = (ballBounceX(t) - 0.5f) * 11.0f;
      py2 = (1.0f - ballBounceY(t)) * 3.5f - 1.0f;    // mira hacia abajo cuando la pelota toca el suelo
    } else if (effect == MOSCA) {
      px2 = (flyX(t) - 0.5f) * 10.0f;
      py2 = (flyY(t) - 0.5f) * 7.0f;
    } else if (effect == MALABAR) {
      bool left = fmodf(t, 1600.0f) < 800.0f;
      float p = fmodf(t, 800.0f) / 800.0f;
      px2 = (left ? -1.0f : 1.0f) * (3.0f + 4.0f * sinf(p * 3.1416f));
      py2 = -2.0f * sinf(p * 3.1416f);
    } else {                                          // PONG: sigue la pelota de un lado a otro
      px2 = (pongX(t) - 0.5f) * 15.0f;
      py2 = (pongY(t) - 0.5f) * 6.0f;
    }
    x += px2 * fade;
    y += py2 * fade;
  }

  // Recuperacion: niega con la cabeza para despejarse
  if (effect == RECUPERA && t < 900) x += sinf(t * 0.022f) * 5 * (1 - t / 900.0f);

  // Aplastar y estirar: al moverse rapido o al parpadear
  float stretch = constrain(fabsf(sX.speed) * 0.035f, 0.0f, 4.0f);
  float w = sW.value + stretch + blinkAmount * 4;
  float h = sH.value - stretch * 0.7f;
  if (w > 26) w = 26;  // que los ojos no se junten

  float openL = 1 - blinkAmount;
  float openR = openL;
  if (effect == RISA_OJOS_FX) {
    float squeeze = 0.42f * (0.5f + 0.5f * sinf(t * 0.008f));
    openL *= 1.0f - squeeze;
    openR *= 1.0f - squeeze;
  }

  // Guino: coge impulso, cierra un ojo, el otro crece y reabre con rebote
  float wl = 1, wr = 1, offL = 0, offR = 0;
  bool arc = false;

  if (effect == GUINO) {
    if (t < 160) {
      float k = sinf(t / 160.0f * 3.1416f);
      openL *= 1 - 0.22f * k;
      openR *= 1 - 0.22f * k;
      wl = wr = 1 + 0.10f * k;
      y += 3 * k;
    } else {
      float amt = t < 1300 ? easeOutBack((t - 160) / 220.0f)
                           : 1 - clamp01((t - 1300) / 250.0f);
      openL *= 1 + 0.14f * amt;
      wl = 1 + 0.08f * amt;
      offL = -2 * amt;
      offR = 3 * amt;
      x += 1.5f * amt;

      if (t < 240) openR *= 1 - 0.85f * (t - 160) / 80.0f;
      else if (t < 1300) arc = true;
      else openR *= 0.15f + 0.85f * easeOutBack((t - 1300) / 350.0f);
    }
  }

  // Despertar: parpados pesados, cabeza caida y un leve tambaleo
  if (effect == DESPIERTA || effect == DESPIERTA_CORTO) {
    bool boot = (effect == DESPIERTA);
    float oL = wakeEye((float)t, true, boot);
    float oR = wakeEye((float)t, false, boot);
    wakeShape((float)t, boot);

    openL *= oL;
    openR *= oR;

    float sleepyL = 1 - constrain(oL, 0.0f, 1.0f);
    float sleepyR = 1 - constrain(oR, 0.0f, 1.0f);
    offL += sleepyL * 3;                       // cada ojo cae segun lo cerrado que este
    offR += sleepyR * 3;
    x += sinf(t * 0.004f) * 1.2f * (sleepyL + sleepyR) / 2;

    float start = wakeRiseStart(boot);
    if (t >= start) {                          // al incorporarse se estira un poquito
      float p = clamp01((t - start) / wakeRiseLen(boot));
      float bump = 1 + 0.05f * sinf(p * 3.1416f);
      openL *= bump;
      openR *= bump;
    }
  }

  // Perspectiva: crece el ojo del lado hacia el que mira
  float side = constrain(x / 6.0f, -1.0f, 1.0f) * 2.5f;

  float hl = (h - side + sAsym.value / 2) * openL;
  float hr = (h + side - sAsym.value / 2) * openR;

  oled.clearBuffer();
  oled.setDrawColor(1);

  if (menuOpen) {
    drawTrokoMenu();
    drawBattery(now);
    drawConnection();
    drawSearching(now);
    if (eyesSwapped) { flipBlueZone(); flipStrip(); }
    flushDisplay();
    return;
  }

  sDuoFade.target = (multiState == MULTI_PLAY) ? 1.0f : 0.0f;
  sDuoFade.update(dt, 70, 14);

  if (effect == MAREO) {
    drawDizzy(now);
    drawBattery(now);
    drawConnection();
    drawSearching(now);
    if (eyesSwapped) { flipBlueZone(); flipStrip(); }
    flushDisplay();
    return;
  }

  float px = 64 + x * GAZE_SCALE;
  float halfW = w * max(wl, wr) * EYE_SCALE / 2 + 1;   // que los ojos no se salgan de la pantalla
  px = constrain(px, 28 + halfW, 99 - halfW);
  float py = 40 + y;                 // centro de la zona azul

  // Del reves: las dos bolas de goma se cruzan, una por encima de la otra
  bool wantSwap = (orient == O_INVERTIDO && currentExpression != DORMIDO);
  if (wantSwap != eyesSwapped) {
    eyesSwapped = wantSwap;
    swapStart = now;
    swapAnim = true;
  }

  float eA = eyesSwapped ? 28.0f : -28.0f;      // posicion (respecto al centro) del ojo "izquierdo"
  float wf = 1, hf = 1, arcA = 0, arcB = 0;
  if (swapAnim) {
    unsigned long ts = now - swapStart;
    if (ts < SWAP_TIME) {
      float p = (float)ts / SWAP_TIME;
      float e = p < 0.5f ? 4 * p * p * p : 1 - powf(-2 * p + 2, 3) / 2;   // acelera y frena
      eA = eyesSwapped ? -28.0f + 56.0f * e : 28.0f - 56.0f * e;
      float sp = sinf(p * 3.1416f);
      wf = 1 + SWAP_STRETCH * sp;               // se estira hasta un 35 % al cruzar
      hf = 1.0f;                                // solo se estiran a lo ancho, sin achatarse
      arcA = -8.0f * sp;                        // una pasa por encima...
      arcB = 3.0f * sp;                         // ...y la otra se agacha un poco
    } else if (ts < SWAP_TIME + SWAP_BOUNCE) {
      float u = (float)(ts - SWAP_TIME) / SWAP_BOUNCE;
      float sq = 0.20f * expf(-5.0f * u) * sinf(9.4f * u);   // al desestirarse rebota
      wf = 1 - sq;
      hf = 1 / sqrtf(wf);
    } else {
      swapAnim = false;
    }
  }
  float eB = -eA;

  // Cada ojo usa los parametros del LADO de la pantalla donde esta (ceja, guino,
  // perspectiva...), no los del ojo con el que nacio. Asi, con los ojos cambiados,
  // todas las animaciones se ven como si nada.
  bool aLeft = (eA < 0);
  float wA = w * (aLeft ? wl : wr) * EYE_SCALE * wf, wB = w * (aLeft ? wr : wl) * EYE_SCALE * wf;
  float hA = (aLeft ? hl : hr) * EYE_SCALE_Y * hf,   hB = (aLeft ? hr : hl) * EYE_SCALE_Y * hf;
  float yA = py + (aLeft ? offL : offR) + arcA,      yB = py + (aLeft ? offR : offL) + arcB;

  // Al pong: los ojos se van convirtiendo en las palas. Jugando solo, cada
  // ojo se va a SU pala (una a cada lado); jugando por ESP-NOW, los dos
  // ojos se juntan y forman una sola pala (la mia).
  float padFade = 0, padLX = 0, padLY = 0, padRX = 0, padRY = 0;
  const float PADDLE_W = 3.0f, PADDLE_H = 15.0f;
  if (multiState == MULTI_PLAY) {
    padFade = sDuoFade.value;
    float my = TOP_MARGIN + 5 + duoMyPaddle * (62 - TOP_MARGIN - 10);
    padLX = padRX = 7;                              // las dos convergen al mismo sitio
    padLY = padRY = my;
  } else if (effect == PONG) {
    padFade = playFade(t);
    float lRaw = 20 + pongY(t > 170 ? t - 170 : 0) * 34;
    float rRaw = 20 + pongY(t > 90 ? t - 90 : 0) * 34;
    padLX = 7;   padLY = constrain(lRaw, (float)TOP_MARGIN + 8, 54.0f);
    padRX = 121; padRY = constrain(rRaw, (float)TOP_MARGIN + 8, 54.0f);
  }

  float cxA = px + eA, cyA = yA, wA2 = wA, hA2 = hA;
  float cxB = px + eB, cyB = yB, wB2 = wB, hB2 = hB;

  if (padFade > 0.001f) {
    float tLX = aLeft ? padLX : padRX, tLY = aLeft ? padLY : padRY;   // objetivo del ojo A
    float tRX = aLeft ? padRX : padLX, tRY = aLeft ? padRY : padLY;   // objetivo del ojo B
    cxA += (tLX - cxA) * padFade; cyA += (tLY - cyA) * padFade;
    wA2 += (PADDLE_W - wA2) * padFade; hA2 += (PADDLE_H - hA2) * padFade;
    cxB += (tRX - cxB) * padFade; cyB += (tRY - cyB) * padFade;
    wB2 += (PADDLE_W - wB2) * padFade; hB2 += (PADDLE_H - hB2) * padFade;
  }

  if (aLeft) {
    drawEye(cxA, cyA, wA2, hA2, true);
    if (arc && padFade < 0.3f) drawWinkArc(cxB, cyB, t);
    else drawEye(cxB, cyB, wB2, hB2, false);
  } else {
    drawEye(cxB, cyB, wB2, hB2, true);
    if (arc && padFade < 0.3f) drawWinkArc(cxA, cyA, t);
    else drawEye(cxA, cyA, wA2, hA2, false);
  }

  drawEffects(now);
  drawDuoOverlay(now, sDuoFade.value);

  drawBattery(now);
  drawConnection();
  drawSearching(now);
  if (eyesSwapped) { flipBlueZone(); flipStrip(); }   // del reves: todo se ve volteado para quien lo mira
  flushDisplay();
}

// ==================================================
// BOTONES
// ==================================================

Button prevButton = {BTN_PREV, HIGH, HIGH, 0};
Button nextButton = {BTN_NEXT, HIGH, HIGH, 0};
Button actionButton = {BTN_ACTION, HIGH, HIGH, 0};

const unsigned long debounceTime = 35;

bool pressed(Button &button) {
  bool reading = digitalRead(button.pin);

  if (reading != button.lastReading) {
    button.lastDebounce = millis();
    button.lastReading = reading;
  }

  if (millis() - button.lastDebounce > debounceTime &&
      reading != button.stableState) {
    button.stableState = reading;
    return reading == LOW;
  }

  return false;
}

// Devuelve true si estaba dormido (la pulsacion solo lo despierta)
bool wakeUp() {
  wakeScreen(millis());
  lastTouch = millis();
  playMode = false;    // cualquier boton corta el juego

  if (currentExpression != DORMIDO) return false;

  flipSleep = false;

  react(SOMNOLIENTO, DESPIERTA_CORTO, WAKE_SHORT_TIME);
  blinking = false;
  blinkAmount = 0;
  blinksLeft = 0;
  nextBlink = millis() + WAKE_SHORT_TIME + 800;
  return true;
}

void petMascot() {
  if (wakeUp()) return;
  appPetting = false;
  affection = constrain(affection + 3, 0, 100);
  react(FELIZ, CORAZONES, 4500);
}

void annoyMascot() {
  if (wakeUp()) return;
  appPetting = false;
  affection = constrain(affection - 2, 0, 100);

  if (effect == TEMBLOR && reacting) {         // si sigue molestandolo, se enfada otra vez
    effectStart = millis();
    reactionEnd = millis() + ANGRY_TIME;
    return;
  }

  react(ENFADADO, TEMBLOR, ANGRY_TIME);
}

// ==================================================
// BLUETOOTH
// ==================================================

// ==================================================
// APP: protocolo de texto por Bluetooth (mismo servicio y caracteristica de siempre)
//
// La app ESCRIBE comandos de texto (se pueden mandar varios separados por ";" o salto de linea):
//   PET:START | PET:MOVE:x,y | PET:END    caricia; x,y = dedo de -100 a 100 (0,0 = centro). Mira hacia el dedo
//   TICKLE:START | TICKLE:MOVE:x,y | TICKLE:END   cosquillas (se rie)
//   POKE                  un toque / picarle (se sorprende; si insistes, se enfada)
//   LOOK:x,y              mira hacia ahi (-100..100)
//   ANIM:<nombre|numero>  pone esa animacion (ver ANIMS[]);  ANIM:RANDOM = una al azar
//   GAME:BALL | FLY | JUGGLE | PONG | STOP
//   SLEEP | WAKE
//   SOUND:0..3            volumen del buzzer (0 = mudo);  SOUND:TEST = un pitido de prueba
//   AUTO:ON | AUTO:OFF    gestos y juegos por su cuenta (aleatorios) si/no
//   STATUS | PING
//
// MiniTroko AVISA por notificacion (mensajes de hasta 20 caracteres):
//   B:<bateria %>   A:<cariño 0-100>   V:<volumen>   O:<posicion 0-5>   S:SLEEP|AWAKE
//   N:<numero de animacion que acaba de empezar>   EV:SHAKE   SEND_WHATSAPP   PONG   BUSY
// ==================================================
const uint8_t CMD_Q = 8, CMD_LEN = 32;
char cmdQ[CMD_Q][CMD_LEN];
volatile uint8_t cmdHead = 0, cmdTail = 0;      // la tarea de Bluetooth escribe, el bucle lee

const uint8_t NTF_Q = 10;
char ntfQ[NTF_Q][21];
uint8_t ntfHead = 0, ntfTail = 0;
unsigned long ntfNextAt = 0;
const unsigned long NTF_EVERY = 120;            // ms minimos entre notificaciones
volatile unsigned long statusDueAt = 0;         // al conectar, manda el estado un poco despues
unsigned long nextPurr = 0, nextAffDecay = 0, appAffTick = 0, appPetLast = 0, appPetStartAt = 0, volDirtyAt = 0;
bool volDirty = false;

void notifyApp(const char *msg) {
  if (!bleConnected) return;
  uint8_t next = (ntfHead + 1) % NTF_Q;
  if (next == ntfTail) return;                  // cola llena: se descarta
  strncpy(ntfQ[ntfHead], msg, 20);
  ntfQ[ntfHead][20] = 0;
  ntfHead = next;
}

void notifyInt(const char *fmt, int v) {
  char b[21];
  snprintf(b, sizeof(b), fmt, v);
  notifyApp(b);
}

void notifyAnim(uint8_t id) { notifyInt("N:%d", id); }

void notifyFlush(unsigned long now) {
  if (ntfTail == ntfHead) return;
  if (!bleConnected || characteristic == nullptr) { ntfTail = ntfHead; return; }
  if ((long)(now - ntfNextAt) < 0) return;
  characteristic->setValue((uint8_t *)ntfQ[ntfTail], strlen(ntfQ[ntfTail]));
  characteristic->notify();
  ntfTail = (ntfTail + 1) % NTF_Q;
  ntfNextAt = now + NTF_EVERY;
}

void sendStatus() {
  notifyInt("FW:%d", FW_VERSION);
  notifyInt("B:%d", batPercent);
  notifyInt("A:%d", affection);
  notifyInt("V:%d", buzzVol);
  notifyInt("O:%d", (int)orient);
  notifyApp(currentExpression == DORMIDO ? "S:SLEEP" : "S:AWAKE");
  if (lastAnimId >= 0) notifyAnim((uint8_t)lastAnimId);
}

// Avisa solo de lo que cambia (y no mas de una vez cada 120 ms), y guarda el volumen sin machacar la flash
void appTick(unsigned long now) {
  static int lastB = -100, lastA = -100, lastO = -1, lastSleep = -1;
  if (statusDueAt && (long)(now - statusDueAt) >= 0) {
    statusDueAt = 0;
    lastB = lastA = -100; lastO = lastSleep = -1;
    sendStatus();
  }
  if (bleConnected) {
    int sleeping = (currentExpression == DORMIDO) ? 1 : 0;
    if (abs(batPercent - lastB) >= 5) { lastB = batPercent; notifyInt("B:%d", lastB); }
    if (abs(affection - lastA) >= 5) { lastA = affection; notifyInt("A:%d", lastA); }
    if ((int)orient != lastO) { lastO = (int)orient; notifyInt("O:%d", lastO); }
    if (sleeping != lastSleep) { lastSleep = sleeping; notifyApp(sleeping ? "S:SLEEP" : "S:AWAKE"); }
  }
  if (volDirty && now - volDirtyAt >= 3000) { volDirty = false; saveTrokoData(); }
}

bool startsWith(const char *s, const char *p) { return strncasecmp(s, p, strlen(p)) == 0; }

// Hay animaciones en marcha que no se deben pisar (despertar, mareo...)
bool appBusyFx() {
  return effect == DESPIERTA || effect == DESPIERTA_CORTO || effect == ALARMA || effect == MAREO || effect == RECUPERA;
}

void appWake(unsigned long now) {
  wakeScreen(now);
  lastTouch = now;
  flipSleep = false;
}

void appGaze(int x, int y, unsigned long now) {
  sX.target = constrain(x, -100, 100) * 0.06f;      // mismo recorrido que las miradas normales (-6..6)
  sY.target = constrain(y, -100, 100) * 0.05f;      // (-5..5)
  appGazeUntil = now + APP_GAZE_HOLD;
}

void appPetBegin(unsigned long now, bool tickle) {
  lastTouch = now;
  if (currentExpression == DORMIDO) { wakeUp(); return; }   // primero se despierta, con pereza
  wakeScreen(now);
  if (appBusyFx()) return;
  sideMode = false;
  playMode = false;
  appPetting = true;
  appTickle = tickle;
  appPetStartAt = appPetLast = now;
  if (tickle) react(RISA, RISA_FX, APP_PET_HOLD);
  else react(CARINO, CARINO_FX, APP_PET_HOLD);
}

void appPetMove(unsigned long now, int x, int y, bool tickle) {
  if (!appPetting) appPetBegin(now, tickle);
  if (!appPetting) return;
  bool petFx = (effect == CARINO_FX || effect == CORAZONES || effect == RISA_FX);
  if (!petFx) { appPetting = false; return; }      // algo lo ha interrumpido (sacudida, boton...)
  appPetLast = now;
  lastTouch = now;
  reactionEnd = now + APP_PET_HOLD;                 // mientras lo acaricias no se le acaba la cara
  if (!tickle && effect == CARINO_FX && now - appPetStartAt >= APP_PET_HEARTS_AFTER) {
    react(FELIZ, CORAZONES, APP_PET_HOLD);          // tras un rato de mimos le salen corazones
  }
  appGaze(x, y, now);                               // despues del react, que centra la mirada
  if (now - appAffTick >= 1000) {
    appAffTick = now;
    affection = constrain(affection + (tickle ? 1 : 2), 0, 100);
  }
}

void appPetEnd(unsigned long now) {
  if (!appPetting) return;
  appPetting = false;
  if (effect == CARINO_FX || effect == CORAZONES || effect == RISA_FX) {
    reactionEnd = now + ((now - appPetStartAt > APP_PET_HEARTS_AFTER) ? 1800 : 900);   // se queda un momento a gusto
  }
}

void appPoke(unsigned long now) {
  static unsigned long lastPoke = 0;
  lastTouch = now;
  if (wakeUp()) return;
  if (appBusyFx()) return;
  appPetting = false;
  affection = constrain(affection - 2, 0, 100);
  if (effect == TEMBLOR && reacting) {                // si sigue picandole, sigue enfadado
    effectStart = now;
    reactionEnd = now + ANGRY_TIME;
  } else if (lastPoke != 0 && now - lastPoke < 4000) {
    react(ENFADADO, TEMBLOR, ANGRY_TIME);
  } else {
    int r = random(0, 100);
    if (r < 60) react(SORPRENDIDO, EXCLAMACION, 1800);
    else if (r < 80) playAnim(AN_OOPS, 0);
    else playAnim(AN_RISA, 0);
  }
  lastPoke = now;
}

void appSleep(unsigned long now) {
  appPetting = false;
  reacting = false;
  playMode = false;
  sideMode = false;
  autoActivityActive = false;
  setExpression(DORMIDO);
  effect = ZETAS;
  effectStart = now;
  sX.target = 0;
  sY.target = 6;
}

// Se llama en cada vuelta: suelta la caricia si la app deja de mandar, ronronea y baja el cariño poco a poco
void updateAppPet(unsigned long now) {
  if (appPetting) {
    if (now - appPetLast > APP_PET_TIMEOUT) appPetEnd(now);
    else if (!appTickle && (long)(now - nextPurr) >= 0) {
      SND(SND_PURR, 0);
      nextPurr = now + 1200;
    }
  }
  if ((long)(now - nextAffDecay) >= 0) {
    nextAffDecay = now + 20000;
    if (!appPetting) affection = constrain(affection - 1, 0, 100);
  }
}

void handleAppCommand(const char *c, unsigned long now) {
  bool chatty = !(startsWith(c, "PET:MOVE") || startsWith(c, "TICKLE:MOVE") || startsWith(c, "LOOK"));
  if (chatty) { Serial.print("App: "); Serial.println(c); }

  // Estos funcionan siempre
  if (startsWith(c, "STATUS")) { sendStatus(); return; }
  if (startsWith(c, "PING")) { notifyApp("PONG"); return; }
  if (startsWith(c, "SOUND:")) {
    if (startsWith(c + 6, "TEST")) { if (buzzVol < 1) buzzVol = 1; SND(SND_LOVE, 1); return; }
    uint8_t v = (uint8_t)constrain(atoi(c + 6), 0, 3);
    if (v != buzzVol) { buzzVol = v; volDirty = true; volDirtyAt = now; }
    notifyInt("V:%d", buzzVol);
    if (buzzVol > 0) soundClick();
    return;
  }
  if (startsWith(c, "AUTO:")) {
    autoAnimations = !startsWith(c + 5, "OFF");
    return;
  }

  // El resto necesita que pueda atender a la app
  if (otaActive || otaRebooting || multiState == MULTI_PLAY || menuOpen) { notifyApp("BUSY"); return; }

  if (startsWith(c, "PET:START")) { appPetBegin(now, false); return; }
  if (startsWith(c, "PET:MOVE")) {
    int x = 0, y = 0;
    const char *p = strchr(c + 8, ':');
    if (p) sscanf(p + 1, "%d,%d", &x, &y);
    appPetMove(now, x, y, false);
    return;
  }
  if (startsWith(c, "PET:END")) { appPetEnd(now); return; }
  if (startsWith(c, "TICKLE:START")) { appPetBegin(now, true); return; }
  if (startsWith(c, "TICKLE:MOVE")) {
    int x = 0, y = 0;
    const char *p = strchr(c + 11, ':');
    if (p) sscanf(p + 1, "%d,%d", &x, &y);
    appPetMove(now, x, y, true);
    return;
  }
  if (startsWith(c, "TICKLE:END")) { appPetEnd(now); return; }
  if (startsWith(c, "POKE")) { appPoke(now); return; }
  if (startsWith(c, "LOOK:")) {
    if (currentExpression == DORMIDO || effect == MAREO) return;
    int x = 0, y = 0;
    sscanf(c + 5, "%d,%d", &x, &y);
    wakeScreen(now);
    lastTouch = now;
    appGaze(x, y, now);
    return;
  }
  if (startsWith(c, "SLEEP")) { appSleep(now); return; }
  if (startsWith(c, "WAKE")) { wakeUp(); return; }
  if (startsWith(c, "GAME:")) {
    const char *g = c + 5;
    if (startsWith(g, "STOP")) {
      if (reacting && playMode && (long)(reactionEnd - now) > (long)PLAY_FADE) reactionEnd = now + PLAY_FADE;
      return;
    }
    int id = startsWith(g, "BALL") ? AN_BALON : startsWith(g, "FLY") ? AN_MOSCA :
             startsWith(g, "JUGGLE") ? AN_MALABAR : startsWith(g, "PONG") ? AN_PONG : -1;
    if (id < 0) return;
    appWake(now);
    appPetting = false;
    playAnim((uint8_t)id, 0);
    return;
  }
  if (startsWith(c, "ANIM:")) {
    int id = startsWith(c + 5, "RANDOM") ? pickRandomAnim(W_ALL) : findAnim(c + 5);
    if (id < 0) { notifyApp("ERR:ANIM"); return; }
    appWake(now);
    appPetting = false;
    playAnim((uint8_t)id, 0);
    return;
  }
  Serial.println("App: comando desconocido");
}

void processAppCommands(unsigned long now) {
  uint8_t guard = 8;                                // como mucho 8 por vuelta, para no atascar la pantalla
  while (cmdTail != cmdHead && guard--) {
    char tmp[CMD_LEN];
    memcpy(tmp, cmdQ[cmdTail], CMD_LEN);
    cmdTail = (cmdTail + 1) % CMD_Q;
    handleAppCommand(tmp, now);
  }
}

// Parte lo recibido en comandos (por ";" o salto de linea) y los deja en cola.
// Se llama desde la tarea de Bluetooth, asi que aqui no se toca nada mas.
void enqueueCommands(const char *s, size_t n) {
  char buf[CMD_LEN];
  size_t k = 0;
  for (size_t i = 0; i <= n; i++) {
    char ch = (i < n) ? s[i] : '\n';
    if (ch == '\n' || ch == '\r' || ch == ';') {
      if (k > 0) {
        buf[k] = 0;
        uint8_t next = (cmdHead + 1) % CMD_Q;
        if (next != cmdTail) {
          memcpy(cmdQ[cmdHead], buf, k + 1);
          cmdHead = next;
        }
        k = 0;
      }
    } else if (k < CMD_LEN - 1) {
      buf[k++] = ch;
    }
  }
}

// ==================================================
// ACTUALIZACION POR BLUETOOTH (OTA)
// La app manda el .bin por la caracteristica OTA_UUID con estos paquetes (primer byte = tipo):
//   0x01 EMPEZAR : tamano (4 bytes, little endian) + MD5 del archivo (16 bytes) + clave (16 bytes)
//   0x02 DATOS   : un trozo del archivo
//   0x03 FIN     : ya no hay mas datos
//   0x04 CANCELAR
// Troko contesta por la caracteristica de siempre (notificaciones):
//   OTA:READY (puede mandar datos)  OTA:A:<bytes guardados>  OTA:OK (reinicia solo)  OTA:ERR:<codigo>
// Codigos 1-14 = errores de la libreria Update; 100 clave mal, 101 poca bateria, 102 ocupado,
// 103 tiempo agotado, 104 desbordamiento, 105 tamano/paquete incorrecto, 106 se corto el enlace, 107 cancelado.
// El archivo se comprueba con su MD5 antes de activarlo: si no coincide, no se activa.
// ==================================================
enum OtaErr { OTA_E_KEY = 100, OTA_E_BAT = 101, OTA_E_BUSY = 102, OTA_E_TIMEOUT = 103,
              OTA_E_OVERFLOW = 104, OTA_E_SIZE = 105, OTA_E_LINK = 106, OTA_E_ABORT = 107 };

uint8_t otaRing[OTA_RING];
volatile size_t otaHead = 0, otaTail = 0;          // la tarea de Bluetooth escribe (head), el bucle lee (tail)
volatile bool otaRecvOn = false;                   // acepta datos
volatile bool otaBeginReq = false, otaEndReq = false, otaAbortReq = false, otaOverflow = false;
volatile uint8_t otaAbortCode = OTA_E_ABORT;
volatile uint32_t otaReqSize = 0;
volatile bool otaReqKeyOk = false;
uint8_t otaReqMd5[16];
uint32_t otaSize = 0, otaWritten = 0, otaAcked = 0;
unsigned long otaLastData = 0, otaRebootAt = 0, otaLastDraw = 0;

// Se llama desde la tarea de Bluetooth: aqui solo se apunta lo recibido, el trabajo lo hace el bucle
void otaOnWrite(const uint8_t *d, size_t n) {
  if (n == 0) return;
  switch (d[0]) {
    case 0x01:
      if (n != 37 || otaActive || otaBeginReq) return;
      otaReqSize = (uint32_t)d[1] | ((uint32_t)d[2] << 8) | ((uint32_t)d[3] << 16) | ((uint32_t)d[4] << 24);
      memcpy(otaReqMd5, d + 5, 16);
      otaReqKeyOk = memcmp(d + 21, OTA_SECRET, 16) == 0;
      __sync_synchronize();
      otaBeginReq = true;
      break;
    case 0x02: {
      if (!otaRecvOn) return;
      size_t len = n - 1;
      size_t h = otaHead, t = otaTail;
      size_t freeBytes = (t + OTA_RING - h - 1) % OTA_RING;
      if (len > freeBytes) { otaOverflow = true; return; }
      for (size_t i = 0; i < len; i++) otaRing[(h + i) % OTA_RING] = d[1 + i];
      __sync_synchronize();
      otaHead = (h + len) % OTA_RING;
      break;
    }
    case 0x03:
      otaEndReq = true;
      break;
    case 0x04:
      otaAbortCode = OTA_E_ABORT;
      otaAbortReq = true;
      break;
    default:
      break;
  }
}

void otaFail(int code) {
  if (otaActive) Update.abort();
  otaActive = false;
  otaRecvOn = false;
  otaBeginReq = otaEndReq = otaAbortReq = otaOverflow = false;
  otaHead = otaTail = 0;
  cmdTail = cmdHead;                                // descarta comandos que se acumularon mientras tanto
  forceShow = true;
  lastTouch = millis();
  notifyInt("OTA:ERR:%d", code);
  Serial.printf("OTA: error %d\n", code);
}

void otaBegin(unsigned long now) {
  otaBeginReq = false;
  if (!otaReqKeyOk) { otaFail(OTA_E_KEY); return; }
  if (batPercent < OTA_MIN_BAT) { otaFail(OTA_E_BAT); return; }
  if (multiState == MULTI_PLAY) { otaFail(OTA_E_BUSY); return; }
  uint32_t size = otaReqSize;
  if (size < 65536UL || size > 0x1F0000UL) { otaFail(OTA_E_SIZE); return; }

  menuOpen = false;
  appPetting = false;
  wakeScreen(now);

  char md5hex[33];
  for (int i = 0; i < 16; i++) snprintf(md5hex + 2 * i, 3, "%02x", otaReqMd5[i]);

  if (!Update.begin(size, U_FLASH)) {              // aqui borra la zona nueva: puede tardar un par de segundos
    int err = Update.getError();
    otaFail(err > 0 ? err : OTA_E_SIZE);
    return;
  }
  Update.setMD5(md5hex);

  otaSize = size;
  otaWritten = otaAcked = 0;
  otaHead = otaTail = 0;
  otaOverflow = otaEndReq = false;
  otaLastData = millis();
  otaActive = true;
  otaRecvOn = true;
  Serial.printf("OTA: empieza, %lu bytes\n", (unsigned long)size);
  notifyApp("OTA:READY");
}

// Pantalla de progreso
void drawOta(unsigned long now) {
  if (now - otaLastDraw < 150) return;
  otaLastDraw = now;
  int pct = otaSize ? (int)(((uint64_t)otaWritten * 100) / otaSize) : 0;
  if (otaRebooting) pct = 100;
  oled.clearBuffer();
  oled.setDrawColor(1);
  oled.setFont(u8g2_font_5x8_tf);
  if (otaRebooting) oled.drawStr(19, 16, "LISTO, REINICIANDO");
  else oled.drawStr(26, 16, "ACTUALIZANDO...");
  oled.drawFrame(14, 28, 100, 12);
  oled.drawBox(16, 30, (96 * pct) / 100, 8);
  char b[8];
  snprintf(b, sizeof(b), "%d%%", pct);
  oled.drawStr(64 - (int)strlen(b) * 5 / 2, 56, b);
  flushDisplay();
}

// Se llama en cada vuelta del bucle
void otaStep(unsigned long now) {
  if (otaRebooting) {
    if ((long)(now - otaRebootAt) >= 0) ESP.restart();
    return;
  }
  if (otaAbortReq) {
    otaAbortReq = false;
    if (otaActive) otaFail(otaAbortCode);
    return;
  }
  if (otaBeginReq) { otaBegin(now); return; }
  if (!otaActive) return;
  if (otaOverflow) { otaFail(OTA_E_OVERFLOW); return; }

  // Pasa a la flash lo que ha llegado (en trozos, para no bloquear mucho tiempo seguido)
  size_t t = otaTail, h = otaHead, done = 0;
  while (t != h && done < 4096) {
    size_t chunk = (h > t) ? (h - t) : (OTA_RING - t);   // trozo contiguo
    if (chunk > 1024) chunk = 1024;
    if (otaWritten + chunk > otaSize) { otaFail(OTA_E_SIZE); return; }
    if (Update.write(&otaRing[t], chunk) != chunk) {
      int err = Update.getError();
      otaFail(err > 0 ? err : 1);
      return;
    }
    otaWritten += chunk;
    t = (t + chunk) % OTA_RING;
    done += chunk;
    otaLastData = now;
  }
  otaTail = t;

  if (otaWritten - otaAcked >= OTA_ACK_EVERY) {
    otaAcked = otaWritten;
    notifyInt("OTA:A:%d", (int)otaAcked);
  }

  if (otaEndReq && otaTail == otaHead) {
    if (otaWritten != otaSize) { otaFail(OTA_E_SIZE); return; }
    if (!Update.end()) {                            // aqui se comprueba el MD5 y se marca la nueva version
      int err = Update.getError();
      otaFail(err > 0 ? err : 7);
      return;
    }
    otaActive = false;
    otaRecvOn = false;
    notifyInt("OTA:A:%d", (int)otaSize);
    notifyApp("OTA:OK");
    otaRebooting = true;
    otaRebootAt = now + 1500;                       // un momento para que el aviso llegue a la app
    Serial.println("OTA: correcta, reiniciando");
    return;
  }

  if (now - otaLastData > OTA_TIMEOUT) otaFail(OTA_E_TIMEOUT);
}

// ==================================================
// BLUETOOTH
// ==================================================

// Vuelve a anunciarse cuando el movil se desconecta
class MyServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer *server) {
    bleConnected = true;
    statusDueAt = millis() + 1500;     // cuando la app ya se haya suscrito, le cuenta como esta
  }
  void onDisconnect(BLEServer *server) {
    bleConnected = false;
    if (otaActive) { otaAbortCode = OTA_E_LINK; otaAbortReq = true; }
    BLEDevice::startAdvertising();
  }
};

class OtaCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *c) {
    otaOnWrite(c->getData(), c->getLength());
  }
};

class MyCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *c) {
    auto v = c->getValue();
    enqueueCommands(v.c_str(), v.length());
  }
};

void setupBluetooth() {
  BLEDevice::init("MiniFaceBot");
  BLEDevice::setMTU(247);                       // paquetes grandes: comandos largos y actualizaciones mas rapidas
  BLEDevice::setPower(ESP_PWR_LVL_N3);          // menos potencia de radio: gasta menos y llega de sobra

  BLEServer *server = BLEDevice::createServer();
  server->setCallbacks(new MyServerCallbacks());
  BLEService *service = server->createService(SERVICE_UUID);

  characteristic = service->createCharacteristic(
    CHARACTERISTIC_UUID,
    BLECharacteristic::PROPERTY_READ |
    BLECharacteristic::PROPERTY_WRITE |
    BLECharacteristic::PROPERTY_NOTIFY
  );

  characteristic->setCallbacks(new MyCallbacks());
  characteristic->addDescriptor(new BLE2902());
  characteristic->setValue("MiniFaceBot listo");

  BLECharacteristic *otaChar = service->createCharacteristic(
    OTA_UUID,
    BLECharacteristic::PROPERTY_WRITE |
    BLECharacteristic::PROPERTY_WRITE_NR
  );
  otaChar->setCallbacks(new OtaCallbacks());

  service->start();

  BLEAdvertising *advertising = BLEDevice::getAdvertising();
  advertising->addServiceUUID(SERVICE_UUID);
  advertising->setMinInterval(800);             // se anuncia cada 0,5-1 s en vez de cada 20-40 ms
  advertising->setMaxInterval(1600);
  advertising->start();

  Serial.println("Bluetooth iniciado");
}

// ==================================================
// SETUP Y LOOP
// ==================================================

void setup() {
  setCpuFrequencyMhz(CPU_MHZ);
  Serial.begin(115200);
  bzOff();                                      // buzzer en silencio y a 0 V desde el principio

  Wire.begin(SDA_PIN, SCL_PIN);

  oled.setBusClock(400000);
  oled.begin();
  oled.setContrast(255);
  oled.setClipWindow(0, TOP_MARGIN, 128, 64);  // la cara nunca pinta en lo amarillo
  oled.setContrast(OLED_CONTRAST);
  analogReadResolution(12);
  analogSetPinAttenuation(BAT_PIN, ADC_11db);
  updateBattery(millis(), true);

  pinMode(BTN_PREV, INPUT_PULLUP);
  pinMode(BTN_NEXT, INPUT_PULLUP);
  pinMode(BTN_ACTION, INPUT_PULLUP);

  randomSeed(micros());
  loadTrokoData();

  setupMotion();
  setupBluetooth();

  // Wi-Fi y ESP-NOW arrancan solo al buscar pareja para el pong (multiRadioOn)

  // Arranca dormido y se despierta con pereza
  sW.snap(faces[DORMIDO].width);
  sH.snap(faces[DORMIDO].height);
  sR.snap(faces[DORMIDO].radius);
  sLid.snap(0);
  sSlant.snap(0);
  sHappy.snap(0);
  sAsym.snap(0);
  sX.snap(0);
  sY.snap(0);
  sTX.snap(0);
  sTY.snap(0);
  sDuoFade.snap(0);
  currentExpression = DORMIDO;
  react(SOMNOLIENTO, DESPIERTA, WAKE_TIME);

  unsigned long now = millis();

  lastTouch = now;
  autoBoredAfter = random(45000L, 75001L);
  lastFrame = now;
  nextBlink = now + WAKE_TIME + 800;
  nextGaze = now + WAKE_TIME + 1800;
  nextMood = now + random(45000L, 100001L);
  nextTumblePlay = now + random(90000L, 180001L);

  Serial.printf("Mini Face Bot iniciado (version %d)\n", FW_VERSION);
}

void loop() {

  // Actualizando por la app: solo atiende la recepcion y la pantalla de progreso
  unsigned long otaNow = millis();
  otaStep(otaNow);
  if (otaActive || otaRebooting) {
    drawOta(otaNow);
    notifyFlush(otaNow);
    delay(1);
    return;
  }

  // GPIO 2 + GPIO 3 mantenidos juntos: abrir menu MiniTroko.
  // Por separado conservan acariciar (GPIO2) y molestar (GPIO3).
  handleTrokoButtons(millis());

  // GPIO 4: WhatsApp (envia siempre, guina un ojo, y busca pareja para el pong)
  if (pressed(actionButton)) {
    if (multiState == MULTI_PLAY) {
      multiStartSearch(millis());    // si ya esta jugando, corta la partida
      return;
    }
    multiStartSearch(millis());
    wakeUp();

    if (!bleConnected) {
      // Sin movil conectado: no se entera de nada, se confunde y se estresa
      react(CURIOSO, CONFUSO, 2800);
      nextBlink = millis() + 3400;
      Serial.println("WhatsApp: sin conexion");
    } else {
      react(NEUTRAL, GUINO, WINK_TIME);
      nextBlink = millis() + WINK_TIME + 600;
    }
    blinking = false;          // sin parpadeos en mitad de la animacion
    blinkAmount = 0;
    blinksLeft = 0;

    if (bleConnected && characteristic != nullptr) {
      notifyApp("SEND_WHATSAPP");
      Serial.println("Notificacion WhatsApp enviada");
    }
  }

  updateMotion(millis());

  unsigned long now = millis();
  updateTrokoTimers(now);
  multiStep(now);
  processAppCommands(now);
  updateAppPet(now);
  soundUpdate(now);
  notifyFlush(now);
  appTick(now);

  // Menos fotogramas cuando no hace falta
  unsigned long interval = frameInterval;
  if (screenOff) interval = OFF_FRAME;
  else if (currentExpression == DORMIDO && !reacting) interval = IDLE_FRAME;
  else if (batPercent <= LOW_BAT_FRAME_PCT) interval = LOW_BAT_FRAME;   // poca bateria: refresca mas despacio

  if (now - lastFrame >= interval) {
    float dt = min((now - lastFrame) / 1000.0f, 0.033f);
    lastFrame = now;

    if (!menuOpen) {
      updateBehavior(now);
      updateBlink(now);
    }
    updateBattery(now, false);
    updateScreenPower(now);
    updateContrast();
    if (!screenOff) drawFace(now, dt);
  }

  if (menuOpen) lastTouch = now;  // el menu abierto no debe activar el reposo por inactividad

  // Pantalla apagada y sin movil conectado: light sleep entre ciclos.
  // Despierta solo con un boton (GPIO 2, 3, 4) o cada pocos ms para leer el sensor.
  if (screenOff && !bleConnected && !soundBusy()) {
    gpio_wakeup_enable((gpio_num_t)BTN_PREV, GPIO_INTR_LOW_LEVEL);
    gpio_wakeup_enable((gpio_num_t)BTN_NEXT, GPIO_INTR_LOW_LEVEL);
    gpio_wakeup_enable((gpio_num_t)BTN_ACTION, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
    esp_sleep_enable_timer_wakeup(30000);        // 30 ms (el sensor se lee cada 60 ms con la pantalla apagada)
    esp_light_sleep_start();
  } else {
    delay((currentExpression == DORMIDO && !reacting && !menuOpen) ? 6 : 2);   // deja descansar a la CPU (mas rato si duerme)
  }
}