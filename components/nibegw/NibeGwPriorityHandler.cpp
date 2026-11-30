#include "NibeGwPriorityHandler.h"

#ifdef USE_WEBSERVER

#include <cstdio>
#include <cstdlib>
#include <string>

#include "NibeGwCoilPoller.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace nibegw {

static const char *const TAG = "nibegw.priority";

bool NibeGwPriorityHandler::canHandle(AsyncWebServerRequest *request) const {
  if (request->method() != HTTP_POST && request->method() != HTTP_GET) {
    return false;
  }
#ifdef USE_ESP32
  char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
  return request->url_to(url_buf) == "/nibegw/priority";
#else
  return request->url() == ESPHOME_F("/nibegw/priority");
#endif
}

void NibeGwPriorityHandler::handleRequest(AsyncWebServerRequest *request) {
  if (request->method() == HTTP_POST) {
    if (!request->hasParam("address")) {
      request->send(400, "application/json", "{\"ok\":false,\"error\":\"missing address\"}");
      return;
    }

    uint32_t ttl_s = 30;
    if (request->hasParam("ttl")) {
      ttl_s = static_cast<uint32_t>(strtoul(request->arg("ttl").c_str(), nullptr, 10));
    }
    if (ttl_s == 0) {
      ttl_s = 30;
    }
    if (ttl_s > 300) {
      ttl_s = 300;
    }

    std::string addrs = request->arg("address").c_str();
    int added = 0;
    size_t start = 0;
    while (start <= addrs.size()) {
      size_t comma = addrs.find(',', start);
      size_t end = (comma == std::string::npos) ? addrs.size() : comma;

      size_t b = start;
      while (b < end && (addrs[b] == ' ' || addrs[b] == '\t')) {
        b++;
      }
      size_t e = end;
      while (e > b && (addrs[e - 1] == ' ' || addrs[e - 1] == '\t')) {
        e--;
      }

      if (e > b) {
        uint16_t addr = static_cast<uint16_t>(strtoul(addrs.substr(b, e - b).c_str(), nullptr, 10));
        if (addr > 0) {
          this->poller_->add_priority_read(addr, ttl_s * 1000);
          added++;
        }
      }

      if (comma == std::string::npos) {
        break;
      }
      start = comma + 1;
    }

    char resp[96];
    snprintf(resp, sizeof(resp), "{\"ok\":true,\"added\":%d,\"ttl_s\":%u}", added,
             static_cast<unsigned>(ttl_s));
    request->send(200, "application/json", resp);
    return;
  }

  // GET: report the current timed priority set.
  std::string body = "{\"priority\":[";
  bool first = true;
  uint32_t now = millis();
  for (const auto &pr : this->poller_->get_priority_reads()) {
    if (!first) {
      body += ',';
    }
    first = false;
    int32_t remaining = static_cast<int32_t>(pr.expires_at - now);
    if (remaining < 0) {
      remaining = 0;
    }
    char item[64];
    snprintf(item, sizeof(item), "{\"address\":%u,\"expires_in_ms\":%d}",
             static_cast<unsigned>(pr.address), static_cast<int>(remaining));
    body += item;
  }
  body += "]}";
  request->send(200, "application/json", body.c_str());
}

}  // namespace nibegw
}  // namespace esphome

#endif  // USE_WEBSERVER
