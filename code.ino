#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <DHT.h>

// ================= WiFi Credentials =================
const char* WIFI_SSID = "Me";
const char* WIFI_PASSWORD = "mehedi113";

// ================= Supabase Edge Function =================
// YOUR_PROJECT_REF replace korben
// Example: https://abcdefghijk.supabase.co/functions/v1/ingest-reading 
const char* SUPABASE_INGEST_URL = "https://ykrjghqybiyohcxkmnwa.supabase.co/functions/v1/ingest-reading";

// ================= Device Credentials =================
const char* DEVICE_ID = "esp01";
const char* DEVICE_TOKEN = "d2510f08-d3be-45ba-87b7-735d8150ead4.46a74470-14e3-41d9-80d4-0668a71422e4";
const char* FIRMWARE_VERSION = "0.0.0.1";

// ================= Upload Interval =================
unsigned long lastUploadTime = 0;
const unsigned long UPLOAD_INTERVAL_MS = 5000;

// ================= OLED I2C =================
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1

#define OLED_SDA 21
#define OLED_SCL 22

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// ================= Sensor Pins =================
#define TDS_PIN        34
#define TURBIDITY_PIN  35
#define DS18B20_PIN     4
#define DHT_PIN        15

#define DHT_TYPE DHT11

DHT dht(DHT_PIN, DHT_TYPE);

OneWire oneWire(DS18B20_PIN);
DallasTemperature waterTempSensor(&oneWire);

// ================= ADC Settings =================
const float ADC_REF_VOLTAGE = 3.3;
const int ADC_RESOLUTION = 4095;
const int SAMPLE_COUNT = 30;

// Direct 3.3V output hole 1.0 rakhben
// Voltage divider use korle approx 1.515 dite paren
const float TDS_VOLTAGE_MULTIPLIER = 1.0;
const float TURBIDITY_VOLTAGE_MULTIPLIER = 1.0;

// TDS calibration factor
float tdsCalibrationFactor = 1.0;

// ================= WiFi Connect =================
void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) {
    return;
  }

  Serial.println("Connecting to WiFi...");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  unsigned long startAttemptTime = millis();

  while (WiFi.status() != WL_CONNECTED && millis() - startAttemptTime < 20000) {
    Serial.print(".");
    delay(500);
  }

  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("WiFi Connected!");
    Serial.print("IP Address: ");
    Serial.println(WiFi.localIP());
    Serial.print("RSSI: ");
    Serial.println(WiFi.RSSI());
  } else {
    Serial.println("WiFi Connection Failed!");
  }
}

// ================= Average ADC Voltage =================
float readADCVoltage(int pin) {
  long adcSum = 0;

  for (int i = 0; i < SAMPLE_COUNT; i++) {
    adcSum += analogRead(pin);
    delay(5);
  }

  float adcAverage = adcSum / (float)SAMPLE_COUNT;
  float voltage = (adcAverage / ADC_RESOLUTION) * ADC_REF_VOLTAGE;

  return voltage;
}

// ================= Read TDS =================
float readTDS(float waterTemperature) {
  float voltage = readADCVoltage(TDS_PIN);
  voltage = voltage * TDS_VOLTAGE_MULTIPLIER;

  // Temperature compensation
  float compensationCoefficient = 1.0 + 0.02 * (waterTemperature - 25.0);
  float compensatedVoltage = voltage / compensationCoefficient;

  float tdsValue = (
    133.42 * compensatedVoltage * compensatedVoltage * compensatedVoltage
    - 255.86 * compensatedVoltage * compensatedVoltage
    + 857.39 * compensatedVoltage
  ) * 0.5;

  tdsValue = tdsValue * tdsCalibrationFactor;

  if (tdsValue < 0) {
    tdsValue = 0;
  }

  return tdsValue;
}

// ================= Read Turbidity =================
float readTurbidityNTU() {
  float voltage = readADCVoltage(TURBIDITY_PIN);
  voltage = voltage * TURBIDITY_VOLTAGE_MULTIPLIER;

  // Common turbidity sensor approximate formula
  float ntu = -1120.4 * voltage * voltage + 5742.3 * voltage - 4352.9;

  if (ntu < 0) {
    ntu = 0;
  }

  return ntu;
}

// ================= Send Data to Supabase =================
bool sendToSupabase(
  float tds,
  float turbidity,
  float waterTemp,
  float airTemp,
  float humidity
) {
  if (WiFi.status() != WL_CONNECTED) {
    connectWiFi();

    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("Upload skipped: WiFi not connected");
      return false;
    }
  }

  WiFiClientSecure client;

  // Testing er jonno OK.
  // Production e root CA certificate use kora better.
  client.setInsecure();

  HTTPClient https;

  Serial.println("Sending data to Supabase...");

  if (!https.begin(client, SUPABASE_INGEST_URL)) {
    Serial.println("HTTPS begin failed!");
    return false;
  }

  https.addHeader("Content-Type", "application/json");
  https.addHeader("x-device-id", DEVICE_ID);
  https.addHeader("x-device-token", DEVICE_TOKEN);

  StaticJsonDocument<768> doc;

  doc["device_id"] = DEVICE_ID;
  doc["firmware_version"] = FIRMWARE_VERSION;

  if (waterTemp == DEVICE_DISCONNECTED_C) {
    doc["water_temperature"] = nullptr;
  } else {
    doc["water_temperature"] = waterTemp;
  }

  if (isnan(airTemp)) {
    doc["air_temperature"] = nullptr;
  } else {
    doc["air_temperature"] = airTemp;
  }

  if (isnan(humidity)) {
    doc["humidity"] = nullptr;
  } else {
    doc["humidity"] = humidity;
  }

  doc["tds"] = tds;
  doc["turbidity"] = turbidity;
  doc["rssi"] = WiFi.RSSI();

  // Future support. Battery sensor na thakle 0 dibo.
  doc["battery_voltage"] = 0.0;

  JsonObject sensorHealth = doc.createNestedObject("sensor_health");
  sensorHealth["water_temperature"] = (waterTemp != DEVICE_DISCONNECTED_C);
  sensorHealth["air_temperature"] = !isnan(airTemp);
  sensorHealth["humidity"] = !isnan(humidity);
  sensorHealth["tds"] = true;
  sensorHealth["turbidity"] = true;

  String payload;
  serializeJson(doc, payload);

  Serial.print("Payload: ");
  Serial.println(payload);

  int httpCode = https.POST(payload);
  String response = https.getString();

  Serial.print("HTTP Code: ");
  Serial.println(httpCode);

  Serial.print("Response: ");
  Serial.println(response);

  https.end();

  if (httpCode >= 200 && httpCode < 300) {
    Serial.println("Upload success!");
    return true;
  } else {
    Serial.println("Upload failed!");
    return false;
  }
}

// ================= OLED Display =================
void showOnOLED(float tds, float turbidity, float waterTemp, float airTemp, float humidity) {
  display.clearDisplay();

  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  display.setCursor(0, 0);
  display.println("Water Quality Monitor");

  display.setCursor(0, 12);
  display.print("TDS: ");
  display.print(tds, 0);
  display.println(" ppm");

  display.setCursor(0, 22);
  display.print("Turb: ");
  display.print(turbidity, 0);
  display.println(" NTU");

  display.setCursor(0, 32);
  display.print("Water: ");
  if (waterTemp == DEVICE_DISCONNECTED_C) {
    display.println("Error");
  } else {
    display.print(waterTemp, 1);
    display.println(" C");
  }

  display.setCursor(0, 42);
  display.print("Air: ");
  if (isnan(airTemp)) {
    display.println("Error");
  } else {
    display.print(airTemp, 1);
    display.println(" C");
  }

  display.setCursor(0, 52);
  display.print("Hum: ");
  if (isnan(humidity)) {
    display.println("Error");
  } else {
    display.print(humidity, 1);
    display.println(" %");
  }

  display.display();
}

// ================= Setup =================
void setup() {
  Serial.begin(115200);

  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);

  dht.begin();
  waterTempSensor.begin();

  Wire.begin(OLED_SDA, OLED_SCL);

  // Most 0.96 inch I2C OLED address is 0x3C
  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("OLED not found! Try address 0x3D");
    while (true);
  }

  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  display.setCursor(0, 15);
  display.println("ESP32 Water Quality");
  display.setCursor(0, 30);
  display.println("System Starting...");
  display.display();

  delay(2000);

  connectWiFi();
}

// ================= Main Loop =================
void loop() {
  connectWiFi();

  waterTempSensor.requestTemperatures();
  float waterTemperature = waterTempSensor.getTempCByIndex(0);

  float airTemperature = dht.readTemperature();
  float humidity = dht.readHumidity();

  float tempForTDS = waterTemperature;

  if (waterTemperature == DEVICE_DISCONNECTED_C) {
    tempForTDS = 25.0;
  }

  float tdsValue = readTDS(tempForTDS);
  float turbidityValue = readTurbidityNTU();

  Serial.println("================================");

  Serial.print("Device ID: ");
  Serial.println(DEVICE_ID);

  Serial.print("TDS: ");
  Serial.print(tdsValue);
  Serial.println(" ppm");

  Serial.print("Turbidity: ");
  Serial.print(turbidityValue);
  Serial.println(" NTU");

  Serial.print("Water Temperature: ");
  Serial.print(waterTemperature);
  Serial.println(" C");

  Serial.print("Air Temperature: ");
  Serial.print(airTemperature);
  Serial.println(" C");

  Serial.print("Humidity: ");
  Serial.print(humidity);
  Serial.println(" %");

  Serial.print("WiFi RSSI: ");
  Serial.println(WiFi.RSSI());

  showOnOLED(
    tdsValue,
    turbidityValue,
    waterTemperature,
    airTemperature,
    humidity
  );

  if (millis() - lastUploadTime >= UPLOAD_INTERVAL_MS) {
    sendToSupabase(
      tdsValue,
      turbidityValue,
      waterTemperature,
      airTemperature,
      humidity
    );

    lastUploadTime = millis();
  }

  delay(2000);
}
