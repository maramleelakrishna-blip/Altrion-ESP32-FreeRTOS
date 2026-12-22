
# Multitasking Sensor Hub with FreeRTOS (ESP32)

## Altrion Internship - Week 2

**Student:** Leelakrishna Maram  
**Track:** Embedded Systems - Advanced  
**Milestone:** Queues, Mutexes and Interrupts

## Objective

Implement safe inter-task communication,
shared resource protection and interrupt-driven
event handling using FreeRTOS on ESP32.

## Components

- ESP32 DevKit
- MPU6050 sensor
- Pushbutton
- LED
- 220 ohm resistor
- Wokwi Simulator

## Task Configuration

| Task | Priority | Execution |
|---|---|---|
| Sensor | 3 | 500 ms |
| Heartbeat | 2 | 1000 ms |
| Reporter | 1 | Queue driven |
| Button | 4 | Interrupt driven |

## System Architecture

```mermaid
flowchart TD
    A[MPU6050] --> B[Sensor Task]
    B --> C[FreeRTOS Queue]
    C --> D[Reporter Task]
    E[Pushbutton] --> F[GPIO Interrupt ISR]
    F --> G[Binary Semaphore]
    G --> H[Button Task]
    I[Heartbeat Task] --> J[LED]
    B --> K[Serial Mutex]
    D --> K
    H --> K
    I --> K
    K --> L[Serial Monitor]
```

## Synchronization Primitives

### Queue

A FreeRTOS queue transfers MPU6050 acceleration
readings and timestamps from the sensor task
to the reporter task.

Functions used:
- xQueueCreate()
- xQueueSend()
- xQueueReceive()

### Mutex

A mutex protects the shared Serial interface
and prevents tasks from interfering with
each other's protected messages.

Functions used:
- xSemaphoreCreateMutex()
- xSemaphoreTake()
- xSemaphoreGive()

### Binary Semaphore

A binary semaphore signals the button task
when a GPIO interrupt occurs.

Functions used:
- xSemaphoreCreateBinary()
- xSemaphoreGiveFromISR()
- xSemaphoreTake()

### Interrupt Service Routine

A falling-edge interrupt on GPIO 4 signals
the binary semaphore. The button task handles
the event and updates the press counter.

Basic software debouncing is implemented.

## Mutex Comparison Experiment

The timing log was split into multiple print
statements with short delays to demonstrate
possible message interleaving.

USE_MUTEX = 1 enables protection.
USE_MUTEX = 0 disables protection in logTiming().

Other task messages retain their mutex protection.

### With Mutex

![With Mutex](with_mutex.png)

### Without Mutex

![Without Mutex](without_mutex.png)

## Verified Queue Test Results

- Sensor period: 499-500 ms
- Heartbeat period: 1000 ms
- MPU6050 X-axis: 0.00 g
- MPU6050 Y-axis: 0.00 g
- MPU6050 Z-axis: 1.00 g
- Sensor queue communication successful

Additional test evidence is included in
timing_log.txt and simulation screenshots.

## Wokwi Simulation

https://wokwi.com/projects/484125406481401857

## Learning Outcomes

- FreeRTOS inter-task communication
- Queue-based data transfer
- Mutex-based resource protection
- Binary semaphore event signalling
- Interrupt-driven task execution
- Button debouncing
- Concurrent task synchronization

## Next Milestone

Week 3 - Storage and Connectivity:
LittleFS, MQTT and Wi-Fi reconnect logic.
