
# Week 3 - Storage and Connectivity

## Project
Multitasking Sensor Hub with FreeRTOS (ESP32)

## Objective
Implement persistent sensor data logging, MQTT communication,
automatic network reconnection and offline data buffering.

## Tools and Technologies
- ESP32
- FreeRTOS
- MPU6050
- Arduino C++
- LittleFS
- PubSubClient
- HiveMQ MQTT Broker
- Wokwi
- VS Code

## FreeRTOS Task Architecture

| Task | Priority | Period / Trigger |
|---|---|---|
| Sensor | 3 | 500 ms |
| Heartbeat | 2 | 1000 ms |
| Reporter | 1 | Queue event |
| Button | 4 | Interrupt |
| LittleFS Logger | 1 | Queue event |
| MQTT | 1 | 100 ms loop delay |

## Features Implemented
- Timestamped MPU6050 sensor readings
- Thread-safe serial communication using mutex
- Interrupt handling using binary semaphore
- Inter-task communication using queues
- CSV data logging using LittleFS
- Automatic file rotation at 4 KB threshold
- Wi-Fi and MQTT connectivity
- JSON sensor data publishing
- Automatic connection retry logic
- Offline buffering of up to 120 readings
- FIFO transmission of buffered readings

## MQTT Configuration
- Broker: broker.hivemq.com
- Port: 1883
- QoS: 0
- Topic: altrion/leelakrishna/esp32/sensor

## Controlled Reconnection Test

A temporary 15-second Wi-Fi interruption was introduced
at approximately 30 seconds of simulated time.

Results:
- Sensor sampling continued every 500 ms.
- Heartbeat continued every 1000 ms.
- LittleFS logging continued during the interruption.
- MQTT connection recovered around 47 seconds.
- 34 pending readings were observed after publishing resumed.
- The buffer returned to zero around 52.3 seconds.
- Normal MQTT publishing resumed.

The temporary interruption code was removed after testing.

## Limitations
- Testing was performed in Wokwi simulation.
- Offline buffering uses RAM and is limited to 120 readings.
- MQTT QoS 0 does not guarantee message delivery.
- The public MQTT broker is intended for demonstration.
- LittleFS automatic formatting may erase corrupted data.
- Timestamps represent elapsed milliseconds since startup.

## Learning Outcomes
- Flash file system management
- CSV logging and file rotation
- MQTT communication in FreeRTOS
- Wi-Fi and MQTT reconnection strategies
- Offline data buffering
- Concurrent storage and network operations

## Conclusion
The ESP32 sensor hub successfully demonstrated concurrent
sensor acquisition, local storage, MQTT communication and
recovery following a controlled network interruption.

## Author
Leelakrishna Maram
