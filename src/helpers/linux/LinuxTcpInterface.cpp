#include "LinuxTcpInterface.h"

#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <errno.h>
#include <string.h>

static void setNonBlocking(int fd) {
  int flags = fcntl(fd, F_GETFL, 0);
  if (flags >= 0) {
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
  }
}

LinuxTcpInterface::~LinuxTcpInterface() {
  if (client_fd >= 0) close(client_fd);
  if (listen_fd >= 0) close(listen_fd);
}

void LinuxTcpInterface::begin(int port) {
  listen_fd = socket(AF_INET, SOCK_STREAM, 0);
  if (listen_fd < 0) {
    Serial.println("TCP: socket() failed");
    return;
  }

  int opt = 1;
  setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = INADDR_ANY;
  addr.sin_port = htons(port);

  if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
    Serial.printf("TCP: bind() failed on port %d: %s\n", port, strerror(errno));
    close(listen_fd);
    listen_fd = -1;
    return;
  }

  if (listen(listen_fd, 1) < 0) {
    Serial.printf("TCP: listen() failed: %s\n", strerror(errno));
    close(listen_fd);
    listen_fd = -1;
    return;
  }

  setNonBlocking(listen_fd);

  Serial.printf("TCP: listening on port %d\n", port);
}

void LinuxTcpInterface::enable() {
  if (_isEnabled) return;
  _isEnabled = true;
  clearBuffers();
}

void LinuxTcpInterface::disable() {
  _isEnabled = false;
}

bool LinuxTcpInterface::isConnected() const {
  return deviceConnected;
}

bool LinuxTcpInterface::isWriteBusy() const {
  return false;
}

size_t LinuxTcpInterface::writeFrame(const uint8_t src[], size_t len) {
  if (len > MAX_FRAME_SIZE) {
    TCP_DEBUG_PRINTLN("writeFrame(), frame too big, len=%zu", len);
    return 0;
  }

  if (deviceConnected && len > 0) {
    if (send_queue_len >= FRAME_QUEUE_SIZE) {
      TCP_DEBUG_PRINTLN("writeFrame(), send_queue is full!");
      return 0;
    }

    send_queue[send_queue_len].len = len;
    memcpy(send_queue[send_queue_len].buf, src, len);
    send_queue_len++;

    return len;
  }
  return 0;
}

void LinuxTcpInterface::acceptNewClient() {
  if (listen_fd < 0) return;

  struct pollfd pfd;
  pfd.fd = listen_fd;
  pfd.events = POLLIN;
  pfd.revents = 0;

  if (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN)) {
    int new_fd = accept(listen_fd, NULL, NULL);
    if (new_fd >= 0) {
      // Disconnect existing client
      if (client_fd >= 0) {
        close(client_fd);
        TCP_DEBUG_PRINTLN("Replaced existing connection");
      }

      client_fd = new_fd;
      setNonBlocking(client_fd);

      // Disable Nagle's algorithm for low-latency framing
      int opt = 1;
      setsockopt(client_fd, IPPROTO_TCP, TCP_NODELAY, &opt, sizeof(opt));

      deviceConnected = true;
      clearBuffers();
      Serial.println("TCP: client connected");
    }
  }
}

bool LinuxTcpInterface::checkClientConnected() {
  if (client_fd < 0) {
    if (deviceConnected) {
      deviceConnected = false;
      Serial.println("TCP: client disconnected");
    }
    return false;
  }

  // Peek to detect EOF (client disconnect)
  char peek;
  int r = recv(client_fd, &peek, 1, MSG_PEEK | MSG_DONTWAIT);
  if (r == 0) {
    // EOF - client disconnected
    close(client_fd);
    client_fd = -1;
    deviceConnected = false;
    Serial.println("TCP: client disconnected");
    return false;
  }
  // r < 0 with EAGAIN/EWOULDBLOCK is normal (no data yet)
  // r > 0 means data available

  if (!deviceConnected) {
    deviceConnected = true;
  }
  return true;
}

void LinuxTcpInterface::sendQueuedFrames() {
  while (send_queue_len > 0 && client_fd >= 0) {
    int len = send_queue[0].len;

    uint8_t pkt[3 + MAX_FRAME_SIZE];
    pkt[0] = '>';
    pkt[1] = (len & 0xFF);  // LSB
    pkt[2] = (len >> 8);    // MSB
    memcpy(&pkt[3], send_queue[0].buf, len);

    ssize_t written = write(client_fd, pkt, 3 + len);
    if (written < 0) {
      if (errno == EAGAIN || errno == EWOULDBLOCK) {
        break;  // Try again next loop
      }
      // Write error - client probably disconnected
      close(client_fd);
      client_fd = -1;
      deviceConnected = false;
      Serial.println("TCP: write error, client disconnected");
      return;
    }

    // Remove from queue
    send_queue_len--;
    for (int i = 0; i < send_queue_len; i++) {
      send_queue[i] = send_queue[i + 1];
    }
  }
}

size_t LinuxTcpInterface::checkRecvFrame(uint8_t dest[]) {
  // Check for new connections
  acceptNewClient();

  // Check if client is still connected
  if (!checkClientConnected()) return 0;

  // Send any queued frames first
  sendQueuedFrames();

  // Read available data into recv buffer
  if (client_fd >= 0 && recv_buf_len < (int)sizeof(recv_buf)) {
    ssize_t n = read(client_fd, recv_buf + recv_buf_len, sizeof(recv_buf) - recv_buf_len);
    if (n > 0) {
      recv_buf_len += n;
    } else if (n == 0) {
      // EOF
      close(client_fd);
      client_fd = -1;
      deviceConnected = false;
      Serial.println("TCP: client disconnected (EOF on read)");
      return 0;
    }
    // n < 0 with EAGAIN is normal
  }

  // Try to parse a complete frame from recv buffer
  // Frame format: '<' + len_le16(2) + payload(len)
  while (recv_buf_len >= 3) {
    if (recv_buf[0] != '<') {
      // Skip bad byte, scan for next '<'
      int skip = 1;
      while (skip < recv_buf_len && recv_buf[skip] != '<') skip++;
      recv_buf_len -= skip;
      if (recv_buf_len > 0) memmove(recv_buf, recv_buf + skip, recv_buf_len);
      continue;
    }

    uint16_t payload_len = recv_buf[1] | (recv_buf[2] << 8);
    if (payload_len > MAX_FRAME_SIZE) {
      // Bad length, skip this marker
      recv_buf_len--;
      memmove(recv_buf, recv_buf + 1, recv_buf_len);
      continue;
    }

    if (recv_buf_len < 3 + (int)payload_len) {
      break;  // Incomplete frame, wait for more data
    }

    // Complete frame - copy payload to dest
    memcpy(dest, recv_buf + 3, payload_len);

    // Remove consumed bytes from buffer
    int consumed = 3 + payload_len;
    recv_buf_len -= consumed;
    if (recv_buf_len > 0) memmove(recv_buf, recv_buf + consumed, recv_buf_len);

    return payload_len;
  }

  return 0;
}
