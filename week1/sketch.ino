
#include <Arduino.h>
#include <Wire.h>

#define LED_PIN 2
#define BUTTON_PIN 4
#define MPU_ADDR 0x68

SemaphoreHandle_t serialMutex;

// Print task timing
void logTiming(const char *name, unsigned long &previous) {
  unsigned long now = millis();

  xSemaphoreTake(serialMutex, portMAX_DELAY);

  Serial.printf("[%lu ms] %s | Period: %lu ms\n",
                now, name, previous ? now - previous : 0);

  xSemaphoreGive(serialMutex);

  previous = now;
}

// Task 1: Sensor reading
void sensorTask(void *parameter) {
  TickType_t lastWake = xTaskGetTickCount();
  unsigned long previous = 0;

  while (true) {
    Wire.beginTransmission(MPU_ADDR);
    Wire.write(0x3B);

    if (Wire.endTransmission(false) == 0) {
      Wire.requestFrom(MPU_ADDR, 6);

      if (Wire.available() >= 6) {
        int16_t ax = (Wire.read() << 8) | Wire.read();
        int16_t ay = (Wire.read() << 8) | Wire.read();
        int16_t az = (Wire.read() << 8) | Wire.read();

        xSemaphoreTake(serialMutex, portMAX_DELAY);

        Serial.printf("MPU6050: X=%.2f Y=%.2f Z=%.2f g\n",
                      ax / 16384.0,
                      ay / 16384.0,
                      az / 16384.0);

        xSemaphoreGive(serialMutex);
      }
    } else {
      xSemaphoreTake(serialMutex, portMAX_DELAY);
      Serial.println("MPU6050 communication error");
      xSemaphoreGive(serialMutex);
    }

    logTiming("Sensor Task", previous);

    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(500));
  }
}

// Task 2: LED heartbeat
void heartbeatTask(void *parameter) {
  TickType_t lastWake = xTaskGetTickCount();
  unsigned long previous = 0;

  while (true) {
    digitalWrite(LED_PIN, !digitalRead(LED_PIN));

    logTiming("Heartbeat Task", previous);

    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(1000));
  }
}

// Task 3: Serial reporting
void reportTask(void *parameter) {
  TickType_t lastWake = xTaskGetTickCount();
  unsigned long previous = 0;

  while (true) {
    xSemaphoreTake(serialMutex, portMAX_DELAY);

    Serial.printf("System uptime: %lu ms | Free heap: %u bytes\n",
                  millis(), ESP.getFreeHeap());

    xSemaphoreGive(serialMutex);

    logTiming("Report Task", previous);

    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(2000));
  }
}

void setup() {
  Serial.begin(115200);

  pinMode(LED_PIN, OUTPUT);
  pinMode(BUTTON_PIN, INPUT_PULLUP);

  Wire.begin(21, 22);

  // Wake up MPU6050
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x6B);
  Wire.write(0);
  Wire.endTransmission();

  serialMutex = xSemaphoreCreateMutex();

  if (serialMutex == NULL) {
    Serial.println("Mutex creation failed");
    return;
  }

  Serial.println("FreeRTOS Sensor Hub Started");

  xTaskCreate(sensorTask, "Sensor", 4096, NULL, 3, NULL);
  xTaskCreate(heartbeatTask, "Heartbeat", 2048, NULL, 2, NULL);
  xTaskCreate(reportTask, "Report", 3072, NULL, 1, NULL);
}

void loop() {
  vTaskDelay(pdMS_TO_TICKS(1000));
}
