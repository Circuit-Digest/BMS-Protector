/*
 * Config Portal Header
 * 
 * Copyright (c) 2026 Dharagesh, Circuit Digest
 */

#ifndef CONFIG_PORTAL_H
#define CONFIG_PORTAL_H

#include <Arduino.h>
#include <WebServer.h>
#include <DNSServer.h>

extern WebServer webServer;
extern DNSServer dnsServer;

// Initializes and starts the AP configuration portal and web endpoints
void startConfigPortal(const char* apName, const char* password = nullptr);

// Stops the portal
void stopConfigPortal();

// Runs DNS and web server client handling
void handleConfigPortal();

// Checks if configuration portal is currently running
bool isConfigPortalRunning();

#endif // CONFIG_PORTAL_H
