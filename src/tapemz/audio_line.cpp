/**
 * @file audio_line.cpp
 * @brief Vyhledání zvukových zařízení SDL, obrácení polarity, měřidlo vstupu, příposlech, sonda vstupu
 * a vlastnictví linky.
 */
#include "audio_line.hpp"
#include <algorithm>
#include <cstdlib>
#include <libintl.h>
#include <optional>

/** @brief Vyhledá překlad jednou vyhodnoceného řetězce. */
#define _(s) gettext(s)

namespace audio {
namespace {

/** @brief Zajistí zvukový subsystém SDL. @return False při chybě s textem v SDL_GetError(). */
bool audioReady() { return SDL_WasInit(SDL_INIT_AUDIO) || SDL_InitSubSystem(SDL_INIT_AUDIO); }

}

std::vector<Device> numbered(const std::vector<std::pair<SDL_AudioDeviceID,std::string>> &named) {
    std::vector<Device> list;
    for (const auto &[id,name]:named)
        if (!name.empty()) list.push_back({id,name,0,0});
    for (auto &device:list)
        for (const auto &other:list)
            if (other.name==device.name) {
                if (&other<&device) ++device.ordinal;
                ++device.count;
            }
    return list;
}

std::vector<Device> devices(bool recording,std::string *error) {
    if (error) error->clear();
    int count=0;
    std::unique_ptr<SDL_AudioDeviceID,decltype(&SDL_free)> ids(
        recording ? SDL_GetAudioRecordingDevices(&count) : SDL_GetAudioPlaybackDevices(&count),SDL_free);
    if (!ids) {
        if (error) *error=SDL_GetError();
        return {};
    }
    std::vector<std::pair<SDL_AudioDeviceID,std::string>> named;
    for (int i=0; i<count; ++i) {
        const char *name=SDL_GetAudioDeviceName(ids.get()[i]);
        named.emplace_back(ids.get()[i],name ? name : "");
    }
    return numbered(named);
}

Endpoint endpoint(const Device &device) { return {device.name,device.ordinal,device.count}; }

std::string label(const Endpoint &device) {
    return device.count>1 ? device.name+" ("+std::to_string(device.ordinal+1)+")" : device.name;
}

std::string label(const Device &device) { return label(endpoint(device)); }

bool useVirtualDriver() {
    const char *asked=SDL_getenv("SDL_AUDIO_DRIVER");
    const char *wanted=asked && !SDL_strcmp(asked,"disk") ? "disk" : "dummy";
    if (!SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER,wanted,SDL_HINT_OVERRIDE) || !audioReady()) return false;
    const char *driver=SDL_GetCurrentAudioDriver();
    return driver && !SDL_strcmp(driver,wanted);
}

Resolved pick(const std::vector<Device> &list,const Endpoint &wanted) {
    if (!wanted.set()) return {State::Unset,0};
    for (const auto &device:list)
        if (endpoint(device)==wanted) return {State::Ready,device.id};
    return {State::Missing,0};
}

Resolved resolve(const Endpoint &wanted,bool recording) { return pick(devices(recording),wanted); }

void invert(uint8_t *samples,size_t count) {
    for (size_t i=0; i<count; ++i) samples[i]=uint8_t(255-samples[i]);
}

void invert(int16_t *samples,size_t count) {
    for (size_t i=0; i<count; ++i) samples[i]=samples[i]==INT16_MIN ? INT16_MAX : int16_t(-samples[i]);
}

void Meter::feed(const int16_t *frames,size_t count,unsigned channels) {
    if (!channels) return;
    unsigned top[2]{},limits=0;
    for (size_t i=0; i<count*channels; ++i) {
        const int value=frames[i];
        if (const auto channel=i%channels; channel<2) top[channel]=std::max(top[channel],unsigned(std::abs(value)));
        if (value==INT16_MAX || value==INT16_MIN) ++limits;
    }
    for (int i=0; i<2; ++i) {
        peak[i]=top[i];
        // Jen zvyšuje. Stará podržená hodnota tak nepřepíše souběžné vynulování.
        unsigned held=hold[i];
        while (top[i]>held && !hold[i].compare_exchange_weak(held,top[i])) {}
    }
    clipped+=limits;
}

void Meter::reset() {
    for (int i=0; i<2; ++i) peak[i]=hold[i]=0;
    clipped=0;
}

bool sameDeviceName(const char *first,const char *second) {
    return first && second && *first && SDL_strcmp(first,second)==0;
}

bool defaultIsLine(SDL_AudioDeviceID lineOut) {
    return lineOut && sameDeviceName(SDL_GetAudioDeviceName(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK),
                                     SDL_GetAudioDeviceName(lineOut));
}

std::string Monitor::start(const Resolved &listen,SDL_AudioDeviceID lineOut,const SDL_AudioSpec &format,float gain) {
    stop();
    if (listen.state==State::Missing) return _("Listening device is not available. Choose one in Settings.");
    const SDL_AudioDeviceID id=listen.state==State::Unset ? SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK : listen.id;
    if (!audioReady()) return SDL_GetError();
    if (lineOut && (id==lineOut || (listen.state==State::Unset && defaultIsLine(lineOut))))
        return _("Monitoring needs a listening device other than the line to the computer.");
    Stream next(SDL_OpenAudioDeviceStream(id,&format,nullptr,nullptr));
    if (!next || !SDL_SetAudioStreamGain(next.get(),std::clamp(gain,0.f,1.f)) ||
        !SDL_ResumeAudioStreamDevice(next.get())) return SDL_GetError();
    const std::lock_guard<std::mutex> guard(lock);
    requested=id;
    logical=SDL_GetAudioStreamDevice(next.get());
    line=lineOut;
    // Zahodí se až dvojnásobek zvuku, který přehrávač předává napřed, jediná opožděná dávka tak nic nezpůsobí.
    limit=format.freq/4*SDL_AUDIO_FRAMESIZE(format)*2;
    recent.clear();
    recent.reserve(size_t(format.freq/4*SDL_AUDIO_FRAMESIZE(format)));
    stream=std::move(next);
    return {};
}

void Monitor::feed(const void *data,int bytes) {
    const std::lock_guard<std::mutex> guard(lock);
    if (!stream || bytes<=0) return;
    const auto *batch=static_cast<const uint8_t *>(data);
    const size_t keep=size_t(limit)/2,size=size_t(bytes);
    if (size>=keep) recent.assign(batch+(size-keep),batch+size);
    else {
        if (recent.size()+size>keep) recent.erase(recent.begin(),recent.begin()+std::ptrdiff_t(recent.size()+size-keep));
        recent.insert(recent.end(),batch,batch+size);
    }
    // Z fronty SDL nejde ubrat jen začátek, nejnovější zvuk se proto po vyprázdnění zařadí znovu.
    if (SDL_GetAudioStreamQueued(stream.get())>limit-bytes) {
        SDL_ClearAudioStream(stream.get());
        SDL_PutAudioStreamData(stream.get(),recent.data(),int(recent.size()));
    } else SDL_PutAudioStreamData(stream.get(),data,bytes);
}

void Monitor::clear() {
    const std::lock_guard<std::mutex> guard(lock);
    recent.clear();
    if (stream) SDL_ClearAudioStream(stream.get());
}

void Monitor::gain(float value) {
    const std::lock_guard<std::mutex> guard(lock);
    if (stream) SDL_SetAudioStreamGain(stream.get(),std::clamp(value,0.f,1.f));
}

float Monitor::volume() const {
    const std::lock_guard<std::mutex> guard(lock);
    return stream ? SDL_GetAudioStreamGain(stream.get()) : -1;
}

void Monitor::stop() {
    Stream old;
    {
        const std::lock_guard<std::mutex> guard(lock);
        old=std::move(stream);
    }
    // Zařízení se zavírá mimo zámek, feed() na to nečeká.
}

bool Monitor::active() const {
    const std::lock_guard<std::mutex> guard(lock);
    return static_cast<bool>(stream);
}

int Monitor::queued() const {
    const std::lock_guard<std::mutex> guard(lock);
    return stream ? SDL_GetAudioStreamQueued(stream.get()) : 0;
}

void Monitor::handleEvent(const SDL_Event &event) {
    if ((event.type!=SDL_EVENT_AUDIO_DEVICE_REMOVED && event.type!=SDL_EVENT_AUDIO_DEVICE_ADDED &&
         event.type!=SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED) || event.adevice.recording) return;
    const auto id=event.adevice.which;
    bool own=false;
    if (event.type==SDL_EVENT_AUDIO_DEVICE_REMOVED) {
        const std::lock_guard<std::mutex> guard(lock);
        own=stream && id && (id==logical || (requested!=SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK && id==requested));
    }
    if (own) stop();
    else checkDefault();
}

void Monitor::checkDefault() {
    SDL_AudioDeviceID output=0;
    {
        const std::lock_guard<std::mutex> guard(lock);
        if (stream && requested==SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) output=line;
    }
    if (output && defaultIsLine(output)) stop();
}

std::string Probe::open(SDL_AudioDeviceID input,bool invert) {
    close();
    if (!audioReady()) return SDL_GetError();
    Stream next(openInput(input,format()));
    if (!next || !SDL_ResumeAudioStreamDevice(next.get())) return SDL_GetError();
    requested=input;
    logical=SDL_GetAudioStreamDevice(next.get());
    inverted=invert;
    stream=std::move(next);
    return {};
}

void Probe::poll(Meter &meter,Monitor *monitor) {
    int16_t samples[16384];
    int got=sizeof samples;
    // Neúplná dávka znamená vyčtený proud, smyčka tak neběží s přibývajícími vzorky donekonečna.
    while (stream && got==int(sizeof samples)) {
        got=SDL_GetAudioStreamData(stream.get(),samples,sizeof samples);
        if (got<0) return drop();
        // Prázdná dávka by vynulovala špičku poslední skutečné dávky.
        if (!got) break;
        const auto count=size_t(got)/sizeof *samples;
        if (inverted) invert(samples,count);
        meter.feed(samples,count/2,2);
        if (monitor) monitor->feed(samples,got);
    }
}

void Probe::handleEvent(const SDL_Event &event) {
    if (!stream || event.type!=SDL_EVENT_AUDIO_DEVICE_REMOVED || !event.adevice.recording) return;
    const auto id=event.adevice.which;
    if (id && (id==logical || (requested!=SDL_AUDIO_DEVICE_DEFAULT_RECORDING && id==requested))) drop();
}

void Probe::close() {
    stream.reset();
    gone=false;
}

void Probe::drop() {
    stream.reset();
    gone=true;
}

void Session::apply(const Line &next) { line=next; }

bool Session::claim(const void *owner) {
    if (!owner || (holder && holder!=owner)) return false;
    holder=owner;
    return true;
}

void Session::release(const void *owner) {
    if (holder==owner) holder=nullptr;
}

bool Session::setMonitoring(const void *owner,bool wanted) {
    if (wanted && !mayMonitor(owner)) return false;
    monitorWanted=wanted;
    if (!wanted) monitor.stop();
    return wanted && holder==owner;
}

void Session::setMonitorGain(float value) {
    monitorGain=std::clamp(value,0.f,1.f);
    monitor.gain(monitorGain);
}

SDL_AudioStream *openInput(SDL_AudioDeviceID id,const SDL_AudioSpec &format) {
    // Textem, hlavičky SDL před 3.4 makro nemají.
    constexpr const char *hint="SDL_AUDIO_DEVICE_RAW_STREAM";
    // Nápověda je společná celému procesu, souběžné otevření by vrátilo cizí hodnotu.
    static std::mutex lock;
    const std::lock_guard<std::mutex> guard(lock);
    std::optional<std::string> previous;
    if (const char *value=SDL_GetHint(hint)) previous=value;
    const bool changed=SDL_SetHint(hint,"1");
    SDL_AudioStream *stream=SDL_OpenAudioDeviceStream(id,&format,nullptr,nullptr);
    if (changed) {
        if (previous) SDL_SetHint(hint,previous->c_str());
        else SDL_ResetHint(hint);
    }
    return stream;
}

}
