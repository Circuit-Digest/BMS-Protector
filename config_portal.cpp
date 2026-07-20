/*
 * Config Portal Implementation
 * 
 * Copyright (c) 2026 Dharagesh, Circuit Digest
 */

#include "config_portal.h"
#include "bms_protocols.h"
#include <WiFi.h>
#include <Preferences.h>
#include <BLEDevice.h>

WebServer webServer(80);
DNSServer dnsServer;

static bool portalRunning = false;
static String localApName = "BMS-Shield";

// External variables from main sketch
extern int currentState; 
extern String targetBmsMac;
extern int targetBmsBrand;
extern int releaseDuration;

extern String apPassword; // AP Password string
extern unsigned long releaseTimeRemaining();
extern void forceLockNow();
extern void forceReleaseNow(int durationSecs);
extern void clearConfigAndReboot();

// Structure for scanned devices
struct DiscoveredDevice {
    String name;
    String address;
    int rssi;
};
#define MAX_DISCOVERED 20
static DiscoveredDevice discoveredDevices[MAX_DISCOVERED];
static int discoveredCount = 0;

// BLE scan callback to populate discovered devices
class PortalScanCallbacks : public BLEAdvertisedDeviceCallbacks {
    void onResult(BLEAdvertisedDevice advertisedDevice) {
        if (discoveredCount >= MAX_DISCOVERED) return;
        
        String addr = advertisedDevice.getAddress().toString().c_str();
        addr.toUpperCase();
        
        // Deduplicate
        for (int i = 0; i < discoveredCount; i++) {
            if (discoveredDevices[i].address == addr) {
                return; 
            }
        }
        
        String name = advertisedDevice.getName().c_str();
        if (name.length() == 0) {
            name = "Unknown Device";
        }
        
        discoveredDevices[discoveredCount] = { name, addr, advertisedDevice.getRSSI() };
        discoveredCount++;
    }
};

// Start a synchronous BLE scan for a few seconds
void runPortalBlescan() {
    discoveredCount = 0;
    BLEScan* pBLEScan = BLEDevice::getScan();
    static PortalScanCallbacks scanCallbacks;
    pBLEScan->setAdvertisedDeviceCallbacks(&scanCallbacks);
    pBLEScan->setActiveScan(true);
    pBLEScan->setInterval(100);
    pBLEScan->setWindow(99);
    pBLEScan->start(3, false); // 3 seconds scan
    pBLEScan->clearResults();
}

// Redirect all HTTP requests to captive portal IP if they are not requesting host
bool captivePortalRedirect(WebServer &server) {
    if (server.hostHeader() != "192.168.4.1" && server.hostHeader() != "localhost") {
        Serial.println("Redirecting to captive portal...");
        server.sendHeader("Location", "http://192.168.4.1/", true);
        server.send(302, "text/plain", "");
        return true;
    }
    return false;
}

// HTML Dashboard Code - Corporate Light Theme matching bms_analyzer
const char DASHBOARD_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>BMS BLE Shield Dashboard</title>
    <link href="https://fonts.googleapis.com/css2?family=Inter:wght@300;400;500;600;700&display=swap" rel="stylesheet">
    <style>
        :root {
            --color-bg:          #F3F4F6;
            --color-surface:     #FFFFFF;
            --color-border:      #E5E7EB;
            --color-text:        #111827;
            --color-text-secondary: #6B7280;
            --color-text-muted:  #9CA3AF;
            --color-primary:     #1D4ED8;
            --color-primary-hover:#1E40AF;
            --color-success:     #059669;
            --color-success-bg:  #ECFDF5;
            --color-success-border: #A7F3D0;
            --color-warning:     #D97706;
            --color-warning-bg:  #FFFBEB;
            --color-warning-border: #FDE68A;
            --color-info:        #2563EB;
            --color-info-bg:     #F3F4F6;
            --color-info-border:  #D1D5DB;
        }
        
        * {
            box-sizing: border-box;
            margin: 0;
            padding: 0;
            font-family: 'Inter', -apple-system, BlinkMacSystemFont, sans-serif;
        }
        
        body {
            background-color: var(--color-bg);
            color: var(--color-text);
            min-height: 100vh;
            display: flex;
            flex-direction: column;
            align-items: center;
        }

        /* Header mimicking bms_analyzer layout */
        .app-header {
            background: var(--color-surface);
            border-bottom: 1px solid var(--color-border);
            padding: 16px 24px;
            width: 100%;
            display: flex;
            justify-content: center;
            box-shadow: 0 1px 2px rgba(0,0,0,0.05);
            position: sticky;
            top: 0;
            z-index: 100;
        }

        .header-inner {
            width: 100%;
            max-width: 600px;
            display: flex;
            align-items: center;
            justify-content: space-between;
        }

        .app-title {
            font-size: 1.125rem;
            font-weight: 700;
            color: var(--color-text);
            display: flex;
            align-items: center;
            gap: 10px;
        }
        
        .container {
            width: 100%;
            max-width: 600px;
            padding: 24px 20px;
        }
        
        .card {
            background: var(--color-surface);
            border: 1px solid var(--color-border);
            border-radius: 8px;
            padding: 24px;
            margin-bottom: 20px;
            box-shadow: 0 1px 3px rgba(0,0,0,0.05);
        }
        
        .card-title {
            font-size: 1rem;
            font-weight: 600;
            margin-bottom: 18px;
            display: flex;
            align-items: center;
            justify-content: space-between;
            color: var(--color-text);
        }

        .status-badge {
            font-size: 0.75rem;
            padding: 4px 10px;
            border-radius: 9999px;
            font-weight: 600;
            text-transform: uppercase;
            letter-spacing: 0.05em;
            display: inline-flex;
            align-items: center;
        }

        .badge-locked {
            background-color: var(--color-success-bg);
            color: var(--color-success);
            border: 1px solid var(--color-success-border);
        }

        .badge-released {
            background-color: var(--color-warning-bg);
            color: var(--color-warning);
            border: 1px solid var(--color-warning-border);
        }

        .badge-config {
            background-color: var(--color-info-bg);
            color: var(--color-text-secondary);
            border: 1px solid var(--color-info-border);
        }
        
        .info-grid {
            display: grid;
            grid-template-columns: 1fr 1fr;
            gap: 12px;
            margin-bottom: 20px;
        }
        
        .info-item {
            background: var(--color-bg);
            border: 1px solid var(--color-border);
            border-radius: 6px;
            padding: 12px;
        }
        
        .info-label {
            font-size: 0.7rem;
            color: var(--color-text-secondary);
            text-transform: uppercase;
            letter-spacing: 0.05em;
            margin-bottom: 4px;
        }
        
        .info-value {
            font-size: 0.9rem;
            font-weight: 600;
            color: var(--color-text);
        }
        
        .btn {
            width: 100%;
            padding: 10px 16px;
            border-radius: 6px;
            border: none;
            font-size: 0.875rem;
            font-weight: 600;
            cursor: pointer;
            transition: all 0.15s ease-in-out;
            display: flex;
            align-items: center;
            justify-content: center;
            margin-bottom: 10px;
        }
        
        .btn-primary {
            background-color: var(--color-primary);
            color: #ffffff;
        }
        
        .btn-primary:hover {
            background-color: var(--color-primary-hover);
        }
        
        .btn-secondary {
            background-color: transparent;
            border: 1px solid var(--color-border);
            color: var(--color-text);
        }
        
        .btn-secondary:hover {
            background-color: var(--color-bg);
            border-color: #d1d5db;
        }
        
        .timer-container {
            text-align: center;
            margin: 20px 0;
        }
        
        .timer-val {
            font-size: 2.2rem;
            font-weight: 700;
            color: var(--color-warning);
            letter-spacing: -0.02em;
        }
        
        .timer-sub {
            font-size: 0.75rem;
            color: var(--color-text-secondary);
            margin-top: 4px;
        }
        
        table {
            width: 100%;
            border-collapse: collapse;
            margin-top: 15px;
        }
        
        th {
            text-align: left;
            padding: 10px 12px;
            font-size: 0.7rem;
            color: var(--color-text-secondary);
            text-transform: uppercase;
            letter-spacing: 0.05em;
            border-bottom: 1px solid var(--color-border);
        }
        
        td {
            padding: 12px;
            font-size: 0.85rem;
            border-bottom: 1px solid var(--color-border);
            color: var(--color-text);
        }
        
        tr:hover td {
            background-color: var(--color-bg);
        }
        
        .form-group {
            margin-bottom: 16px;
        }
        
        .form-group label {
            display: block;
            font-size: 0.75rem;
            color: var(--color-text-secondary);
            margin-bottom: 6px;
            text-transform: uppercase;
            letter-spacing: 0.03em;
        }
        
        .form-control {
            width: 100%;
            padding: 10px 12px;
            background: #ffffff;
            border: 1px solid var(--color-border);
            border-radius: 6px;
            color: var(--color-text);
            font-size: 0.875rem;
        }
        
        .form-control:focus {
            outline: none;
            border-color: var(--color-primary);
            box-shadow: 0 0 0 3px rgba(29, 78, 216, 0.15);
        }
        
        /* Checkbox wrapper styles */
        .checkbox-container {
            display: flex;
            align-items: center;
            gap: 10px;
            margin-bottom: 20px;
            cursor: pointer;
        }
        
        .checkbox-container input {
            width: 16px;
            height: 16px;
            cursor: pointer;
        }
        
        .checkbox-container label {
            cursor: pointer;
            text-transform: none;
            font-size: 0.875rem;
            font-weight: 500;
            color: var(--color-text);
            margin-bottom: 0;
            user-select: none;
        }
        
        .scan-loader {
            display: none;
            text-align: center;
            padding: 20px;
            color: var(--color-text-secondary);
            font-size: 0.9rem;
        }
        
        .scan-loader::after {
            content: " .";
            animation: dots 1.5s steps(5, end) infinite;
        }

        @keyframes dots {
            0%, 20% { content: ""; }
            40% { content: "."; }
            60% { content: ".."; }
            80% { content: "..."; }
            100% { content: ""; }
        }
    </style>
</head>
<body>
    <!-- App Header -->
    <header class="app-header">
        <div class="header-inner">
            <h1 class="app-title">
                <img src="data:image/png;base64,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" alt="Circuit Digest Logo" style="height: 30px; width: auto; vertical-align: middle;">
                <span style="font-weight: 300; color: var(--color-text-secondary); margin-left: 2px;">BLE Shield</span>
            </h1>
            <span id="status-badge" class="status-badge">Loading...</span>
        </div>
    </header>

    <div class="container">
        <!-- Status Panel -->
        <div class="card">
            <div class="card-title">
                System Overview
            </div>
            
            <div class="info-grid">
                <div class="info-item">
                    <div class="info-label">Active Connection</div>
                    <div id="info-mac" class="info-value">None</div>
                </div>
                <div class="info-item">
                    <div class="info-label">BMS Type</div>
                    <div id="info-brand" class="info-value">None</div>
                </div>
            </div>

            <!-- Timer Area for Released state -->
            <div id="timer-panel" style="display:none;" class="timer-container">
                <div id="timer-display" class="timer-val">05:00</div>
                <div class="timer-sub">BMS Bluetooth is unlocked. Connect your app now!</div>
            </div>

            <!-- Locked actions -->
            <div id="locked-actions" style="display:none;">
                <button class="btn btn-primary" onclick="releaseBms(300)">Release Lock (5 mins)</button>
                <button class="btn btn-secondary" onclick="releaseBms(600)">Release Lock (10 mins)</button>
            </div>

            <!-- Released actions -->
            <div id="released-actions" style="display:none;">
                <button class="btn btn-primary" onclick="lockBms()">Re-Lock Now</button>
            </div>
        </div>

        <!-- Setup / Configuration Panel -->
        <div class="card" id="config-card">
            <div class="card-title">Shield Configuration</div>
            
            <div class="form-group">
                <label>BMS Brand Protocol</label>
                <select class="form-control" id="bms-brand-select">
                    <option value="0">JBD (XiaoXiang / Overkill Solar)</option>
                    <option value="1">Daly BMS</option>
                    <option value="2">JK BMS (Jikong)</option>
                </select>
            </div>
            
            <div class="form-group">
                <label>Default Release Timeout (Seconds)</label>
                <input type="number" class="form-control" id="timeout-input" value="300" min="30" max="3600">
            </div>

            <div class="form-group">
                <label>Access Point Password (Min 8 characters)</label>
                <input type="password" class="form-control" id="ap-password-input" placeholder="WPA2 AP Password (min 8 chars)" minlength="8" maxlength="63">
            </div>



            <button class="btn btn-secondary" onclick="scanBleDevices()" id="btn-scan">Scan for BLE Devices</button>
            
            <div class="scan-loader" id="scan-loader">Scanning Bluetooth spectrum</div>

            <div id="scan-results-container" style="display:none; max-height: 250px; overflow-y: auto; margin-top: 15px;">
                <table>
                    <thead>
                        <tr>
                            <th>Device Name</th>
                            <th>MAC Address</th>
                            <th>RSSI</th>
                            <th>Action</th>
                        </tr>
                    </thead>
                    <tbody id="scan-tbody">
                        <!-- Discovered devices populated here -->
                    </tbody>
                </table>
            </div>
        </div>
    </div>

    <script>
        let initialLoad = true;
        


        function updateStatus() {
            fetch('/status')
                .then(r => r.json())
                .then(data => {
                    const badge = document.getElementById('status-badge');
                    const infoMac = document.getElementById('info-mac');
                    const infoBrand = document.getElementById('info-brand');
                    
                    infoMac.innerText = data.mac || 'Unconfigured';
                    
                    const brands = ['JBD', 'Daly', 'JK'];
                    infoBrand.innerText = data.mac ? (brands[data.brand] || 'Unknown') : 'N/A';
                    
                    if (initialLoad) {
                        document.getElementById('timeout-input').value = data.duration;
                        document.getElementById('bms-brand-select').value = data.brand;

                        initialLoad = false;
                    }

                    if (data.state === 1) { // CONFIG
                        badge.innerText = 'Config Mode';
                        badge.className = 'status-badge badge-config';
                        document.getElementById('timer-panel').style.display = 'none';
                        document.getElementById('locked-actions').style.display = 'none';
                        document.getElementById('released-actions').style.display = 'none';
                    } else if (data.state === 2) { // LOCKED
                        badge.innerText = 'Locked';
                        badge.className = 'status-badge badge-locked';
                        document.getElementById('timer-panel').style.display = 'none';
                        document.getElementById('locked-actions').style.display = 'block';
                        document.getElementById('released-actions').style.display = 'none';
                    } else if (data.state === 3) { // RELEASED
                        badge.innerText = 'Released';
                        badge.className = 'status-badge badge-released';
                        document.getElementById('timer-panel').style.display = 'block';
                        document.getElementById('locked-actions').style.display = 'none';
                        document.getElementById('released-actions').style.display = 'block';
                        
                        // Update countdown
                        const mins = Math.floor(data.remaining / 60).toString().padStart(2, '0');
                        const secs = (data.remaining % 60).toString().padStart(2, '0');
                        document.getElementById('timer-display').innerText = `${mins}:${secs}`;
                    }
                });
        }

        function scanBleDevices() {
            const btn = document.getElementById('btn-scan');
            const loader = document.getElementById('scan-loader');
            const container = document.getElementById('scan-results-container');
            
            btn.disabled = true;
            loader.style.display = 'block';
            container.style.display = 'none';
            
            fetch('/scan', { method: 'POST' })
                .then(r => r.json())
                .then(devices => {
                    const tbody = document.getElementById('scan-tbody');
                    tbody.innerHTML = '';
                    
                    if (devices.length === 0) {
                        tbody.innerHTML = '<tr><td colspan="4" style="text-align:center; color:var(--color-text-secondary);">No compatible BLE devices found. Make sure BMS is in range and not connected to any phone.</td></tr>';
                    } else {
                        devices.forEach(dev => {
                            const tr = document.createElement('tr');
                            tr.innerHTML = `
                                <td><strong>${dev.name}</strong></td>
                                <td><code>${dev.address}</code></td>
                                <td>${dev.rssi} dBm</td>
                                <td><button class="btn btn-primary" style="padding:6px 12px; margin:0; font-size:0.75rem;" onclick="saveConfig('${dev.address}')">Select</button></td>
                            `;
                            tbody.appendChild(tr);
                        });
                    }
                    
                    btn.disabled = false;
                    loader.style.display = 'none';
                    container.style.display = 'block';
                })
                .catch(err => {
                    alert('Scan failed. Try again.');
                    btn.disabled = false;
                    loader.style.display = 'none';
                });
        }

        function saveConfig(mac) {
            const brand = document.getElementById('bms-brand-select').value;
            const timeout = document.getElementById('timeout-input').value;

            const password = document.getElementById('ap-password-input').value;
            
            if (password.length > 0 && password.length < 8) {
                alert("Access Point password must be at least 8 characters long (standard WPA2/WPA3 requirement)!");
                return;
            }
            
            if (confirm(`Save configuration to lock BMS (${mac})? The ESP32 will reboot and connect to it.`)) {
                fetch(`/save?mac=${mac}&brand=${brand}&duration=${timeout}&password=${encodeURIComponent(password)}`, { method: 'POST' })
                    .then(r => {
                        alert('Configuration saved! Shield is restarting to lock the BMS.');
                        setTimeout(() => location.reload(), 3000);
                    });
            }
        }

        function releaseBms(secs) {
            fetch(`/release?duration=${secs}`, { method: 'POST' })
                .then(() => {
                    updateStatus();
                });
        }

        function lockBms() {
            fetch('/lock', { method: 'POST' })
                .then(() => {
                    updateStatus();
                });
        }

        // Poll status every 2 seconds
        setInterval(updateStatus, 2000);
        updateStatus();
    </script>
</body>
</html>
)rawliteral";

void startConfigPortal(const char* apName, const char* password) {
    if (portalRunning) return;
    localApName = apName;
    
    // Configure SoftAP
    WiFi.mode(WIFI_AP_STA);
    if (password != nullptr && strlen(password) >= 8) {
        WiFi.softAP(apName, password);
        Serial.print("Access Point started with WPA2 security: ");
    } else {
        WiFi.softAP(apName);
        Serial.print("Access Point started (OPEN): ");
    }
    Serial.println(apName);
    Serial.print("AP IP Address: ");
    Serial.println(WiFi.softAPIP());
    
    // DNS redirect to IP
    dnsServer.setErrorReplyCode(DNSReplyCode::NoError);
    dnsServer.start(53, "*", WiFi.softAPIP());
    
    // Register web routes
    webServer.on("/", HTTP_GET, []() {
        if (captivePortalRedirect(webServer)) return;
        webServer.send_P(200, "text/html", DASHBOARD_HTML);
    });
    
    webServer.on("/status", HTTP_GET, []() {
        String json = "{";
        json += "\"state\":" + String(currentState);
        json += ",\"mac\":\"" + targetBmsMac + "\"";
        json += ",\"brand\":" + String(targetBmsBrand);
        json += ",\"duration\":" + String(releaseDuration);
        json += ",\"remaining\":" + String(releaseTimeRemaining());
        json += ",\"has_password\":" + String(apPassword.length() >= 8 ? 1 : 0);
        json += "}";
        webServer.send(200, "application/json", json);
    });
    
    webServer.on("/scan", HTTP_POST, []() {
        Serial.println("Received API scan request...");
        runPortalBlescan();
        
        String json = "[";
        for (int i = 0; i < discoveredCount; i++) {
            json += "{";
            json += "\"name\":\"" + discoveredDevices[i].name + "\"";
            json += ",\"address\":\"" + discoveredDevices[i].address + "\"";
            json += ",\"rssi\":" + String(discoveredDevices[i].rssi);
            json += "}";
            if (i < discoveredCount - 1) json += ",";
        }
        json += "]";
        webServer.send(200, "application/json", json);
    });
    
    webServer.on("/save", HTTP_POST, []() {
        if (webServer.hasArg("mac")) {
            String mac = webServer.arg("mac");
            mac.toUpperCase();
            int brand = webServer.arg("brand").toInt();
            int duration = webServer.arg("duration").toInt();
            String password = webServer.hasArg("password") ? webServer.arg("password") : "";
            
            Preferences prefs;
            prefs.begin("protector", false);
            prefs.putString("bms_mac", mac);
            prefs.putInt("bms_type", brand);
            prefs.putInt("rel_time", duration);
            if (password.length() >= 8) {
                prefs.putString("ap_pass", password);
            }
            prefs.end();
            
            webServer.send(200, "text/plain", "OK");
            delay(1000);
            ESP.restart();
        } else {
            webServer.send(400, "text/plain", "Missing MAC address parameter");
        }
    });
    
    webServer.on("/release", HTTP_POST, []() {
        int duration = releaseDuration;
        if (webServer.hasArg("duration")) {
            duration = webServer.arg("duration").toInt();
        }
        forceReleaseNow(duration);
        webServer.send(200, "text/plain", "OK");
    });
    
    webServer.on("/lock", HTTP_POST, []() {
        forceLockNow();
        webServer.send(200, "text/plain", "OK");
    });

    // Handle android/ios captive portal test requests
    webServer.on("/generate_204", []() { webServer.sendHeader("Location", "http://192.168.4.1/", true); webServer.send(302, "text/plain", ""); });
    webServer.on("/favicon.ico", []() { webServer.send(204); });
    webServer.onNotFound([]() {
        if (captivePortalRedirect(webServer)) return;
        webServer.send(404, "text/plain", "Not Found");
    });
    
    webServer.begin();
    portalRunning = true;
}

void stopConfigPortal() {
    if (!portalRunning) return;
    webServer.stop();
    dnsServer.stop();
    WiFi.softAPdisconnect(true);
    portalRunning = false;
    Serial.println("AP Web Portal stopped.");
}

void handleConfigPortal() {
    if (portalRunning) {
        dnsServer.processNextRequest();
        webServer.handleClient();
    }
}

bool isConfigPortalRunning() {
    return portalRunning;
}
