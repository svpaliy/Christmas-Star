/*
  Sonoff Basic (ESP8266/ESP8285) + DS3231: вмикання за 5 хв до заходу сонця (Бартатів),
  вимикання у заданий час. Бібліотеки: лише ті, що входять до пакета ESP8266.

  DS3231: VCC->3V3, GND->GND, SDA->RX (GPIO3), SCL->TX (GPIO1)
  Wi-Fi: Sonoff-Star / OurStar1     Сторінка: http://192.168.4.1
*/
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <DNSServer.h>
#include <EEPROM.h>
#include <Wire.h>
#include <time.h>
#include <math.h>

const char* AP_SSID = "Sonoff-Star";
const char* AP_PASS = "OurStar1";      // WPA2 вимагає щонайменше 8 символів

const double LAT = 49.7997, LON = 23.8189;   // Бартатів
const int BEFORE_SUNSET_MIN = 5;

const uint8_t PIN_RELAY = 12, PIN_LED = 13, PIN_BTN = 0;
const uint8_t PIN_SDA = 3, PIN_SCL = 1;
const uint8_t RTC_ADDR = 0x68;

struct Config { uint32_t magic; uint16_t offMin; };
Config cfg;
const uint32_t MAGIC = 0x53544152;

ESP8266WebServer server(80);
DNSServer dns;

bool timeOk = false, relayOn = false, manual = false, manualState = false, lastSchedule = false;
uint32_t nowUtc = 0;
int sunsetMin = 0, onMin = 0;          // хвилини від півночі, місцевий час

// ---------- календар і літній час ----------
long daysFromCivil(int y, int m, int d) {   // днів від 1970-01-01
  y -= m <= 2;
  long era = y / 400;
  unsigned yoe = y - era * 400;
  unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097L + (long)doe - 719468L;
}
uint32_t toEpoch(int y, int mo, int d, int h, int mi, int s) {
  return (uint32_t)daysFromCivil(y, mo, d) * 86400UL + h * 3600UL + mi * 60UL + s;
}
// Україна: з останньої неділі березня до останньої неділі жовтня, о 01:00 UTC
bool isDst(uint32_t utc) {
  time_t v = utc; struct tm t; gmtime_r(&v, &t);
  int y = t.tm_year + 1900;
  int mar = 31 - (daysFromCivil(y, 3, 31) + 4) % 7;    // 0 = неділя
  int oct = 31 - (daysFromCivil(y, 10, 31) + 4) % 7;
  return utc >= toEpoch(y, 3, mar, 1, 0, 0) && utc < toEpoch(y, 10, oct, 1, 0, 0);
}
long tzOffset(uint32_t utc) { return isDst(utc) ? 10800 : 7200; }

// ---------- DS3231 (зберігає UTC) ----------
uint8_t bcd2dec(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
uint8_t dec2bcd(uint8_t v) { return ((v / 10) << 4) | (v % 10); }

int rtcStatus() {
  Wire.beginTransmission(RTC_ADDR); Wire.write(0x0F);
  if (Wire.endTransmission() != 0 || Wire.requestFrom(RTC_ADDR, (uint8_t)1) != 1) return -1;
  return Wire.read();
}
bool rtcRead(uint32_t &utc) {
  int st = rtcStatus();
  if (st < 0 || (st & 0x80)) return false;   // немає зв'язку або годинник зупинявся
  Wire.beginTransmission(RTC_ADDR); Wire.write(0x00);
  if (Wire.endTransmission() != 0 || Wire.requestFrom(RTC_ADDR, (uint8_t)7) != 7) return false;
  int s = bcd2dec(Wire.read() & 0x7F), mi = bcd2dec(Wire.read()), h = bcd2dec(Wire.read() & 0x3F);
  Wire.read();                               // день тижня
  int d = bcd2dec(Wire.read()), mo = bcd2dec(Wire.read() & 0x1F), y = 2000 + bcd2dec(Wire.read());
  if (y < 2025 || mo < 1 || mo > 12 || d < 1 || d > 31) return false;
  utc = toEpoch(y, mo, d, h, mi, s);
  return true;
}
bool rtcWrite(uint32_t utc) {
  time_t v = utc; struct tm t; gmtime_r(&v, &t);
  Wire.beginTransmission(RTC_ADDR); Wire.write(0x00);
  Wire.write(dec2bcd(t.tm_sec)); Wire.write(dec2bcd(t.tm_min)); Wire.write(dec2bcd(t.tm_hour));
  Wire.write(dec2bcd(t.tm_wday + 1)); Wire.write(dec2bcd(t.tm_mday));
  Wire.write(dec2bcd(t.tm_mon + 1)); Wire.write(dec2bcd(t.tm_year % 100));
  if (Wire.endTransmission() != 0) return false;
  int st = rtcStatus();
  if (st < 0) return false;
  Wire.beginTransmission(RTC_ADDR); Wire.write(0x0F); Wire.write(st & 0x7F);   // скинути OSF
  return Wire.endTransmission() == 0;
}

// ---------- захід сонця (алгоритм NOAA), хвилини UTC ----------
double sunsetUtcMin(int dayOfYear) {
  double g = 2 * PI / 365.0 * (dayOfYear + 0.5);   // dayOfYear з 0
  double eq = 229.18 * (0.000075 + 0.001868 * cos(g) - 0.032077 * sin(g)
              - 0.014615 * cos(2 * g) - 0.040849 * sin(2 * g));
  double dec = 0.006918 - 0.399912 * cos(g) + 0.070257 * sin(g) - 0.006758 * cos(2 * g)
              + 0.000907 * sin(2 * g) - 0.002697 * cos(3 * g) + 0.00148 * sin(3 * g);
  double lat = LAT * PI / 180;
  double ha = acos(cos(90.833 * PI / 180) / (cos(lat) * cos(dec)) - tan(lat) * tan(dec)) * 180 / PI;
  return 720 - 4 * (LON - ha) - eq;
}

// ---------- логіка реле ----------
void setRelay(bool on) { relayOn = on; digitalWrite(PIN_RELAY, on ? HIGH : LOW); }

void update() {
  timeOk = rtcRead(nowUtc);
  bool schedule = false;
  if (timeOk) {
    time_t v = nowUtc + tzOffset(nowUtc); struct tm t; gmtime_r(&v, &t);
    sunsetMin = (int)lround(sunsetUtcMin(t.tm_yday)) + tzOffset(nowUtc) / 60;
    onMin = sunsetMin - BEFORE_SUNSET_MIN;
    int m = t.tm_hour * 60 + t.tm_min, off = cfg.offMin;
    if (off < 720) schedule = (m >= onMin || m < off);   // вимкнення після півночі
    else           schedule = (m >= onMin && m < off);
  }
  if (schedule != lastSchedule) manual = false;          // ручний режим діє до наступної події
  lastSchedule = schedule;
  setRelay(manual ? manualState : schedule);
}

// ---------- вебсторінка ----------
const char PAGE[] PROGMEM = R"HTML(<!DOCTYPE html><html lang="uk"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Наша зірка</title>
<style>
body{margin:0;min-height:100vh;font-family:Georgia,serif;color:#fff6df;text-align:center;
background:radial-gradient(circle at 50% 0,#274a7a,#0d1c3d 55%,#07102a) fixed}
.bulbs{display:flex;justify-content:space-around;border-top:2px solid #2f6b45}
.bulbs i{width:11px;height:17px;border-radius:50%;background:#e8473f;box-shadow:0 0 12px currentColor;color:#e8473f}
.bulbs i:nth-child(3n+2){background:#ffd166;color:#ffd166}.bulbs i:nth-child(3n){background:#5ad1a0;color:#5ad1a0}
main{position:relative;max-width:360px;margin:auto;padding:12px 16px 150px}
h1{margin:8px;font-weight:400}.star{font-size:56px;color:#ffd166;text-shadow:0 0 24px #ffd166}
#clock{font-size:44px}section{background:#0b1a36d9;border:1px solid #d9b45a;border-radius:14px;padding:14px;margin:12px 0}
button,input{font:inherit;padding:10px;margin:5px;border-radius:8px;border:0}
button{background:#b8312f;color:#fff;cursor:pointer}
.snow{position:fixed;top:-20px;pointer-events:none;animation:fall linear infinite}
@keyframes fall{to{transform:translateY(105vh)}}
@media(prefers-reduced-motion:reduce){.snow{display:none}}
svg{position:fixed;bottom:0;left:0;width:100%;height:130px;z-index:-1}
</style></head><body>
<svg viewBox="0 0 360 130" preserveAspectRatio="xMidYMax slice">
<path fill="#123d33" d="M45 20L10 110H80ZM315 35L285 110H345ZM95 55L70 110H120ZM260 65L240 110H282Z"/>
<path fill="#dfeaf7" d="M0 105Q90 85 180 108T360 100V130H0Z"/></svg>
<div class="bulbs"><i></i><i></i><i></i><i></i><i></i><i></i><i></i><i></i><i></i></div>
<main><div class="star">&#9733;</div><h1>Наша зірка</h1>
<div id="clock">--:--</div><p id="info">Завантаження…</p>
<section><button onclick="send('/toggle')">Увімкнути / вимкнути зараз</button></section>
<section>Вимикати о<br><input type="time" id="off"><button onclick="send('/off','t='+off.value)">Зберегти</button></section>
<section>Годинник<br><button onclick="sync()">Взяти час із цього пристрою</button><br>
<input type="datetime-local" id="dt"><button onclick="send('/time','local='+dt.value)">Встановити вручну</button></section>
<p id="msg" role="status"></p></main>
<script>
const off=document.getElementById('off'),dt=document.getElementById('dt');
const $=i=>document.getElementById(i);
let filled=false;
const load=async()=>{try{const s=await(await fetch('/status')).json();
$('clock').textContent=s.time;
$('info').innerHTML=s.ok?s.date+'<br>Захід сонця '+s.sunset+', вмикання '+s.on+'<br>Світло '+(s.relay?'увімкнене':'вимкнене'):'Годинник не налаштований. Встановіть час нижче.';
if(!filled){off.value=s.off;filled=true}}catch(e){$('info').textContent='Немає зв’язку з пристроєм'}};
const send=async(u,b)=>{try{const r=await fetch(u,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:b||''});
$('msg').textContent=await r.text()}catch(e){$('msg').textContent='Не вдалося надіслати. Перевірте Wi-Fi.'}load()};
const sync=()=>send('/time','epoch='+Math.round(Date.now()/1000));
for(let i=0;i<30;i++){const f=document.createElement('span');f.className='snow';f.textContent='❄';
f.style.cssText='left:'+Math.random()*98+'vw;font-size:'+(8+Math.random()*12)+'px;animation-duration:'+(7+Math.random()*9)+'s;animation-delay:-'+Math.random()*15+'s';
document.body.appendChild(f)}
load();setInterval(load,2000);
</script></body></html>)HTML";

String hhmm(int m) {
  m = (m + 1440) % 1440;
  char b[6]; snprintf(b, sizeof(b), "%02d:%02d", m / 60, m % 60);
  return b;
}
void reply(int code, const char* text) { server.send(code, "text/plain; charset=utf-8", text); }

void handleStatus() {
  update();
  String clock = "--:--", date = "";
  if (timeOk) {
    time_t v = nowUtc + tzOffset(nowUtc); struct tm t; gmtime_r(&v, &t);
    char b[12];
    clock = hhmm(t.tm_hour * 60 + t.tm_min);
    snprintf(b, sizeof(b), "%02d.%02d.%04d", t.tm_mday, t.tm_mon + 1, t.tm_year + 1900);
    date = b;
  }
  String j = "{\"ok\":" + String(timeOk ? "true" : "false") + ",\"time\":\"" + clock +
             "\",\"date\":\"" + date + "\",\"sunset\":\"" + hhmm(sunsetMin) +
             "\",\"on\":\"" + hhmm(onMin) + "\",\"off\":\"" + hhmm(cfg.offMin) +
             "\",\"relay\":" + (relayOn ? "true" : "false") + "}";
  server.send(200, "application/json", j);
}

void handleTime() {
  uint32_t utc = 0;
  if (server.hasArg("epoch")) {
    utc = strtoul(server.arg("epoch").c_str(), nullptr, 10);
  } else {
    int y, mo, d, h, mi;
    if (sscanf(server.arg("local").c_str(), "%d-%d-%dT%d:%d", &y, &mo, &d, &h, &mi) == 5) {
      uint32_t local = toEpoch(y, mo, d, h, mi, 0);
      utc = local - 7200;
      if (isDst(utc)) utc = local - 10800;
    }
  }
  if (utc < 1735689600UL) return reply(400, "Вкажіть правильну дату і час");
  if (!rtcWrite(utc)) return reply(500, "DS3231 не відповідає. Перевірте проводи.");
  manual = false;
  update();
  reply(200, "Час збережено");
}

void handleOff() {
  int h, m;
  if (sscanf(server.arg("t").c_str(), "%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59)
    return reply(400, "Вкажіть час вимкнення");
  cfg.offMin = h * 60 + m;
  EEPROM.put(0, cfg);
  if (!EEPROM.commit()) return reply(500, "Не вдалося зберегти");
  manual = false;
  update();
  reply(200, "Час вимкнення збережено");
}

void toggle() { manualState = !relayOn; manual = true; setRelay(manualState); }

void setup() {
  pinMode(PIN_RELAY, OUTPUT); digitalWrite(PIN_RELAY, LOW);
  pinMode(PIN_LED, OUTPUT);   digitalWrite(PIN_LED, HIGH);
  pinMode(PIN_BTN, INPUT_PULLUP);
  // Serial не використовується: GPIO1 і GPIO3 зайняті під I2C
  Wire.begin(PIN_SDA, PIN_SCL);
  Wire.setClockStretchLimit(1500);

  EEPROM.begin(sizeof(Config));
  EEPROM.get(0, cfg);
  if (cfg.magic != MAGIC || cfg.offMin >= 1440) cfg = {MAGIC, 22 * 60};

  WiFi.persistent(false);
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  dns.start(53, "*", WiFi.softAPIP());

  server.on("/", [] { server.send_P(200, "text/html; charset=utf-8", PAGE); });
  server.on("/status", handleStatus);
  server.on("/time", HTTP_POST, handleTime);
  server.on("/off", HTTP_POST, handleOff);
  server.on("/toggle", HTTP_POST, [] { toggle(); reply(200, relayOn ? "Увімкнено" : "Вимкнено"); });
  server.onNotFound([] {
    server.sendHeader("Location", "http://192.168.4.1/");
    server.send(302, "text/plain", "");
  });
  server.begin();
}

void loop() {
  dns.processNextRequest();
  server.handleClient();

  static uint32_t lastUpdate = 0, pressed = 0;
  static bool handled = false;

  if (digitalRead(PIN_BTN) == LOW) {                  // кнопка на корпусі
    if (!pressed) pressed = millis();
    if (!handled && millis() - pressed > 50) { toggle(); handled = true; }
  } else { pressed = 0; handled = false; }

  if (millis() - lastUpdate >= 1000) { lastUpdate = millis(); update(); }

  // синій/зелений LED блимає, якщо час не налаштовано
  digitalWrite(PIN_LED, (!timeOk && (millis() / 500) % 2) ? LOW : HIGH);
}
