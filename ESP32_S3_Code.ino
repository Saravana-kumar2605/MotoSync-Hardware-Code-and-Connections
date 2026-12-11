#include <Arduino_GFX_Library.h>
#include <HardwareSerial.h>
#include <math.h>
#include <string.h>
#define DISP 42
#define PWM  40
#define DISP_LEVEL HIGH
#define BRIGHTNESS 200

Arduino_ESP32RGBPanel *rgbpanel = new Arduino_ESP32RGBPanel(
  47, 48, 3, 18,
  1, 2, 4, 5, 6,
  7, 8, 9, 10, 11, 12,
  13, 14, 15, 16, 17,
  0, 8, 4, 8,
  0, 8, 4, 8,
  1, 12000000, false, 0, 0,
  800 * 10
);

Arduino_RGB_Display *gfx = new Arduino_RGB_Display(
  800, 480, rgbpanel, 0, true
);

// UART CONNECTION
HardwareSerial LinkSerial(1);
#define LINK_RX 41
#define LINK_TX 39

// COLOURS

#define BG       0x18E3
#define PANEL    0x2124
#define WHITE    0xFFFF
#define CYAN     0x4D7F
#define BLUE     0x3DDF
#define GREEN    0x47E8
#define ORANGE   0xFD20
#define RED      0xF800
#define GREY     0x9CF3
#define DARKGREY 0x4208

// REAL SENSOR DATA (from DATA packets)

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
int mpuOK = 0;
int lightOK = 0;
bool dataReceived = false;
unsigned long lastPacketTime = 0;

// PHONE DATA (from APP packets)

#define DIR_STRAIGHT 0
#define DIR_LEFT     1
#define DIR_RIGHT    2
#define DIR_UTURN    3
#define DIR_ARRIVED  4
#define DIR_WRONG    5
#define DIR_OFF      255

int  appBle = 0;                 // 1 = phone connected to the ESP32
int  appDir = DIR_OFF;
int  appDist = 0;                // metres to next turn
int  appEta = 0;                 // minutes
long appRemain = 0;              // metres left
int  appBuzz = 50;
int  appRange = 0;               // km, calculated by the ESP32
char appStreet[24] = "";
bool appSeen = false;
unsigned long lastAppTime = 0;

// SIMULATED VALUES (battery / rpm / odometer)

float batteryPercent = 82;
float rpm = 1200;
float rangeKm = 0;
float demoSpeed = 35;
float demoSpeedTarget = 55;
float displaySpeed = 35;
unsigned long lastSpeedTargetTime = 0;
unsigned long lastSpeedStepTime = 0;
unsigned long lastDemoTime = 0;

// PREVIOUS GAUGE VALUES

float previousSpeed = 0;
float previousBattery = 0;
float previousRange = 0;
bool firstGaugeDraw = true;

// Cached text values
char oldSpeedText[16] = "";
char oldBatteryText[16] = "";
char oldRangeText[16] = "";
char oldFuelText[16] = "";
char oldRPMText[16] = "";
char oldLuxText[16] = "";
char oldTempText[16] = "";
char oldTurnText[24] = "";
char oldDistanceText[24] = "";
char oldGPSStatus[16] = "";
char oldLinkStatus[16] = "";
char oldPhoneStatus[16] = "";   
char oldStreetText[32] = "";    
char oldTripText[32] = "";      

int shownTurnIcon = -2;         

// UART BUFFER

char rxBuffer[220];
int rxIndex = 0;

// BACKLIGHT - ORIGINAL WORKING METHOD

void backlightOn() {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(PWM, 5000, 8);
  ledcWrite(PWM, BRIGHTNESS);
#else
  ledcSetup(0, 5000, 8);
  ledcAttachPin(PWM, 0);
  ledcWrite(0, BRIGHTNESS);
#endif
}

// TEXT HELPERS

void textAt(int x, int y, int size, uint16_t color, const char *txt) {
  gfx->setTextSize(size);
  gfx->setTextColor(color);
  gfx->setCursor(x, y);
  gfx->print(txt);
}

void dynamicText(int x, int y, int size, uint16_t color, uint16_t background, const char *txt) {
  gfx->setTextSize(size);
  gfx->setTextColor(color, background);
  gfx->setCursor(x, y);
  gfx->print(txt);
}

void padRight(char *s, size_t width, size_t cap) {
  size_t n = strlen(s);
  while (n < width && n + 1 < cap) s[n++] = ' ';
  s[n] = '\0';
}

// COLOUR INTERPOLATION

uint16_t blendColor(uint16_t c1, uint16_t c2, float amount) {
  amount = constrain(amount, 0.0f, 1.0f);
  int r1 = (c1 >> 11) & 0x1F;
  int g1 = (c1 >> 5) & 0x3F;
  int b1 = c1 & 0x1F;
  int r2 = (c2 >> 11) & 0x1F;
  int g2 = (c2 >> 5) & 0x3F;
  int b2 = c2 & 0x1F;
  int r = r1 + (r2 - r1) * amount;
  int g = g1 + (g2 - g1) * amount;
  int b = b1 + (b2 - b1) * amount;
  return (r << 11) | (g << 5) | b;
}

uint16_t speedColor(float speed) {
  if (speed <= 40) return blendColor(BLUE, CYAN, speed / 40.0f);
  if (speed <= 70) return blendColor(CYAN, ORANGE, (speed - 40) / 30.0f);
  if (speed <= 90) return blendColor(ORANGE, RED, (speed - 70) / 20.0f);
  return RED;
}

// DRAW ARC SEGMENT

void drawArcSegment(int cx, int cy, int radius, float startAngle, float endAngle,
                    uint16_t color, int thickness) {
  if (endAngle <= startAngle) return;
  for (float a = startAngle; a < endAngle; a += 2.0f) {
    float nextA = fminf(a + 2.0f, endAngle);
    float r1 = a * PI / 180.0f;
    float r2 = nextA * PI / 180.0f;
    for (int t = 0; t < thickness; t++) {
      int r = radius - thickness / 2 + t;
      int x1 = cx + cosf(r1) * r;
      int y1 = cy + sinf(r1) * r;
      int x2 = cx + cosf(r2) * r;
      int y2 = cy + sinf(r2) * r;
      gfx->drawLine(x1, y1, x2, y2, color);
    }
  }
}

// DRAW ONLY THE CHANGED SPEED ARC

void updateSpeedArc(float newSpeed) {
  const int cx = 425;
  const int cy = 225;
  const int radius = 125;
  const float startAngle = 135;
  const float totalAngle = 270;
  const float maxSpeed = 120;

  newSpeed = constrain(newSpeed, 0.0f, maxSpeed);
  float oldAngle = startAngle + (previousSpeed / maxSpeed) * totalAngle;
  float newAngle = startAngle + (newSpeed / maxSpeed) * totalAngle;

  if (firstGaugeDraw) {
    previousSpeed = newSpeed;
    firstGaugeDraw = false;
    return;
  }
  if (fabsf(newSpeed - previousSpeed) < 0.1f) return;

  if (newSpeed > previousSpeed) {
    for (float a = oldAngle; a < newAngle; a += 2.0f) {
      float nextA = fminf(a + 2.0f, newAngle);
      float mid = (a + nextA) / 2.0f;
      float correspondingSpeed = ((mid - startAngle) / totalAngle) * maxSpeed;
      drawArcSegment(cx, cy, radius, a, nextA, speedColor(correspondingSpeed), 9);
    }
  } else {
    drawArcSegment(cx, cy, radius, newAngle, oldAngle, DARKGREY, 9);
  }
  previousSpeed = newSpeed;
}

// UPDATE SMALL GAUGE ARC INCREMENTALLY

void updateSmallGauge(int cx, int cy, float newValue, float &oldValue, uint16_t colour) {
  newValue = constrain(newValue, 0.0f, 100.0f);
  float oldAngle = 180 + oldValue * 1.8f;
  float newAngle = 180 + newValue * 1.8f;
  if (fabsf(newValue - oldValue) < 0.1f) return;

  if (newValue > oldValue) {
    drawArcSegment(cx, cy, 53, oldAngle, newAngle, colour, 6);
  } else {
    drawArcSegment(cx, cy, 53, newAngle, oldAngle, DARKGREY, 6);
  }
  oldValue = newValue;
}

#define MAP_X 25
#define MAP_Y 105
#define MAP_W 145
#define MAP_H 210

void drawTurnPanel(int icon) {
  gfx->fillRect(MAP_X, MAP_Y, MAP_W, MAP_H, PANEL);
  const int cx = 97;

  switch (icon) {
    case DIR_STRAIGHT:
      gfx->fillRect(cx - 7, 190, 14, 100, CYAN);
      gfx->fillTriangle(cx - 30, 190, cx + 30, 190, cx, 140, CYAN);
      break;

    case DIR_LEFT:
      gfx->fillRect(103, 215, 14, 80, CYAN);          // up
      gfx->fillRect(70, 215, 47, 14, CYAN);           // across to the left
      gfx->fillTriangle(45, 222, 72, 198, 72, 246, CYAN);
      break;

    case DIR_RIGHT:
      gfx->fillRect(77, 215, 14, 80, CYAN);           // up
      gfx->fillRect(77, 215, 47, 14, CYAN);           // across to the right
      gfx->fillTriangle(149, 222, 122, 198, 122, 246, CYAN);
      break;

    case DIR_UTURN:
      gfx->fillRect(120, 160, 14, 135, CYAN);         // up on the right
      gfx->fillRect(70, 160, 64, 14, CYAN);           // across the top
      gfx->fillRect(70, 160, 14, 80, CYAN);           // down on the left
      gfx->fillTriangle(55, 238, 99, 238, 77, 275, CYAN);
      break;

    case DIR_ARRIVED:
      gfx->fillCircle(cx, 210, 45, GREEN);
      gfx->fillCircle(cx, 210, 30, PANEL);
      gfx->fillCircle(cx, 210, 12, GREEN);
      break;

    case DIR_WRONG:
      for (int o = -3; o <= 3; o++) {
        gfx->drawLine(55 + o, 170, 139 + o, 250, RED);
        gfx->drawLine(139 + o, 170, 55 + o, 250, RED);
      }
      break;

    default:   // navigation off: plain grid
      for (int i = 0; i < 4; i++)
        gfx->drawLine(MAP_X + i * 48, MAP_Y, MAP_X + i * 48, MAP_Y + MAP_H, DARKGREY);
      for (int i = 0; i < 5; i++)
        gfx->drawLine(MAP_X, MAP_Y + i * 50, MAP_X + MAP_W, MAP_Y + i * 50, DARKGREY);
      textAt(52, 205, 2, GREY, "NO ROUTE");
      break;
  }
  shownTurnIcon = icon;
}

// STATIC DASHBOARD - DRAW ONCE

void drawStaticDashboard() {
  gfx->fillScreen(BG);
  gfx->drawFastHLine(18, 52, 764, DARKGREY);

  textAt(25, 18, 2, WHITE, "SMART BIKE");
  textAt(700, 18, 2, GREY, "12:30");

  // Navigation
  textAt(25, 72, 2, CYAN, "NAVIGATION");
  drawTurnPanel(DIR_OFF);

  // [CHANGED] taller NEXT TURN box: label / turn name / distance
  gfx->fillRoundRect(20, 325, 155, 90, PANEL, 8);
  textAt(30, 333, 2, CYAN, "NEXT TURN");

  // Speedometer background track
  drawArcSegment(425, 225, 125, 135, 405, DARKGREY, 9);

  // Speedometer ticks
  for (int i = 0; i <= 12; i++) {
    float angle = (135 + i * 22.5f) * PI / 180.0f;
    int x1 = 425 + cosf(angle) * 105;
    int y1 = 225 + sinf(angle) * 105;
    int x2 = 425 + cosf(angle) * 116;
    int y2 = 225 + sinf(angle) * 116;
    gfx->drawLine(x1, y1, x2, y2, GREY);
  }

  textAt(395, 290, 2, GREY, "KM/H");
  textAt(385, 365, 1, GREY, "TRIP LEFT / ETA");   // [CHANGED] was TOTAL DISTANCE

  // Battery gauge background
  drawArcSegment(660, 155, 53, 180, 360, DARKGREY, 6);
  textAt(605, 75, 2, GREY, "BATTERY");

  // Range gauge background
  drawArcSegment(660, 300, 53, 180, 360, DARKGREY, 6);
  textAt(610, 225, 2, GREY, "RANGE");

  // Bottom panel
  gfx->fillRoundRect(195, 420, 587, 48, PANEL, 8);
  gfx->drawFastVLine(345, 428, 32, DARKGREY);
  gfx->drawFastVLine(490, 428, 32, DARKGREY);
  gfx->drawFastVLine(635, 428, 32, DARKGREY);

  textAt(207, 428, 1, GREY, "FUEL");
  textAt(360, 428, 1, GREY, "RPM");
  textAt(505, 428, 1, GREY, "LIGHT");
  textAt(650, 428, 1, GREY, "TEMP");

  textAt(25, 425, 2, CYAN, "SPORT");
  textAt(25, 450, 1, GREY, "ECO MODE");
}

//  PARSE ONE LINE

void handleLine(char *line) {
  if (strncmp(line, "DATA,", 5) == 0) {
    float _ax, _ay, _az, _gx, _gy, _gz, _t, _lux, _spd;
    double _lat, _lon;
    int _fix, _snd, _fraw, _fpct, _mpu, _light;

    int parsed = sscanf(
      line,
      "DATA,%f,%f,%f,%f,%f,%f,%f,%f,%lf,%lf,%f,%d,%d,%d,%d,%d,%d",
      &_ax, &_ay, &_az, &_gx, &_gy, &_gz, &_t, &_lux,
      &_lat, &_lon, &_spd, &_fix, &_snd, &_fraw, &_fpct, &_mpu, &_light
    );

    if (parsed == 17) {
      ax = _ax; ay = _ay; az = _az;
      gx = _gx; gy = _gy; gz = _gz;
      sensorTemp = _t; lux = _lux;
      latitude = _lat; longitude = _lon;
      speedKmph = _spd; gpsFix = _fix; soundValue = _snd;
      fuelRaw = _fraw; fuelPercent = _fpct;
      mpuOK = _mpu; lightOK = _light;
      dataReceived = true;
      lastPacketTime = millis();
    }
  }
  else if (strncmp(line, "APP,", 4) == 0) {
    int ble, dir, dist, eta, buzz, range;
    long remain;
    int pos = 0;

    // street is everything after the 7th comma (it may contain commas)
    int parsed = sscanf(line, "APP,%d,%d,%d,%d,%ld,%d,%d,%n",
                        &ble, &dir, &dist, &eta, &remain, &buzz, &range, &pos);

    if (parsed == 7 && pos > 0) {
      appBle = ble;
      appDir = dir;
      appDist = dist;
      appEta = eta;
      appRemain = remain;
      appBuzz = buzz;
      appRange = range;
      strncpy(appStreet, line + pos, sizeof(appStreet) - 1);
      appStreet[sizeof(appStreet) - 1] = '\0';
      appSeen = true;
      lastAppTime = millis();
    }
  }
}

// RECEIVE UART DATA

void receiveSensorData() {
  while (LinkSerial.available()) {
    char c = LinkSerial.read();

    if (c == '\n') {
      rxBuffer[rxIndex] = '\0';
      handleLine(rxBuffer);
      rxIndex = 0;
    }
    else if (c != '\r') {
      if (rxIndex < (int)sizeof(rxBuffer) - 1) {
        rxBuffer[rxIndex++] = c;
      } else {
        rxIndex = 0;     // line too long: throw it away
      }
    }
  }
}

// SIMULATED SPEED / REAL GPS SPEED

void updateDemoSpeed() {
  unsigned long now = millis();

  if (!gpsFix) {
    if (now - lastSpeedTargetTime >= 4000) {
      lastSpeedTargetTime = now;
      demoSpeedTarget = random(0, 101);
    }
    if (now - lastSpeedStepTime >= 100) {
      lastSpeedStepTime = now;
      if (demoSpeed < demoSpeedTarget) demoSpeed += 1.5f;
      else if (demoSpeed > demoSpeedTarget) demoSpeed -= 1.5f;
      demoSpeed = constrain(demoSpeed, 0.0f, 100.0f);
    }
    displaySpeed = demoSpeed;
  } else {
    displaySpeed = speedKmph;
  }
}

// SIMULATED RPM / BATTERY, REAL RANGE

void updateDemoValues() {
  unsigned long now = millis();

  if (now - lastDemoTime >= 1500) {
    lastDemoTime = now;
    rpm = 1000 + displaySpeed * 65 + random(-100, 101);
    rpm = constrain(rpm, 900, 8500);
    batteryPercent += random(-2, 3);
    batteryPercent = constrain(batteryPercent, 55, 100);
  }

  
  rangeKm = appSeen ? appRange : fuelPercent * 3.0f;
}

// UPDATE TEXT ONLY WHEN VALUE CHANGES

void updateTextIfChanged(int x, int y, int size, uint16_t color, uint16_t background,
                         const char *newText, char *oldText, size_t oldSize) {
  if (strcmp(newText, oldText) != 0) {
    dynamicText(x, y, size, color, background, newText);
    strncpy(oldText, newText, oldSize - 1);
    oldText[oldSize - 1] = '\0';
  }
}


//  text for the turn name

const char *turnName(int dir) {
  switch (dir) {
    case DIR_STRAIGHT: return "STRAIGHT";
    case DIR_LEFT:     return "TURN LEFT";
    case DIR_RIGHT:    return "TURN RIGHT";
    case DIR_UTURN:    return "U-TURN";
    case DIR_ARRIVED:  return "ARRIVED";
    case DIR_WRONG:    return "WRONG WAY";
    default:           return "NAV OFF";
  }
}

// UPDATE DASHBOARD VALUES WITHOUT FULL REDRAW

void updateDashboardValues() {
  char buf[40];
  unsigned long now = millis();

  // Phone is "live" if APP packets are arriving AND the ESP32 says BLE is connected
  bool uartAppFresh = appSeen && (now - lastAppTime < 3000);
  bool phoneOK = uartAppFresh && appBle;
  int effDir = phoneOK ? appDir : DIR_OFF;

  // SPEED ARC
  updateSpeedArc(displaySpeed);

  // SPEED NUMBER
  snprintf(buf, sizeof(buf), "%.0f", displaySpeed);
  padRight(buf, 3, sizeof(buf));
  updateTextIfChanged(365, 200, 6, WHITE, BG, buf, oldSpeedText, sizeof(oldSpeedText));

  // SPEED SOURCE
  static bool lastGpsFix = false;
  if (lastGpsFix != (bool)gpsFix) {
    dynamicText(390, 325, 1, gpsFix ? GREEN : ORANGE, BG, gpsFix ? "GPS " : "DEMO");
    lastGpsFix = gpsFix;
  }

  // BATTERY ARC
  updateSmallGauge(660, 155, batteryPercent, previousBattery, GREEN);
  snprintf(buf, sizeof(buf), "%.0f", batteryPercent);
  padRight(buf, 3, sizeof(buf));
  updateTextIfChanged(635, 120, 3, CYAN, BG, buf, oldBatteryText, sizeof(oldBatteryText));

  // RANGE ARC
  updateSmallGauge(660, 300, fuelPercent, previousRange, CYAN);
  if (dataReceived) snprintf(buf, sizeof(buf), "%.0f", rangeKm);
  else strcpy(buf, "--");
  padRight(buf, 4, sizeof(buf));
  updateTextIfChanged(635, 265, 3, CYAN, BG, buf, oldRangeText, sizeof(oldRangeText));
  if (shownTurnIcon != effDir) drawTurnPanel(effDir);
  // Turn name
  uint16_t turnCol = WHITE;
  if (effDir == DIR_WRONG) turnCol = RED;
  else if (effDir == DIR_ARRIVED) turnCol = GREEN;
  else if (effDir == DIR_OFF) turnCol = GREY;
  snprintf(buf, sizeof(buf), "%s", turnName(effDir));
  padRight(buf, 10, sizeof(buf));
  updateTextIfChanged(30, 358, 2, turnCol, PANEL, buf, oldTurnText, sizeof(oldTurnText));
  // Distance to turn
  if (effDir >= DIR_STRAIGHT && effDir <= DIR_UTURN) {
    if (appDist >= 1000) snprintf(buf, sizeof(buf), "%.1f km", appDist / 1000.0f);
    else snprintf(buf, sizeof(buf), "%d m", appDist);
  } else {
    strcpy(buf, "--");
  }
  padRight(buf, 9, sizeof(buf));
  updateTextIfChanged(30, 385, 2, CYAN, PANEL, buf, oldDistanceText, sizeof(oldDistanceText));

  // Street name (top, next to NAVIGATION)
  if (phoneOK) snprintf(buf, sizeof(buf), "%s", appStreet);
  else buf[0] = '\0';
  padRight(buf, 20, sizeof(buf));
  updateTextIfChanged(185, 72, 2, WHITE, BG, buf, oldStreetText, sizeof(oldStreetText));

  // Trip: distance left + ETA
  if (phoneOK && effDir != DIR_OFF) {
    snprintf(buf, sizeof(buf), "%.1f KM  %d MIN", appRemain / 1000.0f, appEta);
  } else {
    strcpy(buf, "-- KM  -- MIN");
  }
  padRight(buf, 18, sizeof(buf));
  updateTextIfChanged(317, 385, 2, CYAN, BG, buf, oldTripText, sizeof(oldTripText));

  // FUEL
  if (dataReceived) snprintf(buf, sizeof(buf), "%d%%", fuelPercent);
  else strcpy(buf, "--");
  padRight(buf, 5, sizeof(buf));
  updateTextIfChanged(207, 445, 2, GREEN, PANEL, buf, oldFuelText, sizeof(oldFuelText));

  // RPM
  snprintf(buf, sizeof(buf), "%.0f", rpm);
  padRight(buf, 5, sizeof(buf));
  updateTextIfChanged(360, 445, 2, CYAN, PANEL, buf, oldRPMText, sizeof(oldRPMText));

  // LIGHT
  if (dataReceived && lightOK) snprintf(buf, sizeof(buf), "%.0f lx", lux);
  else strcpy(buf, "--");
  padRight(buf, 9, sizeof(buf));
  updateTextIfChanged(505, 445, 2, WHITE, PANEL, buf, oldLuxText, sizeof(oldLuxText));

  // TEMPERATURE
  if (dataReceived && mpuOK) snprintf(buf, sizeof(buf), "%.1f C", sensorTemp);
  else strcpy(buf, "--");
  padRight(buf, 8, sizeof(buf));
  updateTextIfChanged(650, 445, 2, WHITE, PANEL, buf, oldTempText, sizeof(oldTempText));

  // LINK STATUS (ESP32 <-> S3 UART)
  bool linkOK = dataReceived && (now - lastPacketTime < 2000);
  updateTextIfChanged(620, 20, 2, linkOK ? GREEN : RED, BG,
                      linkOK ? "LINK OK" : "NO LINK",
                      oldLinkStatus, sizeof(oldLinkStatus));

  // [NEW] PHONE STATUS (phone <-> ESP32 BLE)
  updateTextIfChanged(400, 20, 2, phoneOK ? GREEN : ORANGE, BG,
                      phoneOK ? "PHONE OK" : "NO PHONE",
                      oldPhoneStatus, sizeof(oldPhoneStatus));

  // GPS STATUS
  updateTextIfChanged(535, 20, 2, gpsFix ? GREEN : ORANGE, BG,
                      gpsFix ? "GPS FIX" : "GPS OFF",
                      oldGPSStatus, sizeof(oldGPSStatus));
}

// SETUP

void setup() {
  Serial.begin(115200);

  pinMode(DISP, OUTPUT);
  digitalWrite(DISP, DISP_LEVEL);

  if (!gfx->begin()) {
    Serial.println("Display initialization failed");
    while (true) delay(1000);
  }

  LinkSerial.begin(115200, SERIAL_8N1, LINK_RX, LINK_TX);

  randomSeed(analogRead(0));

  demoSpeed = 35;
  demoSpeedTarget = 55;
  displaySpeed = 35;
  lastSpeedTargetTime = millis();
  lastSpeedStepTime = millis();

  drawStaticDashboard();

  previousSpeed = 0;
  previousBattery = 0;
  previousRange = 0;
  firstGaugeDraw = false;

  backlightOn();
  Serial.println("MotoSync dashboard ready");
}

// MAIN LOOP

void loop() {
  receiveSensorData();
  updateDemoSpeed();
  updateDemoValues();

  static unsigned long lastUpdate = 0;
  if (millis() - lastUpdate >= 200) {
    lastUpdate = millis();
    updateDashboardValues();
  }
}