// Requires "ESP32 by Espressif Systems" under boards manager
// or "Arduino ESP32 Boards"

// Include required libraries for WiFi, secure connections, MQTT, and JSON
// parsing
#include "secrets.h"
#include "WiFi.h"
#include <DHT.h>
// #include "secrets_real.h"
#include <Arduino.h>
#include <ArduinoJson.h> // Library > ArduinoJson Benoit Blanchon
#include <MQTTClient.h>  // Library > MQTT by Joel Gaehwiler
#include <WiFiClientSecure.h>

// The MQTT topics that this device should publish/subscribe
#define AWS_IOT_PUBLISH_TOPIC "/telemetry"              // Topic for publishing sensor data
#define AWS_IOT_SUBSCRIBE_TOPIC "E8F60AC06420/downlink" // Topic for receiving commands from AWS
#define AWS_IOT_PUBLISH_SHADOW "$aws/things/E8F60AC06420/shadow/get"
#define AWS_IOT_SUBSCRIBE_SHADOW_GET_ACCEPTED "$aws/things/E8F60AC06420/shadow/get/accepted"
#define AWS_IOT_PUBLISH_SHADOW_UPDATE "$aws/things/E8F60AC06420/shadow/update"
#define AWS_IOT_SUBSCRIBE_SHADOW_UPDATE_REJECTED "$aws/things/E8F60AC06420/shadow/update/rejected"
#define AWS_IOT_SUBSCRIBE_SHADOW_DELTA "$aws/things/E8F60AC06420/shadow/update/delta"
#define AWS_IOT_SUBSCRIBE_SHADOW_GET_REJECTED "$aws/things/E8F60AC06420/shadow/get/rejected"       // to do
#define AWS_IOT_SUBSCRIBE_SHADOW_UPDATE_ACCEPTED "$aws/things/E8F60AC06420/shadow/update/accepted" // to do

//---------
#define PIN_8 D8 // relay

#define DHTPIN 4
#define DHTTYPE DHT11

#define DEFAULT_TEMP_MARGINAL 0.5f
#define DEFAULT_TIME_ALLOWED_OVER_TEMPLIMIT 120000 // ms = 2 min
#define DEFAULT_TIME_ALLOWED_UNDER_TEMPLIMIT 120000

DHT dht(DHTPIN, DHTTYPE);

static unsigned long timeAtToHighTemp = 0;
static unsigned long timeAtToLowTemp = 0;
bool isHigh = false;
bool isLow = false;
float desiredTemp = 30.0;
float tempMarginal = 0.5;
bool alarm_state = false;

void messageHandler(String &topic, String &payload);
void maintainConnection();

// void sendShadowReported(long interval, long setTemp);
// void sendShadowReported(long interval = -1, long temperature = -1, long setTemperature, int termostat = -1, int alarm = -1, float tempMargin = -1, long timeAllowedOverTempLimit = -1, long timeAllowedUnderTempLimit = -1);
void sendShadowReported(long interval = -1, float temperature = -1, long setTemperature = -1, int termostat = -1, int alarm = -1, float tempMargin = -1, long timeAllowedOverTempLimit = -1, long timeAllowedUnderTempLimit = -1);

bool subscribeTopic(const char *topic);
long sendInterval = 60000; // Default interval (in milliseconds) at which to
                           // send telemetry to AWS

char THINGNAME[13]; // 12 hex digits from the MAC address, plus a null terminator

// knapp

const int buttonPin = D12;

int buttonState = HIGH;
int lastReading = HIGH;

unsigned long lastDebounceTime = 0;
const unsigned long debounceDelay = 30;

int reconnectAttempts = 0;
const int maxReconnectAttempts = 5;

volatile bool buttonInterrupt = false;
volatile uint32_t lastInterruptTime = 0;

bool termostat = false;
long setTemperature = 24;
long timeAllowedOverTempLimit = 120000;
long timeAllowedUnderTempLimit = 120000;

bool alarmSent = false;

struct SensorData
{
  float temperature;
  float humidity;
};

SensorData data;

void IRAM_ATTR buttonISR()
{
  buttonInterrupt = true;
}

void setThingName()
{
  uint8_t mac[6];
  WiFi.macAddress(mac);
  snprintf(THINGNAME, sizeof(THINGNAME), "%02X%02X%02X%02X%02X%02X", mac[0],
           mac[1], mac[2], mac[3], mac[4], mac[5]);
}

void setShadows(JsonDocument doc)
{

  // lägg till setTemp
  //  Kolla om desired -> Interval finns (vi accepterar både text och tal)
  if (!doc["state"]["desired"]["Interval"].isNull())
  {
    // Konvertera till sträng först för att klara "3000", gör sedan till ett tal
    long desiredInterval = doc["state"]["desired"]["Interval"].as<long>();

    Serial.print("Desired Interval from AWS: ");
    Serial.println(desiredInterval);

    // Säkerhetskoll om toInt() misslyckas (ger 0)
    if (desiredInterval > 0)
    {
      sendInterval = desiredInterval;
      sendShadowReported(sendInterval); //(desiredInterval);
    }
  }
  else
  {
    Serial.println("interval from aws get/accepted is null!");
  }

  if (!doc["state"]["desired"]["setTemp"].isNull())
  {

    long set_temperature = doc["state"]["desired"]["setTemp"].as<long>();

    Serial.print("Desired setTemp from AWS: ");
    Serial.println(set_temperature);

    // Säkerhetskoll om toInt() misslyckas (ger 0)
    if (set_temperature > 0) // todo > room temperature ?
    {
      setTemperature = set_temperature;
      sendShadowReported(-1, -1, set_temperature);
    }
  }
  else
  {
    Serial.println("setTemp from aws get/accepted is null!");
  }

  if (!doc["state"]["desired"]["alarm"].isNull())
  {

    alarm_state = doc["state"]["desired"]["alarm"].as<bool>();

    Serial.print("Desired alarm from AWS: ");
    Serial.println(alarm_state);
    sendShadowReported(-1, -1, -1, -1, alarm_state);
  }
  else
  {
    Serial.println("alarm from aws get/accepted is null!");
  }

  if (!doc["state"]["desired"]["tempMargin"].isNull())
  {

    tempMarginal = doc["state"]["desired"]["tempMargin"].as<float>();

    Serial.print("Desired temp Marginal from AWS: ");
    Serial.println(tempMarginal);

    // Säkerhetskoll om toInt() misslyckas (ger 0)
    if (tempMarginal <= 0) // todo > room temperature ?
    {
      tempMarginal = DEFAULT_TEMP_MARGINAL;
    }

    sendShadowReported(-1, -1, -1, -1, -1, tempMarginal);
  }
  else
  {
    Serial.println("TempMarginal from aws get/accepted is null!");
  }

  if (!doc["state"]["desired"]["timeAllowedOverTempLimit"].isNull())
  {

    timeAllowedOverTempLimit = doc["state"]["desired"]["timeAllowedOverTempLimit"].as<float>();

    Serial.print("Desired temp Marginal from AWS: ");
    Serial.println(timeAllowedOverTempLimit);

    // Säkerhetskoll om toInt() misslyckas (ger 0)
    if (timeAllowedOverTempLimit <= 30000) // todo > room temperature ?
    {
      timeAllowedOverTempLimit = DEFAULT_TIME_ALLOWED_OVER_TEMPLIMIT;
    }
    sendShadowReported(-1, -1, -1, -1, -1, -1, timeAllowedOverTempLimit);
  }
  else if (timeAllowedOverTempLimit <= 0)
  {
    Serial.println("Time Allowed over temp limit from aws get/accepted is not allowed to be 0 or below !");
  }

  if (!doc["state"]["desired"]["timeAllowedUnderTempLimit"].isNull())
  {

    timeAllowedUnderTempLimit = doc["state"]["desired"]["timeAllowedUnderTempLimit"].as<float>();

    Serial.print("Desired temp Marginal from AWS: ");
    Serial.println(timeAllowedUnderTempLimit);

    // Säkerhetskoll om toInt() misslyckas (ger 0)
    if (timeAllowedUnderTempLimit <= 30000) // todo  MIN_TIME
    {
      timeAllowedUnderTempLimit = DEFAULT_TIME_ALLOWED_UNDER_TEMPLIMIT;
    }

    sendShadowReported(-1, -1, -1, -1, -1, -1, -1, timeAllowedUnderTempLimit);
  }
  else if (timeAllowedUnderTempLimit <= 0)
  {
    Serial.println("Time Allowed under temp limit from aws get/accepted is not allowed to be 0 or below !");
  }

  sendShadowReported(sendInterval, setTemperature); //(desiredInterval);
}

// Initialize secure WiFi client and MQTT client with 1024 byte buffer for
// messages
WiFiClientSecure net = WiFiClientSecure();
MQTTClient client = MQTTClient(4096);

// Callback function that handles incoming MQTT messages
void messageHandler(String &topic, String &payload)
{
  Serial.println("incoming: " + topic + " - " + payload);

  Serial.print("CURRENT sendInterval: ");
  Serial.println(sendInterval);

  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, payload);

  if (error)
  {
    Serial.println("JSON parsing failed!");
    return;
  }

  // --- 1. HANTERA SHADOW GET ACCEPTED ---
  if (topic.endsWith("/shadow/get/accepted"))
  {
    Serial.println("Initial Shadow received!");

    // lägg till setTemp
    //  Kolla om desired -> Interval finns (vi accepterar både text och tal)
    if (!doc["state"]["desired"]["Interval"].isNull())
    {
      // Konvertera till sträng först för att klara "3000", gör sedan till ett tal
      long desiredInterval = doc["state"]["desired"]["Interval"].as<long>();

      Serial.print("Desired Interval from AWS: ");
      Serial.println(desiredInterval);

      // Säkerhetskoll om toInt() misslyckas (ger 0)
      if (desiredInterval > 0)
      {
        sendInterval = desiredInterval;
        sendShadowReported(sendInterval); //(desiredInterval);
      }
    }
    else
    {
      Serial.println("interval from aws get/accepted is null!");
    }

    if (!doc["state"]["desired"]["setTemp"].isNull())
    {

      long set_temperature = doc["state"]["desired"]["setTemp"].as<long>();

      Serial.print("Desired setTemp from AWS: ");
      Serial.println(set_temperature);

      // Säkerhetskoll om toInt() misslyckas (ger 0)
      if (set_temperature > 0) // todo > room temperature ?
      {
        setTemperature = set_temperature;
        sendShadowReported(-1, -1, set_temperature);
      }
    }
    else
    {
      Serial.println("setTemp from aws get/accepted is null!");
    }

    if (!doc["state"]["desired"]["alarm"].isNull())
    {

      alarm_state = doc["state"]["desired"]["alarm"].as<bool>();

      Serial.print("Desired alarm from AWS: ");
      Serial.println(alarm_state);
      sendShadowReported(-1, -1, -1, -1, alarm_state);
    }
    else
    {
      Serial.println("alarm from aws get/accepted is null!");
    }

    if (!doc["state"]["desired"]["tempMargin"].isNull())
    {

      tempMarginal = doc["state"]["desired"]["tempMargin"].as<float>();

      Serial.print("Desired temp Marginal from AWS: ");
      Serial.println(tempMarginal);

      // Säkerhetskoll om toInt() misslyckas (ger 0)
      if (tempMarginal < 0) // todo > room temperature ?
      {
        tempMarginal = DEFAULT_TEMP_MARGINAL;
      }

      sendShadowReported(-1, -1, -1, -1, -1, tempMarginal);
    }
    else
    {
      Serial.println("TempMarginal from aws get/accepted is null!");
    }

    if (!doc["state"]["desired"]["timeAllowedOverTempLimit"].isNull())
    {

      timeAllowedOverTempLimit = doc["state"]["desired"]["timeAllowedOverTempLimit"].as<float>();

      Serial.print("Desired temp Marginal from AWS: ");
      Serial.println(timeAllowedOverTempLimit);

      // Säkerhetskoll om toInt() misslyckas (ger 0)
      if (timeAllowedOverTempLimit < 30000) // todo > room temperature ?
      {
        timeAllowedOverTempLimit = DEFAULT_TIME_ALLOWED_OVER_TEMPLIMIT;
      }
      sendShadowReported(-1, -1, -1, -1, -1, -1, timeAllowedOverTempLimit);
    }
    else if (timeAllowedOverTempLimit <= 0)
    {
      Serial.println("Time Allowed over temp limit from aws get/accepted is not allowed to be 0 or below !");
    }

    if (!doc["state"]["desired"]["timeAllowedUnderTempLimit"].isNull())
    {

      timeAllowedUnderTempLimit = doc["state"]["desired"]["timeAllowedUnderTempLimit"].as<float>();

      Serial.print("Desired temp Marginal from AWS: ");
      Serial.println(timeAllowedUnderTempLimit);

      // Säkerhetskoll om toInt() misslyckas (ger 0)
      if (timeAllowedUnderTempLimit < 30000) // todo > room temperature ?
      {
        timeAllowedUnderTempLimit = DEFAULT_TIME_ALLOWED_UNDER_TEMPLIMIT;
      }

      sendShadowReported(-1, -1, -1, -1, -1, -1, timeAllowedUnderTempLimit);
    }
    else if (timeAllowedUnderTempLimit <= 0)
    {
      Serial.println("Time Allowed under temp limit from aws get/accepted is not allowed to be 0 or below !");
    }

    // sendShadowReported(sendInterval, setTemperature); //(desiredInterval);
    //  Serial.println("interval from aws get/accepted is null!");
  }

  // --- 2. HANTERA SHADOW DELTA ---
  else if (topic.endsWith("/shadow/update/delta"))
  {

    Serial.println("Delta shadow received!");

    // I ett Delta-meddelande ligger "Interval" direkt under "state", inte under desired!
    if (!doc["state"]["Interval"].isNull())
    {
      long deltaInterval = doc["state"]["Interval"].as<long>();

      if (deltaInterval > 0)
      {
        if (sendInterval != deltaInterval)
        {
          Serial.print("New desired interval: ");
          Serial.println(deltaInterval);

          sendInterval = deltaInterval;
          sendShadowReported(sendInterval);
        }
        else
        {
          Serial.println("Delta matchar redan sendInterval.");
        }
      }
    }

    // I ett Delta-meddelande ligger "Interval" direkt under "state", inte under desired!
    if (!doc["state"]["setTemp"].isNull())
    {
      long deltaSetTemp = doc["state"]["setTemp"].as<long>();

      if (deltaSetTemp > 0)
      {
        if (setTemperature != deltaSetTemp)
        {
          Serial.print("New desired setTemperature: ");
          Serial.println(deltaSetTemp);

          setTemperature = deltaSetTemp;
          sendShadowReported(-1, -1, deltaSetTemp);
        }
        else
        {
          Serial.println("Delta matchar redan SetTemp.");
        }
      }
    }

    if (!doc["state"]["alarm"].isNull())
    {

      alarm_state = doc["state"]["alarm"].as<bool>();

      sendShadowReported(-1, -1, -1, -1, alarm_state);
      Serial.print("Desired alarm from AWS: ");
      Serial.println(alarm_state);
    }
    else
    {
      Serial.println("alarm from aws get/accepted is null!");
    }

    if (!doc["state"]["tempMargin"].isNull())
    {

      tempMarginal = doc["state"]["tempMargin"].as<float>();

      Serial.print("Desired temp Marginal from AWS: ");
      Serial.println(tempMarginal);

      // Säkerhetskoll om toInt() misslyckas (ger 0)
      if (tempMarginal < 0) // todo > room temperature ?
      {
        tempMarginal = DEFAULT_TEMP_MARGINAL;
      }
      sendShadowReported(-1, -1, -1, -1, -1, tempMarginal);
    }
    else
    {
      Serial.println("TempMarginal from aws get/accepted is null!");
    }

    if (!doc["state"]["timeAllowedOverTempLimit"].isNull())
    {

      timeAllowedOverTempLimit = doc["state"]["timeAllowedOverTempLimit"].as<float>();

      Serial.print("Desired time Allowed Over TempLimit from AWS: ");
      Serial.println(timeAllowedOverTempLimit);

      // Säkerhetskoll om toInt() misslyckas (ger 0)
      if (timeAllowedOverTempLimit < 30000) // todo MIN_TIME_ALLOWED
      {
        timeAllowedOverTempLimit = DEFAULT_TIME_ALLOWED_OVER_TEMPLIMIT;
      }
      sendShadowReported(-1, -1, -1, -1, -1, -1, timeAllowedOverTempLimit);
    }
    else if (timeAllowedOverTempLimit <= 0)
    {
      Serial.println("Time Allowed over temp limit from aws get/accepted is not allowed to be 0 or below !");
    }

    if (!doc["state"]["timeAllowedUnderTempLimit"].isNull())
    {

      timeAllowedUnderTempLimit = doc["state"]["timeAllowedUnderTempLimit"].as<float>();

      Serial.print("Desired time Allowed Under TempLimit from AWS:: ");
      Serial.println(timeAllowedUnderTempLimit);

      // Säkerhetskoll om toInt() misslyckas (ger 0)
      if (timeAllowedUnderTempLimit <= 30000) // todo > room temperature ?
      {
        timeAllowedUnderTempLimit = DEFAULT_TIME_ALLOWED_OVER_TEMPLIMIT;
      }
      sendShadowReported(-1, -1, -1, -1, -1, -1, -1, timeAllowedUnderTempLimit);
    }
    else if (timeAllowedUnderTempLimit <= 0)
    {
      Serial.println("Time Allowed under temp limit from aws get/accepted is not allowed to be 0 or below !");
    }
  }

  // --- 3. HANTERA REJECTED ---
  else if (topic.endsWith("/shadow/update/rejected"))
  {
    Serial.println("AWS Shadow UPDATE REJECTED!");
    Serial.println("Reason from AWS: " + payload);
  }
}

// void sendShadowReportedInterval(long interval)
// {
//   JsonDocument doc;
//   doc["state"]["reported"]["Interval"] = interval;

//   String payload;
//   serializeJson(doc, payload);

//   char topic[100];
//   snprintf(topic, sizeof(topic), "%s", AWS_IOT_PUBLISH_SHADOW_UPDATE);

//   Serial.println("Reporting Shadow state:");
//   Serial.println(payload);

//   if (client.publish(topic, payload))
//   {
//     Serial.println("Shadow reported successfully!");
//   }
//   else
//   {
//     Serial.println("Failed to report Shadow state!");
//   }
// }

void sendShadowReported(
    long interval,
    float temperature,
    long setTemperature,
    int termostat,
    int alarm,
    float tempMargin,
    long timeAllowedOverTempLimit,
    long timeAllowedUnderTempLimit)
{
  JsonDocument doc;

  JsonObject reported = doc["state"]["reported"].to<JsonObject>();

  if (interval >= 0)
    reported["Interval"] = interval;

  if (temperature >= 0)
    reported["temperature"] = temperature;

  if (setTemperature >= 0)
    reported["setTemp"] = setTemperature;

  if (termostat >= 0)
    reported["termostat"] = (bool)termostat;

  if (alarm >= 0)
    reported["alarm"] = (bool)alarm;

  if (tempMargin >= 0)
    reported["tempMargin"] = tempMargin;

  if (timeAllowedOverTempLimit >= 0)
    reported["timeAllowedOverTempLimit"] = timeAllowedOverTempLimit;

  if (timeAllowedUnderTempLimit >= 0)
    reported["timeAllowedUnderTempLimit"] = timeAllowedUnderTempLimit;

  if (reported.size() == 0)
    return;

  String payload;
  serializeJson(doc, payload);

  if (client.publish(AWS_IOT_PUBLISH_SHADOW_UPDATE, payload))
  {
    Serial.println("Reported Shadow successfully:");
  }
  else
  {
    Serial.println("Failed to report Shadow!");
  }

  Serial.println(payload);
}

bool subscribeTopic(const char *topic)
{
  Serial.print("Subscribing to: ");
  Serial.println(topic);

  if (client.subscribe(topic))
  {
    Serial.println("SUCCESS: Subscribe request sent!");
    return true;
  }
  else
  {
    Serial.println("ERROR: Subscribe request failed!");

    if (!client.connected())
    {
      Serial.println("MQTT connection lost!");
    }
    else
    {
      Serial.println("MQTT connected, but subscribe failed!");
    }

    return false;
  }
}

void subscribeTopics()
{

  subscribeTopic(AWS_IOT_SUBSCRIBE_TOPIC);

  // för shadow todo kan även bebövas rejected
  subscribeTopic(AWS_IOT_SUBSCRIBE_SHADOW_GET_ACCEPTED);

  subscribeTopic(AWS_IOT_SUBSCRIBE_SHADOW_DELTA);

  subscribeTopic(AWS_IOT_SUBSCRIBE_SHADOW_UPDATE_REJECTED);

  subscribeTopic(AWS_IOT_SUBSCRIBE_SHADOW_GET_REJECTED);
  subscribeTopic(AWS_IOT_SUBSCRIBE_SHADOW_UPDATE_ACCEPTED);

  Serial.println("All MQTT subscriptions completed!");

  Serial.println("Sending Shadow GET...");

  // bool result = client.publish(AWS_IOT_PUBLISH_SHADOW, "{}");

  // Serial.print("Shadow GET publish result: ");
  // Serial.println(result);
  for (int i = 0; i < 10; i++)
  {
    client.loop();
    delay(100);
  }
  client.publish(AWS_IOT_PUBLISH_SHADOW, "{}");
  sendShadowReported(-1, -1, -1, -1, alarm_state); // init
}

// Establishes connection to AWS IoT Core via WiFi and MQTT
void connectAWS()
{
  // Set WiFi to station mode (client mode, not access point)
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  setThingName();

  Serial.println();
  Serial.print("MAC Address: ");
  Serial.println(THINGNAME);

  Serial.println("Connecting to Wi-Fi");

  // Wait until WiFi connection is established
  while (WiFi.status() != WL_CONNECTED)
  {
    delay(500);
    Serial.print("-");
  }
  Serial.println();

  // Configure WiFiClientSecure to use the AWS IoT device credentials for mutual
  // TLS authentication
  net.setCACert(AWS_CERT_CA);          // Root CA certificate
  net.setCertificate(AWS_CERT_CRT);    // Device certificate
  net.setPrivateKey(AWS_CERT_PRIVATE); // Device private key

  // Connect to the MQTT broker on the AWS endpoint (port 8883 is the standard
  // MQTT over TLS port)
  client.begin(AWS_IOT_ENDPOINT, 8883, net);

  // char tlsError[100];
  // if (net.connect(AWS_IOT_ENDPOINT, 8883))
  // {
  //   Serial.println("TLS verification succeeded");
  // }
  // else
  // {
  //   int code = net.lastError(tlsError, sizeof(tlsError));
  //   Serial.printf("TLS verification failed (%d): %s\n", code, tlsError);
  //   time_t now = time(nullptr);
  //   Serial.print("Device time: ");
  //   Serial.println(ctime(&now));
  //   return;
  // }

  // Register callback function to handle incoming MQTT messages
  client.onMessage(messageHandler);

  Serial.print("Connecting to AWS IOT");

  // Attempt to connect to AWS IoT using the thing name as client ID
  // unsigned long connectStart = millis();

  // while (!client.connect(THINGNAME, true))
  // {
  //   Serial.print(".");
  //   Serial.print("MQTT lastError: ");
  //   Serial.println((int)client.lastError());

  //   Serial.print("MQTT returnCode: ");
  //   Serial.println((int)client.returnCode());

  //   if (millis() - connectStart > 30000)
  //   {
  //     Serial.println("\nERROR: MQTT connection timeout!");
  //     return;
  //   }

  //   if (WiFi.status() != WL_CONNECTED)
  //   {
  //     Serial.println("\nERROR: WiFi disconnected!");
  //     return;
  //   }

  //   delay(100);
  // }

  // Serial.println("\nMQTT connected!");

  // if (!client.connected())
  // {
  //   Serial.println("ERROR: MQTT disconnected!");
  //   return;
  // }
  Serial.println("Connecting to AWS IoT MQTT...");

  client.setTimeout(10000);

  bool mqttConnected = client.connect(THINGNAME);

  Serial.print("MQTT lastError: ");
  Serial.println((int)client.lastError());

  Serial.print("MQTT returnCode: ");
  Serial.println((int)client.returnCode());

  if (!mqttConnected)
  {
    Serial.println("MQTT connection failed!");
    return;
  }

  Serial.println("MQTT connected successfully!");

  subscribeTopics();
  // sendShadowReported(-1, -1, -1, -1, alarm_state);

  // // Prepare downlink topic
  // char topic[64];

  // snprintf(topic, sizeof(topic), "%s%s",
  //          THINGNAME, AWS_IOT_SUBSCRIBE_TOPIC);

  // Serial.print("Subscribing to: ");
  // Serial.println(topic);

  // // Check MQTT connection before subscribing
  // if (!client.connected())
  // {
  //   Serial.println("ERROR: MQTT disconnected before subscribe!");
  //   return;

  // Attempt MQTT subscription
  // bool subscribeResult = client.subscribe(topic);

  // if(!subscribeResult)
  // {
  //   Serial.println("ERROR: MQTT subscribe request failed!");

  //   if (!client.connected())
  //   {
  //     Serial.println("AWS IoT disconnected!");
  //   }
  //   else
  //   {
  //     Serial.println("MQTT connected, but subscribe request failed!");
  //   }

  // return;
  //}

  Serial.println("MQTT subscribe request sent!");
  Serial.println("AWS IoT Connected!");
}

// // Attempt to connect to AWS IoT using the thing name as client ID
// while (!client.connect(THINGNAME))
// {
//   Serial.print(".");
//   delay(100);
// }
// Serial.println();

// // Verify connection was successful
// if (!client.connected())
// {
//   Serial.println("AWS IoT Timeout!");
//   return;
// }
// Serial.println();

// // Subscribe to the downlink topic to receive commands from AWS
// char topic[64];
// snprintf(topic, sizeof(topic), "%s%s", THINGNAME, AWS_IOT_SUBSCRIBE_TOPIC);

// // Kontrollera att MQTT fortfarande är ansluten
// if (!client.connected())
// {
//   Serial.println("ERROR: MQTT disconnected before subscribe!");
//   return;
// }

// client.subscribe(topic);

// Serial.println("AWS IoT Connected!");
//}

// Publishes telemetry data to AWS IoT Core
// Returns true if publish was successful, false otherwise
bool publishTelemetry(String payload)
{
  Serial.print("Publishing: ");
  Serial.println(payload);
  char topic[64];
  snprintf(topic, sizeof(topic), "%s%s", THINGNAME, AWS_IOT_PUBLISH_TOPIC);
  Serial.print(topic);
  return client.publish(topic, payload);
}

bool publishTelemetry(String payload, char *topic)
{
  Serial.print("Publishing: ");
  Serial.println(payload);
  // char topic[64];
  // snprintf(topic, sizeof(topic), "%s%s", THINGNAME, AWS_IOT_PUBLISH_TOPIC);
  Serial.print(topic);
  return client.publish(topic, payload);
}

bool sendTelemetry(SensorData &data)
{
  // Publish simulated sensor data (temperature and humidity) as JSON
  // Note: random() with float arguments may not work as expected - consider
  // using random(15, 30) for integers
  // Serial.println("Sending telemetry to AWS");
  // // sendResult= jsonPayload
  // bool sendResult =
  //     publishTelemetry("{\"temperature\":" + String(random(15.0, 30.0)) + ",\"humidity\":" + String(random(50, 90)) + "}");

  Serial.println("Reading DHT11 sensor...");

  float temperature = dht.readTemperature();
  float humidity = dht.readHumidity();

  // Check if sensor readings are valid
  if (isnan(temperature) || isnan(humidity))
  {
    Serial.println("ERROR: Failed to read DHT11!");
    return false;
  }

  data.humidity = temperature;
  data.temperature = temperature;

  Serial.print("Temperature: ");
  Serial.println(temperature);

  Serial.print("Humidity: ");
  Serial.println(humidity);

  // Create JSON payload
  JsonDocument doc;

  doc["temperature"] = temperature;
  doc["humidity"] = humidity;

  String payload;
  serializeJson(doc, payload);

  Serial.println("Sending to AWS:");
  Serial.println(payload);

  return publishTelemetry(payload);
}

void maintainConnection()
{
  if (WiFi.status() != WL_CONNECTED)
  {
    Serial.println("WiFi disconnected!");
    return;
  }

  if (!client.connected())
  {
    Serial.println("MQTT disconnected! Reconnecting...");

    if (client.connect(THINGNAME))
    {
      Serial.println("MQTT reconnected!");

      reconnectAttempts = 0;

      subscribeTopics();
    }
    else
    {
      reconnectAttempts++;
      Serial.println("MQTT reconnect failed! Attempt:");
      Serial.println(reconnectAttempts);

      if (reconnectAttempts >= maxReconnectAttempts)
      {
        Serial.println("Maximum attempts reached!");
        Serial.println("Restarting ESP32...");
        delay(1000);
        ESP.restart();
      }
    }
  }
}

// Arduino setup function - runs once at startup
void setup()
{
  pinMode(PIN_8, OUTPUT);
  pinMode(buttonPin, INPUT_PULLUP); // button

  dht.begin();

  attachInterrupt(
      digitalPinToInterrupt(buttonPin),
      buttonISR,
      CHANGE);

  delay(5000);
  Serial.begin(115200); // Initialize serial communication for debugging
  delay(5000);          // Wait for serial monitor to connect
  connectAWS();         // Establish connection to AWS IoT Core
}

// Arduino main loop - runs continuously
void loop()
{

  client.loop();
  // knapp millis check

  // Handle button interrupt
  if (buttonInterrupt)
  {
    buttonInterrupt = false;

    int reading = digitalRead(buttonPin);

    if (reading != lastReading)
    {
      lastDebounceTime = millis();
      lastReading = reading;
    }
  }

  // Debounce check
  if ((millis() - lastDebounceTime) > debounceDelay)
  {
    int reading = digitalRead(buttonPin);

    if (reading != buttonState)
    {
      buttonState = reading;

      if (buttonState == LOW)
      {
        Serial.println("Knappen TRYCKT");

        bool sendResult = sendTelemetry(data);
        Serial.println("sent with button, normally current interval is:");
        Serial.println(sendInterval);

        if (!sendResult)
        {
          Serial.println("Misslyckades att sända telemetri via knapptryck");
        }
      }

      if (buttonState == HIGH)
      {
        Serial.println("Knappen SLÄPPT");
      }
    }
  }

  // Use static variable to track last send time (initialized to allow immediate
  // first send)
  static unsigned long previousMillis = millis() - sendInterval;

  // Check if it's time to send telemetry data
  if (millis() - previousMillis >= sendInterval)
  {
    // Update the last send time
    previousMillis = millis();

    // Send telemetry to AWS
    bool sendResult = sendTelemetry(data);
    Serial.println("sent at current interval:");
    Serial.println(sendInterval);

    if (sendResult == false)
    {
      Serial.println("Loop failed to send telemetry to AWS");
      // Serial.println("Restarting ESP32");
      // ESP.restart();
    }
    // Check MQTT connection
    if (!client.connected())
    {
      Serial.println("MQTT disconnected!");
      maintainConnection();
    }
  }

  if (data.temperature < (setTemperature - tempMarginal))
  {
    // --- FÖR LÅG TEMPERATUR ---
    timeAtToHighTemp = 0; // Nollställ hög-timern

    if (timeAtToLowTemp == 0)
    {
      timeAtToLowTemp = millis();
    }
    else if (millis() - timeAtToLowTemp > timeAllowedUnderTempLimit)
    {
      sendShadowReported(-1, -1, -1, -1, 1); // Skicka alarm
      sendShadowReported(-1, data.temperature);
      timeAtToLowTemp = millis();
      alarmSent = true;
    }

    if (!termostat)
    {
      digitalWrite(PIN_8, HIGH);
      termostat = true;
      sendShadowReported(-1, -1, -1, 1);
    }
  }
  else if (data.temperature > (setTemperature + tempMarginal))
  {
    // --- FÖR HÖG TEMPERATUR ---
    timeAtToLowTemp = 0; // Nollställ låg-timern

    if (timeAtToHighTemp == 0)
    {
      timeAtToHighTemp = millis();
    }
    else if (millis() - timeAtToHighTemp > timeAllowedOverTempLimit)
    {
      sendShadowReported(-1, -1, -1, -1, 1); // Skicka alarm
      sendShadowReported(-1, data.temperature);
      timeAtToHighTemp = millis();
      alarmSent = true;
    }

    if (termostat)
    {
      digitalWrite(PIN_8, LOW);
      termostat = false;
      sendShadowReported(-1, -1, -1, 0);
    }
  }
  else
  {
    // --- NORMAL TEMPERATUR (mellan gränserna) ---
    timeAtToLowTemp = 0;
    timeAtToHighTemp = 0;

    if (alarmSent)
    {
      sendShadowReported(-1, -1, -1, -1, 0); // Återställ alarm ENDAST när tempen är normal
      alarmSent = false;
    }
  }

  // // FÖR LÅG TEMPERATUR
  // if (data.temperature < (setTemperature - tempMarginal))
  // {
  //   if (timeAtToLowTemp == 0)
  //   {
  //     timeAtToLowTemp = millis(); // Starta timern
  //   }
  //   else if (millis() - timeAtToLowTemp > timeAllowedUnderTempLimit)
  //   {
  //     sendShadowReported(-1, -1, -1, -1, 1); // Skicka alarm
  //     timeAtToLowTemp = millis();
  //     alarmSent = true; // Starta om timern för nästa alarm
  //   }

  //   if (!termostat)
  //   {
  //     digitalWrite(PIN_8, HIGH);
  //     termostat = true;
  //   }
  // }
  // else
  // {
  //   timeAtToLowTemp = 0; // Återställ när tempen är okej
  //   if (alarmSent)       // Skicka BARA om ett alarm faktiskt har skickats!
  //   {
  //     sendShadowReported(-1, -1, -1, -1, 0);
  //     alarmSent = false; // Markera att vi nu har återställt det
  //   }
  // }

  // // FÖR HÖG TEMPERATUR
  // if (data.temperature > (setTemperature + tempMarginal))
  // {
  //   if (timeAtToHighTemp == 0)
  //   {
  //     timeAtToHighTemp = millis(); // Starta timern
  //   }
  //   else if (millis() - timeAtToHighTemp > timeAllowedOverTempLimit)
  //   {
  //     sendShadowReported(-1, -1, -1, -1, 1); // Skicka alarm
  //     timeAtToHighTemp = millis();
  //     alarmSent = true; // Starta om timern för nästa alarm
  //   }

  //   if (termostat)
  //   {
  //     digitalWrite(PIN_8, LOW);
  //     termostat = false;
  //   }
  // }
  // else
  // {
  //   timeAtToHighTemp = 0; // Återställ när tempen är okej
  //   if (alarmSent)        // Skicka BARA om ett alarm faktiskt har skickats!
  //   {
  //     sendShadowReported(-1, -1, -1, -1, 0);
  //     alarmSent = false; // Markera att vi nu har återställt det
  //   }
  // }

  // if (isHigh)
  // {

  //   if ((millis() - timeAtToHighTemp) > timeAllowedOverTempLimit)
  //   {
  //     sendShadowReported(-1, -1, -1, -1, 1); // alarm
  //     timeAtToHighTemp = millis();
  //     isHigh = false;
  //   }
  // }

  // if (isLow)
  // {

  //   if ((millis() - timeAtToLowTemp) > timeAllowedUnderTempLimit)
  //   {
  //     sendShadowReported(-1, -1, -1, -1, 1); // alarm
  //     timeAtToLowTemp = millis();
  //     isLow = false; // temp kan forfarande fortsätta vara för låg så kanske bord byta namn eller bara använda alarm_state?
  //   }
  // }

  // if (data.temperature >= (setTemperature - tempMarginal))
  // {
  //   isLow = 0;
  //   timeAtToLowTemp = 0;
  // }
  // else if (data.temperature < (setTemperature - tempMarginal))
  // {
  //   if (!isLow)
  //   {
  //     timeAtToLowTemp = millis();
  //   }
  //   isLow = true;

  //   if (termostat == false)
  //   {
  //     digitalWrite(PIN_8, HIGH);
  //     termostat = true; // todo skicka reported
  //     // sendShadowReported(-1, -1, termostat);
  //   }
  // }

  // if (data.temperature <= (setTemperature + tempMarginal))
  // {
  //   isHigh = 0;
  //   timeAtToHighTemp = 0;
  // }
  // else if (data.temperature > (setTemperature + tempMarginal))
  // {

  //   if (!isHigh)
  //   {
  //     timeAtToHighTemp = millis();
  //   }

  //   isHigh = true;

  //   if (termostat == true)
  //   {
  //     digitalWrite(PIN_8, LOW);
  //     termostat = false;
  //     // sendShadowReported(-1, -1, termostat);
  //   }
  // }

  // if ((millis() - timeToHighTemp) > timeAllowedOverTempLimit)
  // {

  //   sendShadowReported(-1, -1, -1, -1, 1);
  //   alarm_state = false; // skickar igen alarm bara efter tidsgränsen
  //   timeToHighTemp = 0;
  // }
  // if ((millis() - timeToLowTemp) > timeAllowedUnderTempLimit)
  // {

  //   sendShadowReported(-1, -1, -1, -1, 1);
  //   alarm_state = false; // skickar igen alarm bara efter tidsgränsen
  //   timeToHighTemp = 0;
  // }

  // if (data.temperature < (setTemperature - tempMarginal) && termostat == false)
  // {
  //   digitalWrite(PIN_8, HIGH);
  //   termostat = true; // todo skicka reported
  //   sendShadowReported(-1, -1, termostat);
  // }
  // else if (data.temperature >= (setTemperature + tempMarginal) && termostat == true)
  // {
  //   digitalWrite(PIN_8, LOW);
  //   termostat = false;
  //   sendShadowReported(-1, -1, termostat);
  // }

  // Process incoming MQTT messages and maintain connection
  maintainConnection();
}