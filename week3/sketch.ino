
#include <Arduino.h>
#include <Wire.h>
#include <FS.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <PubSubClient.h>

// Hardware configuration
#define LED_PIN 2
#define BUTTON_PIN 4
#define MPU_ADDR 0x68

// LittleFS configuration
#define LOG_FILE "/sensor_log.csv"
#define BACKUP_FILE "/sensor_log_old.csv"
#define MAX_LOG_SIZE 4096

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

        // Send readings to reporter
        if (xQueueSend(sensorQueue, &data, 0)
            != pdPASS) {

          logMessage("[Queue] Reporter queue full");
        }

        // Send readings to LittleFS logger
        if (xQueueSend(storageQueue, &data, 0)
            != pdPASS) {

          logMessage("[LittleFS] Storage queue full");
        }

        // Send readings to MQTT buffer
        if (xQueueSend(mqttQueue, &data, 0)
            != pdPASS) {

          logMessage("[MQTT] Buffer full - reading dropped");
        }

      } else {

        xSemaphoreTake(serialMutex, portMAX_DELAY);

        Serial.printf(
          "[I2C] Expected 6 bytes, received %u\n",
          (unsigned int)received
        );

        xSemaphoreGive(serialMutex);
      }

    } else {

      xSemaphoreTake(serialMutex, portMAX_DELAY);

      Serial.printf(
        "[I2C] Sensor communication failed: %u\n",
        status
      );

      xSemaphoreGive(serialMutex);
    }

    logTiming("Sensor Task", previous);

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

      Serial.printf(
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

          logMessage("[LittleFS] Backup removal failed");
          continue;
        }
      }

      if (LittleFS.rename(LOG_FILE, BACKUP_FILE)) {

        logMessage("[LittleFS] Log rotated");

      } else {

        logMessage("[LittleFS] Rotation failed");
        continue;
      }
    }

    // Open file in append mode
    File file = LittleFS.open(LOG_FILE, "a");

    if (!file) {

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

      Serial.printf(
        "[LittleFS] Saved at %lu ms | File size: %u bytes\n",
        data.timestamp,
        (unsigned int)currentSize
      );

    } else {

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
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  mqttClient.setServer(MQTT_BROKER, MQTT_PORT);
  mqttClient.setSocketTimeout(3);
  mqttClient.setKeepAlive(30);

  unsigned long lastWiFiRetry = millis();
  unsigned long lastMQTTRetry = 0;

  bool wifiWasConnected = false;
  logMessage("[MQTT] Network task started");

  while (true) {


    // Check Wi-Fi connection
    if (WiFi.status() != WL_CONNECTED) {

      if (wifiWasConnected) {

        logMessage("[WiFi] Connection lost");

        mqttClient.disconnect();

        wifiWasConnected = false;
      }

      // Retry Wi-Fi every 10 seconds
      if (millis() - lastWiFiRetry >= 10000) {

        lastWiFiRetry = millis();

        logMessage("[WiFi] Reconnecting...");

        WiFi.reconnect();
      }

      vTaskDelay(pdMS_TO_TICKS(500));

      continue;
    }

    if (!wifiWasConnected) {

      logMessage("[WiFi] Connected successfully");

      wifiWasConnected = true;
    }

    // Check MQTT connection
    if (!mqttClient.connected()) {

      // Retry MQTT every 5 seconds
      if (millis() - lastMQTTRetry >= 5000) {

        lastMQTTRetry = millis();

        logMessage("[MQTT] Connecting to broker...");

        char clientId[40];

        snprintf(
          clientId,
          sizeof(clientId),
          "Altrion-Leela-%08lX",
          (unsigned long)ESP.getEfuseMac()
        );

        if (mqttClient.connect(clientId)) {

          logMessage("[MQTT] Broker connected");

        } else {

          xSemaphoreTake(serialMutex, portMAX_DELAY);

          Serial.printf(
            "[MQTT] Connection failed: %d\n",
            mqttClient.state()
          );

          xSemaphoreGive(serialMutex);
        }
      }

      vTaskDelay(pdMS_TO_TICKS(500));

      continue;
    }

    // Maintain MQTT connection
    mqttClient.loop();

    // Read oldest buffered reading
    // without removing it from the queue
    if (xQueuePeek(mqttQueue, &data, 0) == pdPASS) {

      char payload[160];

      // Convert sensor readings into JSON
      snprintf(
        payload,
        sizeof(payload),
        "{\"timestamp\":%lu,\"ax\":%.2f,"
        "\"ay\":%.2f,\"az\":%.2f}",
        data.timestamp,
        data.ax,
        data.ay,
        data.az
      );

      // Publish data to MQTT broker
      if (mqttClient.publish(MQTT_TOPIC, payload)) {

        // Remove reading after successful publish call
        xQueueReceive(mqttQueue, &data, 0);

        xSemaphoreTake(serialMutex, portMAX_DELAY);

        Serial.printf(
          "[MQTT] Published: %s\n",
          payload
        );

        Serial.printf(
          "[MQTT] Buffered readings: %u\n",
          (unsigned int)uxQueueMessagesWaiting(mqttQueue)
        );

        xSemaphoreGive(serialMutex);

      } else {

        logMessage("[MQTT] Publish failed - data retained");
      }
    }

    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

// ========================================
// SYSTEM INITIALIZATION
// ========================================

void setup() {

  Serial.begin(115200);

  delay(100);

  Serial.println("================================");
  Serial.println("Altrion FreeRTOS Sensor Hub");
  Serial.println("Week 3 - Storage and Connectivity");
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

  // Create Task 1: Sensor
  if (xTaskCreate(
        sensorTask,
        "Sensor",
        4096,
        NULL,
        3,
        NULL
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
        NULL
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
        NULL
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
        NULL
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
        NULL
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
        NULL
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
}

// ========================================
// MAIN LOOP
// ========================================

void loop() {

  vTaskDelay(pdMS_TO_TICKS(1000));
}
