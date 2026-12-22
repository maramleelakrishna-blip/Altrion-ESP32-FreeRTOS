
#include <Arduino.h>
#include <Wire.h>

#define LED_PIN 2
#define BUTTON_PIN 4
#define MPU_ADDR 0x68
#define USE_MUTEX 1

// FreeRTOS synchronization handles
SemaphoreHandle_t serialMutex;
QueueHandle_t sensorQueue;
SemaphoreHandle_t buttonSemaphore;

// Sensor data structure
struct SensorData {
  float ax;
  float ay;
  float az;
  unsigned long timestamp;
};

// Print task timing
void logTiming(const char *name, unsigned long &previous) {
  unsigned long now = millis();

  if (USE_MUTEX) {
    xSemaphoreTake(serialMutex, portMAX_DELAY);
  }

  Serial.printf("[%lu ms] ", now);

  vTaskDelay(pdMS_TO_TICKS(20));

  Serial.printf("%s | ", name);

  vTaskDelay(pdMS_TO_TICKS(20));

  Serial.printf("Period: %lu ms\n",
                previous ? now - previous : 0);

  if (USE_MUTEX) {
    xSemaphoreGive(serialMutex);
  }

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

        // Send sensor readings to queue
        if (xQueueSend(sensorQueue, &data, 0) != pdPASS) {
          xSemaphoreTake(serialMutex, portMAX_DELAY);

          Serial.println("Queue full: reading dropped");

          xSemaphoreGive(serialMutex);
        }
      }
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
  SensorData receivedData;

  while (true) {
    if (xQueueReceive(sensorQueue, &receivedData,
                      portMAX_DELAY) == pdPASS) {

      xSemaphoreTake(serialMutex, portMAX_DELAY);

      Serial.printf(
        "[%lu ms] Queue received: X=%.2f Y=%.2f Z=%.2f g\n",
        receivedData.timestamp,
        receivedData.ax,
        receivedData.ay,
        receivedData.az
      );

      xSemaphoreGive(serialMutex);
    }
  }
}

// Button Interrupt Service Routine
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

// Task 4: Button event handling
void buttonTask(void *parameter) {
  unsigned long pressCount = 0;

  while (true) {
    if (xSemaphoreTake(buttonSemaphore,
                       portMAX_DELAY) == pdTRUE) {

      pressCount++;

      xSemaphoreTake(serialMutex, portMAX_DELAY);

      Serial.printf(
        "[%lu ms] Button interrupt received! Count: %lu\n",
        millis(), pressCount
      );

      xSemaphoreGive(serialMutex);

      // Basic button debounce
      vTaskDelay(pdMS_TO_TICKS(200));

      // Discard pending bounce event
      xSemaphoreTake(buttonSemaphore, 0);
    }
  }
}

// System initialization
void setup() {
  Serial.begin(115200);

  pinMode(LED_PIN, OUTPUT);
  pinMode(BUTTON_PIN, INPUT_PULLUP);

  // Initialize I2C
  Wire.begin(21, 22);

  // Wake up MPU6050
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x6B);
  Wire.write(0);
  Wire.endTransmission();

  // Create synchronization primitives
  serialMutex = xSemaphoreCreateMutex();

  sensorQueue = xQueueCreate(10, sizeof(SensorData));

  buttonSemaphore = xSemaphoreCreateBinary();

  // Check mutex creation
  if (serialMutex == NULL) {
    Serial.println("Mutex creation failed");
    return;
  }

  // Check queue creation
  if (sensorQueue == NULL) {
    Serial.println("Queue creation failed");
    return;
  }

  // Check semaphore creation
  if (buttonSemaphore == NULL) {
    Serial.println("Button semaphore creation failed");
    return;
  }

  Serial.println("================================");
  Serial.println("Altrion FreeRTOS Sensor Hub");
  Serial.println("Week 2 - Synchronization");
  Serial.println("Queue, Mutex, Semaphore and ISR");
  Serial.println("================================");

  // Create all four FreeRTOS tasks
  if (xTaskCreate(sensorTask, "Sensor", 4096,
                  NULL, 3, NULL) != pdPASS) {
    Serial.println("Sensor task creation failed");
    return;
  }

  if (xTaskCreate(heartbeatTask, "Heartbeat", 2048,
                  NULL, 2, NULL) != pdPASS) {
    Serial.println("Heartbeat task creation failed");
    return;
  }

  if (xTaskCreate(reportTask, "Report", 3072,
                  NULL, 1, NULL) != pdPASS) {
    Serial.println("Report task creation failed");
    return;
  }

  if (xTaskCreate(buttonTask, "Button", 3072,
                  NULL, 4, NULL) != pdPASS) {
    Serial.println("Button task creation failed");
    return;
  }

  // Register button interrupt
  attachInterrupt(
    digitalPinToInterrupt(BUTTON_PIN),
    buttonISR,
    FALLING
  );

  xSemaphoreTake(serialMutex, portMAX_DELAY);
  Serial.println("All four tasks started successfully");
  Serial.println("Button interrupt enabled");
  xSemaphoreGive(serialMutex);
}

void loop() {
  vTaskDelay(pdMS_TO_TICKS(1000));
}
