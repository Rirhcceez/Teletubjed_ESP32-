#include <esp_now.h>
#include <WiFi.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <DHT.h>
#include <ESP32Servo.h>

// ==========================================
// 1. CONFIGURATION
// ==========================================
#define WIFI_SSID "S20 FE ของ Srisuwan"
#define WIFI_PASSWORD "dstr0105"

// Gateway MAC Address
uint8_t broadcastAddress[] = {0xE0, 0x8C, 0xFE, 0x5C, 0xFB, 0xF4}; 

// ==========================================
// 2. PIN DEFINITIONS
// ==========================================
#define DHTPIN 15
#define DHTTYPE DHT22   
#define FSR_PIN 34      
#define LDR_PIN 32      
#define TRIG_PIN 5
#define ECHO_PIN 18
#define SERVO_PIN 13

// ==========================================
// 3. OBJECTS & VARIABLES
// ==========================================
DHT dht(DHTPIN, DHTTYPE);
Servo myServo;
#define SCREEN_WIDTH 128 
#define SCREEN_HEIGHT 64 
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);

// State Variables
String currentStatus = "IDLE";
unsigned long calibrationEndTime = 0;
unsigned long sessionStartTime = 0; 
long baselineDist = 0;
int baselinePressure = 0;
bool focusStatus = true;
unsigned long lastSendTime = 0;

// *** FIXED: MISSING VARIABLES ***
unsigned long lastHeartbeat = 0; 
unsigned long lastAnimUpdate = 0; // For End Screen Glitch
uint8_t topLines = 0b00001111;    // For End Screen Glitch
uint8_t bottomLines = 0b00001111; // For End Screen Glitch

// Screen Switching
int currentScreen = 0; 
unsigned long lastScreenSwitch = 0;
const unsigned long SCREEN_INTERVAL = 10000; 
unsigned long SESSION_DURATION = 25 * 60 * 1000; // 25 Mins

// Averaging
float sumTemp = 0; float sumHum = 0; long sumLight = 0; 
int sumFocus = 0; int readCount = 0;

// ==========================================
// 4. DATA STRUCTURES
// ==========================================
typedef struct struct_message {
  float temp; float hum; int light; bool focus;
  float sum_temp; float sum_hum; long sum_light; int sum_focus; int counter;
} struct_message;

typedef struct command_message { 
  char cmd[10];
  int duration;
} command_message;

struct_message myData;
command_message incomingCmd;

// ==========================================
// 5. CALLBACKS
// ==========================================
void OnDataRecv(const esp_now_recv_info_t * info, const uint8_t *incomingData, int len) {
  memcpy(&incomingCmd, incomingData, sizeof(incomingCmd));
  String cmd = String(incomingCmd.cmd);
  Serial.print("\n[RADIO] Cmd: "); Serial.println(cmd);

  if (cmd == "START" && ( currentStatus == "IDLE" || currentStatus == "END_SCREEN" ) ) {
    
    myServo.write(90);

    if (incomingCmd.duration > 0) {
       SESSION_DURATION = (unsigned long)incomingCmd.duration * 60 * 1000;
       Serial.print("Duration Updated: "); Serial.print(incomingCmd.duration); Serial.println(" mins");
    }
    
    currentStatus = "CALIBRATING";
    calibrationEndTime = millis() + 10000;
    sumFocus = 0; sumTemp = 0; sumHum = 0; sumLight = 0; readCount = 0;
    currentScreen = 0; 
    Serial.println("[STATE] -> CALIBRATING");
  }
  else if (cmd == "STOP") {

    myServo.write(0); 
    Serial.println("[SERVO] Turned to 90 deg");

    // Capture duration for the end screen
    unsigned long duration = millis() - sessionStartTime;
    baselineDist = duration; // Reusing variable to pass duration to loop
    
    currentStatus = "END_SCREEN";
    calibrationEndTime = millis() + 10000; // Show end screen for 10s
    Serial.println("[STATE] -> END_SCREEN");
  }
  // else if (cmd == "isRelax") {
  //   if (incomingCmd.duration > 0) {
  //      SESSION_DURATION = (unsigned long)incomingCmd.duration * 60 * 1000;
  //      Serial.print("Duration Updated: "); Serial.print(incomingCmd.duration); Serial.println(" mins");
  //   }

  //   currentStatus = "RELAX";
  // }
}

void OnDataSent(const wifi_tx_info_t *info, esp_now_send_status_t status) {
  // Debug only
}

// ==========================================
// 6. SETUP
// ==========================================
void setup() {
  Serial.begin(115200);

  myServo.attach(SERVO_PIN);
  
  if(!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("[ERROR] OLED Failed");
  }
  display.clearDisplay(); display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1); display.setCursor(0,0);
  display.println("BOOTING..."); display.display();

  pinMode(FSR_PIN, INPUT);
  pinMode(LDR_PIN, INPUT);
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);

  myServo.attach(SERVO_PIN);
  myServo.write(0); // Reset to starting position

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) delay(500);

  if (esp_now_init() != ESP_OK) return;
  esp_now_register_recv_cb(OnDataRecv);
  esp_now_register_send_cb(OnDataSent);

  esp_now_peer_info_t peerInfo;
  memset(&peerInfo, 0, sizeof(peerInfo));
  memcpy(peerInfo.peer_addr, broadcastAddress, 6);
  peerInfo.channel = 0; peerInfo.encrypt = false;
  esp_now_add_peer(&peerInfo);
  
  dht.begin();
  display.clearDisplay(); display.setCursor(0,0);
  display.println("READY."); display.display();
}

// ==========================================
// 7. LOOP
// ==========================================
void loop() {
  if (currentStatus == "CALIBRATING") {
    handleCalibration();
  } 
  else if (currentStatus == "RUNNING") {
    handleRunning();
  }
  else if (currentStatus == "END_SCREEN") {
    showEndScreen(baselineDist); // Pass the duration we saved
    
    // Go to IDLE after 10 seconds
    if (millis() > calibrationEndTime) {
      currentStatus = "IDLE";
      display.clearDisplay(); display.display();
    }
  }
  else {
    // IDLE
    if (millis() - lastHeartbeat > 5000) {
      Serial.println("[IDLE] Waiting...");
      lastHeartbeat = millis();
    }
  }
}

// ==========================================
// 8. DISPLAY LOGIC
// ==========================================

void showEndScreen(unsigned long durationMs) {
  // Update Animation (Random lines) every 500ms
  if (millis() - lastAnimUpdate > 500) {
    int randomBitTop = random(0, 4);
    int randomBitBot = random(0, 4);
    topLines ^= (1 << randomBitTop);
    bottomLines ^= (1 << randomBitBot);
    lastAnimUpdate = millis();
  }

  display.clearDisplay();

  // --- 1. DRAW ANIMATED LINES (MOVED TO EDGES) ---
  int startX = 4; int lineWidth = 24; int gap = 8;
  for (int i = 0; i < 4; i++) {
    int x = startX + (i * (lineWidth + gap));
    
    // Top Lines at y=2
    if (bitRead(topLines, i)) display.fillRect(x, 2, lineWidth, 4, SSD1306_WHITE);
    
    // Bottom Lines moved down to y=58
    if (bitRead(bottomLines, i)) display.fillRect(x, 58, lineWidth, 4, SSD1306_WHITE);
  }

  // --- 2. DRAW "END SESSION" ---
  // Moved up to y=20 to center it better
  display.setTextSize(1);
  display.setCursor(31, 20); 
  display.print("END SESSION"); 

  // --- 3. DRAW DURATION TEXT ---
  // Moved to y=40 (Between End Session and Bottom Lines)
  unsigned long seconds = (durationMs / 1000) % 60;
  unsigned long minutes = (durationMs / 1000) / 60;
  String timeStr = "Time: " + String(minutes) + ":" + (seconds < 10 ? "0" : "") + String(seconds) + " min";
  
  display.setTextSize(1);
  display.setCursor((128 - (timeStr.length() * 6)) / 2, 40); 
  display.print(timeStr);
  
  display.display();
}

void handleCalibration() {
  display.clearDisplay();
  display.setTextSize(1); display.setCursor(31, 15); display.print("CALIBRATING"); 
  display.setCursor(13, 30); display.setTextSize(1); display.print("Please Stay Still");

  unsigned long startTime = calibrationEndTime - 10000;
  unsigned long elapsed = millis() - startTime;
  int dotsToDraw = (elapsed / 1000) + 1;
  if (dotsToDraw > 10) dotsToDraw = 10;

  int startX = 6; int startY = 48; int dotWidth = 8; int gap = 4;
  for (int i = 0; i < dotsToDraw; i++) {
    display.fillRect(startX + (i * (dotWidth + gap)), startY, dotWidth, 12, SSD1306_WHITE);
  }
  display.display();

  if (millis() > calibrationEndTime) {
    long totalP = 0;
    for(int i=0; i<5; i++) { totalP += analogRead(FSR_PIN); delay(20); }
    baselinePressure = totalP / 5;
    baselineDist = getDistance();
    sessionStartTime = millis()+1000; 
    currentStatus = "RUNNING"; 
  }
}

void showScreenSensors(float t, float h, int light, bool focus) {
  display.clearDisplay(); 
  display.drawLine(40, 0, 40, 63, SSD1306_WHITE); 
  display.drawLine(80, 0, 80, 63, SSD1306_WHITE); 
  display.drawLine(0, 32, 40, 32, SSD1306_WHITE); 

  // Temp & Hum
  display.setCursor(2, 0); display.setTextSize(1); display.print("Temp");
  display.setCursor(2, 14); display.setTextSize(2); display.print((int)t); display.setTextSize(1); display.print("C");
  display.setCursor(2, 35); display.setTextSize(1); display.print("Humid");
  display.setCursor(2, 49); display.setTextSize(2); display.print((int)h); display.setTextSize(1); display.print("%");

  // Light Bar
  display.setCursor(44, 0); display.setTextSize(1); display.print("Light");
  
  // *** FIXED MAPPING FOR 0-100% ***
  // Map input (0-100) to Bar Height (0-40 pixels)
  int barHeight = map(light, 0, 100, 0, 40);
  
  if (barHeight > 40) barHeight = 40;
  display.drawRect(53, 14, 14, 42, SSD1306_WHITE);
  
  if (barHeight > 0) {
    display.fillRect(55, 55 - barHeight, 10, barHeight, SSD1306_WHITE);
  }

  // Focus
  display.setCursor(85, 0); display.setTextSize(1); display.print("Focus");
  if (focus) {
    display.setCursor(86, 25); display.setTextSize(3); display.print("ON");
  } else {
    display.setCursor(85, 28); display.setTextSize(2); display.print("OFF");
  }
  display.display();
}

void showScreenTimer(bool focus) {
  display.clearDisplay();
  unsigned long elapsed = millis() - sessionStartTime;
  long remaining = SESSION_DURATION - elapsed;
  if (remaining < 0) remaining = 0;

  int seconds = (remaining / 1000) % 60;
  int minutes = (remaining / 1000) / 60;

  display.drawLine(80, 0, 80, 63, SSD1306_WHITE); 
  display.setCursor(0, 0); display.setTextSize(1); display.print("Timer");
  display.setCursor(2, 20); display.setTextSize(2);
  if (minutes < 10) display.print("0"); display.print(minutes); display.print(":");
  if (seconds < 10) display.print("0"); display.print(seconds);

  display.drawRect(2, 50, 74, 10, SSD1306_WHITE); 
  long fillWidth = map(elapsed, 0, SESSION_DURATION, 0, 70);
  if (fillWidth > 70) fillWidth = 70;
  if (fillWidth > 0) display.fillRect(4, 52, fillWidth, 6, SSD1306_WHITE); 

  display.setCursor(85, 0); display.setTextSize(1); display.print("Focus");
  if (focus) {
    display.setCursor(86, 25); display.setTextSize(3); display.print("ON");
  } else {
    display.setCursor(85, 28); display.setTextSize(2); display.print("OFF");
  }
  display.display();
}

void handleRunning() {
  // 1. Read Sensors
  float h = dht.readHumidity();
  float t = dht.readTemperature();
  
  // --- LDR INVERSION LOGIC ---
  int rawLight = analogRead(LDR_PIN); // Read 0-4095
  // Map 0 (Darkest/Brightest) to 100-0. 
  // If your sensor is "Opposite", usually 4095 is Dark and 0 is Bright.
  // This line flips it: 0 becomes 100%, 4095 becomes 0%.
  int light = map(rawLight, 0, 4095, 100, 0); 
  // ---------------------------

  int currentPressure = analogRead(FSR_PIN);
  long currentDist = getDistance();

  // 2. Accumulate (If valid)
  if (!isnan(h) && !isnan(t)) {
    sumTemp += t; 
    sumHum += h; 
    sumLight += light; // Accumulate percentage now
    readCount++;

    if(focusStatus) {
      sumFocus += 1;
    }
  }

  // 3. Logic
  bool pressureChanged = abs(currentPressure - baselinePressure) > 300; 
  bool distChanged = abs(currentDist - baselineDist) > 30;
  focusStatus = !(pressureChanged || distChanged);

  // 4. SCREEN SWITCHING LOGIC
  if (millis() - lastScreenSwitch > SCREEN_INTERVAL) {
    currentScreen = !currentScreen; 
    lastScreenSwitch = millis();
  }

  // 5. DRAW SCREEN
  if (currentScreen == 0) {
    showScreenSensors(t, h, light, focusStatus);
  } else {
    showScreenTimer(focusStatus);
  }

  // 6. Send to Gateway
  if (millis() - lastSendTime > 2000) {
    myData.temp = t; 
    myData.hum = h; 
    myData.light = light; // Sending Percentage (0-100)
    myData.focus = focusStatus;
    myData.sum_temp = sumTemp; 
    myData.sum_hum = sumHum;
    myData.sum_light = sumLight;    
    myData.sum_focus = sumFocus;
    myData.counter = readCount;
    esp_now_send(broadcastAddress, (uint8_t *) &myData, sizeof(myData));
    lastSendTime = millis();
  }
}

long getDistance() {
  digitalWrite(TRIG_PIN, LOW); delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH); delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);
  return pulseIn(ECHO_PIN, HIGH) * 0.034 / 2;
}