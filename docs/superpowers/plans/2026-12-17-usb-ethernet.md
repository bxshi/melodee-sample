# USB Ethernet Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A USB Ethernet adapter puts the MPC online, and melodee.local opens from any device on that network with a PIN.

**Architecture:** The firmware's connman configures the adapter; Melodee only reads its state. One access rule decides who needs the PIN, and the web page and Screen Mirror both use it. The PIN and the sessions live in memory.

**Tech Stack:** C++17, JUCE, plain HTML/CSS/JS, Python unittest, Docker (linux/arm64).

**Spec:** `docs/superpowers/specs/2026-12-17-usb-ethernet-design.md`

## Global Constraints

- PIN: six digits from `getrandom()`; new at each start and by NEW PIN; never logged, never written to a file, never in a URL.
- Five wrong PINs from anyone: no new sign-in for 60 seconds; signed-in browsers carry on.
- While the port is a USB host or an adapter is online, every peer but 127.0.0.0/8 needs the PIN, the 192.168.155.0/28 range too.
- The USB-C computer needs no PIN otherwise: `UsbLease::may_ask()` is unchanged.
- Nothing on the MPC's internal storage is changed. No file access, locks or waits on the audio or MIDI threads.
- User text: `No adapter`, `No cable`, `Connecting`, `NETWORK`, `NEW PIN`, `Enter the PIN shown on the MPC`, `Too many wrong PINs. Try again in a minute`.
- New files start with the SPDX line and Kerem's copyright line of their repository (AGPL-3.0-only here and in `base/`, MIT in `core/`).
- Commits: subject line only, no trailers, files named one by one. `core/` and `base/` changes are committed there first. Push nothing without Kerem's word.
- `src/melodee/tools.cpp`, `shell/shell.h`, `shell/context.cpp` and `tests/melodee.cpp` hold someone else's uncommitted work: if still so, commit only this plan's hunks.
- Tests: `make -j8` and the tests that cover the change. Ask Kerem before any Docker run.

## Review Focus

1. The home network uses 192.168.155.x: its devices are asked for the PIN, not let in as the USB-C computer. (Task 4)
2. A device opens a connection and sends its request a byte at a time: the page answers others again within 15 seconds. (Task 3)
3. The adapter is pulled out, or USB HOST turned Off, during an upload: no half file stays, the row says `No adapter`, the USB-C page opens with no PIN. (Task 4, Task 6)
4. A sign-in from a phone's browser that has an old cookie from before a restart: the PIN page shows, not an error. (Task 4)
5. Two adapters, or one whose name is `usb1`: the state names one adapter and never the gadget. (Task 2)

## Files

| File | What it holds |
|---|---|
| `.local/usb-ethernet/check.sh` (ignored) | The timed test on the MPC |
| `src/melodee/net/adapter.{h,cpp}` | Which adapter is there and how it is doing |
| `src/melodee/net/page_access.{h,cpp}` | The PIN, the sessions, the wait after wrong PINs |
| `core/src/melodee/web/web_server.{h,cpp}` | `Reply::cookie`, 401 and 429, a time limit on the request's head |
| `src/melodee/web/web_app.{h,cpp}` | `Asker::Pin`, `POST /pin`, the PIN page |
| `src/melodee/web/mdns.cpp` | The interface with a cable first |
| `base/src/drivers/mirror_stream.{h,cpp}` | Screen Mirror's access rule |
| `src/melodee/melodee_app.{h,cpp}` | Reads the adapter, gives the rule to both, the fetch hook |
| `src/melodee/pages/settings_page.cpp`, `pages.cpp`, `shell/ui_state.h`, `shell/snapshot.h`, `shell/usage_log.h`, `shell/shift_pads.cpp` | The NETWORK row and page |

---

### Task 1: The adapter on the MPC, before any app code

**Files:** Create `.local/usb-ethernet/check.sh`

Needs Kerem: an adapter with a network cable, in a powered hub, put in the MPC once the script runs.

- [ ] **Step 1:** Write `check.sh SECONDS`. It starts detached, turns USB HOST On the way `../sample-base/.local/usb-host/scripts` does, and turns it Off again after SECONDS (at most 300) or on any exit. Every 2 seconds it appends to `/data/usb-ethernet.log`: each `/sys/class/net/*` name with its `device` link target, driver and carrier; `ip addr`; `ip route`; `networkctl list`; connman's `GetServices` state. Once there is an address: `nslookup github.com` and one HTTPS fetch. First and last: the audio dropout count from `device.py status`.
- [ ] **Step 2:** Run it for 20 seconds with nothing attached. Expected: the computer link comes back by itself and the log is complete.
- [ ] **Step 3:** Run it for 180 seconds with the adapter. Expected: an interface with an address and a default route, the name found, the fetch done, no new dropouts. Read `dmesg` for missing firmware (`rtl_nic`).
- [ ] **Step 4:** Write the result in the spec under "What was read", remove the script and log from the MPC, commit the spec: `docs: USB Ethernet measured on the MPC`.

**Stop here and tell Kerem** if connman gave no address, the interface was named `usb*`, or the firmware was missing. The spec's approach 2 is the fallback, and the tasks below then change.

### Task 2: The adapter's state

**Files:** Create `src/melodee/net/adapter.{h,cpp}`, `tests/adapter.cpp`, `tests/test_adapter.py` (as `tests/test_usb_host.py` builds and runs its own)

**Produces:**

```cpp
namespace melodee::net {
enum class AdapterState : uint8_t { None, NoCable, Connecting, Online };
struct InterfaceAddress { std::string interface; uint32_t address; }; // network order
struct Adapter { AdapterState state = AdapterState::None; std::string interface, address; }; // address "192.168.1.42", Online only
Adapter find_adapter(const std::string& sys_class_net, const std::vector<InterfaceAddress>& addresses);
Adapter find_adapter(); // the machine's own: /sys/class/net and getifaddrs()
std::string adapter_words(const Adapter& adapter); // "No adapter", "No cable", "Connecting", or the address
}
```

- [ ] **Step 1:** Failing tests over made-up trees. An adapter is an entry with `type` 1 whose `device` link resolves to a path with a `/usb<N>/` part and no `/gadget` part.

| Tree | Expected |
|---|---|
| `lo`, and `usb0` under `/gadget.0/` with 192.168.155.1 | None, `No adapter` |
| `eth0` under `/usb1/1-1/1-1.2/`, `carrier` 0 | NoCable |
| the same, `carrier` 1, no address; or `carrier` cannot be read | Connecting |
| the same, 169.254.3.4 only | Connecting |
| the same, 192.168.1.42 | Online, `192.168.1.42` |
| gadget `usb0` and adapter `usb1` with 10.0.0.5 | Online, interface `usb1` |
| `eth0` with no cable, `eth1` Online | Online, `eth1` |

- [ ] **Step 2:** Run `python3 -m unittest tests.test_adapter`. Expected: FAIL, no `adapter.h`.
- [ ] **Step 3:** Implement. With several adapters, the furthest state wins, then the name in order.
- [ ] **Step 4:** Run again. Expected: PASS. Commit: `feat(net): read a USB Ethernet adapter's state`.

### Task 3: The server: cookies, two statuses, a time limit

**Files:** Modify `core/src/melodee/web/web_server.{h,cpp}`; test `tests/web_server.cpp`

**Produces:** `std::string Reply::cookie` (last member, not in the constructor): a whole `Set-Cookie` value, sent when not empty. Status texts `401 Unauthorized`, `429 Too Many Requests`.

- [ ] **Step 1:** Failing tests: a reply with `cookie = "a=b; Path=/"` has the line `Set-Cookie: a=b; Path=/`; one without has no `Set-Cookie`; a cookie holding `\r` or `\n` is not sent; 401 and 429 have their texts; a client sending one byte of its head each second is closed within 17 seconds, and a second client is then answered 200.
- [ ] **Step 2:** Run `python3 -m unittest tests.test_web_server.WebServerTests` on Linux. Expected: FAIL.
- [ ] **Step 3:** Implement. The head must be whole 15 seconds after the connection is accepted; a body keeps today's limits.
- [ ] **Step 4:** Run again. Expected: PASS. Commit in `core/`: `feat(web): replies can set a cookie, and a request's head has 15 seconds`.

### Task 4: The PIN and the page behind it

**Files:** Create `src/melodee/net/page_access.{h,cpp}`, `tests/page_access.cpp`, `tests/test_page_access.py`; modify `src/melodee/web/web_app.{h,cpp}`, `tests/web_peer.cpp`

**Produces:**

```cpp
namespace melodee::net {
class PageAccess { // any thread
public:
    using Clock = std::function<uint64_t()>; // milliseconds
    explicit PageAccess(Clock clock = {});   // a PIN at once
    std::string pin() const;                 // six digits
    void renew();                            // another PIN; every session ended, the wait too
    enum class Entry { In, Wrong, Wait };
    Entry enter(const std::string& pin, std::string& token); // token: 32 hex digits, on In
    bool known(const std::string& cookie_header) const;      // a session's "melodee=<token>" among the cookies
};
}
// web_app.h
enum class Asker { Yes, No, Checking, Pin };
Asker asker_for(uint32_t peer, bool network, const std::function<Asker(uint32_t)>& cable); // network: USB host, or adapter online
void WebApp::use_access(net::PageAccess* access); // outlives the page; null: Asker::Pin is refused
```

- [ ] **Step 1:** Failing tests for `PageAccess`: the PIN is six digits and differs after `renew()`; the right PIN gives In and a token `known()` takes, alone or between other cookies; a token one digit off is not known; five wrong give Wrong, the next gives Wait even with the right PIN, for 59,999 ms, and In at 60,000; a session made before stays known during the wait; a right PIN sets the wrong count to 0; `renew()` ends sessions and the wait; the seventeenth session ends the oldest.
- [ ] **Step 2:** Failing tests for `asker_for`: 127.0.0.1 is Yes in both cases; with `network` true, 192.168.1.9 and 192.168.155.2 are Pin and `cable` is not called; with it false, the answer is `cable`'s.
- [ ] **Step 3:** Failing tests in `web_peer.cpp`, for a peer answered `Asker::Pin` with no cookie: `GET /` is 401 with the PIN page; `GET /status`, `/list`, `/file`, `/plugins`, `/mirror`, `/app.js` and `/modules.js` are 401 with the JSON error `Enter the PIN shown on the MPC`; `POST /upload` is 401 and the card stays empty; `POST /pin` with a wrong PIN is 401, after five 429 with `Too many wrong PINs. Try again in a minute`; with the right one 200 and `Set-Cookie: melodee=<token>; Path=/; HttpOnly; SameSite=Strict`; with that cookie `GET /status` is 200; with a cookie from another `PageAccess`, `GET /` is 401 with the PIN page. `Asker::Yes` needs no cookie.
- [ ] **Step 4:** Run both. Expected: FAIL.
- [ ] **Step 5:** Implement. `POST /pin` takes the PIN as its body, at most 16 bytes, and is answered before any other route. The PIN page is made in `web_app.cpp` with its style and script inside, as the bundle is behind the PIN: one number field (`inputmode="numeric"`, `autocomplete="off"`, six digits), one button, the error under it; on 200 it loads the address asked for again. Any GET of a page (a path with no extension that is not a data route) shows it.
- [ ] **Step 6:** Run again. Expected: PASS. Commit: `feat(web): a PIN for the page over a network`.

### Task 5: Screen Mirror and melodee.local

**Files:** Modify `base/src/drivers/mirror_stream.{h,cpp}`, `base/tests/mirror_stream.cpp`, `src/melodee/web/mdns.cpp`, `tests/web_server.cpp`

**Produces:**

```cpp
// mirror_stream.h. Any thread. Unset: whoever reaches it, as today.
void set_mirror_access(std::function<bool(uint32_t peer, const std::string& cookies)> rule);
```

- [ ] **Step 1:** Failing base tests: with a rule that says no, `/`, `/stream.mjpg` and `/screen.jpg` are 403; with one that takes cookie `melodee=x`, a request with it is 200; unset, all as before. A stream already open ends within a second of the rule turning to no.
- [ ] **Step 2:** Implement; the peer comes from `accept()`. Run the base's mirror test. Expected: PASS. Commit in `base/`: `feat(mirror): the app says who may watch over the network`.
- [ ] **Step 3:** Failing test for mDNS: move the choice in `own_addresses()` to `size_t first_interface(const std::vector<Candidate>&)` in `mdns.h`, `struct Candidate { unsigned index; bool running, labelled; }`. An interface with a cable (`IFF_RUNNING`) comes before one without; among equals today's order stays.
- [ ] **Step 4:** Implement, run `tests.test_web_server.WebServerTests`. Expected: PASS. Commit: `fix(net): melodee.local is answered on the interface with a cable`.

### Task 6: Wired into the app

**Files:** Modify `src/melodee/melodee_app.{h,cpp}`; test `tests/test_web_server.py`

**Consumes:** everything above. **Produces:** `Snapshot::Machine::network` (`std::string`, from `adapter_words()`), `network_online` (`bool`), `network_pin` (`std::string`).

- [ ] **Step 1:** Failing source checks beside `test_the_rule_is_given_before_the_page_opens`: `use_access(`, `set_mirror_access(` and the rule with `asker_for(` come before `web.start(`; `only_from(` still appears once.
- [ ] **Step 2:** Implement. `read_machine()` reads `find_adapter()` every 2 seconds while the port is a host, else publishes None at once. `network` in the rule is `usb_port().host()` or the state Online. The manager's network hook returns true when Online, else `asked->need(20000, stop)` as now. No name servers are set for an adapter. The mirror's rule: `Asker::Yes`, or `Asker::Pin` with `known(cookies)`.
- [ ] **Step 3:** Run `make -j8`, `tests.test_web_server`, `tests.test_usb_lease`, `tests.test_schwung_manager`. Expected: PASS. Commit: `feat(net): the MPC uses a USB Ethernet adapter`.

### Task 7: The NETWORK row and page

**Files:** Modify the page files listed above; `src/melodee/tools.cpp` (previews `aboutnetwork`, `network`, `networknone`); `docs/MELODEE.md`, `docs/guide/settings.md`, `docs/guide/projects-and-files.md`, `CHANGELOG.md`

- [ ] **Step 1:** Add the previews: SYSTEM with NETWORK in hand showing `192.168.1.42`; the page with that address, `melodee.local` and PIN `482 915`; the page with `No adapter`.
- [ ] **Step 2:** SYSTEM: `row_h` 16, NETWORK after DEVICES with `Icon::Plug`, the row constants after it moved by one. Push on it opens `PageId::Network`, added last in the enum and in `usage_log.h`, `pages.cpp` and the pages `shift_pads.cpp` lists.
- [ ] **Step 3:** The page: address and `melodee.local` on top, the PIN as two groups of three digits in `type::hero`, shown only when Online; otherwise the state's words alone. B1 BACK, B3 NEW PIN (calls `PageAccess::renew()`; no question asked first). No text under 11 px.
- [ ] **Step 4:** Render the three previews and look at each: nothing cut, nine rows inside the picture. **Send the PNGs to Kerem.**
- [ ] **Step 5:** Docs: how to connect, the powered hub, where the PIN is, plain HTTP, the adapters tried. Commit: `feat(settings): NETWORK shows the adapter, its address and the PIN`.

### Task 8: On the MPC

- [ ] **Step 1:** Deploy the build with `device.py start`. On the cable: the page opens with no PIN.
- [ ] **Step 2:** With Kerem, USB HOST On and the adapter in: the row shows the address; a phone on the network opens `http://melodee.local` and the address, and is asked for the PIN; five wrong ones lock it; the right one opens it; one module installs; NEW PIN signs the phone out.
- [ ] **Step 3:** Pull the network cable, the adapter, then USB HOST Off, the last during an upload: the words follow, no `.melodee-upload.part` stays, the page opens on the cable with no PIN.
- [ ] **Step 4:** Repeat Step 2 on firmware 1.4 if Kerem has it installed, Screen Mirror on as well. Delete the module and files made for the test. Report what was not tried.
