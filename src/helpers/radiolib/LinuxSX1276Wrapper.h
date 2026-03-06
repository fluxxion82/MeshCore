#pragma once

#include "LinuxSX1276.h"
#include "RadioLibWrappers.h"

class LinuxSX1276Wrapper : public RadioLibWrapper {
public:
  LinuxSX1276Wrapper(LinuxSX1276& radio, mesh::MainBoard& board) : RadioLibWrapper(radio, board) { }
  bool isReceivingPacket() override {
    return ((LinuxSX1276 *)_radio)->isReceiving();
  }
  float getCurrentRSSI() override {
    return ((LinuxSX1276 *)_radio)->getRSSI(false);
  }
  float getLastRSSI() const override { return ((LinuxSX1276 *)_radio)->getRSSI(); }
  float getLastSNR() const override { return ((LinuxSX1276 *)_radio)->getSNR(); }

  float packetScore(float snr, int packet_len) override {
    int sf = ((LinuxSX1276 *)_radio)->spreadingFactor;
    return packetScoreInt(snr, sf, packet_len);
  }
};
