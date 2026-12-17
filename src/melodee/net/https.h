// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <functional>
#include <string>

// A file from the internet, through the system's libcurl (libcurl.so.4; Debian's libcurl-gnutls.so.4 where that is the
// one there), opened at run time the first time one is fetched: Melodee builds and starts without it (the MPC's
// firmware 1.4 is not known to have it), and then each fetch says NoLibrary. Nothing of the user or the device is sent:
// the User-Agent is "Melodee/<version>", no cookie, no referrer. The CA bundle is the first of the places Linux
// systems keep one that is there (libcurl's own where none is); $MELODEE_NET_CA names another (the tests' own CA).
// $MELODEE_CURL names the library (the tests name one that is not there, or one that refuses options).
namespace melodee::net {

enum class FetchError { None, NoLibrary, NoNetwork, Certificate, Http, TooLarge, Stopped, Write, Other };
struct FetchResult { FetchError error = FetchError::None; int status = 0; std::string why; };

// The caller's thread. GET, redirects followed to https only, certificates always checked. `url` must be allowed()
// (anything else is refused before anything is sent: Other), and so must the library let the protocols be limited
// (one that takes neither form of the option fetches nothing: Other). Done (None) only with an answer of 200 whose every
// byte `take` took. `timeout_s`: the whole fetch at the most, connecting included (Schwung Manager's rule). `idle_s`,
// where not 0: ended once nothing has come for that long, connecting included (NoNetwork). More than `most` bytes, or an
// answer that says it has more, ends it (TooLarge). `take` false ends it (Write). `stop` set ends it within about a
// second (Stopped), even while the server sends nothing. `size`, where given, is told the answer's length once it is
// known (not called when the server does not say). `why` says what went wrong in words; `status` is the HTTP status of
// the last answer (0 none). A TLS handshake the network cuts is NoNetwork; Certificate only where a certificate, or the
// CA bundle, was refused.
FetchResult fetch(const std::string& url, unsigned timeout_s, uint64_t most, const std::function<bool(const char*, size_t)>& take,
                  const std::atomic<bool>& stop, const std::function<void(uint64_t)>& size = {}, unsigned idle_s = 0);

// Whether `r` failed for the network's sake: asking for the internet and trying again may help (a server that answers it
// is at fault, 500 and up, is taken for one).
inline bool network_failure(const FetchResult& r) {
    return r.error == FetchError::NoNetwork || r.error == FetchError::Certificate || (r.error == FetchError::Http && r.status >= 500);
}

// Whether fetch() takes `url`: https, or plain http from an origin (http://host:port, as written there)
// $MELODEE_NET_PLAIN lists, comma-separated (the tests' servers; read once). Nothing else.
bool allowed(const std::string& url);

// The name servers fetch() has libcurl ask (CURLOPT_DNS_SERVERS), any thread: "a,b", at most three ordinary IPv4
// unicast addresses, comma-separated; empty: the system's own lookup. A list with anything else in it is refused whole
// (false), and the system's is used. The lease on the MPC's USB-C network sets it (usb_lease.h): its resolver
// (/etc/resolv.conf, connman's proxy on localhost) knows nothing of the computer's network. A libcurl built without
// c-ares cannot be told, and looks names up its own way.
bool use_name_servers(const std::string& servers);
std::string name_servers();

// What a certificate's refusal says where the clock is the likely cause at `now` (before 2026: the MPC's clock not set
// yet, so every certificate looks not yet valid); empty where it is not.
std::string clock_note(std::time_t now);

// Words for an error, as the page shows them: "no internet", "certificate"...
const char* error_name(FetchError error);

} // namespace melodee::net
