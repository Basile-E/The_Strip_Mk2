#include "soc/rtc_cntl_reg.h"
#include "soc/soc.h"
#include <Adafruit_NeoPixel.h>
#include <Arduino.h>
#include <ArduinoJson.h>
#include <ArduinoOTA.h>
#include <ESP32Servo.h>
#include <PubSubClient.h>
#include <WebServer.h>
#include <WiFi.h>

const char					*ssid = "Bbox-3768C5F5";
const char					*password = "me13EKyv=XVv*t6a";

/*			MQTT						*/
WiFiClient					espClient;
PubSubClient				client(espClient);

static const char			*mqttHost = "192.168.1.111";
static const uint16_t		mqttPort = 1885;
static const char			*mqttClientId = "The_StripMk2";
static const char			*mqttAvailabilityTopic = "maison/chambre/the_strip/availability";
static const char			*mqttLightCommandTopic = "maison/chambre/the_strip/set";
static const char			*mqttLightStateTopic = "maison/chambre/the_strip/state";
static const char			*mqttHaDeviceIdentifier = "the_strip_device";
static const char			*mqttHaDeviceName = "The Strip";
static const char			*mqttHaDeviceModel = "Strip Mk2";
static const char			*mqttHaDeviceManufacturer = "BeWare";
static const char			*mqttHaLightUniqueId = "the_strip_mk2_light";
static const char			*mqttHaLightName = "The Strip";

static const char			*mqttBootAnimCommandTopic = "maison/chambre/the_strip/boot_animation/press";
static const char			*mqttBootAnimPayloadPress = "PRESS";
static const char			*mqttHaBootAnimUniqueId = "the_strip_mk2_boot_animation";
static const char			*mqttHaBootAnimName = "Boot animation";

static unsigned long		lastMqttStatePublishMs = 0;
static const unsigned long	mqttStatePublishIntervalMs = 30000;

static void					mqttConnectAndDiscover(void);
static void					mqttPublishLightState(bool retain);

void						setColor(void);
// Pins des servos
const int					SERVO1_PIN = 17;
const int					SERVO2_PIN = 18;
const int					SERVO3_PIN = 19;

// Servos
Servo						servo1;
Servo						servo2;
Servo						servo3;

// Positions actuelles (0 = gauche, 90 = stop, 120 = droite)
int							pos1 = 94;
int							pos2 = 94;
int							pos3 = 94;

// Calibration du point neutre (trim) pour chaque servo
int							trim1 = 0;
int							trim2 = 0;
int							trim3 = 0;

// Serveur web sur le port 80
WebServer					server(80);

bool						lightIsOn = false;
uint8_t						lightBrightness = 128; // 0..255
uint8_t						lightR = 255;
uint8_t						lightG = 120;
uint8_t						lightB = 50;
String						lightEffect = "rainbow";

enum						LedEffectMode
{
	EFFECT_SOLID = 0,
	EFFECT_RAINBOW,
	EFFECT_PULSE,
	EFFECT_FIRE,
};

LedEffectMode				currentEffectMode = EFFECT_RAINBOW;
unsigned long				lastEffectUpdateMs = 0;
uint16_t					effectStep = 0;

static bool					ledBootAnimActive = false;
static unsigned long		ledBootAnimLastStepMs = 0;
static uint16_t				ledBootAnimIndex = 0;
static uint32_t				ledBootAnimColor = 0;
static bool					ledBootAnimLeaveOnAfter = false;
static uint8_t				bootAnimSolidR = 0;
static uint8_t				bootAnimSolidG = 0;
static uint8_t				bootAnimSolidB = 0;

static bool					bootAnimPrevIsOn = false;
static uint8_t				bootAnimPrevBrightness = 0;
static uint8_t				bootAnimPrevR = 0;
static uint8_t				bootAnimPrevG = 0;
static uint8_t				bootAnimPrevB = 0;
static String				bootAnimPrevEffect = "solid";

// Buffer de logs pour l'interface web
#define LOG_BUFFER_SIZE 2000
String						logBuffer = "";
unsigned long				logIndex = 0;

void	webLog(String msg)
{
	String	timestamp;
	int		cutPos;

	Serial.println(msg);
	timestamp = "[" + String(millis() / 1000) + "s] ";
	logBuffer += timestamp + msg + "\n";
	// Limiter la taille du buffer
	if (logBuffer.length() > LOG_BUFFER_SIZE)
	{
		cutPos = logBuffer.indexOf('\n', logBuffer.length() - LOG_BUFFER_SIZE);
		if (cutPos > 0)
			logBuffer = logBuffer.substring(cutPos + 1);
	}
	logIndex++;
}

// Page HTML avec contrôles
const char index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>Servo Test Kit</title>
  <style>
    * { box-sizing: border-box; margin: 0; padding: 0; }
    body {
      font-family: Arial, sans-serif;
      background: linear-gradient(135deg, #1a1a2e 0%, #16213e 100%);
      min-height: 100vh;
      display: flex;
      flex-direction: column;
      align-items: center;
      padding: 20px;
      color: white;
    }
    h1 { margin-bottom: 30px; text-align: center; }
    .container { display: flex; flex-direction: column; gap: 20px; width: 100%; max-width: 600px; }
    .servo-control {
      background: rgba(255,255,255,0.1);
      border-radius: 15px;
      padding: 20px;
      display: flex;
      flex-direction: column;
      align-items: center;
      gap: 15px;
    }
    .servo-control.all { background: rgba(100,200,100,0.2); border: 2px solid #4CAF50; }
    .servo-label { font-size: 1.2em; font-weight: bold; }
    .buttons {
      display: flex;
      gap: 8px;
      align-items: center;
      flex-wrap: wrap;
      justify-content: center;
    }
    .btn {
      width: 50px;
      height: 50px;
      font-size: 18px;
      border: none;
      border-radius: 10px;
      cursor: pointer;
      transition: all 0.2s;
      display: flex;
      align-items: center;
      justify-content: center;
    }
    .btn-rev3 { background: #c0392b; color: white; }
    .btn-rev2 { background: #e74c3c; color: white; }
    .btn-rev1 { background: #ec7063; color: white; }
    .btn-stop { background: #f39c12; color: white; width: 60px; font-size: 12px; font-weight: bold; }
    .btn-fwd1 { background: #58d68d; color: white; }
    .btn-fwd2 { background: #27ae60; color: white; }
    .btn-fwd3 { background: #1e8449; color: white; }
    .btn:hover { transform: scale(1.1); }
    .btn:active { transform: scale(0.95); }
    .status {
      font-size: 1.1em;
      padding: 8px 20px;
      background: rgba(0,0,0,0.3);
      border-radius: 10px;
    }
    .key-hint {
      font-size: 0.8em;
      color: #888;
      margin-top: 5px;
    }
    .calibration {
      background: rgba(150,100,200,0.2);
      border: 2px solid #9b59b6;
      margin-top: 20px;
    }
    .trim-control {
      display: flex;
      align-items: center;
      gap: 10px;
      margin: 5px 0;
    }
    .trim-label { width: 80px; }
    .trim-btn {
      width: 40px;
      height: 40px;
      font-size: 20px;
      border: none;
      border-radius: 8px;
      cursor: pointer;
      background: #3498db;
      color: white;
    }
    .trim-btn:hover { background: #2980b9; }
    .trim-value {
      width: 50px;
      text-align: center;
      font-weight: bold;
      font-size: 1.1em;
    }
    .log-section {
      background: rgba(0,50,0,0.3);
      border: 2px solid #2ecc71;
      margin-top: 20px;
    }
    .log-window {
      background: #0a0a0a;
      border-radius: 8px;
      padding: 10px;
      height: 200px;
      overflow-y: auto;
      font-family: 'Courier New', monospace;
      font-size: 12px;
      color: #2ecc71;
      text-align: left;
      white-space: pre-wrap;
      word-wrap: break-word;
    }
    .log-controls {
      display: flex;
      gap: 10px;
      margin-top: 10px;
    }
    .log-btn {
      padding: 8px 15px;
      border: none;
      border-radius: 5px;
      cursor: pointer;
      font-size: 12px;
    }
    .log-btn-clear { background: #e74c3c; color: white; }
    .log-btn-pause { background: #f39c12; color: white; }
  </style>
</head>
<body>
  <h1>🎛️ Servo Test Kit</h1>
  <div class="container">
    <div class="servo-control all">
      <span class="servo-label">🎯 Tous les Servos</span>
      <div class="buttons">
        <button class="btn btn-rev3" onclick="sendCmd('all', 0)">◀◀◀</button>
        <button class="btn btn-rev2" onclick="sendCmd('all', 47)">◀◀</button>
        <button class="btn btn-rev1" onclick="sendCmd('all', 71)">◀</button>
        <button class="btn btn-stop" onclick="sendCmd('all', 94)">STOP</button>
        <button class="btn btn-fwd1" onclick="sendCmd('all', 117)">▶</button>
        <button class="btn btn-fwd2" onclick="sendCmd('all', 137)">▶▶</button>
        <button class="btn btn-fwd3" onclick="sendCmd('all', 180)">▶▶▶</button>
      </div>
      <div class="key-hint">Vitesses: Full | 1/2 | 1/4 | STOP | 1/4 | 1/2 | Full</div>
    </div>
    
    <div class="servo-control">
      <span class="servo-label">Servo 1</span>
      <div class="buttons">
        <button class="btn btn-rev3" onclick="sendCmd(1, 0)">◀◀◀</button>
        <button class="btn btn-rev2" onclick="sendCmd(1, 47)">◀◀</button>
        <button class="btn btn-rev1" onclick="sendCmd(1, 71)">◀</button>
        <button class="btn btn-stop" onclick="sendCmd(1, 94)">STOP</button>
        <button class="btn btn-fwd1" onclick="sendCmd(1, 117)">▶</button>
        <button class="btn btn-fwd2" onclick="sendCmd(1, 137)">▶▶</button>
        <button class="btn btn-fwd3" onclick="sendCmd(1, 180)">▶▶▶</button>
      </div>
      <div class="status">Position: <span id="pos1">94</span></div>
    </div>
    
    <div class="servo-control">
      <span class="servo-label">Servo 2</span>
      <div class="buttons">
        <button class="btn btn-rev3" onclick="sendCmd(2, 0)">◀◀◀</button>
        <button class="btn btn-rev2" onclick="sendCmd(2, 47)">◀◀</button>
        <button class="btn btn-rev1" onclick="sendCmd(2, 71)">◀</button>
        <button class="btn btn-stop" onclick="sendCmd(2, 94)">STOP</button>
        <button class="btn btn-fwd1" onclick="sendCmd(2, 117)">▶</button>
        <button class="btn btn-fwd2" onclick="sendCmd(2, 137)">▶▶</button>
        <button class="btn btn-fwd3" onclick="sendCmd(2, 180)">▶▶▶</button>
      </div>
      <div class="status">Position: <span id="pos2">94</span></div>
    </div>
    
    <div class="servo-control">
      <span class="servo-label">Servo 3</span>
      <div class="buttons">
        <button class="btn btn-rev3" onclick="sendCmd(3, 0)">◀◀◀</button>
        <button class="btn btn-rev2" onclick="sendCmd(3, 47)">◀◀</button>
        <button class="btn btn-rev1" onclick="sendCmd(3, 71)">◀</button>
        <button class="btn btn-stop" onclick="sendCmd(3, 94)">STOP</button>
        <button class="btn btn-fwd1" onclick="sendCmd(3, 117)">▶</button>
        <button class="btn btn-fwd2" onclick="sendCmd(3, 137)">▶▶</button>
        <button class="btn btn-fwd3" onclick="sendCmd(3, 180)">▶▶▶</button>
      </div>
      <div class="status">Position: <span id="pos3">94</span></div>
    </div>
    
    <div class="servo-control calibration">
      <span class="servo-label">⚙️ Calibration Point Neutre</span>
      <div class="trim-control">
        <span class="trim-label">Servo 1:</span>
        <button class="trim-btn" onclick="adjustTrim(1, -1)">−</button>
        <span class="trim-value" id="trim1">0</span>
        <button class="trim-btn" onclick="adjustTrim(1, 1)">+</button>
      </div>
      <div class="trim-control">
        <span class="trim-label">Servo 2:</span>
        <button class="trim-btn" onclick="adjustTrim(2, -1)">−</button>
        <span class="trim-value" id="trim2">0</span>
        <button class="trim-btn" onclick="adjustTrim(2, 1)">+</button>
      </div>
      <div class="trim-control">
        <span class="trim-label">Servo 3:</span>
        <button class="trim-btn" onclick="adjustTrim(3, -1)">−</button>
        <span class="trim-value" id="trim3">0</span>
        <button class="trim-btn" onclick="adjustTrim(3, 1)">+</button>
      </div>
      <div class="key-hint">Ajustez jusqu'à ce que le servo s'arrête complètement</div>
    </div>
    
    <div class="servo-control log-section">
      <span class="servo-label">📟 Serial Monitor</span>
      <div class="log-window" id="logWindow"></div>
      <div class="log-controls">
        <button class="log-btn log-btn-clear" onclick="clearLogs()">Clear</button>
        <button class="log-btn log-btn-pause" id="pauseBtn" onclick="togglePause()">Pause</button>
      </div>
    </div>
  </div>
  
  <script>
    let logPaused = false;
    let lastLogIndex = 0;
    function sendCmd(servo, value) {
      fetch('/servo?s=' + servo + '&v=' + value)
        .then(response => response.json())
        .then(data => {
          document.getElementById('pos1').textContent = data.pos1;
          document.getElementById('pos2').textContent = data.pos2;
          document.getElementById('pos3').textContent = data.pos3;
        });
    }
    
    function adjustTrim(servo, delta) {
      fetch('/trim?s=' + servo + '&d=' + delta)
        .then(response => response.json())
        .then(data => {
          document.getElementById('trim1').textContent = data.trim1;
          document.getElementById('trim2').textContent = data.trim2;
          document.getElementById('trim3').textContent = data.trim3;
        });
    }
    
    // Contrôle clavier
    document.addEventListener('keydown', function(e) {
      switch(e.key.toLowerCase()) {
        // Tous les servos
        case 'q': sendCmd('all', 0); break ;
        case 'w': sendCmd('all', 94); break ;
        case 'e': sendCmd('all', 180); break ;
        // Servo 1
        case 'a': sendCmd(1, 0); break ;
        case 's': sendCmd(1, 94); break ;
        case 'd': sendCmd(1, 180); break ;
        // Servo 2
        case 'z': sendCmd(2, 0); break ;
        case 'x': sendCmd(2, 94); break ;
        case 'c': sendCmd(2, 180); break ;
        // Servo 3 - Flèches
        case 'arrowleft': sendCmd(3, 0); e.preventDefault(); break ;
        case 'arrowdown': sendCmd(3, 94); e.preventDefault(); break ;
        case 'arrowright': sendCmd(3, 180); e.preventDefault(); break ;
      }
    });
    
    // Mise à jour initiale
    fetch('/status')
      .then(response => response.json())
      .then(data => {
        document.getElementById('pos1').textContent = data.pos1;
        document.getElementById('pos2').textContent = data.pos2;
        document.getElementById('pos3').textContent = data.pos3;
        document.getElementById('trim1').textContent = data.trim1;
        document.getElementById('trim2').textContent = data.trim2;
        document.getElementById('trim3').textContent = data.trim3;
      });
    
    function fetchLogs() {
      if (logPaused) return ;
      fetch('/logs')
        .then(response => response.json())
        .then(data => {
          if (data.index > lastLogIndex) {
            const logWindow = document.getElementById('logWindow');
            logWindow.textContent = data.logs;
            logWindow.scrollTop = logWindow.scrollHeight;
            lastLogIndex = data.index;
          }
        });
    }
    
    function clearLogs() {
      fetch('/clearlogs');
      document.getElementById('logWindow').textContent = '';
    }
    
    function togglePause() {
      logPaused = !logPaused;
      document.getElementById('pauseBtn').textContent = logPaused ? 'Resume' : 'Pause';
    }
    
    // Polling des logs toutes les 500ms
    setInterval(fetchLogs, 500);
    fetchLogs();
  </script>
</body>
</html>
)rawliteral";

void	handleRoot(void)
{
	server.send(200, "text/html", index_html);
}

void	handleServo(void)
{
	String	servoStr;
	int		value;
	int		servo;
	String	json;

	servoStr = server.arg("s");
	value = server.arg("v").toInt();
	// Limiter la valeur entre 0 et 180
	value = constrain(value, 0, 180);
	if (servoStr == "all")
	{
		pos1 = pos2 = pos3 = value;
		servo1.write(pos1 + trim1);
		servo2.write(pos2 + trim2);
		servo3.write(pos3 + trim3);
		webLog("All servos -> " + String(value));
	}
	else
	{
		servo = servoStr.toInt();
		switch (servo)
		{
		case 1:
			pos1 = value;
			servo1.write(pos1 + trim1);
			webLog("Servo 1 -> " + String(value));
			break ;
		case 2:
			pos2 = value;
			servo2.write(pos2 + trim2);
			webLog("Servo 2 -> " + String(value));
			break ;
		case 3:
			pos3 = value;
			servo3.write(pos3 + trim3);
			webLog("Servo 3 -> " + String(value));
			break ;
		}
	}
	// Réponse JSON avec les positions actuelles
	json = "{\"pos1\":" + String(pos1) + ",\"pos2\":" + String(pos2)
		+ ",\"pos3\":" + String(pos3) + "}";
	server.send(200, "application/json", json);
}

void	handleStatus(void)
{
	String json = "{\"pos1\":" + String(pos1) + ",\"pos2\":" + String(pos2)
		+ ",\"pos3\":" + String(pos3) +
		",\"trim1\":" + String(trim1) + ",\"trim2\":" + String(trim2)
			+ ",\"trim3\":" + String(trim3) + "}";
	server.send(200, "application/json", json);
}

void	handleTrim(void)
{
	int		servo;
	int		delta;
	String	json;

	servo = server.arg("s").toInt();
	delta = server.arg("d").toInt();
	switch (servo)
	{
	case 1:
		trim1 = constrain(trim1 + delta, -20, 20);
		if (pos1 == 94)
			servo1.write(94 + trim1); // Appliquer immédiatement si en stop
		break ;
	case 2:
		trim2 = constrain(trim2 + delta, -20, 20);
		if (pos2 == 94)
			servo2.write(94 + trim2);
		break ;
	case 3:
		trim3 = constrain(trim3 + delta, -20, 20);
		if (pos3 == 94)
			servo3.write(94 + trim3);
		break ;
	}
	json = "{\"trim1\":" + String(trim1) + ",\"trim2\":" + String(trim2)
		+ ",\"trim3\":" + String(trim3) + "}";
	server.send(200, "application/json", json);
}

void	handleLogs(void)
{
	String	escapedLogs;
	String	json;

	// Escape special characters for JSON
	escapedLogs = logBuffer;
	escapedLogs.replace("\\", "\\\\");
	escapedLogs.replace("\"", "\\\"");
	escapedLogs.replace("\n", "\\n");
	escapedLogs.replace("\r", "\\r");
	json = "{\"logs\":\"" + escapedLogs + "\",\"index\":" + String(logIndex)
		+ "}";
	server.send(200, "application/json", json);
}

void	handleClearLogs(void)
{
	logBuffer = "";
	logIndex++;
	webLog("Logs cleared");
	server.send(200, "text/plain", "OK");
}

int							redVal = 0;
int							greenVal = 0;
int							blueVal = 0;
#define PIX_NUM 238
#define LED_PIN 16

Adafruit_NeoPixel			strip = Adafruit_NeoPixel(PIX_NUM, LED_PIN,
				NEO_RGB);

static uint32_t	colorWheel(byte wheelPos)
{
	wheelPos = 255 - wheelPos;
	if (wheelPos < 85)
	{
		return (strip.Color(255 - wheelPos * 3, 0, wheelPos * 3));
	}
	if (wheelPos < 170)
	{
		wheelPos -= 85;
		return (strip.Color(0, wheelPos * 3, 255 - wheelPos * 3));
	}
	wheelPos -= 170;
	return (strip.Color(wheelPos * 3, 255 - wheelPos * 3, 0));
}

static void	ledSetAll(uint8_t r, uint8_t g, uint8_t b)
{
	for (int i = 0; i < PIX_NUM; i++)
	{
		strip.setPixelColor(i, strip.Color(r, g, b));
	}
	strip.show();
}

static void	ledApplyImmediate(void)
{
	strip.setBrightness(lightBrightness);
	if (!lightIsOn)
	{
		ledSetAll(0, 0, 0);
		return ;
	}
	if (currentEffectMode == EFFECT_SOLID)
	{
		ledSetAll(lightR, lightG, lightB);
	}
}

static void	ledUpdateEffectModeFromString(void)
{
	if (lightEffect == "rainbow")
		currentEffectMode = EFFECT_RAINBOW;
	else if (lightEffect == "pulse")
		currentEffectMode = EFFECT_PULSE;
	else if (lightEffect == "fire")
		currentEffectMode = EFFECT_FIRE;
	else
		currentEffectMode = EFFECT_SOLID;
}

static void	ledBootAnimationStartWithMode(bool leaveOnAfter)
{
	bootAnimPrevIsOn = lightIsOn;
	bootAnimPrevBrightness = lightBrightness;
	bootAnimPrevR = lightR;
	bootAnimPrevG = lightG;
	bootAnimPrevB = lightB;
	bootAnimPrevEffect = lightEffect;
	ledBootAnimLeaveOnAfter = leaveOnAfter;
	ledBootAnimActive = true;
	ledBootAnimLastStepMs = 0;
	ledBootAnimIndex = 0;
	setColor();
	bootAnimSolidR = (uint8_t)greenVal;
	bootAnimSolidG = (uint8_t)redVal;
	bootAnimSolidB = (uint8_t)blueVal;
	ledBootAnimColor = strip.Color(greenVal, redVal, blueVal);
	strip.setBrightness(bootAnimPrevBrightness);
	ledSetAll(0, 0, 0);
}

static void	ledBootAnimationStart(void)
{
	ledBootAnimationStartWithMode(false);
}

static void	ha_on_animation(void)
{
	ledBootAnimationStartWithMode(true);
}

static void	ledBootAnimationFinish(void)
{
	ledBootAnimActive = false;
	if (ledBootAnimLeaveOnAfter)
	{
		lightIsOn = true;
		lightBrightness = bootAnimPrevBrightness;
		lightR = bootAnimSolidR;
		lightG = bootAnimSolidG;
		lightB = bootAnimSolidB;
		lightEffect = "solid";
	}
	else
	{
		lightIsOn = bootAnimPrevIsOn;
		lightBrightness = bootAnimPrevBrightness;
		lightR = bootAnimPrevR;
		lightG = bootAnimPrevG;
		lightB = bootAnimPrevB;
		lightEffect = bootAnimPrevEffect;
	}
	ledBootAnimLeaveOnAfter = false;
	ledUpdateEffectModeFromString();
	ledApplyImmediate();
	lastEffectUpdateMs = 0;
	effectStep = 0;
	if (client.connected())
		mqttPublishLightState(true);
}

static bool	ledBootAnimationLoop(void)
{
	unsigned long	now;

	if (!ledBootAnimActive)
		return (false);
	now = millis();
	if (ledBootAnimLastStepMs != 0 && (now - ledBootAnimLastStepMs) < 10)
		return (true);
	ledBootAnimLastStepMs = now;
	if (ledBootAnimIndex >= PIX_NUM)
	{
		ledBootAnimationFinish();
		return (false);
	}
	strip.setPixelColor((int)ledBootAnimIndex, ledBootAnimColor);
	strip.show();
	ledBootAnimIndex++;
	return (true);
}

/*			MQTT -> Home Assistant Light			*/

static const char	*effectToString(void)
{
	if (!lightIsOn)
		return ("solid");
	if (currentEffectMode == EFFECT_RAINBOW)
		return ("rainbow");
	if (currentEffectMode == EFFECT_PULSE)
		return ("pulse");
	if (currentEffectMode == EFFECT_FIRE)
		return ("fire");
	return ("solid");
}

static void	mqttDiscoveryLight(void)
{
	String	topic;
	String	payload;

	topic = "homeassistant/light/";
	topic += mqttHaLightUniqueId;
	topic += "/config";
	payload = "{";
	payload += "\"name\":\"" + String(mqttHaLightName) + "\",";
	payload += "\"unique_id\":\"" + String(mqttHaLightUniqueId) + "\",";
	payload += "\"schema\":\"json\",";
	payload += "\"command_topic\":\"" + String(mqttLightCommandTopic) + "\",";
	payload += "\"state_topic\":\"" + String(mqttLightStateTopic) + "\",";
	payload += "\"availability_topic\":\"" + String(mqttAvailabilityTopic)
		+ "\",";
	payload += "\"payload_available\":\"online\",";
	payload += "\"payload_not_available\":\"offline\",";
	payload += "\"brightness\":true,";
	payload += "\"rgb\":true,";
	payload += "\"effect\":true,";
	payload += "\"effect_list\":[\"solid\",\"rainbow\",\"pulse\",\"fire\"],";
	payload += "\"device\":{";
	payload += "\"identifiers\":[\"" + String(mqttHaDeviceIdentifier) + "\"],";
	payload += "\"name\":\"" + String(mqttHaDeviceName) + "\",";
	payload += "\"model\":\"" + String(mqttHaDeviceModel) + "\",";
	payload += "\"manufacturer\":\"" + String(mqttHaDeviceManufacturer) + "\"";
	payload += "}}";
	client.publish(topic.c_str(), payload.c_str(), true);
}

static void	mqttDiscoveryBootAnimationButton(void)
{
	String	topic;
	String	payload;

	topic = "homeassistant/button/";
	topic += mqttHaBootAnimUniqueId;
	topic += "/config";
	payload = "{";
	payload += "\"name\":\"" + String(mqttHaBootAnimName) + "\",";
	payload += "\"unique_id\":\"" + String(mqttHaBootAnimUniqueId) + "\",";
	payload += "\"command_topic\":\"" + String(mqttBootAnimCommandTopic)
		+ "\",";
	payload += "\"payload_press\":\"" + String(mqttBootAnimPayloadPress)
		+ "\",";
	payload += "\"availability_topic\":\"" + String(mqttAvailabilityTopic)
		+ "\",";
	payload += "\"payload_available\":\"online\",";
	payload += "\"payload_not_available\":\"offline\",";
	payload += "\"device\":{";
	payload += "\"identifiers\":[\"" + String(mqttHaDeviceIdentifier) + "\"],";
	payload += "\"name\":\"" + String(mqttHaDeviceName) + "\",";
	payload += "\"model\":\"" + String(mqttHaDeviceModel) + "\",";
	payload += "\"manufacturer\":\"" + String(mqttHaDeviceManufacturer) + "\"";
	payload += "}}";
	client.publish(topic.c_str(), payload.c_str(), true);
}

static void	mqttApplyLightState(void)
{
	ledApplyImmediate();
	lastEffectUpdateMs = 0;
	effectStep = 0;
}

static void	mqttPublishLightState(bool retain)
{
	JsonObject	color;
	char		buffer[256];
	size_t		len;

	StaticJsonDocument<256> doc;
	doc["state"] = lightIsOn ? "ON" : "OFF";
	doc["brightness"] = lightBrightness;
	color = doc.createNestedObject("color");
	color["r"] = lightR;
	color["g"] = lightG;
	color["b"] = lightB;
	doc["effect"] = effectToString();
	len = serializeJson(doc, buffer, sizeof(buffer));
	if (len >= sizeof(buffer))
		len = sizeof(buffer) - 1;
	buffer[len] = '\0';
	client.publish(mqttLightStateTopic, buffer, retain);
	lastMqttStatePublishMs = millis();
}

static void	mqttHandleLightCommandJson(const char *payload)
{
	DeserializationError	err;
	const char				*state;
	JsonObject				color;
	const char				*effect;

	StaticJsonDocument<512> doc;
	err = deserializeJson(doc, payload);
	if (err)
		return ;
	if (doc.containsKey("state"))
	{
		state = doc["state"];
		if (state && strcmp(state, "ON") == 0)
			lightIsOn = true;
		else if (state && strcmp(state, "OFF") == 0)
			lightIsOn = false;
	}
	if (doc.containsKey("brightness"))
		lightBrightness = (uint8_t)doc["brightness"].as<int>();
	if (doc.containsKey("color"))
	{
		color = doc["color"].as<JsonObject>();
		if (color.containsKey("r"))
			lightR = (uint8_t)color["r"].as<int>();
		if (color.containsKey("g"))
			lightG = (uint8_t)color["g"].as<int>();
		if (color.containsKey("b"))
			lightB = (uint8_t)color["b"].as<int>();
	}
	if (doc.containsKey("effect"))
	{
		effect = doc["effect"];
		if (effect)
		{
			lightEffect = String(effect);
			ledUpdateEffectModeFromString();
		}
	}
	mqttApplyLightState();
	mqttPublishLightState(true);
}

static void	mqttCallback(char *topic, uint8_t *payload, unsigned int length)
{
	static char		msg[600];
	unsigned int	copyLen;

	copyLen = length;
	if (copyLen >= sizeof(msg))
		copyLen = sizeof(msg) - 1;
	memcpy(msg, payload, copyLen);
	msg[copyLen] = '\0';
	if (strcmp(topic, mqttLightCommandTopic) == 0)
		mqttHandleLightCommandJson(msg);
	else if (strcmp(topic, mqttBootAnimCommandTopic) == 0)
	{
		if (strcmp(msg, mqttBootAnimPayloadPress) == 0)
			ha_on_animation();
	}
}

static void	mqttConnectAndDiscover(void)
{
	client.setBufferSize(1024);
	client.setServer(mqttHost, mqttPort);
	client.setCallback(mqttCallback);
	while (!client.connected())
	{
		Serial.print("MQTT state: ");
		if (client.connect(mqttClientId, mqttAvailabilityTopic, 0, true,
				"offline"))
			Serial.println("OK");
		else
		{
			Serial.print("FAILED, state=");
			Serial.println(client.state());
			delay(1000);
		}
	}
	client.publish(mqttAvailabilityTopic, "online", true);
	mqttDiscoveryLight();
	mqttDiscoveryBootAnimationButton();
	client.subscribe(mqttLightCommandTopic);
	client.subscribe(mqttBootAnimCommandTopic);
	mqttPublishLightState(true);
}

static void	ledEffectsLoop(void)
{
	unsigned long	now;
	byte			p;
	uint8_t			phase;
	uint8_t			tri;
	uint16_t		scaled;
	uint8_t			r;
	uint8_t			g;
	uint8_t			b;

	now = millis();
	if (!lightIsOn)
		return ;
	if (now - lastEffectUpdateMs < 30)
		return ;
	lastEffectUpdateMs = now;
	strip.setBrightness(lightBrightness);
	switch (currentEffectMode)
	{
	case EFFECT_RAINBOW:
	{
		for (int i = 0; i < PIX_NUM; i++)
		{
			p = (byte)((i * 256 / PIX_NUM + effectStep) & 0xFF);
			strip.setPixelColor(i, colorWheel(p));
		}
		strip.show();
		effectStep = (effectStep + 2) & 0xFF;
		break ;
	}
	case EFFECT_PULSE:
	{
		// Triangle wave 0..255..0
		phase = (uint8_t)(effectStep & 0xFF);
		tri = phase < 128 ? (phase * 2) : (uint8_t)(255 - (phase - 128) * 2);
		scaled = (uint16_t)tri * (uint16_t)lightBrightness / 255;
		strip.setBrightness((uint8_t)scaled);
		ledSetAll(lightR, lightG, lightB);
		effectStep = (effectStep + 4) & 0xFF;
		break ;
	}
	case EFFECT_FIRE:
	{
		// Effet simple: flicker orange/rouge (non bloquant)
		r = (uint8_t)random(160, 256);
		g = (uint8_t)random(0, 90);
		b = (uint8_t)random(0, 20);
		ledSetAll(r, g, b);
		effectStep = (effectStep + 1) & 0xFF;
		break ;
	}
	case EFFECT_SOLID:
	default:
		ledSetAll(lightR, lightG, lightB);
		break ;
	}
}

void	setColor(void)
{
	redVal = 255;
	greenVal = 80;
	blueVal = 0;
}

void	beLed(void)
{
	int	i;

	i = 0;
	strip.begin();
	strip.setBrightness(128);
	strip.show();
	setColor();
	while (i <= PIX_NUM)
	{
		strip.setPixelColor(i, strip.Color(greenVal, redVal, blueVal));
		delay(10);
		strip.show();
		i++;
	}
}

void	setup(void)
{
	int			attempts;
	IPAddress	ip;

	// Désactiver le brownout detector
	WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0);
	Serial.begin(115200);
	Serial.println("\n=== Servo Test Kit ===");
	// Init LED strip (utilisé aussi par MQTT)
	strip.begin();
	strip.show();
	randomSeed(esp_random());
	// Configuration des servos
	ESP32PWM::allocateTimer(0);
	ESP32PWM::allocateTimer(1);
	ESP32PWM::allocateTimer(2);
	ESP32PWM::allocateTimer(3);
	servo1.setPeriodHertz(50);
	servo2.setPeriodHertz(50);
	servo3.setPeriodHertz(50);
	servo1.attach(SERVO1_PIN, 500, 2400);
	servo2.attach(SERVO2_PIN, 500, 2400);
	servo3.attach(SERVO3_PIN, 500, 2400);
	// Position initiale: stop (94 = point neutre)
	servo1.write(94 + trim1);
	servo2.write(94 + trim2);
	servo3.write(94 + trim3);
	// Connexion au WiFi avec timeout
	WiFi.begin(ssid, password);
	Serial.print("Connexion au WiFi");
	attempts = 0;
	while (WiFi.status() != WL_CONNECTED && attempts < 20)
	{
		delay(500);
		Serial.print(".");
		attempts++;
	}
	if (WiFi.status() == WL_CONNECTED)
	{
		Serial.println();
		Serial.print("Connecté! Adresse IP: ");
		Serial.println(WiFi.localIP());
		ip = WiFi.localIP();
	}
	else
	{
		// Fallback: créer un point d'accès
		Serial.println();
		Serial.println("Echec connexion WiFi - Création du point d'accès...");
		WiFi.disconnect();
		WiFi.softAP("ServoTestKit", "12345678");
		ip = WiFi.softAPIP();
		Serial.print("Point d'accès créé: ServoTestKit (mot de passe: 12345678)");
		Serial.println();
		Serial.print("Adresse IP: ");
		Serial.println(ip);
	}
	// Configuration du serveur web
	server.on("/", handleRoot);
	server.on("/servo", handleServo);
	server.on("/status", handleStatus);
	server.on("/trim", handleTrim);
	server.on("/logs", handleLogs);
	server.on("/clearlogs", handleClearLogs);
	server.begin();
	// Configuration OTA
	ArduinoOTA.setHostname("ServoTestKit");
	ArduinoOTA.onStart([]() {
		Serial.println("OTA: Début de la mise à jour...");
	});
	ArduinoOTA.onEnd([]() {
		Serial.println("\nOTA: Mise à jour terminée!");
	});
	ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
		Serial.printf("OTA: %u%%\r", (progress / (total / 100)));
	});
	ArduinoOTA.onError([](ota_error_t error) {
		Serial.printf("OTA Erreur[%u]: ", error);
		if (error == OTA_AUTH_ERROR)
			Serial.println("Auth Failed");
		else if (error == OTA_BEGIN_ERROR)
			Serial.println("Begin Failed");
		else if (error == OTA_CONNECT_ERROR)
			Serial.println("Connect Failed");
		else if (error == OTA_RECEIVE_ERROR)
			Serial.println("Receive Failed");
		else if (error == OTA_END_ERROR)
			Serial.println("End Failed");
	});
	ArduinoOTA.begin();
	Serial.println("Serveur web démarré!");
	Serial.println("OTA activé (hostname: ServoTestKit)");
	Serial.print("Ouvrez http://");
	Serial.println(ip);
	webLog("Servo Test Kit démarré");
	webLog("IP: " + ip.toString());
	beLed();
	lightIsOn = true;
	lightBrightness = 128;
	lightR = (uint8_t)greenVal;
	lightG = (uint8_t)redVal;
	lightB = (uint8_t)blueVal;
	lightEffect = "solid";
	ledUpdateEffectModeFromString();
	ledApplyImmediate();
	if (WiFi.status() == WL_CONNECTED)
		mqttConnectAndDiscover();
}

void	loop(void)
{
	ArduinoOTA.handle();
	server.handleClient();
	if (!ledBootAnimationLoop())
		ledEffectsLoop();
	if (WiFi.status() == WL_CONNECTED)
	{
		if (!client.connected())
			mqttConnectAndDiscover();
		client.loop();
		if (millis() - lastMqttStatePublishMs >= mqttStatePublishIntervalMs)
		{
			mqttPublishLightState(false);
		}
	}
}