/*
  ArduinoBLE for the CH32V208: a remote device. In the peripheral role this is the
  connected central (BLE.central(), the argument of event handlers); in the
  central role a device found by a scan (BLE.available()), which can be connected.
*/

#ifndef _BLE_DEVICE_H_
#define _BLE_DEVICE_H_

#include <Arduino.h>

#include "BLEService.h"

enum BLEDeviceEvent {
  BLEConnected = 0,
  BLEDisconnected = 1,
  BLEDiscovered = 2,
  BLEConnectionParamsUpdated = 3,
  BLEDeviceLastEvent
};

class BLEDevice;

typedef void (*BLEDeviceEventHandler)(BLEDevice device);

class BLEDevice {
public:
  BLEDevice();
  BLEDevice(uint8_t addressType, const uint8_t address[6]);
  virtual ~BLEDevice() {}

  virtual void poll();
  virtual void poll(unsigned long timeout);

  virtual bool connected() const;
  virtual bool disconnect();

  virtual String address() const;

  // advertisement data of a device found by a scan
  bool hasLocalName() const;
  bool hasAdvertisedServiceUuid() const;
  bool hasAdvertisedServiceUuid(int index) const;
  int advertisedServiceUuidCount() const;
  String localName() const;
  String advertisedServiceUuid() const;
  String advertisedServiceUuid(int index) const;
  bool hasAdvertisementData() const;
  int advertisementDataLength() const;
  int advertisementData(uint8_t value[], int length) const;
  bool hasManufacturerData() const;
  int manufacturerDataLength() const;
  int manufacturerData(uint8_t value[], int length) const;

  // of a connection, else of the last advertisement (127 if none)
  virtual int rssi();

  // central role: connect to the device and find its services
  bool connect();
  bool discoverAttributes();
  bool discoverService(const char *serviceUuid);

  virtual operator bool() const;
  virtual bool operator==(const BLEDevice &rhs) const;
  virtual bool operator!=(const BLEDevice &rhs) const;

  // GAP Device Name and Appearance of a connected peripheral (after discoverAttributes())
  String deviceName();
  int appearance();

  int serviceCount() const;
  bool hasService(const char *uuid) const;
  bool hasService(const char *uuid, int index) const;
  BLEService service(int index) const;
  BLEService service(const char *uuid) const;
  BLEService service(const char *uuid, int index) const;
  int characteristicCount() const;
  bool hasCharacteristic(const char *uuid) const;
  bool hasCharacteristic(const char *uuid, int index) const;
  BLECharacteristic characteristic(int index) const;
  BLECharacteristic characteristic(const char *uuid) const;
  BLECharacteristic characteristic(const char *uuid, int index) const;

  // used by the stack glue
  uint8_t addressType() const { return _addressType; }
  const uint8_t *addressData() const { return _address; }
  void setAdvertisement(uint8_t reportType, const uint8_t data[], int length, int8_t rssi);
  void setScanResponse(const uint8_t data[], int length, int8_t rssi);
  bool hasScanResponse() const { return _scanResponseLength >= 0; }
  uint8_t advertisementType() const { return _advertisementType; }

private:
  // the data of one AD type from the advertisement or the scan response
  int findField(uint8_t type, int index, const uint8_t **data) const;
  // the index-th advertised service UUID, as text
  bool advertisedUuid(int index, char str[37]) const;
  uint16_t connHandle() const;

  uint8_t _addressType;
  uint8_t _address[6];
  uint8_t _advertisementType;
  int8_t _rssi;
  int8_t _advertisementLength;   // -1: none
  int8_t _scanResponseLength;    // -1: none
  uint8_t _advertisement[31];
  uint8_t _scanResponse[31];
};

#endif
