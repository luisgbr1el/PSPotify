#include "cspot_player.h"
#include "storage.h"

#include <pspaudio.h>
#include <pspkernel.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <malloc.h>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <cjson/cJSON.h>
#include <curl/curl.h>

#include "AccessKeyFetcher.h"
#include "ApResolve.h"
#include "AudioSink.h"
#include "BellLogger.h"
#include "CSpotContext.h"
#include "LoginBlob.h"
#include "PlainConnection.h"
#include "SpircHandler.h"
#include "TrackPlayer.h"
#include "protobuf/authentication.pb.h"

#define PSP_FRAME_SAMPLES 1024
#define PSP_FRAME_BYTES   (PSP_FRAME_SAMPLES * 4)
#define PSP_RING_SIZE     (128 * 1024)

class PspAudioSink : public AudioSink {
public:
    PspAudioSink()
        : channel_(-1), volume_(0x8000), cur_buf_(0), last_rc_(0),
          ring_r_(0), ring_w_(0), ring_used_(0), running_(true), audio_thid_(-1) {
        softwareVolumeControl = false;
        frame_buf_[0] = (uint8_t *)memalign(64, PSP_FRAME_BYTES);
        frame_buf_[1] = (uint8_t *)memalign(64, PSP_FRAME_BYTES);
        ring_ = (uint8_t *)malloc(PSP_RING_SIZE);
        if (frame_buf_[0]) memset(frame_buf_[0], 0, PSP_FRAME_BYTES);
        if (frame_buf_[1]) memset(frame_buf_[1], 0, PSP_FRAME_BYTES);
    }

    ~PspAudioSink() override {
        running_ = false;
        if (audio_thid_ >= 0) {
            SceUInt t = 200 * 1000;
            if (sceKernelWaitThreadEnd(audio_thid_, &t) < 0) {
                sceKernelTerminateDeleteThread(audio_thid_);
            } else {
                sceKernelDeleteThread(audio_thid_);
            }
            audio_thid_ = -1;
        }
        if (channel_ >= 0) {
            sceAudioChRelease(channel_);
            channel_ = -1;
        }
        free(frame_buf_[0]);
        free(frame_buf_[1]);
        free(ring_);
    }

    bool setParams(uint32_t sampleRate, uint8_t channelCount, uint8_t bitDepth) override {
        (void)sampleRate;
        (void)channelCount;
        (void)bitDepth;
        if (channel_ < 0) {
            channel_ = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, PSP_FRAME_SAMPLES, PSP_AUDIO_FORMAT_STEREO);
        }
        if (channel_ >= 0 && audio_thid_ < 0) {
            audio_thid_ = sceKernelCreateThread("psp_audio_out", audioThreadEntry,
                                                0x12, 16 * 1024, PSP_THREAD_ATTR_USER, NULL);
            if (audio_thid_ >= 0) {
                PspAudioSink *self = this;
                sceKernelStartThread(audio_thid_, sizeof(self), &self);
            }
        }
        return channel_ >= 0;
    }

    int channelId() const { return channel_; }
    int lastRc() const { return last_rc_; }
    int volumePercent() const { return (volume_ * 100) / PSP_AUDIO_VOLUME_MAX; }

    void setVolumePercent(int pct) {
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        volume_ = (pct * PSP_AUDIO_VOLUME_MAX) / 100;
    }

    void flush() {
        std::lock_guard<std::mutex> lk(ring_mtx_);
        ring_r_ = 0;
        ring_w_ = 0;
        ring_used_ = 0;
    }

    void feedPCMFrames(const uint8_t *buffer, size_t bytes) override {
        if (!buffer || bytes == 0) {
            return;
        }
        if (channel_ < 0) {
            if (!setParams(44100, 2, 16)) {
                return;
            }
        }
        if (!ring_ || !frame_buf_[0] || !frame_buf_[1]) {
            return;
        }

        size_t offset = 0;
        while (offset < bytes && running_) {
            size_t wrote = 0;
            {
                std::lock_guard<std::mutex> lk(ring_mtx_);
                size_t space = PSP_RING_SIZE - ring_used_;
                if (space > 0) {
                    size_t chunk = (bytes - offset < space) ? (bytes - offset) : space;
                    size_t first = PSP_RING_SIZE - ring_w_;
                    if (chunk <= first) {
                        memcpy(ring_ + ring_w_, buffer + offset, chunk);
                    } else {
                        memcpy(ring_ + ring_w_, buffer + offset, first);
                        memcpy(ring_, buffer + offset + first, chunk - first);
                    }
                    ring_w_ = (ring_w_ + chunk) % PSP_RING_SIZE;
                    ring_used_ += chunk;
                    wrote = chunk;
                }
            }
            if (wrote > 0) {
                offset += wrote;
            } else {
                sceKernelDelayThread(2 * 1000);
            }
        }
    }

private:
    static int audioThreadEntry(SceSize args, void *argp) {
        (void)args;
        PspAudioSink *self = *(PspAudioSink **)argp;
        self->audioLoop();
        return 0;
    }

    void audioLoop() {
        while (running_) {
            bool ready = false;
            uint8_t *dst = frame_buf_[cur_buf_];
            {
                std::lock_guard<std::mutex> lk(ring_mtx_);
                if (ring_used_ >= PSP_FRAME_BYTES) {
                    size_t first = PSP_RING_SIZE - ring_r_;
                    if (PSP_FRAME_BYTES <= first) {
                        memcpy(dst, ring_ + ring_r_, PSP_FRAME_BYTES);
                    } else {
                        memcpy(dst, ring_ + ring_r_, first);
                        memcpy(dst + first, ring_, PSP_FRAME_BYTES - first);
                    }
                    ring_r_ = (ring_r_ + PSP_FRAME_BYTES) % PSP_RING_SIZE;
                    ring_used_ -= PSP_FRAME_BYTES;
                    ready = true;
                }
            }
            if (ready) {
                sceKernelDcacheWritebackRange(dst, PSP_FRAME_BYTES);
                last_rc_ = sceAudioOutputBlocking(channel_, volume_, dst);
                if (last_rc_ < 0) {
                    sceAudioChRelease(channel_);
                    channel_ = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, PSP_FRAME_SAMPLES, PSP_AUDIO_FORMAT_STEREO);
                }
                cur_buf_ ^= 1;
            } else {
                sceKernelDelayThread(3 * 1000);
            }
        }
    }

    int channel_;
    int volume_;
    int cur_buf_;
    int last_rc_;
    uint8_t *frame_buf_[2];
    uint8_t *ring_;
    size_t ring_r_;
    size_t ring_w_;
    size_t ring_used_;
    std::mutex ring_mtx_;
    std::atomic<bool> running_;
    SceUID audio_thid_;
};

static std::atomic<bool> g_cspot_running{false};
static std::atomic<bool> g_cspot_ready{false};
static std::atomic<bool> g_cspot_paused{false};
static std::atomic<bool> g_cspot_eof{false};
static SceUID g_cspot_thid = -1;
static std::mutex g_cspot_mtx;
static std::mutex g_log_mtx;
static std::mutex g_track_mtx;
static CspotTrackState g_track_state = {};
static std::shared_ptr<cspot::Context> g_ctx;
static std::shared_ptr<cspot::SpircHandler> g_handler;
static PspAudioSink *g_sink_ptr = nullptr;
static char g_status[128] = "cspot: idle";
static char g_device_id[64] = "";
static std::string g_pending_track_id;
static std::string g_init_user;
static std::string g_init_tok;
static std::string g_init_json;

static void log_line(const char *msg) {
    std::lock_guard<std::mutex> lk(g_log_mtx);
    SceUID fd = sceIoOpen(PSPOTIFY_BASE_DIR "/cspot.log",
                          PSP_O_WRONLY | PSP_O_CREAT | PSP_O_APPEND, 0777);
    if (fd >= 0) {
        sceIoWrite(fd, msg, strlen(msg));
        sceIoWrite(fd, "\n", 1);
        sceIoClose(fd);
    }
}

static void set_status(const char *msg) {
    {
        std::lock_guard<std::mutex> lk(g_cspot_mtx);
        snprintf(g_status, sizeof(g_status), "%s", msg);
    }
    log_line(msg);
}

class PspFileLogger : public bell::AbstractLogger {
public:
    void debug(std::string, int, std::string, const char *, ...) override {}
    void error(std::string fn, int line, std::string sub, const char *fmt, ...) override {
        char msg[256];
        va_list args;
        va_start(args, fmt);
        vsnprintf(msg, sizeof(msg), fmt, args);
        va_end(args);
        char linebuf[320];
        snprintf(linebuf, sizeof(linebuf), "[E %s:%d %s] %s", fn.c_str(), line, sub.c_str(), msg);
        set_status(linebuf);
    }
    void info(std::string fn, int line, std::string sub, const char *fmt, ...) override {
        char msg[256];
        va_list args;
        va_start(args, fmt);
        vsnprintf(msg, sizeof(msg), fmt, args);
        va_end(args);
        char linebuf[320];
        snprintf(linebuf, sizeof(linebuf), "[I %s:%d %s] %s", fn.c_str(), line, sub.c_str(), msg);
        log_line(linebuf);
    }
};

static PspFileLogger g_psp_logger;

static size_t ap_curl_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    std::string *s = (std::string *)userdata;
    s->append((const char *)ptr, size * nmemb);
    return size * nmemb;
}

static std::string fetch_ap_via_curl(void) {
    CURL *curl = curl_easy_init();
    if (!curl) return "";
    std::string body;
    curl_easy_setopt(curl, CURLOPT_URL, "https://apresolve.spotify.com/");
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "PSPotify/0.3 (PSP)");
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, ap_curl_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    CURLcode res = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    if (res != CURLE_OK || body.empty()) return "";

    cJSON *root = cJSON_Parse(body.c_str());
    if (!root) return "";
    cJSON *list = cJSON_GetObjectItemCaseSensitive(root, "ap_list");
    cJSON *first = cJSON_IsArray(list) ? cJSON_GetArrayItem(list, 0) : NULL;
    std::string ap = (cJSON_IsString(first) && first->valuestring) ? first->valuestring : "";
    cJSON_Delete(root);
    return ap;
}

static void cspot_worker(std::string username, std::string access_token, std::string cspot_json) {
    bell::bellGlobalLogger = &g_psp_logger;

    try {
        set_status("cspot: creating LoginBlob...");
        if (!access_token.empty()) {
            cspot::AccessKeyFetcher::setFallbackToken(access_token);
        }

        auto blob = std::make_shared<cspot::LoginBlob>("PSPotify");

        set_status("cspot: loading credentials...");
        if (!cspot_json.empty()) {
            blob->loadJson(cspot_json);
        } else if (!access_token.empty()) {
            blob->authType = AuthenticationType_AUTHENTICATION_SPOTIFY_TOKEN;
            blob->authData = std::vector<uint8_t>(access_token.begin(), access_token.end());
            blob->username = username;
        } else {
            set_status("cspot: missing credentials");
            g_cspot_running = false;
            return;
        }

        auto ctx = cspot::Context::createFromBlob(blob);
        snprintf(g_device_id, sizeof(g_device_id), "%s", ctx->config.deviceId.c_str());
        ctx->config.audioFormat = AudioFormat_OGG_VORBIS_96;
        ctx->config.volume = 52428; /* 80% inicial para nao comecar mutado */

        bool connected = false;
        for (int attempt = 0; attempt < 3 && g_cspot_running && !connected; attempt++) {
            try {
                std::string apAddr = fetch_ap_via_curl();
                if (apAddr.empty()) {
                    apAddr = "ap.spotify.com:4070";
                }
                char msg[128];
                snprintf(msg, sizeof(msg), "cspot: connecting %s...", apAddr.c_str());
                set_status(msg);

                auto conn = std::make_unique<cspot::PlainConnection>();
                conn->timeoutHandler = [ctx]() {
                    return ctx->session->triggerTimeout();
                };
                conn->connect(apAddr);
                ctx->session->connect(std::move(conn));

                set_status("cspot: authenticating...");
                ctx->config.authData = ctx->session->authenticate(blob);
                connected = true;
            } catch (const std::exception &e) {
                char emsg[128];
                snprintf(emsg, sizeof(emsg), "cspot: connect failed (%d/3): %.60s", attempt + 1, e.what());
                set_status(emsg);
                if (attempt < 2 && g_cspot_running) {
                    sceKernelDelayThread(1500 * 1000);
                }
            }
        }
        if (!connected || !g_cspot_running) {
            g_cspot_running = false;
            return;
        }

        if (ctx->config.authData.empty()) {
            set_status("cspot: auth failed");
            g_cspot_running = false;
            return;
        }

        std::string saved = ctx->getCredentialsJson();
        if (!saved.empty()) {
            storage_write_file(PSPOTIFY_BASE_DIR "/cspot_auth.json", saved.c_str(), saved.size());
        }

        auto sink = std::make_unique<PspAudioSink>();
        bool audio_ok = sink->setParams(44100, 2, 16);
        sink->setVolumePercent(80);
        PspAudioSink *raw_sink = sink.get();
        {
            char amsg[64];
            snprintf(amsg, sizeof(amsg), "cspot: sceAudio ch=%d ok=%d", raw_sink->channelId(), audio_ok ? 1 : 0);
            set_status(amsg);
        }

        auto handler = std::make_shared<cspot::SpircHandler>(ctx);
        g_cspot_paused = false;

        handler->setEventHandler(
            [raw_sink](std::unique_ptr<cspot::SpircHandler::Event> event) {
                switch (event->eventType) {
                    case cspot::SpircHandler::EventType::PLAY_PAUSE: {
                        bool paused = std::get<bool>(event->data);
                        g_cspot_paused = paused;
                        log_line(paused ? "event: PLAY_PAUSE(paused=1)" : "event: PLAY_PAUSE(paused=0)");
                        std::lock_guard<std::mutex> lk(g_track_mtx);
                        g_track_state.is_playing = !paused;
                        break;
                    }
                    case cspot::SpircHandler::EventType::VOLUME: {
                        int vol = std::get<int>(event->data);
                        int pct = (vol * 100) / 65535;
                        char vmsg[64];
                        snprintf(vmsg, sizeof(vmsg), "event: VOLUME pct=%d", pct);
                        log_line(vmsg);
                        if (pct > 0 || g_cspot_ready) {
                            raw_sink->setVolumePercent(pct);
                        }
                        break;
                    }
                    case cspot::SpircHandler::EventType::TRACK_INFO: {
                        auto info = std::get<cspot::TrackInfo>(event->data);
                        std::lock_guard<std::mutex> lk(g_track_mtx);
                        snprintf(g_track_state.track_id, sizeof(g_track_state.track_id), "%s", info.trackId.c_str());
                        snprintf(g_track_state.title, sizeof(g_track_state.title), "%s", info.name.c_str());
                        snprintf(g_track_state.artist, sizeof(g_track_state.artist), "%s", info.artist.c_str());
                        snprintf(g_track_state.album, sizeof(g_track_state.album), "%s", info.album.c_str());
                        snprintf(g_track_state.image_url, sizeof(g_track_state.image_url), "%s", info.imageUrl.c_str());
                        g_track_state.duration_ms = info.duration;
                        g_track_state.progress_ms = 0;
                        g_track_state.is_playing = !g_cspot_paused;
                        g_track_state.valid = true;
                        break;
                    }
                    case cspot::SpircHandler::EventType::PLAYBACK_START: {
                        g_cspot_paused = false;
                        g_cspot_eof = false;
                        raw_sink->flush();
                        if (raw_sink->volumePercent() == 0) {
                            raw_sink->setVolumePercent(80);
                        }
                        log_line("event: PLAYBACK_START");
                        {
                            std::lock_guard<std::mutex> lk(g_track_mtx);
                            g_track_state.is_playing = true;
                            g_track_state.progress_ms = 0;
                        }
                        set_status("cspot: loading track...");
                        break;
                    }
                    case cspot::SpircHandler::EventType::SEEK: {
                        int pos = std::get<int>(event->data);
                        raw_sink->flush();
                        std::lock_guard<std::mutex> lk(g_track_mtx);
                        g_track_state.progress_ms = pos;
                        break;
                    }
                    case cspot::SpircHandler::EventType::FLUSH:
                    case cspot::SpircHandler::EventType::DISC:
                        raw_sink->flush();
                        break;
                    case cspot::SpircHandler::EventType::DEPLETED:
                        g_cspot_eof = true;
                        break;
                    default:
                        break;
                }
            });

        handler->subscribeToMercury();
        ctx->session->startTask();
        handler->setRemoteVolume(52428);
        sceKernelDelayThread(1200 * 1000);

        auto trackPlayer = handler->getTrackPlayer();
        size_t last_hash = 0;
        int pcm_calls = 0;
        std::hash<std::string_view> hash_fn;
        trackPlayer->setDataCallback([raw_sink, &handler, &last_hash, &pcm_calls, &hash_fn](
                                         uint8_t *data, size_t bytes, std::string_view trackId) -> size_t {
            while (g_cspot_paused && g_cspot_running) {
                sceKernelDelayThread(10 * 1000);
            }
            if (!g_cspot_running) {
                return 0;
            }
            size_t h = hash_fn(trackId);
            if (h != last_hash) {
                last_hash = h;
                pcm_calls = 0;
                handler->notifyAudioReachedPlayback();
            }
            if (bytes > 0) {
                pcm_calls++;
                if (pcm_calls == 1 || pcm_calls == 20 || pcm_calls == 50) {
                    const int16_t *s = (const int16_t *)data;
                    char pmsg[128];
                    snprintf(pmsg, sizeof(pmsg), "PCM #%d bytes=%u rc=%d s=[%d,%d,%d,%d]",
                             pcm_calls, (unsigned)bytes, raw_sink->lastRc(),
                             bytes >= 2 ? s[0] : 0, bytes >= 4 ? s[1] : 0,
                             bytes >= 6 ? s[2] : 0, bytes >= 8 ? s[3] : 0);
                    log_line(pmsg);
                    if (pcm_calls == 1) {
                        set_status("cspot: playing PCM audio!");
                    }
                }
            }
            raw_sink->feedPCMFrames(data, bytes);
            return bytes;
        });

        {
            std::lock_guard<std::mutex> lk(g_cspot_mtx);
            g_ctx = ctx;
            g_handler = handler;
            g_sink_ptr = raw_sink;
        }

        g_cspot_ready = true;
        set_status("cspot: connected and ready!");

        while (g_cspot_running) {
            try {
                ctx->session->handlePacket();
            } catch (const std::exception &e) {
                char rmsg[128];
                snprintf(rmsg, sizeof(rmsg), "cspot: reconnecting (%.70s)...", e.what());
                set_status(rmsg);
                if (!g_cspot_running) break;
                try {
                    std::string ap2 = fetch_ap_via_curl();
                    if (ap2.empty()) ap2 = "ap.spotify.com:4070";
                    auto conn2 = std::make_unique<cspot::PlainConnection>();
                    conn2->timeoutHandler = [ctx]() {
                        return ctx->session->triggerTimeout();
                    };
                    conn2->connect(ap2);
                    ctx->session->connect(std::move(conn2));
                    ctx->session->authenticate(blob);
                    set_status("cspot: reconnected!");
                } catch (...) {
                    sceKernelDelayThread(1000 * 1000);
                }
            }
        }

        handler->disconnect();
        {
            std::lock_guard<std::mutex> lk(g_cspot_mtx);
            g_sink_ptr = nullptr;
            g_handler.reset();
            g_ctx.reset();
        }
    } catch (const std::exception &e) {
        char err[128];
        snprintf(err, sizeof(err), "cspot error: %.90s", e.what());
        set_status(err);
    } catch (...) {
        set_status("cspot: unknown error");
    }

    g_cspot_ready = false;
    g_cspot_running = false;
}

static int cspot_psp_thread_entry(SceSize args, void *argp) {
    (void)args;
    (void)argp;
    cspot_worker(g_init_user, g_init_tok, g_init_json);
    return 0;
}

extern "C" {

int cspot_player_start(const char *username, const char *access_token, const char *cspot_json) {
    if (g_cspot_running) {
        return 0;
    }
    sceIoRemove(PSPOTIFY_BASE_DIR "/cspot.log");
    g_cspot_running = true;
    g_cspot_ready = false;
    g_init_user = username ? username : "";
    g_init_tok = access_token ? access_token : "";
    g_init_json = cspot_json ? cspot_json : "";

    g_cspot_thid = sceKernelCreateThread("cspot_worker", cspot_psp_thread_entry,
                                         0x18, 128 * 1024, PSP_THREAD_ATTR_USER, NULL);
    if (g_cspot_thid < 0) {
        g_cspot_running = false;
        set_status("cspot: thread create error");
        return -1;
    }
    sceKernelStartThread(g_cspot_thid, 0, NULL);
    return 0;
}

void cspot_player_stop(void) {
    g_cspot_running = false;
    g_cspot_ready = false;
    g_cspot_paused = false;
    if (g_cspot_thid >= 0) {
        SceUInt timeout = 300 * 1000; /* 300ms max para nao travar ao sair pelo HOME */
        int rc = sceKernelWaitThreadEnd(g_cspot_thid, &timeout);
        if (rc < 0) {
            sceKernelTerminateDeleteThread(g_cspot_thid);
        } else {
            sceKernelDeleteThread(g_cspot_thid);
        }
        g_cspot_thid = -1;
    }
}

int cspot_player_play_track(const char *track_id) {
    if (!track_id || !track_id[0]) {
        return -1;
    }
    std::lock_guard<std::mutex> lk(g_cspot_mtx);
    if (!g_cspot_ready || !g_handler) {
        g_pending_track_id = track_id;
        return 0;
    }
    std::string uri = std::string("spotify:track:") + track_id;
    g_handler->loadTrackFromURI(uri);
    snprintf(g_status, sizeof(g_status), "cspot: playing %.64s", track_id);
    return 0;
}

void cspot_player_set_pause(bool paused) {
    g_cspot_paused = paused;
    {
        std::lock_guard<std::mutex> lk(g_track_mtx);
        g_track_state.is_playing = !paused;
    }
    std::lock_guard<std::mutex> lk(g_cspot_mtx);
    if (g_handler) {
        g_handler->setPause(paused);
    }
}

void cspot_player_next(void) {
    std::lock_guard<std::mutex> lk(g_cspot_mtx);
    if (g_handler) {
        g_handler->nextSong();
    }
}

void cspot_player_prev(void) {
    std::lock_guard<std::mutex> lk(g_cspot_mtx);
    if (g_handler) {
        g_handler->previousSong();
    }
}

bool cspot_player_get_track_state(CspotTrackState *out) {
    if (!out) return false;
    std::lock_guard<std::mutex> lk(g_track_mtx);
    *out = g_track_state;
    return g_track_state.valid;
}

bool cspot_player_consume_eof(void) {
    return g_cspot_eof.exchange(false);
}

void cspot_player_set_volume(int percent) {
    std::lock_guard<std::mutex> lk(g_cspot_mtx);
    if (g_sink_ptr) {
        g_sink_ptr->setVolumePercent(percent);
    }
}

bool cspot_player_is_ready(void) {
    return g_cspot_ready.load();
}

const char *cspot_player_status(void) {
    return g_status;
}

const char *cspot_player_device_id(void) {
    return g_device_id;
}

}
