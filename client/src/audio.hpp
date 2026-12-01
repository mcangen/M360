// Reproductor de audio: descarga por partes o lee del disco, decodifica con FFmpeg (MP3, AAC o FLAC) y entrega PCM
// estéreo a SDL.
// Un hilo por canción. La interfaz llama a update() en cada cuadro.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <SDL3/SDL.h>
#include <cmath>
#include "local.hpp"
#include "yt/media.hpp"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
}

namespace audio {
enum State { IDLE, LOADING, PLAYING, ENDED, FAILED };

class Player {
 public:
  static constexpr int RATE = 44100;
  static constexpr double AHEAD = 6, START = 0.6;  // segundos de PCM en reserva y mínimos para empezar

  ~Player() {
    stop();
    if (stream) SDL_DestroyAudioStream(stream);
  }
  bool init() {
    const SDL_AudioSpec spec{SDL_AUDIO_F32, 2, RATE};
    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    return stream != nullptr;
  }
  // address: URL https o ruta de la carpeta de música.
  void play(const std::string& address, double at = 0) {
    stop();
    url = address;
    startAt = std::max(0.0, at);
    base = startAt;
    pushed = 0;
    cancel = finished = broken = false;
    failure = yt::Failure::NONE;
    running = false;
    current = LOADING;
    thread = yt::worker([](void* p) { static_cast<Player*>(p)->decode(); return 0; }, "music-aac", this);
    if (!thread) current = FAILED;
  }
  void stop() {
    cancel = true;
    if (thread) SDL_WaitThread(thread, nullptr);
    thread = nullptr;
    if (stream) {
      SDL_PauseAudioStreamDevice(stream);
      SDL_ClearAudioStream(stream);
    }
    running = false;
    current = IDLE;
  }
  void seek(double at) { if (!url.empty()) play(url, at); }
  void pause(bool on) {
    paused = on;
    if (on && running) SDL_PauseAudioStreamDevice(stream);
    else if (running) SDL_ResumeAudioStreamDevice(stream);
  }
  bool isPaused() const { return paused; }
  void volume(float v) { if (stream) SDL_SetAudioStreamGain(stream, v); }
  State state() const { return current; }
  yt::Failure lastFailure() const { return failure; }

  // Arranca con una reserva mínima, se detiene si se vacía y detecta el final.
  void update() {
    if (current != LOADING && current != PLAYING) return;
    const double queued = buffered();
    const bool done = finished;
    if (!running && (queued >= START || (done && queued > 0))) {
      running = true;
      current = PLAYING;
      if (!paused) SDL_ResumeAudioStreamDevice(stream);
    } else if (queued <= 0.01 && done) {
      SDL_PauseAudioStreamDevice(stream);
      running = false;
      current = broken ? FAILED : ENDED;
    } else if (running && queued <= 0.01) {
      SDL_PauseAudioStreamDevice(stream);
      running = false;
      current = LOADING;
    }
  }
  double position() {
    SDL_LockAudioStream(stream);
    const double at = base + double(pushed) / RATE - double(SDL_GetAudioStreamQueued(stream)) / (RATE * 8.0);
    SDL_UnlockAudioStream(stream);
    return std::max(0.0, at);
  }
  double buffered() { return double(SDL_GetAudioStreamQueued(stream)) / (RATE * 8.0); }

 private:
  SDL_AudioStream* stream = nullptr;
  SDL_Thread* thread = nullptr;
  std::string url;
  double startAt = 0;
  // Estos dos cambian con el bloqueo de stream tomado, para que position() los lea a la vez que la cola.
  double base = 0;
  int64_t pushed = 0;
  std::atomic_bool cancel{false}, finished{false}, broken{false};
  std::atomic<yt::Failure> failure{yt::Failure::NONE};
  bool paused = false, running = false;
  State current = IDLE;

  struct Decoder {
    AVFormatContext* fmt = avformat_alloc_context();
    AVIOContext* io = nullptr;
    AVCodecContext* codec = nullptr;
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    SwrContext* swr = nullptr;
    AVChannelLayout layout{};
    int rate = 0, format = -1, index = -1;
    std::vector<float> pcm;
    ~Decoder() {
      av_channel_layout_uninit(&layout);
      swr_free(&swr);
      av_frame_free(&frame);
      av_packet_free(&packet);
      avcodec_free_context(&codec);
      avformat_close_input(&fmt);
      if (io) av_freep(&io->buffer);
      avio_context_free(&io);
    }
    using Read = int (*)(void*, uint8_t*, int);
    using Seek = int64_t (*)(void*, int64_t, int);
    int open(void* file, Read read, Seek seek, double at) {
      if (!fmt || !packet || !frame) return AVERROR(ENOMEM);
      auto* buffer = static_cast<uint8_t*>(av_malloc(32768));
      if (!buffer) return AVERROR(ENOMEM);
      io = avio_alloc_context(buffer, 32768, 0, file, read, nullptr, seek);
      if (!io) { av_free(buffer); return AVERROR(ENOMEM); }
      fmt->pb = io;
      // FAST_SEEK: sin índice, el MP3 se busca por tamaño en vez de leerlo entero.
      fmt->flags |= AVFMT_FLAG_CUSTOM_IO | AVFMT_FLAG_FAST_SEEK;
      int r = avformat_open_input(&fmt, nullptr, nullptr, nullptr);
      if (r < 0) return r;
      // Las portadas incrustadas aparecen como pistas de video y se ignoran.
      for (unsigned i = 0; i < fmt->nb_streams && index < 0; ++i) {
        const auto id = fmt->streams[i]->codecpar->codec_id;
        if (id == AV_CODEC_ID_MP3 || id == AV_CODEC_ID_AAC || id == AV_CODEC_ID_FLAC) index = int(i);
        else fmt->streams[i]->discard = AVDISCARD_ALL;
      }
      if (index < 0) return AVERROR_STREAM_NOT_FOUND;
      auto* st = fmt->streams[index];
      const AVCodec* found = avcodec_find_decoder(st->codecpar->codec_id);
      if (!found) return AVERROR_DECODER_NOT_FOUND;
      codec = avcodec_alloc_context3(found);
      if (!codec) return AVERROR(ENOMEM);
      if ((r = avcodec_parameters_to_context(codec, st->codecpar)) < 0) return r;
      codec->pkt_timebase = st->time_base;
      codec->thread_count = 1;
      if ((r = avcodec_open2(codec, found, nullptr)) < 0) return r;
      return at > 0 ? av_seek_frame(fmt, index, int64_t(at / av_q2d(st->time_base)), AVSEEK_FLAG_BACKWARD) : 0;
    }
    double time() const {
      return frame->best_effort_timestamp == AV_NOPTS_VALUE ? NAN
          : double(frame->best_effort_timestamp) * av_q2d(fmt->streams[index]->time_base);
    }
    // Deja en pcm el cuadro convertido a estéreo flotante. Con f nulo, lo que quedaba en el conversor.
    int convert(const AVFrame* f) {
      if (f && (!swr || f->format != format || f->sample_rate != rate || av_channel_layout_compare(&layout, &f->ch_layout))) {
        swr_free(&swr);
        av_channel_layout_uninit(&layout);
        rate = f->sample_rate;
        format = f->format;
        int r = av_channel_layout_copy(&layout, &f->ch_layout);
        const AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        if (r >= 0) r = swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_FLT, RATE, &layout, AVSampleFormat(format), rate, 0, nullptr);
        if (r >= 0) r = swr_init(swr);
        if (r < 0) return r;
      }
      if (!swr) return 0;
      const int in = f ? f->nb_samples : 0, room = swr_get_out_samples(swr, in);
      if (room < 0) return room;
      pcm.resize(size_t(room) * 2);
      auto* out = reinterpret_cast<uint8_t*>(pcm.data());
      return swr_convert(swr, &out, room, f ? const_cast<const uint8_t**>(f->extended_data) : nullptr, in);
    }
  };

  bool push(const float* samples, int count) {
    SDL_LockAudioStream(stream);
    const bool ok = SDL_PutAudioStreamData(stream, samples, count * int(2 * sizeof(float)));
    if (ok) pushed += count;
    SDL_UnlockAudioStream(stream);
    return ok;
  }
  // Decodifica desde `at`. Devuelve AVERROR_EOF al terminar bien la canción.
  int run(double at, bool first) {
    if (!remote()) {
      local::DiskFile file(url);
      if (!file.f) return AVERROR(ENOENT);
      Decoder d;
      return decodeAll(d, d.open(&file, local::DiskFile::pull, local::DiskFile::seek, at), first, [&] { return std::ferror(file.f) != 0; });
    }
    yt::RangeFile file(yt::https(&cancel), url, nullptr);
    Decoder d;
    const int r = decodeAll(d, d.open(&file, yt::RangeFile::pull, yt::RangeFile::seek, at), first, [&] { return file.failed; });
    if (file.failed) failure = file.failure;
    return r;
  }
  bool remote() const { return url.starts_with("https://"); }
  template <class Failed> int decodeAll(Decoder& d, int r, bool first, Failed failed) {
    bool aligned = false;
    while (r >= 0 && !cancel) {
      while (!cancel && buffered() > AHEAD) SDL_Delay(20);
      r = av_read_frame(d.fmt, d.packet);
      const bool end = r == AVERROR_EOF && (!d.io->error || d.io->error == AVERROR_EOF) && !failed();
      if (r < 0 && !end) break;
      if (!end && d.packet->stream_index != d.index) { av_packet_unref(d.packet); continue; }
      r = avcodec_send_packet(d.codec, end ? nullptr : d.packet);
      if (!end) av_packet_unref(d.packet);
      // Un paquete dañado se salta: en MP3 puede ocurrir justo después de buscar.
      if (r == AVERROR_INVALIDDATA) { r = 0; continue; }
      while (r >= 0 && !cancel) {
        r = avcodec_receive_frame(d.codec, d.frame);
        if (r < 0) break;
        int count = d.convert(d.frame);
        if (count < 0) return count;
        const float* samples = d.pcm.data();
        if (!aligned) {
          aligned = true;
          const double t = d.time();
          SDL_LockAudioStream(stream);
          if (first && std::isfinite(t)) base = std::max(0.0, t);  // la búsqueda puede caer un poco antes o después
          SDL_UnlockAudioStream(stream);
        }
        if (count && !push(samples, count)) return AVERROR_EXTERNAL;
      }
      if (end) {
        const int tail = d.convert(nullptr);
        if (tail > 0) push(d.pcm.data(), tail);
        return AVERROR_EOF;
      }
      if (r == AVERROR(EAGAIN)) r = 0;
    }
    return cancel ? AVERROR_EXIT : r < 0 ? r : AVERROR_EXTERNAL;
  }
  void decode() {
#ifdef __XSDK__
    xsdk_thread_move(2);
#endif
    double at = startAt;
    bool first = true;
    for (int tries = 0; !cancel;) {
      const int r = run(at, first);
      if (r == AVERROR_EOF || cancel) break;
      SDL_LockAudioStream(stream);
      const double reached = base + double(pushed) / RATE;
      SDL_UnlockAudioStream(stream);
      // Los enlaces finales caducan: se pide otro y se sigue donde iba. Si avanzó, recupera los intentos.
      if (reached > at + 10) tries = 0;
      if (!remote() || ++tries > 2) { broken = true; break; }  // un archivo dañado falla igual la segunda vez
      for (int ms = 0; ms < 500 * tries && !cancel; ms += 25) SDL_Delay(25);
      if (pushed > 0) first = false;
      at = reached;
    }
    finished = true;
  }
};
}  // namespace audio
