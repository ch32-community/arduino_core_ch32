/*
  ArduinoBLE for the CH32V208: a service, local or of a peripheral (central role)
*/

#ifndef _BLE_SERVICE_H_
#define _BLE_SERVICE_H_

#include "BLECharacteristic.h"

class BLELocalService;
class BLERemoteService;

class BLEService {
public:
  BLEService();
  BLEService(const char *uuid);
  BLEService(const BLEService &other);
  BLEService(BLELocalService *local);
  BLEService(BLERemoteService *remote);
  virtual ~BLEService();

  BLEService &operator=(const BLEService &other);

  const char *uuid() const;

  void addCharacteristic(BLECharacteristic &characteristic);

  operator bool() const;

  int characteristicCount() const;
  bool hasCharacteristic(const char *uuid) const;
  bool hasCharacteristic(const char *uuid, int index) const;
  BLECharacteristic characteristic(int index) const;
  BLECharacteristic characteristic(const char *uuid) const;
  BLECharacteristic characteristic(const char *uuid, int index) const;

protected:
  friend class BLELocalDevice;
  BLELocalService *local() { return _local; }

private:
  BLELocalService *_local;
  BLERemoteService *_remote;
};

#endif
