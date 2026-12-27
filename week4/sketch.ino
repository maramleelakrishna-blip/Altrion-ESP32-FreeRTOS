#include <Arduino.h>
#include <Wire.h>
#include <FS.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <esp_arduino_version.h>
#include <esp_task_wdt.h>
#include <esp_system.h>
#include <esp_random.h>
#include <atomic>
// Hardware configuration
#define LED_PIN 2
#define BUTTON_PIN 4
#define MPU_ADDR 0x68
// LittleFS configuration
#define LOG_FILE "/sensor_log.csv"
#define BACKUP_FILE "/sensor_log_old.csv"
#define MAX_LOG_SIZE 4096
#define WDT_TIMEOUT_MS 10000
// Wi-Fi configuration
const char* WIFI_SSID = "Wokwi-GUEST";
const char* WIFI_PASSWORD = "";
// MQTT configuration
const char* MQTT_BROKER = "broker.hivemq.com";
const int MQTT_PORT = 1883;
const char* MQTT_TOPIC =
  "altrion/leelakrishna/esp32/sensor";
WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);
// FreeRTOS handles
SemaphoreHandle_t serialMutex;
SemaphoreHandle_t buttonSemaphore;
QueueHandle_t sensorQueue;
QueueHandle_t storageQueue;
QueueHandle_t mqttQueue;
// Week 4 reliability statistics (shared across tasks)
TaskHandle_t taskHandles[6] = {};
const char* taskNames[] = {"Sensor", "Heartbeat", "Reporter", "Button", "Logger", "MQTT"};
const unsigned stackSizes[] = {4096, 2048, 3072, 3072, 4096, 8192};
std::atomic<uint32_t> samples{0}, sensorErrors{0}, reportDrops{0}, storageDrops{0}, mqttDrops{0};
std::atomic<uint32_t> logged{0}, storageErrors{0}, published{0}, publishFailures{0}, rotations{0};
std::atomic<uint32_t> wifiReconnects{0}, mqttReconnects{0}, wifiRetries{0}, mqttFailures{0};
std::atomic<bool> wifiOnline{false}, mqttOnline{false};
bool ready = false;
unsigned long soakStart = 0;
// Sensor data structure
struct SensorData {
  float ax;
  float ay;
  float az;
  unsigned long timestamp;
};
// Thread-safe Serial logging
void logMessage(const char *message) {
  xSemaphoreTake(serialMutex, portMAX_DELAY);
  Serial.println(message);
  xSemaphoreGive(serialMutex);
}
// Task timing
void logTiming(const char *name,
               unsigned long &previous) {
  unsigned long now = millis();
  if (previous && now / 10000 == previous / 10000) { previous = now; return; }
  xSemaphoreTake(serialMutex, portMAX_DELAY);
  Serial.printf(
    "[%lu ms] %s | Period: %lu ms\n",
    now,
    name,
    previous ? now - previous : 0
  );
  xSemaphoreGive(serialMutex);
  previous = now;
}
// ========================================
// TASK 1: MPU6050 SENSOR
// ========================================
void sensorTask(void *parameter) {
esp_err_t wdtResult = esp_task_wdt_add(NULL);
if (wdtResult == ESP_OK)
{
    logMessage("[WDT] Sensor task registered");
}
else
{
    logMessage("[WDT] Sensor task registration failed");
}
  TickType_t lastWake = xTaskGetTickCount();
  unsigned long previous = 0;
  while (true) {
    Wire.beginTransmission(MPU_ADDR);
    Wire.write(0x3B);
    uint8_t status = Wire.endTransmission(false);
    if (status == 0) {
      size_t received = Wire.requestFrom(
        (uint8_t)MPU_ADDR,
        (size_t)6
      );
      if (received == 6 && Wire.available() >= 6) {
        uint8_t raw[6];
        for (int i = 0; i < 6; i++) {
          raw[i] = Wire.read();
        }
        int16_t ax = (raw[0] << 8) | raw[1];
        int16_t ay = (raw[2] << 8) | raw[3];
        int16_t az = (raw[4] << 8) | raw[5];
        SensorData data;
        data.ax = ax / 16384.0;
        data.ay = ay / 16384.0;
        data.az = az / 16384.0;
        data.timestamp = millis();
        ++samples;
        // Send readings to reporter
        if (xQueueSend(sensorQueue, &data, 0)
            != pdPASS) {
          ++reportDrops;
          logMessage("[Queue] Reporter queue full");
        }
        // Send readings to LittleFS logger
        if (xQueueSend(storageQueue, &data, 0)
            != pdPASS) {
          ++storageDrops;
          logMessage("[LittleFS] Storage queue full");
        }
        // Send readings to MQTT buffer
        if (xQueueSend(mqttQueue, &data, 0)
            != pdPASS) {
          ++mqttDrops;
          if (mqttDrops.load() % 20 == 1) logMessage("[MQTT] Buffer full - reading dropped");
        }
      } else {
        ++sensorErrors;
        xSemaphoreTake(serialMutex, portMAX_DELAY);
        Serial.printf(
          "[I2C] Expected 6 bytes, received %u\n",
          (unsigned int)received
        );
        xSemaphoreGive(serialMutex);
      }
    } else {
      ++sensorErrors;
      xSemaphoreTake(serialMutex, portMAX_DELAY);
      Serial.printf(
        "[I2C] Sensor communication failed: %u\n",
        status
      );
      xSemaphoreGive(serialMutex);
    }
    logTiming("Sensor Task", previous);
    if (wdtResult == ESP_OK) esp_task_wdt_reset();
    vTaskDelayUntil(
      &lastWake,
      pdMS_TO_TICKS(500)
    );
  }
}
// ========================================
// TASK 2: LED HEARTBEAT
// ========================================
void heartbeatTask(void *parameter) {
  TickType_t lastWake = xTaskGetTickCount();
  unsigned long previous = 0;
  while (true) {
    digitalWrite(
      LED_PIN,
      !digitalRead(LED_PIN)
    );
    logTiming("Heartbeat Task", previous);
    vTaskDelayUntil(
      &lastWake,
      pdMS_TO_TICKS(1000)
    );
  }
}
// ========================================
// TASK 3: SERIAL REPORTING
// ========================================
void reportTask(void *parameter) {
  SensorData data;
  while (true) {
    if (xQueueReceive(sensorQueue, &data,
                      portMAX_DELAY) == pdPASS) {
      xSemaphoreTake(serialMutex, portMAX_DELAY);
      if (data.timestamp % 10000 < 500) Serial.printf(
        "[%lu ms] Queue received: "
        "X=%.2f Y=%.2f Z=%.2f g\n",
        data.timestamp,
        data.ax,
        data.ay,
        data.az
      );
      xSemaphoreGive(serialMutex);
    }
  }
}
// ========================================
// BUTTON INTERRUPT SERVICE ROUTINE
// ========================================
void IRAM_ATTR buttonISR() {
  BaseType_t higherPriorityTaskWoken = pdFALSE;
  xSemaphoreGiveFromISR(
    buttonSemaphore,
    &higherPriorityTaskWoken
  );
  if (higherPriorityTaskWoken == pdTRUE) {
    portYIELD_FROM_ISR();
  }
}
// ========================================
// TASK 4: BUTTON HANDLING
// ========================================
void buttonTask(void *parameter) {
  unsigned long pressCount = 0;
  while (true) {
    if (xSemaphoreTake(buttonSemaphore,
                       portMAX_DELAY) == pdTRUE) {
      pressCount++;
      xSemaphoreTake(serialMutex, portMAX_DELAY);
      Serial.printf(
        "[%lu ms] Button interrupt! Count: %lu\n",
        millis(),
        pressCount
      );
      xSemaphoreGive(serialMutex);
      // Software debounce
      vTaskDelay(pdMS_TO_TICKS(200));
      // Discard pending bounce event
      xSemaphoreTake(buttonSemaphore, 0);
    }
  }
}
// ========================================
// TASK 5: LITTLEFS STORAGE
// ========================================
void loggerTask(void *parameter) {
  SensorData data;
  logMessage("[LittleFS] Logger task started");
  while (true) {
    if (xQueueReceive(storageQueue, &data,
                      portMAX_DELAY) != pdPASS) {
      continue;
    }
    size_t fileSize = 0;
    // Check existing file size
    if (LittleFS.exists(LOG_FILE)) {
      File existing = LittleFS.open(LOG_FILE, "r");
      if (existing) {
        fileSize = existing.size();
        existing.close();
      }
    }
    // Rotate file at 4 KB
    if (fileSize >= MAX_LOG_SIZE) {
      if (LittleFS.exists(BACKUP_FILE)) {
        if (!LittleFS.remove(BACKUP_FILE)) {
          ++storageErrors;
          logMessage("[LittleFS] Backup removal failed");
          continue;
        }
      }
      if (LittleFS.rename(LOG_FILE, BACKUP_FILE)) {
        ++rotations;
        logMessage("[LittleFS] Log rotated");
      } else {
        ++storageErrors;
          logMessage("[LittleFS] Rotation failed");
        continue;
      }
    }
    // Open file in append mode
    File file = LittleFS.open(LOG_FILE, "a");
    if (!file) {
      ++storageErrors;
          logMessage("[LittleFS] File open failed");
      continue;
    }
    // Add CSV header
    if (file.size() == 0) {
      file.println("Timestamp_ms,AX,AY,AZ");
    }
    // Save timestamped sensor readings
    size_t written = file.printf(
      "%lu,%.2f,%.2f,%.2f\n",
      data.timestamp,
      data.ax,
      data.ay,
      data.az
    );
    file.flush();
    size_t currentSize = file.size();
    file.close();
    xSemaphoreTake(serialMutex, portMAX_DELAY);
    if (written > 0) {
      ++logged;
      if (data.timestamp % 10000 < 500) Serial.printf(
        "[LittleFS] Saved at %lu ms | File size: %u bytes\n",
        data.timestamp,
        (unsigned int)currentSize
      );
    } else {
      ++storageErrors;
      Serial.println("[LittleFS] Write failed");
    }
    xSemaphoreGive(serialMutex);
  }
}
// ========================================
// TASK 6: WI-FI AND MQTT CONNECTIVITY
// ========================================
void mqttTask(void *parameter) {
  SensorData data;
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD, 6);
  mqttClient.setServer(MQTT_BROKER, MQTT_PORT);
  mqttClient.setSocketTimeout(3);
  mqttClient.setKeepAlive(30);
  char clientId[48];
  snprintf(clientId, sizeof(clientId), "Altrion-Leela-%08lX-%08lX",
    (unsigned long)ESP.getEfuseMac(), (unsigned long)esp_random());
  unsigned long lastWiFiRetry = millis();
  unsigned long lastMQTTRetry = millis() - 5000UL;
  bool wifiEver = false, mqttEver = false;
  logMessage("[MQTT] Network task started");
  while (true) {
    if (WiFi.status() != WL_CONNECTED) {
      if (wifiOnline.exchange(false)) logMessage("[WiFi] Connection lost");
      mqttOnline = false;
      if (mqttClient.connected()) mqttClient.disconnect();
      if (millis() - lastWiFiRetry >= 10000UL) {
        ++wifiRetries;
        xSemaphoreTake(serialMutex, portMAX_DELAY);
        Serial.printf("[WiFi] Retry, status=%d\n", (int)WiFi.status());
        xSemaphoreGive(serialMutex);
        WiFi.reconnect();
        lastWiFiRetry = millis();
      }
      vTaskDelay(pdMS_TO_TICKS(500));
      continue;
    }
    if (!wifiOnline.exchange(true)) {
      if (wifiEver) ++wifiReconnects;
      wifiEver = true;
      xSemaphoreTake(serialMutex, portMAX_DELAY);
      Serial.printf("[WiFi] Connected, IP=%s\n", WiFi.localIP().toString().c_str());
      xSemaphoreGive(serialMutex);
      lastMQTTRetry = millis() - 5000UL;
    }
    if (!mqttClient.connected()) {
      mqttOnline = false;
      if (millis() - lastMQTTRetry >= 5000UL) {
        logMessage("[MQTT] Connecting to broker...");
        if (mqttClient.connect(clientId)) {
          if (mqttEver) ++mqttReconnects;
          mqttEver = true;
          mqttOnline = true;
          logMessage("[MQTT] Broker connected");
        } else {
          ++mqttFailures;
          xSemaphoreTake(serialMutex, portMAX_DELAY);
          Serial.printf("[MQTT] Connection failed: state=%d\n", mqttClient.state());
          xSemaphoreGive(serialMutex);
          wifiClient.stop();
        }
        lastMQTTRetry = millis();
      }
      vTaskDelay(pdMS_TO_TICKS(500));
      continue;
    }
    if (!mqttClient.loop()) {
      mqttOnline = false;
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }
    // Keep the oldest reading until the QoS 0 publish call succeeds.
    if (xQueuePeek(mqttQueue, &data, 0) == pdPASS) {
      char payload[160];
      snprintf(payload, sizeof(payload),
        "{\"timestamp\":%lu,\"ax\":%.2f,\"ay\":%.2f,\"az\":%.2f}",
        data.timestamp, data.ax, data.ay, data.az);
      if (mqttClient.publish(MQTT_TOPIC, payload)) {
        xQueueReceive(mqttQueue, &data, 0);
        ++published;
        if (data.timestamp % 10000 < 500) {
          xSemaphoreTake(serialMutex, portMAX_DELAY);
          Serial.printf("[MQTT] Published: %s | Pending=%u\n", payload,
            (unsigned)uxQueueMessagesWaiting(mqttQueue));
          xSemaphoreGive(serialMutex);
        }
      } else {
        ++publishFailures;
        mqttOnline = false;
        logMessage("[MQTT] Publish failed - data retained");
        mqttClient.disconnect();
        wifiClient.stop();
        lastMQTTRetry = millis();
      }
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}
void initializeWatchdog()
{
    esp_task_wdt_config_t config = {};
    config.timeout_ms = WDT_TIMEOUT_MS;
    config.idle_core_mask = 0;
    config.trigger_panic = true;
    esp_err_t result = esp_task_wdt_init(&config);
    if (result == ESP_ERR_INVALID_STATE)
    {
        result = esp_task_wdt_reconfigure(&config);
    }
    if (result == ESP_OK)
    {
        Serial.println("[WDT] Watchdog configured successfully");
        Serial.println("[WDT] Timeout: 10000 ms");
    }
    else
    {
        Serial.printf("[WDT] Configuration failed: %s\n",
                      esp_err_to_name(result));
    }
}
// ========================================
// SYSTEM INITIALIZATION
// ========================================
void setup() {
  Serial.begin(115200);
  Serial.printf("Arduino ESP32 Core: %d.%d.%d\n",
              ESP_ARDUINO_VERSION_MAJOR,
              ESP_ARDUINO_VERSION_MINOR,
              ESP_ARDUINO_VERSION_PATCH);
              Serial.printf("[BOOT] Reset reason: %d\n",
              (int)esp_reset_reason());
initializeWatchdog();
  delay(100);
  Serial.println("================================");
Serial.println("Altrion FreeRTOS Sensor Hub");
Serial.println("Week 4 - Reliability and Demo");
Serial.println("================================");
  // Configure hardware pins
  pinMode(LED_PIN, OUTPUT);
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  // Initialize LittleFS for Wokwi
  if (!LittleFS.begin(true, "/littlefs", 10, "vfs")) {
    Serial.println("[LittleFS] Mount failed");
    return;
  }
  Serial.println("[LittleFS] Mounted successfully");
  Serial.printf(
    "Total storage: %u bytes\n",
    (unsigned int)LittleFS.totalBytes()
  );
  Serial.printf(
    "Used storage: %u bytes\n",
    (unsigned int)LittleFS.usedBytes()
  );
  // Initialize I2C
  Wire.begin(21, 22);
  Wire.setClock(100000);
  // Detect MPU6050
  Wire.beginTransmission(MPU_ADDR);
  uint8_t i2cStatus = Wire.endTransmission();
  if (i2cStatus == 0) {
    Serial.println("[I2C] MPU6050 detected");
  } else {
    Serial.printf(
      "[I2C] MPU6050 detection failed: %u\n",
      i2cStatus
    );
  }
  // Wake up MPU6050
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x6B);
  Wire.write(0x00);
  uint8_t wakeStatus = Wire.endTransmission();
  Serial.printf(
    "[I2C] MPU6050 wake status: %u\n",
    wakeStatus
  );
  // Create mutex and semaphore
  serialMutex = xSemaphoreCreateMutex();
  buttonSemaphore = xSemaphoreCreateBinary();
  // Create reporter queue
  sensorQueue = xQueueCreate(
    10,
    sizeof(SensorData)
  );
  // Create LittleFS storage queue
  storageQueue = xQueueCreate(
    20,
    sizeof(SensorData)
  );
  // Create MQTT offline buffering queue
  mqttQueue = xQueueCreate(
    120,
    sizeof(SensorData)
  );
  // Validate FreeRTOS resources
  if (!serialMutex ||
      !buttonSemaphore ||
      !sensorQueue ||
      !storageQueue ||
      !mqttQueue) {
    Serial.println("FreeRTOS resource creation failed");
    return;
  }
  soakStart = millis();
  // Create Task 1: Sensor
  if (xTaskCreate(
        sensorTask,
        "Sensor",
        4096,
        NULL,
        3,
        &taskHandles[0]
      ) != pdPASS) {
    logMessage("Sensor task creation failed");
    return;
  }
  // Create Task 2: Heartbeat
  if (xTaskCreate(
        heartbeatTask,
        "Heartbeat",
        2048,
        NULL,
        2,
        &taskHandles[1]
      ) != pdPASS) {
    logMessage("Heartbeat task creation failed");
    return;
  }
  // Create Task 3: Reporter
  if (xTaskCreate(
        reportTask,
        "Reporter",
        3072,
        NULL,
        1,
        &taskHandles[2]
      ) != pdPASS) {
    logMessage("Reporter task creation failed");
    return;
  }
  // Create Task 4: Button
  if (xTaskCreate(
        buttonTask,
        "Button",
        3072,
        NULL,
        4,
        &taskHandles[3]
      ) != pdPASS) {
    logMessage("Button task creation failed");
    return;
  }
  // Create Task 5: LittleFS Logger
  if (xTaskCreate(
        loggerTask,
        "Logger",
        4096,
        NULL,
        1,
        &taskHandles[4]
      ) != pdPASS) {
    logMessage("Logger task creation failed");
    return;
  }
  // Create Task 6: MQTT Network
  if (xTaskCreate(
        mqttTask,
        "MQTT",
        8192,
        NULL,
        1,
        &taskHandles[5]
      ) != pdPASS) {
    logMessage("MQTT task creation failed");
    return;
  }
  // Enable button interrupt
  attachInterrupt(
    digitalPinToInterrupt(BUTTON_PIN),
    buttonISR,
    FALLING
  );
  logMessage("All six tasks started successfully");
  logMessage("Button interrupt enabled");
  ready = true;
  logMessage("[SOAK] Reliability monitor enabled - 3600000 ms");
}
// ========================================
// MAIN LOOP
// ========================================
void printHealth(bool finalReport) {
  xSemaphoreTake(serialMutex, portMAX_DELAY);
  Serial.println(finalReport ? "\n===== ONE HOUR SOAK SUMMARY =====" : "\n===== MEMORY HEALTH REPORT =====");
  Serial.printf("Elapsed ms: %lu\n", millis() - soakStart);
  Serial.printf("Free heap: %u | Minimum free heap: %u bytes\n",
    (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap());
  for (int i = 0; i < 6; ++i) {
    if (!taskHandles[i]) continue;
    unsigned margin = (unsigned)uxTaskGetStackHighWaterMark(taskHandles[i]);
    Serial.printf("%s: allocated=%u, minimum unused=%u bytes (%s)\n",
      taskNames[i], stackSizes[i], margin, margin < 512 ? "LOW MARGIN" : "observed margin OK");
  }
  Serial.printf("Samples=%lu Sensor errors=%lu\n",
    (unsigned long)samples.load(), (unsigned long)sensorErrors.load());
  Serial.printf("Queue drops: reporter=%lu storage=%lu MQTT=%lu\n",
    (unsigned long)reportDrops.load(), (unsigned long)storageDrops.load(), (unsigned long)mqttDrops.load());
  Serial.printf("Logged=%lu Storage errors=%lu Rotations=%lu\n",
    (unsigned long)logged.load(), (unsigned long)storageErrors.load(), (unsigned long)rotations.load());
  Serial.printf("MQTT publish successes (QoS0)=%lu Publish failures=%lu\n",
    (unsigned long)published.load(), (unsigned long)publishFailures.load());
  Serial.printf("Reconnects: WiFi=%lu MQTT=%lu | WiFi retries=%lu MQTT connect failures=%lu\n",
    (unsigned long)wifiReconnects.load(), (unsigned long)mqttReconnects.load(),
    (unsigned long)wifiRetries.load(), (unsigned long)mqttFailures.load());
  Serial.printf("Network: WiFi=%s MQTT=%s\n", wifiOnline.load() ? "UP" : "DOWN", mqttOnline.load() ? "UP" : "DOWN");
  Serial.printf("Pending queues: reporter=%u storage=%u MQTT=%u\n",
    (unsigned)uxQueueMessagesWaiting(sensorQueue), (unsigned)uxQueueMessagesWaiting(storageQueue), (unsigned)uxQueueMessagesWaiting(mqttQueue));
  Serial.println("================================");
  xSemaphoreGive(serialMutex);
}
void loop() {
  static unsigned long lastReport = 0;
  static bool finalPrinted = false;
  if (ready) {
    unsigned long elapsed = millis() - soakStart;
    if (!finalPrinted && elapsed >= 3600000UL) {
      finalPrinted = true;
      printHealth(true);
      lastReport = elapsed;
    } else if (elapsed - lastReport >= 10000UL && (lastReport == 0 || elapsed - lastReport >= 60000UL)) {
      lastReport = elapsed;
      printHealth(false);
    }
  }
  delay(1000);
}
