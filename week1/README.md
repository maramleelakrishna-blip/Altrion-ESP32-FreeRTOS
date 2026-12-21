
# Multitasking Sensor Hub with FreeRTOS (ESP32)

## Altrion Internship - Week 1

**Student:** Leelakrishna Maram

**Domain:** Embedded Systems - Advanced

## Objective

Implement three concurrent FreeRTOS tasks on ESP32
with different priorities and periodic scheduling.

## Components

- ESP32 DevKit
- MPU6050
- LED
- 220 ohm resistor
- Pushbutton
- Wokwi Simulator

## Task Configuration

| Task | Priority | Target Period |
|---|---|---|
| Sensor Reading | 3 | 500 ms |
| LED Heartbeat | 2 | 1000 ms |
| Serial Reporting | 1 | 2000 ms |

## Task Diagram

```mermaid
flowchart TD
    A[ESP32] --> B[FreeRTOS Scheduler]
    B --> C[Sensor Task - Priority 3]
    B --> D[Heartbeat Task - Priority 2]
    B --> E[Report Task - Priority 1]
    C --> F[MPU6050]
    D --> G[LED]
    E --> H[System Status]
    C --> I[Serial Monitor]
    D --> I
    E --> I
```

## Implementation

- Three concurrent FreeRTOS tasks
- Different task priorities
- Periodic scheduling using vTaskDelayUntil
- MPU6050 sensor communication using I2C
- LED heartbeat
- Timestamp-based timing measurements
- Mutex-protected serial output

## Observed Results

- All three tasks started successfully.
- MPU6050 readings: X=0.00, Y=0.00, Z=1.00 g.
- Observed sensor task period: 499 ms.
- Observed free heap: 321296 bytes.
- LED heartbeat operational.

## Simulation

![Wokwi Simulation](simulation.png)

## Wokwi Project Link

PASTE_YOUR_WOKWI_LINK_HERE

## Learning Outcomes

- FreeRTOS task creation
- Task priorities
- Periodic scheduling
- ESP32 sensor interfacing
- Task timing measurement
- Mutex-based resource protection

## Next Milestone

Week 2: Queues, mutexes and interrupts.
