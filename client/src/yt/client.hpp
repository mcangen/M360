// Uma instância por worker de rede. O dono pode cancelar uma operação pela flag.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <time.h>

namespace yt {
using std::string;
enum class Failure { NONE, NETWORK, DNS, TLS, TLS_DATE, HTTP, JSON, CANCELLED };
struct NetworkTiming {
    double dnsMs=-1, tcpMs=-1, tlsMs=-1, firstByteMs=-1, callbackGapMs=0;
    long osError=0;
    int nonblocking=-1;
    const char* phase="dns";
};
using NetworkTrace=std::function<void(const char*,double)>;
struct Response {
    long status = 0;
    string body, error, contentRange, location;
    long newConnections = 0;
    Failure failure = Failure::NONE;
    bool retryable = false;
    double seconds = 0;
    int receiveBuffer = 0, sendBuffer = 0;
    long transportCode = 0, tlsVerify = -1;
    int tlsCode = 0;
    string transportDetail;
    NetworkTiming timing;
};
// Pedido com identidade própria: user agent, cabeçalhos extras e os cookies que o worker já recebeu.
struct Request {
    string url, body, agent;
    bool form = false;
    std::vector<string> headers;
    bool freshConnection = false, media = false;
    long readBuffer = 64 * 1024;
    size_t maxBytes = 0;
    long connectTimeoutMs = 0, timeoutMs = 0;
    NetworkTrace trace;
};
struct Transport {
    virtual ~Transport() = default;
    virtual Response request(const string& url, const string& body = {}, bool form = false) = 0;
    virtual Response send(const Request& r) { return request(r.url, r.body, r.form); }
    virtual bool cancelled() const { return false; }
    virtual void cancel() {}
    virtual bool backoff(unsigned ms);
};
inline const char* failureName(Failure f) {
    switch (f) {
    case Failure::NETWORK: return "network";
    case Failure::TLS: return "tls";
    case Failure::TLS_DATE: return "tls_date";
    case Failure::DNS: return "dns";
    case Failure::HTTP: return "http";
    case Failure::JSON: return "json";
    case Failure::CANCELLED: return "cancelled";
    default: return "none";
    }
}
inline Failure failureOf(const Response& r) {
    if (r.failure != Failure::NONE) return r.failure;
    if (r.error == "cancelled") return Failure::CANCELLED;
    if (!r.error.empty()) return r.error.find("tls") != string::npos ? Failure::TLS : Failure::NETWORK;
    return r.status != 200 && r.status != 206 ? Failure::HTTP : Failure::NONE;
}
inline bool retryable(const Response& r) {
    if (r.failure != Failure::NONE) return r.retryable;
    if (!r.error.empty()) return failureOf(r)==Failure::NETWORK && r.error!="invalid_media_redirect";
    return r.status==408 || r.status==429 || r.status==500 || r.status==502 || r.status==503 || r.status==504;
}
inline bool Transport::backoff(unsigned ms) {
    const timespec delay{0,25000000};
    for (unsigned elapsed=0; elapsed<ms && !cancelled(); elapsed+=25) nanosleep(&delay,nullptr);
    return !cancelled();
}
std::unique_ptr<Transport> https(const std::atomic_bool* cancel = nullptr);
}
