#pragma once

#include "esphome/core/defines.h"

#ifdef USE_WEBSERVER

#include "esphome/components/web_server_base/web_server_base.h"

namespace esphome {
namespace nibegw {

class NibeGwCoilPoller;

// Generic on-demand priority read task.
//
//   POST /nibegw/priority?address=43024&ttl=30
//   GET  /nibegw/priority            -> current timed priority set
//
// The request is fire-and-forget: it adds the address(es) to the poller's
// timed priority set and returns immediately. The caller then polls the normal
// entity getter (e.g. /sensor/Status%20Cooling) for the value.
class NibeGwPriorityHandler : public AsyncWebHandler {
 public:
  explicit NibeGwPriorityHandler(NibeGwCoilPoller *poller) : poller_(poller) {}

  bool canHandle(AsyncWebServerRequest *request) const override;
  void handleRequest(AsyncWebServerRequest *request) override;

 protected:
  NibeGwCoilPoller *poller_;
};

}  // namespace nibegw
}  // namespace esphome

#endif  // USE_WEBSERVER
