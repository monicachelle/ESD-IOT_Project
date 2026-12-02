# Smart Irrigation and Environmental Monitoring System

**Using Multi-Sensor Integration**

An ESP32-based smart irrigation prototype that monitors environmental conditions, water availability, rainfall, and water flow. The system can control a mini water pump through a relay and provide local information through a display, LEDs, a buzzer, and a web dashboard.

## Overview

Traditional irrigation often uses manual operation or a fixed watering schedule. It may not react to temperature, humidity, sunlight, rainfall, tank water availability, or the actual amount of water delivered.

This project combines sensing, embedded processing, actuation, and user feedback in one system:

1. The sensors collect environmental and irrigation information.
2. The ESP32 processes the sensor readings.
3. Rainfall, tank water level, and irrigation conditions are checked.
4. The ESP32 controls the pump through a relay.
5. The flow sensor observes water movement.
6. The dashboard and local indicators show the system status.

The system is designed as a low-cost, modular prototype that can be expanded with cloud monitoring, mobile applications, soil-moisture sensing, weather information, and adaptive control.

## Objectives

- Design an ESP32-based smart irrigation prototype.
- Measure temperature and relative humidity using DHT22.
- Measure ambient light using BH1750.
- Monitor water availability in the storage tank.
- Detect rainfall and suppress irrigation while rain is detected.
- Monitor water flow using YF-S201.
- Control a mini water pump through a relay module.
- Show readings and pump status locally.
- Provide visual and audible status indications.
- Create an architecture that can support wireless and cloud-based monitoring in the future.

## System Components

### Main Controller

- ESP32 development board

### Sensors

| Sensor | Purpose |
|---|---|
| DHT22 | Temperature and relative humidity |
| BH1750 | Ambient light intensity in lux |
| Water-level sensor | Available water level in the tank |
| Rainfall sensor | Rain or wet-surface detection |
| YF-S201 | Water-flow pulses during irrigation |

### Output and Indication Devices

- Relay module
- Mini water pump
- 16x2 I2C LCD
- Green status LED
- Red warning or fault LED
- Buzzer
- Water tank
- Suitable power supply
- Breadboard and jumper wires

## System Architecture

```text
DHT22 ----------------+
BH1750 ----------------+
Tank level sensor -----+
Rain sensor ------------> ESP32 --> Relay --> Mini water pump
YF-S201 flow sensor ---+
                           |
                           +--> LCD
                           +--> LEDs
                           +--> Buzzer
                           +--> Web dashboard
```

The ESP32 acts as the central processing unit. It reads the sensors, applies the control conditions, switches the relay, and updates the local display and dashboard.

## How the System Operates

### 1. Start-Up

The ESP32 starts, initializes the sensors and output devices, connects to Wi-Fi when available, and begins the monitoring cycle.

### 2. Environmental Monitoring

The DHT22 reads temperature and humidity. The BH1750 reads ambient light intensity. These readings are displayed and used in automatic irrigation decisions.

### 3. Rainfall Check

The rainfall sensor is checked before the pump decision. Rain detection has priority over the normal irrigation request.

- Rain detected: pump remains off.
- No rain: continue to the environmental and tank-level checks.

### 4. Tank-Level Check

The tank sensor verifies that sufficient water is available.

- Enough water: the system may continue.
- Low or unavailable water: the pump remains off and a warning is indicated.

### 5. Irrigation Decision

The ESP32 evaluates the configured environmental conditions and starts irrigation when the conditions are satisfied and water is available.

### 6. Pump and Flow Control

A relay switches the mini water pump. The YF-S201 counts flow pulses while the pump is operating. The pulse count can be converted into flow and delivered-water information after calibration.

### 7. Status Indication

The system updates the LCD, web dashboard, LEDs, and buzzer. The green LED indicates pump activity, while the red LED and buzzer indicate warning or fault conditions.

## Pin Connections

| Component | ESP32 Connection |
|---|---|
| DHT22 | GPIO 4 |
| Tank sensor | GPIO 35 |
| Rain sensor | GPIO 36 |
| YF-S201 flow sensor | GPIO 27 |
| Relay control | GPIO 26 |
| Buzzer | GPIO 25 |
| Green LED | GPIO 18 |
| Red LED | GPIO 19 |
| I2C SDA for LCD/BH1750 | GPIO 21 |
| I2C SCL for LCD/BH1750 | GPIO 22 |

The I2C LCD and BH1750 share the ESP32 I2C bus.

## Firmware Setup

1. Install Arduino IDE.
2. Add ESP32 board support.
3. Select **ESP32 Dev Module**.
4. Install:
   - DHT sensor library
   - Adafruit Unified Sensor library
   - BH1750 library
   - LiquidCrystal_I2C library
5. Connect the ESP32 board with a USB cable.
6. Select the correct COM port.
7. Update the Wi-Fi name and password in the firmware.
8. Upload the firmware.
9. Open Serial Monitor at `115200` baud.

After a successful Wi-Fi connection, the ESP32 prints its local dashboard address. Open the address from a phone or computer connected to the same network.

The ESP32 also supports the local name `http://valeria.local` when supported by the network and browser.

## Web Dashboard

The dashboard provides:

- Temperature
- Relative humidity
- Ambient light
- Tank water level
- Rain status
- Water flow
- Water delivered
- Daily water usage
- Pump status
- Manual and automatic control
- Fault information
- Pump event history

Pump history can be downloaded as a CSV file.

## Control Behavior

The implemented controller supports manual and automatic operation.

### Manual Mode

The user starts or stops the pump from the dashboard. The pump is controlled by the relay and remains subject to tank safety and pump operating checks.

### Automatic Mode

The irrigation decision uses environmental readings and the configured irrigation conditions:

- High temperature
- Low humidity
- Adequate ambient light

The final pump command also considers rainfall and tank water availability.

The pump should stop on a reached target, a maximum run-time limit, low tank level, no usable flow, or a detected fault.

## LCD Status Pages

The local 16x2 LCD cycles through:

1. System name and pump state
2. Temperature and humidity
3. Ambient light
4. Tank level
5. Delivered water
6. Control mode
7. Rain status

## Sensor Calibration

### Tank Sensor

Record the ADC value for an empty tank and the ADC value for a full tank. Replace the calibration limits in the firmware and update the minimum safe tank percentage.

### Rain Sensor

Measure the sensor reading under dry and wet conditions. Set the wet/dry threshold and any hysteresis or deadband needed to prevent repeated state changes.

### Flow Sensor

Test YF-S201 with a known volume of water. Count the measured pulses for that volume, calculate the pulses-per-liter value, and use it to estimate flow rate and delivered water.

### Environmental Sensors

Compare DHT22 and BH1750 readings with reliable local observations. Irrigation thresholds should be selected through hardware testing instead of assumed values.

## Experimental Testing

### Sensor Testing

- Verify DHT22 temperature and humidity readings.
- Test BH1750 under different lighting conditions.
- Check tank readings at different water levels.
- Test rainfall detection under dry and wet conditions.

### Rainfall Testing

Wet the rainfall sensor carefully and confirm that:

- Rain is detected.
- A rain warning appears.
- The pump remains off.
- Normal operation resumes only after the rain condition clears.

### Pump Testing

Verify relay switching, pump movement, and low-water protection.

### Flow Testing

Confirm YF-S201 pulse detection while water is flowing. Calibrate pulse count against a known water quantity.

### Display and Alert Testing

Confirm that readings, pump status, rain status, LED indicators, and buzzer warnings are shown correctly.

## Measurement Parameters

| Parameter | Unit or State | Source |
|---|---|---|
| Temperature | Degrees Celsius | DHT22 |
| Relative humidity | Percent | DHT22 |
| Ambient light | Lux | BH1750 |
| Tank level | Percent or status | Water-level sensor |
| Rainfall | Rain or no rain | Rainfall sensor |
| Water flow | Liters per minute | YF-S201 |
| Water delivered | Milliliters or liters | Calibrated flow sensor |
| Pump state | On or off | ESP32 and relay |
| Warning state | LED, buzzer, or display | ESP32 |

Experimental readings should be recorded during actual hardware testing. Illustrative values should not be reported as verified measurements.

## Advantages

- Monitors several environmental and irrigation parameters.
- Uses automatic pump control through a relay.
- Checks tank water availability before irrigation.
- Detects rainfall and prevents unnecessary watering.
- Measures water flow during irrigation.
- Provides local display, dashboard, LED, and buzzer feedback.
- Uses a modular, low-cost embedded design.
- Can be expanded for wireless, mobile, and cloud-based applications.

## Limitations

- The current prototype focuses on local monitoring and control.
- Rain detection depends on the installed sensor surface and calibration.
- Soil moisture is not directly measured.
- Accurate water usage requires YF-S201 calibration.
- Sensor accuracy depends on wiring, position, and operating conditions.
- Irrigation thresholds must be verified through practical testing.
- The current design does not include full cloud or mobile remote monitoring.

## Future Scope

- Add a soil-moisture sensor for direct plant-soil measurements.
- Add weather forecast or rainfall-duration information.
- Add Wi-Fi-based mobile and web monitoring.
- Store readings in a cloud database.
- Provide authorized remote pump control.
- Visualize historical temperature, humidity, light, rainfall, flow, and water usage.
- Apply adaptive or machine-learning irrigation strategies.

## Safety Notes

- Do not connect the pump directly to ESP32 GPIO pins.
- Use a relay and power supply suitable for the pump.
- Keep high-voltage wiring away from ESP32 and sensor wiring.
- Never run the pump without water.
- Test the relay and sensor connections before automatic operation.
- Use low-tank protection for normal operation.

## Project Files

| File | Description |
|---|---|
| `ESD_IOT_REPORT.pdf` | Complete project report |
| `ESD&IOT_Final_PPT.pptx` | Project presentation |

## Troubleshooting

### Dashboard does not open

- Confirm that the ESP32 and browser device share the same Wi-Fi network.
- Check Wi-Fi credentials.
- Read the printed IP address from Serial Monitor.
- Restart the ESP32.

### Sensor readings are incorrect

- Check power and ground connections.
- Verify the selected GPIO pins.
- Recalibrate the tank and rain sensors.
- Test BH1750 and DHT22 under known conditions.

### Pump does not start

- Check manual or automatic mode.
- Verify rainfall and tank conditions.
- Inspect relay and pump power wiring.
- Clear an active fault.

### Flow value is incorrect

- Confirm YF-S201 wiring.
- Verify that water passes through the sensor.
- Measure a known water volume and update the pulse calibration factor.
