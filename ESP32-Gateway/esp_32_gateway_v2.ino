#include <WiFi.h>
#include <esp_now.h>
#include <FirebaseESP32.h>

// --- CONFIGURATION ---
#define WIFI_SSID "S20 FE ของ Srisuwan"
#define WIFI_PASSWORD "dstr0105"
#define FIREBASE_HOST "esp32-iot-69d25-default-rtdb.asia-southeast1.firebasedatabase.app"
#define FIREBASE_AUTH "9M3Woh5CYICniY9h9IgJhJvleL5b0YY0D7FkUUVv"

// REPLACE WITH THE MAC ADDRESS OF YOUR *SENSOR NODE*
uint8_t sensorNodeMAC[] = {0x28, 0x56, 0x2F, 0x49, 0xA4, 0x80}; 

// --- DATA STRUCTURES ---
typedef struct struct_message {
  float temp; float hum; int light; bool focus; 
  float sum_temp; float sum_hum; long sum_light; int sum_focus; int counter;
} struct_message;

typedef struct command_message { 
  char cmd[10];
  int duration;
} command_message;

// Buffers for incoming data
struct_message incomingReadings;
struct_message bufferReadings; // Safe copy for the loop
command_message outgoingCommand;

// Flags for the main loop
volatile bool newDataReceived = false;

FirebaseData firebaseData;
FirebaseConfig config;
FirebaseAuth auth;

String lastCommand = "NONE";
bool lastRelaxStatus = false;

// --- CALLBACK: KEEP IT FAST! ---
void OnDataRecv(const esp_now_recv_info_t * info, const uint8_t *incomingData, int len) {
  // Just copy data and set a flag. Don't talk to Firebase here!
  memcpy(&incomingReadings, incomingData, sizeof(incomingReadings));
  bufferReadings = incomingReadings; // Copy to buffer
  newDataReceived = true; // Tell loop we have work to do
}

void setup() {
  Serial.begin(115200);
  Serial.println("\n\n--- GATEWAY STABLE START ---");

  // 1. WiFi
  WiFi.mode(WIFI_AP_STA); 
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500); Serial.print(".");
  }
  Serial.println("\nWiFi Connected!");

  // 2. ESP-NOW
  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW Init Failed"); return;
  }
  esp_now_register_recv_cb(OnDataRecv);

  // 3. Register Peer
  esp_now_peer_info_t peerInfo;
  memset(&peerInfo, 0, sizeof(peerInfo));
  memcpy(peerInfo.peer_addr, sensorNodeMAC, 6);
  peerInfo.channel = 0;  
  peerInfo.encrypt = false;
  peerInfo.ifidx = WIFI_IF_AP; // The Critical Fix

  if (esp_now_add_peer(&peerInfo) != ESP_OK){
    Serial.println("Failed to add peer");
  } else {
    Serial.println("Sensor Peer Added.");
  }

  // 4. Firebase
  config.host = FIREBASE_HOST;
  config.signer.tokens.legacy_token = FIREBASE_AUTH;
  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);
  Serial.println("Ready.");
}

void loop() {
  // --- PART A: HANDLE INCOMING SENSOR DATA ---
  if (newDataReceived) {
    newDataReceived = false; // Reset flag
    
    Serial.println("\n>>> Processing Data Packet...");
    Serial.print("    Temp: "); Serial.println(bufferReadings.temp);

    // 1. Unfreeze Webpage
    if (Firebase.getString(firebaseData, "/session_data/command")) {
      if(firebaseData.stringData() == "START") {
        if (Firebase.setString(firebaseData, "/session_data/status", "RUNNING")) {
          Serial.println("    [FIREBASE] Status -> RUNNING (Success)");
        } else {
          Serial.print("    [FIREBASE ERROR] "); Serial.println(firebaseData.errorReason());
        }
      }
    }

    // 2. Upload Sensor Data
    Firebase.setFloat(firebaseData, "/session_data/sensors/temp", bufferReadings.temp);
    Firebase.setFloat(firebaseData, "/session_data/sensors/humidity", bufferReadings.hum);
    Firebase.setInt(firebaseData, "/session_data/sensors/light", bufferReadings.light);
    Firebase.setString(firebaseData, "/session_data/focus_status", bufferReadings.focus ? "ON" : "OFF");

    // 3. Upload Averages
    Firebase.setFloat(firebaseData, "/session_data/average/sum_temp", bufferReadings.sum_temp);
    Firebase.setFloat(firebaseData, "/session_data/average/sum_humidity", bufferReadings.sum_hum);
    Firebase.setInt(firebaseData, "/session_data/average/sum_light", bufferReadings.sum_light);
    Firebase.setInt(firebaseData, "/session_data/average/counter", bufferReadings.counter);
    Firebase.setFloat(firebaseData, "/session_data/average/sum_focus", bufferReadings.sum_focus);
  }

  // --- PART B: HANDLE COMMANDS FROM WEBPAGE ---
  // We use a non-blocking timer so we don't slow down the loop
  static unsigned long lastCmdCheck = 0;
  
  if (millis() - lastCmdCheck > 2000) { // Check every 2 seconds
    if (Firebase.getString(firebaseData, "/session_data/command")) {
      String currentCmd = firebaseData.stringData();
      
      if (currentCmd != lastCommand && currentCmd != "NONE") {
        lastCommand = currentCmd;
        Serial.print("CMD from Web: "); Serial.println(currentCmd);

        strcpy(outgoingCommand.cmd, currentCmd.c_str());
        outgoingCommand.duration = 25; // Default fallback

        // IF START, GET DURATION FROM FIREBASE
        if (currentCmd == "START") {

          Firebase.setString(firebaseData, "/session_data/status", "CALIBRATING");

          if (Firebase.getInt(firebaseData, "/session_data/timer_duration")) {
              outgoingCommand.duration = firebaseData.intData();
              Serial.print("Duration set to: "); Serial.println(outgoingCommand.duration);
          }
        }
        else if (currentCmd == "STOP") {
          Firebase.setString(firebaseData, "/session_data/status", "IDLE");
        }
        // Send to Sensor Node        
        esp_now_send(sensorNodeMAC, (uint8_t *) &outgoingCommand, sizeof(outgoingCommand));
      }
    }

    // else if (Firebase.getBoolean(firebaseData, "/session_data/isRelax")) {
    //   Boolean currentRelax = firebaseData.stringBoolean();
    //   if (currentRelax != lastRelaxStatus && currentRelax != false) {
    //     lastRelaxStatus = currentRelax;
    //     Serial.print("Relax from Web: "); Serial.println(currentRelax);

    //     strcpy(outgoingCommand.cmd, currentRelax.c_str());
    //     outgoingCommand.duration = 25; // Default fallback
    // }


    lastCmdCheck = millis();
  }
}