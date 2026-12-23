// DirectSound on Core Audio, or AAudio on Android: every playing buffer is resampled and mixed in the output's callback.
// Test switches: SOUND_DUMP=file writes the mix as raw stereo floats at 48 kHz, SOUND_MUTE=1 keeps the speakers silent.
#include "com.h"
#include "clock.h"
#ifdef __ANDROID__
#include <aaudio/AAudio.h>
#else
#include <AudioToolbox/AudioToolbox.h>
#include <TargetConditionals.h>
#endif
#if TARGET_OS_IPHONE
#define OUTPUT kAudioUnitSubType_RemoteIO
#else
#define OUTPUT kAudioUnitSubType_DefaultOutput
#endif
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#define F(n) static u32 n(Cpu *c)
enum { INVALIDPARAM = 0x80070057, INVALIDCALL = 0x88780032, NODRIVER = 0x88780078, NOINTERFACE = 0x80004002, RATE = 48000, MAX = 4096 };
typedef struct { int refs; u32 at, size; } Data;                             // sample memory, shared by duplicates
typedef struct { Data *d; u32 flags, rate, freq, ch, bits, block; u16 tag; int primary, playing, loop; s32 volume, pan; float gl, gr; double pos, step; u32 marks, mark_at[64], mark_event[64]; } Snd;
static Snd *snds[MAX]; static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER; static u64 chunk_time; static u32 chunk; static int trace_, muted; static FILE *dump;
static u64 now(void) { return now_ns(); }
#define THE Snd *s = snds[ID(THIS)]; if (!s) return INVALIDPARAM;
void event_set(u32 handle);

static float sample(const Snd *s, u32 frame, u32 ch) {
  if (ch >= s->ch) ch = 0; const u8 *p = G + s->d->at + frame * s->block + ch * (s->bits / 8); s16 v; float f;
  switch (s->bits) { case 8: return (*p - 128) / 128.f; case 16: memcpy(&v, p, 2); return v / 32768.f; case 24: return (s32)((u32)p[0] << 8 | (u32)p[1] << 16 | (u32)p[2] << 24) / 2147483648.f; default: memcpy(&f, p, 4); return f; }
}
static void mix(float *out, u32 n) {
  memset(out, 0, 8 * n); pthread_mutex_lock(&m); chunk_time = now(); chunk = n;
  for (int i = 0; i < MAX; i++) {
    Snd *s = snds[i]; if (!s || !s->playing || s->primary) continue; u32 len = s->d->size / s->block; double from = s->pos; if (!len) continue; s->step = (double)s->freq / RATE;
    for (u32 k = 0; k < n; k++) {
      u32 a = (u32)s->pos, b = a + 1; if (b >= len) b = s->loop ? 0 : a; float t = (float)(s->pos - a);
      for (int e = 0; e < 2; e++) { float x = sample(s, a, e), y = sample(s, b, e); out[2 * k + e] += (x + (y - x) * t) * (e ? s->gr : s->gl); }
      s->pos += s->step; if (s->pos >= len) { if (s->loop) s->pos = fmod(s->pos, len); else { s->pos = 0; s->playing = 0; break; } }
    }
    for (u32 q = 0; q < s->marks; q++) { double w = s->mark_at[q] == ~0u ? -1 : s->mark_at[q] / s->block; int hit = w < 0 ? !s->playing : from <= s->pos ? w >= from && w < s->pos : w >= from || w < s->pos; if (hit) event_set(s->mark_event[q]); }
  }
  pthread_mutex_unlock(&m);
  if (trace_) { static int quiet = 99; float p = 0; for (u32 k = 0; k < 2 * n; k++) p = fmaxf(p, fabsf(out[k])); if (p > .002f && quiet > 9) fprintf(stderr, "[sound] heard at %.3f\n", now() * 1e-9); quiet = p > .0001f ? 0 : quiet + 1; }
  for (u32 k = 0; k < 2 * n; k++) out[k] = out[k] > 1 ? 1 : out[k] < -1 ? -1 : out[k];
}
static void settings(void) { trace_ = getenv("TRACE_SOUND") != 0; muted = getenv("SOUND_MUTE") != 0; if (muted) fprintf(stderr, "[sound] speakers muted by SOUND_MUTE\n"); if (getenv("SOUND_DUMP")) dump = fopen(getenv("SOUND_DUMP"), "wb"); }
static void output(float *o, u32 n) { mix(o, n); if (dump) fwrite(o, 8, n, dump); if (muted) memset(o, 0, 8 * n); }
#ifdef __ANDROID__
static AAudioStream *stream; static int asleep; static pthread_mutex_t sm = PTHREAD_MUTEX_INITIALIZER; static int start(void);
static aaudio_data_callback_result_t render(AAudioStream *s, void *x, void *o, int32_t n) { output(o, n); return AAUDIO_CALLBACK_RESULT_CONTINUE; }
static void *reopen(void *x) { pthread_mutex_lock(&sm); if (stream == x) { AAudioStream_close(stream); stream = 0; } pthread_mutex_unlock(&sm); start(); return 0; }
static void lost(AAudioStream *s, void *x, aaudio_result_t e) { pthread_t t; if (!pthread_create(&t, 0, reopen, s)) pthread_detach(t); } // headphones came or went; the stream may not be closed from here
static int start(void) {
  pthread_mutex_lock(&sm); static int once; if (!once++) settings(); aaudio_result_t e = AAUDIO_OK;
  if (!stream) { AAudioStreamBuilder *b; e = AAudio_createStreamBuilder(&b); if (!e) { AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_FLOAT); AAudioStreamBuilder_setChannelCount(b, 2); AAudioStreamBuilder_setSampleRate(b, RATE); AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_GAME); AAudioStreamBuilder_setDataCallback(b, render, 0); AAudioStreamBuilder_setErrorCallback(b, lost, 0); e = AAudioStreamBuilder_openStream(b, &stream); AAudioStreamBuilder_delete(b); if (e) stream = 0; else { AAudioStream_setBufferSizeInFrames(stream, 2048); if (!asleep) e = AAudioStream_requestStart(stream); } } }
  if (e) fprintf(stderr, "[sound] AAudio: %s\n", AAudio_convertResultToText(e)); int ok = stream != 0; pthread_mutex_unlock(&sm); return ok;
}
void sound_resume(void) { pthread_mutex_lock(&sm); asleep = 0; if (stream) AAudioStream_requestStart(stream); pthread_mutex_unlock(&sm); }
void sound_pause(void) { pthread_mutex_lock(&sm); asleep = 1; if (stream) AAudioStream_requestPause(stream); pthread_mutex_unlock(&sm); }
#else
static AudioUnit unit;
static OSStatus render(void *x, AudioUnitRenderActionFlags *fl, const AudioTimeStamp *t, UInt32 bus, UInt32 n, AudioBufferList *l) {
  output(l->mBuffers[0].mData, n); return 0;
}
static int start(void) {
  if (unit) return 1; settings();
  AudioComponentDescription d = {kAudioUnitType_Output, OUTPUT, kAudioUnitManufacturer_Apple}; AudioComponent k = AudioComponentFindNext(0, &d); if (!k || AudioComponentInstanceNew(k, &unit)) { unit = 0; return 0; }
  AudioStreamBasicDescription f = {RATE, kAudioFormatLinearPCM, kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked, 8, 1, 8, 2, 32}; AURenderCallbackStruct cb = {render, 0};
  OSStatus e = AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f, sizeof f); if (!e) e = AudioUnitSetProperty(unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof cb); if (!e) e = AudioUnitInitialize(unit); if (!e) e = AudioOutputUnitStart(unit);
  if (e) { fprintf(stderr, "[sound] Core Audio error %d\n", (int)e); AudioComponentInstanceDispose(unit); unit = 0; } return !e;
}
void sound_resume(void) { if (unit) AudioOutputUnitStart(unit); }   // after a phone call or a return to the app
#endif

// ---- buffers
static void gains(Snd *s) { float v = s->volume <= -10000 ? 0 : powf(10, s->volume / 2000.f); s->gl = v * (s->pan > 0 ? powf(10, -s->pan / 2000.f) : 1); s->gr = v * (s->pan < 0 ? powf(10, s->pan / 2000.f) : 1); }
static int format(Cpu *c, Snd *s, u32 p) {
  s->tag = R16(c, p); s->ch = R16(c, p + 2); s->rate = s->freq = R32(c, p + 4); s->block = R16(c, p + 12); s->bits = R16(c, p + 14); if (s->tag == 0xfffe) s->tag = R16(c, p + 24);
  return s->ch && s->ch <= 8 && s->block == s->ch * s->bits / 8 && ((s->tag == 1 && (s->bits == 8 || s->bits == 16 || s->bits == 24)) || (s->tag == 3 && s->bits == 32));
}
static u32 add_buffer(Cpu *c, Snd *s, u32 out); static u32 play_at(Snd *s) {
  double p = s->pos; if (s->playing && chunk_time) { double e = (now() - chunk_time) * 1e-9 * RATE; if (e > chunk) e = chunk; p += (e - chunk) * s->step; } // the mixer has already moved past what is being heard
  double len = s->d->size / s->block; if (p < 0) p = s->loop ? p + len : 0; if (p >= len) p = fmod(p, len); return (u32)p * s->block;
}
F(b_release) { u32 p = THIS, n = __atomic_sub_fetch((u32 *)PTR(p + 4), 1, __ATOMIC_SEQ_CST); if (n) return n; pthread_mutex_lock(&m); Snd *s = snds[ID(p)]; snds[ID(p)] = 0; pthread_mutex_unlock(&m); if (s && !--s->d->refs) { guest_free(s->d->at); free(s->d); } free(s); guest_free(p); return 0; }
F(b_caps) { THE u32 p = A(1); W32(c, p + 4, s->flags); W32(c, p + 8, s->d->size); W32(c, p + 12, 0); W32(c, p + 16, 0); return 0; }
F(b_pos) { THE pthread_mutex_lock(&m); u32 at = play_at(s), ahead = (u32)(s->pos) * s->block; if (!s->playing) ahead = at; pthread_mutex_unlock(&m); if (A(1)) W32(c, A(1), at); if (A(2)) W32(c, A(2), ahead % s->d->size); return 0; }
F(b_format) { THE if (A(1)) { u32 p = A(1); u8 f[18] = {0}; memcpy(f, &s->tag, 2); u16 v = s->ch; memcpy(f + 2, &v, 2); memcpy(f + 4, &s->rate, 4); u32 r = s->rate * s->block; memcpy(f + 8, &r, 4); v = s->block; memcpy(f + 12, &v, 2); v = s->bits; memcpy(f + 14, &v, 2); memcpy(PTR(p), f, A(2) < 18 ? A(2) : 18); } if (A(3)) W32(c, A(3), 18); return 0; }
F(b_set_format) { THE if (!s->primary) return INVALIDCALL; Snd t = *s; if (!format(c, &t, A(1))) return 0; t.d = s->d; *s = t; return 0; }
F(b_get_vol) { THE W32(c, A(1), s->volume); return 0; } F(b_get_pan) { THE W32(c, A(1), s->pan); return 0; } F(b_get_freq) { THE W32(c, A(1), s->freq); return 0; }
F(b_set_vol) { THE pthread_mutex_lock(&m); s->volume = A(1); gains(s); pthread_mutex_unlock(&m); return 0; } F(b_set_pan) { THE pthread_mutex_lock(&m); s->pan = A(1); gains(s); pthread_mutex_unlock(&m); return 0; } F(b_set_freq) { THE s->freq = A(1) ? A(1) : s->rate; return 0; }
F(b_status) { THE W32(c, A(1), s->playing ? 1 | (s->loop ? 4 : 0) : 0); return 0; }
F(b_lock) {
  THE u32 at = A(1), n = A(2), fl = A(7); if (s->primary) return INVALIDCALL; if (fl & 1) { pthread_mutex_lock(&m); at = (u32)s->pos * s->block; pthread_mutex_unlock(&m); } if (fl & 2) n = s->d->size; if (at >= s->d->size || n > s->d->size || !n) return INVALIDPARAM;
  u32 a = s->d->size - at < n ? s->d->size - at : n; W32(c, A(3), s->d->at + at); W32(c, A(4), a); if (A(5)) W32(c, A(5), a < n ? s->d->at : 0); if (A(6)) W32(c, A(6), A(5) ? n - a : 0); return 0;
}
F(b_play) { THE pthread_mutex_lock(&m); s->loop = A(3) & 1; s->playing = 1; s->step = (double)s->freq / RATE; pthread_mutex_unlock(&m); if (trace_) fprintf(stderr, "[sound] play #%u %u Hz %u ch %u bit, %u bytes, loop %d, volume %d\n", ID(THIS), s->freq, s->ch, s->bits, s->d->size, s->loop, s->volume); return 0; }
F(b_stop) { THE pthread_mutex_lock(&m); s->playing = 0; for (u32 q = 0; q < s->marks; q++) if (s->mark_at[q] == ~0u) event_set(s->mark_event[q]); pthread_mutex_unlock(&m); return 0; }
F(b_set_pos) { THE if (A(1) >= s->d->size) return INVALIDPARAM; pthread_mutex_lock(&m); s->pos = A(1) / s->block; pthread_mutex_unlock(&m); return 0; }
F(ok) { return 0; } F(refuse) { return NOINTERFACE; }
F(n_set) { THE u32 n = A(1), p = A(2); if (n > 64) return INVALIDPARAM; pthread_mutex_lock(&m); s->marks = n; for (u32 i = 0; i < n; i++) { s->mark_at[i] = R32(c, p + 8 * i); s->mark_event[i] = R32(c, p + 8 * i + 4); } pthread_mutex_unlock(&m); return 0; }
#define M(n, args, f) {n, 4 * (args), f}
static const Host notify_m[] = {M("SoundNotify::QueryInterface", 3, refuse), M("SoundNotify::AddRef", 1, com_addref), M("SoundNotify::Release", 1, com_release), M("SoundNotify::SetNotificationPositions", 3, n_set), {0}};
F(b_query) { u32 iid = R32(c, A(1)); if (iid == 0 || iid == 0x279afa85 || iid == 0x6825a449) { W32(c, A(2), THIS); com_addref(c); return 0; } static u32 vt; if (iid == 0xb0210783) { W32(c, A(2), com_new(notify_m, &vt, ID(THIS))); return 0; } fprintf(stderr, "[sound] buffer interface %08x refused\n", iid); W32(c, A(2), 0); return NOINTERFACE; }
static const Host buffer_m[] = {M("SoundBuffer::QueryInterface", 3, b_query), M("SoundBuffer::AddRef", 1, com_addref), M("SoundBuffer::Release", 1, b_release), M("SoundBuffer::GetCaps", 2, b_caps), M("SoundBuffer::GetCurrentPosition", 3, b_pos), M("SoundBuffer::GetFormat", 4, b_format), M("SoundBuffer::GetVolume", 2, b_get_vol), M("SoundBuffer::GetPan", 2, b_get_pan), M("SoundBuffer::GetFrequency", 2, b_get_freq), M("SoundBuffer::GetStatus", 2, b_status), M("SoundBuffer::Initialize", 3, ok), M("SoundBuffer::Lock", 8, b_lock), M("SoundBuffer::Play", 4, b_play), M("SoundBuffer::SetCurrentPosition", 2, b_set_pos), M("SoundBuffer::SetFormat", 2, b_set_format), M("SoundBuffer::SetVolume", 2, b_set_vol), M("SoundBuffer::SetPan", 2, b_set_pan), M("SoundBuffer::SetFrequency", 2, b_set_freq), M("SoundBuffer::Stop", 1, b_stop), M("SoundBuffer::Unlock", 5, ok), M("SoundBuffer::Restore", 1, ok), M("SoundBuffer::SetFX", 4, 0), M("SoundBuffer::AcquireResources", 4, ok), M("SoundBuffer::GetObjectInPath", 5, refuse), {0}};
static u32 add_buffer(Cpu *c, Snd *s, u32 out) { static u32 vt; pthread_mutex_lock(&m); int i = 1; while (i < MAX && snds[i]) i++; if (i < MAX) snds[i] = s; pthread_mutex_unlock(&m); if (i == MAX) return 0x8007000e; gains(s); W32(c, out, com_new(buffer_m, &vt, i)); return 0; }

// ---- device
F(create_buffer) {
  u32 d = A(1), n = R32(c, d + 8), wf = R32(c, d + 16); Snd *s = calloc(1, sizeof *s); s->flags = R32(c, d + 4); s->primary = s->flags & 1;
  if (s->primary) { s->ch = 2; s->rate = s->freq = 48000; s->bits = 16; s->block = 4; s->tag = 1; n = 32768; }
  else if (!wf || !format(c, s, wf) || n < s->block) { fprintf(stderr, "[sound] buffer refused: %u bytes, format %u, %u ch, %u bit\n", n, s->tag, s->ch, s->bits); free(s); return 0x88780064; }
  s->d = calloc(1, sizeof *s->d); s->d->refs = 1; s->d->size = n - n % s->block; s->d->at = guest_alloc(n, 0); memset(PTR(s->d->at), s->bits == 8 ? 128 : 0, n);
  if (trace_) fprintf(stderr, "[sound] buffer flags %x: %u bytes, %u Hz, %u ch, %u bit\n", s->flags, n, s->rate, s->ch, s->bits); return add_buffer(c, s, A(2));
}
F(duplicate) { Snd *o = snds[ID(A(1))]; if (!o || o->primary) return INVALIDCALL; Snd *s = malloc(sizeof *s); *s = *o; s->playing = 0; s->pos = 0; s->marks = 0; s->d->refs++; return add_buffer(c, s, A(2)); }
F(d_caps) { u32 p = A(1); memset(PTR(p + 4), 0, 92); W32(c, p + 4, 0xf5f); W32(c, p + 8, 100); W32(c, p + 12, 200000); W32(c, p + 16, 1); return 0; }
F(speakers) { W32(c, A(1), 4 | 20 << 16); return 0; } F(certified) { W32(c, A(1), 0); return 0; }
F(d_query) { u32 iid = R32(c, A(1)); if (iid == 0 || iid == 0x279afa83 || iid == 0xc50a7e93) { W32(c, A(2), THIS); com_addref(c); return 0; } W32(c, A(2), 0); return NOINTERFACE; }
static const Host device_m[] = {M("DirectSound::QueryInterface", 3, d_query), M("DirectSound::AddRef", 1, com_addref), M("DirectSound::Release", 1, com_release), M("DirectSound::CreateSoundBuffer", 4, create_buffer), M("DirectSound::GetCaps", 2, d_caps), M("DirectSound::DuplicateSoundBuffer", 3, duplicate), M("DirectSound::SetCooperativeLevel", 3, ok), M("DirectSound::Compact", 1, ok), M("DirectSound::GetSpeakerConfig", 2, speakers), M("DirectSound::SetSpeakerConfig", 2, ok), M("DirectSound::Initialize", 2, ok), M("DirectSound::VerifyCertification", 2, certified), {0}};
u32 sound_object(Cpu *c, u32 out) { static u32 vt; if (!start()) return NODRIVER; fprintf(stderr, "DirectSound device created\n"); W32(c, out, com_new(device_m, &vt, 0)); return 0; }
F(create) { return sound_object(c, A(1)); }
static const u8 guid[16] = {0x52, 0x41, 0x33, 0x4e, 1, 0, 0, 0x40, 0x80, 0, 0, 0, 0, 0, 0, 1};
F(enumerate) { static const char *const names[] = {"Primary Sound Driver", "Sound Output"}; for (int i = 0; i < 2; i++) { u32 g = 0; if (i) { g = guest_alloc(16, 0); memcpy(PTR(g), guid, 16); } u32 w = guest_alloc(64, 0), e = guest_alloc(4, 0); int k = 0; do W16(c, w + 2 * k, names[i][k]); while (names[i][k++]); W16(c, e, 0); if (!call_guest(c, A(0), 4, (u32[]){g, w, e, A(1)})) break; } return 0; }
F(device_id) { memcpy(PTR(A(1)), guid, 16); return 0; } F(no_capture) { return NODRIVER; }
const Host sound_imports[] = {{"DSOUND.dll!#1", 12, create}, {"DSOUND.dll!#3", 8, enumerate}, {"DSOUND.dll!#6", 12, no_capture}, {"DSOUND.dll!#8", 8, ok}, {"DSOUND.dll!#9", 8, device_id}, {0}};
