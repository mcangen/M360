// Leitores para AVIO. Somente o demuxer move o cursor da sua faixa.
#pragma once
#include "client.hpp"
#include "thread.hpp"
extern "C" {
#include <libavformat/avformat.h>
}
#include <algorithm>
#include <cstdio>
#include <deque>
#include <cctype>
#include <cstring>
#include <cmath>
#include <map>
#include <SDL3/SDL.h>

namespace yt {
// Audius reparte su contenido entre servidores de terceros: no hay una lista fija de dominios. Se exige HTTPS (con
// certificado válido) y un nombre público. Así una redirección no llega a una IP ni a un equipo de la red local.
inline bool publicUrl(const string& url) {
    if (!url.starts_with("https://") || url.size() > 4096 || url.find_first_of("\\ \r\n\t") != string::npos) return false;
    const auto end = url.find_first_of("/?#",8);
    if (end == string::npos || url[end] != '/') return false;
    const string host = url.substr(8,end-8);
    if (host.empty() || host.size() > 253 ||
        host.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") != string::npos) return false;
    const auto dot = host.rfind('.');
    if (dot == string::npos || dot == 0) return false;
    string top = host.substr(dot+1);
    for (char& c : top) c = char(std::tolower(static_cast<unsigned char>(c)));
    // Un dominio público termina en letras: descarta IPv4 y los nombres de red local.
    if (top.size() < 2 || top.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != string::npos) return false;
    for (const char* local : {"local","localhost","lan","home","internal","intranet","corp","arpa","test","invalid"}) if (top == local) return false;
    return true;
}
inline Response mediaGet(Transport& net, string& url, std::vector<string> headers = {}, bool fresh = false) {
    Request req; req.url = url; req.headers = std::move(headers); req.freshConnection=fresh; req.media=true;
    long connections = 0;
    for (int hop = 0; ; hop++) {
        auto r = net.send(req);
        connections += r.newConnections; r.newConnections = connections;
        if (r.status < 300 || r.status > 399 || hop == 3 || !r.error.empty()) return r;
        if (!publicUrl(r.location)) return {0,{},"invalid_media_redirect"};
        req.url = url = r.location;
    }
}
struct RangeFile {
    static constexpr int chunk = 256 * 1024;  // unos 6 s a 320 kbps: la música empieza antes
    struct Window {
        int64_t base = 0, total = -1;
        long status = 0;
        Failure failure = Failure::NONE;
        string error;
        string bytes;
        bool contains(int64_t offset) const { return offset >= base && offset-base < int64_t(bytes.size()); }
    };
    struct Lane {
        RangeFile* owner = nullptr;
        std::unique_ptr<Transport> net;
        string url;
        Window window;
        SDL_Thread* worker = nullptr;
        std::atomic<uint64_t> bytes{0}, transferMs{0};
    } lanes[2];
    int laneCount = 1;
    int64_t pos = 0, length = -1;
    long status = 0;
    bool failed = false;
    bool aheadEnabled = true;
    Failure failure = Failure::NONE;
    string error;
    Window current;
    SDL_AtomicInt* received;
    std::atomic<unsigned> requests{0}, resumes{0}, connections{0};
    std::atomic<uint64_t> bytes{0}, transferMs{0};
    uint64_t waitMs = 0;
    std::atomic<int> receiveBuffer{0}, sendBuffer{0};
    RangeFile(std::unique_ptr<Transport> connection, string address, SDL_AtomicInt* count,
              std::unique_ptr<Transport> parallel = {}) : received(count) {
        lanes[0].net=std::move(connection);
        if (parallel) { lanes[1].net=std::move(parallel); laneCount=2; }
        for (int i=0; i<laneCount; ++i) { lanes[i].owner=this; lanes[i].url=address; }
    }
    ~RangeFile() {
        for (int i=0; i<laneCount; ++i) lanes[i].net->cancel();
        join();
    }
    static void join(Lane& lane) {
        if (lane.worker) { SDL_WaitThread(lane.worker,nullptr); lane.worker=nullptr; }
    }
    void join() { for (int i=0; i<laneCount; ++i) join(lanes[i]); }
    void fetch(Lane& lane) {
        auto& w=lane.window;
        int64_t end=w.base+std::min<int64_t>(chunk-1,INT64_MAX-w.base);
        if (w.total>=0) end=std::min(end,w.total-1);
        for (int attempt=0; attempt<4 && !lane.net->cancelled(); ++attempt) {
            int64_t begin=w.base+int64_t(w.bytes.size());
            Request req; req.media=true; req.freshConnection=attempt>0;
            req.url=lane.url;
            req.headers={"Range: bytes="+std::to_string(begin)+"-"+std::to_string(end)};
            auto r=mediaGet(*lane.net,lane.url,req.headers,req.freshConnection);
            requests++; connections+=r.newConnections;
            transferMs+=uint64_t(r.seconds*1000);
            lane.transferMs+=uint64_t(r.seconds*1000);
            receiveBuffer=r.receiveBuffer; sendBuffer=r.sendBuffer;
            w.status=r.status;
            w.failure=failureOf(r); w.error=r.error;
            long long first=0,last=0,total=0;
            bool valid=r.status==206 &&
                std::sscanf(r.contentRange.c_str()," bytes %lld-%lld/%lld",&first,&last,&total)==3 &&
                first==begin && last>=first && last<=end && total>last &&
                (w.total<0 || total==w.total) && int64_t(r.body.size())<=last-first+1 &&
                (!r.error.empty() || int64_t(r.body.size())==last-first+1);
            if (valid && (r.error.empty() || retryable(r))) {
                w.total=total;
                end=std::min(end,int64_t(total-1));
                if (!r.body.empty()) {
                    bytes+=r.body.size();
                    lane.bytes+=r.body.size();
                    if (received) SDL_AddAtomicInt(received,int(r.body.size()));
                    w.bytes+=r.body;
                }
                if (r.error.empty() && int64_t(r.body.size())==last-first+1) return;
                if (w.base+int64_t(w.bytes.size())>end) return;
            } else if (r.status==206 || !retryable(r)) {
                if (r.status==206 && !valid) { w.failure=Failure::HTTP; w.error="invalid_content_range"; }
                break;
            }
            if (attempt==3 || !lane.net->backoff(150u << attempt)) break;
            resumes++;
        }
        // Nunca publica uma janela incompleta como EOF: o demuxer deve receber erro na posição exata.
        w.bytes.clear();
    }
    void prefetch() {
        int64_t next=current.base+int64_t(current.bytes.size());
        for (int i=0; i<laneCount && next<length; ++i) {
            bool exists=false;
            for (int j=0; j<laneCount; ++j)
                if (lanes[j].window.base==next && (lanes[j].worker || !lanes[j].window.bytes.empty())) exists=true;
            if (!exists) for (int j=0; j<laneCount; ++j) {
                auto& lane=lanes[j];
                if (lane.worker || !lane.window.bytes.empty()) continue;
                lane.window={}; lane.window.base=next; lane.window.total=length;
                lane.worker=yt::worker([](void* p) {
                    auto& lane=*static_cast<Lane*>(p); lane.owner->fetch(lane); return 0;
                },"range",&lane);
                // Falha de criação de thread mantém a leitura síncrona disponível.
                if (!lane.worker) lane.window={};
                break;
            }
            next+=chunk;
        }
    }
    int read(uint8_t* dst, int size) {
        if (size<=0) return AVERROR(EINVAL);
        if (lanes[0].net->cancelled()) return AVERROR_EXIT;
        if (failed) return AVERROR(EIO);
        if (length>=0 && pos>=length) return AVERROR_EOF;
        if (!current.contains(pos)) {
            bool found=false;
            for (int i=0; i<laneCount; ++i) {
                auto& lane=lanes[i];
                // base não muda enquanto o worker está ativo; bytes só são lidos após join.
                if ((lane.worker || !lane.window.bytes.empty()) && lane.window.base==pos) {
                    uint64_t began=SDL_GetTicks(); join(lane); waitMs+=SDL_GetTicks()-began;
                    current=std::move(lane.window); lane.window={}; found=true; break;
                }
            }
            if (!found) {
                uint64_t began=SDL_GetTicks(); join(); waitMs+=SDL_GetTicks()-began;
                for (int i=0; i<laneCount; ++i) lanes[i].window={};
                auto& lane=lanes[0]; lane.window.base=pos; lane.window.total=length;
                began=SDL_GetTicks(); fetch(lane); waitMs+=SDL_GetTicks()-began;
                current=std::move(lane.window); lane.window={};
            }
            if (!current.contains(pos)) {
                status=current.status; failure=current.failure; error=current.error; failed=true; return AVERROR(EIO);
            }
            length=current.total;
        }
        size_t off=size_t(pos-current.base), n=std::min(size_t(size),current.bytes.size()-off);
        std::memcpy(dst,current.bytes.data()+off,n); pos+=n;
        if (aheadEnabled) prefetch();
        return int(n);
    }
    static int pull(void* p, uint8_t* dst, int size) { return static_cast<RangeFile*>(p)->read(dst, size); }
    static int64_t seek(void* p, int64_t offset, int whence) {
        auto& f = *static_cast<RangeFile*>(p);
        whence &= ~AVSEEK_FORCE;
        if (whence == AVSEEK_SIZE) return f.length >= 0 ? f.length : AVERROR(ENOSYS);
        int64_t from = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? f.pos : whence == SEEK_END ? f.length : -1;
        if (from < 0 || offset < -from || offset > INT64_MAX - from) return AVERROR(EINVAL);
        return f.pos = from + offset;
    }
};
}
