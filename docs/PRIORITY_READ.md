# On-demand priority read task (`/nibegw/priority`)

Status: experimental, **fork-only branch `exp/priority-read`** (no upstream PR).

This document describes the timed priority read task added on the
`exp/priority-read` branch. It is a small, generic addition on top of the
existing sensor poller and request queue.

## Why

Some values need to be confirmed quickly after an external action, without
adding a dedicated poll group or a per-coil entity.

Typical use case: an external controller (e.g. a Gira X1 / KNX) toggles a relay
that blocks cooling. The relay itself gives no feedback. The controller wants to
know whether the heat pump actually acknowledged the request by checking a
status coil (for example `43024 Status Cooling`), ideally within 30 seconds.

The controller can only do short HTTP requests (it cannot receive a callback or
hold a long-poll connection), so the intended pattern is:

1. controller fires a one-shot request: "read this coil at priority for 30 s",
2. controller polls the normal entity getter for the value.

## What was added

A generic HTTP task:

```
POST /nibegw/priority?address=43024&ttl=30
GET  /nibegw/priority
```

- `POST` adds the address(es) to a **timed priority set** and returns
  immediately (fire-and-forget).
- While an address is in the set, the poller keeps queueing **priority**
  `READ_TOKEN` requests for it (`NibeGwComponent::add_priority_request`) so they
  jump the normal poll queue.
- `GET` returns the current priority set (for debugging/visibility).
- The normal entity getter (e.g. `GET /sensor/Status%20Cooling`) is unchanged:
  it still returns the last published value. The priority read updates that
  sensor through the existing callback, so the caller polls the getter.

There are **no new YAML entities**, no per-coil buttons, and no fixed address in
the component. The address is provided per request.

## API

### `POST /nibegw/priority`

Query parameters:

| Parameter | Required | Description |
|---|---|---|
| `address` | yes | Coil address, or comma-separated list (`43024,43164`). Whitespace is trimmed. |
| `ttl` | no | Priority duration in seconds. Default `30`. Clamped to `1..300`. |

Responses:

```json
{"ok":true,"added":1,"ttl_s":30}
```

```json
{"ok":false,"error":"missing address"}
```
(HTTP 400)

> Note: the ESP-IDF HTTP server requires a `Content-Length` header on POST.
> Send `Content-Length: 0` (or a small body). Otherwise the server returns
> `411 Client must specify Content-Length` before the handler is reached.

Example:

```bash
curl -X POST -d "" \
  "http://192.168.0.32/nibegw/priority?address=43024&ttl=30"
```

### `GET /nibegw/priority`

Returns the currently active priority set with remaining lifetime:

```json
{"priority":[{"address":43024,"expires_in_ms":29895}]}
```

Expired entries are removed automatically.

## Behaviour / limits

- Retry cadence: `PRIORITY_RETRY_MS = 1500` ms (one priority read per address
  about every 1.5 s while active).
- Max concurrent priority addresses: `PRIORITY_MAX = 8`. When full, the entry
  that expires soonest is evicted.
- Same address requested again: its expiry is extended (coalesced, no duplicate).
- Priority reads use the existing shared `MODBUS40 / READ_TOKEN` queue
  (`REQUESTS_QUEUE_MAX = 3`, upstream component) and are inserted at the front,
  so each one delays normal polling by at most one token.
- The actual refresh rate is bounded by the pump's token cycle (roughly 1–2 s
  per request), not by the retry constant.
- No request is sent when an address expires; it simply disappears from the set.

## Implementation overview

Files:

- `components/nibegw/NibeGwPriorityHandler.h`
- `components/nibegw/NibeGwPriorityHandler.cpp`
- `components/nibegw/NibeGwCoilPoller.h`
- `components/nibegw/NibeGwCoilPoller.cpp`

`NibeGwCoilPoller`:

- `struct PriorityRead { uint16_t address; uint32_t expires_at; uint32_t last_sent; };`
- `add_priority_read(address, ttl_ms)` — add/coalesce an entry, evict soonest if
  at `PRIORITY_MAX`.
- `get_priority_reads()` — used by the GET handler.
- `build_read_request_for(address)` — single-address `READ_TOKEN` request
  (`C0 69 02 addr_lo addr_hi chk`).
- In `loop()`: expire entries, then enqueue priority reads for due addresses
  **before** normal group polling, using `add_priority_request(...)`.
- Normal group polling is resumed; the poller's own queue-refill fix
  (`634e097`) remains active.
- The existing `on_read_response_received()` still updates the coil callback and
  buffer, so the priority read is visible through the normal sensor getter.

`NibeGwPriorityHandler`:

- An `AsyncWebHandler` registered with the shared web server base.
- Matches `GET`/`POST` on `/nibegw/priority`.
- Parses `address` / `ttl`, calls the poller, returns JSON.
- Guarded by `#ifdef USE_WEBSERVER`; the whole feature is compiled out when the
  `web_server` component is not used.

### Registration / lifecycle (important)

The poller runs at `setup_priority::DATA`, which is **earlier** than the web
server. Registering the handler from `setup()` and calling
`WebServerBase::init()` there started httpd before the network/web server was
ready; the image failed to boot and the bootloader rolled back to the previous
firmware.

The handler is therefore registered **lazily from `loop()`** by
`ensure_priority_handler_()`:

- wait until `web_server_base::global_web_server_base` exists **and**
  `get_server() != nullptr`,
- then `add_handler(new NibeGwPriorityHandler(this))` once.

It does **not** call `init()`; the web server's own setup owns initialization.
`add_handler()` goes through the normal guard middleware, so `web_server` auth
(if enabled) and origin checks apply to this endpoint as well.

## Configuration

No new YAML options. Requirements:

- `web_server:` must be enabled (the endpoint lives on the shared web server).
- The `nibegw` external component must include this branch.

Example use from a controller:

```text
1. toggle the external relay
2. POST /nibegw/priority?address=43024&ttl=30
3. poll GET /sensor/Status%20Cooling every ~2 s
4. require the expected value within the 30 s window, otherwise raise a fault
```

## Verification (performed on ESP32-C3 + F1155)

- `GET /nibegw/priority` → `{"priority":[]}`
- `POST /nibegw/priority?address=43024&ttl=30` →
  `{"ok":true,"added":1,"ttl_s":30}`
- `GET /nibegw/priority` →
  `{"priority":[{"address":43024,"expires_in_ms":29895}]}`
- Device log over 8 s: 4 × `Priority read coil 43024` (~2 s apart)
- After the TTL: `GET /nibegw/priority` → `{"priority":[]}`

## Branch

- Branch: `exp/priority-read`
- Based on: `pr/writable-coils` (which itself contains `pr/sensor-polling` +
  poller queue-refill fix + writable coil support)
- Commits:
  - `20071e4` feat: on-demand priority read HTTP task (`/nibegw/priority`)
  - `5e5924e` fix: register priority handler lazily after web server is up
- Intentionally **not** opened as an upstream PR at this time.

## Possible follow-ups

- Optional server-side confirmation: accept an expected value and expose a
  result (pending/confirmed/timeout) instead of caller-side polling.
- Mirror the same primitive via an ESPHome action and/or MQTT command.
- Per-address cadence tuning, or a maximum-priority budget per group.
