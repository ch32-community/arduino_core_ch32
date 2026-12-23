/*
  ArduinoBLE on WCH's BLE stack: L2CAPSignalingClass

  ArduinoBLE's L2CAPSignalingClass asks centrals for the connection parameters
  of BLE.setConnectionInterval()/setSupervisionTimeout() and does the Security
  Manager Protocol. With WCH's stack, the parameter request is GAPRole's and
  pairing is the bond manager's (BLEStackWch.cpp), with BLE.setPairable()'s
  setting.
*/

#include "utility/wch/BLEChipWch.h"

#if defined(ARDUINOBLE_WCH)

#include "utility/wch/BLEStackWch.h"

#include "utility/L2CAPSignaling.h"

L2CAPSignalingClass::L2CAPSignalingClass() :
  _minInterval(0),
  _maxInterval(0),
  _supervisionTimeout(0),
  _pairing_enabled(1)
{
}

L2CAPSignalingClass::~L2CAPSignalingClass()
{
}

void L2CAPSignalingClass::addConnection(uint16_t handle, uint8_t role, uint8_t /*peerBdaddrType*/,
                                        uint8_t /*peerBdaddr*/[6], uint16_t interval,
                                        uint16_t /*latency*/, uint16_t supervisionTimeout,
                                        uint8_t /*masterClockAccuracy*/)
{
  if (role != 1) {
    // ignore
    return;
  }

  bool updateParameters = false;
  uint16_t updatedMinInterval = interval;
  uint16_t updatedMaxInterval = interval;
  uint16_t updatedSupervisionTimeout = supervisionTimeout;

  if (_minInterval && _maxInterval) {
    if (interval < _minInterval || interval > _maxInterval) {
      updatedMinInterval = _minInterval;
      updatedMaxInterval = _maxInterval;
      updateParameters = true;
    }
  }

  if (_supervisionTimeout && supervisionTimeout != _supervisionTimeout) {
    updatedSupervisionTimeout = _supervisionTimeout;
    updateParameters = true;
  }

  if (updateParameters) {
    // the Connection Parameter Update Request, by GAPRole
    bleStackRequestParameters(handle, updatedMinInterval, updatedMaxInterval, updatedSupervisionTimeout);
  }
}

void L2CAPSignalingClass::handleData(uint16_t /*connectionHandle*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

void L2CAPSignalingClass::handleSecurityData(uint16_t /*connectionHandle*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

void L2CAPSignalingClass::removeConnection(uint8_t /*handle*/, uint16_t /*reason*/)
{
}

void L2CAPSignalingClass::setConnectionInterval(uint16_t minInterval, uint16_t maxInterval)
{
  _minInterval = minInterval;
  _maxInterval = maxInterval;
}

void L2CAPSignalingClass::setSupervisionTimeout(uint16_t supervisionTimeout)
{
  _supervisionTimeout = supervisionTimeout;
}

void L2CAPSignalingClass::setPairingEnabled(uint8_t enabled)
{
  _pairing_enabled = enabled;
  bleStackSetPairable(enabled > 2 ? 1 : enabled);
}

bool L2CAPSignalingClass::isPairingEnabled()
{
  return _pairing_enabled > 0;
}

void L2CAPSignalingClass::smCalculateLTKandConfirm(uint16_t /*handle*/, uint8_t /*expectedEa*/[])
{
}

void L2CAPSignalingClass::connectionParameterUpdateRequest(uint16_t /*handle*/, uint8_t /*identifier*/,
                                                           uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

void L2CAPSignalingClass::connectionParameterUpdateResponse(uint16_t /*handle*/, uint8_t /*identifier*/,
                                                            uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

#if !defined(FAKE_L2CAP)
L2CAPSignalingClass L2CAPSignalingObj;
L2CAPSignalingClass& L2CAPSignaling = L2CAPSignalingObj;
#endif

#endif  // ARDUINOBLE_WCH
