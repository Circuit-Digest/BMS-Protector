/*
 * BLE Controller Header
 * 
 * Copyright (c) 2026 Dharagesh, Circuit Digest
 */

#ifndef BLE_CONTROLLER_H
#define BLE_CONTROLLER_H

#include <Arduino.h>
#include "bms_protocols.h"

// Initializes BLE subsystem
void initBleController();

// Attempts to scan and connect to the target MAC address
// Returns true if successfully connected
bool connectToBms(const String& macAddress, int brand);

// Disconnects from the active BMS BLE connection
void disconnectBms();

// Checks if we are currently connected to the BMS
bool isBmsConnected();

// Periodically runs connection verification and retry if disconnected
void handleBleController(const String& macAddress, int brand);

#endif // BLE_CONTROLLER_H
