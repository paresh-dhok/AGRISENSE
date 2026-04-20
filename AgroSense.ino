/*
 * AgroSense Handheld Soil Module v1.0
 * Captive Portal + WiFi Manager + NPK ML Prediction
 * HTML embedded in PROGMEM — no LittleFS plugin needed
 *
 * FIRST BOOT:
 * Connect phone to WiFi: "AgroSense Handheld Module" (no password)
 * Open browser: http://192.168.4.1
 *
 * AFTER WIFI SETUP:
 * Access at: http://agrisense.local  or the IP shown in Serial Monitor
 */

#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include "model_N.h"
#include "model_P.h"
#include "model_K.h"

// ── DEFAULT CONSTANTS ─────────────────────────────────────────
#define DEFAULT_TS_KEY  "DWH46DR0JBES4AGS"
#define AP_SSID         "AgroSense Handheld Module"
#define HOSTNAME        "agrisense"
#define WIFI_RETRY_MAX  3
#define CHATBOT_URL     "https://field-monitor-dashboard-git-main-paresh-dhoks-projects.vercel.app/"

// ── RS485 PINS ────────────────────────────────────────────────
#define RE_DE_PIN 4
#define RX_PIN    16
#define TX_PIN    17
HardwareSerial rs485(2);

// ── SCALER VALUES — paste yours from train.py ─────────────────
// Feature order: [0]=Temp [1]=Moisture [2]=pH [3]=EC_uScm
float SCALER_MIN[4]   = {8.8257f,  14.2580f, 3.5048f, 238.1892f};
float SCALER_RANGE[4] = {34.8498f, 85.7238f, 6.4303f, 6382.7724f};

// ── GLOBALS ───────────────────────────────────────────────────
Preferences prefs;
WebServer   server(80);
Model_N modelN; Model_P modelP; Model_K modelK;

bool   apMode   = false;
String savedSSID, savedPass;
String tsKey    = DEFAULT_TS_KEY;

float lastTemp=0, lastMoist=0, lastPH=0, lastEC=0;
float lastN=0, lastP=0, lastK=0;
bool  sensorOK = false;

unsigned long lastReadMs    = 0;
unsigned long lastUploadMs  = 0;   // ← RESTORED: tracks auto-upload timing
unsigned long lastUploadTime = 0;  // ← tracks when last successful upload happened

const unsigned long READ_INTERVAL   = 4000;
const unsigned long UPLOAD_INTERVAL = 16000;  // ThingSpeak free tier minimum

// ── EMBEDDED HTML ─────────────────────────────────────────────
const char HTML_PAGE[] PROGMEM =
"<!DOCTYPE html><html lang='en'><head>"
"<meta charset='UTF-8'>"
"<meta name='viewport' content='width=device-width,initial-scale=1.0'>"
"<title>AgroSense Setup</title>"
"<style>"
"@import url('https://fonts.googleapis.com/css2?family=DM+Mono:wght@400;500&family=Syne:wght@400;600;700;800&display=swap');"
":root{--soil:#2C1810;--leaf:#4A7C59;--leaf-light:#6BAE7C;--sprout:#8BC34A;--cream:#F5F0E8;--accent:#D4A853;--danger:#C0392B;--mono:'DM Mono',monospace;--display:'Syne',sans-serif}"
"*{margin:0;padding:0;box-sizing:border-box}"
"body{font-family:var(--display);background:var(--soil);color:var(--cream);min-height:100vh;overflow-x:hidden}"
"body::before{content:'';position:fixed;inset:0;background:radial-gradient(ellipse at 20% 20%,rgba(74,124,89,.15) 0%,transparent 50%),radial-gradient(ellipse at 80% 80%,rgba(212,168,83,.1) 0%,transparent 50%);pointer-events:none;z-index:0}"
".wrapper{position:relative;z-index:1;max-width:480px;margin:0 auto;padding:24px 16px 48px}"
".header{text-align:center;padding:28px 0 24px;animation:fadeDown .6s ease both}"
".logo-mark{display:inline-flex;align-items:center;justify-content:center;width:60px;height:60px;background:linear-gradient(135deg,var(--leaf),var(--sprout));border-radius:16px;margin-bottom:14px;box-shadow:0 8px 28px rgba(74,124,89,.4)}"
".logo-mark svg{width:32px;height:32px}"
"h1{font-size:26px;font-weight:800;letter-spacing:-.5px}"
"h1 span{color:var(--sprout)}"
".brand-row{display:flex;align-items:center;justify-content:center;gap:10px;flex-wrap:wrap}"
".chatbot-link{display:inline-flex;align-items:center;gap:6px;padding:6px 10px;border-radius:999px;border:1px solid rgba(139,195,74,.4);background:rgba(139,195,74,.08);color:var(--sprout);font-size:10px;letter-spacing:.7px;text-transform:uppercase;font-family:var(--mono);text-decoration:none}"
".header p{font-size:12px;color:rgba(245,240,232,.45);margin-top:5px;font-family:var(--mono);letter-spacing:.5px}"
".status-pill{display:inline-flex;align-items:center;gap:7px;background:rgba(255,255,255,.06);border:1px solid rgba(255,255,255,.1);border-radius:100px;padding:6px 14px;font-family:var(--mono);font-size:11px;color:rgba(245,240,232,.55);margin-top:10px}"
".status-dot{width:6px;height:6px;border-radius:50%;background:var(--sprout);animation:pulse 2s infinite}"
".tabs{display:flex;background:rgba(255,255,255,.04);border:1px solid rgba(255,255,255,.08);border-radius:14px;padding:4px;margin-bottom:18px;animation:fadeUp .6s .1s ease both}"
".tab-btn{flex:1;padding:9px 6px;border:none;background:transparent;color:rgba(245,240,232,.4);font-family:var(--display);font-size:12px;font-weight:600;border-radius:10px;cursor:pointer;transition:all .25s}"
".tab-btn.active{background:var(--leaf);color:var(--cream);box-shadow:0 4px 12px rgba(74,124,89,.35)}"
".panel{display:none;animation:fadeUp .35s ease both}"
".panel.active{display:block}"
".card{background:rgba(255,255,255,.05);border:1px solid rgba(255,255,255,.09);border-radius:16px;padding:20px;margin-bottom:12px;position:relative;overflow:hidden}"
".card::before{content:'';position:absolute;top:0;left:0;right:0;height:1px;background:linear-gradient(90deg,transparent,rgba(255,255,255,.15),transparent)}"
".card-title{font-size:10px;font-weight:600;font-family:var(--mono);letter-spacing:2px;text-transform:uppercase;color:var(--accent);margin-bottom:14px;display:flex;align-items:center;gap:8px}"
".card-title::before{content:'';display:block;width:3px;height:12px;background:var(--accent);border-radius:2px}"
".field{margin-bottom:12px}"
".field label{display:block;font-size:11px;font-family:var(--mono);color:rgba(245,240,232,.45);margin-bottom:6px;letter-spacing:.5px}"
".field input{width:100%;background:rgba(0,0,0,.25);border:1px solid rgba(255,255,255,.1);border-radius:10px;padding:11px 13px;font-family:var(--mono);font-size:14px;color:var(--cream);transition:all .2s;outline:none;-webkit-appearance:none}"
".field input:focus{border-color:var(--leaf-light);box-shadow:0 0 0 3px rgba(107,174,124,.15);background:rgba(0,0,0,.35)}"
".field input::placeholder{color:rgba(245,240,232,.2)}"
".pwd-wrap{position:relative}"
".pwd-wrap input{padding-right:42px}"
".pwd-toggle{position:absolute;right:11px;top:50%;transform:translateY(-50%);background:none;border:none;cursor:pointer;color:rgba(245,240,232,.35);padding:4px}"
".btn{width:100%;padding:13px;border:none;border-radius:11px;font-family:var(--display);font-size:14px;font-weight:700;cursor:pointer;transition:all .2s}"
".btn-primary{background:linear-gradient(135deg,var(--leaf),#3d6b4a);color:#fff;box-shadow:0 6px 20px rgba(74,124,89,.35)}"
".btn-primary:hover{transform:translateY(-1px)}"
".btn-secondary{background:rgba(255,255,255,.06);border:1px solid rgba(255,255,255,.12);color:var(--cream);margin-top:8px}"
".btn-danger{background:rgba(192,57,43,.15);border:1px solid rgba(192,57,43,.3);color:#E74C3C;margin-top:8px}"
".config-row{display:flex;justify-content:space-between;align-items:center;padding:9px 0;border-bottom:1px solid rgba(255,255,255,.06)}"
".config-row:last-child{border-bottom:none;padding-bottom:0}"
".config-label{font-size:11px;font-family:var(--mono);color:rgba(245,240,232,.4);text-transform:uppercase;letter-spacing:1px}"
".config-value{font-size:12px;font-family:var(--mono);color:var(--cream);text-align:right;max-width:220px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}"
".readings-grid{display:grid;grid-template-columns:1fr 1fr;gap:10px}"
".reading-tile{background:rgba(0,0,0,.2);border:1px solid rgba(255,255,255,.07);border-radius:11px;padding:13px 10px;text-align:center}"
".reading-tile.npk{background:rgba(74,124,89,.08);border-color:rgba(74,124,89,.2)}"
".reading-icon{font-size:18px;margin-bottom:5px;display:block}"
".reading-val{font-size:20px;font-weight:800;color:var(--cream);line-height:1;font-family:var(--mono)}"
".reading-val.loading{font-size:13px;color:rgba(245,240,232,.25);animation:blink 1.5s infinite}"
".reading-unit{font-size:10px;font-family:var(--mono);color:rgba(245,240,232,.35);margin-top:3px}"
".reading-name{font-size:9px;font-family:var(--mono);color:rgba(245,240,232,.4);margin-top:4px;text-transform:uppercase;letter-spacing:1px}"
".refresh-row{display:flex;align-items:center;justify-content:space-between;margin-bottom:10px}"
".refresh-btn{background:rgba(255,255,255,.06);border:1px solid rgba(255,255,255,.1);border-radius:8px;padding:6px 12px;font-family:var(--mono);font-size:11px;color:rgba(245,240,232,.6);cursor:pointer;transition:all .2s;display:flex;align-items:center;gap:5px}"
".refresh-btn.spinning svg{animation:spin .8s linear infinite}"
".refresh-btn:disabled{opacity:.4;cursor:not-allowed}"
".cooldown{font-size:10px;font-family:var(--mono);color:rgba(245,240,232,.45);padding:4px 8px;border:1px dashed rgba(255,255,255,.14);border-radius:8px}"
".cooldown.ready{color:var(--sprout);border-color:rgba(139,195,74,.4)}"
".last-update{font-size:10px;font-family:var(--mono);color:rgba(245,240,232,.25)}"
".info-box{background:rgba(212,168,83,.08);border:1px solid rgba(212,168,83,.2);border-radius:9px;padding:11px 13px;font-size:11px;font-family:var(--mono);color:rgba(212,168,83,.8);line-height:1.6;margin-bottom:12px}"
".toast{position:fixed;bottom:24px;left:50%;transform:translateX(-50%) translateY(80px);background:var(--leaf);color:#fff;padding:11px 22px;border-radius:100px;font-size:13px;font-weight:600;white-space:nowrap;transition:transform .35s cubic-bezier(.34,1.56,.64,1);z-index:999;box-shadow:0 8px 28px rgba(0,0,0,.3)}"
".toast.show{transform:translateX(-50%) translateY(0)}"
".toast.error{background:var(--danger)}"
".overlay{display:none;position:fixed;inset:0;background:rgba(44,24,16,.92);backdrop-filter:blur(8px);z-index:100;align-items:center;justify-content:center;flex-direction:column;gap:20px}"
".overlay.show{display:flex}"
".spinner{width:44px;height:44px;border:3px solid rgba(255,255,255,.1);border-top-color:var(--leaf-light);border-radius:50%;animation:spin .8s linear infinite}"
".overlay-text{font-family:var(--mono);font-size:13px;color:rgba(245,240,232,.6);text-align:center;line-height:1.8}"
".overlay-text strong{display:block;font-size:15px;color:var(--cream);margin-bottom:4px;font-family:var(--display)}"
".ts-link{display:flex;align-items:center;justify-content:center;gap:7px;padding:11px;background:rgba(0,123,255,.08);border:1px solid rgba(0,123,255,.2);border-radius:10px;color:#64B5F6;font-family:var(--mono);font-size:11px;text-decoration:none;margin-top:8px}"
"@keyframes fadeDown{from{opacity:0;transform:translateY(-16px)}to{opacity:1;transform:translateY(0)}}"
"@keyframes fadeUp{from{opacity:0;transform:translateY(16px)}to{opacity:1;transform:translateY(0)}}"
"@keyframes pulse{0%,100%{opacity:1}50%{opacity:.3}}"
"@keyframes blink{0%,100%{opacity:.25}50%{opacity:.6}}"
"@keyframes spin{to{transform:rotate(360deg)}}"
"</style></head><body>"
"<div class='wrapper'>"
"<div class='header'>"
"<div class='logo-mark'><svg viewBox='0 0 36 36' fill='none'>"
"<path d='M18 4C18 4 8 12 8 20C8 25.52 12.48 30 18 30C23.52 30 28 25.52 28 20C28 12 18 4 18 4Z' fill='white' fill-opacity='0.9'/>"
"<path d='M18 14V26M14 18L18 14L22 18' stroke='#4A7C59' stroke-width='2.5' stroke-linecap='round' stroke-linejoin='round'/>"
"</svg></div>"
"<div class='brand-row'><h1>Agri<span>Sense</span></h1>"
"<a href='" CHATBOT_URL "' target='_blank' class='chatbot-link'>Live Chatbot</a></div>"
"<p>HANDHELD SOIL MODULE &middot; SETUP INTERFACE</p>"
"<div class='status-pill'><span class='status-dot'></span><span>Configuration Portal Active</span></div>"
"</div>"
"<div class='tabs'>"
"<button class='tab-btn active' onclick=\"switchTab('wifi')\">WiFi</button>"
"<button class='tab-btn' onclick=\"switchTab('thingspeak')\">ThingSpeak</button>"
"<button class='tab-btn' onclick=\"switchTab('readings')\">Live Data</button>"
"<button class='tab-btn' onclick=\"switchTab('system')\">System</button>"
"</div>"

// ── WiFi Panel ─────────────────────────────────────────────────
"<div class='panel active' id='panel-wifi'>"
"<div class='card'><div class='card-title'>Current Connection</div>"
"<div class='config-row'><span class='config-label'>Status</span><span class='config-value' id='wifi-st' style='color:var(--sprout)'>Loading...</span></div>"
"<div class='config-row'><span class='config-label'>SSID</span><span class='config-value' id='cur-ssid'>-</span></div>"
"<div class='config-row'><span class='config-label'>IP Address</span><span class='config-value' id='cur-ip'>-</span></div>"
"<div class='config-row'><span class='config-label'>Signal</span><span class='config-value' id='cur-rssi'>-</span></div>"
"</div>"
"<div class='card'><div class='card-title'>Change WiFi Network</div>"
"<div class='info-box'>Enter the WiFi credentials you want AgroSense to connect to. The device will reboot and the hotspot will turn off.</div>"
"<div class='field'><label>NETWORK NAME (SSID)</label>"
"<input type='text' id='new-ssid' placeholder='e.g. Paresh Phone' autocomplete='off' autocorrect='off' autocapitalize='off'></div>"
"<div class='field'><label>PASSWORD</label>"
"<div class='pwd-wrap'><input type='password' id='new-pass' placeholder='WiFi password'>"
"<button class='pwd-toggle' onclick=\"tp('new-pass')\">&#128065;</button></div></div>"
"<button class='btn btn-primary' onclick='saveWifi()'>Connect to Network</button>"
"<button class='btn btn-secondary' onclick='clearWifi()'>Clear Saved WiFi</button>"
"</div></div>"

// ── ThingSpeak Panel ───────────────────────────────────────────
"<div class='panel' id='panel-thingspeak'>"
"<div class='card'><div class='card-title'>Current API Key</div>"
"<div class='config-row'><span class='config-label'>Write Key</span><span class='config-value' id='cur-tskey'>Loading...</span></div>"
"<div class='config-row'><span class='config-label'>Last Upload</span><span class='config-value' id='last-up'>-</span></div>"
"</div>"
"<div class='card'><div class='card-title'>Update API Settings</div>"
"<div class='info-box'>Default key DWH46DR0JBES4AGS is pre-loaded. Update only if you change your ThingSpeak channel.</div>"
"<div class='field'><label>THINGSPEAK WRITE API KEY</label>"
"<input type='text' id='new-tskey' placeholder='e.g. DWH46DR0JBES4AGS' maxlength='16' oninput='this.value=this.value.toUpperCase()'></div>"
"<button class='btn btn-primary' onclick='saveTS()'>Save API Key</button>"
"<button class='btn btn-danger' onclick='resetTS()'>Reset to Default Key</button>"
"</div>"
"<a href='https://thingspeak.mathworks.com' target='_blank' class='ts-link'>Open ThingSpeak Dashboard</a>"
"</div>"

// ── Readings Panel ─────────────────────────────────────────────
"<div class='panel' id='panel-readings'>"
"<div class='card'>"
"<div class='refresh-row'>"
"<div class='card-title' style='margin-bottom:0'>Sensor Readings</div>"
"<button class='refresh-btn' id='ref-btn' onclick='logData()'>"
"<svg width='12' height='12' viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='2.5'>"
"<polyline points='23 4 23 10 17 10'/><path d='M20.49 15a9 9 0 1 1-2.12-9.36L23 10'/></svg>"
"Add Log Data</button>"
"<span class='cooldown ready' id='log-cd'>Ready now</span>"
"</div>"
"<div class='last-update' id='upd-time' style='margin-bottom:12px'>Not loaded yet — tap Add Log Data</div>"
"<div class='readings-grid'>"
"<div class='reading-tile'><span class='reading-icon'>&#127777;</span><div class='reading-val loading' id='r-t'>...</div><div class='reading-unit'>deg C</div><div class='reading-name'>Temperature</div></div>"
"<div class='reading-tile'><span class='reading-icon'>&#128167;</span><div class='reading-val loading' id='r-m'>...</div><div class='reading-unit'>%</div><div class='reading-name'>Moisture</div></div>"
"<div class='reading-tile'><span class='reading-icon'>&#9879;</span><div class='reading-val loading' id='r-ph'>...</div><div class='reading-unit'>pH</div><div class='reading-name'>Acidity</div></div>"
"<div class='reading-tile'><span class='reading-icon'>&#9889;</span><div class='reading-val loading' id='r-ec'>...</div><div class='reading-unit'>uS/cm</div><div class='reading-name'>Conductivity</div></div>"
"<div class='reading-tile npk'><span class='reading-icon'>&#127807;</span><div class='reading-val loading' id='r-n'>...</div><div class='reading-unit'>kg/ha</div><div class='reading-name'>Nitrogen (pred)</div></div>"
"<div class='reading-tile npk'><span class='reading-icon'>&#127807;</span><div class='reading-val loading' id='r-p'>...</div><div class='reading-unit'>kg/ha</div><div class='reading-name'>Phosphorus (pred)</div></div>"
"<div class='reading-tile npk' style='grid-column:span 2'><span class='reading-icon'>&#127806;</span><div class='reading-val loading' id='r-k'>...</div><div class='reading-unit'>kg/ha</div><div class='reading-name'>Potassium (pred)</div></div>"
"</div></div></div>"

// ── System Panel ───────────────────────────────────────────────
"<div class='panel' id='panel-system'>"
"<div class='card'><div class='card-title'>Device Info</div>"
"<div class='config-row'><span class='config-label'>Firmware</span><span class='config-value'>AgroSense v1.0</span></div>"
"<div class='config-row'><span class='config-label'>Chip</span><span class='config-value'>ESP32</span></div>"
"<div class='config-row'><span class='config-label'>Free Heap</span><span class='config-value' id='heap'>-</span></div>"
"<div class='config-row'><span class='config-label'>Uptime</span><span class='config-value' id='upt'>-</span></div>"
"</div>"
"<div class='card'><div class='card-title'>Actions</div>"
"<button class='btn btn-primary' onclick='reboot()'>Reboot Device</button>"
"<button class='btn btn-danger' onclick='factReset()'>Factory Reset (Erase All Settings)</button>"
"<div class='info-box' style='margin-top:12px;margin-bottom:0'>"
"Auto-upload every 16s when on WiFi.<br>"
"F1=Temp &bull; F2=Moisture &bull; F3=pH &bull; F4=EC &bull; F5=N &bull; F6=P &bull; F7=K"
"</div>"
"</div></div>"
"</div>"

// Overlay + Toast
"<div class='overlay' id='ov'><div class='spinner'></div>"
"<div class='overlay-text'><strong id='ov-t'>Please wait</strong><span id='ov-m'></span></div></div>"
"<div class='toast' id='toast'></div>"

"<script>"
"function switchTab(n){"
"['wifi','thingspeak','readings','system'].forEach((t,i)=>{"
"document.querySelectorAll('.tab-btn')[i].classList.toggle('active',t===n);"
"document.getElementById('panel-'+t).classList.toggle('active',t===n);});"
// Auto-refresh readings display when switching to that tab (GET only, no upload)
"if(n==='readings')fetchDisplay();"
"if(n==='system')fetchSys();}"

"function toast(m,e=false){"
"const t=document.getElementById('toast');"
"t.textContent=m;t.className='toast'+(e?' error':'');t.classList.add('show');"
"setTimeout(()=>t.classList.remove('show'),3500);}"

"function tp(id){const i=document.getElementById(id);i.type=i.type==='password'?'text':'password';}"

"let logCdTimer=null;"
"let nextLogAt=0;"

"function syncLogButton(){"
"const b=document.getElementById('ref-btn');"
"const c=document.getElementById('log-cd');"
"const sec=Math.max(0,Math.ceil((nextLogAt-Date.now())/1000));"
"if(sec>0){"
"b.disabled=true;"
"c.classList.remove('ready');"
"c.textContent='Next log in '+sec+'s';"
"}else{"
"b.disabled=false;"
"c.classList.add('ready');"
"c.textContent='Ready now';"
"}}"

"function startLogCooldown(sec){"
"nextLogAt=Date.now()+Math.max(0,sec)*1000;"
"if(logCdTimer)clearInterval(logCdTimer);"
"syncLogButton();"
"if(sec>0){"
"logCdTimer=setInterval(()=>{"
"syncLogButton();"
"if(Date.now()>=nextLogAt){clearInterval(logCdTimer);logCdTimer=null;}"
"},250);"
"}}"

"async function get(u){try{const r=await fetch(u,{signal:AbortSignal.timeout(6000)});return await r.json();}catch{return null;}}"
"async function post(u,d){try{const r=await fetch(u,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(d).toString(),signal:AbortSignal.timeout(8000)});return await r.json();}catch{return null;}}"

"async function loadSt(){"
"const d=await get('/api/status');if(!d)return;"
"document.getElementById('wifi-st').textContent=d.connected?'Connected':'Not Connected';"
"document.getElementById('wifi-st').style.color=d.connected?'var(--sprout)':'var(--accent)';"
"document.getElementById('cur-ssid').textContent=d.ssid||'-';"
"document.getElementById('cur-ip').textContent=d.ip||'-';"
"document.getElementById('cur-rssi').textContent=d.rssi?d.rssi+' dBm':'-';"
"const k=d.tskey||'';"
"document.getElementById('cur-tskey').textContent=k?k.slice(0,4)+'............':'-';"
"document.getElementById('last-up').textContent=d.last_upload||'Never';"
"const m=(d.last_upload||'').match(/(\\d+)s ago/);"
"if(m){startLogCooldown(Math.max(0,15-parseInt(m[1],10)));}"
"else{startLogCooldown(0);}}"

"async function saveWifi(){"
"const s=document.getElementById('new-ssid').value.trim();"
"const p=document.getElementById('new-pass').value;"
"if(!s){toast('Enter a network name',true);return;}"
"showOv('Saving & Connecting','Rebooting and connecting to:<br><b>'+s+'</b><br><br>Reconnect your phone to your home WiFi.<br>The AgroSense hotspot will turn off.');"
"await post('/api/wifi',{ssid:s,pass:p});}"

"async function clearWifi(){"
"if(!confirm('Clear saved WiFi?'))return;"
"await post('/api/wifi/clear',{});"
"toast('Cleared. Rebooting...');}"

"async function saveTS(){"
"const k=document.getElementById('new-tskey').value.trim();"
"if(k.length<8){toast('Enter valid key (16 chars)',true);return;}"
"const r=await post('/api/tskey',{key:k});"
"if(r&&r.ok){toast('API key saved successfully');loadSt();}else toast('Failed to save',true);}"

"async function resetTS(){"
"if(!confirm('Reset to default key?'))return;"
"const r=await post('/api/tskey/reset',{});"
"if(r&&r.ok){toast('Reset to default key');loadSt();}}"

// fetchDisplay: GET only — shows current sensor values, does NOT upload to ThingSpeak
"async function fetchDisplay(){"
"const d=await get('/api/readings');"
"if(d&&!d.error){"
"setR('r-t',d.temp,1);setR('r-m',d.moisture,1);"
"setR('r-ph',d.ph,2);setR('r-ec',d.ec,0);"
"setR('r-n',d.n,1);setR('r-p',d.p,1);setR('r-k',d.k,1);"
"document.getElementById('upd-time').textContent='Refreshed '+new Date().toLocaleTimeString();"
"}}"

// logData: POST — uses already-polled sensor values, triggers ThingSpeak upload
// FIX: does NOT re-poll sensor (avoids 4s blocking timeout bug)
"async function logData(){"
"const btn=document.getElementById('ref-btn');"
"btn.disabled=true;btn.classList.add('spinning');"
"['t','m','ph','ec','n','p','k'].forEach(f=>{"
"const e=document.getElementById('r-'+f);e.classList.add('loading');e.textContent='...';});"
"document.getElementById('upd-time').textContent='Uploading...';"
"const d=await post('/api/log-data',{});"
"btn.disabled=false;btn.classList.remove('spinning');"
"if(d&&d.ok){"
"setR('r-t',d.temp,1);setR('r-m',d.moisture,1);"
"setR('r-ph',d.ph,2);setR('r-ec',d.ec,0);"
"setR('r-n',d.n,1);setR('r-p',d.p,1);setR('r-k',d.k,1);"
"document.getElementById('upd-time').textContent='Logged to ThingSpeak at '+new Date().toLocaleTimeString()+' (Entry '+(d.entry||'-')+')';"
"startLogCooldown(15);"
"toast('Logged to ThingSpeak');"
"loadSt();"
"}else if(d&&d.error){"
"['t','m','ph','ec','n','p','k'].forEach(f=>{"
"const e=document.getElementById('r-'+f);e.classList.remove('loading');});"
"document.getElementById('upd-time').textContent='Upload failed';"
"const wait=(d.error||'').match(/Wait\\s+(\\d+)s/);"
"if(wait)startLogCooldown(parseInt(wait[1],10));"
"toast(d.error,true);"
"}else{"
"document.getElementById('upd-time').textContent='No response from device';"
"toast('No response — check WiFi',true);}}"

"function setR(id,v,d){const e=document.getElementById(id);e.classList.remove('loading');e.style.color='';e.textContent=v!==undefined?parseFloat(v).toFixed(d):'-';}"

"async function fetchSys(){"
"const d=await get('/api/system');if(!d)return;"
"document.getElementById('heap').textContent=d.heap?(d.heap/1024).toFixed(1)+' KB':'-';"
"document.getElementById('upt').textContent=d.uptime||'-';}"

"async function reboot(){if(!confirm('Reboot?'))return;await post('/api/reboot',{});showOv('Rebooting','Reconnect in ~10 seconds.');setTimeout(hideOv,12000);}"
"async function factReset(){if(!confirm('Erase ALL settings?'))return;const r=await post('/api/factory-reset',{});if(r&&r.ok)showOv('Factory Reset','Reconnect to AgroSense Handheld Module.');}"

"function showOv(t,m){document.getElementById('ov-t').textContent=t;document.getElementById('ov-m').innerHTML=m;document.getElementById('ov').classList.add('show');}"
"function hideOv(){document.getElementById('ov').classList.remove('show');}"

"loadSt();"
"</script></body></html>";

// ── PREFERENCES ───────────────────────────────────────────────
void loadPrefs() {
    prefs.begin("agrisense", false);
    savedSSID = prefs.getString("wifi_ssid", "");
    savedPass = prefs.getString("wifi_pass", "");
    tsKey     = prefs.getString("ts_key", DEFAULT_TS_KEY);
    prefs.end();
}
void saveWifiPrefs(const String& s, const String& p) {
    prefs.begin("agrisense", false);
    prefs.putString("wifi_ssid", s);
    prefs.putString("wifi_pass", p);
    prefs.end();
}
void clearWifiPrefs() {
    prefs.begin("agrisense", false);
    prefs.remove("wifi_ssid"); prefs.remove("wifi_pass");
    prefs.end();
}
void saveTSPrefs(const String& k) {
    prefs.begin("agrisense", false);
    prefs.putString("ts_key", k);
    prefs.end(); tsKey = k;
}
void resetTSPrefs() {
    prefs.begin("agrisense", false);
    prefs.putString("ts_key", DEFAULT_TS_KEY);
    prefs.end(); tsKey = DEFAULT_TS_KEY;
}
void factoryResetPrefs() {
    prefs.begin("agrisense", false); prefs.clear(); prefs.end();
}

// ── CRC + MODBUS ──────────────────────────────────────────────
uint16_t calculateCRC(byte *buf, int len) {
    uint16_t crc = 0xFFFF;
    for (int p = 0; p < len; p++) {
        crc ^= (uint16_t)buf[p];
        for (int i = 8; i != 0; i--)
            crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
    }
    return crc;
}
uint16_t readRegister(uint16_t addr) {
    byte req[8];
    req[0]=0x01; req[1]=0x03; req[2]=addr>>8; req[3]=addr&0xFF;
    req[4]=0x00; req[5]=0x01;
    uint16_t crc = calculateCRC(req, 6);
    req[6]=crc&0xFF; req[7]=crc>>8;
    digitalWrite(RE_DE_PIN, HIGH); delay(10);
    rs485.write(req, 8); rs485.flush();
    delay(5); digitalWrite(RE_DE_PIN, LOW);
    byte resp[7];
    if (rs485.readBytes(resp, 7) == 7) return (resp[3]<<8)|resp[4];
    return 0xFFFF;
}

// ── ML INFERENCE ──────────────────────────────────────────────
float scaleF(float v, int i) {
    return constrain((v - SCALER_MIN[i]) / SCALER_RANGE[i], 0.0f, 1.0f);
}

// FIXED: NaN handling to prevent ThingSpeak from returning an HTTP 400 error
void runInference() {
    float f[4] = {scaleF(lastTemp,0), scaleF(lastMoist,1),
                  scaleF(lastPH,2),   scaleF(lastEC,3)};
                  
    float predN = modelN.predict(f);
    float predP = modelP.predict(f);
    float predK = modelK.predict(f);
    
    lastN = isnan(predN) ? 0.0f : constrain(predN, 0.0f, 140.0f);
    lastP = isnan(predP) ? 0.0f : constrain(predP, 0.0f, 145.0f);
    lastK = isnan(predK) ? 0.0f : constrain(predK, 0.0f, 205.0f);
}

// ── SENSOR POLL (called from loop() only — never from HTTP handlers) ──
void pollSensor() {
    uint16_t ph_r = readRegister(6);
    if (ph_r == 0xFFFF) { sensorOK = false; return; }
    lastPH    = ph_r / 100.0f;
    lastMoist = readRegister(18) / 10.0f;
    lastTemp  = (int16_t)readRegister(19) / 10.0f;
    lastEC    = (float)readRegister(21);
    sensorOK  = true;
    runInference();
    Serial.printf("[S] T:%.1f M:%.1f pH:%.2f EC:%.0f N:%.1f P:%.1f K:%.1f\n",
                  lastTemp, lastMoist, lastPH, lastEC, lastN, lastP, lastK);
}

// ── THINGSPEAK UPLOAD ─────────────────────────────────────────
// Returns: true=success, false=failed
// Sets httpCode and entryId for caller to use
// FIXED: Switched to WiFiClient + HTTP POST for robustness
bool uploadTS(int &httpCode, String &entryId) {
    if (WiFi.status() != WL_CONNECTED) {
        httpCode = -1; entryId = "";
        return false;
    }

    // Strip any accidental whitespace from the API key
    tsKey.trim();

    WiFiClient client;
    HTTPClient http;

    // Use POST method (Recommended by ThingSpeak for stability)
    http.begin(client, "http://api.thingspeak.com/update");
    http.addHeader("Content-Type", "application/x-www-form-urlencoded");

    // Construct the payload body
    String postData = "api_key=" + tsKey
                    + "&field1=" + String(lastTemp, 1)  + "&field2=" + String(lastMoist, 1)
                    + "&field3=" + String(lastPH, 2)    + "&field4=" + String(lastEC, 0)
                    + "&field5=" + String(lastN, 1)     + "&field6=" + String(lastP, 1)
                    + "&field7=" + String(lastK, 1);

    httpCode = http.POST(postData);
    entryId  = (httpCode > 0) ? http.getString() : "";
    entryId.trim();
    http.end();

    // ThingSpeak returns "0" when rate-limited (too soon after last upload)
    if (httpCode == 200 && entryId != "0" && entryId.length() > 0) {
        lastUploadTime = millis();
        lastUploadMs   = millis();  // reset auto-upload timer too
        Serial.printf("[TS] HTTP %d Entry:%s\n", httpCode, entryId.c_str());
        return true;
    }
    
    Serial.printf("[TS] Failed HTTP:%d Entry:%s\n", httpCode, entryId.c_str());
    return false;
}

// ── WIFI ──────────────────────────────────────────────────────
bool connectWifi(const String& ssid, const String& pass) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), pass.c_str());
    for (int i = 0; i < 20; i++) {
        if (WiFi.status() == WL_CONNECTED) return true;
        delay(500); Serial.print(".");
    }
    return false;
}
void startAP() {
    apMode = true; WiFi.mode(WIFI_AP); WiFi.softAP(AP_SSID);
    Serial.printf("\n[AP] SSID: %s  IP: %s\n", AP_SSID, WiFi.softAPIP().toString().c_str());
}

// ── JSON HELPER ───────────────────────────────────────────────
void sendJSON(const String& j) {
    server.sendHeader("Access-Control-Allow-Origin","*");
    server.send(200,"application/json",j);
}
String uptimeStr() {
    unsigned long s=millis()/1000, m=s/60; s%=60; unsigned long h=m/60; m%=60;
    char b[20]; snprintf(b,sizeof(b),"%02luh %02lum %02lus",h,m,s); return String(b);
}

// ── ROUTES ────────────────────────────────────────────────────
void setupRoutes() {

    // Serve HTML
    server.on("/", HTTP_GET, [](){
        server.send_P(200, "text/html", HTML_PAGE);
    });

    // Captive portal redirect for any unknown URL
    server.onNotFound([](){
        server.sendHeader("Location","/",true);
        server.send(302,"text/plain","");
    });

    // Device status
    server.on("/api/status", HTTP_GET, [](){
        bool c=(WiFi.status()==WL_CONNECTED);
        String lu = lastUploadTime > 0
            ? String((millis()-lastUploadTime)/1000) + "s ago"
            : "Never";
        String j = "{\"connected\":"; j += c?"true":"false";
        j += ",\"ssid\":\"";    j += c ? WiFi.SSID() : ""; j += "\"";
        j += ",\"ip\":\"";      j += c ? WiFi.localIP().toString() : ""; j += "\"";
        j += ",\"rssi\":";      j += c ? (int)WiFi.RSSI() : 0;
        j += ",\"tskey\":\"";   j += tsKey; j += "\"";
        j += ",\"last_upload\":\""; j += lu; j += "\"}";
        sendJSON(j);
    });

    // Current sensor readings (no upload — fast, non-blocking)
    server.on("/api/readings", HTTP_GET, [](){
        if (!sensorOK) {
            sendJSON("{\"error\":\"Sensor not responding\"}");
            return;
        }
        String j = "{\"temp\":"    + String(lastTemp,1)
                 + ",\"moisture\":" + String(lastMoist,1)
                 + ",\"ph\":"       + String(lastPH,2)
                 + ",\"ec\":"       + String(lastEC,0)
                 + ",\"n\":"        + String(lastN,1)
                 + ",\"p\":"        + String(lastP,1)
                 + ",\"k\":"        + String(lastK,1) + "}";
        sendJSON(j);
    });

    // Manual log to ThingSpeak (uses already-polled values — no re-poll, no blocking)
    server.on("/api/log-data", HTTP_POST, [](){

        // Guard: must be on home WiFi
        if (WiFi.status() != WL_CONNECTED) {
            sendJSON("{\"ok\":false,\"error\":\"Not connected to WiFi\"}");
            return;
        }

        // Guard: sensor must have valid data
        if (!sensorOK) {
            sendJSON("{\"ok\":false,\"error\":\"Sensor not responding\"}");
            return;
        }

        // Guard: ThingSpeak rate limit — minimum 15 seconds between uploads
        unsigned long secsSinceLast = (millis() - lastUploadTime) / 1000;
        if (lastUploadTime > 0 && secsSinceLast < 15) {
            String msg = "Wait " + String(15 - secsSinceLast) + "s (ThingSpeak limit)";
            sendJSON("{\"ok\":false,\"error\":\"" + msg + "\"}");
            return;
        }

        // Upload using already-polled lastTemp/lastMoist/lastPH/lastEC/lastN/lastP/lastK
        // This returns instantly — no sensor blocking
        int code = 0; String entry = "";
        bool ok = uploadTS(code, entry);

        if (!ok) {
            String err = (code == -1) ? "WiFi disconnected"
                       : (entry == "0") ? "ThingSpeak rate limited — wait 15s"
                       : "Upload failed (HTTP " + String(code) + ")";
            sendJSON("{\"ok\":false,\"error\":\"" + err + "\"}");
            return;
        }

        // Success — return current values so UI can update
        String j = "{\"ok\":true"
                 + String(",\"temp\":") + String(lastTemp,1)
                 + ",\"moisture\":"     + String(lastMoist,1)
                 + ",\"ph\":"           + String(lastPH,2)
                 + ",\"ec\":"           + String(lastEC,0)
                 + ",\"n\":"            + String(lastN,1)
                 + ",\"p\":"            + String(lastP,1)
                 + ",\"k\":"            + String(lastK,1)
                 + ",\"entry\":"        + entry + "}";
        sendJSON(j);
    });

    // System info
    server.on("/api/system", HTTP_GET, [](){
        sendJSON("{\"heap\":" + String(ESP.getFreeHeap())
               + ",\"uptime\":\"" + uptimeStr() + "\"}");
    });

    // Save new WiFi credentials and reboot
    server.on("/api/wifi", HTTP_POST, [](){
        String s=server.arg("ssid"), p=server.arg("pass");
        if(s.isEmpty()){sendJSON("{\"ok\":false}");return;}
        saveWifiPrefs(s,p); sendJSON("{\"ok\":true}");
        delay(500); ESP.restart();
    });

    // Clear WiFi and reboot into AP mode
    server.on("/api/wifi/clear", HTTP_POST, [](){
        clearWifiPrefs(); sendJSON("{\"ok\":true}");
        delay(500); ESP.restart();
    });

    // Save new ThingSpeak API key
    server.on("/api/tskey", HTTP_POST, [](){
        String k=server.arg("key");
        if(k.isEmpty()){sendJSON("{\"ok\":false}");return;}
        saveTSPrefs(k); sendJSON("{\"ok\":true}");
    });

    // Reset ThingSpeak key to firmware default
    server.on("/api/tskey/reset", HTTP_POST, [](){
        resetTSPrefs(); sendJSON("{\"ok\":true}");
    });

    // Reboot
    server.on("/api/reboot", HTTP_POST, [](){
        sendJSON("{\"ok\":true}"); delay(500); ESP.restart();
    });

    // Factory reset
    server.on("/api/factory-reset", HTTP_POST, [](){
        factoryResetPrefs(); sendJSON("{\"ok\":true}");
        delay(500); ESP.restart();
    });
}

// ── SETUP ─────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    Serial.println("\n=== AgroSense v1.0 Booting ===");

    pinMode(RE_DE_PIN, OUTPUT); digitalWrite(RE_DE_PIN, LOW);
    rs485.begin(9600, SERIAL_8N1, RX_PIN, TX_PIN);
    rs485.setTimeout(1000);

    loadPrefs();

    bool connected = false;
    if (!savedSSID.isEmpty()) {
        for (int i = 1; i <= WIFI_RETRY_MAX && !connected; i++) {
            Serial.printf("[WiFi] Attempt %d/%d for: %s\n", i, WIFI_RETRY_MAX, savedSSID.c_str());
            connected = connectWifi(savedSSID, savedPass);
            if (!connected && i < WIFI_RETRY_MAX) delay(5000);
        }
    }

    if (!connected) {
        startAP();
        Serial.println("────────────────────────────────────");
        Serial.println("  Connect phone to WiFi:");
        Serial.println("  >> AgroSense Handheld Module <<");
        Serial.println("  (no password)");
        Serial.println("  Then open: http://192.168.4.1");
        Serial.println("────────────────────────────────────");
    } else {
        apMode = false;
        if (MDNS.begin(HOSTNAME))
            Serial.printf("[mDNS] http://%s.local\n", HOSTNAME);
        Serial.printf("[READY] http://%s  or  http://agrisense.local\n",
                      WiFi.localIP().toString().c_str());
    }

    setupRoutes();
    server.begin();
    Serial.println("[HTTP] Web server started");
}

// ── LOOP ──────────────────────────────────────────────────────
void loop() {
    server.handleClient();   // must run every iteration — handles all HTTP requests

    unsigned long now = millis();

    // Poll sensor every 4s — keeps lastTemp/lastMoist/lastPH/lastEC/lastN/lastP/lastK fresh
    if (now - lastReadMs >= READ_INTERVAL) {
        lastReadMs = now;
        pollSensor();
    }

    // Manual logging only: upload is triggered by "Add Log Data" button (/api/log-data).
    // Keeping uploads user-driven avoids silent background pushes.
}
