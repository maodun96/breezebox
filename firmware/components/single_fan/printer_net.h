#pragma once
// Non-blocking HTTP GET over BSD sockets. The same code runs on lwIP (device) and POSIX (host tests).
#include "printer.h"
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

namespace fan_printer {
struct FetchResult {
  enum class Res : uint8_t { OK, CONNECT_FAIL, TIMEOUT, BAD } res{Res::OK};
  int http_status{};
  bool connected{};  // TCP connection was established at some point
};
// One request at a time. start() never blocks; poll() does a little work and returns true when finished.
class HttpFetch {
 public:
  virtual ~HttpFetch() = default;
  virtual void start(const std::string &ip, uint16_t port, const std::string &path, JsonScan &sink, uint32_t now) = 0;
  virtual bool poll(uint32_t now, FetchResult &out) = 0;
  virtual void cancel() = 0;
};

class SocketFetch : public HttpFetch {
 public:
  ~SocketFetch() override { cancel(); }
  void cancel() override {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
    state_ = State::IDLE;
  }
  void start(const std::string &ip, uint16_t port, const std::string &path, JsonScan &sink, uint32_t now) override {
    cancel();
    sink_ = &sink;
    started_ = now;
    result_ = FetchResult{};
    header_.clear();
    in_body_ = false;
    content_length_ = -1;
    body_seen_ = 0;
    request_ = "GET " + path + " HTTP/1.0\r\nHost: " + ip + ":" + std::to_string(port) +
               "\r\nAccept: application/json\r\nConnection: close\r\n\r\n";
    sent_ = 0;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) return fail(FetchResult::Res::CONNECT_FAIL);
    fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd_ < 0) return fail(FetchResult::Res::CONNECT_FAIL);
    ::fcntl(fd_, F_SETFL, ::fcntl(fd_, F_GETFL, 0) | O_NONBLOCK);
    const int rc = ::connect(fd_, reinterpret_cast<sockaddr *>(&addr), sizeof(addr));
    if (rc != 0 && errno != EINPROGRESS) return fail(FetchResult::Res::CONNECT_FAIL);
    state_ = State::CONNECTING;
  }
  bool poll(uint32_t now, FetchResult &out) override {
    if (state_ == State::IDLE) return false;
    if (state_ != State::DONE && uint32_t(now - started_) >= REQUEST_TIMEOUT_MS) fail(FetchResult::Res::TIMEOUT);
    if (state_ == State::CONNECTING) {
      fd_set w;
      FD_ZERO(&w);
      FD_SET(fd_, &w);
      timeval zero{0, 0};
      if (::select(fd_ + 1, nullptr, &w, nullptr, &zero) > 0) {
        int err = 0;
        socklen_t len = sizeof(err);
        ::getsockopt(fd_, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err) fail(FetchResult::Res::CONNECT_FAIL);
        else {
          result_.connected = true;
          state_ = State::SENDING;
        }
      }
    }
    if (state_ == State::SENDING) {
      const ssize_t n = ::send(fd_, request_.data() + sent_, request_.size() - sent_, 0);
      if (n > 0) sent_ += size_t(n);
      else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) fail(FetchResult::Res::BAD);
      if (state_ == State::SENDING && sent_ == request_.size()) state_ = State::READING;
    }
    for (unsigned i = 0; state_ == State::READING && i < READS_PER_POLL; i++) {
      char buf[512];
      const ssize_t n = ::recv(fd_, buf, sizeof(buf), 0);
      if (n > 0)
        consume(buf, size_t(n));
      else if (n == 0)
        finish();
      else if (errno != EAGAIN && errno != EWOULDBLOCK)
        fail(FetchResult::Res::BAD);
      else
        break;
    }
    if (state_ != State::DONE) return false;
    out = result_;
    cancel();
    return true;
  }

 private:
  enum class State : uint8_t { IDLE, CONNECTING, SENDING, READING, DONE } state_{State::IDLE};
  static constexpr unsigned READS_PER_POLL = 4, HEADER_MAX = 1024;
  int fd_{-1};
  JsonScan *sink_{};
  uint32_t started_{};
  FetchResult result_;
  std::string request_, header_;
  size_t sent_{};
  bool in_body_{};
  long content_length_{-1};
  size_t body_seen_{};
  void fail(FetchResult::Res r) {
    result_.res = r;
    state_ = State::DONE;
  }
  void finish() {
    if (!in_body_) return fail(FetchResult::Res::BAD);
    state_ = State::DONE;
  }
  void consume(const char *p, size_t n) {
    if (!in_body_) {
      header_.append(p, n);
      const size_t end = header_.find("\r\n\r\n");
      if (end == std::string::npos) {
        if (header_.size() > HEADER_MAX) fail(FetchResult::Res::BAD);
        return;
      }
      parse_header(header_.substr(0, end));
      if (state_ != State::READING) return;
      in_body_ = true;
      const std::string rest = header_.substr(end + 4);
      header_.clear();
      p = rest.data();
      n = rest.size();
      body(p, n);
      return;
    }
    body(p, n);
  }
  void body(const char *p, size_t n) {
    sink_->feed(p, n);
    body_seen_ += n;
    if (content_length_ >= 0 && body_seen_ >= size_t(content_length_)) finish();
  }
  void parse_header(std::string h) {
    for (char &c : h) c = std::tolower(static_cast<unsigned char>(c));
    if (h.compare(0, 5, "http/") != 0 || h.size() < 12) return fail(FetchResult::Res::BAD);
    result_.http_status = std::atoi(h.c_str() + h.find(' ') + 1);
    if (h.find("transfer-encoding: chunked") != std::string::npos) return fail(FetchResult::Res::BAD);
    const size_t at = h.find("content-length:");
    if (at != std::string::npos) content_length_ = std::atol(h.c_str() + at + 15);
  }
};
}  // namespace fan_printer
