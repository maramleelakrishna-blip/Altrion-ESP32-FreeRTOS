# Week 4 - Reliability and Demo

## Multitasking Sensor Hub with FreeRTOS

- Developer: Maram Leelakrishna
- Track: Advanced Embedded Systems
- Platform: ESP32 DevKitC V4
- Simulator: Wokwi
- Framework: Arduino ESP32 and FreeRTOS

## Project Overview

A multitasking embedded sensor hub implementing real-time
scheduling, synchronization, flash logging, MQTT publishing,
interrupt-driven input and reliability monitoring.

## System Architecture

- MPU6050 -> Sensor Task
- Sensor Task -> Reporter Queue -> Serial Reporter
- Sensor Task -> Storage Queue -> LittleFS Logger
- Sensor Task -> MQTT Queue -> MQTT Broker
- Push Button -> ISR -> Binary Semaphore -> Button Task
- Heartbeat Task -> LED
- Task Watchdog -> Sensor Task monitoring
- Serial Mutex -> Shared console protection

## FreeRTOS Task Configuration

| Task | Priority | Stack Bytes | Scheduling |
|---|---:|---:|---|
| Sensor | 3 | 4096 | 500 ms |
| Heartbeat | 2 | 2048 | 1000 ms |
| Reporter | 1 | 3072 | Queue driven |
| Button | 4 | 3072 | Semaphore driven |
| Logger | 1 | 4096 | Queue driven |
| MQTT | 1 | 8192 | Network task |

## Watchdog Testing

A task watchdog with a 10-second timeout monitors
the sensor task.

A simulated hang triggered a watchdog reset,
and the system resumed sensor operation after reboot.
The deliberate hang was disabled for the soak test.

## Stack High-Water Marks

| Task | Allocated Bytes | Minimum Unused Bytes |
|---|---:|---:|
| Sensor | 4096 | 2448 |
| Heartbeat | 2048 | 264 |
| Reporter | 3072 | 852 |
| Button | 3072 | 2560 |
| Logger | 4096 | 1496 |
| MQTT | 8192 | 5376 |

The heartbeat task has a low stack margin.
Increasing its allocation to 3072 bytes is recommended
for future testing.

## One-Hour Soak Test Results

| Parameter | Measured Result |
|---|---:|
| Simulated duration | 3600353 ms |
| Sensor samples | 7201 |
| Sensor errors | 0 |
| Successfully logged readings | 7201 |
| Storage errors | 0 |
| File rotations | 39 |
| Reporter queue drops | 0 |
| Storage queue drops | 0 |
| MQTT queue drops | 5786 |
| MQTT publish successes (QoS 0) | 1295 |
| MQTT publish failures | 1 |
| MQTT buffered readings | 120 |
| Wi-Fi reconnects | 0 |
| MQTT reconnects | 0 |
| Wi-Fi retries | 0 |
| MQTT connection failures | 245 |
| Free heap | 197512 bytes |
| Minimum free heap | 183356 bytes |

## Observations

- Sensor sampling maintained a 500 ms period.
- Heartbeat maintained a 1000 ms period.
- All 7201 sensor readings were logged successfully.
- LittleFS rotation operated successfully.
- MQTT connectivity was lost during the test.
- The offline buffer reached its capacity.
- MQTT reconnect attempts were unsuccessful.
- Local sensing and logging continued during network failure.
- QoS 0 publish success does not guarantee broker delivery.

## Reliability Features

- Task watchdog and automatic reboot
- Stack high-water mark monitoring
- Heap memory monitoring
- Automatic network retry logic
- Bounded offline buffering
- LittleFS file rotation
- Error and dropped-reading counters

## Future Improvements

- Increase heartbeat stack allocation and retest.
- Improve MQTT reconnection reliability.
- Implement persistent offline buffering.
- Consider acknowledged MQTT delivery.
- Expand watchdog coverage to other critical tasks.
- Validate operation on physical ESP32 hardware.

## Learning Outcomes

Embedded C++, FreeRTOS tasks, scheduling, queues,
mutexes, semaphores, interrupts, I2C, LittleFS,
MQTT, watchdog timers and memory analysis.

## Test Evidence

- [Firmware](sketch.ino)
- [Circuit](diagram.json)
- [Libraries](libraries.txt)
- [Soak test log](soak_test_log.txt)

## Conclusion

The sensor hub demonstrated concurrent task execution,
watchdog recovery and reliable local data logging during
a one-hour simulated soak test.

Network reliability and heartbeat stack margin remain
areas for improvement before production deployment.

## Watchdog Test Evidence
- [Watchdog recovery log](watchdog_test_log.txt)
- [Fault injection firmware](watchdog_test.ino.txt)
