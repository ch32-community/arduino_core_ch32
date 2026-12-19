/*
  ArduinoBLE for the CH32V208: advertising and scan response data
*/

#include "BLEAdvertisingData.h"
#include "BLEUuid.h"

// AD types (Core Specification Supplement, Part A)
#define AD_FLAGS                0x01
#define AD_16BIT_UUID_COMPLETE  0x03
#define AD_128BIT_UUID_COMPLETE 0x07
#define AD_LOCAL_NAME_SHORT     0x08
#define AD_LOCAL_NAME_COMPLETE  0x09
#define AD_SERVICE_DATA_16BIT   0x16
#define AD_MANUFACTURER_DATA    0xFF

BLEAdvertisingData::BLEAdvertisingData() {
  clear();
}

void BLEAdvertisingData::clear() {
  _dataLength = 0;
  _advertisedServiceUuid = NULL;
  _manufacturerData = NULL;
  _manufacturerDataLength = 0;
  _manufacturerCompanyId = 0;
  _hasManufacturerCompanyId = false;
  _serviceDataUuid = 0;
  _serviceData = NULL;
  _serviceDataLength = 0;
  _localName = NULL;
  _rawData = NULL;
  _rawDataLength = 0;
  _flags = 0;
  _hasFlags = false;
}

void BLEAdvertisingData::copy(const BLEAdvertisingData &adv) {
  memcpy(this, &adv, sizeof(*this));
}

int BLEAdvertisingData::remainingLength() const {
  return MAX_AD_DATA_LENGTH - _dataLength;
}

int BLEAdvertisingData::availableForWrite() {
  updateData();
  return remainingLength();
}

bool BLEAdvertisingData::setAdvertisedService(const BLEService &service) {
  return setAdvertisedServiceUuid(service.uuid());
}

bool BLEAdvertisingData::setAdvertisedServiceUuid(const char *advertisedServiceUuid) {
  _advertisedServiceUuid = advertisedServiceUuid;
  return true;
}

bool BLEAdvertisingData::setManufacturerData(const uint8_t manufacturerData[], int manufacturerDataLength) {
  _manufacturerData = manufacturerData;
  _manufacturerDataLength = manufacturerDataLength;
  _hasManufacturerCompanyId = false;
  return true;
}

bool BLEAdvertisingData::setManufacturerData(const uint16_t companyId, const uint8_t manufacturerData[], int manufacturerDataLength) {
  _manufacturerData = manufacturerData;
  _manufacturerDataLength = manufacturerDataLength;
  _manufacturerCompanyId = companyId;
  _hasManufacturerCompanyId = true;
  return true;
}

bool BLEAdvertisingData::setAdvertisedServiceData(uint16_t uuid, const uint8_t data[], int length) {
  _serviceDataUuid = uuid;
  _serviceData = data;
  _serviceDataLength = length;
  return true;
}

bool BLEAdvertisingData::setLocalName(const char *localName) {
  _localName = localName;
  return true;
}

bool BLEAdvertisingData::setRawData(const uint8_t *data, int length) {
  if (length > MAX_AD_DATA_LENGTH) {
    length = MAX_AD_DATA_LENGTH;
  }
  _rawData = data;
  _rawDataLength = length;
  return true;
}

bool BLEAdvertisingData::setFlags(uint8_t flags) {
  _flags = flags;
  _hasFlags = true;
  return true;
}

bool BLEAdvertisingData::addField(uint8_t type, const uint8_t *data, int length) {
  if (length < 0 || 2 + length > remainingLength()) {
    return false;
  }
  _data[_dataLength++] = length + 1;
  _data[_dataLength++] = type;
  if (length > 0) {
    memcpy(&_data[_dataLength], data, length);
    _dataLength += length;
  }
  return true;
}

bool BLEAdvertisingData::addLocalName(const char *localName) {
  int length = strlen(localName);
  if (2 + length <= remainingLength()) {
    return addField(AD_LOCAL_NAME_COMPLETE, (const uint8_t *)localName, length);
  }
  // shorten the name to what is left
  length = remainingLength() - 2;
  if (length <= 0) {
    return false;
  }
  return addField(AD_LOCAL_NAME_SHORT, (const uint8_t *)localName, length);
}

bool BLEAdvertisingData::updateData() {
  bool success = true;
  _dataLength = 0;

  if (_rawData != NULL) {
    memcpy(_data, _rawData, _rawDataLength);
    _dataLength = _rawDataLength;
    return true;
  }

  if (_hasFlags) {
    success &= addField(AD_FLAGS, &_flags, 1);
  }
  if (_advertisedServiceUuid != NULL) {
    BLEUuid uuid(_advertisedServiceUuid);
    if (uuid.length() == 2) {
      success &= addField(AD_16BIT_UUID_COMPLETE, uuid.data(), 2);
    } else if (uuid.length() == 16) {
      success &= addField(AD_128BIT_UUID_COMPLETE, uuid.data(), 16);
    }
  }
  if (_manufacturerData != NULL || _hasManufacturerCompanyId) {
    uint8_t buffer[MAX_AD_DATA_LENGTH];
    int length = 0;
    if (_hasManufacturerCompanyId) {
      buffer[length++] = _manufacturerCompanyId & 0xFF;
      buffer[length++] = _manufacturerCompanyId >> 8;
    }
    int dataLength = _manufacturerDataLength;
    if (dataLength > MAX_AD_DATA_LENGTH - length) {
      dataLength = MAX_AD_DATA_LENGTH - length;
    }
    if (dataLength > 0) {
      memcpy(&buffer[length], _manufacturerData, dataLength);
      length += dataLength;
    }
    success &= addField(AD_MANUFACTURER_DATA, buffer, length);
  }
  if (_serviceData != NULL) {
    uint8_t buffer[MAX_AD_DATA_LENGTH];
    int dataLength = _serviceDataLength;
    if (dataLength > MAX_AD_DATA_LENGTH - 2) {
      dataLength = MAX_AD_DATA_LENGTH - 2;
    }
    buffer[0] = _serviceDataUuid & 0xFF;
    buffer[1] = _serviceDataUuid >> 8;
    memcpy(&buffer[2], _serviceData, dataLength);
    success &= addField(AD_SERVICE_DATA_16BIT, buffer, 2 + dataLength);
  }
  if (_localName != NULL) {
    success &= addLocalName(_localName);
  }
  return success;
}
