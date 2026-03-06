#pragma once

#include "../BaseSerialInterface.h"
#include <Arduino.h>

class LinuxTcpInterface : public BaseSerialInterface {
  bool deviceConnected;
  bool _isEnabled;

  int listen_fd;
  int client_fd;

  struct Frame {
    uint8_t len;
    uint8_t buf[MAX_FRAME_SIZE];
  };

  #define FRAME_QUEUE_SIZE  4
  int send_queue_len;
  Frame send_queue[FRAME_QUEUE_SIZE];

  // Receive buffer for TCP stream parsing
  uint8_t recv_buf[512];
  int recv_buf_len;

  void clearBuffers() { send_queue_len = 0; recv_buf_len = 0; }

  void acceptNewClient();
  bool checkClientConnected();
  void sendQueuedFrames();

public:
  LinuxTcpInterface() {
    deviceConnected = false;
    _isEnabled = false;
    listen_fd = -1;
    client_fd = -1;
    send_queue_len = 0;
    recv_buf_len = 0;
  }

  ~LinuxTcpInterface();

  void begin(int port);

  // BaseSerialInterface methods
  void enable() override;
  void disable() override;
  bool isEnabled() const override { return _isEnabled; }

  bool isConnected() const override;
  bool isWriteBusy() const override;

  size_t writeFrame(const uint8_t src[], size_t len) override;
  size_t checkRecvFrame(uint8_t dest[]) override;
};

#if TCP_DEBUG_LOGGING && ARDUINO
  #include <Arduino.h>
  #define TCP_DEBUG_PRINT(F, ...) Serial.printf("TCP: " F, ##__VA_ARGS__)
  #define TCP_DEBUG_PRINTLN(F, ...) Serial.printf("TCP: " F "\n", ##__VA_ARGS__)
#else
  #define TCP_DEBUG_PRINT(...) {}
  #define TCP_DEBUG_PRINTLN(...) {}
#endif
