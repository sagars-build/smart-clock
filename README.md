# ⏰ Smart Clock System using NodeMCU

A multi-functional smart clock built using NodeMCU (ESP8266) with an OLED display.  
This project shows real-time clock, temperature, humidity, stopwatch, and timer — all controlled using buttons.

---

## 🚀 Features

- 🕒 Real-time clock (Auto sync via WiFi)
- 🌡️ Temperature display (DHT22)
- 💧 Humidity monitoring
- ⏱️ Stopwatch mode
- ⏲️ Timer mode
- 📅 Date display
- 🔘 Dual-button control system
- 📟 OLED multi-screen interface

---

## 🧠 Technologies Used

- Embedded C (Arduino IDE)
- NodeMCU (ESP8266)
- I2C Communication
- Sensor Integration
## 📦 Components Required

- NodeMCU ESP8266
- OLED Display (0.96", I2C)
- DHT22 Sensor
- Buzzer
- 2x Push Buttons
- Jumper Wires
- breadboard

---

## 🔌 Wiring Connections

### OLED Display
- VCC → 3.3V  
- GND → GND  
- SDA → D2  
- SCL → D1  

### DHT22 Sensor
- VCC → 3.3V  
- GND → GND  
- DATA → D4  

### Buttons
- Button 1 → D5  
- Button 2 → D6  

### Buzzer (Optional)
+ve → D7  
-ve → GND  

### Keep your wifi password and username in the code
