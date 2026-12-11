#include <Wire.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>
#include <BH1750.h>
#include <TinyGPSPlus.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#if !defined(ESP_ARDUINO_VERSION_MAJOR) || ESP_ARDUINO_VERSION_MAJOR < 3
#include <BLE2902.h>   // needed for notify on core 2.x only
#endif
#define SDA_PIN 21
#define SCL_PIN 22
#define GPS_RX 16
#define GPS_TX 17
#define SOUND_PIN 25
#define FUEL_PIN 34
#define LINK_RX 33
#define LINK_TX 32

// ---------------- Optional hardware (-1 = not fitted) -----------------
#define BATTERY_PIN      -1      // e.g. 35 (ADC1) through a resistor divider
#define BATTERY_DIVIDER  5.0f    // (R1+R2)/R2 of that divider
#define BUZZ_LEFT_PIN    -1      // handlebar vibration motor, left
#define BUZZ_RIGHT_PIN   -1      // handlebar vibration motor, right

#define RANGE_PER_PERCENT 3      // range_km = fuel% * 3 (same as your S3 code)

// ---------------- BLE contract (from Protocol.kt) ---------------------
#define DEVICE_NAME   "MotoSync"
#define UUID_SERVICE  "4d6f746f-5379-6e63-0000-000000000001"
#define UUID_NAV      "4d6f746f-5379-6e63-0000-000000000002"
#define UUID_STREET   "4d6f746f-5379-6e63-0000-000000000003"
#define UUID_BUZZ     "4d6f746f-5379-6e63-0000-000000000004"
#define UUID_TESTBUZZ "4d6f746f-5379-6e63-0000-000000000005"
#define UUID_FUEL     "4d6f746f-5379-6e63-0000-000000000006"
#define UUID_BATTERY  "4d6f746f-5379-6e63-0000-000000000007"
#define UUID_ALERT    "4d6f746f-5379-6e63-0000-000000000008"
#define UUID_TRIP     "4d6f746f-5379-6e63-0000-000000000009"

// Text -> BLEUUID. Core 3.x needs an Arduino String, core 2.x a std::string,
// and passing a plain "..." literal is ambiguous on 3.x (compile error).
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  #define MAKE_UUID(x) BLEUUID(String(x))
#else
  #define MAKE_UUID(x) BLEUUID(std::string(x))
#endif

#define DIR_OFF 255

Adafruit_MPU6050 mpu;
BH1750 lightMeter;
TinyGPSPlus gps;

HardwareSerial GPSserial(2);
HardwareSerial LinkSerial(1);

bool mpuOK = false;
bool lightOK = false;

float ax = 0, ay = 0, az = 0;
float gx = 0, gy = 0, gz = 0;
float sensorTemp = 0;
float lux = 0;
double latitude = 0;
double longitude = 0;
float speedKmph = 0;
int gpsFix = 0;
int soundValue = 1;
int fuelRaw = 0;
int fuelPercent = 0;
float batteryVolts = 0;
unsigned long lastSend = 0;
// Data received from the phone
// Written by BLE callbacks (other task), read in loop() -> volatile.
volatile bool bleConnected = false;
volatile bool appDirty = true;           // something changed, send soon
volatile int  appDir = DIR_OFF;          // 0..5, 255 = navigation off
volatile int  appDist = 0;               // metres to next turn
volatile int  appEta = 0;                // minutes
volatile uint32_t appRemain = 0;         // metres left in the trip
volatile int  appBuzz = 50;              // 0..100
volatile int  pendingTestBuzz = 0;       // 1 left, 2 right, 3 u-turn
volatile bool restartAdv = false;
char appStreet[24] = "";
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

BLEServer *bleServer = nullptr;
BLECharacteristic *chNav, *chStreet, *chBuzz, *chTest;
BLECharacteristic *chFuel, *chBattery, *chAlert, *chTrip;

unsigned long buzzOffAt[2] = {0, 0};

//  Helpers

// The S3 font only has plain ASCII. Keep printable chars, turn each
// non-ASCII (UTF-8) character into one '?'.
void sanitizeStreet(const uint8_t *src, size_t n, char *out, size_t cap) {
  size_t o = 0;
  for (size_t i = 0; i < n && o + 1 < cap; i++) {
    uint8_t c = src[i];
    if (c >= 0x20 && c <= 0x7E) out[o++] = (char)c;
    else if (c >= 0xC0) out[o++] = '?';        // start of a multi-byte char
    // 0x80..0xBF continuation bytes and control chars are skipped
  }
  out[o] = '\0';
}

void resetNavState() {
  portENTER_CRITICAL(&mux);
  appDir = DIR_OFF;
  appDist = 0;
  appEta = 0;
  appRemain = 0;
  appStreet[0] = '\0';
  portEXIT_CRITICAL(&mux);
  appDirty = true;
}

void buzzPulse(int which) {
  // Pulse length grows with the strength set in the app (60..360 ms)
  unsigned long ms = 60 + (unsigned long)appBuzz * 3;
  unsigned long now = millis();
  if ((which == 1 || which == 3) && BUZZ_LEFT_PIN >= 0) {
    digitalWrite(BUZZ_LEFT_PIN, HIGH);
    buzzOffAt[0] = now + ms;
  }
  if ((which == 2 || which == 3) && BUZZ_RIGHT_PIN >= 0) {
    digitalWrite(BUZZ_RIGHT_PIN, HIGH);
    buzzOffAt[1] = now + ms;
  }
}

void serviceBuzz() {
  unsigned long now = millis();
  if (buzzOffAt[0] && (long)(now - buzzOffAt[0]) >= 0) {
    if (BUZZ_LEFT_PIN >= 0) digitalWrite(BUZZ_LEFT_PIN, LOW);
    buzzOffAt[0] = 0;
  }
  if (buzzOffAt[1] && (long)(now - buzzOffAt[1]) >= 0) {
    if (BUZZ_RIGHT_PIN >= 0) digitalWrite(BUZZ_RIGHT_PIN, LOW);
    buzzOffAt[1] = 0;
  }
}

//  BLE callbacks

class ServerCb : public BLEServerCallbacks {
  void onConnect(BLEServer *) override {
    bleConnected = true;
    appDirty = true;
    Serial.println("BLE: phone connected");
  }
  void onDisconnect(BLEServer *) override {
    bleConnected = false;
    resetNavState();
    restartAdv = true;               // restart advertising from loop()
    Serial.println("BLE: phone disconnected");
  }
};

class WriteCb : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *c) override {
    const uint8_t *d = c->getData();
    size_t n = c->getLength();
    if (d == nullptr) return;

    if (c == chNav && n >= 3) {
      appDir = d[0];
      appDist = d[1] | (d[2] << 8);
      appDirty = true;
    }
    else if (c == chStreet) {
      char tmp[24];
      sanitizeStreet(d, n > 20 ? 20 : n, tmp, sizeof(tmp));
      portENTER_CRITICAL(&mux);
      strcpy(appStreet, tmp);
      portEXIT_CRITICAL(&mux);
      appDirty = true;
    }
    else if (c == chBuzz && n >= 1) {
      appBuzz = d[0] > 100 ? 100 : d[0];
      appDirty = true;
    }
    else if (c == chTest && n >= 1) {
      pendingTestBuzz = d[0];
    }
    else if (c == chTrip && n >= 6) {
      appEta = d[0] | (d[1] << 8);
      appRemain = (uint32_t)d[2] | ((uint32_t)d[3] << 8) |
                  ((uint32_t)d[4] << 16) | ((uint32_t)d[5] << 24);
      appDirty = true;
    }
  }
};

BLECharacteristic *makeChar(BLEService *svc, const char *uuid, uint32_t props, bool notify) {
  BLECharacteristic *c = svc->createCharacteristic(MAKE_UUID(uuid), props);
#if !defined(ESP_ARDUINO_VERSION_MAJOR) || ESP_ARDUINO_VERSION_MAJOR < 3
  if (notify) c->addDescriptor(new BLE2902());
#endif
  return c;
}

void setupBLE() {
  BLEDevice::init(DEVICE_NAME);
  bleServer = BLEDevice::createServer();
  bleServer->setCallbacks(new ServerCb());

  BLEService *svc = bleServer->createService(MAKE_UUID(UUID_SERVICE), 30);

  const uint32_t W = BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR;
  const uint32_t N = BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY;

  chNav     = makeChar(svc, UUID_NAV,      W, false);
  chStreet  = makeChar(svc, UUID_STREET,   W, false);
  chBuzz    = makeChar(svc, UUID_BUZZ,     W, false);
  chTest    = makeChar(svc, UUID_TESTBUZZ, W, false);
  chTrip    = makeChar(svc, UUID_TRIP,     W, false);
  chFuel    = makeChar(svc, UUID_FUEL,     N, true);
  chBattery = makeChar(svc, UUID_BATTERY,  N, true);
  chAlert   = makeChar(svc, UUID_ALERT,    N, true);

  WriteCb *cb = new WriteCb();
  chNav->setCallbacks(cb);
  chStreet->setCallbacks(cb);
  chBuzz->setCallbacks(cb);
  chTest->setCallbacks(cb);
  chTrip->setCallbacks(cb);

  svc->start();

  BLEAdvertising *adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(MAKE_UUID(UUID_SERVICE));
  adv->setScanResponse(true);          // device name goes in the scan response
  BLEDevice::startAdvertising();
  Serial.println("BLE: advertising as MotoSync");
}

//  Sensors 

void readGPS() {
  while (GPSserial.available()) {
    gps.encode(GPSserial.read());
  }
  gpsFix = gps.location.isValid() ? 1 : 0;
  if (gpsFix) {
    latitude = gps.location.lat();
    longitude = gps.location.lng();
  }
  speedKmph = gps.speed.isValid() ? gps.speed.kmph() : 0;
}

void readSensors() {
  if (mpuOK) {
    sensors_event_t accel, gyro, temp;
    mpu.getEvent(&accel, &gyro, &temp);
    ax = accel.acceleration.x;
    ay = accel.acceleration.y;
    az = accel.acceleration.z;
    gx = gyro.gyro.x;
    gy = gyro.gyro.y;
    gz = gyro.gyro.z;
    sensorTemp = temp.temperature;
  }

  if (lightOK) {
    float reading = lightMeter.readLightLevel();
    if (reading >= 0) lux = reading;
  }

  soundValue = digitalRead(SOUND_PIN);
  fuelRaw = analogRead(FUEL_PIN);
  fuelPercent = map(fuelRaw, 0, 4095, 0, 100);
  fuelPercent = constrain(fuelPercent, 0, 100);

  if (BATTERY_PIN >= 0) {
    batteryVolts = analogReadMilliVolts(BATTERY_PIN) / 1000.0f * BATTERY_DIVIDER;
  }

  readGPS();
}

//  Packets to the S3

void sendPacket() {                     // unchanged format
  char packet[220];
  snprintf(packet, sizeof(packet),
    "DATA,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.1f,%.6f,%.6f,%.2f,%d,%d,%d,%d,%d,%d",
    ax, ay, az,
    gx, gy, gz,
    sensorTemp,
    lux,
    latitude,
    longitude,
    speedKmph,
    gpsFix,
    soundValue,
    fuelRaw,
    fuelPercent,
    mpuOK ? 1 : 0,
    lightOK ? 1 : 0
  );
  LinkSerial.println(packet);
  Serial.println(packet);
}

void sendAppPacket() {
  char street[24];
  portENTER_CRITICAL(&mux);
  strcpy(street, appStreet);
  portEXIT_CRITICAL(&mux);

  uint32_t remain = appRemain;
  if (remain > 99999999UL) remain = 99999999UL;

  char packet[120];
  snprintf(packet, sizeof(packet),
    "APP,%d,%d,%d,%d,%lu,%d,%d,%s",
    bleConnected ? 1 : 0,
    (int)appDir,
    (int)appDist,
    (int)appEta,
    (unsigned long)remain,
    (int)appBuzz,
    fuelPercent * RANGE_PER_PERCENT,
    street
  );
  LinkSerial.println(packet);
  Serial.println(packet);
}

//  Data back to the phone (BLE notify)

void notifyPhone() {
  if (!bleConnected) return;

  int range = fuelPercent * RANGE_PER_PERCENT;
  uint8_t f[3] = { (uint8_t)fuelPercent, (uint8_t)(range & 0xFF), (uint8_t)((range >> 8) & 0xFF) };
  chFuel->setValue(f, 3);
  chFuel->notify();

  if (BATTERY_PIN >= 0) {
    int raw = (int)(batteryVolts * 10.0f + 0.5f);        // volts x 10
    uint8_t b[2] = { (uint8_t)(raw & 0xFF), (uint8_t)((raw >> 8) & 0xFF) };
    chBattery->setValue(b, 2);
    chBattery->notify();
  }
}

void setup() {
  Serial.begin(115200);

  pinMode(SOUND_PIN, INPUT);
  analogReadResolution(12);

  if (BUZZ_LEFT_PIN >= 0)  { pinMode(BUZZ_LEFT_PIN, OUTPUT);  digitalWrite(BUZZ_LEFT_PIN, LOW); }
  if (BUZZ_RIGHT_PIN >= 0) { pinMode(BUZZ_RIGHT_PIN, OUTPUT); digitalWrite(BUZZ_RIGHT_PIN, LOW); }

  Wire.begin(SDA_PIN, SCL_PIN);

  if (mpu.begin()) {
    mpuOK = true;
    mpu.setAccelerometerRange(MPU6050_RANGE_8_G);
    mpu.setGyroRange(MPU6050_RANGE_500_DEG);
    mpu.setFilterBandwidth(MPU6050_BAND_21_HZ);
    Serial.println("MPU6050: OK");
  } else {
    Serial.println("MPU6050: NOT FOUND");
  }

  if (lightMeter.begin(BH1750::CONTINUOUS_HIGH_RES_MODE)) {
    lightOK = true;
    Serial.println("BH1750: OK");
  } else {
    Serial.println("BH1750: NOT FOUND");
  }

  GPSserial.begin(9600, SERIAL_8N1, GPS_RX, GPS_TX);
  LinkSerial.begin(115200, SERIAL_8N1, LINK_RX, LINK_TX);

  setupBLE();

  Serial.println("Sensor controller + BLE bridge ready");
}

void loop() {
  readSensors();
  serviceBuzz();

  unsigned long now = millis();

  // Phone asked for a test buzz
  if (pendingTestBuzz) {
    int which = pendingTestBuzz;
    pendingTestBuzz = 0;
    Serial.printf("Test buzz: %d\n", which);
    buzzPulse(which);
  }

  // Restart advertising shortly after a disconnect
  static unsigned long advAt = 0;
  if (restartAdv) {
    restartAdv = false;
    advAt = now + 300;
  }
  if (advAt && (long)(now - advAt) >= 0) {
    advAt = 0;
    BLEDevice::startAdvertising();
    Serial.println("BLE: advertising again");
  }

  // Sensor packet to S3 (every 500 ms, as before)
  if (now - lastSend >= 500) {
    lastSend = now;
    sendPacket();
  }

  // Phone data to S3: immediately when it changes, and every 500 ms anyway
  static unsigned long lastApp = 0;
  if ((appDirty && now - lastApp >= 50) || now - lastApp >= 500) {
    lastApp = now;
    appDirty = false;
    sendAppPacket();
  }

  // Fuel / battery back to the phone once a second
  static unsigned long lastNotify = 0;
  if (now - lastNotify >= 1000) {
    lastNotify = now;
    notifyPhone();
  }
}