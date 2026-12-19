/*
  ArduinoBLE for the CH32V208: advertising and scan response data (legacy
  advertising, 31 bytes)
*/

#ifndef _BLE_ADVERTISING_DATA_H_
#define _BLE_ADVERTISING_DATA_H_

#include <Arduino.h>

#include "BLEService.h"

#define MAX_AD_DATA_LENGTH (31)

enum BLEFlags {
  BLEFlagsLimitedDiscoverable = 0x01,
  BLEFlagsGeneralDiscoverable = 0x02,
  BLEFlagsBREDRNotSupported = 0x04,
};

class BLEAdvertisingData {
public:
  BLEAdvertisingData();

  int remainingLength() const;
  int availableForWrite();
  void clear();
  void copy(const BLEAdvertisingData &adv);
  bool updateData();

  bool setAdvertisedService(const BLEService &service);
  bool setAdvertisedServiceUuid(const char *advertisedServiceUuid);
  bool setManufacturerData(const uint8_t manufacturerData[], int manufacturerDataLength);
  bool setManufacturerData(const uint16_t companyId, const uint8_t manufacturerData[], int manufacturerDataLength);
  bool setAdvertisedServiceData(uint16_t uuid, const uint8_t data[], int length);
  bool setLocalName(const char *localName);
  bool setRawData(const uint8_t *data, int length);
  bool setFlags(uint8_t flags);

  const uint8_t *data() const { return _data; }
  int dataLength() const { return _dataLength; }

private:
  bool addField(uint8_t type, const uint8_t *data, int length);
  bool addLocalName(const char *localName);

  uint8_t _data[MAX_AD_DATA_LENGTH];
  int _dataLength;

  // the fields, applied in this order by updateData()
  const char *_advertisedServiceUuid;
  const uint8_t *_manufacturerData;
  int _manufacturerDataLength;
  uint16_t _manufacturerCompanyId;
  bool _hasManufacturerCompanyId;
  uint16_t _serviceDataUuid;
  const uint8_t *_serviceData;
  int _serviceDataLength;
  const char *_localName;
  const uint8_t *_rawData;
  int _rawDataLength;
  uint8_t _flags;
  bool _hasFlags;
};

#endif
